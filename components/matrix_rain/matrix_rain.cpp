#include "matrix_rain.h"

#include <cstring>

#include "esphome/components/obegraensad_panel/digits.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace matrix_rain {

static const char *const TAG = "matrix_rain";

// Rain intensity swells from LULL to STORM and back once per CYCLE_MS.
static constexpr uint32_t SPAWN_MS = 45;
static constexpr uint32_t MUT_MS = 55;
static constexpr uint32_t LULL = 140;
static constexpr uint32_t STORM = 460;
// Time reveal: within every CYCLE_MS, the time is held from REVEAL_FROM to
// REVEAL_TO while rain spawns at half rate so digits stand out cleanly.
static constexpr uint32_t CYCLE_MS = 30000;
static constexpr uint32_t REVEAL_FROM = 12000;
static constexpr uint32_t REVEAL_TO = 22000;
// Plate wipe decay speed (fast smooth fade-out to black around time digits).
static constexpr uint8_t PLATE_WIPE_DECAY = 220;

using obegraensad_panel::DIGITS_3X5;
static constexpr const int *DIGIT_X = obegraensad_panel::TIME_DIGIT_X;
static constexpr const int *DIGIT_Y = obegraensad_panel::TIME_DIGIT_Y;

static bool every(uint32_t now, uint32_t &last, uint32_t period) {
  uint32_t elapsed = now - last;
  if (elapsed < period)
    return false;
  last = (elapsed < 2 * period) ? last + period : now;
  return true;
}

static inline uint8_t lerp_u8(uint8_t a, uint8_t b, uint32_t t256) {
  if (t256 >= 256u)
    return b;
  return static_cast<uint8_t>((a * (256u - t256) + b * t256 + 128u) >> 8);
}

void MatrixRain::dump_config() {
  ESP_LOGCONFIG(TAG, "Matrix rain:");
#ifdef USE_TIME
  ESP_LOGCONFIG(TAG, "  Time reveal: %s", this->time_ != nullptr ? "yes" : "no");
#endif
}

uint32_t MatrixRain::rand_() {  // xorshift32
  this->rng_ ^= this->rng_ << 13;
  this->rng_ ^= this->rng_ >> 17;
  this->rng_ ^= this->rng_ << 5;
  return this->rng_;
}

void MatrixRain::reset_(uint32_t now) {
  memset(this->level_, 0, sizeof(this->level_));
  memset(this->decay_, 0, sizeof(this->decay_));
  memset(this->shimmer_, 0, sizeof(this->shimmer_));
  memset(this->hold_, 0, sizeof(this->hold_));
  memset(this->drops_, 0, sizeof(this->drops_));
  this->revealing_ = false;
  this->start_ = this->last_draw_ = this->last_spawn_ = this->last_mut_ = now;
  this->rng_ ^= now * 2654435761u;
  if (this->rng_ == 0)
    this->rng_ = 0x2545F491;
  this->running_ = true;
}

void MatrixRain::write_cell_(int x, int y, const Drop &d) {
  if (this->held_(x, y))
    return;
  if (this->revealing_ && ((this->plate_[y] >> x) & 1)) {
    if ((this->mask_[y] >> x) & 1) {
      // Digit pixel: lock held and bloom smoothly up to full brightness.
      this->hold_[y] |= static_cast<uint16_t>(1u << x);
      const uint16_t start_lv = static_cast<uint16_t>(190u << 8);
      if (this->level_[y][x] < start_lv)
        this->level_[y][x] = start_lv;
      this->shimmer_[y][x] = 255u;
      this->decay_[y][x] = 0u;
    } else {
      // Plate around digits: fade rapidly to dark instead of snapping off.
      this->decay_[y][x] = PLATE_WIPE_DECAY;
    }
    return;
  }

  const uint16_t target = static_cast<uint16_t>(d.trail_peak) << 8;
  if (target > this->level_[y][x]) {
    this->level_[y][x] = target;
    // Slight per-cell decay variance dissolves tails organically.
    const uint32_t r = this->rand_();
    const int jitter = static_cast<int>(r % 19u) - 9;  // -9..+9
    int rate = static_cast<int>(d.decay_rate) + jitter;
    if (rate < 16)
      rate = 16;
    if (rate > 120)
      rate = 120;
    this->decay_[y][x] = static_cast<uint8_t>(rate);
    // Living CRT glyph texture: ~10% soft dark gaps, rest rich 165..255 variation.
    this->shimmer_[y][x] = ((r >> 8) % 10u == 0u) ? static_cast<uint8_t>(55u + ((r >> 12) % 50u))
                                                  : static_cast<uint8_t>(165u + ((r >> 12) % 91u));
  }
}

