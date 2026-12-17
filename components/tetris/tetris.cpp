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

// Distinguishable perceptual greyscale "colors" (0..255) for I O T S Z J L.
// Kept in 112..232 so every piece is clearly readable without going too dark,
// leaving headroom up to 255 for the active piece, lock flash, and line clears.
static constexpr uint8_t PIECE_SHADE[7] = {
    232,  // I
    212,  // O
    190,  // T
    130,  // S
    112,  // Z
    150,  // J
    170,  // L
};

static inline uint8_t active_shade(uint8_t type) {
  const uint16_t s = static_cast<uint16_t>(PIECE_SHADE[type]) + 24u;
  return s > 255u ? 255u : static_cast<uint8_t>(s);
}

static inline uint8_t piece_shade_from_color(uint8_t c) {
  return (c >= 1 && c <= 7) ? PIECE_SHADE[c - 1] : 0u;
}

static inline uint32_t smooth256(uint32_t u) {
  if (u >= 256u)
    return 256u;
  return (u * u * (768u - 2u * u)) >> 16;
}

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
  memset(this->color_, 0, sizeof(this->color_));
  memset(this->sink_bottom_, 0, sizeof(this->sink_bottom_));
  this->bag_pos_ = 7;
  this->slide_interp_ = false;
  this->sink_interp_ = false;
  this->lock_count_ = 0;
  this->lock_ms_ = 0;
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
  this->prev_px_ = this->px_;
  this->prev_py_ = this->py_;
  this->slide_interp_ = false;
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
  this->lock_count_ = 0;
  this->lock_type_ = this->type_;
  this->lock_ms_ = millis();
  for (int i = 0; i < 4; i++) {
    int x, y;
    cell(this->type_, this->rot_, i, x, y);
    const int gx = this->px_ + x;
    const int gy = this->py_ + y;
    if (gy >= 0 && gy < H && gx >= 0 && gx < W) {
      this->rows_[gy] |= 1u << gx;
      this->color_[gy][gx] = static_cast<uint8_t>(this->type_ + 1u);
      this->lock_cells_[this->lock_count_++] = static_cast<uint8_t>(gy * W + gx);
    }
  }
  this->full_rows_ = 0;
  for (int y = 0; y < H; y++)
    if (this->rows_[y] == 0xFFFF)
      this->full_rows_ |= 1u << y;
  if (this->full_rows_) {
    this->phase_ = Phase::WIPE;
    this->timer_ = 0;
    this->wipe_start_ms_ = millis();
    this->lock_count_ = 0;
    this->slide_interp_ = false;
  } else {
    this->spawn_();
  }
}

void Tetris::update() {
  const uint32_t now = millis();
  if (now - this->last_render_ > PAUSE_AFTER_MS)
    return;  // not shown: pause, continue when it is drawn again
  this->last_tick_ms_ = now;
  this->sink_interp_ = false;

  switch (this->phase_) {
    case Phase::MOVE:
      // One step per tick: rotate first, then slide (the plan checked that
      // every step fits). Once in place, fall in the same tick.
      if (this->rot_ != this->target_rot_) {
        this->rot_++;
        this->prev_px_ = this->px_;
        this->prev_py_ = this->py_;
        this->slide_interp_ = false;
        return;
      }
      if (this->px_ != this->target_x_) {
        this->prev_px_ = this->px_;
        this->prev_py_ = this->py_;
        this->px_ += this->px_ < this->target_x_ ? 1 : -1;
        this->slide_interp_ = true;
        return;
      }
      this->phase_ = Phase::DROP;
      // fall through
    case Phase::DROP:
      if (this->fits_(this->type_, this->rot_, this->px_, this->py_ + 1)) {
        this->prev_px_ = this->px_;
        this->prev_py_ = this->py_;
        this->py_++;
        this->slide_interp_ = true;
      } else {
        this->lock_();
      }
      return;

    case Phase::WIPE:
      if (++this->timer_ < WIPE_TICKS)
        return;
      {  // collapse: keep the rows that were not full, stacked at the bottom
        int n = H;
        for (int y = H - 1; y >= 0; y--) {
          if (!(this->full_rows_ & (1u << y))) {
            --n;
            this->rows_[n] = this->rows_[y];
            if (n != y)
              memcpy(this->color_[n], this->color_[y], W);
          }
        }
        while (n > 0) {
          --n;
          this->rows_[n] = 0;
          memset(this->color_[n], 0, W);
        }
      }
      this->full_rows_ = 0;
      this->spawn_();
      return;

    case Phase::GAME_OVER:
      if (++this->timer_ >= GAME_OVER_TICKS)
        this->phase_ = Phase::SINK;
      return;

    case Phase::SINK: {  // the stack sinks smoothly out of the bottom, one row per tick
      memcpy(this->sink_bottom_, this->color_[H - 1], W);
      bool empty = true;
      for (int y = H - 1; y > 0; y--) {
        this->rows_[y] = this->rows_[y - 1];
        memcpy(this->color_[y], this->color_[y - 1], W);
        empty &= this->rows_[y] == 0;
      }
      this->rows_[0] = 0;
      memset(this->color_[0], 0, W);
      this->sink_interp_ = true;
      if (empty) {
        bool bottom_has = false;
        for (int x = 0; x < W; x++)
          bottom_has |= this->sink_bottom_[x] != 0;
        if (!bottom_has)
          this->new_game_();
      }
      return;
    }
  }
}

