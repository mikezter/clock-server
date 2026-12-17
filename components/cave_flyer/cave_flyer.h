#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace cave_flyer {

// Playable & self-playing Cave Flyer / Flappy Pixel on the 16x16 BCM panel (image 20).
//
// - Smooth sub-pixel scrolling ceiling & floor tunnel (light gray with bright inner rim).
// - Dim parallax background stars exploiting 10-bit CIE 1931 dark steps.
// - Bright 255 flyer with gravity, flap impulse (Cross / Up), trailing flight wake,
//   and radial spark burst on crash.
// - Reverts to autonomous AI after 5 s without controller input.
class CaveFlyer : public Component {
 public:
  enum class Input : uint8_t {
    FLAP,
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
  static constexpr int W = 16;
  static constexpr int H = 16;
  static constexpr int PLAYER_X = 3;
  static constexpr int NUM_STARS = 6;
  static constexpr int NUM_SPARKS = 6;
  static constexpr uint32_t STEP_MS = 16;
  static constexpr uint32_t MANUAL_TIMEOUT_MS = 5000;

  struct Star {
    float x;
    float y;
    float speed;
    uint8_t shade;
  };

  struct Spark {
    float x;
    float y;
    float vx;
    float vy;
    uint8_t life;
  };

  void new_game_();
  void push_column_();
  void crash_(uint32_t now);
  void step_(uint32_t now);

  uint8_t ceil_[W + 1]{};   // rows 0 .. ceil_[x]-1 are solid ceiling
  uint8_t floor_[W + 1]{};  // rows floor_[x] .. 15 are solid floor
  float scroll_x_{0.0f};
  uint32_t cols_passed_{0};
  int8_t tunnel_dir_{1};

  float py_{7.5f};
  float vy_{0.0f};
  float wake_y_[PLAYER_X]{};  // flight wake at x = 2, 1, 0
  uint8_t wake_tick_{0};

  Star stars_[NUM_STARS]{};
  Spark sparks_[NUM_SPARKS]{};
  bool crashed_{false};
  uint32_t crash_until_ms_{0};

  bool manual_{false};
  uint32_t last_input_ms_{0};
  uint32_t last_step_ms_{0};
  uint32_t last_ai_flap_ms_{0};
};

}  // namespace cave_flyer
}  // namespace esphome
