#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"

#ifdef USE_TIME
#include "esphome/components/time/real_time_clock.h"
#endif

namespace esphome {
namespace life {

// Conway's Game of Life on the 16x16 panel, wrapped around at the edges (a
// torus), one generation per update_interval.
//
// With a time source, every new minute writes the time (3x5 digits) onto the
// board; it stands for a moment and then decays into life. In between, and
// without a time source, it cycles through classic starts: R-pentomino,
// acorn, a glider fleet, a pulsar, diehard and random soup.
//
// The board is one uint16_t per row (canvas layout, MSB = leftmost). A
// generation is computed bit-parallel: the eight neighbour rows are summed
// with a 3-bit ripple counter, 16 cells per operation.
//
// A ring of the last HISTORY board hashes spots an empty board, still lifes
// and oscillators up to period HISTORY; the board then keeps running for
// SETTLED_TICKS so an oscillator can be watched, and a new start follows.
// MAX_GENERATIONS ends runs that never settle (gliders circle the torus
// forever).
//
// Cells bloom smoothly on birth (bright flash settling to a warm mature glow)
// and leave multi-generation phosphor tails as they die, interpolated at 60 fps.
// The game only plays while it is drawn; hidden, it pauses.
class Life : public PollingComponent {
 public:
#ifdef USE_TIME
  void set_time(time::RealTimeClock *time) { this->time_ = time; }
#endif

  void setup() override;
  void update() override;  // one generation
  void dump_config() override;

  // Draw the board into the panel's canvas; call every frame while shown.
  void render(obegraensad_panel::Canvas &canvas);

 protected:
  static constexpr int N = 16;
  static constexpr int HISTORY = 8;
  static constexpr uint8_t TIME_HOLD_TICKS = 14;  // the digits stand ~2 s
  static constexpr uint8_t SETTLED_TICKS = 30;    // a settled board stays ~4.5 s
  static constexpr uint16_t MAX_GENERATIONS = 700;
  static constexpr uint8_t MATURE_LEVEL = 208;
  static constexpr uint8_t BIRTH_LEVEL = 255;
  static constexpr uint32_t PAUSE_AFTER_MS = 1000;
  static constexpr uint8_t PATTERNS = 6;

  void step_();
  void restart_(const uint16_t *rows);
  void seed_pattern_();
  bool check_time_();
  uint32_t hash_() const;

  uint16_t cells_[N]{};
  uint16_t born_[N]{};
  uint16_t glow_[N][N]{};  // 8.8 fixed-point continuous perceptual phosphor (0..65280)
  uint32_t history_[HISTORY]{};
  uint8_t history_pos_{0};
  uint8_t hold_{0};     // ticks the board stands still (fresh time seed)
  uint8_t settled_{0};  // > 0: settled, ticks left until the next start
  uint16_t generation_{0};
  uint8_t next_pattern_{0};
  int8_t last_minute_{-1};
  uint32_t last_render_{0};

#ifdef USE_TIME
  time::RealTimeClock *time_{nullptr};
#endif
};

}  // namespace life
}  // namespace esphome
