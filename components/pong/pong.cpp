#include "pong.h"

#include <cmath>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace pong {

static const char *const TAG = "pong";

static void splat_pixel(obegraensad_panel::Canvas &canvas, float fx, float fy, uint8_t peak) {
  const int x0 = static_cast<int>(floorf(fx));
  const int y0 = static_cast<int>(floorf(fy));
  const float rx = fx - static_cast<float>(x0);
  const float ry = fy - static_cast<float>(y0);
  const float wx[2] = {1.0f - rx, rx};
  const float wy[2] = {1.0f - ry, ry};
  for (int dy = 0; dy < 2; dy++) {
    for (int dx = 0; dx < 2; dx++) {
      const float w = wx[dx] * wy[dy];
      if (w < 0.04f)
        continue;
      const int v = static_cast<int>(static_cast<float>(peak) * w + 0.5f);
      if (v > 0)
        canvas.set_max(x0 + dx, y0 + dy, static_cast<uint8_t>(v > 255 ? 255 : v));
    }
  }
}

static float clamp_paddle(float y) {
  const float lo = 1.0f + 1.9f;  // row 0 reserved for score pips
  const float hi = 15.0f - 1.9f;
  if (y < lo)
    return lo;
  if (y > hi)
    return hi;
  return y;
}

static float random_ai_err() { return static_cast<float>(static_cast<int>(random_uint32() % 27) - 13) * 0.1f; }

void Pong::setup() { this->new_match_(); }

void Pong::dump_config() { ESP_LOGCONFIG(TAG, "Pong (1P/2P)"); }

void Pong::new_match_() {
  const uint32_t now = millis();
  this->score_p1_ = 0;
  this->score_p2_ = 0;
  this->p1_y_ = 8.0f;
  this->p2_y_ = 8.0f;
  this->p1_flash_ = 0;
  this->p2_flash_ = 0;
  this->win_until_ms_ = 0;
  this->winner_ = 0;
  this->last_step_ms_ = now;
  this->start_serve_((random_uint32() & 1u) ? 1 : -1, now);
}

void Pong::start_serve_(int dir, uint32_t now) {
  this->bx_ = 7.5f;
  this->by_ = 8.0f;
  this->bvx_ = 0.0f;
  this->bvy_ = 0.0f;
  this->trail_n_ = 0;
  this->serving_ = true;
  this->serve_dir_ = static_cast<int8_t>(dir >= 0 ? 1 : -1);
  this->serve_until_ms_ = now + 650u;
  this->ai_err_p1_ = random_ai_err();
  this->ai_err_p2_ = random_ai_err();
}

void Pong::launch_ball_() {
  this->serving_ = false;
  const float sp = 7.8f;
  const float ang = (static_cast<float>(random_uint32() % 100) / 100.0f - 0.5f) * 1.1f;
  this->bvx_ = static_cast<float>(this->serve_dir_) * cosf(ang) * sp;
  this->bvy_ = sinf(ang) * sp;
}

void Pong::on_input(Input action) {
  const uint32_t now = millis();
  switch (action) {
    case Input::P1_UP:
    case Input::P1_DOWN: {
      this->p1_manual_ = true;
      this->p1_last_input_ms_ = now;
      const int8_t d = action == Input::P1_UP ? -1 : 1;
      this->p1_dir_ = d;
      this->p1_hold_until_ = now + MOVE_HOLD_MS;
      this->p1_y_ = clamp_paddle(this->p1_y_ + static_cast<float>(d) * 0.45f);
      break;
    }
    case Input::P2_UP:
    case Input::P2_DOWN: {
      this->p2_manual_ = true;
      this->p2_last_input_ms_ = now;
      const int8_t d = action == Input::P2_UP ? -1 : 1;
      this->p2_dir_ = d;
      this->p2_hold_until_ = now + MOVE_HOLD_MS;
      this->p2_y_ = clamp_paddle(this->p2_y_ + static_cast<float>(d) * 0.45f);
      break;
    }
    case Input::ACTION:
      this->p1_manual_ = true;
      this->p1_last_input_ms_ = now;
      if (this->serving_ && this->win_until_ms_ == 0u)
        this->launch_ball_();
      break;
    case Input::RESTART:
      this->p1_manual_ = true;
      this->p1_last_input_ms_ = now;
      this->new_match_();
      break;
    case Input::KEEPALIVE:
      if (this->p1_manual_)
        this->p1_last_input_ms_ = now;
      if (this->p2_manual_)
        this->p2_last_input_ms_ = now;
      if (!this->p1_manual_ && !this->p2_manual_) {
        this->p1_manual_ = true;
        this->p1_last_input_ms_ = now;
      }
      break;
  }
}

