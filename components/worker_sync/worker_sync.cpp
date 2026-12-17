#include "worker_sync.h"

#include <cstring>

#include <lwip/dns.h>
#include <lwip/tcp.h>

#include "esphome/components/network/util.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include "http_response.h"

namespace esphome {
namespace worker_sync {

static const char *const TAG = "worker_sync";

static constexpr uint32_t RETRY_MS = 300;              // between /img attempts
static constexpr uint8_t IMAGE_TRIES = 3;              // first try + two retries
static constexpr uint8_t RESET_TRIES = 3;
static constexpr uint32_t DNS_REFRESH_MS = 10 * 60 * 1000;
static constexpr uint32_t DNS_RETRY_MS = 5000;  // while no address is known
static constexpr uint8_t FAILURES_BEFORE_DNS = 3;      // consecutive failures: look the host up again
static constexpr size_t MAX_RESPONSE = 4096;           // Cloudflare's headers are ~0.7 KB

static const char *request_name(int kind) {
  static const char *const NAMES[] = {"-", "/state", "/img", "/reset"};
  return NAMES[kind];
}

void WorkerSync::setup() { this->next_poll_ = millis(); }

void WorkerSync::dump_config() {
  ESP_LOGCONFIG(TAG, "Worker sync:");
  ESP_LOGCONFIG(TAG, "  Host: %s:%u", this->host_.c_str(), this->port_);
  ESP_LOGCONFIG(TAG, "  Poll interval: %u ms, timeout: %u ms", this->poll_interval_, this->timeout_);
  ESP_LOGCONFIG(TAG, "  Max image: %d", this->max_image_);
}

bool WorkerSync::is_animation_(int id) const {
  for (int a : this->animations_)
    if (a == id)
      return true;
  return false;
}

bool WorkerSync::is_bitmap_(int id) const {
  if (id < 1 || id > this->max_image_ || this->is_animation_(id))
    return false;
  for (int d : this->disabled_)
    if (d == id)
      return false;
  return true;
}

uint32_t WorkerSync::scene() const {
  if (!this->showing_)
    return 0;
  // Bitmaps that change (drawing 12, weather 16) are a new scene per revision.
  if (this->image_ == this->loaded_id_)
    return (uint32_t) this->image_ + ((uint32_t) this->loaded_rev_ << 8);
  return (uint32_t) this->image_;
}

void WorkerSync::dismiss() {
  this->showing_ = false;
  this->image_ = 0;
  this->transition_ = 0;
  this->need_fetch_ = false;
  this->hold_active_ = false;
  this->epoch_++;  // a /state answer already on its way may still name the old image
  this->reset_pending_ = true;
  this->reset_tries_ = 0;
}

void WorkerSync::show_local(int id) {
  if (!this->is_animation_(id))
    return;
  this->showing_ = true;
  this->image_ = id;
  this->wanted_id_ = id;
  this->transition_ = 0;
  this->need_fetch_ = false;
  this->reset_pending_ = false;
  this->epoch_++;
  // Give the companion POST /set from the desktop bridge time to land on the Worker.
  this->next_poll_ = millis() + 2500u;
  ESP_LOGD(TAG, "Local switch to animation %d", id);
}

// ---- DNS -------------------------------------------------------------------

void WorkerSync::dns_found_(const char *name, const ip_addr_t *addr, void *arg) {
  auto *self = static_cast<WorkerSync *>(arg);
  self->resolving_ = false;
  if (addr == nullptr) {
    ESP_LOGW(TAG, "DNS lookup of %s failed", name);
    return;
  }
  self->ip_ = *addr;
  self->have_ip_ = true;
}

void WorkerSync::resolve_() {
  if (this->resolving_)
    return;
  this->next_dns_ = millis() + (this->have_ip_ ? DNS_REFRESH_MS : DNS_RETRY_MS);
  ip_addr_t addr;
  // `this` lives as long as the firmware runs, so lwIP may call back any time.
  const err_t err = dns_gethostbyname(this->host_.c_str(), &addr, &WorkerSync::dns_found_, this);
  if (err == ERR_OK) {
    this->ip_ = addr;
    this->have_ip_ = true;
  } else if (err == ERR_INPROGRESS) {
    this->resolving_ = true;
  } else {
    ESP_LOGW(TAG, "DNS lookup of %s could not start (%d)", this->host_.c_str(), (int) err);
  }
}

// ---- Requests --------------------------------------------------------------

bool WorkerSync::start_(Request kind) {
  std::string path;
  const bool post = kind == Request::RESET;
  if (kind == Request::STATE) {
    path = "/state";
  } else if (kind == Request::IMAGE) {
    path = "/img/" + std::to_string(this->wanted_id_);
  } else {
    path = "/reset";
  }
  this->request_ = (post ? "POST " : "GET ") + path + " HTTP/1.1\r\nHost: " + this->host_ +
                   "\r\nUser-Agent: " + this->user_agent_ + "\r\nConnection: close\r\n" +
                   (post ? "Content-Length: 0\r\n" : "") + "\r\n";
  this->rx_.clear();
  this->connected_ = false;
  this->done_ = false;
  this->overflow_ = false;
  this->kind_ = kind;
  this->started_ = millis();
  this->request_epoch_ = this->epoch_;

  this->client_ = new AsyncClient();  // NOLINT
  if (this->client_ == nullptr) {
    this->kind_ = Request::NONE;
    return false;
  }
  // These run in lwIP's context: only move bytes and set flags, loop() does the rest.
  this->client_->onConnect([this](void *, AsyncClient *c) {
    this->connected_ = true;
    // Copy: lwIP keeps no pointer into request_.
    c->add(this->request_.data(), this->request_.size(), TCP_WRITE_FLAG_COPY);
    c->send();
  });
  this->client_->onData([this](void *, AsyncClient *, void *data, size_t len) {
    if (this->rx_.size() + len > MAX_RESPONSE) {
      this->overflow_ = true;
      return;
    }
    this->rx_.append(static_cast<const char *>(data), len);
  });
  this->client_->onDisconnect([this](void *, AsyncClient *) { this->done_ = true; });
  this->client_->onError([this](void *, AsyncClient *, err_t) { this->done_ = true; });
  if (!this->client_->connect(IPAddress(this->ip_), this->port_)) {
    // No pcb, or tcp_connect() refused: lwIP will never call back, so the
    // client may be deleted right away (no parking).
    this->done_ = true;
    this->finish_(false);
    return false;
  }
  return true;
}

void WorkerSync::teardown_() {
  if (this->client_ == nullptr)
    return;
  AsyncClient *c = this->client_;
  this->client_ = nullptr;
  // The destructor closes the connection and calls the disconnect handler
  // synchronously: detach everything first.
  c->onData(nullptr);
  c->onDisconnect(nullptr);
  if (!this->connected_ && !this->done_) {
    // Connect still pending: lwIP holds a pointer to c, deleting it now
    // would leave lwIP calling into freed memory. Park it until lwIP
    // reports back (start_() makes sure a slot is free).
    Parked *p = this->free_slot_();
    if (p != nullptr) {
      p->client = c;
      p->settled = false;
      c->onConnect([p](void *, AsyncClient *) { p->settled = true; });
      c->onError([p](void *, AsyncClient *, err_t) { p->settled = true; });
      ESP_LOGW(TAG, "Connect still pending, parking the client");
      return;
    }
    ESP_LOGE(TAG, "No slot to park a pending client, leaking it");
    return;  // a leak beats a use-after-free
  }
  c->onConnect(nullptr);
  c->onError(nullptr);
  delete c;  // NOLINT
}

WorkerSync::Parked *WorkerSync::free_slot_() {
  for (auto &p : this->parked_)
    if (p.client == nullptr)
      return &p;
  return nullptr;
}

void WorkerSync::reap_() {
  for (auto &p : this->parked_) {
    if (p.client == nullptr || !p.settled)
      continue;
    // Connected (the destructor closes it) or failed (lwIP freed the pcb).
    p.client->onConnect(nullptr);
    p.client->onError(nullptr);
    delete p.client;  // NOLINT
    p.client = nullptr;
    ESP_LOGD(TAG, "Parked client released");
  }
}

void WorkerSync::finish_(bool ok) {
  const Request kind = this->kind_;
  const bool stale = this->request_epoch_ != this->epoch_;
  const uint32_t took = millis() - this->started_;
  std::string raw;
  raw.swap(this->rx_);
  this->teardown_();
  this->kind_ = Request::NONE;

  int status = 0;
  std::string body;
  const bool parsed = ok && http_parse(raw, status, body);
  const bool good = parsed && (status == 200 || (kind == Request::RESET && status / 100 == 2));
  if (!good) {
    this->failures_++;
    ESP_LOGW(TAG, "%s failed after %u ms (%s)", request_name((int) kind), took,
             !ok ? "timeout or too large" : (!parsed ? "no HTTP response" : "HTTP error"));
    if (parsed)
      ESP_LOGW(TAG, "  status %d", status);
    if (kind == Request::IMAGE && !stale) {
      if (++this->fetch_tries_ < IMAGE_TRIES) {
        this->next_fetch_ = millis() + RETRY_MS;
      } else {
        this->need_fetch_ = false;  // the next /state asks again
      }
    } else if (kind == Request::RESET) {
      if (++this->reset_tries_ >= RESET_TRIES)
        this->reset_pending_ = false;
    }
    return;
  }
  this->failures_ = 0;
  ESP_LOGV(TAG, "%s: %d in %u ms", request_name((int) kind), status, took);

  switch (kind) {
    case Request::RESET:
      this->reset_pending_ = false;
      break;
    case Request::STATE:
      if (!stale && !this->reset_pending_)
        this->on_state_(body);
      break;
    case Request::IMAGE:
      if (!stale)
        this->on_image_(body);
      break;
    default:
      break;
  }
}

void WorkerSync::on_state_(const std::string &body) {
  int v, rev, t;
  parse_state(body, v, rev, t);
  const uint8_t transition = (t > 0 && t < 256) ? (uint8_t) t : 0;
  const bool was_showing = this->showing_;
  const int was_image = this->image_;
  if (v == 0) {
    if (this->hold_active_)
      return;  // don't drop back to clock while player is actively playing
    this->showing_ = false;
    this->image_ = 0;
    this->transition_ = transition;
    this->need_fetch_ = false;
  } else if (v <= this->max_image_ && this->is_animation_(v)) {
    this->wanted_id_ = v;
    this->image_ = v;
    this->transition_ = transition;
    this->showing_ = true;
    this->need_fetch_ = false;
  } else if (this->is_bitmap_(v)) {
    // Library images never change (revision 0); the drawing (12) and the
    // weather (16) do, with their revision.
    this->wanted_id_ = v;
    this->wanted_rev_ = rev;
    this->wanted_transition_ = transition;  // applies once the bitmap is there
    this->need_fetch_ = v != this->loaded_id_ || rev != this->loaded_rev_;
    if (this->need_fetch_) {
      this->fetch_tries_ = 0;
      this->next_fetch_ = millis();
    } else {
      this->image_ = v;
      this->transition_ = transition;
      this->showing_ = true;
    }
  }  // anything else: keep what is shown
  if (this->showing_ != was_showing || this->image_ != was_image)
    ESP_LOGD(TAG, "Showing %s %d (transition %u)", this->showing_ ? "image" : "clock", this->image_,
             this->transition_);
}

void WorkerSync::on_image_(const std::string &body) {
  uint8_t levels[256];
  if (!parse_image(body, levels)) {
    ESP_LOGW(TAG, "/img/%d: not a bitmap", this->wanted_id_);
    if (++this->fetch_tries_ < IMAGE_TRIES) {
      this->next_fetch_ = millis() + RETRY_MS;
    } else {
      this->need_fetch_ = false;
    }
    return;
  }
  memcpy(this->levels_, levels, sizeof(this->levels_));
  this->loaded_id_ = this->wanted_id_;
  this->loaded_rev_ = this->wanted_rev_;
  this->image_ = this->wanted_id_;
  this->transition_ = this->wanted_transition_;
  this->showing_ = true;
  this->need_fetch_ = false;
  ESP_LOGD(TAG, "Showing bitmap %d (rev %d)", this->image_, this->loaded_rev_);
}

void WorkerSync::loop() {
  const uint32_t now = millis();
  this->reap_();
  if (this->client_ != nullptr) {
    const bool timed_out = now - this->started_ > this->timeout_;
    // Close as soon as the response is complete; don't wait for the server.
    if (this->done_ || this->overflow_ || timed_out || http_complete(this->rx_))
      this->finish_(!this->overflow_ && (!timed_out || http_complete(this->rx_)));
    return;
  }
  if (!network::is_connected())
    return;
  if ((int32_t) (now - this->next_dns_) >= 0 || this->failures_ >= FAILURES_BEFORE_DNS) {
    this->failures_ = 0;
    this->resolve_();  // keeps using the old address until the new one is there
  }
  if (!this->have_ip_)
    return;
  // A request that times out while connecting gets parked: keep a slot free.
  if (this->free_slot_() == nullptr)
    return;
  if (this->reset_pending_) {
    this->start_(Request::RESET);
  } else if (this->need_fetch_ && (int32_t) (now - this->next_fetch_) >= 0) {
    this->start_(Request::IMAGE);
  } else if ((int32_t) (now - this->next_poll_) >= 0) {
    this->next_poll_ = now + this->poll_interval_;
    this->start_(Request::STATE);
  }
}

}  // namespace worker_sync
}  // namespace esphome
