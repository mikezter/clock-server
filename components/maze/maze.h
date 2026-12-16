#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace maze {

// A maze builds itself and gets solved, over and over (image 14).
//
// All modes use the same lit-wall visual language: dim walls (BASE_LEVEL) frame
// black corridors where bright BCM carving, flooding, and solution tracing happen.
//
// Modes:
//   WIDE_5X5   5x5 cells, 2x2 corridors, 1 px walls + 4-sided outer frame (16x16)
//   DENSE_7X7  7x7 cells, 1 px corridors, 1 px walls + 4-sided outer frame;
//              wide_7x7 expands one row & col to 2 px (centered or random) to fill 16x16,
//              or none for 15x15
//   DENSE_8X8  8x8 cells, 1 px corridors, 1 px walls with Top + Right outer walls
//              (left/bottom use the panel bezel), exact 16x16, entrance (0,0) -> exit (15,15)
//
// Phases (timed smoothly via millis() at 60 fps with 7-bit BCM grey levels):
//   CARVE      recursive backtracker with glowing head, comet tail, and visible backtrack
//   HOLD_MAZE  brief pause with softly breathing Start and Goal markers
//   FLOOD      BFS light-wave expanding from Start (stops at exit or explores all if flood_all)
//   FOUND      Goal blooms while flooded corridors recede to the base maze
//   TRACE      shortest path illuminates from Start to Goal over the visible maze
//   SHOW       solution holds with a gentle traveling shimmer from Start to Goal
//   FADE       smooth BCM fade-out to black, brief beat, then a new maze starts
//
// Pauses cleanly when not rendered for PAUSE_AFTER_MS and resumes where it left off.
class Maze : public PollingComponent {
 public:
  enum class Mode : uint8_t { WIDE_5X5, DENSE_7X7, DENSE_8X8 };
  enum class Wide7x7 : uint8_t { NONE, CENTERED, RANDOM };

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

  void set_wide_7x7(Wide7x7 wide) {
    if (this->wide_7x7_ != wide) {
      this->wide_7x7_ = wide;
      if (this->has_rendered_ && this->mode_ == Mode::DENSE_7X7)
        this->new_maze_();
    }
  }
  Wide7x7 wide_7x7() const { return this->wide_7x7_; }

  void set_flood_all(bool flood_all) { this->flood_all_ = flood_all; }
  bool flood_all() const { return this->flood_all_; }

  // Draw the current state into the panel's canvas; call every frame while shown.
  void render(obegraensad_panel::Canvas &canvas);

 protected:
  static constexpr int MAX_N = 8;
  static constexpr int MAX_CELLS = MAX_N * MAX_N;
  static constexpr uint8_t NO_PARENT = 0xFF;
  static constexpr uint32_t PAUSE_AFTER_MS = 1000;

  // Linear BCM levels (0..255). Floor 24 uses bit 4 (plane 3) so dim walls
  // survive low global brightness when LSB planes drop out.
  static constexpr uint8_t BASE_LEVEL = 24;
  static constexpr uint8_t VISITED_LEVEL = 44;
  static constexpr uint8_t PATH_LEVEL = 195;

  enum class Phase : uint8_t { CARVE, HOLD_MAZE, FLOOD, FOUND, TRACE, SHOW, FADE };

  static uint8_t perc_to_bcm_(uint32_t perc);
  static uint8_t pulse_wave_(uint32_t t_ms, uint32_t period_ms);

  int grid_n_() const {
    if (this->mode_ == Mode::WIDE_5X5)
      return 5;
    return this->mode_ == Mode::DENSE_7X7 ? 7 : 8;
  }
  int num_cells_() const { return this->grid_n_() * this->grid_n_(); }
  int neighbour_(int c, int d) const;

  // Cell bounding box in canvas pixel coordinates.
  int cell_x0_(int cx) const;
  int cell_y0_(int cy) const;
  int cell_w_(int cx) const;
  int cell_h_(int cy) const;

  void new_maze_();
  void advance_(uint32_t now);
  void carve_step_(uint32_t now);
  void flood_step_(uint32_t now);
  void trace_step_(uint32_t now);

  void draw_rect_(obegraensad_panel::Canvas &canvas, int x0, int y0, int w, int h, uint8_t level, bool use_max) const;
  void draw_cell_(obegraensad_panel::Canvas &canvas, int c, uint8_t level, bool use_max = true) const;
  void draw_passage_(obegraensad_panel::Canvas &canvas, int a, int b, uint8_t level, bool use_max = true) const;
  void draw_entrance_(obegraensad_panel::Canvas &canvas, uint8_t level, bool use_max = true) const;
  void draw_exit_(obegraensad_panel::Canvas &canvas, uint8_t level, bool use_max = true) const;

  Mode mode_{Mode::DENSE_8X8};
  Wide7x7 wide_7x7_{Wide7x7::RANDOM};
  bool flood_all_{true};
  Phase phase_{Phase::CARVE};

  // Active widened column/row for DENSE_7X7 (-1 = none).
  int8_t wide_x_{-1};
  int8_t wide_y_{-1};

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
