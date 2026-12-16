#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace maze {

// A maze builds itself and gets solved, over and over (image 14).
//
// Supports two layouts for comparison:
//   WIDE_5X5: 5x5 cells, 2x2 corridors, 1 px dim walls + outer frame (exact 16x16).
//             Walls stay softly lit while bright action moves through dark corridors.
//   DENSE_7X7: 7x7 cells, 1x1 corridors, 1 px black walls (15x15).
//              Carved corridors stay softly lit while black walls separate bright paths.
//
// Phases (timed smoothly via millis() at 60 fps with 7-bit BCM grey levels):
//   CARVE      recursive backtracker with glowing head, comet tail, and visible backtrack
//   HOLD_MAZE  brief pause with softly breathing Start and Goal markers
//   FLOOD      BFS light-wave expanding from Start, dead ends dim out naturally
//   FOUND      Goal blooms while flooded corridors recede to the base maze
//   TRACE      shortest path illuminates from Start to Goal over the visible maze
//   SHOW       solution holds with a gentle traveling shimmer from Start to Goal
//   FADE       smooth BCM fade-out to black, brief beat, then a new maze starts
//
// Pauses cleanly when not rendered for PAUSE_AFTER_MS and resumes where it left off.
class Maze : public PollingComponent {
 public:
  enum class Mode : uint8_t { WIDE_5X5, DENSE_7X7 };

  void setup() override;
  void update() override {}
  void dump_config() override;

  void set_mode(Mode mode) {
    if (this->mode_ != mode) {
      this->mode_ = mode;
      if (this->has_rendered_)
        this->new_maze_();
    }
  }
  Mode mode() const { return this->mode_; }
  void set_flood_all(bool flood_all) { this->flood_all_ = flood_all; }
  bool flood_all() const { return this->flood_all_; }

  // Draw the current state into the panel's canvas; call every frame while shown.
  void render(obegraensad_panel::Canvas &canvas);

 protected:
  static constexpr int MAX_N = 7;
  static constexpr int MAX_CELLS = MAX_N * MAX_N;
  static constexpr uint8_t NO_PARENT = 0xFF;
  static constexpr uint32_t PAUSE_AFTER_MS = 1000;

  // Perceptual brightness (0..255) -> linear BCM (0..255), matching Snake.
  // Floor ~24 uses bit 4 (plane 3) so dim structure survives low global brightness.
  static constexpr uint8_t BASE_LEVEL = 24;
  static constexpr uint8_t VISITED_5X5 = 42;
  static constexpr uint8_t VISITED_7X7 = 58;
  static constexpr uint8_t PATH_LEVEL = 195;

  enum class Phase : uint8_t { CARVE, HOLD_MAZE, FLOOD, FOUND, TRACE, SHOW, FADE };

  static uint8_t perc_to_bcm_(uint32_t perc);
  static uint8_t pulse_wave_(uint32_t t_ms, uint32_t period_ms);

  int grid_n_() const { return this->mode_ == Mode::WIDE_5X5 ? 5 : 7; }
  int num_cells_() const { return this->grid_n_() * this->grid_n_(); }
  int neighbour_(int c, int d) const;

  void new_maze_();
  void advance_(uint32_t now);
  void carve_step_(uint32_t now);
  void flood_step_(uint32_t now);
  void trace_step_(uint32_t now);

  // Drawing helpers that adapt automatically to WIDE_5X5 vs DENSE_7X7.
  void draw_cell_(obegraensad_panel::Canvas &canvas, int c, uint8_t level, bool use_max = true) const;
  void draw_passage_(obegraensad_panel::Canvas &canvas, int a, int b, uint8_t level, bool use_max = true) const;
  void draw_entrance_(obegraensad_panel::Canvas &canvas, uint8_t level, bool use_max = true) const;
  void draw_exit_(obegraensad_panel::Canvas &canvas, uint8_t level, bool use_max = true) const;

  Mode mode_{Mode::WIDE_5X5};
  bool flood_all_{false};
  Phase phase_{Phase::CARVE};

  // Maze topology: bit 0=N, 1=E, 2=S, 3=W open passages per cell.
  uint8_t edges_[MAX_CELLS]{};
  uint64_t carved_{0};   // cells carved so far
  uint64_t visited_{0};  // FLOOD: cells reached by wave
  uint64_t front_{0};    // FLOOD: current wave frontier

  // Carve state.
  uint8_t stack_[MAX_CELLS]{};
  uint8_t sp_{0};
  int8_t prev_head_{-1};
  int8_t curr_head_{0};
  bool backtracking_{false};
  int8_t opened_a_{-1};
  int8_t opened_b_{-1};
  uint32_t opened_ms_{0};
  uint32_t cell_touch_ms_[MAX_CELLS]{};  // last time digger touched cell (for comet tail)

  // Flood & trace state.
  uint8_t parent_[MAX_CELLS]{};
  uint32_t flood_ms_[MAX_CELLS]{};  // when BFS wave reached cell (0 = unreached, 1-based offset)
  uint8_t path_[MAX_CELLS]{};       // shortest path from START to GOAL
  uint8_t path_len_{0};
  uint8_t trace_idx_{0};

  // Timing (virtual animation clock, freezes when hidden).
  uint32_t anim_ms_{0};
  uint32_t phase_ms_{0};
  uint32_t step_ms_{0};
  uint32_t step_dur_{120};
  uint32_t last_render_{0};
  bool has_rendered_{false};
};

}  // namespace maze
}  // namespace esphome
