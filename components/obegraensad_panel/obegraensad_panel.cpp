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

// BCM timing constants (LSB ON-time is configured per preset via set_bcm_lsb_us()).
static constexpr uint32_t BCM_SETTLE_US = 22u;        // 0 mA settle after EN goes HIGH (>= 21 us needed for rail)
static constexpr uint32_t BCM_SHIFT_US = 33u;         // 8 MHz HSPI (32 us wire + 1 us margin; SPIBUSY polled before latch)
static constexpr uint32_t BCM_MIN_TIMER_ON_US = 10u;  // >= 50 Timer1 ticks (timer-armed path)
static constexpr uint32_t BCM_MIN_ON_US = 2u;         // >= 2 us (inline cycle-counted LSB roll-up)
static constexpr uint32_t BCM_IDLE_US = 1000u;        // idle poll while panel is off
static constexpr uint32_t BCM_TICKS_PER_US = 5u;      // TIM_DIV16 = 80 MHz / 16 = 5 MHz (APB clock stays 80 MHz at 160 MHz CPU)
static constexpr float BCM_MIN_GLOBAL_DUTY = 0.03f;   // ~3% night-mode floor across all presets

#ifdef USE_ESP8266
static ObegraensadPanel *g_bcm_instance = nullptr;
#endif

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

void ObegraensadPanel::setup_bcm_() {
#ifdef USE_ESP8266
  uint32_t mhz = ESP.getCpuFreqMHz();
  this->cpu_mhz_ = mhz > 0u ? mhz : 80u;
  this->latch_mask_ = 1u << static_cast<uint8_t>(this->latch_pin_->get_pin());
  this->oe_mask_ = 1u << static_cast<uint8_t>(this->oe_pin_);
  pinMode(this->oe_pin_, OUTPUT);
  GPOS = this->oe_mask_;  // active-low EN HIGH -> LEDs OFF until first frame

  this->bcm_buf_[0] = {};
  this->bcm_buf_[1] = {};
  this->bcm_front_ = 0;
  this->bcm_swap_pending_ = false;
  if (this->split_msb_ && Canvas::PLANES >= 2) {
    // Interleaved Split-MSB / MIBAM schedule: [p0/2, p1, p0/2, p2, ..., pN-1].
    // Keeps the two MSB halves separated by p1 (1/4 cycle) and p2..pN-1 (~1/4 cycle),
    // turning midpoint (511 <-> 512) into a symmetric 2x-frequency square wave.
    this->bcm_slot_count_ = static_cast<uint8_t>(Canvas::PLANES + 1);
    this->bcm_slot_plane_[0] = 0;
    this->bcm_slot_plane_[1] = 1;
    this->bcm_slot_plane_[2] = 0;
    for (int p = 2; p < Canvas::PLANES; p++)
      this->bcm_slot_plane_[p + 1] = static_cast<uint8_t>(p);
  } else {
    this->bcm_slot_count_ = static_cast<uint8_t>(Canvas::PLANES);
    for (int p = 0; p < Canvas::PLANES; p++)
      this->bcm_slot_plane_[p] = static_cast<uint8_t>(p);
  }
  this->bcm_slot_ = static_cast<uint8_t>(this->bcm_slot_count_ - 1u);
  this->bcm_state_ = BcmState::BLANK_SETTLE;
  this->written_brightness_ = -1.0f;
  this->apply_brightness_();

  g_bcm_instance = this;
  timer1_disable();
  ETS_FRC_TIMER1_INTR_ATTACH(NULL, NULL);
  ETS_FRC_TIMER1_NMI_INTR_ATTACH(ObegraensadPanel::bcm_isr_trampoline_);
  timer1_enable(TIM_DIV16, TIM_EDGE, TIM_SINGLE);
  this->bcm_running_ = true;
  timer1_write(BCM_SETTLE_US * BCM_TICKS_PER_US);
#endif
}

void ObegraensadPanel::stop_bcm() {
#ifdef USE_ESP8266
  if (!this->bcm_running_)
    return;
  ETS_FRC_TIMER1_NMI_INTR_ATTACH(NULL);
  timer1_disable();
  timer1_isr_init();
  GPOS = this->oe_mask_;  // LEDs OFF
  this->bcm_running_ = false;
  g_bcm_instance = nullptr;
#endif
}