bool MatrixRain::spawn_(int x, int start_row, uint16_t speed, uint8_t head_peak, uint8_t trail_peak,
                        uint8_t decay_rate, bool writer) {
  for (auto &d : this->drops_) {
    if (d.active)
      continue;
    d = Drop{
        true,
        writer,
        static_cast<int8_t>(x),
        static_cast<int8_t>(start_row),
        static_cast<int16_t>(start_row * 256),
        speed,
        head_peak,
        trail_peak,
        decay_rate,
    };
    return true;
  }
  return false;
}

void MatrixRain::step_drops_(uint32_t dt_ms) {
  for (auto &d : this->drops_) {
    if (!d.active)
      continue;
    const int32_t step = static_cast<int32_t>((static_cast<uint32_t>(d.speed) * dt_ms) / 1000u);
    d.y_fp = static_cast<int16_t>(d.y_fp + step);
    const int row = d.y_fp >> 8;
    while (d.last_row < row) {
      d.last_row++;
      if (d.last_row >= 0 && d.last_row < SIZE)
        this->write_cell_(d.x, d.last_row, d);
    }
    if (row >= SIZE)
      d.active = false;
  }
}

void MatrixRain::decay_and_shimmer_(uint32_t dt_ms, uint32_t now) {
  for (int y = 0; y < SIZE; y++) {
    for (int x = 0; x < SIZE; x++) {
      uint16_t &lv = this->level_[y][x];
      if (this->held_(x, y)) {
        // Smooth bloom up to full brightness once captured by a writer drop.
        const uint32_t inc = dt_ms * 110u;
        const uint32_t next = static_cast<uint32_t>(lv) + inc;
        lv = next >= (255u << 8) ? static_cast<uint16_t>(255u << 8) : static_cast<uint16_t>(next);
        continue;
      }
      if (lv == 0u)
        continue;
      const uint32_t dec = static_cast<uint32_t>(this->decay_[y][x]) * dt_ms;
      lv = lv > dec ? static_cast<uint16_t>(lv - dec) : 0u;
    }
  }

  // Subtle CRT glyph mutations: gently modulate shimmer on a couple of lit cells
  // and occasionally trigger a brief bright "character change" sparkle.
  if (every(now, this->last_mut_, MUT_MS)) {
    for (int i = 0; i < 3; i++) {
      const uint32_t r = this->rand_();
      const int x = r & 15;
      const int y = (r >> 4) & 15;
      if (this->level_[y][x] == 0u || this->held_(x, y))
        continue;
      if (((r >> 8) & 7u) == 0u) {
        // Brief bright glyph-mutation flare.
        this->shimmer_[y][x] = 255u;
      } else {
        this->shimmer_[y][x] = static_cast<uint8_t>(110u + ((r >> 12) % 135u));
      }
    }
  }
}

