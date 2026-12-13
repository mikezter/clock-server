#include "snake.h"

#include <cstdlib>
#include <cstring>

#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace snake {

static const char *const TAG = "snake";

static constexpr int8_t DX[4] = {0, 1, 0, -1};
static constexpr int8_t DY[4] = {-1, 0, 1, 0};

void SnakeGame::setup() { this->reset_(); }

void SnakeGame::dump_config() {
  ESP_LOGCONFIG(TAG, "Snake:");
  LOG_UPDATE_INTERVAL(this);
}

void SnakeGame::reset_() {
  memset(this->occupied_, 0, sizeof(this->occupied_));
  // Horizontal, in the middle, heading right.
  this->len_ = START_LEN;
  this->head_ = START_LEN - 1;
  for (uint16_t i = 0; i < START_LEN; i++) {
    uint8_t c = 8 * W + 5 + i;
    this->body_[i] = c;
    this->occupied_[c] = true;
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
    if (this->occupied_[c])
      continue;
    if (k-- == 0) {
      this->food_ = c;
      return;
    }
  }
}

int SnakeGame::reachable_(int start) const {
  bool seen[CELLS];
  uint8_t stack[CELLS];
  memset(seen, 0, sizeof(seen));
  int sp = 0, count = 0;
  seen[start] = true;
  stack[sp++] = start;
  while (sp > 0) {
    int c = stack[--sp];
    count++;
    int x = c % W, y = c / W;
    for (int d = 0; d < 4; d++) {
      int nx = x + DX[d], ny = y + DY[d];
      if (nx < 0 || nx >= W || ny < 0 || ny >= H)
        continue;
      int n = ny * W + nx;
      if (seen[n] || this->occupied_[n])
        continue;
      seen[n] = true;
      stack[sp++] = n;
    }
  }
  return count - 1;  // without `start` itself
}

void SnakeGame::update() {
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
  const int fx = this->food_ % W, fy = this->food_ / W;

  int best_dir = -1, best_score = 0, ties = 0;
  for (int d = 0; d < 4; d++) {
    int nx = hx + DX[d], ny = hy + DY[d];
    if (nx < 0 || nx >= W || ny < 0 || ny >= H)
      continue;
    const int c = ny * W + nx;
    const bool eats = c == this->food_;
    // The tail moves out of the way this move, unless the snake grows.
    if (this->occupied_[c] && !(c == tail && !eats))
      continue;

    // Room left after this move: the board as it will be, flood-filled.
    if (!eats)
      this->occupied_[tail] = false;
    const bool was = this->occupied_[c];
    this->occupied_[c] = true;
    const int room = this->reachable_(c);
    this->occupied_[c] = was;
    if (!eats)
      this->occupied_[tail] = true;

    // Lower is better. Moves into too little room only as a last resort,
    // and then the roomiest one.
    int score;
    if (room >= this->len_ || eats || hungry) {
      int dist = this->food_ < 0 ? 0 : abs(nx - fx) + abs(ny - fy);
      score = dist * 2 + (d != this->dir_ ? 1 : 0);
    } else {
      score = 10000 - room;
    }

    if (best_dir < 0 || score < best_score) {
      best_dir = d;
      best_score = score;
      ties = 1;
    } else if (score == best_score && random_uint32() % ++ties == 0) {
      best_dir = d;  // reservoir sampling: each tie equally likely
    }
  }

  if (best_dir < 0) {  // boxed in
    this->pause_ = END_PAUSE_MOVES;
    return;
  }

  const int c = (hy + DY[best_dir]) * W + (hx + DX[best_dir]);
  const bool eats = c == this->food_;
  if (eats) {
    this->len_++;
  } else {
    this->occupied_[tail] = false;
  }
  this->head_ = (this->head_ + 1) % CELLS;
  this->body_[this->head_] = c;
  this->occupied_[c] = true;
  this->dir_ = best_dir;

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

void SnakeGame::draw(display::Display &it) const {
  for (uint16_t i = 0; i < this->len_; i++) {
    int c = this->body_[(this->head_ + CELLS - i) % CELLS];
    it.draw_pixel_at(c % W, c / W);
  }
  if (this->food_ >= 0)
    it.draw_pixel_at(this->food_ % W, this->food_ / W);
}

}  // namespace snake
}  // namespace esphome
