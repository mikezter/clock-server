#pragma once

#include <cstdint>

namespace esphome {
namespace obegraensad_panel {

// 3x5 digits for the 16x16 panel, one row per entry, bit 2 = leftmost pixel.
// Shared by the animations that show the time (matrix rain, Life).
inline constexpr uint8_t DIGITS_3X5[10][5] = {
    {7, 5, 5, 5, 7},  // 0
    {2, 6, 2, 2, 7},  // 1
    {7, 1, 7, 4, 7},  // 2
    {7, 1, 7, 1, 7},  // 3
    {5, 5, 7, 1, 1},  // 4
    {7, 4, 7, 1, 7},  // 5
    {7, 4, 7, 5, 7},  // 6
    {7, 1, 1, 1, 1},  // 7
    {7, 5, 7, 5, 7},  // 8
    {7, 5, 7, 1, 7},  // 9
};

// Where the time goes: HH on rows 2..6, MM on rows 9..13, the two digits of
// each at columns 4..6 and 9..11.
inline constexpr int TIME_DIGIT_X[2] = {4, 9};
inline constexpr int TIME_DIGIT_Y[2] = {2, 9};

// The time as a 1-bit picture in canvas layout (16 rows, MSB = leftmost).
static inline void time_rows(int hour, int minute, uint16_t *rows) {
  const int digits[4] = {hour / 10, hour % 10, minute / 10, minute % 10};
  for (int y = 0; y < 16; y++)
    rows[y] = 0;
  for (int i = 0; i < 4; i++)
    for (int row = 0; row < 5; row++)
      for (int col = 0; col < 3; col++)
        if (DIGITS_3X5[digits[i]][row] & (4 >> col))
          rows[TIME_DIGIT_Y[i / 2] + row] |= (uint16_t) (0x8000u >> (TIME_DIGIT_X[i % 2] + col));
}

}  // namespace obegraensad_panel
}  // namespace esphome
