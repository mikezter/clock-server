#include "invaders.h"

#include <cmath>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace invaders {

static const char *const TAG = "invaders";

void SpaceInvaders::setup() { this->new_game_(); }

void SpaceInvaders::dump_config() { ESP_LOGCONFIG(TAG, "Space Invaders"); }

void SpaceInvaders::new_game_() {
  const uint32_t now = millis();
  this->wave_ = 1;
  this->ship_x_ = 7.5f;
  this->ship_dead_ = false;
  this->wave_clear_pending_ = false;
  this->reset_until_ms_ = 0;
  this->last_step_ms_ = now;
  this->last_fire_ms_ = 0;
  for (auto &sp : this->sparks_)
    sp.life = 0;
  this->start_wave_(now);
}

void SpaceInvaders::start_wave_(uint32_t now) {
  for (int r = 0; r < ROWS; r++)
    this->alive_[r] = (1u << COLS) - 1u;
  this->form_x_ = 2;
  this->form_y_ = 1;
  this->march_dir_ = 1;
  this->march_phase_ = 0;
  this->last_march_ms_ = now;
  this->next_enemy_shot_ms_ = now + 900u;

  memset(this->shield_, 0, sizeof(this->shield_));
  // 3 compact 3-px shields at x = 2..4, 7..9, 12..14.
  static constexpr int BASES[3] = {2, 7, 12};
  for (int base : BASES) {
    for (int dx = 0; dx < 3; dx++)
      this->shield_[base + dx] = 2;
  }
  for (auto &b : this->pbullets_)
    b.active = false;
  for (auto &b : this->ebullets_)
    b.active = false;
}

int SpaceInvaders::count_alive_() const {
  int n = 0;
  for (int r = 0; r < ROWS; r++)
    n += __builtin_popcount(this->alive_[r]);
  return n;
}

void SpaceInvaders::spawn_sparks_(float x, float y) {
  static constexpr float VX[4] = {4.2f, -4.2f, 3.0f, -3.0f};
  static constexpr float VY[4] = {-3.5f, -3.5f, 3.2f, 3.2f};
  int placed = 0;
  for (int i = 0; i < MAX_SPARKS && placed < 4; i++) {
    if (this->sparks_[i].life == 0) {
      this->sparks_[i] = {x, y, VX[placed], VY[placed], 255};
      placed++;
    }
  }
}

void SpaceInvaders::fire_player_(uint32_t now) {
  if (this->ship_dead_ || this->reset_until_ms_ != 0u)
    return;
  if (now - this->last_fire_ms_ < FIRE_COOLDOWN_MS)
    return;
  for (auto &b : this->pbullets_) {
    if (!b.active) {
      b.active = true;
      b.x = floorf(this->ship_x_ + 0.5f);
      b.y = 13.5f;
      this->last_fire_ms_ = now;
      return;
    }
  }
}

void SpaceInvaders::on_input(Input action) {
  const uint32_t now = millis();
  this->last_input_ms_ = now;
  this->manual_ = true;

  switch (action) {
    case Input::LEFT:
    case Input::RIGHT: {
      const int8_t d = action == Input::LEFT ? -1 : 1;
      this->move_dir_ = d;
      this->move_until_ms_ = now + MOVE_HOLD_MS;
      this->ship_x_ += static_cast<float>(d) * 0.5f;
      if (this->ship_x_ < 1.0f)
        this->ship_x_ = 1.0f;
      if (this->ship_x_ > 14.0f)
        this->ship_x_ = 14.0f;
      break;
    }
    case Input::FIRE:
      this->fire_player_(now);
      break;
    case Input::RESTART:
      this->new_game_();
      break;
    case Input::KEEPALIVE:
      break;
  }
}

void SpaceInvaders::step_march_(uint32_t now) {
  const int alive = this->count_alive_();
  if (alive == 0)
    return;
  uint32_t wave_speedup = static_cast<uint32_t>(this->wave_ > 5 ? 5 : this->wave_ - 1) * 28u;
  uint32_t interval = static_cast<uint32_t>(110 + (alive - 1) * 20);
  if (interval > wave_speedup + 100u)
    interval -= wave_speedup;
  else
    interval = 100u;

  if (now - this->last_march_ms_ < interval)
    return;
  this->last_march_ms_ = now;
  this->march_phase_ ^= 1u;

  int min_x = W, max_x = -1, max_y = -1;
  for (int r = 0; r < ROWS; r++) {
    for (int c = 0; c < COLS; c++) {
      if (!(this->alive_[r] & (1u << c)))
        continue;
      const int ix = this->form_x_ + c * 2;
      const int iy = this->form_y_ + r * 2;
      if (ix < min_x)
        min_x = ix;
      if (ix > max_x)
        max_x = ix;
      if (iy > max_y)
        max_y = iy;
    }
  }

  if ((this->march_dir_ > 0 && max_x >= W - 1) || (this->march_dir_ < 0 && min_x <= 0)) {
    this->march_dir_ = -this->march_dir_;
    this->form_y_++;
    if (max_y + 1 >= 14) {
      // Invaders breached the defense line.
      this->ship_dead_ = true;
      this->spawn_sparks_(this->ship_x_, 14.5f);
      this->reset_until_ms_ = now + 750u;
    }
  } else {
    this->form_x_ = static_cast<int8_t>(this->form_x_ + this->march_dir_);
  }
}

