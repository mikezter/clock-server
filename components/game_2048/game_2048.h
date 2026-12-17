#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace game_2048 {

// Playable & self-playing 2048 on the 16x16 BCM panel (image 22).
//
// - 4x4 grid of 3x3 tiles at (c*4, r*4) separated by 1 px dark gutters; row 15
//   shows dim progress pips up to the highest tile tier on the board.
// - Distinct perceptual brightness + 3x3 geometric glyph patterns distinguish
//   tiers 2..2048 in monochrome.
// - Smooth 60 fps slide interpolation, bright merge pop, and spawn fade-in.
// - Corner-monotonicity AI plays every 420 ms when idle; yields immediately on
//   controller input and resumes after 5 s without input.
class Game2048 : public Component {
 public:
  enum class Input : uint8_t {
    UP = 0,
    RIGHT = 1,
    DOWN = 2,
    LEFT = 3,
    RESTART,
    KEEPALIVE,
  };

  void setup() override;
  void dump_config() override;
  void render(obegraensad_panel::Canvas &canvas);

  void on_input(Input action);
  bool is_manual() const { return this->manual_; }
  void exit_manual() { this->manual_ = false; }

 protected:
  static constexpr int N = 4;
  static constexpr uint32_t SLIDE_MS = 140;
  static constexpr uint32_t MERGE_POP_MS = 180;
  static constexpr uint32_t SPAWN_MS = 140;
  static constexpr uint32_t AI_MOVE_MS = 420;
  static constexpr uint32_t GAME_OVER_MS = 1500;
  static constexpr uint32_t MANUAL_TIMEOUT_MS = 5000;

  struct SlideEntry {
    uint8_t tier;
    uint8_t fr, fc;
    uint8_t tr, tc;
    bool merged;
  };

  void new_game_();
  void spawn_tile_(uint32_t now);
  bool apply_move_(uint8_t dir, uint32_t now);
  static bool simulate_move_(const uint8_t src[N][N], uint8_t dir, uint8_t dst[N][N], int &merges);
  static int eval_board_(const uint8_t b[N][N]);
  bool has_any_move_() const;
  int pick_ai_move_() const;
  static void draw_tile_(obegraensad_panel::Canvas &canvas, float ox, float oy, uint8_t tier, uint32_t scale_256,
                         uint32_t pop_256, uint32_t now);

  uint8_t board_[N][N]{};  // 0 = empty, 1..11 = 2..2048
  SlideEntry anims_[16]{};
  uint8_t anim_count_{0};
  uint32_t anim_start_ms_{0};
  bool anim_active_{false};

  int8_t spawn_r_{-1};
  int8_t spawn_c_{-1};
  uint32_t spawn_start_ms_{0};

  bool game_over_{false};
  uint32_t game_over_ms_{0};
  uint32_t last_ai_ms_{0};
  uint32_t last_render_ms_{0};

  bool manual_{false};
  uint32_t last_input_ms_{0};
};

}  // namespace game_2048
}  // namespace esphome
