#include "maze.h"

#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace maze {

static const char *const TAG = "maze";

static constexpr int8_t DX[4] = {0, 1, 0, -1};
static constexpr int8_t DY[4] = {-1, 0, 1, 0};
static constexpr uint8_t OPP[4] = {2, 3, 0, 1};

static inline uint64_t cell_bit(int c) { return (uint64_t) 1 << c; }

static inline uint8_t clamp_u8(int v) {
  if (v <= 0)
    return 0;
  if (v >= 255)
    return 255;
  return (uint8_t) v;
}

// Smoothstep on 0..256 -> 0..256.
static inline uint32_t smooth256(uint32_t u) {
  if (u >= 256)
    return 256;
  return (u * u * (768u - 2u * u)) >> 16;
}

static inline uint8_t lerp_u8(uint8_t a, uint8_t b, uint32_t t256) {
  if (t256 >= 256)
    return b;
  return (uint8_t) ((a * (256u - t256) + b * t256 + 128u) >> 8);
}

uint8_t Maze::perc_to_bcm_(uint32_t perc) {
  if (perc >= 255)
    return 255;
  return (uint8_t) ((perc * perc + 127u) / 255u);
}

uint8_t Maze::pulse_wave_(uint32_t t_ms, uint32_t period_ms) {
  const uint32_t half = period_ms / 2;
  const uint32_t pos = t_ms % period_ms;
  const uint32_t u = pos < half ? (pos * 256u) / half : ((period_ms - pos) * 256u) / half;
  const uint32_t s = smooth256(u);
  return s >= 255 ? 255 : (uint8_t) s;
}

int Maze::neighbour_(int c, int d) const {
  const int n = this->grid_n_();
  const int x = c % n + DX[d];
  const int y = c / n + DY[d];
  return (x < 0 || x >= n || y < 0 || y >= n) ? -1 : y * n + x;
}

int Maze::cell_x0_(int cx) const {
  if (this->mode_ == Mode::WIDE_5X5)
    return 1 + 3 * cx;
  if (this->mode_ == Mode::DENSE_8X8)
    return 2 * cx;
  return 1 + 2 * cx + (this->wide_x_ >= 0 && cx > this->wide_x_ ? 1 : 0);
}

int Maze::cell_y0_(int cy) const {
  if (this->mode_ == Mode::WIDE_5X5)
    return 1 + 3 * cy;
  if (this->mode_ == Mode::DENSE_8X8)
    return 1 + 2 * cy;
  return 1 + 2 * cy + (this->wide_y_ >= 0 && cy > this->wide_y_ ? 1 : 0);
}

int Maze::cell_w_(int cx) const {
  if (this->mode_ == Mode::WIDE_5X5)
    return 2;
  if (this->mode_ == Mode::DENSE_7X7 && cx == this->wide_x_)
    return 2;
  return 1;
}

int Maze::cell_h_(int cy) const {
  if (this->mode_ == Mode::WIDE_5X5)
    return 2;
  if (this->mode_ == Mode::DENSE_7X7 && cy == this->wide_y_)
    return 2;
  return 1;
}

void Maze::setup() {
  this->anim_ms_ = 0;
  this->has_rendered_ = false;
  this->new_maze_();
}

void Maze::dump_config() {
  ESP_LOGCONFIG(TAG, "Maze: mode=%s wide_7x7=%s flood_all=%s",
                this->mode_ == Mode::WIDE_5X5 ? "5x5" : (this->mode_ == Mode::DENSE_7X7 ? "7x7" : "8x8"),
                this->wide_7x7_ == Wide7x7::NONE ? "none"
                                                 : (this->wide_7x7_ == Wide7x7::CENTERED ? "centered" : "random"),
                this->flood_all_ ? "true" : "false");
  LOG_UPDATE_INTERVAL(this);
}

