#pragma once

#include <cstdint>
#include <cstring>

namespace esphome {
namespace obegraensad_panel {

// The logical 16x16 picture that animations, bitmaps and the clock draw into:
// row y, MSB = leftmost pixel (x = 0), the same layout as the Worker's
// GET /img/<id> rows. No rotation and no LED mapping: the panel applies both
// when it turns the canvas into its shift-register frame.
//
// A pixel has a brightness level 0..255, stored as PLANES bit planes (plane 0
// = most significant bit). The panel is on/off today, so PLANES = 1 and a
// pixel is lit from level 128 up. Grey levels via binary code modulation
// (BCM) would raise PLANES and let the panel shift out the planes with
// weighted on-times; code that draws with levels needs no change for that.
// Header-only and free of ESPHome dependencies, so the host simulator uses
// the very same code.
struct Canvas {
  static constexpr int SIZE = 16;
  static constexpr int PLANES = 1;
  static constexpr uint8_t FULL = 255;

  uint16_t plane[PLANES][SIZE]{};

  static constexpr uint16_t col_bit(int x) { return (uint16_t) (0x8000u >> x); }

  void clear() { memset(this->plane, 0, sizeof(this->plane)); }

  // Set a pixel to `level` (overwrites; level 0 turns it off). Clipped.
  void set(int x, int y, uint8_t level = FULL) {
    if ((unsigned) x >= (unsigned) SIZE || (unsigned) y >= (unsigned) SIZE)
      return;
    const uint16_t b = col_bit(x);
    for (int p = 0; p < PLANES; p++) {
      if ((level >> (7 - p)) & 1) {
        this->plane[p][y] |= b;
      } else {
        this->plane[p][y] &= (uint16_t) ~b;
      }
    }
  }

  // True if the pixel is lit at all.
  bool lit(int x, int y) const {
    if ((unsigned) x >= (unsigned) SIZE || (unsigned) y >= (unsigned) SIZE)
      return false;
    return (this->lit_row(y) & col_bit(x)) != 0;
  }

  // The lit pixels of row y (any plane), MSB = leftmost.
  uint16_t lit_row(int y) const {
    uint16_t r = 0;
    for (int p = 0; p < PLANES; p++)
      r |= this->plane[p][y];
    return r;
  }

  int lit_count() const {
    int n = 0;
    for (int y = 0; y < SIZE; y++)
      n += __builtin_popcount(this->lit_row(y));
    return n;
  }

  // A 1-bit bitmap (16 rows, MSB = leftmost) at full brightness.
  void load_rows(const uint16_t *rows) {
    for (int p = 0; p < PLANES; p++)
      memcpy(this->plane[p], rows, sizeof(this->plane[p]));
  }
};

}  // namespace obegraensad_panel
}  // namespace esphome
