#include "obegraensad_panel.h"

#ifdef USE_ESP8266
#include <Arduino.h>
#endif

#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include "panel_map.h"

namespace esphome {
namespace obegraensad_panel {

static const char *const TAG = "obegraensad_panel";

static int quarter_turns(display::DisplayRotation rotation) {
  switch (rotation) {
    case display::DISPLAY_ROTATION_90_DEGREES:
      return 1;
    case display::DISPLAY_ROTATION_180_DEGREES:
      return 2;
    case display::DISPLAY_ROTATION_270_DEGREES:
      return 3;
    default:
      return 0;
  }
}

void ObegraensadPanel::setup_hspi_() {
#ifdef USE_ESP8266
  // Mux ONLY GPIO14 (HSPI SCLK) and GPIO13 (HSPI MOSI) to the HSPI peripheral.
  // GPIO12 (D6, HSPI MISO) is intentionally left as a normal GPIO so latch_pin_
  // keeps working without moving to boot-strapping pin D8 (GPIO15).
  pinMode(14, SPECIAL);
  pinMode(13, SPECIAL);

  // Configure control registers before SPI1CLK, matching Arduino SPI.cpp order.
  SPI1C = SPICWBO;             // LSB first within each byte
  SPI1C1 = 0;
  SPI1P &= ~(1u << 29);        // CPOL = 0 (idle clock LOW, SPI Mode 0)
  SPI1U = SPIUMOSI | SPIUDUPLEX | SPIUSSE;  // CPHA = 0, little-endian bytes
  SPI1U1 = (255u << SPILMOSI) | (255u << SPILMISO);  // 256 bits in one FIFO burst

  // Exact 50%-duty-cycle divider from 80 MHz peripheral clock:
  //   f = ESP8266_CLOCK / ((pre + 1) * (n + 1)), with l = n, h = (n + 1)/2 - 1.
  // For total divisor <= 64 (e.g. 2, 4, 5, 8 MHz) use pre = 0 and exact n;
  // for lower frequencies (e.g. 1 MHz, 500 kHz) use n = 3 (/4) + pre.
  uint32_t total = ESP8266_CLOCK / this->spi_frequency_;
  uint32_t pre = 0;
  uint32_t n = 3;
  if (total >= 4u && total <= 64u) {
    n = total - 1u;
  } else {
    uint32_t qdiv = total / 4u;
    pre = (qdiv > 0u) ? (qdiv - 1u) : 0u;
    if (pre > SPICLKDIVPRE)
      pre = SPICLKDIVPRE;
    n = 3u;
  }
  uint32_t h = ((n + 1u) / 2u) - 1u;

  GPMUX &= ~(1u << 9);  // Use divided 80 MHz clock, not sysclk
  SPI1CLK = (pre << SPICLKDIVPRE_S) | (n << SPICLKCN_S) | (h << SPICLKCH_S) | (n << SPICLKCL_S);
#endif
}

void ObegraensadPanel::setup() {
  this->latch_pin_->setup();
  this->latch_ = this->latch_pin_->to_isr();
  this->latch_.digital_write(false);
  if (this->use_spi_) {
    this->setup_hspi_();
  } else {
    this->clock_pin_->setup();
    this->data_pin_->setup();
    this->clock_ = this->clock_pin_->to_isr();
    this->data_ = this->data_pin_->to_isr();
    this->clock_.digital_write(false);
  }
  build_perm(quarter_turns(this->panel_rotation_), this->bitmap_perm_);
}

void ObegraensadPanel::dump_config() {
  LOG_DISPLAY("", "Obegraensad Panel", this);
  ESP_LOGCONFIG(TAG, "  Panel rotation: %d°", quarter_turns(this->panel_rotation_) * 90);
  ESP_LOGCONFIG(TAG, "  Transitions: %s", YESNO(this->transitions_));
  ESP_LOGCONFIG(TAG, "  Brightness output: %s", YESNO(this->brightness_output_ != nullptr));
  if (this->use_spi_) {
    ESP_LOGCONFIG(TAG, "  Transfer: HSPI (%u Hz)", this->spi_frequency_);
  } else {
    ESP_LOGCONFIG(TAG, "  Transfer: bit-bang");
  }
  ESP_LOGCONFIG(TAG, "  Log timing: %s", YESNO(this->log_timing_));
  if (this->pwm_sync_pin_ >= 0) {
    ESP_LOGCONFIG(TAG, "  PWM sync pin: GPIO%d", this->pwm_sync_pin_);
  }
  LOG_PIN("  Latch Pin: ", this->latch_pin_);
  LOG_PIN("  Clock Pin: ", this->clock_pin_);
  LOG_PIN("  Data Pin: ", this->data_pin_);
  LOG_UPDATE_INTERVAL(this);
}

void ObegraensadPanel::set_scene(uint32_t key, uint8_t transition) {
  if (!this->has_scene_) {
    this->has_scene_ = true;
    this->scene_ = key;
    return;
  }
  if (key == this->scene_)
    return;
  this->scene_ = key;
  if (this->transitions_)
    this->transition_.start_coded(this->shown_, millis(), random_uint32(), transition);
}

void ObegraensadPanel::set_brightness(float level) {
  this->brightness_ = level < 0.0f ? 0.0f : (level > 1.0f ? 1.0f : level);
  this->apply_brightness_();
}

void ObegraensadPanel::apply_brightness_() {
  if (this->brightness_output_ == nullptr)
    return;
  const float level = this->brightness_ * this->dip_;
  if (level == this->written_brightness_)
    return;
  this->written_brightness_ = level;
  this->brightness_output_->set_level(level);
}

void ObegraensadPanel::update() {
  this->do_update_();  // clears screen_, runs the lambda (which may call set_scene)
  if (this->transition_.active()) {
    this->dip_ = this->transition_.apply(this->screen_, millis());
    this->apply_brightness_();
  } else if (this->dip_ != 1.0f) {
    this->dip_ = 1.0f;
    this->apply_brightness_();
  }
  this->shown_ = this->screen_;
  // One bit plane today; with BCM each plane would be shifted out with its weight.
  rows_to_frame(this->bitmap_perm_, this->screen_.plane[0], this->frame_);
  this->write_frame_();
}

void ObegraensadPanel::fill(Color color) {
  if (color.is_on()) {
    memset(this->screen_.plane, 0xFF, sizeof(this->screen_.plane));
  } else {
    this->screen_.clear();
  }
}

// The base class' rotation is 0, so (x, y) is the logical pixel.
void HOT ObegraensadPanel::draw_absolute_pixel_internal(int x, int y, Color color) {
  this->screen_.set(x, y, color.is_on() ? Canvas::FULL : 0);
}

void HOT ObegraensadPanel::write_frame_bitbang_() {
  for (uint16_t word : this->frame_) {
    for (int bit = 0; bit < 16; bit++) {
      this->data_.digital_write(word & 0x01);
      word >>= 1;
      this->clock_.digital_write(true);
      delayMicroseconds(1);
      this->clock_.digital_write(false);
    }
  }
  this->latch_.digital_write(true);
  delayMicroseconds(1);
  this->latch_.digital_write(false);
}

void HOT ObegraensadPanel::write_frame_hspi_() {
#ifdef USE_ESP8266
  while (SPI1CMD & SPIBUSY) {
  }
  uint32_t words[8];
  pack_frame_words(this->frame_, words);
  volatile uint32_t *fifo = &SPI1W0;
  for (int i = 0; i < 8; i++)
    fifo[i] = words[i];
  __sync_synchronize();
  SPI1CMD |= SPIBUSY;
  while (SPI1CMD & SPIBUSY) {
  }
  this->latch_.digital_write(true);
  delayMicroseconds(1);
  this->latch_.digital_write(false);
#else
  this->write_frame_bitbang_();
#endif
}

void HOT ObegraensadPanel::wait_pwm_quiet_() {
#ifdef USE_ESP8266
  if (this->pwm_sync_pin_ < 0)
    return;
  // Only sync while PWM is actively switching (strictly between 0% and 100%).
  if (this->written_brightness_ <= 0.0f || this->written_brightness_ >= 1.0f)
    return;
  // EN is active-low (inverted: true): 0 = LEDs ON, 1 = LEDs OFF.
  // For <= 85% brightness, off-time >= 500 us -> shift right after 0->1 (LEDs OFF).
  // For >  85% brightness, on-time  >= 2800 us -> shift right after 1->0 (LEDs ON).
  const uint32_t mask = 1u << static_cast<uint8_t>(this->pwm_sync_pin_);
  const uint32_t target = (this->written_brightness_ <= 0.85f) ? mask : 0u;
  const uint32_t start = micros();
  while ((GPI & mask) == target) {
    if (micros() - start >= 4000u)
      return;
  }
  while ((GPI & mask) != target) {
    if (micros() - start >= 4000u)
      return;
  }
  // Let the LED current transient settle before clocking out the frame.
  delayMicroseconds(15);
#endif
}

void HOT ObegraensadPanel::write_frame_() {
#ifdef USE_ESP8266
  const bool blank_full = (this->pwm_sync_pin_ >= 0 && this->written_brightness_ >= 1.0f);
  const uint32_t sync_mask = (this->pwm_sync_pin_ >= 0) ? (1u << static_cast<uint8_t>(this->pwm_sync_pin_)) : 0u;
  if (blank_full) {
    // At 100% brightness esp8266_pwm stops the waveform and holds EN LOW continuously.
    // Briefly pull EN HIGH (~53 us / 0.16% of a 33 ms frame, invisible) so HSPI shifts
    // with 0 mA LED load and zero ground bounce, matching the quiet dimmed window.
    GPOS = sync_mask;
    delayMicroseconds(15);
  } else {
    this->wait_pwm_quiet_();
  }
  uint32_t t0 = this->log_timing_ ? ESP.getCycleCount() : 0;
#endif
  if (this->use_spi_) {
    this->write_frame_hspi_();
  } else {
    this->write_frame_bitbang_();
  }
#ifdef USE_ESP8266
  if (blank_full) {
    GPOC = sync_mask;
  }
  if (this->log_timing_) {
    uint32_t cycles = ESP.getCycleCount() - t0;
    if (this->timing_count_ == 0) {
      this->timing_start_ms_ = millis();
      this->timing_min_cycles_ = cycles;
      this->timing_max_cycles_ = cycles;
      this->timing_sum_cycles_ = cycles;
    } else {
      if (cycles < this->timing_min_cycles_)
        this->timing_min_cycles_ = cycles;
      if (cycles > this->timing_max_cycles_)
        this->timing_max_cycles_ = cycles;
      this->timing_sum_cycles_ += cycles;
    }
    this->timing_count_++;
    uint32_t now = millis();
    if (now - this->timing_start_ms_ >= 10000u) {
      uint32_t mhz = ESP.getCpuFreqMHz();
      uint32_t avg_cycles = static_cast<uint32_t>(this->timing_sum_cycles_ / this->timing_count_);
      uint32_t min_d = (this->timing_min_cycles_ * 10u) / mhz;
      uint32_t avg_d = (avg_cycles * 10u) / mhz;
      uint32_t max_d = (this->timing_max_cycles_ * 10u) / mhz;
      ESP_LOGI(TAG, "write_frame (%s): n=%u min=%u.%u avg=%u.%u max=%u.%u us",
               this->use_spi_ ? "hspi" : "bitbang", this->timing_count_,
               min_d / 10u, min_d % 10u, avg_d / 10u, avg_d % 10u, max_d / 10u, max_d % 10u);
      this->timing_count_ = 0;
    }
  }
#endif
}

}  // namespace obegraensad_panel
}  // namespace esphome
