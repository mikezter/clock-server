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

// Matrix code rain for a 16x16 binary (on/off) display.
//
// Unlike a plain "falling line", the drops behave like the film: a drop's
// head writes a glyph into every cell it passes, and the glyph stays where it
// was written while the head moves on. Each cell then fades on its own and
// disappears at a random moment, so the trail behind a head dissolves
// irregularly instead of being cut off at a fixed length. A few glyphs mutate
// all the time (they flicker in and out), the rain swells and calms down in
// slow waves, and every drop has its own speed and trail length.
//
// With a time source, the current time (HH over MM, 3x5 digits) crystallises
// out of the rain every 30 s: fast "writer" drops run down the digit columns;
// the digit pixels they pass stay lit for 10 s while the cells between them
// are wiped dark, then the digits dissolve back into the rain.
//
// Everything is timed by millis(), not by frames, and there is no temporal
// dithering: a pixel is either on or off for as long as it is meant to be, so
// nothing flickers at the frame rate.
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
    int8_t x;
    int8_t y;        // row of the head; negative = still above the top
    uint8_t level;   // brightness written into each cell (sets the trail length)
    uint8_t period;  // ms per row
    uint32_t last;   // time of the last step
  };

  void reset_(uint32_t now);
  void step_drops_(uint32_t now);
  void fade_();
  void spawn_rain_();
  void update_reveal_(uint32_t now);
  bool spawn_(int x, int y, uint8_t period, uint8_t level, uint32_t now);
  void write_cell_(int x, int y, uint8_t level);
  uint32_t rand_();
  bool held_(int x, int y) const { return (this->hold_[y] >> x) & 1; }

  // Per cell: glyph strength, which only ever fades, and the strength below
  // which the glyph is no longer drawn. A random threshold per cell makes the
  // trail dissolve pixel by pixel; 255 = a gap in the glyph, never drawn.
  uint8_t level_[SIZE][SIZE]{};
  uint8_t cut_[SIZE][SIZE]{};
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
  uint32_t last_fade_{0};
  uint32_t last_spawn_{0};
  uint32_t rng_{0x2545F491};

#ifdef USE_TIME
  time::RealTimeClock *time_{nullptr};
#endif
};

}  // namespace matrix_rain
}  // namespace esphome
