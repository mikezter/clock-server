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
  ESP_LOGCONFIG(TAG, "  Shadow (ghost): %s", this->ghost_ ? "ON" : "OFF");
  ESP_LOGCONFIG(TAG, "  Lock bleed: %s", this->lock_bleed_ ? "ON" : "OFF");
  ESP_LOGCONFIG(TAG, "  Line clear: %s", this->wipe_style_ == WipeStyle::GAME_BOY ? "Game Boy" : "NES");
  LOG_UPDATE_INTERVAL(this);
}

uint32_t Tetris::wipe_duration_ms_() const {
  return this->wipe_style_ == WipeStyle::GAME_BOY ? WIPE_GB_TOTAL_MS : WIPE_NES_TOTAL_MS;
}

uint32_t Tetris::manual_gravity_ms_() const {
  const uint32_t level = this->lines_cleared_ / 5u;
  const uint32_t dec = level * 20u;
  if (dec >= MANUAL_GRAVITY_START_MS - MANUAL_GRAVITY_MIN_MS)
    return MANUAL_GRAVITY_MIN_MS;
  return MANUAL_GRAVITY_START_MS - dec;
}

uint8_t Tetris::wall_shade_(int x, int y) const {
  const uint16_t g = this->glow_[y][x];
  if (g == 0u)
    return WALL_LEVEL;
  const uint32_t span = static_cast<uint32_t>(ACTIVE_LEVEL - WALL_LEVEL);
  const uint32_t extra = (span * g + (GLOW_MAX / 2u)) / GLOW_MAX;
  const uint32_t v = WALL_LEVEL + extra;
  return v > 255u ? 255u : static_cast<uint8_t>(v);
}

