#include "cave_flyer.h"

#include <cmath>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace cave_flyer {

static const char *const TAG = "cave_flyer";

static void splat_y(obegraensad_panel::Canvas &canvas, int x, float fy, uint8_t peak) {
  if (x < 0 || x >= 16)
    return;
  const int y0 = static_cast<int>(floorf(fy));
  const float ry = fy - static_cast<float>(y0);
  const int v0 = static_cast<int>(static_cast<float>(peak) * (1.0f - ry) + 0.5f);
  const int v1 = static_cast<int>(static_cast<float>(peak) * ry + 0.5f);
  if (v0 > 0)
    canvas.set_max(x, y0, static_cast<uint8_t>(v0 > 255 ? 255 : v0));
  if (v1 > 0)
    canvas.set_max(x, y0 + 1, static_cast<uint8_t>(v1 > 255 ? 255 : v1));
}

void CaveFlyer::setup() { this->new_game_(); }

void CaveFlyer::dump_config() { ESP_LOGCONFIG(TAG, "Cave Flyer"); }

void CaveFlyer::new_game_() {
  const uint32_t now = millis();
  this->scroll_x_ = 0.0f;
  this->cols_passed_ = 0;
  this->tunnel_dir_ = (random_uint32() & 1u) ? 1 : -1;
  // Open runway for the first screen so the player gets their bearings.
  for (int x = 0; x <= W; x++) {
    this->ceil_[x] = 3;
    this->floor_[x] = 12;
  }
  this->py_ = 7.2f;
  this->vy_ = -1.5f;
  for (int i = 0; i < PLAYER_X; i++)
    this->wake_y_[i] = this->py_;
  this->crashed_ = false;
  this->crash_until_ms_ = 0;
  this->last_step_ms_ = now;
  this->last_ai_flap_ms_ = now;

  for (int i = 0; i < NUM_STARS; i++) {
    this->stars_[i].x = static_cast<float>(random_uint32() % 160) * 0.1f;
    this->stars_[i].y = 2.0f + static_cast<float>(random_uint32() % 120) * 0.1f;
    this->stars_[i].speed = 1.6f + static_cast<float>(i % 3) * 0.85f;
    this->stars_[i].shade = static_cast<uint8_t>(18 + (i % 3) * 10);
  }
  for (auto &sp : this->sparks_)
    sp.life = 0;
}

void CaveFlyer::push_column_() {
  for (int x = 0; x < W; x++) {
    this->ceil_[x] = this->ceil_[x + 1];
    this->floor_[x] = this->floor_[x + 1];
  }
  this->cols_passed_++;

  // Gradually narrow gap from 8 px down to 5 px as distance grows.
  int target_gap = 8 - static_cast<int>(this->cols_passed_ / 28u);
  if (target_gap < 5)
    target_gap = 5;

  int c = this->ceil_[W - 1];
  // Gently wander ceiling up/down in waves with occasional reversals.
  if ((random_uint32() % 5u) == 0u)
    this->tunnel_dir_ = -this->tunnel_dir_;
  if ((random_uint32() % 3u) != 0u)
    c += this->tunnel_dir_;

  const int min_c = 1;
  const int max_c = H - 1 - target_gap;
  if (c < min_c) {
    c = min_c;
    this->tunnel_dir_ = 1;
  } else if (c > max_c) {
    c = max_c;
    this->tunnel_dir_ = -1;
  }
  this->ceil_[W] = static_cast<uint8_t>(c);
  this->floor_[W] = static_cast<uint8_t>(c + target_gap);
}

void CaveFlyer::crash_(uint32_t now) {
  this->crashed_ = true;
  this->crash_until_ms_ = now + 580u;
  static constexpr float VX[NUM_SPARKS] = {5.5f, 3.8f, -4.2f, -5.0f, 2.2f, -2.5f};
  static constexpr float VY[NUM_SPARKS] = {-4.5f, 4.0f, -3.5f, 3.2f, -6.0f, 5.5f};
  for (int i = 0; i < NUM_SPARKS; i++) {
    this->sparks_[i] = {static_cast<float>(PLAYER_X), this->py_, VX[i], VY[i], 255};
  }
}

void CaveFlyer::on_input(Input action) {
  const uint32_t now = millis();
  this->last_input_ms_ = now;
  this->manual_ = true;

  if (action == Input::RESTART) {
    this->new_game_();
    return;
  }
  if (action == Input::FLAP && !this->crashed_) {
    this->vy_ = -6.6f;
  }
}

