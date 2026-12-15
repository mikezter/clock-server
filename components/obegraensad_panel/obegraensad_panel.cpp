#include "obegraensad_panel.h"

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

void ObegraensadPanel::setup() {
  this->latch_pin_->setup();
  this->clock_pin_->setup();
  this->data_pin_->setup();
  this->latch_ = this->latch_pin_->to_isr();
  this->clock_ = this->clock_pin_->to_isr();
  this->data_ = this->data_pin_->to_isr();
  this->latch_.digital_write(false);
  this->clock_.digital_write(false);
  build_perm(quarter_turns(this->panel_rotation_), this->bitmap_perm_);
}

void ObegraensadPanel::dump_config() {
  LOG_DISPLAY("", "Obegraensad Panel", this);
  ESP_LOGCONFIG(TAG, "  Panel rotation: %d°", quarter_turns(this->panel_rotation_) * 90);
  ESP_LOGCONFIG(TAG, "  Transitions: %s", YESNO(this->transitions_));
  ESP_LOGCONFIG(TAG, "  Brightness output: %s", YESNO(this->brightness_output_ != nullptr));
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

void HOT ObegraensadPanel::write_frame_() {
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

}  // namespace obegraensad_panel
}  // namespace esphome
