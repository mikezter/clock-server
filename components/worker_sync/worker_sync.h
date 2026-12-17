#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "esphome/core/component.h"

#include <ESPAsyncTCP.h>
#include <lwip/ip_addr.h>

namespace esphome {
namespace worker_sync {

// Keeps the panel in step with the Cloudflare Worker without ever blocking
// the main loop.
//
// ESPHome's http_request waits for each request inside the main loop (on the
// ESP8266 it is the Arduino HTTPClient): 100+ ms per poll, over a second on
// a timeout, and every animation froze meanwhile. This component talks plain
// HTTP over ESPAsyncTCP (already in the firmware for the web server): lwIP
// calls back when the connection is up and when data arrives, and loop()
// only looks at flags. The host name is resolved with lwIP's asynchronous
// DNS and cached, so the AsyncClient never waits on DNS (deleting it while
// its DNS lookup is pending would leave lwIP a dangling pointer).
//
// One request at a time (two TCP sessions at once are not needed and cost
// heap):
//   every poll_interval   GET /state -> "<image>" or "<image> <revision>",
//                         maybe followed by a transition code
//   if that names a bitmap it does not have yet (or a new revision of the
//   drawing 12 or the weather 16)  GET /img/<id>, retried twice 300 ms apart
//   dismiss()             POST /reset, retried up to three times; the clock
//                         shows at once, and /state answers that were
//                         already on the way are ignored
// Until a bitmap has arrived, the previous image (or the clock) stays.
class WorkerSync : public Component {
 public:
  void set_host(const std::string &host) { this->host_ = host; }
  void set_port(uint16_t port) { this->port_ = port; }
  void set_user_agent(const std::string &ua) { this->user_agent_ = ua; }
  void set_poll_interval(uint32_t ms) { this->poll_interval_ = ms; }
  void set_timeout(uint32_t ms) { this->timeout_ = ms; }
  void set_max_image(int max_image) { this->max_image_ = max_image; }
  void add_animation(int id) { this->animations_.push_back(id); }
  void add_disabled(int id) { this->disabled_.push_back(id); }

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

  // What to show: false = the clock.
  bool showing() const { return this->showing_; }
  // The image id while showing() (animations and bitmaps alike).
  int image() const { return this->image_; }
  // The current bitmap when image() is one: 16 rows of 16 levels (0..255,
  // perceived brightness), for the panel's set_bitmap().
  const uint8_t *rows() const { return this->levels_; }
  // Revision of the loaded bitmap (changes for the drawing 12 and the weather 16; 0 otherwise).
  int revision() const { return this->loaded_rev_; }
  // A key that changes whenever the picture's source changes (0 = clock);
  // for the panel's set_scene().
  uint32_t scene() const;
  // The transition the Worker asked for into what is shown now (kind * 4 +
  // direction, 0 = random); for the panel's set_scene().
  uint8_t transition() const { return this->transition_; }

  // Back to the clock now, and tell the Worker (POST /reset).
  void dismiss();
  // Immediately show a local firmware animation (e.g. from gamepad L1/R1)
  // without waiting for the next Worker poll; bumps epoch_ and defers polling
  // briefly so an accompanying POST /set from the host settles on the Worker.
  void show_local(int id);
  // While true (active manual gameplay), ignore Worker TTL expiry (v == 0).
  void set_hold_active(bool hold) { this->hold_active_ = hold; }

 protected:
  enum class Request : uint8_t { NONE, STATE, IMAGE, RESET };

  bool is_animation_(int id) const;
  bool is_bitmap_(int id) const;
  void resolve_();
  bool start_(Request kind);
  void finish_(bool ok);
  void teardown_();
  void on_state_(const std::string &body);
  void on_image_(const std::string &body);
  static void dns_found_(const char *name, const ip_addr_t *addr, void *arg);

  // Config
  std::string host_;
  uint16_t port_{80};
  std::string user_agent_{"esphome"};
  uint32_t poll_interval_{5000};
  uint32_t timeout_{3000};
  int max_image_{15};
  std::vector<int> animations_;
  std::vector<int> disabled_;

  // Shown
  bool showing_{false};
  int image_{0};
  uint8_t levels_[256]{};
  int loaded_id_{0};
  int loaded_rev_{-1};
  uint8_t transition_{0};

  // Wanted (from the last /state)
  int wanted_id_{0};
  int wanted_rev_{0};
  uint8_t wanted_transition_{0};
  bool need_fetch_{false};
  uint8_t fetch_tries_{0};
  uint32_t next_fetch_{0};
  uint32_t next_poll_{0};
  bool reset_pending_{false};
  uint8_t reset_tries_{0};
  // Bumped by dismiss()/show_local(): answers to requests started before it are stale.
  uint32_t epoch_{0};
  bool hold_active_{false};

  // DNS
  ip_addr_t ip_{};
  bool have_ip_{false};
  bool resolving_{false};
  uint32_t next_dns_{0};  // when to look the host up (again)
  uint8_t failures_{0};

  // The request in flight
  AsyncClient *client_{nullptr};
  Request kind_{Request::NONE};
  uint32_t started_{0};
  uint32_t request_epoch_{0};
  std::string request_;
  std::string rx_;
  // Set from lwIP callbacks, read in loop()
  volatile bool connected_{false};
  volatile bool done_{false};
  volatile bool overflow_{false};

  // A client given up on while its connect was still pending. ESPAsyncTCP
  // hands lwIP the pcb with `this` as callback argument in connect(), but
  // remembers the pcb only once connected: deleted before that, its
  // destructor closes nothing, and the SYN-ACK or the connect timeout later
  // calls into freed memory (that was a Hardware WDT reset, Dec 2026). So it
  // is parked until lwIP reports back, then deleted in loop().
  struct Parked {
    AsyncClient *client{nullptr};
    volatile bool settled{false};
  };
  static constexpr uint8_t MAX_PARKED = 2;
  Parked parked_[MAX_PARKED];
  Parked *free_slot_();
  void reap_();
};

}  // namespace worker_sync
}  // namespace esphome
