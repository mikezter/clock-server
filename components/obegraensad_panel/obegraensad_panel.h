#pragma once

#include <cstdint>

#include "esphome/components/display/display_buffer.h"
#include "esphome/components/output/float_output.h"
#include "esphome/core/hal.h"

#include "canvas.h"
#include "transition.h"

namespace esphome {
namespace obegraensad_panel {

// IKEA Obegränsad 16x16 LED panel: a chain of shift registers driven over
// three GPIOs (data + clock, then a latch pulse commits the frame).
//
// Everything is drawn into a logical canvas (screen_): unrotated, row y with
// MSB = leftmost pixel. The ESPHome rotation is kept out of the base class
// (its rotation stays 0, see set_rotation()) and applied only once per frame,
// together with the LED mapping, through a precomputed permutation when the
// canvas is turned into the shift-register frame. So font drawing,
// animations and Worker bitmaps all land in the same place, and scene
// transitions work on plain logical pictures.
//
// The panel also owns the brightness: the brightness number sets the base
// level, the panel writes it to the PWM output (the panel's output-enable
// pin), scaled during a DIP transition. Grey levels via BCM would also need
// to time that pin, so it belongs here.
class ObegraensadPanel : public display::DisplayBuffer {
 public:
  void set_latch_pin(InternalGPIOPin *pin) { this->latch_pin_ = pin; }
  void set_clock_pin(InternalGPIOPin *pin) { this->clock_pin_ = pin; }
  void set_data_pin(InternalGPIOPin *pin) { this->data_pin_ = pin; }
  void set_brightness_output(output::FloatOutput *output) { this->brightness_output_ = output; }
  void set_transitions(bool enabled) { this->transitions_ = enabled; }
  void set_use_spi(bool enabled) { this->use_spi_ = enabled; }
  void set_spi_frequency(uint32_t freq_hz) { this->spi_frequency_ = freq_hz; }
  void set_log_timing(bool enabled) { this->log_timing_ = enabled; }
  void set_pwm_sync_pin(int8_t gpio) { this->pwm_sync_pin_ = gpio; }
  void set_bcm(bool enabled) { this->use_bcm_ = enabled; }
  void set_oe_pin(int8_t gpio) { this->oe_pin_ = gpio; }
  void set_bcm_lsb_us(uint32_t lsb_us) { this->bcm_lsb_us_ = lsb_us; }
  void set_split_msb(bool enabled) { this->split_msb_ = enabled; }

  // Keep the rotation for the permutation; the base class stays at 0 degrees,
  // so draw_pixel_at() hands logical coordinates to the canvas.
  void set_rotation(display::DisplayRotation rotation) override { this->panel_rotation_ = rotation; }

  void setup() override;
  void update() override;
  void dump_config() override;
  void on_shutdown() override;
  float get_setup_priority() const override { return setup_priority::PROCESSOR; }

  // Stop the BCM Timer1 ISR and blank the panel (call before OTA flash writes).
  void stop_bcm();

  display::DisplayType get_display_type() override { return display::DisplayType::DISPLAY_TYPE_BINARY; }
  void fill(Color color) override;

  // The logical picture of the frame being drawn; the display lambda hands it
  // to the animations (render(Canvas &)).
  Canvas &canvas() { return this->screen_; }
  // A 1-bit bitmap (16 rows, MSB = leftmost pixel).
  void set_bitmap(const uint16_t *rows) { this->screen_.load_rows(rows); }
  // A grey bitmap (256 levels 0..255, row by row), e.g. the Worker's.
  void set_bitmap(const uint8_t *levels) { this->screen_.load_levels(levels); }
  // Name what this frame shows (e.g. the image id, 0 = clock). When it
  // differs from the previous frame's, a transition starts from the picture
  // that was on the panel. The first call only records it. `transition` is
  // the Worker's transition code (kind * 4 + direction, 0 = random).
  void set_scene(uint32_t key, uint8_t transition = 0);

  // Base brightness 0..1 from the brightness number (0 = off).
  void set_brightness(float level);