void Tetris::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  this->last_render_ = now;
  const uint32_t interval = this->get_update_interval();
  uint32_t u = 256u;
  if (interval > 0u) {
    const uint32_t elapsed = now - this->last_tick_ms_;
    u = elapsed < interval ? (elapsed * 256u) / interval : 256u;
  }

  // 1. Locked stack (with smooth SINK glide or glowing outward WIPE).
  if (this->phase_ == Phase::SINK && this->sink_interp_ && u < 256u) {
    const uint32_t inv = 256u - u;
    for (int y = 0; y < H; y++) {
      for (int x = 0; x < W; x++) {
        // Cell color_[y][x] is gliding from y-1 into y; row below came from y.
        const uint8_t cur = piece_shade_from_color(this->color_[y][x]);
        const uint8_t prev = piece_shade_from_color(y + 1 < H ? this->color_[y + 1][x] : this->sink_bottom_[x]);
        const uint8_t v = static_cast<uint8_t>((cur * u + prev * inv + 128u) >> 8);
        if (v > 0)
          canvas.set(x, y, v);
      }
    }
    return;
  }

  const uint32_t total_wipe_ms = interval > 0u ? (static_cast<uint32_t>(WIPE_TICKS) * interval) : 720u;
  // Wipe position in 8.8 fixed point: 0..(8*256), sweeping outward from center (between x=7 and x=8).
  uint32_t wipe_pos_256 = 0u;
  if (this->phase_ == Phase::WIPE) {
    const uint32_t we = now - this->wipe_start_ms_;
    wipe_pos_256 = we < total_wipe_ms ? (we * (W / 2) * 256u) / total_wipe_ms : (W / 2) * 256u;
  }

  for (int y = 0; y < H; y++) {
    uint16_t row = this->rows_[y];
    if (row == 0)
      continue;
    const bool wiping = (this->phase_ == Phase::WIPE) && ((this->full_rows_ & (1u << y)) != 0);
    for (int x = 0; x < W; x++) {
      if (!(row & (1u << x)))
        continue;
      uint8_t shade = piece_shade_from_color(this->color_[y][x]);
      if (wiping) {
        // Distance from center in cells: x=7 or 8 -> 0, x=0 or 15 -> 7.
        const uint32_t dist_256 = static_cast<uint32_t>(x < W / 2 ? (W / 2 - 1 - x) : (x - W / 2)) * 256u;
        if (wipe_pos_256 >= dist_256 + 256u) {
          continue;  // already swept dark
        } else if (wipe_pos_256 > dist_256) {
          // Glowing leading edge fading smoothly from 255 -> 0 across this cell.
          const uint32_t rem = 256u - (wipe_pos_256 - dist_256);
          shade = static_cast<uint8_t>((255u * smooth256(rem)) >> 8);
        } else {
          // Highlight upcoming cells in the full row brightly before sweep hits them.
          shade = static_cast<uint8_t>(shade + (((255u - shade) * 180u) >> 8));
        }
      }
      if (shade > 0)
        canvas.set(x, y, shade);
    }
  }

  // 2. Smooth lock-in flash: freshly landed piece settles from 255 -> its stack shade.
  if (this->lock_count_ > 0 && this->phase_ != Phase::WIPE) {
    const uint32_t age = now - this->lock_ms_;
    if (age < LOCK_FLASH_MS) {
      const uint32_t rem = smooth256(256u - (age * 256u) / LOCK_FLASH_MS);
      const uint8_t base = PIECE_SHADE[this->lock_type_];
      const uint8_t flash = static_cast<uint8_t>(base + (((255u - base) * rem) >> 8));
      for (uint8_t i = 0; i < this->lock_count_; i++) {
        const int gx = this->lock_cells_[i] % W;
        const int gy = this->lock_cells_[i] / W;
        if (this->rows_[gy] & (1u << gx))
          canvas.set(gx, gy, flash);
      }
    } else {
      this->lock_count_ = 0;
    }
  }

  // 3. Subtle ghost landing preview + active falling piece (smooth 60 fps glide).
  if (this->phase_ == Phase::MOVE || this->phase_ == Phase::DROP) {
    int gy = this->py_;
    while (this->fits_(this->type_, this->rot_, this->px_, gy + 1))
      gy++;
    if (gy > this->py_) {
      for (int i = 0; i < 4; i++) {
        int cx, cy;
        cell(this->type_, this->rot_, i, cx, cy);
        const int x = this->px_ + cx;
        const int y = gy + cy;
        if (y >= 0 && y < H && x >= 0 && x < W)
          canvas.set_max(x, y, GHOST_LEVEL);
      }
    }

    const uint8_t shade = active_shade(this->type_);
    if (this->slide_interp_ && u < 256u) {
      const uint32_t s = smooth256(u);
      const uint8_t cur_v = static_cast<uint8_t>((shade * s + 128u) >> 8);
      const uint8_t prev_v = static_cast<uint8_t>((shade * (256u - s) + 128u) >> 8);
      // Draw overlapping cells at full shade, leading cells ramping in, trailing ramping out.
      for (int i = 0; i < 4; i++) {
        int cx, cy;
        cell(this->type_, this->rot_, i, cx, cy);
        const int ox = this->prev_px_ + cx;
        const int oy = this->prev_py_ + cy;
        const int nx = this->px_ + cx;
        const int ny = this->py_ + cy;
        if (oy >= 0 && oy < H && ox >= 0 && ox < W)
          canvas.set_max(ox, oy, prev_v);
        if (ny >= 0 && ny < H && nx >= 0 && nx < W)
          canvas.set_max(nx, ny, cur_v);
      }
      // Keep cells occupied in both prev and current positions rock-solid at full shade.
      for (int i = 0; i < 4; i++) {
        int cx, cy;
        cell(this->type_, this->rot_, i, cx, cy);
        const int nx = this->px_ + cx;
        const int ny = this->py_ + cy;
        if (ny < 0 || ny >= H || nx < 0 || nx >= W)
          continue;
        for (int j = 0; j < 4; j++) {
          int ox, oy;
          cell(this->type_, this->rot_, j, ox, oy);
          if (this->prev_px_ + ox == nx && this->prev_py_ + oy == ny) {
            canvas.set_max(nx, ny, shade);
            break;
          }
        }
      }
    } else {
      for (int i = 0; i < 4; i++) {
        int cx, cy;
        cell(this->type_, this->rot_, i, cx, cy);
        const int x = this->px_ + cx;
        const int y = this->py_ + cy;
        if (y >= 0 && y < H && x >= 0 && x < W)
          canvas.set_max(x, y, shade);
      }
    }
  }
}

}  // namespace tetris
}  // namespace esphome
