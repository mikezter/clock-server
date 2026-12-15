#include "transition.h"

namespace esphome {
namespace obegraensad_panel {

static constexpr int SIZE = Canvas::SIZE;
static constexpr int PLANES = Canvas::PLANES;

uint32_t Transition::duration(Kind kind) {
  switch (kind) {
    case Kind::DISSOLVE:
      return 500;
    case Kind::WIPE:
      return 450;
    case Kind::FALL:
      return 600;
    case Kind::DIP:
      return 400;
    default:
      return 0;
  }
}

void Transition::start(const Canvas &from, uint32_t now, uint32_t random) {
  static constexpr Kind KINDS[4] = {Kind::DISSOLVE, Kind::WIPE, Kind::FALL, Kind::DIP};
  this->start(from, now, random, KINDS[random % 4]);
}

void Transition::start(const Canvas &from, uint32_t now, uint32_t random, Kind kind) {
  // FALL falls (from the top); WIPE sweeps from any side.
  const uint8_t dir = kind == Kind::FALL ? 1 : (uint8_t) ((random >> 8) & 3);
  this->start(from, now, random, kind, dir);
}

void Transition::start(const Canvas &from, uint32_t now, uint32_t random, Kind kind, uint8_t dir) {
  this->from_ = from;
  this->kind_ = kind;
  this->dir_ = dir & 3;
  this->start_ = now;
  this->seed_ = random;
}

void Transition::start_coded(const Canvas &from, uint32_t now, uint32_t random, uint8_t code) {
  const uint8_t kind = code / 4;
  if (kind < (uint8_t) Kind::DISSOLVE || kind > (uint8_t) Kind::DIP) {
    this->start(from, now, random);
    return;
  }
  this->start(from, now, random, (Kind) kind, code & 3);
}

// A fixed pseudo-random byte per pixel and seed: the order of the dissolve.
static uint8_t pixel_rank(int i, uint32_t seed) {
  uint32_t v = (uint32_t) (i + 1) * 2654435761u ^ seed;
  v ^= v >> 15;
  v *= 0x2c1b3c6du;
  v ^= v >> 12;
  return (uint8_t) (v >> 8);
}

// The picture `src` moved by `shift` pixels away from side `dir` (0 left,
// 1 top, 2 right, 3 bottom; negative = towards it), empty pixels coming in.
// |shift| <= SIZE.
static void shift_away(const uint16_t *src, uint8_t dir, int shift, uint16_t *dst) {
  if (dir == 3 || dir == 2)
    shift = -shift;  // away from the bottom/right = up/left
  if (dir & 1) {
    for (int y = 0; y < SIZE; y++) {
      int sy = y - shift;
      dst[y] = (sy >= 0 && sy < SIZE) ? src[sy] : 0;
    }
  } else {
    // Moving right (larger x) is towards the LSB.
    for (int y = 0; y < SIZE; y++)
      dst[y] = shift >= 0 ? (uint16_t) ((uint32_t) src[y] >> shift) : (uint16_t) ((uint32_t) src[y] << -shift);
  }
}

float Transition::apply(Canvas &screen, uint32_t now) {
  if (this->kind_ == Kind::NONE)
    return 1.0f;
  const uint32_t dur = duration(this->kind_);
  const uint32_t elapsed = now - this->start_;
  if (elapsed >= dur) {
    this->kind_ = Kind::NONE;
    return 1.0f;
  }
  // Progress 0..255.
  const uint32_t p = elapsed * 256 / dur;

  switch (this->kind_) {
    case Kind::DISSOLVE:
      for (int y = 0; y < SIZE; y++) {
        uint16_t take_new = 0;  // bit set: this pixel already shows the new picture
        for (int x = 0; x < SIZE; x++)
          if (pixel_rank(y * SIZE + x, this->seed_) < p)
            take_new |= Canvas::col_bit(x);
        for (int pl = 0; pl < PLANES; pl++)
          screen.plane[pl][y] = (screen.plane[pl][y] & take_new) | (this->from_.plane[pl][y] & ~take_new);
      }
      break;

    case Kind::WIPE: {
      // The bar runs from -1 to SIZE (both off screen); the lines it has
      // passed show the new picture, the ones ahead still the old.
      const int pos = (int) (p * (SIZE + 2) / 256) - 1;
      const int n = pos < 0 ? 0 : pos;           // lines already passed, 0..SIZE
      const bool vertical = this->dir_ & 1;  // bar is a row moving along y
      const bool reverse = this->dir_ & 2;   // right-to-left / bottom-to-top
      // Horizontal: passed columns are x < n (MSB side), reversed x >= SIZE - n.
      const uint16_t cols = reverse ? (uint16_t) (0xFFFFu >> (SIZE - n)) : (uint16_t) (0xFFFFu << (SIZE - n));
      const uint16_t bar_col = (pos >= 0 && pos < SIZE) ? Canvas::col_bit(reverse ? SIZE - 1 - pos : pos) : 0;
      for (int y = 0; y < SIZE; y++) {
        uint16_t take_new, bar;
        if (vertical) {
          const int line = reverse ? SIZE - 1 - y : y;
          take_new = line < pos ? 0xFFFF : 0;
          bar = line == pos ? 0xFFFF : 0;
        } else {
          take_new = cols;
          bar = bar_col;
        }
        for (int pl = 0; pl < PLANES; pl++) {
          uint16_t mixed = (screen.plane[pl][y] & take_new) | (this->from_.plane[pl][y] & ~take_new);
          screen.plane[pl][y] = mixed | bar;
        }
      }
      break;
    }

    case Kind::FALL: {
      // First half: the old picture falls out, away from side dir_
      // (accelerating); second half: the new one falls in from that side and
      // lands.
      uint16_t tmp[SIZE];
      if (p < 128) {
        const int q = (int) p;  // 0..127
        const int shift = (q * q * (SIZE + 1)) / (128 * 128);
        for (int pl = 0; pl < PLANES; pl++) {
          shift_away(this->from_.plane[pl], this->dir_, shift, tmp);
          for (int y = 0; y < SIZE; y++)
            screen.plane[pl][y] = tmp[y];
        }
      } else {
        const int q = 255 - (int) p;  // 127..0: distance still to fall
        const int shift = -((q * q * (SIZE + 1)) / (128 * 128));
        for (int pl = 0; pl < PLANES; pl++) {
          shift_away(screen.plane[pl], this->dir_, shift, tmp);
          for (int y = 0; y < SIZE; y++)
            screen.plane[pl][y] = tmp[y];
        }
      }
      break;
    }

    case Kind::DIP:
      if (p < 128) {
        screen = this->from_;
        return 1.0f - (float) p / 128.0f;
      }
      return (float) (p - 128) / 128.0f;

    default:
      break;
  }
  return 1.0f;
}

}  // namespace obegraensad_panel
}  // namespace esphome
