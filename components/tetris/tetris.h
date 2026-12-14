#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace tetris {

// Self-playing Tetris on the 16x16 panel (demo / attract mode),
// with all seven tetrominoes (I O T S Z J L) and all their rotations.
//
// Pieces come from a shuffled bag of seven, so each piece shows up once per
// seven. For every new piece the AI tries each rotation and column it can
// reach (rotate at the top, slide sideways, drop straight down) and scores
// the board it would leave: lines cleared, total height, holes, bumpiness.
// A bit of random noise on that score makes it play well but not perfectly,
// so the stack grows over time and games end.
//
// One tick per update_interval: the piece rotates or slides one step per tick
// until it is above its target, then falls one row per tick. Full rows are
// wiped from the middle outwards, then collapse. When a piece no longer fits
// at the top, the board holds for a moment, sinks out row by row, and a new
// game starts. Everything is drawn solid; no temporal dithering. While it is
// not shown, the game pauses.
class Tetris : public PollingComponent {
 public:
  void setup() override;
  void update() override;  // one tick
  void dump_config() override;

  // Draw the current state into the panel's canvas; call from the display
  // lambda on every frame while Tetris is shown. The game only plays while it
  // is drawn: after PAUSE_AFTER_MS without render() it pauses and later
  // continues where it stopped.
  void render(obegraensad_panel::Canvas &canvas);

 protected:
  static constexpr int W = 16;
  static constexpr int H = 16;
  static constexpr uint8_t WIPE_TICKS = W / 2;  // one column pair per tick
  static constexpr uint8_t GAME_OVER_TICKS = 20;
  // Random noise added to each placement score (see score_()); higher = more
  // mistakes, shorter games. Host simulation at 50 ms/tick: 60 = practically
  // endless (hours), 150 = ~8 min and ~120 lines per game (2..18 min),
  // 300 = ~2 min with few lines.
  static constexpr int NOISE = 150;
  static constexpr uint32_t PAUSE_AFTER_MS = 1000;

  enum class Phase : uint8_t { MOVE, DROP, WIPE, GAME_OVER, SINK };

  void new_game_();
  void spawn_();
  bool plan_();  // pick target_rot_/target_x_; false = no placement reachable
  void lock_();
  bool fits_(uint8_t type, uint8_t rot, int px, int py) const;
  int score_(const uint16_t *rows) const;

  uint16_t rows_[H]{};  // bit x = column x filled; row 0 is the top
  uint8_t bag_[7]{};
  uint8_t bag_pos_{7};  // 7 = bag empty, reshuffle

  uint8_t type_{0};
  uint8_t rot_{0};
  int8_t px_{0};  // top-left of the piece's bounding box
  int8_t py_{0};
  uint8_t target_rot_{0};
  int8_t target_x_{0};

  Phase phase_{Phase::MOVE};
  uint16_t full_rows_{0};  // WIPE: bit y = row y is full
  uint8_t timer_{0};       // WIPE/GAME_OVER: ticks so far
  uint32_t last_render_{0};
};

}  // namespace tetris
}  // namespace esphome
