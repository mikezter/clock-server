#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace invaders {

// Playable & self-playing Space Invaders on the 16x16 BCM panel (image 21).
//
// - 3x6 invader formation marching side-to-side and stepping down, accelerating
//   as fewer invaders remain.
// - 3 destructible 2-HP shields at y = 12 eroded by both player & enemy bolts.
// - 3-px inverted-T ship at y = 14..15 (255), glowing laser bolts, fading sparks.
// - Reverts to autonomous dodging/sniping AI after 5 s without input.
class SpaceInvaders : public Component {
 public:
  enum class Input : uint8_t {
    LEFT,
    RIGHT,
    FIRE,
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
  static constexpr int ROWS = 3;
  static constexpr int COLS = 6;
  static constexpr int SHIELD_Y = 12;
  static constexpr int MAX_PBULLETS = 2;
  static constexpr int MAX_EBULLETS = 3;
  static constexpr int MAX_SPARKS = 8;
  static constexpr uint32_t STEP_MS = 16;
  static constexpr uint32_t MANUAL_TIMEOUT_MS = 5000;
  static constexpr uint32_t MOVE_HOLD_MS = 135;
  static constexpr uint32_t FIRE_COOLDOWN_MS = 220;

  struct Bullet {
    bool active{false};
    float x{0.0f};
    float y{0.0f};
  };

  struct Spark {
    float x{0.0f};
    float y{0.0f};
    float vx{0.0f};
    float vy{0.0f};
    uint8_t life{0};
  };

  void new_game_();
  void start_wave_(uint32_t now);
  void fire_player_(uint32_t now);
  void spawn_sparks_(float x, float y);
  int count_alive_() const;
  void step_march_(uint32_t now);
  void step_ai_(uint32_t now, float dt);
  void step_(uint32_t now);

  uint8_t alive_[ROWS]{};  // bit c (0..5) = invader (r, c) alive
  int8_t form_x_{2};
  int8_t form_y_{1};
  int8_t march_dir_{1};
  uint8_t march_phase_{0};
  uint32_t last_march_ms_{0};
  uint32_t next_enemy_shot_ms_{0};
  uint8_t wave_{1};

  uint8_t shield_[W]{};  // 0, 1, 2 HP at SHIELD_Y
  float ship_x_{7.5f};
  bool ship_dead_{false};
  uint32_t reset_until_ms_{0};
  bool wave_clear_pending_{false};
  uint32_t last_fire_ms_{0};

  Bullet pbullets_[MAX_PBULLETS]{};
  Bullet ebullets_[MAX_EBULLETS]{};
  Spark sparks_[MAX_SPARKS]{};

  bool manual_{false};
  uint32_t last_input_ms_{0};
  int8_t move_dir_{0};
  uint32_t move_until_ms_{0};
  uint32_t last_step_ms_{0};
};

}  // namespace invaders
}  // namespace esphome
