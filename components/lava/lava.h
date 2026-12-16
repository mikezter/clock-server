#pragma once

#include <cstdint>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/core/component.h"

namespace esphome {
namespace lava {

// Organic morphing metaball ("lava") animation for the 16x16 panel (image 17).
//
// Four soft metaballs drift along incommensurate Lissajous paths with slowly
// breathing radii and a subtle travelling wave warp. A soft-threshold curve
// gives each blob a bright solid core, feathered 1-2 px greyscale edges, and
// dimmed glowing "necks" where blobs merge and pinch apart.
//
// Timed by millis(), so motion is smooth at any frame rate with no polling
// state to pause while hidden.
class Lava : public Component {
 public:
  void dump_config() override;

  // Draw the current metaball field into the panel's canvas.
  void render(obegraensad_panel::Canvas &canvas);
};

}  // namespace lava
}  // namespace esphome