void Pong::update_paddle_(float &py, bool &manual, uint32_t last_in, int8_t &dir, uint32_t hold_until, float ai_err,
                          bool is_left, uint32_t now, float dt) {
  if (manual && static_cast<int32_t>(now - last_in) >= static_cast<int32_t>(MANUAL_TIMEOUT_MS)) {
    manual = false;
    dir = 0;
  }
  if (manual) {
    if (dir != 0 && static_cast<int32_t>(hold_until - now) > 0) {
      py = clamp_paddle(py + static_cast<float>(dir) * 13.0f * dt);
    } else {
      dir = 0;
    }
    return;
  }
  // AI paddle: tracks ball when approaching, drifts calmly toward center otherwise.
  const bool approaching = is_left ? (this->bvx_ < 0.0f) : (this->bvx_ > 0.0f);
  const float target = approaching ? (this->by_ + ai_err) : 8.0f;
  const float diff = target - py;
  const float max_step = (approaching ? 9.6f : 4.5f) * dt;
  if (diff > max_step)
    py += max_step;
  else if (diff < -max_step)
    py -= max_step;
  else
    py = target;
  py = clamp_paddle(py);
}

void Pong::step_(uint32_t now) {
  if (this->p1_flash_ > 0)
    this->p1_flash_ = this->p1_flash_ > 28 ? static_cast<uint8_t>(this->p1_flash_ - 28) : 0u;
  if (this->p2_flash_ > 0)
    this->p2_flash_ = this->p2_flash_ > 28 ? static_cast<uint8_t>(this->p2_flash_ - 28) : 0u;

  const float dt = static_cast<float>(STEP_MS) * 0.001f;
  this->update_paddle_(this->p1_y_, this->p1_manual_, this->p1_last_input_ms_, this->p1_dir_, this->p1_hold_until_,
                       this->ai_err_p1_, true, now, dt);
  this->update_paddle_(this->p2_y_, this->p2_manual_, this->p2_last_input_ms_, this->p2_dir_, this->p2_hold_until_,
                       this->ai_err_p2_, false, now, dt);

  if (this->win_until_ms_ != 0u) {
    if (static_cast<int32_t>(now - this->win_until_ms_) >= 0)
      this->new_match_();
    return;
  }

  if (this->serving_) {
    if (static_cast<int32_t>(now - this->serve_until_ms_) >= 0)
      this->launch_ball_();
    return;
  }

  this->trail_tick_++;
  if ((this->trail_tick_ & 1u) == 0u) {
    for (int k = TRAIL_LEN - 1; k > 0; k--) {
      this->tx_[k] = this->tx_[k - 1];
      this->ty_[k] = this->ty_[k - 1];
    }
    this->tx_[0] = this->bx_;
    this->ty_[0] = this->by_;
    if (this->trail_n_ < TRAIL_LEN)
      this->trail_n_++;
  }

  this->bx_ += this->bvx_ * dt;
  this->by_ += this->bvy_ * dt;

  // Top (y = 1, below score bar) and bottom (y = 15) walls.
  if (this->by_ < 1.0f) {
    this->by_ = 2.0f - this->by_;
    this->bvy_ = fabsf(this->bvy_);
  } else if (this->by_ > 15.0f) {
    this->by_ = 30.0f - this->by_;
    this->bvy_ = -fabsf(this->bvy_);
  }

  // Left paddle bounce (x = 0..1).
  if (this->bvx_ < 0.0f && this->bx_ <= 1.15f && fabsf(this->by_ - this->p1_y_) <= PADDLE_HALF + 0.65f) {
    this->bx_ = 1.15f;
    float rel = (this->by_ - this->p1_y_) / (PADDLE_HALF + 0.5f);
    if (rel < -1.0f)
      rel = -1.0f;
    if (rel > 1.0f)
      rel = 1.0f;
    float sp = sqrtf(this->bvx_ * this->bvx_ + this->bvy_ * this->bvy_) + 0.35f;
    if (sp > 13.5f)
      sp = 13.5f;
    const float ang = rel * 1.05f;
    this->bvx_ = cosf(ang) * sp;
    this->bvy_ = sinf(ang) * sp;
    this->p1_flash_ = 255;
    this->ai_err_p2_ = random_ai_err();
  }

  // Right paddle bounce (x = 14..15).
  if (this->bvx_ > 0.0f && this->bx_ >= 13.85f && fabsf(this->by_ - this->p2_y_) <= PADDLE_HALF + 0.65f) {
    this->bx_ = 13.85f;
    float rel = (this->by_ - this->p2_y_) / (PADDLE_HALF + 0.5f);
    if (rel < -1.0f)
      rel = -1.0f;
    if (rel > 1.0f)
      rel = 1.0f;
    float sp = sqrtf(this->bvx_ * this->bvx_ + this->bvy_ * this->bvy_) + 0.35f;
    if (sp > 13.5f)
      sp = 13.5f;
    const float ang = rel * 1.05f;
    this->bvx_ = -cosf(ang) * sp;
    this->bvy_ = sinf(ang) * sp;
    this->p2_flash_ = 255;
    this->ai_err_p1_ = random_ai_err();
  }

  // Score check.
  if (this->bx_ < -0.4f) {
    this->score_p2_++;
    if (this->score_p2_ >= WIN_SCORE) {
      this->winner_ = 2;
      this->win_until_ms_ = now + 1100u;
    } else {
      this->start_serve_(1, now);
    }
  } else if (this->bx_ > 15.4f) {
    this->score_p1_++;
    if (this->score_p1_ >= WIN_SCORE) {
      this->winner_ = 1;
      this->win_until_ms_ = now + 1100u;
    } else {
      this->start_serve_(-1, now);
    }
  }
}

