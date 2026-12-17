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
  if (this->breakout_ != nullptr)
    this->breakout_->exit_manual();
  if (this->pong_ != nullptr)
    this->pong_->exit_manual();
  if (this->cave_flyer_ != nullptr)
    this->cave_flyer_->exit_manual();
  if (this->invaders_ != nullptr)
    this->invaders_->exit_manual();
  if (this->game_2048_ != nullptr)
    this->game_2048_->exit_manual();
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

void GameInput::select_game_(int img_id) {
  this->exit_manual();
  this->worker_->show_local(img_id);
  switch (img_id) {
    case TETRIS_IMAGE_ID:
      if (this->tetris_ != nullptr)
        this->tetris_->on_input(tetris::Tetris::Input::KEEPALIVE);
      break;
    case SNAKE_IMAGE_ID:
      if (this->snake_ != nullptr)
        this->snake_->on_input(snake::SnakeGame::Input::KEEPALIVE);
      break;
    case BREAKOUT_IMAGE_ID:
      if (this->breakout_ != nullptr)
        this->breakout_->on_input(breakout::Breakout::Input::KEEPALIVE);
      break;
    case PONG_IMAGE_ID:
      if (this->pong_ != nullptr)
        this->pong_->on_input(pong::Pong::Input::KEEPALIVE);
      break;
    case CAVE_FLYER_IMAGE_ID:
      if (this->cave_flyer_ != nullptr)
        this->cave_flyer_->on_input(cave_flyer::CaveFlyer::Input::KEEPALIVE);
      break;
    case INVADERS_IMAGE_ID:
      if (this->invaders_ != nullptr)
        this->invaders_->on_input(invaders::SpaceInvaders::Input::KEEPALIVE);
      break;
    case GAME_2048_IMAGE_ID:
      if (this->game_2048_ != nullptr)
        this->game_2048_->on_input(game_2048::Game2048::Input::KEEPALIVE);
      break;
    default:
      break;
  }
}

