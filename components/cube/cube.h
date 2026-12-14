#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace cube {

// A rotating wireframe cube, demoscene style (image 15).
//
// It turns about all three axes at rates with no common period, so it never
// quite repeats, and breathes slowly in size. Perspective projection, edges
// drawn with Bresenham lines. Edges of faces turned toward the viewer are
// drawn at full brightness; the hidden back edges at BACK_LEVEL: dark on
// today's 1-bit panel (a cube with hidden lines removed), a dimmed back side
// once the canvas has grey levels (BCM).
//
// Everything follows millis(), so the motion is smooth at any frame rate
// and there is nothing to pause while it is hidden.
class Cube : public Component {
 public:
  void dump_config() override;

  // Draw the cube for the current time into the panel's canvas.
  void render(obegraensad_panel::Canvas &canvas);

 protected:
  static constexpr float VIEW_DISTANCE = 10.0f;  // eye at z = -10, panel units
  // Half the edge length, breathing between the two; up to 3.4 fits the
  // panel at any angle with this perspective.
  static constexpr float HALF_EDGE_MIN = 3.0f;
  static constexpr float HALF_EDGE_MAX = 3.4f;
  static constexpr uint8_t BACK_LEVEL = 96;
};

}  // namespace cube
}  // namespace esphome