void Maze::new_maze_() {
  memset(this->edges_, 0, sizeof(this->edges_));
  memset(this->parent_, NO_PARENT, sizeof(this->parent_));
  memset(this->cell_touch_ms_, 0, sizeof(this->cell_touch_ms_));
  memset(this->flood_ms_, 0, sizeof(this->flood_ms_));

  if (this->mode_ == Mode::DENSE_7X7) {
    if (this->wide_7x7_ == Wide7x7::CENTERED) {
      this->wide_x_ = 3;
      this->wide_y_ = 3;
    } else if (this->wide_7x7_ == Wide7x7::RANDOM) {
      this->wide_x_ = (int8_t) (random_uint32() % 7);
      this->wide_y_ = (int8_t) (random_uint32() % 7);
    } else {
      this->wide_x_ = -1;
      this->wide_y_ = -1;
    }
  } else {
    this->wide_x_ = -1;
    this->wide_y_ = -1;
  }

  this->carved_ = cell_bit(0);
  this->visited_ = 0;
  this->front_ = 0;
  this->stack_[0] = 0;
  this->sp_ = 1;
  this->prev_head_ = 0;
  this->curr_head_ = 0;
  this->backtracking_ = false;
  this->opened_a_ = -1;
  this->opened_b_ = -1;
  this->opened_ms_ = 0;
  this->cell_touch_ms_[0] = this->anim_ms_ + 1;
  this->path_len_ = 0;
  this->trace_idx_ = 0;
  this->phase_ = Phase::CARVE;
  this->phase_ms_ = this->anim_ms_;
  this->step_ms_ = this->anim_ms_;
  this->step_dur_ = this->mode_ == Mode::WIDE_5X5 ? 120 : (this->mode_ == Mode::DENSE_7X7 ? 75 : 60);
}

void Maze::carve_step_(uint32_t now) {
  if (this->sp_ == 0) {
    this->phase_ = Phase::HOLD_MAZE;
    this->phase_ms_ = now;
    this->step_ms_ = now;
    return;
  }
  const int c = this->stack_[this->sp_ - 1];
  int dirs[4], n = 0;
  for (int d = 0; d < 4; d++) {
    const int nb = this->neighbour_(c, d);
    if (nb >= 0 && !(this->carved_ & cell_bit(nb)))
      dirs[n++] = d;
  }
  if (n == 0) {
    this->sp_--;
    this->prev_head_ = (int8_t) c;
    this->curr_head_ = this->sp_ > 0 ? (int8_t) this->stack_[this->sp_ - 1] : (int8_t) c;
    this->backtracking_ = true;
    this->cell_touch_ms_[c] = now + 1;
    this->step_ms_ = now;
    this->step_dur_ = this->mode_ == Mode::WIDE_5X5 ? 65 : (this->mode_ == Mode::DENSE_7X7 ? 50 : 40);
    return;
  }
  const int d = dirs[random_uint32() % n];
  const int nb = this->neighbour_(c, d);
  this->edges_[c] |= (uint8_t) (1u << d);
  this->edges_[nb] |= (uint8_t) (1u << OPP[d]);
  this->carved_ |= cell_bit(nb);
  this->stack_[this->sp_++] = (uint8_t) nb;
  this->prev_head_ = (int8_t) c;
  this->curr_head_ = (int8_t) nb;
  this->backtracking_ = false;
  this->opened_a_ = (int8_t) c;
  this->opened_b_ = (int8_t) nb;
  this->opened_ms_ = now;
  this->cell_touch_ms_[c] = now + 1;
  this->cell_touch_ms_[nb] = now + 1;
  this->step_ms_ = now;
  this->step_dur_ = this->mode_ == Mode::WIDE_5X5 ? 120 : (this->mode_ == Mode::DENSE_7X7 ? 75 : 60);
}

void Maze::flood_step_(uint32_t now) {
  const int cells = this->num_cells_();
  const int goal = cells - 1;
  uint64_t next = 0;
  for (int c = 0; c < cells; c++) {
    if (!(this->front_ & cell_bit(c)))
      continue;
    for (int d = 0; d < 4; d++) {
      if (!(this->edges_[c] & (1u << d)))
        continue;
      const int nb = this->neighbour_(c, d);
      if (nb < 0 || (this->visited_ & cell_bit(nb)))
        continue;
      this->visited_ |= cell_bit(nb);
      this->parent_[nb] = (uint8_t) c;
      this->flood_ms_[nb] = now + 1;
      next |= cell_bit(nb);
    }
  }
  this->front_ = next;
  this->step_ms_ = now;
  const bool reached_goal = (this->visited_ & cell_bit(goal)) != 0;
  if (reached_goal && this->path_len_ == 0) {
    // Reconstruct shortest path START -> GOAL as soon as the exit is reached.
    uint8_t rev[MAX_CELLS];
    int len = 0;
    int cur = goal;
    while (cur != NO_PARENT && len < MAX_CELLS) {
      rev[len++] = (uint8_t) cur;
      cur = this->parent_[cur];
    }
    this->path_len_ = (uint8_t) len;
    for (int i = 0; i < len; i++)
      this->path_[i] = rev[len - 1 - i];
  }
  if ((reached_goal && !this->flood_all_) || (reached_goal && next == 0)) {
    this->phase_ = Phase::FOUND;
    this->phase_ms_ = now;
  } else if (next == 0) {
    this->new_maze_();
  }
}

