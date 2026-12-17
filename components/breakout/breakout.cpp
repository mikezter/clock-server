#include "breakout.h"

#include <cmath>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace breakout {

static const char *const TAG = "breakout";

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

static uint8_t brick_base_shade(uint8_t hp) {
  if (hp >= 3)
    return 210;
  if (hp == 2)
    return 145;
  if (hp == 1)
    return 85;
  return 0;
}

void Breakout::setup() { this->new_game_(); }

void Breakout::dump_config() { ESP_LOGCONFIG(TAG, "Breakout"); }

void Breakout::new_game_() {
  const uint32_t now = millis();
  this->lives_ = 3;
  this->wave_ = 1;
  this->paddle_x_ = 7.5f;
  this->paddle_flash_ = 0;
  this->wide_until_ms_ = 0;
  this->pu_active_ = false;
  this->pause_until_ms_ = 0;
  this->wave_clear_pending_ = false;
  this->last_step_ms_ = now;
  this->build_wave_();
  this->reset_serve_(now);
}

void Breakout::build_wave_() {
  memset(this->flash_, 0, sizeof(this->flash_));
  for (int r = 0; r < BRICK_ROWS; r++) {
    const uint8_t hp = (r == 0) ? 3u : (r == 1 ? 2u : 1u);
    for (int c = 0; c < W; c++) {
      this->hp_[r][c] = hp;
    }
  }
}

void Breakout::reset_serve_(uint32_t now) {
  for (auto &b : this->balls_)
    b.active = false;
  this->balls_[0].active = true;
  this->balls_[0].x = this->paddle_x_;
  this->balls_[0].y = 13.8f;
  this->balls_[0].vx = 0.0f;
  this->balls_[0].vy = 0.0f;
  this->balls_[0].trail_n = 0;
  this->serving_ = true;
  this->serve_ms_ = now;
  this->pu_active_ = false;
  this->ai_err_ = static_cast<float>(static_cast<int>(random_uint32() % 23) - 11) * 0.1f;
}

void Breakout::launch_ball_() {
  if (!this->serving_)
    return;
  this->serving_ = false;
  const float speed = 7.8f + static_cast<float>(this->wave_ > 5 ? 5 : this->wave_ - 1) * 0.65f;
  const float angle = (static_cast<float>(random_uint32() % 100) / 100.0f - 0.5f) * 1.1f;
  this->balls_[0].vx = sinf(angle) * speed;
  if (fabsf(this->balls_[0].vx) < 1.8f)
    this->balls_[0].vx = (this->balls_[0].vx < 0.0f ? -2.2f : 2.2f);
  this->balls_[0].vy = -cosf(angle) * speed;
}

void Breakout::spawn_multiball_() {
  int src = -1;
  for (int i = 0; i < MAX_BALLS; i++) {
    if (this->balls_[i].active) {
      src = i;
      break;
    }
  }
  if (src < 0)
    return;
  const float sp = sqrtf(this->balls_[src].vx * this->balls_[src].vx + this->balls_[src].vy * this->balls_[src].vy);
  const float base_sp = sp < 6.0f ? 8.0f : sp;
  for (int i = 0; i < MAX_BALLS; i++) {
    if (this->balls_[i].active)
      continue;
    this->balls_[i] = this->balls_[src];
    this->balls_[i].trail_n = 0;
    const float ang = (i % 2 == 0 ? 0.42f : -0.42f);
    const float ca = cosf(ang), sa = sinf(ang);
    float nvx = this->balls_[src].vx * ca - this->balls_[src].vy * sa;
    float nvy = this->balls_[src].vx * sa + this->balls_[src].vy * ca;
    if (fabsf(nvy) < 2.8f)
      nvy = nvy < 0.0f ? -3.2f : 3.2f;
    const float nlen = sqrtf(nvx * nvx + nvy * nvy);
    this->balls_[i].vx = (nvx / nlen) * base_sp;
    this->balls_[i].vy = (nvy / nlen) * base_sp;
  }
}

