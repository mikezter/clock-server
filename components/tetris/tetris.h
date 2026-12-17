#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace tetris {

// Playable & self-playing Tetris on the 16x16 panel, with all seven
// tetrominoes (I O T S Z J L) and all their rotations.
//
// Visual design (pure perceptual 0..255 space for 10-bit CIE 1931 BCM):
//   - Active falling block: brightest (255).
//   - Settled brick wall: uniform light gray (WALL_LEVEL).
//   - Optional landing shadow (ghost piece), toggled from ESPHome UI.
//   - Settling: newly locked pieces darken smoothly from 255 into WALL_LEVEL;
//     with lock_bleed enabled, their excess whiteness diffuses into neighboring
//     occupied wall bricks before vanishing into the wall.
//   - Line clear: selectable between Game Boy (3 smooth-faded blinks + fade
//     out, ~1.08 s) and NES (center-outward sweep with glowing afterglow,
//     ~0.76 s), timed by millis() so timing is consistent in AI & manual play.
//
// Control:
//   - Autonomous AI plays by default (7-bag, El-Tetris heuristic + noise).
//   - Any controller input via on_input() switches immediately to manual play
//     (playable gravity, wall kicks, lock delay, hard/soft drop).
//   - After MANUAL_TIMEOUT_MS (5 s) without input, the AI seamlessly takes
//     control back from the piece's current position.
//   - While not shown (1 s without render()), the game pauses.
class Tetris : public PollingComponent {
 public:
  enum class WipeStyle : uint8_t { GAME_BOY = 0, NES = 1 };

  enum class Input : uint8_t {
    LEFT,
    RIGHT,
    DOWN,
    ROTATE_CW,
    ROTATE_CCW,
    HARD_DROP,
    RESTART,
    KEEPALIVE,
  };

  void setup() override;
  void update() override;  // AI tick + GAME_OVER/SINK cadence
  void dump_config() override;

  // Draw the current state into the panel's canvas; call from the display
  // lambda on every frame while Tetris is shown.
  void render(obegraensad_panel::Canvas &canvas);

  // Runtime & YAML configuration toggles.
  void set_ghost(bool on) { this->ghost_ = on; }
  bool has_ghost() const { return this->ghost_; }
  void set_lock_bleed(bool on) { this->lock_bleed_ = on; }
  bool has_lock_bleed() const { return this->lock_bleed_; }
  void set_wipe_style(WipeStyle style) { this->wipe_style_ = style; }
  WipeStyle get_wipe_style() const { return this->wipe_style_; }

  // Controller input & manual-mode control.
  void on_input(Input action);
  bool is_manual() const { return this->manual_; }
  void exit_manual();

 protected:
  static constexpr int W = 16;
  static constexpr int H = 16;
  static constexpr uint8_t GAME_OVER_TICKS = 20;
  // Random noise added to each AI placement score; higher = more mistakes.
  static constexpr int NOISE = 150;
  static constexpr uint32_t PAUSE_AFTER_MS = 1000;

  // Perceptual brightness hierarchy (0..255).
  static constexpr uint8_t ACTIVE_LEVEL = 255;
  static constexpr uint8_t WALL_LEVEL = 120;
  static constexpr uint8_t GHOST_LEVEL = 48;
  static constexpr uint16_t GLOW_MAX = 4095;  // 12-bit fixed-point excess over WALL_LEVEL
  static constexpr uint32_t GLOW_STEP_MS = 16;

  // Line-clear animation timings (millis()-based).
  static constexpr uint32_t WIPE_GB_BLINK_MS = 900;    // 3 x 300 ms smooth pulses
  static constexpr uint32_t WIPE_GB_FADEOUT_MS = 180;  // final fade to black
  static constexpr uint32_t WIPE_GB_TOTAL_MS = WIPE_GB_BLINK_MS + WIPE_GB_FADEOUT_MS;
  static constexpr uint32_t WIPE_NES_SWEEP_MS = 480;      // 8 pairs x 60 ms (~4 frames/pair)
  static constexpr uint32_t WIPE_NES_AFTERGLOW_MS = 280;  // trailing glow per swept cell
  static constexpr uint32_t WIPE_NES_TOTAL_MS = WIPE_NES_SWEEP_MS + WIPE_NES_AFTERGLOW_MS;

  // Playable manual-mode timings.
  static constexpr uint32_t MANUAL_TIMEOUT_MS = 5000;
  static constexpr uint32_t MANUAL_GRAVITY_START_MS = 500;
  static constexpr uint32_t MANUAL_GRAVITY_MIN_MS = 160;
  static constexpr uint32_t MANUAL_SLIDE_MS = 45;
  static constexpr uint32_t LOCK_DELAY_MS = 350;
  static constexpr uint8_t MAX_LOCK_RESETS = 6;

  enum class Phase : uint8_t { MOVE, DROP, WIPE, GAME_OVER, SINK };

  void new_game_();
  void spawn_();
  bool plan_();               // AI plan from spawn position
  void plan_from_current_();  // AI plan from current (px_, py_, rot_) on handover
  void lock_();
  void collapse_wipe_();
  void step_wipe_(uint32_t now);
  void step_manual_(uint32_t now);
  void step_glow_(uint32_t now);
  bool fits_(uint8_t type, uint8_t rot, int px, int py) const;
  int score_(const uint16_t *rows) const;
  uint32_t wipe_duration_ms_() const;
  uint32_t manual_gravity_ms_() const;
  uint8_t wall_shade_(int x, int y) const;
  void touch_lock_delay_(uint32_t now);

  uint16_t rows_[H]{};         // bit x = column x filled; row 0 is the top
  uint16_t glow_[H][W]{};      // 0..GLOW_MAX excess brightness above WALL_LEVEL
  uint16_t sink_bottom_row_{0};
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
  uint8_t timer_{0};       // GAME_OVER: ticks so far
  uint16_t lines_cleared_{0};
  bool slide_interp_{false};
  bool sink_interp_{false};
  bool glow_active_{false};

  // Visual options (configurable via YAML and ESPHome UI).
  bool ghost_{true};
  bool lock_bleed_{false};
  WipeStyle wipe_style_{WipeStyle::GAME_BOY};

  // Timing state.
  uint32_t last_tick_ms_{0};
  uint32_t slide_start_ms_{0};
  uint32_t slide_dur_ms_{90};
  uint32_t wipe_start_ms_{0};
  uint32_t last_glow_ms_{0};
  uint32_t last_render_{0};

  // Manual play state.
  bool manual_{false};
  uint32_t last_input_ms_{0};
  uint32_t last_gravity_ms_{0};
  bool lock_delay_active_{false};
  uint32_t lock_delay_start_ms_{0};
  uint8_t lock_resets_{0};
};

}  // namespace tetris
}  // namespace esphome
