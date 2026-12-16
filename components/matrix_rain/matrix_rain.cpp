#include "matrix_rain.h"

#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "esphome/components/obegraensad_panel/digits.h"

namespace esphome {
namespace matrix_rain {

static const char *const TAG = "matrix_rain";

// Every cell loses FADE_STEP of its strength every FADE_MS: a full-strength
// glyph (255) lasts ~2 s at most, most of them much less (random cut).
static constexpr uint32_t FADE_MS = 40;
static constexpr uint8_t FADE_STEP = 5;
// Glyph mutations per fade tick (each re-rolls one random lit cell).
static constexpr int MUTATIONS = 1;
// The rain is topped up every SPAWN_MS with a chance (per mille) that swells
// from LULL to STORM and back once per CYCLE_MS: calm when the animation
// starts (it builds up from a dark screen), heaviest mid-cycle.
static constexpr uint32_t SPAWN_MS = 50;
static constexpr uint32_t LULL = 120;
static constexpr uint32_t STORM = 420;
// Time reveal: within every CYCLE_MS (counted from the start of the
// animation), the time is held from REVEAL_FROM to REVEAL_TO, around the
// peak of the rain, with the rain halved meanwhile so the digits stay readable.
static constexpr uint32_t CYCLE_MS = 30000;
static constexpr uint32_t REVEAL_FROM = 12000;
static constexpr uint32_t REVEAL_TO = 22000;
// The digits (components/obegraensad_panel/digits.h): HH on rows 2..6, MM on
// rows 9..13, columns 4..6 and 9..11. Within those rows, columns 3..12 are
// the plate that drops wipe dark.
using obegraensad_panel::DIGITS_3X5;
static constexpr const int *DIGIT_X = obegraensad_panel::TIME_DIGIT_X;
static constexpr const int *DIGIT_Y = obegraensad_panel::TIME_DIGIT_Y;

// True once per `period` ms. Advances `last` by whole periods, so a period
// that is not a multiple of the frame time keeps its average rate; after a
// stall it re-syncs to `now` instead of catching up in a burst. Wrap-safe.
static bool every(uint32_t now, uint32_t &last, uint32_t period) {
  uint32_t elapsed = now - last;
  if (elapsed < period)
    return false;
  last = (elapsed < 2 * period) ? last + period : now;
  return true;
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
  memset(this->cut_, 0, sizeof(this->cut_));
  memset(this->hold_, 0, sizeof(this->hold_));
  memset(this->drops_, 0, sizeof(this->drops_));
  this->revealing_ = false;
  this->start_ = this->last_fade_ = this->last_spawn_ = now;
  // A different rain every time it is shown (xorshift must not be seeded with 0).
  this->rng_ ^= now * 2654435761u;
  if (this->rng_ == 0)
    this->rng_ = 0x2545F491;
  this->running_ = true;
}

void MatrixRain::write_cell_(int x, int y, uint8_t level) {
  if (this->held_(x, y))
    return;
  if (this->revealing_ && ((this->plate_[y] >> x) & 1)) {
    if ((this->mask_[y] >> x) & 1) {
      // A digit pixel: lit and held until the reveal ends.
      this->hold_[y] |= 1 << x;
      this->level_[y][x] = 255;
      this->cut_[y][x] = 0;
    } else {
      // Between the digit pixels the drop wipes instead of writing.
      this->level_[y][x] = 0;
    }
    return;
  }
  if (level > this->level_[y][x])
    this->level_[y][x] = level;
  uint32_t r = this->rand_();
  this->cut_[y][x] = (r % 5 == 0) ? 255 : (r >> 8) % 200;
}

bool MatrixRain::spawn_(int x, int y, uint8_t period, uint8_t level, uint32_t now) {
  for (auto &d : this->drops_) {
    if (d.active)
      continue;
    d = Drop{true, (int8_t) x, (int8_t) y, level, period, now};
    return true;
  }
  return false;
}

void MatrixRain::step_drops_(uint32_t now) {
  for (auto &d : this->drops_) {
    if (!d.active || !every(now, d.last, d.period))
      continue;
    d.y++;
    if (d.y >= SIZE) {
      d.active = false;
    } else if (d.y >= 0) {
      this->write_cell_(d.x, d.y, d.level);
    }
  }
}

void MatrixRain::fade_() {
  for (int y = 0; y < SIZE; y++) {
    for (int x = 0; x < SIZE; x++) {
      if (this->held_(x, y))
        continue;
      uint8_t &l = this->level_[y][x];
      l = l > FADE_STEP ? l - FADE_STEP : 0;
    }
  }
  // Glyphs that change while they fade: re-roll the threshold of a random
  // lit cell, so it may pop in or out.
  for (int i = 0; i < MUTATIONS; i++) {
    uint32_t r = this->rand_();
    int x = r & 15, y = (r >> 4) & 15;
    if (this->level_[y][x] == 0 || this->held_(x, y))
      continue;
    this->cut_[y][x] = ((r >> 8) % 3 == 0) ? 255 : (r >> 12) % 200;
  }
}

void MatrixRain::spawn_rain_() {
  int active = 0;
  for (auto &d : this->drops_)
    active += d.active;
  if (active >= MAX_RAIN_DROPS)
    return;

  uint32_t phase = (this->last_spawn_ - this->start_) % CYCLE_MS;
  uint32_t tri = phase < CYCLE_MS / 2 ? phase : CYCLE_MS - phase;  // 0..CYCLE_MS/2
  uint32_t chance = LULL + (STORM - LULL) * tri / (CYCLE_MS / 2);
  if (this->revealing_)
    chance /= 2;  // keep the digits readable
  if (this->rand_() % 1000 >= chance)
    return;

  // Not right on top of another drop that has just entered the same column.
  int x = this->rand_() % SIZE;
  for (auto &d : this->drops_)
    if (d.active && d.x == x && d.y < 4)
      return;
  uint32_t r = this->rand_();
  this->spawn_(x, -1 - (int) (r % 4), 50 + (r >> 4) % 130, 130 + (r >> 12) % 126, this->last_spawn_);
}

void MatrixRain::update_reveal_(uint32_t now) {
  bool want = false;
#ifndef USE_TIME
  (void) now;
#else
  if (this->time_ != nullptr) {
    uint32_t phase = (now - this->start_) % CYCLE_MS;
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
                this->mask_[DIGIT_Y[i / 2] + row] |= 1 << (DIGIT_X[i % 2] + col);
        // The plate: both digits of a row, the gap between them and one
        // column on either side (columns 3..12).
        for (int i = 0; i < 2; i++)
          for (int row = 0; row < 5; row++)
            this->plate_[DIGIT_Y[i] + row] = ((1 << (DIGIT_X[1] + 4)) - 1) & ~((1 << (DIGIT_X[0] - 1)) - 1);
        // One fast writer per digit column, staggered, so the time scans in.
        uint16_t cols = 0;
        for (int y = 0; y < SIZE; y++)
          cols |= this->mask_[y];
        for (int x = 0; x < SIZE; x++) {
          if (!((cols >> x) & 1))
            continue;
          uint32_t r = this->rand_();
          this->spawn_(x, -1 - (int) (r % 8), 45 + (r >> 4) % 30, 255, now);
        }
      }
    }
  }
#endif
  if (!want && this->revealing_) {
    // Let go: the digits fade like any other glyph, each at its own moment.
    for (int y = 0; y < SIZE; y++) {
      for (int x = 0; x < SIZE; x++) {
        if (this->held_(x, y))
          this->cut_[y][x] = this->rand_() % 220;
      }
      this->hold_[y] = 0;
    }
  }
  this->revealing_ = want;
}

