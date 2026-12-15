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
  LOG_UPDATE_INTERVAL(this);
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
  this->place_food_();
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
  if (millis() - this->last_render_ > PAUSE_AFTER_MS)
    return;  // not shown: pause, continue when it is drawn again
  if (this->pause_ > 0) {
    if (--this->pause_ == 0)
      this->reset_();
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

  const int c = cells[best];
  const bool eats = c == this->food_;
  if (eats) {
    this->len_++;
  } else {
    this->mark_(tail, false);
  }
  this->head_ = (this->head_ + 1) % CELLS;
  this->body_[this->head_] = c;
  this->mark_(c, true);
  this->dir_ = dirs[best];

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

bool SnakeGame::chasing_tail_() const {
  if (this->len_ < 4)
    return false;
  const int head = this->body_[this->head_];
  const int tail = this->body_[this->tail_index_()];
  const int next_tail = this->body_[(this->tail_index_() + 1) % CELLS];
  const int dx = DX[this->dir_], dy = DY[this->dir_];
  // Head directly behind the tail (one more step in its direction lands on
  // the tail) and the tail moving on in that same direction.
  return head % W + dx == tail % W && head / W + dy == tail / W &&  //
         tail % W + dx == next_tail % W && tail / W + dy == next_tail / W;
}

void SnakeGame::render(obegraensad_panel::Canvas &canvas) {
  this->last_render_ = millis();
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++)
      if ((this->occ_[y] >> x) & 1)
        canvas.set(x, y);
  if (this->chasing_tail_()) {
    const int head = this->body_[this->head_];
    canvas.set(head % W, head / W, 0);  // a dark pixel runs along the closed line
  }
  if (this->food_ >= 0)
    canvas.set(this->food_ % W, this->food_ / W);
}

}  // namespace snake
}  // namespace esphome
