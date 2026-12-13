#pragma once

#include <cstdint>

#include "esphome/components/display/display.h"
#include "esphome/core/component.h"

namespace esphome {
namespace snake {

// Self-playing Snake on the 16x16 panel (demo / attract mode).
//
// One move per update_interval. Food appears on a random free cell; the snake
// steers toward it and grows by one when it eats. Walls are solid. Each move
// is chosen like this:
//   1. never into a wall or into itself
//   2. avoid moves that leave less room than the snake is long (flood fill),
//      so it doesn't coil itself into a dead end
//   3. closest to the food (Manhattan distance)
//   4. on a tie keep going straight, otherwise pick at random
// Rule 2 can keep it circling forever outside a pocket with food in it, so
// after HUNGRY_MOVES without eating it drops rule 2 and takes the risk; after
// STARVING_MOVES the food moves to a new random cell.
// When it is stuck anyway, or has grown to WIN_LEN, the final picture stays
// for a few moves and a new game starts.
//
// The panel is 1 bit per pixel, so the snake is drawn solid: no temporal
// dithering (at 30 fps that reads as flicker, not as dimming).
class SnakeGame : public PollingComponent {
 public:
  void setup() override;
  void update() override;  // one move
  void dump_config() override;

  // Draw the current state; call from the display lambda on every frame.
  void draw(display::Display &it) const;

 protected:
  static constexpr int W = 16;
  static constexpr int H = 16;
  static constexpr int CELLS = W * H;
  static constexpr uint16_t START_LEN = 3;
  static constexpr uint16_t WIN_LEN = 128;     // half the board: start over
  static constexpr uint8_t END_PAUSE_MOVES = 4;  // keep the last picture ~3 s
  static constexpr uint16_t HUNGRY_MOVES = 50;
  static constexpr uint16_t STARVING_MOVES = 100;

  void reset_();
  void place_food_();
  uint16_t tail_index_() const { return (head_ + CELLS - len_ + 1) % CELLS; }
  int reachable_(int start) const;  // free cells reachable from `start`

  // Body as a ring buffer of cell indices (y * W + x); body_[head_] is the head.
  uint8_t body_[CELLS]{};
  bool occupied_[CELLS]{};
  uint16_t head_{0};
  uint16_t len_{0};
  int8_t dir_{1};      // 0 up, 1 right, 2 down, 3 left
  int16_t food_{-1};   // -1 = none
  uint8_t pause_{0};   // > 0: game over, moves left until the restart
  uint16_t hunger_{0}; // moves since the last meal
};

}  // namespace snake
}  // namespace esphome