void CaveFlyer::step_(uint32_t now) {
  if (this->manual_ && static_cast<int32_t>(now - this->last_input_ms_) >= static_cast<int32_t>(MANUAL_TIMEOUT_MS))
    this->manual_ = false;

  const float dt = static_cast<float>(STEP_MS) * 0.001f;

  // Drift parallax stars even during crash pause.
  for (auto &st : this->stars_) {
    st.x -= st.speed * dt;
    if (st.x < 0.0f) {
      st.x += 16.0f;
      st.y = 2.0f + static_cast<float>(random_uint32() % 120) * 0.1f;
    }
  }

  if (this->crashed_) {
    for (auto &sp : this->sparks_) {
      if (sp.life == 0)
        continue;
      sp.x += sp.vx * dt;
      sp.y += sp.vy * dt;
      sp.life = sp.life > 14 ? static_cast<uint8_t>(sp.life - 14) : 0u;
    }
    if (static_cast<int32_t>(now - this->crash_until_ms_) >= 0)
      this->new_game_();
    return;
  }

  // Advance scrolling cavern.
  float scroll_speed = 7.2f + static_cast<float>(this->cols_passed_ > 120 ? 120 : this->cols_passed_) * 0.028f;
  this->scroll_x_ += scroll_speed * dt;
  while (this->scroll_x_ >= 1.0f) {
    this->scroll_x_ -= 1.0f;
    this->push_column_();
  }

  // Shift flight wake ribbon.
  this->wake_tick_++;
  if ((this->wake_tick_ % 3u) == 0u) {
    for (int i = PLAYER_X - 1; i > 0; i--)
      this->wake_y_[i] = this->wake_y_[i - 1];
    this->wake_y_[0] = this->py_;
  }

  // Attract AI: look ahead 2..3 columns and flap smoothly to ride the gap center.
  if (!this->manual_) {
    const float c_mid = 0.5f * static_cast<float>(this->ceil_[PLAYER_X + 2] + this->floor_[PLAYER_X + 2]) - 0.5f;
    const float next_mid = 0.5f * static_cast<float>(this->ceil_[PLAYER_X + 3] + this->floor_[PLAYER_X + 3]) - 0.5f;
    const float target = 0.6f * c_mid + 0.4f * next_mid;
    if (this->py_ > target + 0.35f && this->vy_ > -1.2f && (now - this->last_ai_flap_ms_) >= 150u) {
      this->vy_ = -6.2f;
      this->last_ai_flap_ms_ = now;
    }
  }

  // Player vertical physics.
  this->vy_ += 17.5f * dt;
  if (this->vy_ > 9.5f)
    this->vy_ = 9.5f;
  this->py_ += this->vy_ * dt;

  // Collision check against interpolated ceiling/floor at PLAYER_X.
  const float ceil_y =
      static_cast<float>(this->ceil_[PLAYER_X]) * (1.0f - this->scroll_x_) +
      static_cast<float>(this->ceil_[PLAYER_X + 1]) * this->scroll_x_;
  const float floor_y =
      static_cast<float>(this->floor_[PLAYER_X]) * (1.0f - this->scroll_x_) +
      static_cast<float>(this->floor_[PLAYER_X + 1]) * this->scroll_x_;
  if (this->py_ < ceil_y - 0.25f || this->py_ > floor_y - 0.75f)
    this->crash_(now);
}

void CaveFlyer::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  if (now - this->last_step_ms_ > 500u)
    this->last_step_ms_ = now;
  int steps = 0;
  while (now - this->last_step_ms_ >= STEP_MS && steps < 4) {
    this->last_step_ms_ += STEP_MS;
    this->step_(this->last_step_ms_);
    steps++;
  }

  // 1. Dim parallax stars in the open background.
  for (const auto &st : this->stars_) {
    const int sx = static_cast<int>(st.x);
    const int sy = static_cast<int>(st.y);
    if (sx >= 0 && sx < W && sy >= this->ceil_[sx] && sy < this->floor_[sx])
      canvas.set_max(sx, sy, st.shade);
  }

  // 2. Sub-pixel scrolling cavern walls (light gray interior + slightly brighter inner rim).
  const float inv = 1.0f - this->scroll_x_;
  for (int x = 0; x < W; x++) {
    const int c0 = this->ceil_[x];
    const int c1 = this->ceil_[x + 1];
    const int f0 = this->floor_[x];
    const int f1 = this->floor_[x + 1];
    for (int y = 0; y < H; y++) {
      const bool s0 = (y < c0) || (y >= f0);
      const bool s1 = (y < c1) || (y >= f1);
      if (!s0 && !s1)
        continue;
      const bool rim0 = (y == c0 - 1) || (y == f0);
      const bool rim1 = (y == c1 - 1) || (y == f1);
      const uint8_t l0 = s0 ? (rim0 ? 148u : 108u) : 0u;
      const uint8_t l1 = s1 ? (rim1 ? 148u : 108u) : 0u;
      const int v = static_cast<int>(static_cast<float>(l0) * inv + static_cast<float>(l1) * this->scroll_x_ + 0.5f);
      if (v > 0)
        canvas.set_max(x, y, static_cast<uint8_t>(v > 255 ? 255 : v));
    }
  }

  // 3. Player + flight wake (or crash sparks).
  if (!this->crashed_) {
    static constexpr uint8_t WAKE_SHADE[PLAYER_X] = {125, 65, 28};
    for (int i = 0; i < PLAYER_X; i++)
      splat_y(canvas, PLAYER_X - 1 - i, this->wake_y_[i], WAKE_SHADE[i]);
    splat_y(canvas, PLAYER_X, this->py_, 255);
  } else {
    for (const auto &sp : this->sparks_) {
      if (sp.life == 0)
        continue;
      const int sx = static_cast<int>(sp.x + 0.5f);
      const int sy = static_cast<int>(sp.y + 0.5f);
      if (sx >= 0 && sx < W && sy >= 0 && sy < H)
        canvas.set_max(sx, sy, sp.life);
    }
  }
}

}  // namespace cave_flyer
}  // namespace esphome
