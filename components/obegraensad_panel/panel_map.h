#pragma once

// LED mapping of the Obegränsad panel, free of ESPHome dependencies so a host
// test can check the real code. The OBEGRÄNSAD LED table is from
// https://github.com/phiten/esphome-ikea-led-matrix, whose driver is based on
// https://github.com/frumperino/FrekvensPanel by /u/frumperino (goodwires.org).

#include <cstdint>

namespace esphome {
namespace obegraensad_panel {

// The panel is wired as 2x8 blocks of 2 columns. Within each column the LED
// index changes by 16 per row, running up in odd columns and down in even ones:
//
//  +---------+---------+---------+---------+---------+
//  |  +----+ |  +----+ |  +----+ |  +----+ |  +----+ |
//  |  |    | |  |    | |  |    | |  |    | |  |    | |
//  |  v    | |  v    | |  v    | |  v    | |  v    | |
//  | 254  14 |253   13 |  <...>  |242    2 |241    1 |   rows 0-7
//  +---------+---------+---------+---------+---------+
//  |  +----+ |  +----+ |  +----+ |  +----+ |  +----+ |
//  |  |    | |  |    | |  |    | |  |    | |  |    | |
//  |  v    | |  v    | |  v    | |  v    | |  v    | |
//  | 255  15 | 252  12 |  <...>  | 243   3 | 240   0 |   rows 8-15
//  +---------+---------+---------+---------+---------+
//
// The tables hold the index of the bottom LED of each column in each half.
static const uint8_t LOOKUP_TOP[16] = {254, 14, 253, 13, 250, 10, 249, 9, 246, 6, 245, 5, 242, 2, 241, 1};
static const uint8_t LOOKUP_BOTTOM[16] = {255, 15, 252, 12, 251, 11, 248, 8, 247, 7, 244, 4, 243, 3, 240, 0};

// LED index of the physical pixel (x, y). LED i lives at frame[i % 16], bit i / 16.
static inline uint8_t led_index(int x, int y) {
  const uint8_t *lookup = (y > 7) ? LOOKUP_BOTTOM : LOOKUP_TOP;
  int offset = (7 - (y % 8)) * 16;
  return (x % 2 == 0) ? lookup[x] - offset : lookup[x] + offset;
}

// Rotation in quarter turns clockwise (0..3), as display: rotation: 0/90/180/270.
// Fills perm[led] = source pixel (row * 16 + col) of the logical picture that
// drives LED `led`. The transform is the one ESPHome's
// DisplayBuffer::draw_pixel_at() applies, so a logical picture comes out
// exactly as if it had been drawn pixel by pixel on a rotated display.
static inline void build_perm(int quarter_turns, uint8_t *perm) {
  constexpr int SIZE = 16;
  for (int py = 0; py < SIZE; py++) {
    for (int px = 0; px < SIZE; px++) {
      int x = px, y = py;
      switch (quarter_turns & 3) {
        case 1: {
          int t = x;
          x = y;
          y = t;
          x = SIZE - x - 1;
          break;
        }
        case 2:
          x = SIZE - x - 1;
          y = SIZE - y - 1;
          break;
        case 3: {
          int t = x;
          x = y;
          y = t;
          y = SIZE - y - 1;
          break;
        }
        default:
          break;
      }
      perm[led_index(x, y)] = (uint8_t) (py * SIZE + px);
    }
  }
}

// Turn one bit plane of the logical picture (16 rows, MSB = leftmost) into
// the shift-register frame through the permutation.
static inline void rows_to_frame(const uint8_t *perm, const uint16_t *rows, uint16_t *frame) {
  for (int word = 0; word < 16; word++) {
    uint16_t value = 0;
    for (int bit = 0; bit < 16; bit++) {
      uint8_t src = perm[word + 16 * bit];
      if (rows[src >> 4] & (uint16_t) (0x8000u >> (src & 15)))
        value |= (uint16_t) (1u << bit);
    }
    frame[word] = value;
  }
}

// Pack the 16x16-bit frame into 8 little-endian 32-bit words for ESP8266 HSPI
// FIFO registers SPI1W0..SPI1W7 (SPIUWRBYO=0, SPICWBO=1: word 0..7, byte 0..3,
// bit 0..7 -> bit-identical to shifting frame[0..15] LSB-first). Explicit
// packing avoids unaligned 32-bit loads on Xtensa.
static inline void pack_frame_words(const uint16_t *frame, uint32_t *words) {
  for (int i = 0; i < 8; i++) {
    words[i] = static_cast<uint32_t>(frame[2 * i]) | (static_cast<uint32_t>(frame[2 * i + 1]) << 16);
  }
}

// Precompute permutation directly in ESP8266 HSPI FIFO order:
// hspi_perm[i * 32 + bit] = source pixel (row * 16 + col) for words[i], bit `bit`.
// Produces bit-identical output to rows_to_frame() + pack_frame_words() in one pass.
static inline void build_hspi_perm(int quarter_turns, uint8_t *hspi_perm) {
  uint8_t perm[256];
  build_perm(quarter_turns, perm);
  for (int i = 0; i < 8; i++) {
    for (int bit = 0; bit < 16; bit++) {
      hspi_perm[i * 32 + bit] = perm[(2 * i) + 16 * bit];
      hspi_perm[i * 32 + 16 + bit] = perm[(2 * i + 1) + 16 * bit];
    }
  }
}

// Single-pass conversion from one logical bit plane (16 rows, MSB = leftmost)
// directly into 8 little-endian 32-bit HSPI FIFO words, with an all-zero fast path.
static inline void rows_to_hspi_words(const uint8_t *hspi_perm, const uint16_t *rows, uint32_t *words) {
  uint16_t any = 0;
  for (int r = 0; r < 16; r++)
    any |= rows[r];
  if (any == 0) {
    for (int i = 0; i < 8; i++)
      words[i] = 0u;
    return;
  }
  const uint8_t *p = hspi_perm;
  for (int i = 0; i < 8; i++) {
    uint32_t value = 0;
    for (int bit = 0; bit < 32; bit++) {
      uint8_t src = *p++;
      if (rows[src >> 4] & static_cast<uint16_t>(0x8000u >> (src & 15)))
        value |= (1u << bit);
    }
    words[i] = value;
  }
}

}  // namespace obegraensad_panel
}  // namespace esphome
