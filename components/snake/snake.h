#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace snake {

// Self-playing Snake on the 16x16 panel (demo / attract mode).
//
// One move per update_interval. Food appears on a random free cell; the snake
// steers toward it and grows by one when it eats. Walls are solid. Each move
// is chosen like this:
//   1. never into a wall or into itself
//   2. only "safe" moves: after the move the head can still reach the tail.
//      The tail keeps moving out of the way, so a snake that can follow its
//      tail cannot box itself in
//   3. the shortest way to the food (steps around the body, not straight-line)
//   4. on a tie keep going straight, otherwise pick at random
// Without a safe move it takes the one that leaves the most room. Following
// the tail can keep it circling outside a pocket with food in it, so after
// HUNGRY_MOVES without eating it drops rule 2 and takes the risk; after
// STARVING_MOVES the food moves to a new random cell.
// When it is stuck anyway, or has grown to WIN_LEN, the final picture stays
// for a few moves and a new game starts. Host stats: mean final length ~104
// of 128, ~8 % of games reach WIN_LEN.
//
// The board is a bitboard (one uint16_t per row), so the reachability checks
// are row-wise bit operations. With BCM grey levels, the trailing TAIL_FADE_PCT
// percent of the snake's body fades smoothly down toward the tail tip, making
// movement direction immediately visible even when chasing its own tail.
// In smooth mode (default on BCM panels), render() interpolates sub-step
// progress between update() ticks: the leading head pixel ramps in, the
// trailing body gradient slides continuously, the vacated tail cell fades out
// to black, and the food breathes gently.
// The game only plays while it is drawn; hidden, it pauses.
class SnakeGame : public PollingComponent {
 public:
  enum class Input : uint8_t { UP = 0, RIGHT = 1, DOWN = 2, LEFT = 3, RESTART, KEEPALIVE };

  void setup() override;
  void update() override;  // one move
  void dump_config() override;

  void set_smooth(bool smooth) { this->smooth_ = smooth; }
  bool is_smooth() const { return this->smooth_; }
  void set_step_ms(uint32_t ms);
  uint32_t get_step_ms() const { return this->get_update_interval(); }

  void on_input(Input action);
  bool is_manual() const { return this->manual_; }
  void exit_manual();

  // Draw the current state into the panel's canvas; call from the display
  // lambda on every frame while Snake is shown.
  void render(obegraensad_panel::Canvas &canvas);

 protected:
  static constexpr int W = 16;
  static constexpr int H = 16;
  static constexpr int CELLS = W * H;
  static constexpr uint16_t START_LEN = 3;
  static constexpr uint16_t WIN_LEN = 128;       // half the board: start over
  static constexpr uint8_t END_PAUSE_MOVES = 4;  // keep the last picture a moment
  static constexpr uint16_t HUNGRY_MOVES = 50;
  static constexpr uint16_t STARVING_MOVES = 100;
  static constexpr uint32_t PAUSE_AFTER_MS = 1000;
  static constexpr uint32_t MANUAL_TIMEOUT_MS = 5000;
  static constexpr uint32_t MIN_STEP_MS = 50;
  static constexpr uint8_t TAIL_FADE_PCT = 70;
  static constexpr uint8_t TAIL_MIN_PERC = 78;       // perceptual tail-tip floor
  static constexpr uint32_t FOOD_PULSE_MS = 3600;    // slow, calm breathing period
  static constexpr uint8_t FOOD_MIN_PERC = 176;      // ~69% perceived
  static constexpr uint8_t FOOD_MAX_PERC = 248;      // ~97% perceived

  static uint16_t fade_len_(uint16_t len);
  static uint8_t tail_gradient_(uint32_t pos_256, uint32_t fade_256);
  static uint8_t food_perc_(uint32_t now);

  void reset_();
  void place_food_();
  void advance_(int c, int8_t dir, int tail);
  uint16_t tail_index_() const { return (head_ + CELLS - len_ + 1) % CELLS; }
  bool occupied_(int c) const { return (this->occ_[c / W] >> (c % W)) & 1; }
  void mark_(int c, bool on);
  // Steps from the food to each of the n cells (breadth-first over free
  // cells, the tail counts as free); -1 = not reachable.
  void food_distances_(const int *cells, int n, int tail, int *dist) const;

  // Body as a ring buffer of cell indices (y * W + x); body_[head_] is the head.
  uint8_t body_[CELLS]{};
  uint16_t occ_[H]{};  // bit x of row y: cell occupied by the snake
  uint16_t head_{0};
  uint16_t len_{0};
  int8_t dir_{1};       // 0 up, 1 right, 2 down, 3 left
  int16_t food_{-1};    // -1 = none
  uint8_t pause_{0};    // > 0: game over, moves left until the restart
  uint16_t hunger_{0};  // moves since the last meal
  uint32_t last_render_{0};

  // Smooth-mode sub-step interpolation state.
  bool smooth_{true};
  bool step_active_{false};
  bool ate_last_step_{false};
  int16_t prev_tail_{-1};  // cell vacated on the last non-eating move (-1 = none)
  uint8_t eaten_food_perc_{FOOD_MAX_PERC};
  uint32_t last_step_ms_{0};

  // Manual play state (reverts to AI after MANUAL_TIMEOUT_MS without input).
  bool manual_{false};
  uint32_t last_input_ms_{0};
  int8_t turn_queue_[2]{-1, -1};
  uint8_t turn_count_{0};
};

}  // namespace snake
}  // namespace esphome
