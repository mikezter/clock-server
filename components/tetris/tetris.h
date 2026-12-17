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
// seven. Each shape has its own distinguishable perceptual grey shade so the
// locked stack preserves piece identity, while the active falling piece shines
// slightly brighter above a subtle ghost landing preview. Between update()
// ticks, render() interpolates horizontal slides, drops, lock flashes, outward
// glowing line-clear wipes, and game-over board sinking smoothly at 60 fps.
// While it is not shown, the game pauses.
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
  // mistakes, shorter games.
  static constexpr int NOISE = 150;
  static constexpr uint32_t PAUSE_AFTER_MS = 1000;
  static constexpr uint32_t LOCK_FLASH_MS = 180;
  static constexpr uint8_t GHOST_LEVEL = 54;

  enum class Phase : uint8_t { MOVE, DROP, WIPE, GAME_OVER, SINK };

  void new_game_();
  void spawn_();
  bool plan_();  // pick target_rot_/target_x_; false = no placement reachable
  void lock_();
  bool fits_(uint8_t type, uint8_t rot, int px, int py) const;
  int score_(const uint16_t *rows) const;

  uint16_t rows_[H]{};      // bit x = column x filled; row 0 is the top
  uint8_t color_[H][W]{};   // 0 = empty, 1..7 = piece type + 1
  uint8_t sink_bottom_[W]{};  // bottom row gliding off-screen during SINK
  uint8_t bag_[7]{};
  uint8_t bag_pos_{7};  // 7 = bag empty, reshuffle

  uint8_t type_{0};
  uint8_t rot_{0};
  int8_t px_{0};  // top-left of the piece's bounding box
  int8_t py_{0};
  int8_t prev_px_{0};
  int8_t prev_py_{0};
  uint8_t target_rot_{0};
  int8_t target_x_{0};

  Phase phase_{Phase::MOVE};
  uint16_t full_rows_{0};  // WIPE: bit y = row y is full
  uint8_t timer_{0};       // WIPE/GAME_OVER: ticks so far
  bool slide_interp_{false};
  bool sink_interp_{false};
  uint32_t last_tick_ms_{0};
  uint32_t wipe_start_ms_{0};
  uint32_t lock_ms_{0};
  uint8_t lock_cells_[4]{};  // y * 16 + x of recently locked piece
  uint8_t lock_count_{0};
  uint8_t lock_type_{0};
  uint32_t last_render_{0};
};

}  // namespace tetris
}  // namespace esphome
