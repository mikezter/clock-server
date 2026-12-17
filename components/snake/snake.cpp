#include "snake.h"

#include <cstdlib>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace snake {

static const char *const TAG = "snake";

static constexpr int8_t DX[4] = {0, 1, 0, -1};
static constexpr int8_t DY[4] = {-1, 0, 1, 0};

// Grow a bitboard by one step in the four directions (row bit x = column x).
static void grow(const uint16_t *src, uint16_t *dst) {
  for (int y = 0; y < 16; y++) {
    uint32_t g = src[y] | (src[y] << 1) | (src[y] >> 1);
    if (y > 0)
      g |= src[y - 1];
    if (y < 15)
      g |= src[y + 1];
    dst[y] = (uint16_t) g;
  }
}

// Fill `reach` with every cell reachable from `start` through cells not in
// `blocked` (start included, even if blocked).
static void flood(const uint16_t *blocked, int start, uint16_t *reach) {
  memset(reach, 0, 16 * sizeof(uint16_t));
  reach[start / 16] = (uint16_t) (1u << (start % 16));
  for (;;) {
    uint16_t next[16];
    grow(reach, next);
    bool changed = false;
    for (int y = 0; y < 16; y++) {
      uint16_t r = (uint16_t) ((next[y] & ~blocked[y]) | reach[y]);
      changed |= r != reach[y];
      reach[y] = r;
    }
    if (!changed)
      return;
  }
}

static int count(const uint16_t *board) {
  int n = 0;
  for (int y = 0; y < 16; y++)
    n += __builtin_popcount(board[y]);
  return n;
}

void SnakeGame::setup() { this->reset_(); }

void SnakeGame::dump_config() {
  ESP_LOGCONFIG(TAG, "Snake:");
  ESP_LOGCONFIG(TAG, "  Mode: %s", this->smooth_ ? "smooth" : "stepped");
  LOG_UPDATE_INTERVAL(this);
}

void SnakeGame::set_step_ms(uint32_t ms) {
  if (ms < MIN_STEP_MS)
    ms = MIN_STEP_MS;
  if (ms == this->get_update_interval())
    return;
  this->set_update_interval(ms);
  this->start_poller();
}

uint16_t SnakeGame::fade_len_(uint16_t len) {
  uint16_t n = (len * TAIL_FADE_PCT + 50u) / 100u;
  if (len >= 3 && n < 1)
    n = 1;
  return n;
}

uint8_t SnakeGame::tail_gradient_(uint32_t pos_256, uint32_t fade_256) {
  if (fade_256 == 0u || pos_256 >= fade_256)
    return obegraensad_panel::Canvas::FULL;
  const uint32_t t = (pos_256 * 256u) / fade_256;  // 0..255
  return (uint8_t) (TAIL_MIN_PERC + (((255u - TAIL_MIN_PERC) * t) >> 8));
}

uint8_t SnakeGame::food_perc_(uint32_t now) {
  const uint32_t half = FOOD_PULSE_MS / 2u;
  const uint32_t ph = now % FOOD_PULSE_MS;
  const uint32_t tri = (ph < half) ? (ph * 256u / half) : ((FOOD_PULSE_MS - ph) * 256u / half);
  // Smoothstep (3t^2 - 2t^3) approximates a cosine wave without sinf/tables.
  const uint32_t s = (tri * tri * (768u - 2u * tri)) >> 16;  // 0..256
  return (uint8_t) (FOOD_MIN_PERC + (((uint32_t) (FOOD_MAX_PERC - FOOD_MIN_PERC) * s) >> 8));
}

void SnakeGame::mark_(int c, bool on) {
  if (on) {
    this->occ_[c / W] |= (uint16_t) (1u << (c % W));
  } else {
    this->occ_[c / W] &= (uint16_t) ~(1u << (c % W));
  }
}