void GameInput::dispatch_(Action action) {
  if (this->worker_ == nullptr)
    return;

  switch (action) {
    case Action::SELECT_TETRIS:
      this->select_game_(TETRIS_IMAGE_ID);
      return;
    case Action::SELECT_SNAKE:
      this->select_game_(SNAKE_IMAGE_ID);
      return;
    case Action::SELECT_BREAKOUT:
      this->select_game_(BREAKOUT_IMAGE_ID);
      return;
    case Action::SELECT_PONG:
      this->select_game_(PONG_IMAGE_ID);
      return;
    case Action::SELECT_CAVE_FLYER:
      this->select_game_(CAVE_FLYER_IMAGE_ID);
      return;
    case Action::SELECT_INVADERS:
      this->select_game_(INVADERS_IMAGE_ID);
      return;
    case Action::SELECT_2048:
      this->select_game_(GAME_2048_IMAGE_ID);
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

  switch (this->worker_->image()) {
    case TETRIS_IMAGE_ID:
      if (this->tetris_ == nullptr)
        return;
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
        case Action::UP_HOLD:
          this->tetris_->on_input(tetris::Tetris::Input::KEEPALIVE);
          break;
        default:
          break;
      }
      break;

    case SNAKE_IMAGE_ID:
      if (this->snake_ == nullptr)
        return;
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
        case Action::UP_HOLD:
          this->snake_->on_input(snake::SnakeGame::Input::KEEPALIVE);
          break;
        default:
          break;
      }
      break;

    case BREAKOUT_IMAGE_ID:
      if (this->breakout_ == nullptr)
        return;
      switch (action) {
        case Action::LEFT:
          this->breakout_->on_input(breakout::Breakout::Input::LEFT);
          break;
        case Action::RIGHT:
          this->breakout_->on_input(breakout::Breakout::Input::RIGHT);
          break;
        case Action::ROTATE_CW:
        case Action::UP:
        case Action::HARD_DROP:
          this->breakout_->on_input(breakout::Breakout::Input::ACTION);
          break;
        case Action::RESTART:
          this->breakout_->on_input(breakout::Breakout::Input::RESTART);
          break;
        case Action::KEEPALIVE:
        case Action::UP_HOLD:
          this->breakout_->on_input(breakout::Breakout::Input::KEEPALIVE);
          break;
        default:
          break;
      }
      break;

    case PONG_IMAGE_ID:
      if (this->pong_ == nullptr)
        return;
      switch (action) {
        case Action::UP:
        case Action::UP_HOLD:
          this->pong_->on_input(pong::Pong::Input::P1_UP);
          break;
        case Action::DOWN:
          this->pong_->on_input(pong::Pong::Input::P1_DOWN);
          break;
        case Action::P2_UP:
          this->pong_->on_input(pong::Pong::Input::P2_UP);
          break;
        case Action::P2_DOWN:
          this->pong_->on_input(pong::Pong::Input::P2_DOWN);
          break;
        case Action::ROTATE_CW:
        case Action::HARD_DROP:
          this->pong_->on_input(pong::Pong::Input::ACTION);
          break;
        case Action::RESTART:
          this->pong_->on_input(pong::Pong::Input::RESTART);
          break;
        case Action::KEEPALIVE:
          this->pong_->on_input(pong::Pong::Input::KEEPALIVE);
          break;
        default:
          break;
      }
      break;

    case CAVE_FLYER_IMAGE_ID:
      if (this->cave_flyer_ == nullptr)
        return;
      switch (action) {
        case Action::UP:
        case Action::ROTATE_CW:
        case Action::HARD_DROP:
          this->cave_flyer_->on_input(cave_flyer::CaveFlyer::Input::FLAP);
          break;
        case Action::RESTART:
          this->cave_flyer_->on_input(cave_flyer::CaveFlyer::Input::RESTART);
          break;
        case Action::KEEPALIVE:
        case Action::UP_HOLD:
          this->cave_flyer_->on_input(cave_flyer::CaveFlyer::Input::KEEPALIVE);
          break;
        default:
          break;
      }
      break;

    case INVADERS_IMAGE_ID:
      if (this->invaders_ == nullptr)
        return;
      switch (action) {
        case Action::LEFT:
          this->invaders_->on_input(invaders::SpaceInvaders::Input::LEFT);
          break;
        case Action::RIGHT:
          this->invaders_->on_input(invaders::SpaceInvaders::Input::RIGHT);
          break;
        case Action::UP:
        case Action::ROTATE_CW:
        case Action::HARD_DROP:
          this->invaders_->on_input(invaders::SpaceInvaders::Input::FIRE);
          break;
        case Action::RESTART:
          this->invaders_->on_input(invaders::SpaceInvaders::Input::RESTART);
          break;
        case Action::KEEPALIVE:
        case Action::UP_HOLD:
          this->invaders_->on_input(invaders::SpaceInvaders::Input::KEEPALIVE);
          break;
        default:
          break;
      }
      break;

    case GAME_2048_IMAGE_ID:
      if (this->game_2048_ == nullptr)
        return;
      switch (action) {
        case Action::UP:
          this->game_2048_->on_input(game_2048::Game2048::Input::UP);
          break;
        case Action::RIGHT:
          this->game_2048_->on_input(game_2048::Game2048::Input::RIGHT);
          break;
        case Action::DOWN:
          this->game_2048_->on_input(game_2048::Game2048::Input::DOWN);
          break;
        case Action::LEFT:
          this->game_2048_->on_input(game_2048::Game2048::Input::LEFT);
          break;
        case Action::RESTART:
          this->game_2048_->on_input(game_2048::Game2048::Input::RESTART);
          break;
        case Action::KEEPALIVE:
        case Action::UP_HOLD:
          this->game_2048_->on_input(game_2048::Game2048::Input::KEEPALIVE);
          break;
        default:
          break;
      }
      break;

    default:
      break;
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
        (this->snake_ != nullptr && this->snake_->is_manual()) ||
        (this->breakout_ != nullptr && this->breakout_->is_manual()) ||
        (this->pong_ != nullptr && this->pong_->is_manual()) ||
        (this->cave_flyer_ != nullptr && this->cave_flyer_->is_manual()) ||
        (this->invaders_ != nullptr && this->invaders_->is_manual()) ||
        (this->game_2048_ != nullptr && this->game_2048_->is_manual());
    this->worker_->set_hold_active(playing);
  }
}

}  // namespace game_input
}  // namespace esphome
