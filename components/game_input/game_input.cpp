#include "game_input.h"

#include <lwip/pbuf.h>

#include "esphome/components/network/util.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace game_input {

static const char *const TAG = "game_input";

void GameInput::dump_config() {
  ESP_LOGCONFIG(TAG, "Game input (UDP):");
  ESP_LOGCONFIG(TAG, "  Port: %u", this->port_);
}

void GameInput::exit_manual() {
  if (this->tetris_ != nullptr)
    this->tetris_->exit_manual();
  if (this->snake_ != nullptr)
    this->snake_->exit_manual();
  if (this->worker_ != nullptr)
    this->worker_->set_hold_active(false);
}

void GameInput::s_recv_(void *arg, struct udp_pcb * /*pcb*/, struct pbuf *p, const ip_addr_t * /*addr*/,
                        u16_t /*port*/) {
  if (p == nullptr)
    return;
  auto *self = static_cast<GameInput *>(arg);
  if (p->tot_len >= PACKET_LEN) {
    uint8_t buf[PACKET_LEN];
    if (pbuf_copy_partial(p, buf, PACKET_LEN, 0) == PACKET_LEN && buf[0] == MAGIC0 && buf[1] == MAGIC1 &&
        buf[2] == PROTOCOL_VERSION) {
      const uint8_t next = static_cast<uint8_t>((self->head_ + 1u) & QUEUE_MASK);
      if (next != self->tail_) {
        self->queue_[self->head_].action = buf[3];
        self->queue_[self->head_].seq = static_cast<uint16_t>(buf[4] | (static_cast<uint16_t>(buf[5]) << 8));
        self->head_ = next;
      }
    }
  }
  pbuf_free(p);
}

void GameInput::bind_() {
  if (this->bound_)
    return;
  struct udp_pcb *pcb = udp_new();
  if (pcb == nullptr) {
    ESP_LOGW(TAG, "udp_new() failed, will retry");
    this->next_bind_retry_ = millis() + 2000u;
    return;
  }
  const err_t err = udp_bind(pcb, IP_ADDR_ANY, this->port_);
  if (err != ERR_OK) {
    ESP_LOGW(TAG, "udp_bind(%u) failed (%d), will retry", this->port_, (int) err);
    udp_remove(pcb);
    this->next_bind_retry_ = millis() + 2000u;
    return;
  }
  udp_recv(pcb, &GameInput::s_recv_, this);
  this->pcb_ = pcb;
  this->bound_ = true;
  ESP_LOGI(TAG, "Listening for controller UDP on port %u", this->port_);
}

bool GameInput::is_duplicate_(uint16_t seq, uint32_t now) {
  for (auto &s : this->seen_) {
    if (s.valid && s.seq == seq && (now - s.ms) < DEDUP_WINDOW_MS)
      return true;
  }
  this->seen_[this->seen_pos_] = {seq, now, true};
  this->seen_pos_ = static_cast<uint8_t>((this->seen_pos_ + 1u) % DEDUP_SLOTS);
  return false;
}

void GameInput::dispatch_(Action action) {
  if (this->worker_ == nullptr)
    return;

  switch (action) {
    case Action::SELECT_TETRIS:
      if (this->snake_ != nullptr)
        this->snake_->exit_manual();
      this->worker_->show_local(TETRIS_IMAGE_ID);
      if (this->tetris_ != nullptr)
        this->tetris_->on_input(tetris::Tetris::Input::KEEPALIVE);
      return;

    case Action::SELECT_SNAKE:
      if (this->tetris_ != nullptr)
        this->tetris_->exit_manual();
      this->worker_->show_local(SNAKE_IMAGE_ID);
      if (this->snake_ != nullptr)
        this->snake_->on_input(snake::SnakeGame::Input::KEEPALIVE);
      return;

    case Action::SELECT_CLOCK:
      this->exit_manual();
      this->worker_->dismiss();
      return;

    default:
      break;
  }

  if (!this->worker_->showing())
    return;

  const int img = this->worker_->image();
  if (img == TETRIS_IMAGE_ID && this->tetris_ != nullptr) {
    switch (action) {
      case Action::LEFT:
        this->tetris_->on_input(tetris::Tetris::Input::LEFT);
        break;
      case Action::RIGHT:
        this->tetris_->on_input(tetris::Tetris::Input::RIGHT);
        break;
      case Action::DOWN:
        this->tetris_->on_input(tetris::Tetris::Input::DOWN);
        break;
      case Action::UP:
      case Action::HARD_DROP:
        this->tetris_->on_input(tetris::Tetris::Input::HARD_DROP);
        break;
      case Action::ROTATE_CW:
        this->tetris_->on_input(tetris::Tetris::Input::ROTATE_CW);
        break;
      case Action::ROTATE_CCW:
        this->tetris_->on_input(tetris::Tetris::Input::ROTATE_CCW);
        break;
      case Action::RESTART:
        this->tetris_->on_input(tetris::Tetris::Input::RESTART);
        break;
      case Action::KEEPALIVE:
        this->tetris_->on_input(tetris::Tetris::Input::KEEPALIVE);
        break;
      default:
        break;
    }
  } else if (img == SNAKE_IMAGE_ID && this->snake_ != nullptr) {
    switch (action) {
      case Action::UP:
        this->snake_->on_input(snake::SnakeGame::Input::UP);
        break;
      case Action::RIGHT:
        this->snake_->on_input(snake::SnakeGame::Input::RIGHT);
        break;
      case Action::DOWN:
        this->snake_->on_input(snake::SnakeGame::Input::DOWN);
        break;
      case Action::LEFT:
        this->snake_->on_input(snake::SnakeGame::Input::LEFT);
        break;
      case Action::RESTART:
        this->snake_->on_input(snake::SnakeGame::Input::RESTART);
        break;
      case Action::KEEPALIVE:
        this->snake_->on_input(snake::SnakeGame::Input::KEEPALIVE);
        break;
      default:
        break;
    }
  }
}

void GameInput::loop() {
  const uint32_t now = millis();
  if (!this->bound_) {
    if (network::is_connected() && static_cast<int32_t>(now - this->next_bind_retry_) >= 0)
      this->bind_();
    return;
  }

  while (this->tail_ != this->head_) {
    const Event ev = this->queue_[this->tail_];
    this->tail_ = static_cast<uint8_t>((this->tail_ + 1u) & QUEUE_MASK);
    if (!this->is_duplicate_(ev.seq, now))
      this->dispatch_(static_cast<Action>(ev.action));
  }

  if (this->worker_ != nullptr) {
    const bool playing =
        (this->tetris_ != nullptr && this->tetris_->is_manual()) ||
        (this->snake_ != nullptr && this->snake_->is_manual());
    this->worker_->set_hold_active(playing);
  }
}

}  // namespace game_input
}  // namespace esphome
