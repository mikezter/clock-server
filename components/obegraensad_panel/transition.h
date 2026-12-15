#pragma once

#include <cstdint>

#include "canvas.h"

namespace esphome {
namespace obegraensad_panel {

// Scene transition: when the panel switches between clock, bitmaps and
// animations, the last shown picture hands over to the new one instead of
// cutting. The new scene keeps running underneath (an animation does not wait
// for the transition); apply() mixes the old picture into it each frame.
//
// Kinds, picked at random per change unless the Worker names one:
//   DISSOLVE  pixel by pixel in a random order
//   WIPE      a lit scan bar sweeps across, new picture behind it
//   FALL      the old picture drops out, the new one drops in after it
//   DIP       the brightness dips to dark and back, swap in the middle
// WIPE and FALL have a direction: where the new picture comes from
// (0 left, 1 top, 2 right, 3 bottom). At random, WIPE takes any direction
// and FALL always comes from the top.
// The Worker names a transition as one number, kind * 4 + direction
// (0 = random); start_coded() takes it.
// Everything works on whole rows and bit masks, the same for every bit plane,
// so it keeps working when the canvas gets more planes (BCM).
// Free of ESPHome dependencies: time and randomness are passed in, so the
// host simulator runs the very same code.
class Transition {
 public:
  enum class Kind : uint8_t { NONE, DISSOLVE, WIPE, FALL, DIP };

  // Start from `from` (what is on the panel now) at time `now` (ms).
  // `random` picks the kind and its variant.
  void start(const Canvas &from, uint32_t now, uint32_t random);
  // Start a given kind (simulator and tests); the direction as at random.
  void start(const Canvas &from, uint32_t now, uint32_t random, Kind kind);
  // Start a given kind from direction `dir` (0 left, 1 top, 2 right, 3 bottom).
  void start(const Canvas &from, uint32_t now, uint32_t random, Kind kind, uint8_t dir);
  // Start the Worker's transition code (kind * 4 + direction); 0 or an
  // unknown code picks at random.
  void start_coded(const Canvas &from, uint32_t now, uint32_t random, uint8_t code);
  bool active() const { return this->kind_ != Kind::NONE; }
  Kind kind() const { return this->kind_; }

  // `screen` holds the new scene's picture for this frame; it is replaced by
  // the mixed picture. Returns the brightness factor (1 = unchanged; < 1
  // only during DIP). Ends the transition when its time is up.
  float apply(Canvas &screen, uint32_t now);

  static uint32_t duration(Kind kind);

 protected:
  Canvas from_{};
  Kind kind_{Kind::NONE};
  uint8_t dir_{0};  // WIPE/FALL: where the new picture comes from
  uint32_t start_{0};
  uint32_t seed_{0};
};

}  // namespace obegraensad_panel
}  // namespace esphome