void SpaceInvaders::step_ai_(uint32_t now, float dt) {
  // 1. Dodge closest incoming enemy bolt if threatening our x column.
  float dodge_x = -1.0f;
  float closest_y = -1.0f;
  for (const auto &b : this->ebullets_) {
    if (!b.active || b.y < 7.5f)
      continue;
    if (fabsf(b.x - this->ship_x_) < 1.8f && b.y > closest_y) {
      closest_y = b.y;
      dodge_x = b.x;
    }
  }
  float target_x = this->ship_x_;
  if (dodge_x >= 0.0f) {
    target_x = (this->ship_x_ >= dodge_x) ? (dodge_x + 2.6f) : (dodge_x - 2.6f);
    if (target_x < 1.0f)
      target_x = dodge_x + 2.6f;
    if (target_x > 14.0f)
      target_x = dodge_x - 2.6f;
  } else {
    // 2. Track nearest alive bottom-row invader column and snipe it.
    float best_dist = 99.0f;
    for (int c = 0; c < COLS; c++) {
      bool col_alive = false;
      for (int r = 0; r < ROWS; r++)
        col_alive |= (this->alive_[r] & (1u << c)) != 0;
      if (!col_alive)
        continue;
      const float ix = static_cast<float>(this->form_x_ + c * 2);
      const float d = fabsf(ix - this->ship_x_);
      if (d < best_dist) {
        best_dist = d;
        target_x = ix;
      }
    }
    if (best_dist < 0.7f)
      this->fire_player_(now);
  }

  const float diff = target_x - this->ship_x_;
  const float max_step = 9.5f * dt;
  if (diff > max_step)
    this->ship_x_ += max_step;
  else if (diff < -max_step)
    this->ship_x_ -= max_step;
  else
    this->ship_x_ = target_x;
}

void SpaceInvaders::step_(uint32_t now) {
  if (this->manual_ && static_cast<int32_t>(now - this->last_input_ms_) >= static_cast<int32_t>(MANUAL_TIMEOUT_MS)) {
    this->manual_ = false;
    this->move_dir_ = 0;
  }

  const float dt = static_cast<float>(STEP_MS) * 0.001f;

  // Update sparks.
  for (auto &sp : this->sparks_) {
    if (sp.life == 0)
      continue;
    sp.x += sp.vx * dt;
    sp.y += sp.vy * dt;
    sp.life = sp.life > 16 ? static_cast<uint8_t>(sp.life - 16) : 0u;
  }

  if (this->reset_until_ms_ != 0u) {
    if (static_cast<int32_t>(now - this->reset_until_ms_) < 0)
      return;
    this->reset_until_ms_ = 0u;
    if (this->wave_clear_pending_) {
      this->wave_clear_pending_ = false;
      this->wave_++;
      this->start_wave_(now);
    } else {
      this->new_game_();
    }
    return;
  }

  // Move ship (manual or AI).
  if (this->manual_) {
    if (this->move_dir_ != 0 && static_cast<int32_t>(this->move_until_ms_ - now) > 0) {
      this->ship_x_ += static_cast<float>(this->move_dir_) * 11.5f * dt;
    } else {
      this->move_dir_ = 0;
    }
  } else {
    this->step_ai_(now, dt);
  }
  if (this->ship_x_ < 1.0f)
    this->ship_x_ = 1.0f;
  if (this->ship_x_ > 14.0f)
    this->ship_x_ = 14.0f;

  // March formation.
  this->step_march_(now);
  if (this->ship_dead_)
    return;

  // Periodic enemy bolt from a random bottom-most alive invader.
  if (static_cast<int32_t>(now - this->next_enemy_shot_ms_) >= 0) {
    const uint32_t base_cd = this->wave_ > 4 ? 520u : static_cast<uint32_t>(920 - (this->wave_ - 1) * 90);
    this->next_enemy_shot_ms_ = now + base_cd + (random_uint32() % 420u);
    int cand_x[COLS], cand_y[COLS], n = 0;
    for (int c = 0; c < COLS; c++) {
      for (int r = ROWS - 1; r >= 0; r--) {
        if (this->alive_[r] & (1u << c)) {
          cand_x[n] = this->form_x_ + c * 2;
          cand_y[n] = this->form_y_ + r * 2;
          n++;
          break;
        }
      }
    }
    if (n > 0) {
      const int pick = static_cast<int>(random_uint32() % static_cast<uint32_t>(n));
      for (auto &eb : this->ebullets_) {
        if (!eb.active) {
          eb.active = true;
          eb.x = static_cast<float>(cand_x[pick]);
          eb.y = static_cast<float>(cand_y[pick]) + 0.6f;
          break;
        }
      }
    }
  }

  // Advance player lasers.
  for (auto &pb : this->pbullets_) {
    if (!pb.active)
      continue;
    pb.y -= 17.5f * dt;
    if (pb.y < -0.5f) {
      pb.active = false;
      continue;
    }
    const int bx = static_cast<int>(pb.x + 0.5f);
    const int by = static_cast<int>(pb.y + 0.5f);
    // Shield collision.
    if (by == SHIELD_Y && bx >= 0 && bx < W && this->shield_[bx] > 0) {
      this->shield_[bx]--;
      pb.active = false;
      continue;
    }
    // Invader hit check.
    bool hit = false;
    for (int r = 0; r < ROWS && !hit; r++) {
      const int iy = this->form_y_ + r * 2;
      if (by != iy)
        continue;
      for (int c = 0; c < COLS; c++) {
        if (!(this->alive_[r] & (1u << c)))
          continue;
        const int ix = this->form_x_ + c * 2;
        if (bx == ix) {
          this->alive_[r] &= static_cast<uint8_t>(~(1u << c));
          pb.active = false;
          this->spawn_sparks_(static_cast<float>(ix), static_cast<float>(iy));
          hit = true;
          break;
        }
      }
    }
  }

  // Advance enemy bolts.
  for (auto &eb : this->ebullets_) {
    if (!eb.active)
      continue;
    eb.y += 8.5f * dt;
    if (eb.y > 15.6f) {
      eb.active = false;
      continue;
    }
    const int bx = static_cast<int>(eb.x + 0.5f);
    const int by = static_cast<int>(eb.y + 0.5f);
    if (by == SHIELD_Y && bx >= 0 && bx < W && this->shield_[bx] > 0) {
      this->shield_[bx]--;
      eb.active = false;
      continue;
    }
    if (by >= 14 && fabsf(eb.x - this->ship_x_) <= 1.05f) {
      eb.active = false;
      this->ship_dead_ = true;
      this->spawn_sparks_(this->ship_x_, 14.5f);
      this->reset_until_ms_ = now + 750u;
      return;
    }
  }

  if (this->count_alive_() == 0) {
    this->wave_clear_pending_ = true;
    this->reset_until_ms_ = now + 650u;
  }
}

