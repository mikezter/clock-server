#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace breakout {

// Playable & self-playing Breakout on the 16x16 BCM panel (image 18).
//
// - 4 rows x 16 cols of bricks whose gray level encodes hit points (3 HP = 210,
//   2 HP = 145, 1 HP = 85), flashing bright on hit and fading cleanly on break.
// - Sub-pixel 60 fps paddle (4 px, widens to 6 px on powerup) and up to 3 balls
//   with bilinear splatting and fading comet tails.
// - Any controller input via on_input() switches immediately to manual play;
//   after 5 s idle, the AI resumes seamlessly.
class Breakout : public Component {
 public:
  enum class Input : uint8_t {
    LEFT,
    RIGHT,
    ACTION,
    RESTART,
    KEEPALIVE,
  };

  void setup() override;
  void dump_config() override;
  void render(obegraensad_panel::Canvas &canvas);

  void on_input(Input action);
  bool is_manual() const { return this->manual_; }
  void exit_manual() {
    this->manual_ = false;
    this->move_dir_ = 0;
  }

 protected:
  static constexpr int W = 16;
  static constexpr int H = 16;
  static constexpr int BRICK_Y0 = 1;
  static constexpr int BRICK_ROWS = 4;
  static constexpr int MAX_BALLS = 3;
  static constexpr int TRAIL_LEN = 4;
  static constexpr uint32_t STEP_MS = 16;
  static constexpr uint32_t MANUAL_TIMEOUT_MS = 5000;
  static constexpr uint32_t MOVE_HOLD_MS = 180;
  static constexpr uint32_t WIDE_DURATION_MS = 10000;
  static constexpr uint32_t SERVE_AUTO_MS = 1200;

  struct Ball {
    bool active{false};
    float x{7.5f};
    float y{13.5f};
    float vx{0.0f};
    float vy{0.0f};
    float tx[TRAIL_LEN]{};
    float ty[TRAIL_LEN]{};
    uint8_t trail_n{0};
  };

  void new_game_();
  void build_wave_();
  void reset_serve_(uint32_t now);
  void launch_ball_();
  void spawn_multiball_();
  void step_(uint32_t now);
  float paddle_half_w_(uint32_t now) const;
  float ai_target_x_() const;

  uint8_t hp_[BRICK_ROWS][W]{};
  uint8_t flash_[BRICK_ROWS][W]{};
  Ball balls_[MAX_BALLS]{};

  float paddle_x_{7.5f};
  uint8_t paddle_flash_{0};
  uint8_t lives_{3};
  uint8_t wave_{1};
  bool serving_{true};
  uint32_t serve_ms_{0};
  uint32_t pause_until_ms_{0};
  bool wave_clear_pending_{false};
  uint32_t wide_until_ms_{0};

  // Falling powerup (alternates wide paddle / multi-ball).
  bool pu_active_{false};
  float pu_x_{0.0f};
  float pu_y_{0.0f};
  bool pu_multiball_{false};
  bool pu_next_multi_{false};

  // AI & manual input state.
  float ai_err_{0.0f};
  bool manual_{false};
  uint32_t last_input_ms_{0};
  int8_t move_dir_{0};
  uint32_t move_until_ms_{0};
  uint32_t last_step_ms_{0};
  uint8_t trail_tick_{0};
};

}  // namespace breakout
}  // namespace esphome