void SnakeGame::reset_() {
  memset(this->occ_, 0, sizeof(this->occ_));
  // Horizontal, in the middle, heading right.
  this->len_ = START_LEN;
  this->head_ = START_LEN - 1;
  for (uint16_t i = 0; i < START_LEN; i++) {
    uint8_t c = 8 * W + 5 + i;
    this->body_[i] = c;
    this->mark_(c, true);
  }
  this->dir_ = 1;
  this->pause_ = 0;
  this->hunger_ = 0;
  this->step_active_ = false;
  this->ate_last_step_ = false;
  this->prev_tail_ = -1;
  this->turn_count_ = 0;
  this->place_food_();
}

void SnakeGame::exit_manual() {
  this->manual_ = false;
  this->turn_count_ = 0;
}

void SnakeGame::on_input(Input action) {
  const uint32_t now = millis();
  this->last_input_ms_ = now;
  this->last_render_ = now;  // wake immediately if paused
  this->manual_ = true;

  if (action == Input::RESTART) {
    this->reset_();
    return;
  }
  if (action == Input::KEEPALIVE)
    return;

  const int8_t d = static_cast<int8_t>(action);
  if (d < 0 || d > 3)
    return;
  const int8_t ref = this->turn_count_ > 0 ? this->turn_queue_[this->turn_count_ - 1] : this->dir_;
  // Ignore redundant direction or 180-degree self-reversal.
  if (d == ref || (d ^ 2) == ref)
    return;
  if (this->turn_count_ < 2)
    this->turn_queue_[this->turn_count_++] = d;
}

void SnakeGame::advance_(int c, int8_t dir, int tail) {
  const bool eats = c == this->food_;
  this->last_step_ms_ = millis();
  this->step_active_ = true;
  this->ate_last_step_ = eats;
  if (eats) {
    this->eaten_food_perc_ = this->food_perc_(this->last_step_ms_);
    this->prev_tail_ = -1;
    this->len_++;
  } else {
    this->prev_tail_ = tail;
    this->mark_(tail, false);
  }
  this->head_ = (this->head_ + 1) % CELLS;
  this->body_[this->head_] = c;
  this->mark_(c, true);
  this->dir_ = dir;

  if (eats) {
    this->hunger_ = 0;
    if (this->len_ >= WIN_LEN) {
      this->food_ = -1;
      this->pause_ = END_PAUSE_MOVES;
    } else {
      this->place_food_();
    }
  }
}

void SnakeGame::place_food_() {
  int free_cells = CELLS - this->len_;
  if (free_cells <= 0) {
    this->food_ = -1;
    return;
  }
  int k = random_uint32() % free_cells;
  for (int c = 0; c < CELLS; c++) {
    if (this->occupied_(c))
      continue;
    if (k-- == 0) {
      this->food_ = c;
      return;
    }
  }
}

void SnakeGame::food_distances_(const int *cells, int n, int tail, int *dist) const {
  int left = n;
  for (int i = 0; i < n; i++) {
    dist[i] = cells[i] == this->food_ ? 0 : -1;
    left -= dist[i] == 0;
  }
  if (this->food_ < 0)
    return;
  uint16_t blocked[H], seen[H], front[H];
  memcpy(blocked, this->occ_, sizeof(blocked));
  blocked[tail / W] &= (uint16_t) ~(1u << (tail % W));
  memset(seen, 0, sizeof(seen));
  seen[this->food_ / W] = (uint16_t) (1u << (this->food_ % W));
  memcpy(front, seen, sizeof(front));
  for (int step = 1; left > 0; step++) {
    uint16_t next[H];
    grow(front, next);
    bool any = false;
    for (int y = 0; y < H; y++) {
      next[y] &= (uint16_t) ~(seen[y] | blocked[y]);
      seen[y] |= next[y];
      front[y] = next[y];
      any |= next[y] != 0;
    }
    if (!any)
      return;
    for (int i = 0; i < n; i++) {
      if (dist[i] < 0 && ((next[cells[i] / W] >> (cells[i] % W)) & 1)) {
        dist[i] = step;
        left--;
      }
    }
  }
}

