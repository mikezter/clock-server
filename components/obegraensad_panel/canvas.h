#pragma once

#include <cstdint>
#include <cstring>

#include "tone_curve.h"

namespace esphome {
namespace obegraensad_panel {

// The logical 16x16 picture that animations, bitmaps and the clock draw into:
// row y, MSB = leftmost pixel (x = 0), the same layout as the Worker's
// GET /img/<id> rows. No rotation and no LED mapping: the panel applies both
// when it turns the canvas into its shift-register frame.
//
// Animations always draw in perceptual brightness 0..255 via set() / set_max().
// Canvas converts perceptual values to PLANES-bit linear BCM duty (plane 0 =
// MSB, plane PLANES-1 = LSB) through the panel's compile-time tone curve
// (-DOBEGRAENSAD_TONE_CURVE: 0=linear, 1=quad, 2=cie1931, configured via YAML
// `tone_curve:`). Override bit depth with -DOBEGRAENSAD_BCM_PLANES=N (set by
// display.py from bcm_preset, up to 10-bit / 1024 levels @ 60 fps).
// Header-only and free of ESPHome dependencies, so the host simulator uses
// the very same code.
#ifndef OBEGRAENSAD_BCM_PLANES
#define OBEGRAENSAD_BCM_PLANES 7
#endif

struct Canvas {
  static constexpr int SIZE = 16;
  static constexpr int PLANES = OBEGRAENSAD_BCM_PLANES;
  static constexpr ToneCurve CURVE = static_cast<ToneCurve>(OBEGRAENSAD_TONE_CURVE);
  static constexpr uint8_t FULL = 255;
  static constexpr uint16_t MAX_LINEAR = static_cast<uint16_t>((1u << PLANES) - 1u);

  uint16_t plane[PLANES][SIZE]{};

  static constexpr uint16_t col_bit(int x) { return (uint16_t) (0x8000u >> x); }

  static inline uint16_t encode_level(uint8_t perceptual) {
    return tone_encode<PLANES, CURVE>(perceptual);
  }

  static inline uint8_t decode_level(uint16_t linear) {
    return tone_decode<PLANES, CURVE>(linear);
  }

  void clear() { memset(this->plane, 0, sizeof(this->plane)); }

  // Write a raw PLANES-bit linear BCM duty value (0..MAX_LINEAR). Clipped.
  void set_linear(int x, int y, uint16_t linear) {
    if ((unsigned) x >= (unsigned) SIZE || (unsigned) y >= (unsigned) SIZE)
      return;
    const uint16_t b = col_bit(x);
    for (int p = 0; p < PLANES; p++) {
      if ((linear >> (PLANES - 1 - p)) & 1u) {
        this->plane[p][y] |= b;
      } else {
        this->plane[p][y] &= (uint16_t) ~b;
      }
    }
  }

  // Read back a pixel's raw PLANES-bit linear BCM duty value (0..MAX_LINEAR).
  uint16_t get_linear(int x, int y) const {
    if ((unsigned) x >= (unsigned) SIZE || (unsigned) y >= (unsigned) SIZE)
      return 0;
    const uint16_t b = col_bit(x);
    uint16_t linear = 0;
    for (int p = 0; p < PLANES; p++) {
      if (this->plane[p][y] & b)
        linear |= static_cast<uint16_t>(1u << (PLANES - 1 - p));
    }
    return linear;
  }

  // Set a pixel to perceptual brightness `level` (0..255).
  void set(int x, int y, uint8_t level = FULL) {
    this->set_linear(x, y, encode_level(level));
  }

  // Explicitly set a pixel using the CIE 1931 lightness LUT regardless of CURVE.
  void set_cie(int x, int y, uint8_t perceptual) {
    this->set_linear(x, y, cie1931_to_linear<PLANES>(perceptual));
  }

  // Read back a pixel's perceptual brightness level (0..255).
  uint8_t get(int x, int y) const {
    return decode_level(this->get_linear(x, y));
  }

  // Set a pixel only if `level` is brighter than its current value.
  // Compares in linear space (monotonic under all tone curves).
  void set_max(int x, int y, uint8_t level) {
    const uint16_t lin = encode_level(level);
    if (lin > this->get_linear(x, y))
      this->set_linear(x, y, lin);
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

  // A grey bitmap: 256 perceptual levels (0..255), row by row.
  void load_levels(const uint8_t *levels) {
    for (int i = 0; i < SIZE * SIZE; i++)
      this->set(i % SIZE, i / SIZE, levels[i]);
  }
};

}  // namespace obegraensad_panel
}  // namespace esphome