 protected:
  static constexpr int SIZE = Canvas::SIZE;

  int get_width_internal() override { return SIZE; }
  int get_height_internal() override { return SIZE; }
  void draw_absolute_pixel_internal(int x, int y, Color color) override;
  void setup_hspi_();
  void setup_bcm_();
  void wait_pwm_quiet_();
  void write_frame_();
  void write_frame_bitbang_();
  void write_frame_hspi_();
  void apply_brightness_();
  static void bcm_isr_trampoline_();
  void bcm_isr_();
  inline void bcm_advance_slot_() __attribute__((always_inline));

  static constexpr int BCM_MAX_SLOTS = Canvas::PLANES + 1;

  struct BcmBuffer {
    uint32_t words[Canvas::PLANES][8]{};
  };

  enum class BcmState : uint8_t {
    BLANK_SETTLE = 0,
    SHIFT_START = 1,
    LATCH_AND_SHOW = 2,
  };

  InternalGPIOPin *latch_pin_{nullptr};
  InternalGPIOPin *clock_pin_{nullptr};
  InternalGPIOPin *data_pin_{nullptr};
  // Direct register access for the shift-out loop (skips Arduino digitalWrite overhead).
  ISRInternalGPIOPin latch_;
  ISRInternalGPIOPin clock_;
  ISRInternalGPIOPin data_;

  bool use_spi_{false};
  uint32_t spi_frequency_{1000000};
  bool log_timing_{false};
  int8_t pwm_sync_pin_{-1};
  bool use_bcm_{false};
  bool split_msb_{true};
  int8_t oe_pin_{-1};
  uint32_t bcm_lsb_us_{36u};
  uint32_t cpu_mhz_{80u};
  uint32_t latch_mask_{0};
  uint32_t oe_mask_{0};
  uint32_t timing_start_ms_{0};
  uint32_t timing_count_{0};
  uint32_t timing_min_cycles_{0};
  uint32_t timing_max_cycles_{0};
  uint64_t timing_sum_cycles_{0};

  // BCM double-buffered pre-packed HSPI planes + Timer1 ISR slot schedule (all in DRAM).
  // With split_msb_ enabled (PLANES >= 2), plane 0 is interleaved as two halves:
  //   slot order: [p0/2, p1, p0/2, p2, ..., pN-1] (0 extra BcmBuffer RAM).
  BcmBuffer bcm_buf_[2]{};
  volatile uint8_t bcm_front_{0};
  volatile bool bcm_swap_pending_{false};
  uint8_t bcm_slot_count_{Canvas::PLANES};
  uint8_t bcm_slot_plane_[BCM_MAX_SLOTS]{};
  volatile uint8_t bcm_slot_{Canvas::PLANES - 1};
  volatile BcmState bcm_state_{BcmState::BLANK_SETTLE};
  volatile bool bcm_off_{true};
  volatile uint16_t bcm_slot_on_us_[BCM_MAX_SLOTS]{};
  volatile uint16_t bcm_slot_settle_us_[BCM_MAX_SLOTS]{};
  volatile uint16_t bcm_active_mask_{0};
  bool bcm_running_{false};

  display::DisplayRotation panel_rotation_{display::DISPLAY_ROTATION_0_DEGREES};

  Canvas screen_{};  // being drawn this frame
  Canvas shown_{};   // what the panel showed last frame (transition start)

  bool transitions_{true};
  bool has_scene_{false};
  uint32_t scene_{0};
  Transition transition_{};

  output::FloatOutput *brightness_output_{nullptr};
  float brightness_{1.0f};
  float dip_{1.0f};
  float written_brightness_{-1.0f};

  // LED with index i lives at frame_[i % 16], bit (i / 16).
  uint16_t frame_[SIZE]{};

  // For each LED index, the logical pixel (row * 16 + col) that drives it,
  // with the display rotation applied. Built once in setup().
  uint8_t bitmap_perm_[SIZE * SIZE]{};
};

}  // namespace obegraensad_panel
}  // namespace esphome
