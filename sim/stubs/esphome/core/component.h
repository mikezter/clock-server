#pragma once
// Simulator stub of the ESPHome component base classes. The simulator calls
// setup() once, update() every update interval and the draw/render call of
// the shown animation once per frame, like the device's main loop does.
#include <cstdint>
#include "esphome/core/hal.h"

namespace esphome {

namespace setup_priority {
constexpr float BUS = 1000.0f;
constexpr float IO = 900.0f;
constexpr float HARDWARE = 800.0f;
constexpr float DATA = 600.0f;
constexpr float PROCESSOR = 400.0f;
constexpr float LATE = -100.0f;
}  // namespace setup_priority

class Component {
 public:
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual void dump_config() {}
  virtual float get_setup_priority() const { return setup_priority::DATA; }
};

class PollingComponent : public Component {
 public:
  PollingComponent() = default;
  explicit PollingComponent(uint32_t update_interval) : update_interval_(update_interval) {}
  virtual void update() = 0;
  void set_update_interval(uint32_t ms) { this->update_interval_ = ms; }
  uint32_t get_update_interval() const { return this->update_interval_; }
  void start_poller() {}
  void stop_poller() {}

 protected:
  uint32_t update_interval_{1000};
};

}  // namespace esphome