void SpaceInvaders::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  if (now - this->last_step_ms_ > 500u)
    this->last_step_ms_ = now;
  int steps = 0;
  while (now - this->last_step_ms_ >= STEP_MS && steps < 4) {
    this->last_step_ms_ += STEP_MS;
    this->step_(this->last_step_ms_);
    steps++;
  }

  // 1. Invaders (row tier brightness + subtle march-beat pulse).
  static constexpr uint8_t ROW_BASE[ROWS] = {200, 165, 132};
  for (int r = 0; r < ROWS; r++) {
    const int iy = this->form_y_ + r * 2;
    if (iy < 0 || iy >= H)
      continue;
    const uint8_t shade = static_cast<uint8_t>(ROW_BASE[r] + (((r ^ this->march_phase_) & 1u) ? 18 : -12));
    for (int c = 0; c < COLS; c++) {
      if (!(this->alive_[r] & (1u << c)))
        continue;
      const int ix = this->form_x_ + c * 2;
      if (ix >= 0 && ix < W)
        canvas.set_max(ix, iy, shade);
    }
  }

  // 2. Destructible shields at SHIELD_Y.
  for (int x = 0; x < W; x++) {
    if (this->shield_[x] >= 2)
      canvas.set_max(x, SHIELD_Y, 96);
    else if (this->shield_[x] == 1)
      canvas.set_max(x, SHIELD_Y, 44);
  }

  // 3. Player lasers & enemy bolts.
  for (const auto &pb : this->pbullets_) {
    if (!pb.active)
      continue;
    const int bx = static_cast<int>(pb.x + 0.5f);
    const int by = static_cast<int>(pb.y + 0.5f);
    canvas.set_max(bx, by, 255);
    canvas.set_max(bx, by + 1, 110);
  }
  for (const auto &eb : this->ebullets_) {
    if (!eb.active)
      continue;
    const int bx = static_cast<int>(eb.x + 0.5f);
    const int by = static_cast<int>(eb.y + 0.5f);
    canvas.set_max(bx, by, 195);
    canvas.set_max(bx, by - 1, 70);
  }

  // 4. Player ship (inverted-T: 3-wide base at y=15 + nose tip at y=14).
  if (!this->ship_dead_) {
    const int sx = static_cast<int>(this->ship_x_ + 0.5f);
    canvas.set_max(sx, 14, 255);
    canvas.set_max(sx - 1, 15, 225);
    canvas.set_max(sx, 15, 255);
    canvas.set_max(sx + 1, 15, 225);
  }

  // 5. Explosion sparks.
  for (const auto &sp : this->sparks_) {
    if (sp.life == 0)
      continue;
    const int sx = static_cast<int>(sp.x + 0.5f);
    const int sy = static_cast<int>(sp.y + 0.5f);
    if (sx >= 0 && sx < W && sy >= 0 && sy < H)
      canvas.set_max(sx, sy, sp.life);
  }
}

}  // namespace invaders
}  // namespace esphome