void SnakeGame::update() {
  const uint32_t now = millis();
  if (now - this->last_render_ > PAUSE_AFTER_MS)
    return;  // not shown: pause, continue when it is drawn again
  if (this->manual_ && (now - this->last_input_ms_ >= MANUAL_TIMEOUT_MS))
    this->exit_manual();
  if (this->pause_ > 0) {
    if (--this->pause_ == 0)
      this->reset_();
    return;
  }

  if (this->manual_) {
    int8_t d = this->dir_;
    if (this->turn_count_ > 0) {
      d = this->turn_queue_[0];
      this->turn_queue_[0] = this->turn_queue_[1];
      this->turn_count_--;
    }
    const int head = this->body_[this->head_];
    const int nx = (head % W) + DX[d];
    const int ny = (head / W) + DY[d];
    if (nx < 0 || nx >= W || ny < 0 || ny >= H) {
      this->pause_ = END_PAUSE_MOVES;
      this->turn_count_ = 0;
      return;
    }
    const int c = ny * W + nx;
    const int tail = this->body_[this->tail_index_()];
    const bool eats = c == this->food_;
    if (this->occupied_(c) && !(c == tail && !eats)) {
      this->pause_ = END_PAUSE_MOVES;
      this->turn_count_ = 0;
      return;
    }
    this->advance_(c, d, tail);
    return;
  }

  if (++this->hunger_ > STARVING_MOVES) {
    this->place_food_();
    this->hunger_ = 0;
  }
  const bool hungry = this->hunger_ > HUNGRY_MOVES;

  const int head = this->body_[this->head_];
  const int hx = head % W, hy = head / W;
  const int tail = this->body_[this->tail_index_()];
  const int next_tail = this->body_[(this->tail_index_() + 1) % CELLS];  // the tail after a move
  const int fx = this->food_ % W, fy = this->food_ / W;

  // The moves that do not hit a wall or the body.
  int cells[4], dirs[4], n = 0;
  for (int d = 0; d < 4; d++) {
    int nx = hx + DX[d], ny = hy + DY[d];
    if (nx < 0 || nx >= W || ny < 0 || ny >= H)
      continue;
    const int c = ny * W + nx;
    const bool eats = c == this->food_;
    // The tail moves out of the way this move, unless the snake grows.
    if (this->occupied_(c) && !(c == tail && !eats))
      continue;
    cells[n] = c;
    dirs[n++] = d;
  }
  int food_dist[4];
  this->food_distances_(cells, n, tail, food_dist);

  int best = -1, best_score = 0, ties = 0;
  for (int i = 0; i < n; i++) {
    const int c = cells[i], d = dirs[i];
    const bool eats = c == this->food_;
    // The board after this move; can the new head still reach the tail?
    const int new_tail = eats ? tail : next_tail;
    uint16_t blocked[H], reach[H];
    memcpy(blocked, this->occ_, sizeof(blocked));
    if (!eats)
      blocked[tail / W] &= (uint16_t) ~(1u << (tail % W));
    blocked[new_tail / W] &= (uint16_t) ~(1u << (new_tail % W));  // the target itself is free
    flood(blocked, c, reach);
    const bool safe = (reach[new_tail / W] >> (new_tail % W)) & 1;
    const int room = count(reach) - 1;

    // Lower is better. Unsafe moves only as a last resort, and then the roomiest.
    int score;
    if (safe || hungry) {
      int dist = this->food_ < 0 ? 0
                 : food_dist[i] >= 0 ? food_dist[i]
                                     : 1000 + abs(c % W - fx) + abs(c / W - fy);  // food walled off
      score = dist * 2 + (d != this->dir_ ? 1 : 0);
    } else {
      score = 100000 - room;
    }

    if (best < 0 || score < best_score) {
      best = i;
      best_score = score;
      ties = 1;
    } else if (score == best_score && random_uint32() % ++ties == 0) {
      best = i;  // reservoir sampling: each tie equally likely
    }
  }

  if (best < 0) {  // boxed in
    this->pause_ = END_PAUSE_MOVES;
    return;
  }

  this->advance_(cells[best], static_cast<int8_t>(dirs[best]), tail);
}