void ObegraensadPanel::on_shutdown() { this->stop_bcm(); }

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
  if (this->use_spi_) {
    build_hspi_perm(quarter_turns(this->panel_rotation_), this->bitmap_perm_);
  } else {
    build_perm(quarter_turns(this->panel_rotation_), this->bitmap_perm_);
  }
  if (this->use_bcm_) {
    this->setup_bcm_();
  }
}

void ObegraensadPanel::dump_config() {
  LOG_DISPLAY("", "Obegraensad Panel", this);
  ESP_LOGCONFIG(TAG, "  Panel rotation: %d°", quarter_turns(this->panel_rotation_) * 90);
  ESP_LOGCONFIG(TAG, "  Transitions: %s", YESNO(this->transitions_));
  if (this->use_bcm_) {
    const bool split = this->split_msb_ && Canvas::PLANES >= 2;
    const uint32_t slots = static_cast<uint32_t>(Canvas::PLANES + (split ? 1 : 0));
    const uint32_t period_us =
        ((1u << Canvas::PLANES) - 1u) * this->bcm_lsb_us_ + slots * (BCM_SETTLE_US + BCM_SHIFT_US);
    const uint32_t hz = period_us > 0 ? (1000000u + period_us / 2u) / period_us : 0u;
    ESP_LOGCONFIG(TAG, "  BCM: %d-bit (%d levels, OE=GPIO%d, LSB=%u us, ~%u Hz, curve=%s, split_msb=%s, CPU=%u MHz)",
                  Canvas::PLANES, 1 << Canvas::PLANES, this->oe_pin_, this->bcm_lsb_us_, hz,
                  tone_curve_name(Canvas::CURVE), YESNO(split), this->cpu_mhz_);
  } else {
    ESP_LOGCONFIG(TAG, "  Brightness output: %s", YESNO(this->brightness_output_ != nullptr));
  }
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
  const float level = this->brightness_ * this->dip_;
  if (level == this->written_brightness_)
    return;
  this->written_brightness_ = level;

  if (this->use_bcm_) {
#ifdef USE_ESP8266
    if (level <= 0.0f) {
      this->bcm_off_ = true;
      return;
    }
    // Natural quadratic gamma curve down to BCM_MIN_GLOBAL_DUTY (~3%).
    // Planes with 2..9 us ON-time run inline via cycle counter inside
    // LATCH_AND_SHOW (exact timing, saving 1 NMI); planes below BCM_MIN_ON_US
    // (2 us) are gracefully skipped (on_us = 0) and their slot time is folded
    // into plane 0's blank settle so BCM refresh stays constant (~200 Hz) while
    // all active MSB planes keep exact binary ratios.
    const uint32_t msb_slot = this->bcm_lsb_us_ << (Canvas::PLANES - 1);
    const float msb_min_duty = static_cast<float>(BCM_MIN_ON_US) / static_cast<float>(msb_slot);
    const float min_duty = msb_min_duty > BCM_MIN_GLOBAL_DUTY ? msb_min_duty : BCM_MIN_GLOBAL_DUTY;
    const float duty = min_duty + (1.0f - min_duty) * (level * level);

    auto calc_settle = [](uint32_t slot_w, uint32_t on_w) -> uint32_t {
      const uint32_t off = slot_w > on_w ? (slot_w - on_w) : 0u;
      return off > (BCM_SETTLE_US + BCM_SHIFT_US) ? (off - BCM_SHIFT_US) : BCM_SETTLE_US;
    };

    uint16_t plane_on[Canvas::PLANES]{};
    uint16_t plane_settle[Canvas::PLANES]{};
    uint16_t active_mask = 0u;
    uint32_t dropped_us = 0u;
    for (int p = 0; p < Canvas::PLANES; p++) {
      const uint32_t slot = this->bcm_lsb_us_ << (Canvas::PLANES - 1 - p);
      uint32_t on = static_cast<uint32_t>(duty * static_cast<float>(slot) + 0.5f);
      if (p == 0 && on < BCM_MIN_ON_US)
        on = BCM_MIN_ON_US;
      if (on < BCM_MIN_ON_US) {
        dropped_us += slot;
        continue;
      }
      if (on > slot)
        on = slot;
      plane_on[p] = static_cast<uint16_t>(on);
      plane_settle[p] = static_cast<uint16_t>(calc_settle(slot, on));
      active_mask |= static_cast<uint16_t>(1u << p);
    }

    uint16_t slot_on[BCM_MAX_SLOTS]{};
    uint16_t slot_settle[BCM_MAX_SLOTS]{};
    if (this->split_msb_ && Canvas::PLANES >= 2) {
      const uint32_t on0 = plane_on[0];
      const uint32_t on0_a = on0 >> 1;
      const uint32_t on0_b = on0 - on0_a;
      const uint32_t slot0_half = msb_slot >> 1;
      if (on0_a >= BCM_MIN_ON_US) {
        const uint32_t drop_a = dropped_us >> 1;
        const uint32_t drop_b = dropped_us - drop_a;
        const uint32_t sa = calc_settle(slot0_half, on0_a) + drop_a;
        const uint32_t sb = calc_settle(slot0_half, on0_b) + drop_b;
        slot_on[0] = static_cast<uint16_t>(on0_a);
        slot_settle[0] = static_cast<uint16_t>(sa > 65535u ? 65535u : sa);
        slot_on[2] = static_cast<uint16_t>(on0_b);
        slot_settle[2] = static_cast<uint16_t>(sb > 65535u ? 65535u : sb);
      } else {
        // Fallback if a custom ultra-dim config has total MSB < 4 us.
        const uint32_t sa = static_cast<uint32_t>(plane_settle[0]) + dropped_us;
        slot_on[0] = static_cast<uint16_t>(on0);
        slot_settle[0] = static_cast<uint16_t>(sa > 65535u ? 65535u : sa);
        slot_on[2] = 0u;
        slot_settle[2] = 0u;
      }
      slot_on[1] = plane_on[1];
      slot_settle[1] = plane_settle[1];
      for (int p = 2; p < Canvas::PLANES; p++) {
        slot_on[p + 1] = plane_on[p];
        slot_settle[p + 1] = plane_settle[p];
      }
    } else {
      const uint32_t s0 = static_cast<uint32_t>(plane_settle[0]) + dropped_us;
      slot_on[0] = plane_on[0];
      slot_settle[0] = static_cast<uint16_t>(s0 > 65535u ? 65535u : s0);
      for (int p = 1; p < Canvas::PLANES; p++) {
        slot_on[p] = plane_on[p];
        slot_settle[p] = plane_settle[p];
      }
    }

    noInterrupts();
    for (int s = 0; s < this->bcm_slot_count_; s++) {
      this->bcm_slot_on_us_[s] = slot_on[s];
      this->bcm_slot_settle_us_[s] = slot_settle[s];
    }
    this->bcm_active_mask_ = active_mask;
    this->bcm_off_ = false;
    interrupts();
#endif
    return;
  }

  if (this->brightness_output_ == nullptr)
    return;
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

  if (this->use_bcm_) {
    // Stage active bit planes directly into the HSPI back buffer. Clearing
    // swap_pending before reading bcm_front_ guarantees the Timer1 NMI ISR
    // cannot flip buffers mid-update (even though NMI is not masked by
    // noInterrupts()).
    this->bcm_swap_pending_ = false;
    __sync_synchronize();
    const uint8_t back = this->bcm_front_ ^ 1u;
    const uint16_t active = this->bcm_active_mask_;
    for (int p = 0; p < Canvas::PLANES; p++) {
      uint32_t *dst = this->bcm_buf_[back].words[p];
      if ((active & static_cast<uint16_t>(1u << p)) == 0u) {
        memset(dst, 0, sizeof(this->bcm_buf_[back].words[p]));
        continue;
      }
      if (p > 0 && (active & 1u) != 0u &&
          memcmp(this->screen_.plane[p], this->screen_.plane[0], sizeof(this->screen_.plane[0])) == 0) {
        memcpy(dst, this->bcm_buf_[back].words[0], sizeof(this->bcm_buf_[back].words[0]));
        continue;
      }
      rows_to_hspi_words(this->bitmap_perm_, this->screen_.plane[p], dst);
    }
    __sync_synchronize();
    this->bcm_swap_pending_ = true;
    return;
  }

  if (!this->use_spi_) {
    rows_to_frame(this->bitmap_perm_, this->screen_.plane[0], this->frame_);
  }
  this->write_frame_();
}