float Breakout::paddle_half_w_(uint32_t now) const {
  return (this->wide_until_ms_ != 0u && static_cast<int32_t>(this->wide_until_ms_ - now) > 0) ? 2.8f : 1.9f;
}

float Breakout::ai_target_x_() const {
  // Prioritize falling powerup if no ball is dangerously low.
  const Ball *best = nullptr;
  for (const auto &b : this->balls_) {
    if (!b.active)
      continue;
    if (best == nullptr || (b.vy > 0.0f && (best->vy <= 0.0f || b.y > best->y)))
      best = &b;
  }
  if (this->pu_active_ && (best == nullptr || best->vy < 0.0f || best->y < 8.0f))
    return this->pu_x_;
  if (best == nullptr)
    return 7.5f;
  if (best->vy <= 0.0f)
    return best->x * 0.55f + 7.5f * 0.45f;
  // Predict bounce X on y = 14.0 with wall reflections.
  const float t = (14.0f - best->y) / best->vy;
  float px = best->x + best->vx * t;
  for (int iter = 0; iter < 4; iter++) {
    if (px < 0.5f)
      px = 1.0f - px;
    else if (px > 14.5f)
      px = 29.0f - px;
    else
      break;
  }
  return px + this->ai_err_;
}

void Breakout::on_input(Input action) {
  const uint32_t now = millis();
  this->last_input_ms_ = now;
  this->manual_ = true;

  switch (action) {
    case Input::LEFT:
    case Input::RIGHT: {
      const int8_t d = action == Input::LEFT ? -1 : 1;
      this->move_dir_ = d;
      this->move_until_ms_ = now + MOVE_HOLD_MS;
      const float hw = this->paddle_half_w_(now);
      this->paddle_x_ += static_cast<float>(d) * 0.45f;
      if (this->paddle_x_ < hw)
        this->paddle_x_ = hw;
      if (this->paddle_x_ > static_cast<float>(W) - 1.0f - hw)
        this->paddle_x_ = static_cast<float>(W) - 1.0f - hw;
      break;
    }
    case Input::ACTION:
      if (this->serving_)
        this->launch_ball_();
      break;
    case Input::RESTART:
      this->new_game_();
      break;
    case Input::KEEPALIVE:
      break;
  }
}

