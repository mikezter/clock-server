#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace maze {

// A maze builds itself and gets solved, over and over (image 14).
//
// 8x8 cells on the 15x15 pixels at the top left: cell (cx, cy) is pixel
// (2cx, 2cy), the pixel between two neighbouring cells is the passage, walls
// are dark. Lit are only corridors, so never more than 127 of 256 LEDs.
//
//   CARVE  recursive backtracker, one step per tick: the digging head
//          (blinking) runs into unvisited cells and backs up at dead ends
//   FLOOD  breadth-first search from the entrance (top left), one wave per
//          two ticks; corridors the wave has reached go dark, the exit
//          (bottom right) blinks until the wave gets there
//   TRACE  the shortest path lights up again, from the exit back to the
//          entrance, one cell per tick
//   SHOW   the solution stands for a moment
//   FADE   it dissolves pixel by pixel, then a new maze starts
//
// The game only plays while it is drawn; hidden, it pauses.
class Maze : public PollingComponent {
 public:
  void setup() override;
  void update() override;  // one step
  void dump_config() override;

  // Draw the current state into the panel's canvas; call every frame while shown.
  void render(obegraensad_panel::Canvas &canvas);

 protected:
  static constexpr int CELLS_X = 8;
  static constexpr int CELLS = CELLS_X * CELLS_X;
  static constexpr int START = 0;           // cell index cy * 8 + cx
  static constexpr int GOAL = CELLS - 1;
  static constexpr uint8_t NO_PARENT = 0xFF;
  static constexpr uint8_t SHOW_TICKS = 50;  // ~3 s
  static constexpr uint8_t FADE_TICKS = 20;
  static constexpr uint32_t PAUSE_AFTER_MS = 1000;
  static constexpr uint32_t BLINK_MS = 160;

  enum class Phase : uint8_t { CARVE, FLOOD, TRACE, SHOW, FADE };

  void new_maze_();
  void carve_step_();
  void flood_step_();
  void trace_step_();
  void light_(int x, int y, bool on);
  bool lit_px_(int x, int y) const { return (this->lit_[y] >> (15 - x)) & 1; }
  bool open_(int a, int b) const;  // passage between neighbouring cells a and b?
  static int cell_x_(int c) { return 2 * (c % CELLS_X); }
  static int cell_y_(int c) { return 2 * (c / CELLS_X); }

  uint16_t lit_[16]{};       // what is shown: canvas layout, MSB = leftmost
  uint16_t passages_[16]{};  // the maze itself (cells and open passages)
  uint64_t visited_{0};      // CARVE: carved cells; FLOOD: cells the wave reached
  uint64_t front_{0};        // FLOOD: the current wave
  uint8_t stack_[CELLS]{};   // CARVE: the backtracker's path
  uint8_t sp_{0};
  uint8_t parent_[CELLS]{};  // FLOOD: where the wave came from
  int8_t trace_{-1};         // TRACE: next cell to light
  Phase phase_{Phase::CARVE};
  uint8_t timer_{0};
  uint32_t last_render_{0};
};

}  // namespace maze
}  // namespace esphome