void MatrixRain::spawn_rain_(uint32_t now) {
  if (!every(now, this->last_spawn_, SPAWN_MS))
    return;
  int active = 0;
  for (auto &d : this->drops_)
    active += d.active;
  if (active >= MAX_RAIN_DROPS)
    return;

  const uint32_t phase = (this->last_spawn_ - this->start_) % CYCLE_MS;
  const uint32_t tri = phase < CYCLE_MS / 2 ? phase : CYCLE_MS - phase;
  uint32_t chance = LULL + (STORM - LULL) * tri / (CYCLE_MS / 2);
  if (this->revealing_)
    chance /= 2;
  if (this->rand_() % 1000u >= chance)
    return;

  const int x = this->rand_() % SIZE;
  for (auto &d : this->drops_)
    if (d.active && d.x == x && (d.y_fp >> 8) < 4)
      return;

  // 3 parallax depth layers: fast bright foreground, medium midground, slow dim background.
  const uint32_t r = this->rand_();
  const uint32_t layer = r % 10u;
  uint16_t speed;
  uint8_t head_peak, trail_peak, decay_rate;
  if (layer < 3u) {
    // Foreground: fast, white-hot head, lush persistent trail.
    speed = static_cast<uint16_t>(3200u + ((r >> 4) % 1500u));  // ~12.5..18.4 rows/s
    head_peak = static_cast<uint8_t>(242u + ((r >> 16) % 14u));
    trail_peak = static_cast<uint8_t>(188u + ((r >> 20) % 28u));
    decay_rate = static_cast<uint8_t>(30u + ((r >> 24) % 18u));
  } else if (layer < 7u) {
    // Midground: medium speed and brightness.
    speed = static_cast<uint16_t>(2000u + ((r >> 4) % 1100u));  // ~7.8..12.1 rows/s
    head_peak = static_cast<uint8_t>(195u + ((r >> 16) % 35u));
    trail_peak = static_cast<uint8_t>(135u + ((r >> 20) % 35u));
    decay_rate = static_cast<uint8_t>(24u + ((r >> 24) % 18u));
  } else {
    // Background: slow, soft distant rain for unmistakable 3D depth.
    speed = static_cast<uint16_t>(1150u + ((r >> 4) % 750u));  // ~4.5..7.4 rows/s
    head_peak = static_cast<uint8_t>(130u + ((r >> 16) % 40u));
    trail_peak = static_cast<uint8_t>(82u + ((r >> 20) % 32u));
    decay_rate = static_cast<uint8_t>(18u + ((r >> 24) % 14u));
  }
  const int start_row = -1 - static_cast<int>((r >> 8) % 3u);
  this->spawn_(x, start_row, speed, head_peak, trail_peak, decay_rate, false);
}

void MatrixRain::update_reveal_(uint32_t now) {
  bool want = false;
#ifndef USE_TIME
  (void) now;
#else
  if (this->time_ != nullptr) {
    const uint32_t phase = (now - this->start_) % CYCLE_MS;
    if (phase >= REVEAL_FROM && phase < REVEAL_TO) {
      auto t = this->time_->now();
      want = t.is_valid();
      if (want && !this->revealing_) {
        int digits[4] = {t.hour / 10, t.hour % 10, t.minute / 10, t.minute % 10};
        memset(this->mask_, 0, sizeof(this->mask_));
        memset(this->plate_, 0, sizeof(this->plate_));
        for (int i = 0; i < 4; i++)
          for (int row = 0; row < 5; row++)
            for (int col = 0; col < 3; col++)
              if (DIGITS_3X5[digits[i]][row] & (4 >> col))
                this->mask_[DIGIT_Y[i / 2] + row] |= static_cast<uint16_t>(1u << (DIGIT_X[i % 2] + col));
        for (int i = 0; i < 2; i++)
          for (int row = 0; row < 5; row++)
            this->plate_[DIGIT_Y[i] + row] =
                static_cast<uint16_t>(((1u << (DIGIT_X[1] + 4)) - 1u) & ~((1u << (DIGIT_X[0] - 1)) - 1u));
        // Staggered fast foreground writer drops scan down every digit column.
        uint16_t cols = 0;
        for (int y = 0; y < SIZE; y++)
          cols |= this->mask_[y];
        for (int x = 0; x < SIZE; x++) {
          if (!((cols >> x) & 1))
            continue;
          const uint32_t r = this->rand_();
          const int start_row = -1 - static_cast<int>(r % 6u);
          const uint16_t speed = static_cast<uint16_t>(3800u + ((r >> 4) % 1600u));
          this->spawn_(x, start_row, speed, 255u, 200u, 38u, true);
        }
      }
    }
  }
#endif
  if (!want && this->revealing_) {
    // Release digits: each pixel gets its own organic decay rate so the time
    // dissolves gently back into the rain.
    for (int y = 0; y < SIZE; y++) {
      for (int x = 0; x < SIZE; x++) {
        if (this->held_(x, y)) {
          const uint32_t r = this->rand_();
          this->decay_[y][x] = static_cast<uint8_t>(26u + (r % 48u));
          this->shimmer_[y][x] = static_cast<uint8_t>(190u + ((r >> 8) % 66u));
        }
      }
      this->hold_[y] = 0;
    }
  }
  this->revealing_ = want;
}