void IRAM_ATTR ObegraensadPanel::bcm_isr_trampoline_() {
#ifdef USE_ESP8266
  if (g_bcm_instance != nullptr)
    g_bcm_instance->bcm_isr_();
#endif
}

void ObegraensadPanel::bcm_advance_slot_() {
#ifdef USE_ESP8266
  uint8_t next = this->bcm_slot_;
  const uint8_t count = this->bcm_slot_count_;
  do {
    next++;
    if (next >= count) {
      next = 0;
      if (this->bcm_swap_pending_) {
        this->bcm_front_ ^= 1u;
        this->bcm_swap_pending_ = false;
      }
    }
  } while (next != 0 && this->bcm_slot_on_us_[next] == 0);
  this->bcm_slot_ = next;
  if (this->bcm_off_) {
    this->bcm_state_ = BcmState::BLANK_SETTLE;
    T1L = BCM_IDLE_US * BCM_TICKS_PER_US;
    return;
  }
  this->bcm_state_ = BcmState::SHIFT_START;
  T1L = static_cast<uint32_t>(this->bcm_slot_settle_us_[next]) * BCM_TICKS_PER_US;
#endif
}

void IRAM_ATTR ObegraensadPanel::bcm_isr_() {
#ifdef USE_ESP8266
  switch (this->bcm_state_) {
    case BcmState::BLANK_SETTLE: {
      // End of previous slot's ON window: blank LEDs immediately (0 mA rail).
      GPOS = this->oe_mask_;
      this->bcm_advance_slot_();
      return;
    }

    case BcmState::SHIFT_START: {
      if (this->bcm_off_) {
        this->bcm_state_ = BcmState::BLANK_SETTLE;
        T1L = BCM_IDLE_US * BCM_TICKS_PER_US;
        return;
      }
      while (SPI1CMD & SPIBUSY) {
      }
      const uint8_t plane = this->bcm_slot_plane_[this->bcm_slot_];
      const uint32_t *w = this->bcm_buf_[this->bcm_front_].words[plane];
      volatile uint32_t *fifo = &SPI1W0;
      for (int i = 0; i < 8; i++)
        fifo[i] = w[i];
      __sync_synchronize();
      SPI1CMD |= SPIBUSY;
      this->bcm_state_ = BcmState::LATCH_AND_SHOW;
      T1L = BCM_SHIFT_US * BCM_TICKS_PER_US;
      return;
    }

    case BcmState::LATCH_AND_SHOW: {
      while (SPI1CMD & SPIBUSY) {
      }
      GPOS = this->latch_mask_;
      uint32_t t0 = ESP.getCycleCount();
      const uint32_t latch_cycles = this->cpu_mhz_;
      while ((ESP.getCycleCount() - t0) < latch_cycles) {
      }
      GPOC = this->latch_mask_;

      const uint16_t on_us = this->bcm_slot_on_us_[this->bcm_slot_];
      if (!this->bcm_off_ && on_us >= BCM_MIN_TIMER_ON_US) {
        this->bcm_state_ = BcmState::BLANK_SETTLE;
        GPOC = this->oe_mask_;  // LEDs ON
        T1L = static_cast<uint32_t>(on_us) * BCM_TICKS_PER_US;
        return;
      }
      if (!this->bcm_off_ && on_us > 0u) {
        // Sub-10 us inline cycle-counted LSB roll-up (Batsocks trick):
        // exact ON-time without Timer1 NMI latency jitter, saving 1 NMI.
        const uint32_t on_cycles = static_cast<uint32_t>(on_us) * this->cpu_mhz_;
        uint32_t t_on = ESP.getCycleCount();
        GPOC = this->oe_mask_;  // LEDs ON
        while ((ESP.getCycleCount() - t_on) < on_cycles) {
        }
        GPOS = this->oe_mask_;  // LEDs OFF (0 mA rail)
        this->bcm_advance_slot_();
        return;
      }
      this->bcm_state_ = BcmState::BLANK_SETTLE;
      GPOS = this->oe_mask_;
      T1L = BCM_IDLE_US * BCM_TICKS_PER_US;
      return;
    }
  }
#endif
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
  rows_to_hspi_words(this->bitmap_perm_, this->screen_.plane[0], words);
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
