#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"

#ifdef USE_TIME
#include "esphome/components/time/real_time_clock.h"
#endif

namespace esphome {
namespace matrix_rain {

// Matrix digital rain for the 16x16 BCM display, inspired by classic CRT
// phosphor rain and parallax depth effects.
//
// Drops fall across three parallax depth layers (fast white-hot foreground,
// medium midground, slow dim background) with continuous 8.8 fixed-point
// sub-pixel head gliding at 60 fps. Each cell a drop passes inherits a
// continuous phosphor level, an organic decay rate, and a shimmering glyph
// texture that occasionally mutates/sparkles as it fades through deep dark
// grey levels.
//
// With a time source, the current time (HH over MM, 3x5 digits) crystallises
// out of the rain every 30 s: fast foreground writer drops scan down the digit
// columns; digit pixels bloom and gently breathe while the plate around them
// fades dark, then the digits dissolve organically back into the rain.
class MatrixRain : public Component {
 public:
#ifdef USE_TIME
  void set_time(time::RealTimeClock *time) { this->time_ = time; }
#endif

  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  // Advance the animation to millis() and draw it into the panel's canvas.
  // Call once per frame from the display lambda while the rain is shown.
  // After a pause of more than a second it starts over from a dark screen.
  void render(obegraensad_panel::Canvas &canvas);

 protected:
  static constexpr int SIZE = 16;
  static constexpr int MAX_DROPS = 32;
  // Normal rain uses at most this many drops; the rest is kept free for the
  // writers that draw the time.
  static constexpr int MAX_RAIN_DROPS = 24;

  struct Drop {
    bool active;
    bool writer;
    int8_t x;
    int8_t last_row;     // last integer row written into level_[]
    int16_t y_fp;        // 8.8 fixed-point vertical head position (can start < 0)
    uint16_t speed;      // y_fp units per second (256 = 1 row/s)
    uint8_t head_peak;   // leading-head perceptual peak (depth-dependent)
    uint8_t trail_peak;  // body perceptual peak handed off to the cell
    uint8_t decay_rate;  // base phosphor decay rate (level_ units per ms)
  };

  void reset_(uint32_t now);
  void step_drops_(uint32_t dt_ms);
  void decay_and_shimmer_(uint32_t dt_ms, uint32_t now);
  void spawn_rain_(uint32_t now);
  void update_reveal_(uint32_t now);
  bool spawn_(int x, int start_row, uint16_t speed, uint8_t head_peak, uint8_t trail_peak, uint8_t decay_rate,
              bool writer);
  void write_cell_(int x, int y, const Drop &d);
  uint32_t rand_();
  bool held_(int x, int y) const { return (this->hold_[y] >> x) & 1; }

  // Per-cell continuous 8.8 fixed-point phosphor strength (0..65280), decay
  // rate (units/ms), and glyph shimmer multiplier (0..255, smoothly modulated).
  uint16_t level_[SIZE][SIZE]{};
  uint8_t decay_[SIZE][SIZE]{};
  uint8_t shimmer_[SIZE][SIZE]{};

  // Time reveal, one bit per cell (bit x of row y): the digit pixels, the
  // plate around them that drops wipe dark, and the digit pixels already
  // written and now held lit.
  uint16_t mask_[SIZE]{};
  uint16_t plate_[SIZE]{};
  uint16_t hold_[SIZE]{};
  bool revealing_{false};

  Drop drops_[MAX_DROPS]{};

  bool running_{false};
  uint32_t start_{0};
  uint32_t last_draw_{0};
  uint32_t last_spawn_{0};
  uint32_t last_mut_{0};
  uint32_t rng_{0x2545F491};

#ifdef USE_TIME
  time::RealTimeClock *time_{nullptr};
#endif
};

}  // namespace matrix_rain
}  // namespace esphome
