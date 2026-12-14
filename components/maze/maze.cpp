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

static inline uint64_t cell_bit(int c) { return (uint64_t) 1 << c; }

// The neighbour of cell c in direction d, or -1 at the edge.
static int neighbour(int c, int d) {
  const int x = c % 8 + DX[d], y = c / 8 + DY[d];
  return (x < 0 || x >= 8 || y < 0 || y >= 8) ? -1 : y * 8 + x;
}

void Maze::setup() { this->new_maze_(); }

void Maze::dump_config() {
  ESP_LOGCONFIG(TAG, "Maze:");
  LOG_UPDATE_INTERVAL(this);
}

void Maze::light_(int x, int y, bool on) {
  const uint16_t b = (uint16_t) (0x8000u >> x);
  if (on) {
    this->lit_[y] |= b;
  } else {
    this->lit_[y] &= (uint16_t) ~b;
  }
}

bool Maze::open_(int a, int b) const {
  const int x = (cell_x_(a) + cell_x_(b)) / 2, y = (cell_y_(a) + cell_y_(b)) / 2;
  return (this->passages_[y] >> (15 - x)) & 1;
}

void Maze::new_maze_() {
  memset(this->lit_, 0, sizeof(this->lit_));
  memset(this->passages_, 0, sizeof(this->passages_));
  this->visited_ = cell_bit(START);
  this->stack_[0] = START;
  this->sp_ = 1;
  this->light_(cell_x_(START), cell_y_(START), true);
  this->passages_[cell_y_(START)] |= (uint16_t) (0x8000u >> cell_x_(START));
  this->phase_ = Phase::CARVE;
  this->timer_ = 0;
}

void Maze::carve_step_() {
  if (this->sp_ == 0) {  // every cell carved: the wave starts at the entrance
    memset(this->parent_, NO_PARENT, sizeof(this->parent_));
    this->visited_ = cell_bit(START);
    this->front_ = cell_bit(START);
    this->light_(cell_x_(START), cell_y_(START), false);
    this->phase_ = Phase::FLOOD;
    this->timer_ = 0;
    return;
  }
  const int c = this->stack_[this->sp_ - 1];
  int options[4], n = 0;
  for (int d = 0; d < 4; d++) {
    const int nb = neighbour(c, d);
    if (nb >= 0 && !(this->visited_ & cell_bit(nb)))
      options[n++] = nb;
  }
  if (n == 0) {  // dead end: back up
    this->sp_--;
    return;
  }
  const int nb = options[random_uint32() % n];
  const int px = (cell_x_(c) + cell_x_(nb)) / 2, py = (cell_y_(c) + cell_y_(nb)) / 2;
  this->passages_[py] |= (uint16_t) (0x8000u >> px);
  this->passages_[cell_y_(nb)] |= (uint16_t) (0x8000u >> cell_x_(nb));
  this->light_(px, py, true);
  this->light_(cell_x_(nb), cell_y_(nb), true);
  this->visited_ |= cell_bit(nb);
  this->stack_[this->sp_++] = nb;
}

void Maze::flood_step_() {
  uint64_t next = 0;
  for (int c = 0; c < CELLS; c++) {
    if (!(this->front_ & cell_bit(c)))
      continue;
    for (int d = 0; d < 4; d++) {
      const int nb = neighbour(c, d);
      if (nb < 0 || (this->visited_ & cell_bit(nb)) || !this->open_(c, nb))
        continue;
      this->visited_ |= cell_bit(nb);
      this->parent_[nb] = c;
      next |= cell_bit(nb);
      this->light_((cell_x_(c) + cell_x_(nb)) / 2, (cell_y_(c) + cell_y_(nb)) / 2, false);
      this->light_(cell_x_(nb), cell_y_(nb), false);
    }
  }
  this->front_ = next;
  if (this->visited_ & cell_bit(GOAL)) {
    // Found: the rest of the maze goes dark, the path is traced back.
    memset(this->lit_, 0, sizeof(this->lit_));
    this->trace_ = GOAL;
    this->phase_ = Phase::TRACE;
  } else if (next == 0) {
    this->new_maze_();  // cannot happen in a carved maze; start over to be safe
  }
}

void Maze::trace_step_() {
  const int c = this->trace_;
  this->light_(cell_x_(c), cell_y_(c), true);
  const int p = this->parent_[c];
  if (p == NO_PARENT) {
    this->phase_ = Phase::SHOW;
    this->timer_ = 0;
    return;
  }
  this->light_((cell_x_(c) + cell_x_(p)) / 2, (cell_y_(c) + cell_y_(p)) / 2, true);
  this->trace_ = p;
}

void Maze::update() {
  if (millis() - this->last_render_ > PAUSE_AFTER_MS)
    return;  // not shown: pause, continue when it is drawn again
  switch (this->phase_) {
    case Phase::CARVE:
      this->carve_step_();
      break;
    case Phase::FLOOD:
      if (++this->timer_ % 2 == 0)
        this->flood_step_();
      break;
    case Phase::TRACE:
      this->trace_step_();
      break;
    case Phase::SHOW:
      if (++this->timer_ >= SHOW_TICKS) {
        this->phase_ = Phase::FADE;
        this->timer_ = 0;
      }
      break;
    case Phase::FADE: {
      // Each lit pixel goes out with probability 1/ticks left: all dark at the end.
      const uint32_t left = FADE_TICKS - this->timer_;
      for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++)
          if (this->lit_px_(x, y) && random_uint32() % left == 0)
            this->light_(x, y, false);
      if (++this->timer_ >= FADE_TICKS)
        this->new_maze_();
      break;
    }
  }
}

void Maze::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  this->last_render_ = now;
  for (int y = 0; y < 16; y++)
    for (int x = 0; x < 16; x++)
      if (this->lit_px_(x, y))
        canvas.set(x, y);
  const bool blink_off = (now / BLINK_MS) % 2;
  if (blink_off && this->phase_ == Phase::CARVE && this->sp_ > 0) {
    const int c = this->stack_[this->sp_ - 1];
    canvas.set(cell_x_(c), cell_y_(c), 0);
  }
  if (this->phase_ == Phase::FLOOD)
    canvas.set(cell_x_(GOAL), cell_y_(GOAL), blink_off ? 0 : obegraensad_panel::Canvas::FULL);
}

}  // namespace maze
}  // namespace esphome