void Tetris::new_game_() {
  memset(this->rows_, 0, sizeof(this->rows_));
  memset(this->glow_, 0, sizeof(this->glow_));
  this->sink_bottom_row_ = 0;
  this->bag_pos_ = 7;
  this->full_rows_ = 0;
  this->lines_cleared_ = 0;
  this->slide_interp_ = false;
  this->sink_interp_ = false;
  this->glow_active_ = false;
  this->lock_delay_active_ = false;
  this->lock_resets_ = 0;
  this->last_glow_ms_ = millis();
  this->last_gravity_ms_ = millis();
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
  this->lock_delay_active_ = false;
  this->lock_resets_ = 0;
  this->last_gravity_ms_ = millis();

  if (!this->fits_(this->type_, 0, this->px_, this->py_)) {
    this->phase_ = Phase::GAME_OVER;
    this->timer_ = 0;
    return;
  }
  if (this->manual_) {
    this->phase_ = Phase::DROP;
    return;
  }
  if (!this->plan_()) {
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

// Plan the best reachable placement starting from the piece's current
// (px_, py_, rot_), used when the AI takes control back after manual timeout.
void Tetris::plan_from_current_() {
  const int sx = this->px_;
  bool found = false;
  int best = 0;
  this->target_rot_ = this->rot_;
  this->target_x_ = this->px_;

  for (uint8_t step = 0; step < 4; step++) {
    const uint8_t rot = static_cast<uint8_t>((this->rot_ + step) & 3u);
    if (!this->fits_(this->type_, rot, sx, this->py_))
      break;
    for (int dir = -1; dir <= 1; dir += 2) {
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
  this->phase_ = Phase::MOVE;
}

void Tetris::lock_() {
  const uint32_t now = millis();
  this->lock_delay_active_ = false;
  this->lock_resets_ = 0;
  this->slide_interp_ = false;

  for (int i = 0; i < 4; i++) {
    int x, y;
    cell(this->type_, this->rot_, i, x, y);
    const int gx = this->px_ + x;
    const int gy = this->py_ + y;
    if (gy >= 0 && gy < H && gx >= 0 && gx < W) {
      this->rows_[gy] |= static_cast<uint16_t>(1u << gx);
      this->glow_[gy][gx] = GLOW_MAX;
      this->glow_active_ = true;
    }
  }
  this->last_glow_ms_ = now;

  this->full_rows_ = 0;
  for (int y = 0; y < H; y++) {
    if (this->rows_[y] == 0xFFFF)
      this->full_rows_ |= static_cast<uint16_t>(1u << y);
  }
  if (this->full_rows_) {
    this->phase_ = Phase::WIPE;
    this->wipe_start_ms_ = now;
  } else {
    this->spawn_();
  }
}

void Tetris::collapse_wipe_() {
  int n = H;
  uint16_t cleared = 0;
  for (int y = H - 1; y >= 0; y--) {
    if (!(this->full_rows_ & (1u << y))) {
      --n;
      this->rows_[n] = this->rows_[y];
      if (n != y)
        memcpy(this->glow_[n], this->glow_[y], sizeof(this->glow_[n]));
    } else {
      cleared++;
    }
  }
  while (n > 0) {
    --n;
    this->rows_[n] = 0;
    memset(this->glow_[n], 0, sizeof(this->glow_[n]));
  }
  this->lines_cleared_ = static_cast<uint16_t>(this->lines_cleared_ + cleared);
  this->full_rows_ = 0;
  this->spawn_();
}

void Tetris::step_wipe_(uint32_t now) {
  if (this->phase_ != Phase::WIPE)
    return;
  if (now - this->wipe_start_ms_ >= this->wipe_duration_ms_())
    this->collapse_wipe_();
}

void Tetris::touch_lock_delay_(uint32_t now) {
  if (!this->fits_(this->type_, this->rot_, this->px_, this->py_ + 1)) {
    if (!this->lock_delay_active_) {
      this->lock_delay_active_ = true;
      this->lock_delay_start_ms_ = now;
    } else if (this->lock_resets_ < MAX_LOCK_RESETS) {
      this->lock_delay_start_ms_ = now;
      this->lock_resets_++;
    }
  } else {
    this->lock_delay_active_ = false;
  }
}

void Tetris::exit_manual() {
  if (!this->manual_)
    return;
  this->manual_ = false;
  this->lock_delay_active_ = false;
  if (this->phase_ == Phase::MOVE || this->phase_ == Phase::DROP)
    this->plan_from_current_();
}

void Tetris::on_input(Input action) {
  const uint32_t now = millis();
  this->last_input_ms_ = now;
  this->last_render_ = now;  // wake immediately if paused

  if (!this->manual_) {
    this->manual_ = true;
    this->last_gravity_ms_ = now;
    this->lock_delay_active_ = false;
    this->lock_resets_ = 0;
    if (this->phase_ == Phase::MOVE)
      this->phase_ = Phase::DROP;
  }

  if (action == Input::RESTART) {
    this->new_game_();
    return;
  }
  if (action == Input::KEEPALIVE)
    return;
  if (this->phase_ != Phase::MOVE && this->phase_ != Phase::DROP)
    return;

  switch (action) {
    case Input::LEFT:
    case Input::RIGHT: {
      const int dx = action == Input::LEFT ? -1 : 1;
      if (this->fits_(this->type_, this->rot_, this->px_ + dx, this->py_)) {
        this->prev_px_ = this->px_;
        this->prev_py_ = this->py_;
        this->px_ = static_cast<int8_t>(this->px_ + dx);
        this->slide_interp_ = true;
        this->slide_start_ms_ = now;
        this->slide_dur_ms_ = MANUAL_SLIDE_MS;
        this->touch_lock_delay_(now);
      }
      break;
    }

    case Input::ROTATE_CW:
    case Input::ROTATE_CCW: {
      const uint8_t next_rot = static_cast<uint8_t>(
          (this->rot_ + (action == Input::ROTATE_CW ? 1u : 3u)) & 3u);
      // Basic wall kicks: in-place, +/-1, +/-2 horizontally, then 1 row up.
      static constexpr int8_t KICKS[6][2] = {{0, 0}, {-1, 0}, {1, 0}, {-2, 0}, {2, 0}, {0, -1}};
      for (const auto &k : KICKS) {
        if (this->fits_(this->type_, next_rot, this->px_ + k[0], this->py_ + k[1])) {
          this->rot_ = next_rot;
          this->px_ = static_cast<int8_t>(this->px_ + k[0]);
          this->py_ = static_cast<int8_t>(this->py_ + k[1]);
          this->prev_px_ = this->px_;
          this->prev_py_ = this->py_;
          this->slide_interp_ = false;
          this->touch_lock_delay_(now);
          break;
        }
      }
      break;
    }

    case Input::DOWN: {
      if (this->fits_(this->type_, this->rot_, this->px_, this->py_ + 1)) {
        this->prev_px_ = this->px_;
        this->prev_py_ = this->py_;
        this->py_++;
        this->slide_interp_ = true;
        this->slide_start_ms_ = now;
        this->slide_dur_ms_ = MANUAL_SLIDE_MS;
        this->last_gravity_ms_ = now;
        this->lock_delay_active_ = false;
      } else {
        this->lock_();
      }
      break;
    }

    case Input::HARD_DROP: {
      while (this->fits_(this->type_, this->rot_, this->px_, this->py_ + 1))
        this->py_++;
      this->lock_();
      break;
    }

    case Input::RESTART:
    case Input::KEEPALIVE:
      break;
  }
}

void Tetris::step_manual_(uint32_t now) {
  if (!this->manual_)
    return;
  if (now - this->last_input_ms_ >= MANUAL_TIMEOUT_MS) {
    this->exit_manual();
    return;
  }
  if (this->phase_ != Phase::MOVE && this->phase_ != Phase::DROP)
    return;

  if (!this->fits_(this->type_, this->rot_, this->px_, this->py_ + 1)) {
    if (!this->lock_delay_active_) {
      this->lock_delay_active_ = true;
      this->lock_delay_start_ms_ = now;
    } else if (now - this->lock_delay_start_ms_ >= LOCK_DELAY_MS) {
      this->lock_();
    }
    return;
  }

  this->lock_delay_active_ = false;
  if (now - this->last_gravity_ms_ >= this->manual_gravity_ms_()) {
    this->last_gravity_ms_ = now;
    this->prev_px_ = this->px_;
    this->prev_py_ = this->py_;
    this->py_++;
    this->slide_interp_ = true;
    this->slide_start_ms_ = now;
    this->slide_dur_ms_ = MANUAL_SLIDE_MS;
  }
}

void Tetris::step_glow_(uint32_t now) {
  if (!this->glow_active_) {
    this->last_glow_ms_ = now;
    return;
  }
  const uint32_t dt = now - this->last_glow_ms_;
  if (dt < GLOW_STEP_MS)
    return;
  if (dt > 500u) {
    // Resuming after being hidden/paused: advance smoothly without a big jump.
    this->last_glow_ms_ = now;
    return;
  }

  uint32_t steps = dt / GLOW_STEP_MS;
  if (steps > 4u)
    steps = 4u;
  this->last_glow_ms_ += steps * GLOW_STEP_MS;

  for (uint32_t s = 0; s < steps; s++) {
    bool any = false;
    if (!this->lock_bleed_) {
      // Settling in place: newly landed piece darkens smoothly into WALL_LEVEL.
      for (int y = 0; y < H; y++) {
        const uint16_t row = this->rows_[y];
        if (row == 0u) {
          memset(this->glow_[y], 0, sizeof(this->glow_[y]));
          continue;
        }
        for (int x = 0; x < W; x++) {
          if (!(row & (1u << x))) {
            this->glow_[y][x] = 0u;
            continue;
          }
          uint16_t g = this->glow_[y][x];
          if (g == 0u)
            continue;
          g = static_cast<uint16_t>((static_cast<uint32_t>(g) * 234u) >> 8);
          if (g < 16u)
            g = 0u;
          else
            any = true;
          this->glow_[y][x] = g;
        }
      }
    } else {
      // Diffusion bleed: excess whiteness spreads across occupied wall bricks
      // only (insulated from empty air) and vanishes into the wall.
      uint16_t next[H][W]{};
      for (int y = 0; y < H; y++) {
        const uint16_t row = this->rows_[y];
        if (row == 0u)
          continue;
        for (int x = 0; x < W; x++) {
          if (!(row & (1u << x)))
            continue;
          const int32_t g = this->glow_[y][x];
          int32_t diff = 0;
          if (x > 0 && (row & (1u << (x - 1))))
            diff += static_cast<int32_t>(this->glow_[y][x - 1]) - g;
          if (x + 1 < W && (row & (1u << (x + 1))))
            diff += static_cast<int32_t>(this->glow_[y][x + 1]) - g;
          if (y > 0 && (this->rows_[y - 1] & (1u << x)))
            diff += static_cast<int32_t>(this->glow_[y - 1][x]) - g;
          if (y + 1 < H && (this->rows_[y + 1] & (1u << x)))
            diff += static_cast<int32_t>(this->glow_[y + 1][x]) - g;

          int32_t v = g + ((diff * 46) >> 8);
          if (v < 0)
            v = 0;
          v = (v * 242) >> 8;
          if (v < 16)
            v = 0;
          else if (v > GLOW_MAX)
            v = GLOW_MAX;
          if (v > 0)
            any = true;
          next[y][x] = static_cast<uint16_t>(v);
        }
      }
      memcpy(this->glow_, next, sizeof(this->glow_));
    }
    this->glow_active_ = any;
    if (!any)
      break;
  }
}

void Tetris::update() {
  const uint32_t now = millis();
  if (now - this->last_render_ > PAUSE_AFTER_MS)
    return;  // not shown: pause, continue when it is drawn again
  this->last_tick_ms_ = now;
  this->sink_interp_ = false;

  if (this->phase_ == Phase::WIPE) {
    this->step_wipe_(now);
    return;
  }

  if (this->manual_) {
    this->step_manual_(now);
    // In manual mode, MOVE/DROP are driven by on_input() + step_manual_();
    // GAME_OVER and SINK still advance on the standard polling cadence below.
    if (this->manual_ && (this->phase_ == Phase::MOVE || this->phase_ == Phase::DROP))
      return;
  }

  const uint32_t interval = this->get_update_interval();
  switch (this->phase_) {
    case Phase::MOVE:
      // One step per tick: rotate first, then slide (the plan checked that
      // every step fits). Once in place, fall in the same tick.
      if (this->rot_ != this->target_rot_) {
        this->rot_ = static_cast<uint8_t>((this->rot_ + 1u) & 3u);
        this->prev_px_ = this->px_;
        this->prev_py_ = this->py_;
        this->slide_interp_ = false;
        return;
      }
      if (this->px_ != this->target_x_) {
        this->prev_px_ = this->px_;
        this->prev_py_ = this->py_;
        this->px_ = static_cast<int8_t>(this->px_ + (this->px_ < this->target_x_ ? 1 : -1));
        this->slide_interp_ = true;
        this->slide_start_ms_ = now;
        this->slide_dur_ms_ = interval > 0u ? interval : 90u;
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
        this->slide_start_ms_ = now;
        this->slide_dur_ms_ = interval > 0u ? interval : 90u;
      } else {
        this->lock_();
      }
      return;

    case Phase::WIPE:
      return;

    case Phase::GAME_OVER:
      if (++this->timer_ >= GAME_OVER_TICKS)
        this->phase_ = Phase::SINK;
      return;

    case Phase::SINK: {  // the stack sinks smoothly out of the bottom, one row per tick
      this->sink_bottom_row_ = this->rows_[H - 1];
      bool empty = true;
      for (int y = H - 1; y > 0; y--) {
        this->rows_[y] = this->rows_[y - 1];
        memcpy(this->glow_[y], this->glow_[y - 1], sizeof(this->glow_[y]));
        empty &= this->rows_[y] == 0;
      }
      this->rows_[0] = 0;
      memset(this->glow_[0], 0, sizeof(this->glow_[0]));
      this->sink_interp_ = true;
      if (empty && this->sink_bottom_row_ == 0)
        this->new_game_();
      return;
    }
  }
}

void Tetris::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  this->last_render_ = now;

  // Advance millis()-timed state at 60 fps precision.
  this->step_wipe_(now);
  this->step_manual_(now);
  this->step_glow_(now);

  // 1. SINK transition (smooth vertical glide of uniform light-gray wall).
  if (this->phase_ == Phase::SINK && this->sink_interp_) {
    const uint32_t interval = this->get_update_interval();
    uint32_t u = 256u;
    if (interval > 0u) {
      const uint32_t elapsed = now - this->last_tick_ms_;
      u = elapsed < interval ? (elapsed * 256u) / interval : 256u;
    }
    if (u < 256u) {
      const uint32_t inv = 256u - u;
      for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
          const uint8_t cur = (this->rows_[y] & (1u << x)) ? this->wall_shade_(x, y) : 0u;
          const uint8_t prev =
              (y + 1 < H) ? ((this->rows_[y + 1] & (1u << x)) ? this->wall_shade_(x, y + 1) : 0u)
                          : ((this->sink_bottom_row_ & (1u << x)) ? WALL_LEVEL : 0u);
          const uint8_t v = static_cast<uint8_t>((cur * u + prev * inv + 128u) >> 8);
          if (v > 0)
            canvas.set(x, y, v);
        }
      }
      return;
    }
  }

  // 2. Settled brick wall (light gray + settling darken / bleed + line-clear animation).
  const uint32_t we = (this->phase_ == Phase::WIPE) ? (now - this->wipe_start_ms_) : 0u;
  uint8_t gb_wipe_shade = 0u;
  if (this->phase_ == Phase::WIPE && this->wipe_style_ == WipeStyle::GAME_BOY) {
    if (we < WIPE_GB_BLINK_MS) {
      // 3 smooth-faded blinks of 300 ms each (255 -> 18 -> 255).
      const uint32_t ph = we % 300u;
      const uint32_t tri = ph < 150u ? ((150u - ph) * 256u) / 150u : ((ph - 150u) * 256u) / 150u;
      const uint32_t s = smooth256(tri);
      gb_wipe_shade = static_cast<uint8_t>(18u + (((255u - 18u) * s) >> 8));
    } else if (we < WIPE_GB_TOTAL_MS) {
      // Final smooth fade-out before collapse.
      const uint32_t rem = 256u - ((we - WIPE_GB_BLINK_MS) * 256u) / WIPE_GB_FADEOUT_MS;
      gb_wipe_shade = static_cast<uint8_t>((255u * smooth256(rem)) >> 8);
    }
  }

  for (int y = 0; y < H; y++) {
    const uint16_t row = this->rows_[y];
    if (row == 0u)
      continue;
    const bool wiping = (this->phase_ == Phase::WIPE) && ((this->full_rows_ & (1u << y)) != 0u);
    for (int x = 0; x < W; x++) {
      if (!(row & (1u << x)))
        continue;
      uint8_t shade = this->wall_shade_(x, y);
      if (wiping) {
        if (this->wipe_style_ == WipeStyle::GAME_BOY) {
          shade = gb_wipe_shade;
        } else {
          // NES center-outward sweep with trailing glowing afterglow.
          const uint32_t dist = static_cast<uint32_t>(x < W / 2 ? (W / 2 - 1 - x) : (x - W / 2));
          const uint32_t hit_ms = (dist * WIPE_NES_SWEEP_MS) / (W / 2);
          if (we < hit_ms) {
            shade = 224u;
          } else {
            const uint32_t since = we - hit_ms;
            if (since < WIPE_NES_AFTERGLOW_MS) {
              const uint32_t rem = 256u - (since * 256u) / WIPE_NES_AFTERGLOW_MS;
              shade = static_cast<uint8_t>((255u * smooth256(rem)) >> 8);
            } else {
              shade = 0u;
            }
          }
        }
      }
      if (shade > 0u)
        canvas.set(x, y, shade);
    }
  }

  // 3. Optional shadow (ghost landing preview) + brightest active falling piece.
  if (this->phase_ == Phase::MOVE || this->phase_ == Phase::DROP) {
    if (this->ghost_) {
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
    }

    uint32_t u = 256u;
    if (this->slide_interp_ && this->slide_dur_ms_ > 0u) {
      const uint32_t elapsed = now - this->slide_start_ms_;
      u = elapsed < this->slide_dur_ms_ ? (elapsed * 256u) / this->slide_dur_ms_ : 256u;
    }

    if (this->slide_interp_ && u < 256u) {
      const uint32_t s = smooth256(u);
      const uint8_t cur_v = static_cast<uint8_t>((ACTIVE_LEVEL * s + 128u) >> 8);
      const uint8_t prev_v = static_cast<uint8_t>((ACTIVE_LEVEL * (256u - s) + 128u) >> 8);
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
      // Keep cells occupied in both prev and current positions rock-solid at 255.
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
            canvas.set_max(nx, ny, ACTIVE_LEVEL);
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
          canvas.set_max(x, y, ACTIVE_LEVEL);
      }
    }
  }
}

}  // namespace tetris
}  // namespace esphome