void Maze::trace_step_(uint32_t now) {
  this->trace_idx_++;
  this->step_ms_ = now;
  if (this->trace_idx_ >= this->path_len_) {
    this->phase_ = Phase::SHOW;
    this->phase_ms_ = now;
  }
}

void Maze::advance_(uint32_t now) {
  switch (this->phase_) {
    case Phase::CARVE:
      while (this->phase_ == Phase::CARVE && now - this->step_ms_ >= this->step_dur_)
        this->carve_step_(this->step_ms_ + this->step_dur_);
      break;
    case Phase::HOLD_MAZE:
      if (now - this->phase_ms_ >= 900) {
        memset(this->parent_, NO_PARENT, sizeof(this->parent_));
        memset(this->flood_ms_, 0, sizeof(this->flood_ms_));
        this->visited_ = cell_bit(0);
        this->front_ = cell_bit(0);
        this->flood_ms_[0] = now + 1;
        this->phase_ = Phase::FLOOD;
        this->phase_ms_ = now;
        this->step_ms_ = now;
        this->step_dur_ = this->mode_ == Mode::WIDE_5X5 ? 230 : (this->mode_ == Mode::DENSE_7X7 ? 175 : 155);
      }
      break;
    case Phase::FLOOD:
      while (this->phase_ == Phase::FLOOD && now - this->step_ms_ >= this->step_dur_)
        this->flood_step_(this->step_ms_ + this->step_dur_);
      break;
    case Phase::FOUND:
      if (now - this->phase_ms_ >= 520) {
        this->phase_ = Phase::TRACE;
        this->phase_ms_ = now;
        this->step_ms_ = now;
        this->step_dur_ = this->mode_ == Mode::WIDE_5X5 ? 115 : (this->mode_ == Mode::DENSE_7X7 ? 68 : 58);
        this->trace_idx_ = 1;
      }
      break;
    case Phase::TRACE:
      while (this->phase_ == Phase::TRACE && now - this->step_ms_ >= this->step_dur_)
        this->trace_step_(this->step_ms_ + this->step_dur_);
      break;
    case Phase::SHOW:
      if (now - this->phase_ms_ >= 2800) {
        this->phase_ = Phase::FADE;
        this->phase_ms_ = now;
      }
      break;
    case Phase::FADE:
      if (now - this->phase_ms_ >= 900)
        this->new_maze_();
      break;
  }
}

void Maze::draw_rect_(obegraensad_panel::Canvas &canvas, int x0, int y0, int w, int h, uint8_t level,
                      bool use_max) const {
  for (int dy = 0; dy < h; dy++) {
    for (int dx = 0; dx < w; dx++) {
      if (use_max) {
        canvas.set_max(x0 + dx, y0 + dy, level);
      } else {
        canvas.set(x0 + dx, y0 + dy, level);
      }
    }
  }
}

void Maze::draw_cell_(obegraensad_panel::Canvas &canvas, int c, uint8_t level, bool use_max) const {
  const int n = this->grid_n_();
  const int cx = c % n, cy = c / n;
  this->draw_rect_(canvas, this->cell_x0_(cx), this->cell_y0_(cy), this->cell_w_(cx), this->cell_h_(cy), level,
                   use_max);
}

