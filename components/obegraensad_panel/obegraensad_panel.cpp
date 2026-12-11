// LED index mapping based on https://github.com/frumperino/FrekvensPanel
// by /u/frumperino (goodwires.org).

#include "obegraensad_panel.h"

#include "esphome/core/log.h"

namespace esphome {
namespace obegraensad_panel {

static const char *const TAG = "obegraensad_panel";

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

static inline uint8_t led_index(int x, int y) {
  const uint8_t *lookup = (y > 7) ? LOOKUP_BOTTOM : LOOKUP_TOP;
  int offset = (7 - (y % 8)) * 16;
  return (x % 2 == 0) ? lookup[x] - offset : lookup[x] + offset;
}

void ObegraensadPanel::setup() {
  this->latch_pin_->setup();
  this->clock_pin_->setup();
  this->data_pin_->setup();
  this->latch_ = this->latch_pin_->to_isr();
  this->clock_ = this->clock_pin_->to_isr();
  this->data_ = this->data_pin_->to_isr();
  this->latch_.digital_write(false);
  this->clock_.digital_write(false);
  this->build_bitmap_perm_();
}

void ObegraensadPanel::dump_config() {
  LOG_DISPLAY("", "Obegraensad Panel", this);
  LOG_PIN("  Latch Pin: ", this->latch_pin_);
  LOG_PIN("  Clock Pin: ", this->clock_pin_);
  LOG_PIN("  Data Pin: ", this->data_pin_);
  LOG_UPDATE_INTERVAL(this);
}

void ObegraensadPanel::update() {
  this->do_update_();
  this->write_frame_();
}

void ObegraensadPanel::fill(Color color) {
  uint16_t value = color.is_on() ? 0xFFFF : 0x0000;
  for (auto &word : this->frame_)
    word = value;
}

// Build the source->LED permutation once. The mapping is a bijection, so a
// single pass over the 256 source pixels fills it. The rotation transform
// mirrors DisplayBuffer::draw_pixel_at() exactly (the source pixel is passed
// as draw_pixel_at(col, row), i.e. x = col, y = row).
void ObegraensadPanel::build_bitmap_perm_() {
  for (int py = 0; py < SIZE; py++) {
    for (int px = 0; px < SIZE; px++) {
      int x = px, y = py;
      switch (this->rotation_) {
        case display::DISPLAY_ROTATION_90_DEGREES: {
          int t = x;
          x = y;
          y = t;
          x = SIZE - x - 1;
          break;
        }
        case display::DISPLAY_ROTATION_180_DEGREES:
          x = SIZE - x - 1;
          y = SIZE - y - 1;
          break;
        case display::DISPLAY_ROTATION_270_DEGREES: {
          int t = x;
          x = y;
          y = t;
          y = SIZE - y - 1;
          break;
        }
        default:
          break;
      }
      this->bitmap_perm_[led_index(x, y)] = (uint8_t) (py * SIZE + px);
    }
  }
}

void HOT ObegraensadPanel::set_bitmap(const uint16_t *rows) {
  for (int word = 0; word < SIZE; word++) {
    uint16_t value = 0;
    for (int bit = 0; bit < 16; bit++) {
      uint8_t src = this->bitmap_perm_[word + 16 * bit];
      if (rows[src >> 4] & (uint16_t) (1u << (15 - (src & 15))))
        value |= (uint16_t) (1u << bit);
    }
    this->frame_[word] = value;
  }
}

void HOT ObegraensadPanel::draw_absolute_pixel_internal(int x, int y, Color color) {
  if (x < 0 || y < 0 || x >= SIZE || y >= SIZE)
    return;
  uint8_t index = led_index(x, y);
  uint16_t mask = 1u << (index / 16);
  if (color.is_on()) {
    this->frame_[index % 16] |= mask;
  } else {
    this->frame_[index % 16] &= ~mask;
  }
}

void HOT ObegraensadPanel::write_frame_() {
  for (uint16_t word : this->frame_) {
    for (int bit = 0; bit < 16; bit++) {
      this->data_.digital_write(word & 0x01);
      word >>= 1;
      this->clock_.digital_write(true);
      delayMicroseconds(1);
      this->clock_.digital_write(false);
    }
  }
  this->latch_.digital_write(true);
  delayMicroseconds(1);
  this->latch_.digital_write(false);
}

}  // namespace obegraensad_panel
}  // namespace esphome