void Pong::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  if (now - this->last_step_ms_ > 500u)
    this->last_step_ms_ = now;
  int steps = 0;
  while (now - this->last_step_ms_ >= STEP_MS && steps < 4) {
    this->last_step_ms_ += STEP_MS;
    this->step_(this->last_step_ms_);
    steps++;
  }

  // 1. Dim dotted center net.
  for (int y = 2; y < H; y += 2)
    canvas.set_max(7, y, 26);

  // 2. Top-row score pips (blink winner during match-over celebration).
  const bool blink_on = ((now / 120u) & 1u) != 0u;
  const uint8_t s1_lvl = (this->win_until_ms_ != 0u && this->winner_ == 1) ? (blink_on ? 255u : 40u) : 72u;
  const uint8_t s2_lvl = (this->win_until_ms_ != 0u && this->winner_ == 2) ? (blink_on ? 255u : 40u) : 72u;
  for (uint8_t i = 0; i < this->score_p1_ && i < WIN_SCORE; i++)
    canvas.set_max(1 + i, 0, s1_lvl);
  for (uint8_t i = 0; i < this->score_p2_ && i < WIN_SCORE; i++)
    canvas.set_max(14 - i, 0, s2_lvl);

  // 3. Anti-aliased paddles.
  auto draw_paddle = [&](int col, float py, uint8_t flash) {
    const float top = py - PADDLE_HALF;
    const float bot = py + PADDLE_HALF;
    const uint8_t lvl = static_cast<uint8_t>(225u + (((255u - 225u) * flash) >> 8));
    for (int y = 1; y < H; y++) {
      const float lo = fmaxf(static_cast<float>(y) - 0.5f, top);
      const float hi = fminf(static_cast<float>(y) + 0.5f, bot);
      const float cov = hi - lo;
      if (cov > 0.04f) {
        const int v = static_cast<int>(static_cast<float>(lvl) * (cov > 1.0f ? 1.0f : cov) + 0.5f);
        if (v > 0)
          canvas.set_max(col, y, static_cast<uint8_t>(v > 255 ? 255 : v));
      }
    }
  };
  draw_paddle(0, this->p1_y_, this->p1_flash_);
  draw_paddle(W - 1, this->p2_y_, this->p2_flash_);

  // 4. Ball + comet tail (hidden during win celebration).
  if (this->win_until_ms_ == 0u) {
    static constexpr uint8_t TRAIL_SHADE[TRAIL_LEN] = {155, 100, 58, 30, 14};
    for (int k = this->trail_n_ - 1; k >= 0; k--)
      splat_pixel(canvas, this->tx_[k], this->ty_[k], TRAIL_SHADE[k]);
    splat_pixel(canvas, this->bx_, this->by_, 255);
  }
}

}  // namespace pong
}  // namespace esphome
