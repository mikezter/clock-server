#include "tetris.h"

#include <cstdlib>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace tetris {

static const char *const TAG = "tetris";

// The seven tetrominoes in their spawn orientation: bounding box size and the
// four cells (x, y) inside it. Rotating clockwise maps (x, y) to
// (size - 1 - y, x) within the box.
struct Shape {
  uint8_t size;
  uint8_t cells[4][2];
};
static constexpr Shape SHAPES[7] = {
    {4, {{0, 1}, {1, 1}, {2, 1}, {3, 1}}},  // I
    {2, {{0, 0}, {1, 0}, {0, 1}, {1, 1}}},  // O
    {3, {{1, 0}, {0, 1}, {1, 1}, {2, 1}}},  // T
    {3, {{1, 0}, {2, 0}, {0, 1}, {1, 1}}},  // S
    {3, {{0, 0}, {1, 0}, {1, 1}, {2, 1}}},  // Z
    {3, {{0, 0}, {0, 1}, {1, 1}, {2, 1}}},  // J
    {3, {{2, 0}, {0, 1}, {1, 1}, {2, 1}}},  // L
};

// Cell i of piece `type` in rotation `rot` (0..3), relative to its box.
static void cell(uint8_t type, uint8_t rot, int i, int &x, int &y) {
  const Shape &s = SHAPES[type];
  x = s.cells[i][0];
  y = s.cells[i][1];
  for (uint8_t r = 0; r < rot; r++) {
    int t = x;
    x = s.size - 1 - y;
    y = t;
  }
}

static int spawn_x(uint8_t type) { return (16 - SHAPES[type].size) / 2; }

void Tetris::setup() { this->new_game_(); }

void Tetris::dump_config() {
  ESP_LOGCONFIG(TAG, "Tetris:");
  LOG_UPDATE_INTERVAL(this);
}

void Tetris::new_game_() {
  memset(this->rows_, 0, sizeof(this->rows_));
  this->bag_pos_ = 7;
  this->spawn_();
}

bool Tetris::fits_(uint8_t type, uint8_t rot, int px, int py) const {
  for (int i = 0; i < 4; i++) {
    int x, y;
    cell(type, rot, i, x, y);
    x += px;
    y += py;
    if (x < 0 || x >= W || y >= H)
      return false;
    if (y >= 0 && (this->rows_[y] & (1u << x)))
      return false;
  }
  return true;
}

void Tetris::spawn_() {
  if (this->bag_pos_ >= 7) {  // refill and shuffle (Fisher-Yates)
    for (uint8_t i = 0; i < 7; i++)
      this->bag_[i] = i;
    for (int i = 6; i > 0; i--) {
      int j = random_uint32() % (i + 1);
      uint8_t t = this->bag_[i];
      this->bag_[i] = this->bag_[j];
      this->bag_[j] = t;
    }
    this->bag_pos_ = 0;
  }
  this->type_ = this->bag_[this->bag_pos_++];
  this->rot_ = 0;
  this->px_ = spawn_x(this->type_);
  this->py_ = 0;
  if (!this->fits_(this->type_, 0, this->px_, this->py_) || !this->plan_()) {
    this->phase_ = Phase::GAME_OVER;
    this->timer_ = 0;
    return;
  }
  this->phase_ = Phase::MOVE;
}

// Board features after a placement; higher is better. Weights after Yiyuan
// Lee's "El-Tetris"-style linear evaluation (lines, height, holes, bumpiness).
int Tetris::score_(const uint16_t *rows) const {
  int lines = 0;
  uint16_t board[H];
  int n = H;
  for (int y = H - 1; y >= 0; y--) {  // drop full rows, keep the rest stacked
    if (rows[y] == 0xFFFF) {
      lines++;
    } else {
      board[--n] = rows[y];
    }
  }
  for (int y = 0; y < n; y++)
    board[y] = 0;

  int height[W];
  int holes = 0;
  for (int x = 0; x < W; x++) {
    height[x] = 0;
    bool covered = false;
    for (int y = 0; y < H; y++) {
      bool filled = board[y] & (1u << x);
      if (filled && !covered) {
        height[x] = H - y;
        covered = true;
      } else if (!filled && covered) {
        holes++;
      }
    }
  }
  int total = 0, bump = 0;
  for (int x = 0; x < W; x++) {
    total += height[x];
    if (x > 0)
      bump += abs(height[x] - height[x - 1]);
  }
  return 76 * lines - 51 * total - 36 * holes - 18 * bump;
}