void MatrixRain::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  if (!this->running_ || now - this->last_draw_ > 1000u)
    this->reset_(now);
  uint32_t dt_ms = now - this->last_draw_;
  if (dt_ms > 100u)
    dt_ms = 100u;
  this->last_draw_ = now;

  this->update_reveal_(now);
  this->step_drops_(dt_ms);
  this->decay_and_shimmer_(dt_ms, now);
  this->spawn_rain_(now);

  // Subtle calm breathing on held time digits (236..255).
  const uint32_t breath_pos = now % 2400u;
  const uint32_t breath_tri = breath_pos < 1200u ? (breath_pos * 256u) / 1200u : ((2400u - breath_pos) * 256u) / 1200u;
  const uint8_t digit_peak = lerp_u8(236u, 255u, breath_tri);

  // 1. Continuous phosphor trails + held time digits.
  for (int y = 0; y < SIZE; y++) {
    for (int x = 0; x < SIZE; x++) {
      const uint16_t lv = this->level_[y][x];
      if (lv == 0u)
        continue;
      if (this->held_(x, y)) {
        const uint8_t cur = static_cast<uint8_t>(lv >> 8);
        canvas.set(x, y, cur < digit_peak ? cur : digit_peak);
      } else {
        const uint8_t out = static_cast<uint8_t>(((lv >> 8) * static_cast<uint32_t>(this->shimmer_[y][x])) >> 8);
        if (out > 0u)
          canvas.set(x, y, out);
      }
    }
  }

  // 2. Seamless sub-pixel gliding drop heads:
  //    - Current row cools from head_peak -> trail_peak as frac goes 0..255
  //    - Next row heats from 0 -> head_peak as frac goes 0..255
  for (const auto &d : this->drops_) {
    if (!d.active)
      continue;
    const int row = d.y_fp >> 8;
    const uint32_t frac = static_cast<uint32_t>(d.y_fp & 0xFF);
    if (row >= 0 && row < SIZE) {
      const bool suppressed = this->revealing_ && !d.writer && ((this->plate_[row] >> d.x) & 1) &&
                              !((this->mask_[row] >> d.x) & 1);
      if (!suppressed) {
        const uint8_t cur_head = lerp_u8(d.head_peak, d.trail_peak, frac);
        canvas.set_max(d.x, row, cur_head);
      }
    }
    const int next_row = row + 1;
    if (next_row >= 0 && next_row < SIZE && frac > 0u) {
      const bool suppressed = this->revealing_ && !d.writer && ((this->plate_[next_row] >> d.x) & 1) &&
                              !((this->mask_[next_row] >> d.x) & 1);
      if (!suppressed) {
        const uint8_t next_head = lerp_u8(0u, d.head_peak, frac);
        if (next_head > 0u)
          canvas.set_max(d.x, next_row, next_head);
      }
    }
  }
}

}  // namespace matrix_rain
}  // namespace esphome
