#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace pong {

// Playable 1P/2P & self-playing Pong on the 16x16 BCM panel (image 19).
//
// - Left paddle (x = 0, P1 via Left Stick / D-pad) and Right paddle (x = 15,
//   P2 via Right Stick), each with its own independent 5 s AI takeover timer.
// - Sub-pixel 60 fps ball + 5-sample comet tail, dim dotted center net,
//   top-row score pips (first to 5 wins).
class Pong : public Component {
 public:
  enum class Input : uint8_t {
    P1_UP,
    P1_DOWN,
    P2_UP,
    P2_DOWN,
    ACTION,
    RESTART,
    KEEPALIVE,
  };

  void setup() override;
  void dump_config() override;
  void render(obegraensad_panel::Canvas &canvas);

  void on_input(Input action);
  bool is_manual() const { return this->p1_manual_ || this->p2_manual_; }
  bool is_p1_manual() const { return this->p1_manual_; }
  bool is_p2_manual() const { return this->p2_manual_; }
  void exit_manual() {
    this->p1_manual_ = false;
    this->p2_manual_ = false;
    this->p1_dir_ = 0;
    this->p2_dir_ = 0;
  }

 protected:
  static constexpr int W = 16;
  static constexpr int H = 16;
  static constexpr int TRAIL_LEN = 5;
  static constexpr uint8_t WIN_SCORE = 5;
  static constexpr uint32_t STEP_MS = 16;
  static constexpr uint32_t MANUAL_TIMEOUT_MS = 5000;
  static constexpr uint32_t MOVE_HOLD_MS = 135;
  static constexpr float PADDLE_HALF = 1.9f;

  void new_match_();
  void start_serve_(int dir, uint32_t now);
  void launch_ball_();
  void step_(uint32_t now);
  void update_paddle_(float &py, bool &manual, uint32_t last_in, int8_t &dir, uint32_t hold_until, float ai_err,
                      bool is_left, uint32_t now, float dt);

  float p1_y_{8.0f};
  float p2_y_{8.0f};
  uint8_t p1_flash_{0};
  uint8_t p2_flash_{0};
  uint8_t score_p1_{0};
  uint8_t score_p2_{0};

  float bx_{7.5f};
  float by_{8.0f};
  float bvx_{0.0f};
  float bvy_{0.0f};
  float tx_[TRAIL_LEN]{};
  float ty_[TRAIL_LEN]{};
  uint8_t trail_n_{0};
  uint8_t trail_tick_{0};

  bool serving_{true};
  int8_t serve_dir_{1};
  uint32_t serve_until_ms_{0};
  uint32_t win_until_ms_{0};
  int8_t winner_{0};

  float ai_err_p1_{0.0f};
  float ai_err_p2_{0.0f};

  // Independent manual control timers for 1P or 2P play.
  bool p1_manual_{false};
  bool p2_manual_{false};
  uint32_t p1_last_input_ms_{0};
  uint32_t p2_last_input_ms_{0};
  int8_t p1_dir_{0};
  int8_t p2_dir_{0};
  uint32_t p1_hold_until_{0};
  uint32_t p2_hold_until_{0};
  uint32_t last_step_ms_{0};
};

}  // namespace pong
}  // namespace esphome