void MatrixRain::render(obegraensad_panel::Canvas &canvas) {
  uint32_t now = millis();
  if (!this->running_ || now - this->last_draw_ > 1000)
    this->reset_(now);
  this->last_draw_ = now;

  this->update_reveal_(now);
  this->step_drops_(now);
  if (every(now, this->last_fade_, FADE_MS))
    this->fade_();
  if (every(now, this->last_spawn_, SPAWN_MS))
    this->spawn_rain_();

  if constexpr (obegraensad_panel::Canvas::PLANES > 1) {
    // Greyscale trails: held digits and drop heads shine at full brightness,
    // while trailing cells decay smoothly along a quadratic perceptual curve
    // (capped below FULL so the leading drop heads pop) and still respect
    // per-cell cut_ thresholds for shimmering glyph gaps.
    static constexpr uint32_t TRAIL_MAX = 180u;
    for (int y = 0; y < SIZE; y++) {
      for (int x = 0; x < SIZE; x++) {
        if (this->held_(x, y)) {
          canvas.set(x, y, obegraensad_panel::Canvas::FULL);
        } else if (this->level_[y][x] > this->cut_[y][x]) {
          const uint32_t l = this->level_[y][x];
          const uint32_t q = (l * l) >> 8;  // quadratic perceptual decay
          const uint8_t out = (uint8_t) ((q * TRAIL_MAX) >> 8);
          if (out > 0)
            canvas.set(x, y, out);
        }
      }
    }
  } else {
    // 1-bit fallback: on/off by the per-cell cut, drawn at full brightness.
    for (int y = 0; y < SIZE; y++)
      for (int x = 0; x < SIZE; x++)
        if (this->held_(x, y) || this->level_[y][x] > this->cut_[y][x])
          canvas.set(x, y);
  }
  // Heads are always lit at full brightness, even where their glyph has a gap.
  for (auto &d : this->drops_)
    if (d.active && d.y >= 0)
      canvas.set(d.x, d.y, obegraensad_panel::Canvas::FULL);
}

}  // namespace matrix_rain
}  // namespace esphome