bool Tetris::plan_() {
  const int sx = spawn_x(this->type_);
  bool found = false;
  int best = 0;
  for (uint8_t rot = 0; rot < 4; rot++) {
    // Rotations happen at the spawn position: every step must fit there.
    if (!this->fits_(this->type_, rot, sx, this->py_))
      break;
    for (int dir = -1; dir <= 1; dir += 2) {
      // Slide from the spawn column until blocked; the start column is
      // scored once (dir = -1).
      for (int x = (dir < 0 ? sx : sx + 1); this->fits_(this->type_, rot, x, this->py_); x += dir) {
        int y = this->py_;
        while (this->fits_(this->type_, rot, x, y + 1))
          y++;
        uint16_t rows[H];
        memcpy(rows, this->rows_, sizeof(rows));
        for (int i = 0; i < 4; i++) {
          int cx, cy;
          cell(this->type_, rot, i, cx, cy);
          if (y + cy >= 0)
            rows[y + cy] |= 1u << (x + cx);
        }
        int s = this->score_(rows) + (int) (random_uint32() % NOISE);
        if (!found || s > best) {
          found = true;
          best = s;
          this->target_rot_ = rot;
          this->target_x_ = x;
        }
      }
    }
  }
  return found;
}

void Tetris::lock_() {
  for (int i = 0; i < 4; i++) {
    int x, y;
    cell(this->type_, this->rot_, i, x, y);
    if (this->py_ + y >= 0)
      this->rows_[this->py_ + y] |= 1u << (this->px_ + x);
  }
  this->full_rows_ = 0;
  for (int y = 0; y < H; y++)
    if (this->rows_[y] == 0xFFFF)
      this->full_rows_ |= 1u << y;
  if (this->full_rows_) {
    this->phase_ = Phase::WIPE;
    this->timer_ = 0;
  } else {
    this->spawn_();
  }
}

void Tetris::update() {
  if (millis() - this->last_render_ > PAUSE_AFTER_MS)
    return;  // not shown: pause, continue when it is drawn again
  switch (this->phase_) {
    case Phase::MOVE:
      // One step per tick: rotate first, then slide (the plan checked that
      // every step fits). Once in place, fall in the same tick.
      if (this->rot_ != this->target_rot_) {
        this->rot_++;
        return;
      }
      if (this->px_ != this->target_x_) {
        this->px_ += this->px_ < this->target_x_ ? 1 : -1;
        return;
      }
      this->phase_ = Phase::DROP;
      // fall through
    case Phase::DROP:
      if (this->fits_(this->type_, this->rot_, this->px_, this->py_ + 1)) {
        this->py_++;
      } else {
        this->lock_();
      }
      return;

    case Phase::WIPE:
      if (++this->timer_ < WIPE_TICKS)
        return;
      {  // collapse: keep the rows that were not full, stacked at the bottom
        int n = H;
        for (int y = H - 1; y >= 0; y--)
          if (!(this->full_rows_ & (1u << y)))
            this->rows_[--n] = this->rows_[y];
        while (n > 0)
          this->rows_[--n] = 0;
      }
      this->full_rows_ = 0;
      this->spawn_();
      return;

    case Phase::GAME_OVER:
      if (++this->timer_ >= GAME_OVER_TICKS)
        this->phase_ = Phase::SINK;
      return;

    case Phase::SINK: {  // the stack sinks out of the bottom, one row per tick
      bool empty = true;
      for (int y = H - 1; y > 0; y--) {
        this->rows_[y] = this->rows_[y - 1];
        empty &= this->rows_[y] == 0;
      }
      this->rows_[0] = 0;
      if (empty)
        this->new_game_();
      return;
    }
  }
}

void Tetris::render(obegraensad_panel::Canvas &canvas) {
  this->last_render_ = millis();
  // Wipe full rows from the middle outwards: after t ticks the 2t middle
  // columns are dark.
  const int t = this->phase_ == Phase::WIPE ? this->timer_ + 1 : 0;
  for (int y = 0; y < H; y++) {
    uint16_t row = this->rows_[y];
    if (row == 0)
      continue;
    const bool wiping = this->full_rows_ & (1u << y);
    for (int x = 0; x < W; x++) {
      if (!(row & (1u << x)))
        continue;
      if (wiping && x >= W / 2 - t && x < W / 2 + t)
        continue;
      canvas.set(x, y);
    }
  }
  if (this->phase_ == Phase::MOVE || this->phase_ == Phase::DROP) {
    for (int i = 0; i < 4; i++) {
      int x, y;
      cell(this->type_, this->rot_, i, x, y);
      if (this->py_ + y >= 0)
        canvas.set(this->px_ + x, this->py_ + y);
    }
  }
}

}  // namespace tetris
}  // namespace esphome