void Breakout::step_(uint32_t now) {
  if (this->manual_ && static_cast<int32_t>(now - this->last_input_ms_) >= static_cast<int32_t>(MANUAL_TIMEOUT_MS)) {
    this->manual_ = false;
    this->move_dir_ = 0;
  }

  // Decay brick & paddle hit flashes.
  for (int r = 0; r < BRICK_ROWS; r++) {
    for (int c = 0; c < W; c++) {
      if (this->flash_[r][c] > 0)
        this->flash_[r][c] = this->flash_[r][c] > 20 ? static_cast<uint8_t>(this->flash_[r][c] - 20) : 0u;
    }
  }
  if (this->paddle_flash_ > 0)
    this->paddle_flash_ = this->paddle_flash_ > 28 ? static_cast<uint8_t>(this->paddle_flash_ - 28) : 0u;

  if (this->pause_until_ms_ != 0u) {
    if (static_cast<int32_t>(now - this->pause_until_ms_) < 0)
      return;
    this->pause_until_ms_ = 0u;
    if (this->wave_clear_pending_) {
      this->wave_clear_pending_ = false;
      this->wave_++;
      this->build_wave_();
      this->reset_serve_(now);
    } else if (this->lives_ == 0) {
      this->new_game_();
    } else {
      this->reset_serve_(now);
    }
    return;
  }

  const float dt = static_cast<float>(STEP_MS) * 0.001f;
  const float hw = this->paddle_half_w_(now);

  // Move paddle (manual smooth glide or AI tracking).
  if (this->manual_) {
    if (this->move_dir_ != 0 && static_cast<int32_t>(this->move_until_ms_ - now) > 0) {
      this->paddle_x_ += static_cast<float>(this->move_dir_) * 13.5f * dt;
    } else {
      this->move_dir_ = 0;
    }
  } else {
    const float target = this->ai_target_x_();
    const float diff = target - this->paddle_x_;
    const float max_step = 11.5f * dt;
    if (diff > max_step)
      this->paddle_x_ += max_step;
    else if (diff < -max_step)
      this->paddle_x_ -= max_step;
    else
      this->paddle_x_ = target;
  }
  if (this->paddle_x_ < hw)
    this->paddle_x_ = hw;
  if (this->paddle_x_ > static_cast<float>(W) - 1.0f - hw)
    this->paddle_x_ = static_cast<float>(W) - 1.0f - hw;

  if (this->serving_) {
    this->balls_[0].x = this->paddle_x_;
    this->balls_[0].y = 13.8f;
    if (now - this->serve_ms_ >= SERVE_AUTO_MS)
      this->launch_ball_();
    return;
  }

  // Update falling powerup.
  if (this->pu_active_) {
    this->pu_y_ += 4.6f * dt;
    if (this->pu_y_ >= 14.3f && fabsf(this->pu_x_ - this->paddle_x_) <= hw + 0.7f) {
      this->pu_active_ = false;
      this->paddle_flash_ = 255;
      if (this->pu_multiball_) {
        this->spawn_multiball_();
      } else {
        this->wide_until_ms_ = now + WIDE_DURATION_MS;
      }
    } else if (this->pu_y_ > 15.6f) {
      this->pu_active_ = false;
    }
  }

  this->trail_tick_++;
  const bool record_trail = (this->trail_tick_ & 1u) == 0u;
  int active_balls = 0;

  for (auto &b : this->balls_) {
    if (!b.active)
      continue;
    if (record_trail) {
      for (int k = TRAIL_LEN - 1; k > 0; k--) {
        b.tx[k] = b.tx[k - 1];
        b.ty[k] = b.ty[k - 1];
      }
      b.tx[0] = b.x;
      b.ty[0] = b.y;
      if (b.trail_n < TRAIL_LEN)
        b.trail_n++;
    }

    const float prev_x = b.x;
    const float prev_y = b.y;
    b.x += b.vx * dt;
    b.y += b.vy * dt;

    // Wall bounces.
    if (b.x < 0.0f) {
      b.x = -b.x;
      b.vx = fabsf(b.vx);
    } else if (b.x > 15.0f) {
      b.x = 30.0f - b.x;
      b.vx = -fabsf(b.vx);
    }
    if (b.y < 0.0f) {
      b.y = -b.y;
      b.vy = fabsf(b.vy);
    }

    // Brick collision.
    const int cx = static_cast<int>(b.x + 0.5f);
    const int cy = static_cast<int>(b.y + 0.5f);
    if (cx >= 0 && cx < W && cy >= BRICK_Y0 && cy < BRICK_Y0 + BRICK_ROWS) {
      const int br = cy - BRICK_Y0;
      if (this->hp_[br][cx] > 0) {
        this->hp_[br][cx]--;
        this->flash_[br][cx] = 255;
        // Reflect along the axis that crossed the cell boundary.
        const int pcx = static_cast<int>(prev_x + 0.5f);
        const int pcy = static_cast<int>(prev_y + 0.5f);
        if (pcx != cx && pcy == cy) {
          b.vx = -b.vx;
          b.x = prev_x;
        } else {
          b.vy = -b.vy;
          b.y = prev_y;
        }
        // Chance to drop a powerup when a brick breaks.
        if (this->hp_[br][cx] == 0 && !this->pu_active_ && (random_uint32() % 7u) == 0u) {
          this->pu_active_ = true;
          this->pu_x_ = static_cast<float>(cx);
          this->pu_y_ = static_cast<float>(cy);
          this->pu_multiball_ = this->pu_next_multi_;
          this->pu_next_multi_ = !this->pu_next_multi_;
        }
      }
    }

    // Paddle bounce.
    if (b.vy > 0.0f && b.y >= 13.9f && prev_y < 14.6f && fabsf(b.x - this->paddle_x_) <= hw + 0.65f) {
      b.y = 13.9f;
      float rel = (b.x - this->paddle_x_) / (hw + 0.5f);
      if (rel < -1.0f)
        rel = -1.0f;
      if (rel > 1.0f)
        rel = 1.0f;
      float sp = sqrtf(b.vx * b.vx + b.vy * b.vy) + 0.18f;
      if (sp > 12.2f)
        sp = 12.2f;
      const float ang = rel * 1.12f;  // up to ~64 deg
      b.vx = sinf(ang) * sp;
      b.vy = -cosf(ang) * sp;
      if (fabsf(b.vy) < 2.8f)
        b.vy = -2.8f;
      this->paddle_flash_ = 255;
      // Pick fresh slight AI offset for next descent.
      this->ai_err_ = static_cast<float>(static_cast<int>(random_uint32() % 23) - 11) * 0.1f;
    }

    if (b.y > 15.8f) {
      b.active = false;
    } else {
      active_balls++;
    }
  }

  // Check wave clear.
  bool any_brick = false;
  for (int r = 0; r < BRICK_ROWS && !any_brick; r++) {
    for (int c = 0; c < W; c++) {
      if (this->hp_[r][c] > 0) {
        any_brick = true;
        break;
      }
    }
  }
  if (!any_brick) {
    this->wave_clear_pending_ = true;
    this->pause_until_ms_ = now + 700u;
    this->paddle_flash_ = 255;
    return;
  }

  if (active_balls == 0) {
    if (this->lives_ > 0)
      this->lives_--;
    this->pause_until_ms_ = now + 600u;
  }
}