void Maze::draw_passage_(obegraensad_panel::Canvas &canvas, int a, int b, uint8_t level, bool use_max) const {
  const int n = this->grid_n_();
  const int ax = a % n, ay = a / n;
  const int bx = b % n, by = b / n;
  if (ax != bx) {
    const int lx = ax < bx ? ax : bx;
    this->draw_rect_(canvas, this->cell_x0_(lx) + this->cell_w_(lx), this->cell_y0_(ay), 1, this->cell_h_(ay), level,
                     use_max);
  } else {
    const int ty = ay < by ? ay : by;
    this->draw_rect_(canvas, this->cell_x0_(ax), this->cell_y0_(ty) + this->cell_h_(ty), this->cell_w_(ax), 1, level,
                     use_max);
  }
}

void Maze::draw_entrance_(obegraensad_panel::Canvas &canvas, uint8_t level, bool use_max) const {
  // Entrance sits in the top wall directly above cell (0, 0).
  this->draw_rect_(canvas, this->cell_x0_(0), 0, this->cell_w_(0), 1, level, use_max);
}

void Maze::draw_exit_(obegraensad_panel::Canvas &canvas, uint8_t level, bool use_max) const {
  const int n = this->grid_n_();
  if (this->mode_ == Mode::DENSE_8X8) {
    // 8x8 has Top + Right outer walls: exit sits at bottom-right (15, 15).
    this->draw_rect_(canvas, 15, 15, 1, 1, level, use_max);
  } else {
    // 5x5 and 7x7 have full 4-sided outer walls: exit sits in the bottom wall below goal.
    const int last = n - 1;
    const int ey = this->cell_y0_(last) + this->cell_h_(last);
    this->draw_rect_(canvas, this->cell_x0_(last), ey, this->cell_w_(last), 1, level, use_max);
  }
}

