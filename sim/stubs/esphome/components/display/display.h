#pragma once
// Simulator stub of esphome::display::Display: a plain 16x16 on/off buffer,
// rows with MSB = leftmost pixel (the same layout as the Worker's /img rows).
// No rotation: the simulator shows the logical picture.
#include <cstdint>
#include <cstring>

namespace esphome {
namespace display {

struct Color {
  bool on;
  bool is_on() const { return on; }
};
static constexpr Color COLOR_ON{true};
static constexpr Color COLOR_OFF{false};

class Display {
 public:
  static constexpr int SIZE = 16;
  void draw_pixel_at(int x, int y) { this->draw_pixel_at(x, y, COLOR_ON); }
  void draw_pixel_at(int x, int y, Color color) {
    if (x < 0 || y < 0 || x >= SIZE || y >= SIZE)
      return;
    uint16_t bit = (uint16_t) (0x8000u >> x);
    if (color.is_on()) {
      this->rows[y] |= bit;
    } else {
      this->rows[y] &= (uint16_t) ~bit;
    }
  }
  void clear() { memset(this->rows, 0, sizeof(this->rows)); }
  int get_width() const { return SIZE; }
  int get_height() const { return SIZE; }

  uint16_t rows[SIZE]{};
};

}  // namespace display
}  // namespace esphome
