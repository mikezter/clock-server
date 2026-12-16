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
// = most significant bit). With PLANES = 7 (7-bit BCM, 128 grey levels), the
// top 7 bits of `level` are stored in plane[0..6] and shifted out with binary
// weighted on-times by the panel driver. Override at compile time with
// -DOBEGRAENSAD_BCM_PLANES=N (set automatically by display.py from bcm_preset).
// Header-only and free of ESPHome dependencies, so the host simulator uses
// the very same code.
#ifndef OBEGRAENSAD_BCM_PLANES
#define OBEGRAENSAD_BCM_PLANES 7
#endif

struct Canvas {
  static constexpr int SIZE = 16;
  static constexpr int PLANES = OBEGRAENSAD_BCM_PLANES;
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

  // Read back a pixel's quantized brightness level (top PLANES bits, 0..255).
  uint8_t get(int x, int y) const {
    if ((unsigned) x >= (unsigned) SIZE || (unsigned) y >= (unsigned) SIZE)
      return 0;
    const uint16_t b = col_bit(x);
    uint8_t level = 0;
    for (int p = 0; p < PLANES; p++) {
      if (this->plane[p][y] & b)
        level |= (uint8_t) (1u << (7 - p));
    }
    return level;
  }

  // Set a pixel only if `level` is brighter than its current quantized value.
  void set_max(int x, int y, uint8_t level) {
    if (level > this->get(x, y))
      this->set(x, y, level);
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