void Breakout::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  if (now - this->last_step_ms_ > 500u)
    this->last_step_ms_ = now;
  int steps = 0;
  while (now - this->last_step_ms_ >= STEP_MS && steps < 4) {
    this->last_step_ms_ += STEP_MS;
    this->step_(this->last_step_ms_);
    steps++;
  }

  // 1. Bricks (HP gray + hit/break flash).
  for (int r = 0; r < BRICK_ROWS; r++) {
    const int y = BRICK_Y0 + r;
    for (int c = 0; c < W; c++) {
      const uint8_t base = brick_base_shade(this->hp_[r][c]);
      const uint8_t fl = this->flash_[r][c];
      uint8_t v = base;
      if (fl > 0)
        v = static_cast<uint8_t>(base + (((255u - base) * fl) >> 8));
      if (v > 0)
        canvas.set(c, y, v);
    }
  }

  // 2. Subtle lives indicator on top-left corner (row 0).
  for (uint8_t i = 0; i < this->lives_; i++)
    canvas.set_max(i, 0, 38);

  // 3. Falling powerup (blinking).
  if (this->pu_active_) {
    const uint8_t pv = ((now / 90u) & 1u) ? 255u : 155u;
    splat_pixel(canvas, this->pu_x_, this->pu_y_, pv);
  }

  // 4. Anti-aliased paddle at y = 15.
  const float hw = this->paddle_half_w_(now);
  const float left = this->paddle_x_ - hw;
  const float right = this->paddle_x_ + hw;
  const uint8_t p_level = static_cast<uint8_t>(225u + (((255u - 225u) * this->paddle_flash_) >> 8));
  for (int x = 0; x < W; x++) {
    const float lo = fmaxf(static_cast<float>(x) - 0.5f, left);
    const float hi = fminf(static_cast<float>(x) + 0.5f, right);
    const float cov = hi - lo;
    if (cov > 0.04f) {
      const int v = static_cast<int>(static_cast<float>(p_level) * (cov > 1.0f ? 1.0f : cov) + 0.5f);
      if (v > 0)
        canvas.set_max(x, H - 1, static_cast<uint8_t>(v > 255 ? 255 : v));
    }
  }

  // 5. Balls & fading comet tails.
  static constexpr uint8_t TRAIL_SHADE[TRAIL_LEN] = {150, 88, 44, 18};
  for (const auto &b : this->balls_) {
    if (!b.active)
      continue;
    for (int k = b.trail_n - 1; k >= 0; k--)
      splat_pixel(canvas, b.tx[k], b.ty[k], TRAIL_SHADE[k]);
    splat_pixel(canvas, b.x, b.y, 255);
  }
}

}  // namespace breakout
}  // namespace esphome
