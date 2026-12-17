#include "life.h"

#include <cstring>

#include "esphome/components/obegraensad_panel/digits.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace life {

static const char *const TAG = "life";

static inline uint16_t rotl(uint16_t v) { return (uint16_t) ((v << 1) | (v >> 15)); }
static inline uint16_t rotr(uint16_t v) { return (uint16_t) ((v >> 1) | (v << 15)); }

// Classic starts, one row per entry, bit w-1 = leftmost cell (as written,
// 1 = alive). Each is placed at a random spot (the board wraps around), the
// glider fleet as four gliders heading different ways. Bit masks, not
// strings: on the ESP8266 constant data sits in RAM.
static const uint16_t R_PENTOMINO[] = {0b011, 0b110, 0b010};
static const uint16_t ACORN[] = {0b0100000, 0b0001000, 0b1100111};
static const uint16_t DIEHARD[] = {0b00000010, 0b11000000, 0b01000111};
static const uint16_t GLIDER[] = {0b010, 0b001, 0b111};
static const uint16_t PULSAR[] = {
    0b0011100011100, 0, 0b1000010100001, 0b1000010100001, 0b1000010100001, 0b0011100011100, 0,
    0b0011100011100, 0b1000010100001, 0b1000010100001, 0b1000010100001, 0, 0b0011100011100,
};

// OR a w x h pattern into rows at (ox, oy), optionally mirrored, wrapping around.
static void place(uint16_t *rows, const uint16_t *pattern, int w, int h, int ox, int oy, bool flip_x, bool flip_y) {
  for (int y = 0; y < h; y++) {
    const uint16_t line = pattern[flip_y ? h - 1 - y : y];
    for (int x = 0; x < w; x++) {
      if (!((line >> (flip_x ? x : w - 1 - x)) & 1))
        continue;
      const int px = ((ox + x) % 16 + 16) % 16, py = ((oy + y) % 16 + 16) % 16;
      rows[py] |= (uint16_t) (0x8000u >> px);
    }
  }
}

void Life::setup() { this->seed_pattern_(); }

void Life::dump_config() {
  ESP_LOGCONFIG(TAG, "Life:");
#ifdef USE_TIME
  ESP_LOGCONFIG(TAG, "  Time seed: %s", this->time_ != nullptr ? "yes" : "no");
#endif
  LOG_UPDATE_INTERVAL(this);
}

void Life::restart_(const uint16_t *rows) {
  memcpy(this->cells_, rows, sizeof(this->cells_));
  memcpy(this->born_, rows, sizeof(this->born_));
  for (auto &h : this->history_)
    h = 0xFFFFFFFFu;
  this->history_pos_ = 0;
  this->generation_ = 0;
  this->settled_ = 0;
  this->hold_ = 0;
}

void Life::seed_pattern_() {
  uint16_t rows[N] = {};
  const uint32_t r = random_uint32();
  const int jx = (int) (r % 5) - 2, jy = (int) ((r >> 4) % 5) - 2;  // a little off-centre
  const bool fx = (r >> 8) & 1, fy = (r >> 9) & 1;
  switch (this->next_pattern_) {
    case 0:
      place(rows, R_PENTOMINO, 3, 3, 6 + jx, 6 + jy, fx, fy);
      break;
    case 1:
      place(rows, ACORN, 7, 3, 4 + jx, 6 + jy, fx, fy);
      break;
    case 2:  // four gliders, each heading for another corner
      place(rows, GLIDER, 3, 3, 1, 1, false, false);
      place(rows, GLIDER, 3, 3, 12, 2, true, false);
      place(rows, GLIDER, 3, 3, 2, 12, false, true);
      place(rows, GLIDER, 3, 3, 11, 11, true, true);
      break;
    case 3:
      place(rows, PULSAR, 13, 13, 1 + (int) (r % 3), 1 + (int) ((r >> 4) % 3), false, false);
      break;
    case 4:
      place(rows, DIEHARD, 8, 3, 4 + jx, 6 + jy, fx, fy);
      break;
    default:  // random soup, ~30 % alive
      for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++)
          if (random_uint32() % 100 < 30)
            rows[y] |= (uint16_t) (0x8000u >> x);
      break;
  }
  this->next_pattern_ = (this->next_pattern_ + 1) % PATTERNS;
  this->restart_(rows);
}

bool Life::check_time_() {
#ifdef USE_TIME
  if (this->time_ == nullptr)
    return false;
  auto t = this->time_->now();
  if (!t.is_valid() || t.minute == this->last_minute_)
    return false;
  this->last_minute_ = t.minute;
  uint16_t rows[N];
  obegraensad_panel::time_rows(t.hour, t.minute, rows);
  this->restart_(rows);
  this->hold_ = TIME_HOLD_TICKS;
  return true;
#else
  return false;
#endif
}