void SnakeGame::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  this->last_render_ = now;
  if (this->manual_ && (now - this->last_input_ms_ >= MANUAL_TIMEOUT_MS))
    this->exit_manual();
  const uint16_t tail_idx = this->tail_index_();

  if constexpr (obegraensad_panel::Canvas::PLANES > 1) {
    if (this->smooth_) {
      uint32_t u = 256u;
      if (this->step_active_) {
        const uint32_t interval = this->get_update_interval();
        const uint32_t elapsed = now - this->last_step_ms_;
        if (interval > 0u && elapsed < interval) {
          u = (elapsed * 256u) / interval;
        } else {
          this->step_active_ = false;
        }
      }

      // 1. Vacated tail cell fades smoothly down from TAIL_MIN_PERC to 0.
      if (this->prev_tail_ >= 0 && u < 256u) {
        const uint32_t r = 256u - u;
        const uint8_t level = (uint8_t) (((uint32_t) TAIL_MIN_PERC * r) >> 8);
        if (level > 0)
          canvas.set(this->prev_tail_ % W, this->prev_tail_ / W, level);
      }

      // 2. Body behind the leading head cell slides continuously along the tail fade.
      const uint32_t fade_new_256 = (uint32_t) fade_len_(this->len_) * 256u;
      uint32_t fade_256 = fade_new_256;
      if (this->ate_last_step_ && this->len_ > 1 && u < 256u) {
        const uint32_t fade_old_256 = (uint32_t) fade_len_(this->len_ - 1u) * 256u;
        fade_256 = fade_old_256 + (((fade_new_256 - fade_old_256) * u) >> 8);
      }

      for (uint16_t i = 0; i + 1 < this->len_; i++) {
        const uint8_t c = this->body_[(tail_idx + i) % CELLS];
        // Non-eating move: cell shifted from index i+1 to i over u in [0, 256].
        // Eating move: tail stayed anchored, so cell stayed at index i.
        const uint32_t pos_256 = (this->prev_tail_ >= 0) ? ((uint32_t) (i + 1u) * 256u - u) : ((uint32_t) i * 256u);
        canvas.set(c % W, c / W, tail_gradient_(pos_256, fade_256));
      }

      // 3. Leading head cell ramps smoothly up to full brightness.
      if (this->len_ > 0) {
        const uint8_t head_c = this->body_[this->head_];
        uint32_t start_perc = 0u;
        if (this->ate_last_step_) {
          // Swallowing food: brighten seamlessly from the food's level at the moment of capture.
          start_perc = this->eaten_food_perc_;
        } else if (this->prev_tail_ >= 0 && head_c == this->prev_tail_) {
          // Tail-chasing into the just-vacated cell: ramp monotonically from tail tip to full.
          start_perc = TAIL_MIN_PERC;
        }
        const uint32_t head_perc = start_perc + (((255u - start_perc) * u) >> 8);
        if (head_perc > 0)
          canvas.set(head_c % W, head_c / W, (uint8_t) head_perc);
      }

      // 4. Gently breathing food (fades in smoothly when newly placed after eating).
      if (this->food_ >= 0) {
        uint32_t fp = food_perc_(now);
        if (this->ate_last_step_ && u < 256u)
          fp = (fp * u) >> 8;
        if (fp > 0)
          canvas.set(this->food_ % W, this->food_ / W, (uint8_t) fp);
      }
      return;
    }
  }

  // Classic stepped mode (also 1-bit panel fallback).
  const uint32_t fade_256 = (uint32_t) fade_len_(this->len_) * 256u;
  for (uint16_t i = 0; i < this->len_; i++) {
    const uint8_t c = this->body_[(tail_idx + i) % CELLS];
    canvas.set(c % W, c / W, tail_gradient_((uint32_t) i * 256u, fade_256));
  }
  if (this->food_ >= 0)
    canvas.set(this->food_ % W, this->food_ / W);
}

}  // namespace snake
}  // namespace esphome
