#pragma once
// Simulator stub: a clock that starts at the time given with --time and runs
// with the simulator's virtual millis().
#include <cstdint>
#include "esphome/core/hal.h"

namespace esphome {

struct ESPTime {
  uint8_t second;
  uint8_t minute;
  uint8_t hour;
  bool valid;
  bool is_valid() const { return this->valid; }
};

namespace time {

class RealTimeClock {
 public:
  // Seconds since midnight at millis() == 0; negative = no valid time yet.
  void set_start(int32_t seconds) { this->start_ = seconds; }
  ESPTime now() const {
    if (this->start_ < 0)
      return ESPTime{0, 0, 0, false};
    uint32_t s = (uint32_t) this->start_ + millis() / 1000;
    s %= 86400;
    return ESPTime{(uint8_t) (s % 60), (uint8_t) (s / 60 % 60), (uint8_t) (s / 3600), true};
  }

 protected:
  int32_t start_{-1};
};

}  // namespace time
}  // namespace esphome