uint32_t Life::hash_() const {
  uint32_t h = 2166136261u;  // FNV-1a over the rows
  for (uint16_t row : this->cells_) {
    h = (h ^ (row & 0xFF)) * 16777619u;
    h = (h ^ (row >> 8)) * 16777619u;
  }
  return h;
}

void Life::step_() {
  uint16_t next[N];
  for (int y = 0; y < N; y++) {
    const uint16_t up = this->cells_[(y + N - 1) % N], mid = this->cells_[y], dn = this->cells_[(y + 1) % N];
    const uint16_t in[8] = {rotl(up), up, rotr(up), rotl(mid), rotr(mid), rotl(dn), dn, rotr(dn)};
    // Bit-sliced neighbour count, modulo 8 (8 neighbours reads as 0: dead either way).
    uint16_t s0 = 0, s1 = 0, s2 = 0;
    for (uint16_t a : in) {
      const uint16_t c0 = s0 & a;
      s0 ^= a;
      const uint16_t c1 = s1 & c0;
      s1 ^= c0;
      s2 ^= c1;
    }
    // Alive next: exactly 3 neighbours, or 2 and alive now.
    next[y] = (uint16_t) (s1 & ~s2 & (s0 | mid));
  }
  for (int y = 0; y < N; y++) {
    this->born_[y] = static_cast<uint16_t>(next[y] & ~this->cells_[y]);
    this->cells_[y] = next[y];
  }
}

void Life::update() {
  if (millis() - this->last_render_ > PAUSE_AFTER_MS)
    return;  // not shown: pause, continue when it is drawn again
  if (this->check_time_())
    return;
  if (this->hold_ > 0) {
    this->hold_--;
    return;
  }
  if (this->settled_ > 0) {
    if (--this->settled_ == 0) {
      this->seed_pattern_();
    } else {
      this->step_();  // an oscillator keeps oscillating meanwhile
    }
    return;
  }

  this->step_();
  this->generation_++;
  bool empty = true;
  for (uint16_t row : this->cells_)
    empty &= row == 0;
  const uint32_t h = this->hash_();
  bool repeat = false;
  for (uint32_t old : this->history_)
    repeat |= old == h;
  this->history_[this->history_pos_] = h;
  this->history_pos_ = (this->history_pos_ + 1) % HISTORY;
  if (empty) {
    this->settled_ = SETTLED_TICKS / 4;  // a short dark moment
  } else if (repeat || this->generation_ >= MAX_GENERATIONS) {
    this->settled_ = SETTLED_TICKS;
  }
}

void Life::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  uint32_t dt = now - this->last_render_;
  if (this->last_render_ == 0u || dt > PAUSE_AFTER_MS) {
    // Returning after being hidden: snap phosphor cleanly to live cells.
    memset(this->glow_, 0, sizeof(this->glow_));
    for (int y = 0; y < N; y++)
      for (int x = 0; x < N; x++)
        if (this->cells_[y] & (0x8000u >> x))
          this->glow_[y][x] = static_cast<uint16_t>(BIRTH_LEVEL) << 8;
    dt = 0u;
  } else if (dt > 100u) {
    dt = 100u;
  }
  this->last_render_ = now;

  // Continuous 60 fps phosphor evolution:
  //   - Newborn cells (or held time digits) bloom swiftly toward BIRTH_LEVEL (255)
  //   - Mature surviving cells settle gently toward MATURE_LEVEL (208)
  //   - Dead cells decay smoothly over ~750 ms into deep dark phosphor trails
  const uint32_t rise = dt * 520u;     // ~125 ms 0 -> 255 bloom
  const uint32_t settle = dt * 110u;   // ~110 ms 255 -> 208 calm settle
  const uint32_t decay = dt * 72u;     // ~740 ms 208 -> 0 multi-gen afterglow

  for (int y = 0; y < N; y++) {
    for (int x = 0; x < N; x++) {
      const uint16_t b = static_cast<uint16_t>(0x8000u >> x);
      uint16_t &g = this->glow_[y][x];
      if (this->cells_[y] & b) {
        const uint16_t target =
            static_cast<uint16_t>((this->hold_ > 0 || (this->born_[y] & b)) ? BIRTH_LEVEL : MATURE_LEVEL) << 8;
        if (g < target) {
          const uint32_t n = static_cast<uint32_t>(g) + rise;
          g = n > target ? target : static_cast<uint16_t>(n);
        } else if (g > target) {
          const uint32_t n = g > settle ? (g - settle) : 0u;
          g = n < target ? target : static_cast<uint16_t>(n);
        }
      } else if (g > 0u) {
        g = g > decay ? static_cast<uint16_t>(g - decay) : 0u;
      }
      const uint8_t out = static_cast<uint8_t>(g >> 8);
      if (out > 0u)
        canvas.set(x, y, out);
    }
  }
}

}  // namespace life
}  // namespace esphome