void Maze::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t wall_now = millis();
  if (this->has_rendered_) {
    const uint32_t dt = wall_now - this->last_render_;
    if (dt <= PAUSE_AFTER_MS)
      this->anim_ms_ += dt;
  } else {
    this->has_rendered_ = true;
  }
  this->last_render_ = wall_now;

  const uint32_t now = this->anim_ms_;
  this->advance_(now);

  const int cells = this->num_cells_();
  const int goal = cells - 1;

  // FADE dark beat at the end of a cycle.
  if (this->phase_ == Phase::FADE && now - this->phase_ms_ >= 700)
    return;

  // 1. Base maze architecture (unified lit-wall style across all modes).
  const int max_w = (this->mode_ == Mode::DENSE_7X7 && this->wide_x_ < 0) ? 15 : 16;
  const int max_h = (this->mode_ == Mode::DENSE_7X7 && this->wide_y_ < 0) ? 15 : 16;
  this->draw_rect_(canvas, 0, 0, max_w, max_h, BASE_LEVEL, false);
  for (int c = 0; c < cells; c++) {
    this->draw_cell_(canvas, c, 0, false);
    if (this->edges_[c] & (1u << 1))
      this->draw_passage_(canvas, c, this->neighbour_(c, 1), 0, false);
    if (this->edges_[c] & (1u << 2))
      this->draw_passage_(canvas, c, this->neighbour_(c, 2), 0, false);
  }
  this->draw_entrance_(canvas, 0, false);
  if (this->carved_ & cell_bit(goal))
    this->draw_exit_(canvas, 0, false);

  // 2. Phase-specific foreground overlay.
  switch (this->phase_) {
    case Phase::CARVE: {
      // Comet tail behind the digging head.
      const uint32_t tail_dur = this->mode_ == Mode::WIDE_5X5 ? 450 : 360;
      for (int c = 0; c < cells; c++) {
        if (this->cell_touch_ms_[c] == 0)
          continue;
        const uint32_t age = now - (this->cell_touch_ms_[c] - 1);
        if (age >= tail_dur)
          continue;
        const uint32_t rem = 256u - (age * 256u) / tail_dur;
        const uint8_t lvl = lerp_u8(0, 160, (rem * rem) >> 8);
        this->draw_cell_(canvas, c, lvl);
      }

      // Briefly flash a newly broken wall as it dissolves.
      if (this->opened_a_ >= 0 && now - this->opened_ms_ < 190) {
        const uint32_t rem = 256u - ((now - this->opened_ms_) * 256u) / 190u;
        const uint8_t lvl = perc_to_bcm_((rem * 210u) >> 8);
        this->draw_passage_(canvas, this->opened_a_, this->opened_b_, lvl);
      }

      // Smoothly interpolated digger head moving prev_head_ -> passage -> curr_head_.
      if (this->sp_ > 0) {
        const uint32_t u = ((now - this->step_ms_) * 256u) / this->step_dur_;
        const uint32_t s = smooth256(u);
        const uint8_t peak = this->backtracking_ ? 165 : 255;
        const uint8_t prev_lvl = lerp_u8(peak, 110, s);
        const uint8_t curr_lvl = lerp_u8(90, peak, s);
        if (this->prev_head_ >= 0 && this->prev_head_ != this->curr_head_) {
          this->draw_cell_(canvas, this->prev_head_, prev_lvl);
          this->draw_passage_(canvas, this->prev_head_, this->curr_head_,
                              lerp_u8(130, peak, s < 128 ? s * 2 : (256 - s) * 2));
        }
        this->draw_cell_(canvas, this->curr_head_, curr_lvl);
      }
      break;
    }

    case Phase::HOLD_MAZE: {
      // Let any remaining digger tail finish fading out.
      const uint32_t tail_dur = 450;
      for (int c = 0; c < cells; c++) {
        if (this->cell_touch_ms_[c] == 0)
          continue;
        const uint32_t age = now - (this->cell_touch_ms_[c] - 1);
        if (age >= tail_dur)
          continue;
        const uint32_t rem = 256u - (age * 256u) / tail_dur;
        this->draw_cell_(canvas, c, lerp_u8(0, 160, (rem * rem) >> 8));
      }
      // Softly breathe Start and Goal to frame the puzzle.
      const uint8_t w = pulse_wave_(now - this->phase_ms_, 720);
      const uint8_t marker = perc_to_bcm_(lerp_u8(95, 245, w));
      this->draw_cell_(canvas, 0, marker);
      this->draw_entrance_(canvas, perc_to_bcm_(lerp_u8(60, 180, w)));
      this->draw_cell_(canvas, goal, marker);
      this->draw_exit_(canvas, perc_to_bcm_(lerp_u8(60, 180, w)));
      break;
    }

    case Phase::FLOOD:
    case Phase::FOUND: {
      uint32_t recede256 = 0;
      if (this->phase_ == Phase::FOUND) {
        const uint32_t u = ((now - this->phase_ms_) * 256u) / 520u;
        recede256 = smooth256(u);
      }

      for (int c = 0; c < cells; c++) {
        if (this->flood_ms_[c] == 0)
          continue;
        const uint32_t age = now - (this->flood_ms_[c] - 1);

        // Passage from parent blooms first, then decays to VISITED_LEVEL.
        if (this->parent_[c] != NO_PARENT) {
          uint8_t plvl;
          if (age < 85) {
            plvl = lerp_u8(0, 235, smooth256((age * 256u) / 85u));
          } else if (age < 520) {
            const uint32_t d = ((age - 85) * 256u) / 435u;
            plvl = lerp_u8(235, VISITED_LEVEL, smooth256(d));
          } else {
            plvl = VISITED_LEVEL;
          }
          if (recede256 > 0)
            plvl = lerp_u8(plvl, 0, recede256);
          this->draw_passage_(canvas, this->parent_[c], c, plvl);
        }

        // Cell itself blooms slightly after its incoming passage.
        uint8_t clvl;
        if (age < 40 && c != 0) {
          clvl = 0;
        } else if (age < 155) {
          const uint32_t u = c == 0 ? (age * 256u) / 115u : ((age - 40) * 256u) / 115u;
          clvl = lerp_u8(0, 255, smooth256(u));
        } else if (age < 620) {
          const uint32_t d = ((age - 155) * 256u) / 465u;
          clvl = lerp_u8(255, VISITED_LEVEL, smooth256(d));
        } else {
          clvl = VISITED_LEVEL;
        }
        if (recede256 > 0)
          clvl = lerp_u8(clvl, 0, recede256);
        this->draw_cell_(canvas, c, clvl);
      }

      // Entrance glow during flood.
      this->draw_entrance_(canvas, lerp_u8(VISITED_LEVEL, 0, recede256));

      // Goal marker: calm breathing until reached, steady highlight while flood_all finishes, bright bloom in FOUND.
      if (this->phase_ == Phase::FLOOD) {
        if (this->flood_ms_[goal] == 0) {
          const uint8_t w = pulse_wave_(now - this->phase_ms_, 840);
          this->draw_cell_(canvas, goal, perc_to_bcm_(lerp_u8(100, 230, w)));
          this->draw_exit_(canvas, perc_to_bcm_(lerp_u8(60, 160, w)));
        } else {
          this->draw_cell_(canvas, goal, 175);
          this->draw_exit_(canvas, 115);
        }
      } else {
        this->draw_cell_(canvas, goal, lerp_u8(255, 170, recede256));
        this->draw_exit_(canvas, lerp_u8(220, 110, recede256));
      }
      break;
    }

    case Phase::TRACE: {
      const uint32_t u = ((now - this->step_ms_) * 256u) / this->step_dur_;
      const uint32_t s = smooth256(u);

      this->draw_entrance_(canvas, PATH_LEVEL);
      if (this->path_len_ > 0)
        this->draw_cell_(canvas, this->path_[0], PATH_LEVEL);

      // Settled path segments up to trace_idx_ - 1.
      for (int i = 1; i < this->trace_idx_ && i < this->path_len_; i++) {
        this->draw_passage_(canvas, this->path_[i - 1], this->path_[i], PATH_LEVEL);
        this->draw_cell_(canvas, this->path_[i], PATH_LEVEL);
      }

      // Smoothly advancing tip into path_[trace_idx_].
      if (this->trace_idx_ < this->path_len_) {
        const int prev = this->path_[this->trace_idx_ - 1];
        const int curr = this->path_[this->trace_idx_];
        const uint8_t pass_lvl = lerp_u8(0, 255, s < 160 ? (s * 256u) / 160u : 256u);
        const uint8_t head_lvl = lerp_u8(0, 255, s > 64 ? ((s - 64u) * 256u) / 192u : 0u);
        this->draw_cell_(canvas, prev, lerp_u8(245, PATH_LEVEL, s));
        this->draw_passage_(canvas, prev, curr, pass_lvl);
        this->draw_cell_(canvas, curr, head_lvl);
        if (this->trace_idx_ == this->path_len_ - 1)
          this->draw_exit_(canvas, lerp_u8(0, PATH_LEVEL, s));
      }
      break;
    }

    case Phase::SHOW:
    case Phase::FADE: {
      // Solution ribbon with a gentle traveling shimmer from Start -> Goal.
      const uint32_t elapsed = now - this->phase_ms_;
      const int len = this->path_len_;
      const int total_span = (len + 6) * 16;
      const int pulse_pos = (int) (((elapsed % 1150u) * (uint32_t) total_span) / 1150u) - 3 * 16;

      auto shimmer_at = [&](int pos16) -> uint8_t {
        int dist = pos16 - pulse_pos;
        if (dist < 0)
          dist = -dist;
        if (dist >= 40)
          return 175;
        const uint32_t falloff = (uint32_t) (40 - dist);
        const uint32_t boost = (80u * falloff * falloff) / (40u * 40u);
        return clamp_u8(175 + (int) boost);
      };

      this->draw_entrance_(canvas, shimmer_at(-8));
      for (int i = 0; i < len; i++) {
        this->draw_cell_(canvas, this->path_[i], shimmer_at(i * 16));
        if (i > 0)
          this->draw_passage_(canvas, this->path_[i - 1], this->path_[i], shimmer_at(i * 16 - 8));
      }
      this->draw_exit_(canvas, shimmer_at(len * 16 - 8));

      // Smooth quadratic fade-out in FADE phase.
      if (this->phase_ == Phase::FADE) {
        const uint32_t u = ((now - this->phase_ms_) * 256u) / 700u;
        const uint32_t rem = u >= 256 ? 0 : 256u - u;
        const uint32_t scale = (rem * rem) >> 8;
        for (int y = 0; y < 16; y++) {
          for (int x = 0; x < 16; x++) {
            const uint8_t v = canvas.get(x, y);
            if (v > 0)
              canvas.set(x, y, (uint8_t) ((v * scale + 128u) >> 8));
          }
        }
      }
      break;
    }
  }
}

}  // namespace maze
}  // namespace esphome
