#include "lava.h"

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace lava {

static const char *const TAG = "lava";

// Integer phase helpers (65536 = one full turn), matching cube.cpp to keep
// newlib's ~1 KB sinf/cosf range-reduction tables out of ESP8266 RAM.
static uint32_t phase(uint32_t t, uint32_t speed, uint32_t offset) {
  return (uint32_t) (((uint64_t) t * speed) >> 8) + offset;
}

static float sin_turn(uint32_t p) {
  float x = (float) (int16_t) (p & 0xFFFF) / 65536.0f;
  if (x > 0.25f) {
    x = 0.5f - x;
  } else if (x < -0.25f) {
    x = -0.5f - x;
  }
  const float a = x * 6.2831853f, a2 = a * a;
  return a * (1.0f - a2 / 6.0f * (1.0f - a2 / 20.0f * (1.0f - a2 / 42.0f)));
}

// 4 metaballs with incommensurate X/Y/radius speeds (65536*256 / period_ms).
// Periods span ~8 s .. ~23 s so the morphing pattern never visibly repeats.
struct BlobSpec {
  uint32_t sx, sy, sr;
  uint32_t ox, oy, orad;
  float ax, ay;      // orbit amplitude around centre (7.5, 7.5)
  float r2_base;     // base radius^2
  float r2_amp;      // breathing amplitude
};

static constexpr int NUM_BLOBS = 4;
static constexpr BlobSpec BLOBS[NUM_BLOBS] = {
    {1520, 1080, 1290, 0, 16384, 5000, 6.4f, 6.2f, 9.8f, 3.0f},
    {1190, 1730, 970, 21845, 8192, 31000, 6.2f, 6.6f, 8.8f, 2.6f},
    {860, 1390, 1610, 43690, 39000, 14000, 6.8f, 5.8f, 7.8f, 2.5f},
    {1890, 740, 1130, 12000, 51000, 47000, 5.8f, 6.8f, 7.2f, 2.3f},
};

static constexpr uint32_t WAVE_SPEED = 1410;
static constexpr float FIELD_SOFT_EPS = 1.25f;
static constexpr float FIELD_LOW = 0.76f;   // lush soft outer shoreline
static constexpr float FIELD_HIGH = 1.66f;  // main glowing blob body (226)
static constexpr float FIELD_CORE = 2.45f;  // white-hot coalescing core (255)
static constexpr float BODY_PEAK = 226.0f;

void Lava::dump_config() { ESP_LOGCONFIG(TAG, "Lava"); }

void Lava::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t t = millis();

  float bx[NUM_BLOBS], by[NUM_BLOBS], br2[NUM_BLOBS];
  for (int k = 0; k < NUM_BLOBS; k++) {
    const auto &b = BLOBS[k];
    bx[k] = 7.5f + b.ax * sin_turn(phase(t, b.sx, b.ox));
    by[k] = 7.5f + b.ay * sin_turn(phase(t, b.sy, b.oy));
    br2[k] = b.r2_base + b.r2_amp * sin_turn(phase(t, b.sr, b.orad));
  }

  const uint32_t wave_t = phase(t, WAVE_SPEED, 0);
  const float inv_span = 1.0f / (FIELD_HIGH - FIELD_LOW);
  const float inv_core = 1.0f / (FIELD_CORE - FIELD_HIGH);

  for (int y = 0; y < 16; y++) {
    const float fy = (float) y;
    for (int x = 0; x < 16; x++) {
      const float fx = (float) x;
      float field = 0.0f;
      for (int k = 0; k < NUM_BLOBS; k++) {
        const float dx = fx - bx[k];
        const float dy = fy - by[k];
        field += br2[k] / (dx * dx + dy * dy + FIELD_SOFT_EPS);
      }
      // Subtle slow diagonal wave keeps shorelines gently undulating.
      field += 0.09f * sin_turn(wave_t + (uint32_t) x * 2400u + (uint32_t) y * 1800u);

      if (field <= FIELD_LOW)
        continue;
      if (field >= FIELD_CORE) {
        canvas.set(x, y, obegraensad_panel::Canvas::FULL);
      } else if (field >= FIELD_HIGH) {
        // Molten highlight: merging metaball bridges glow white-hot (226 -> 255).
        const float c = (field - FIELD_HIGH) * inv_core;
        const float sc = c * c * (3.0f - 2.0f * c);
        const uint8_t level = (uint8_t) (BODY_PEAK + sc * (255.0f - BODY_PEAK) + 0.5f);
        canvas.set(x, y, level);
      } else {
        const float u = (field - FIELD_LOW) * inv_span;
        // Smoothstep shoreline drifting cleanly through deep dark grey levels.
        const float s = u * u * (3.0f - 2.0f * u);
        const uint8_t level = (uint8_t) (s * BODY_PEAK + 0.5f);
        if (level > 0)
          canvas.set(x, y, level);
      }
    }
  }
}

}  // namespace lava
}  // namespace esphome
