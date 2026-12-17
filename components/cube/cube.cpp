#include "cube.h"

#include <cmath>
#include <cstdlib>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace cube {

static const char *const TAG = "cube";

// Vertex i has the coordinates bit 0 -> x, bit 1 -> y, bit 2 -> z (0 = -1, 1 = +1).
// Each edge joins two vertices that differ in one bit.
static const uint8_t EDGES[12][2] = {
    {0, 1}, {2, 3}, {4, 5}, {6, 7},  // along x
    {0, 2}, {1, 3}, {4, 6}, {5, 7},  // along y
    {0, 4}, {1, 5}, {2, 6}, {3, 7},  // along z
};

// Angles are integer phases, 65536 = one full turn, so they wrap without a
// jump and need no range reduction. Speeds in phase units per ms with 8
// fractional bits: 65536 * 256 / period_ms (periods ~8.8 s, ~13.3 s, ~21.7 s;
// the size wobble ~6.9 s).
static constexpr uint32_t SPEED_X = 1904;
static constexpr uint32_t SPEED_Y = 1258;
static constexpr uint32_t SPEED_Z = 774;
static constexpr uint32_t BREATH = 2430;
static constexpr uint32_t QUARTER_TURN = 16384;

static uint32_t phase(uint32_t t, uint32_t speed) { return (uint32_t) (((uint64_t) t * speed) >> 8); }

// sin() of a phase (low 16 bits, 65536 = one turn). A short Taylor series on
// [-pi/2, pi/2] (error < 2e-4, far below a pixel) instead of sinf(): newlib's
// sinf/cosf bring ~1 KB of range-reduction tables, which the ESP8266 keeps
// in RAM.
static float sin_turn(uint32_t p) {
  float x = (float) (int16_t) (p & 0xFFFF) / 65536.0f;  // -0.5 .. 0.5 turn
  if (x > 0.25f) {
    x = 0.5f - x;  // sin(pi - a) = sin(a)
  } else if (x < -0.25f) {
    x = -0.5f - x;
  }
  const float a = x * 6.2831853f, a2 = a * a;
  return a * (1.0f - a2 / 6.0f * (1.0f - a2 / 20.0f * (1.0f - a2 / 42.0f)));
}

static inline void plot_max(uint8_t buf[16][16], int x, int y, float level) {
  if ((unsigned) x >= 16u || (unsigned) y >= 16u || level <= 0.5f)
    return;
  uint8_t v = level >= 255.0f ? 255u : (uint8_t) (level + 0.5f);
  if (v > buf[y][x])
    buf[y][x] = v;
}

static inline float depth_level(float z, bool is_front) {
  // z in roughly [-5.9, +5.9], negative = closer to eye at -VIEW_DISTANCE.
  float d = (5.8f - z) / 11.6f;
  if (d < 0.0f)
    d = 0.0f;
  else if (d > 1.0f)
    d = 1.0f;
  return is_front ? (185.0f + 65.0f * d) : (72.0f + 73.0f * d);
}

// Xiaolin Wu sub-pixel anti-aliased line with per-pixel Z-depth shading.
static void line_aa(uint8_t buf[16][16], float x0, float y0, float z0, float x1, float y1, float z1, bool is_front) {
  const bool steep = fabsf(y1 - y0) > fabsf(x1 - x0);
  if (steep) {
    float t;
    t = x0; x0 = y0; y0 = t;
    t = x1; x1 = y1; y1 = t;
  }
  if (x0 > x1) {
    float t;
    t = x0; x0 = x1; x1 = t;
    t = y0; y0 = y1; y1 = t;
    t = z0; z0 = z1; z1 = t;
  }
  const float dx = x1 - x0;
  const float dy = y1 - y0;
  const float dz = z1 - z0;
  const int ix0 = (int) floorf(x0);
  const int ix1 = (int) ceilf(x1);

  if (dx < 1e-4f) {
    const float lvl = depth_level(0.5f * (z0 + z1), is_front);
    const int ix = (int) floorf(x0);
    const int iy = (int) floorf(0.5f * (y0 + y1));
    const float fx = x0 - (float) ix;
    const float fy = 0.5f * (y0 + y1) - (float) iy;
    auto splat = [&](int px, int py, float w) {
      if (steep)
        plot_max(buf, py, px, lvl * w);
      else
        plot_max(buf, px, py, lvl * w);
    };
    splat(ix, iy, (1.0f - fx) * (1.0f - fy));
    splat(ix + 1, iy, fx * (1.0f - fy));
    splat(ix, iy + 1, (1.0f - fx) * fy);
    splat(ix + 1, iy + 1, fx * fy);
    return;
  }

  for (int x = ix0; x <= ix1; x++) {
    // Fractional endpoint coverage eliminates sub-pixel pop-in/out at corners.
    float end_cov = 1.0f;
    if ((float) x < x0)
      end_cov = 1.0f - (x0 - (float) x);
    else if ((float) x > x1)
      end_cov = 1.0f - ((float) x - x1);
    if (end_cov <= 0.0f)
      continue;
    float u = ((float) x - x0) / dx;
    if (u < 0.0f)
      u = 0.0f;
    else if (u > 1.0f)
      u = 1.0f;
    const float y = y0 + dy * u;
    const float z = z0 + dz * u;
    const float base = depth_level(z, is_front) * end_cov;
    const int iy = (int) floorf(y);
    const float frac = y - (float) iy;
    if (steep) {
      plot_max(buf, iy, x, base * (1.0f - frac));
      plot_max(buf, iy + 1, x, base * frac);
    } else {
      plot_max(buf, x, iy, base * (1.0f - frac));
      plot_max(buf, x, iy + 1, base * frac);
    }
  }
}

void Cube::dump_config() { ESP_LOGCONFIG(TAG, "Cube"); }

void Cube::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t t = millis();
  const uint32_t ax = phase(t, SPEED_X), ay = phase(t, SPEED_Y), az = phase(t, SPEED_Z);
  const float s = HALF_EDGE_MIN + (HALF_EDGE_MAX - HALF_EDGE_MIN) * 0.5f * (1.0f + sin_turn(phase(t, BREATH)));
  const float sx = sin_turn(ax), cx = sin_turn(ax + QUARTER_TURN);
  const float sy = sin_turn(ay), cy = sin_turn(ay + QUARTER_TURN);
  const float sz = sin_turn(az), cz = sin_turn(az + QUARTER_TURN);

  // Rotation matrix R = Rz * Ry * Rx, rows r[i].
  const float r[3][3] = {
      {cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx},
      {sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx},
      {-sy, cy * sx, cy * cx},
  };

  float world[8][3];
  float fx[8], fy[8];
  for (int i = 0; i < 8; i++) {
    const float v[3] = {(i & 1) ? s : -s, (i & 2) ? s : -s, (i & 4) ? s : -s};
    for (int k = 0; k < 3; k++)
      world[i][k] = r[k][0] * v[0] + r[k][1] * v[1] + r[k][2] * v[2];
    const float f = VIEW_DISTANCE / (VIEW_DISTANCE + world[i][2]);
    fx[i] = 7.5f + world[i][0] * f;
    fy[i] = 7.5f + world[i][1] * f;
  }

  // Face (axis k, side +/-) is visible if its outward normal points toward
  // the eye at (0, 0, -VIEW_DISTANCE): normal . (face centre - eye) < 0.
  bool visible[3][2];
  for (int k = 0; k < 3; k++) {
    for (int side = 0; side < 2; side++) {
      const float sign = side ? 1.0f : -1.0f;
      const float n[3] = {sign * r[0][k], sign * r[1][k], sign * r[2][k]};
      const float dot = n[0] * (n[0] * s) + n[1] * (n[1] * s) + n[2] * (n[2] * s + VIEW_DISTANCE);
      visible[k][side] = dot < 0.0f;
    }
  }

  bool front[12];
  bool front_vert[8]{};
  for (int e = 0; e < 12; e++) {
    const int a = EDGES[e][0], b = EDGES[e][1];
    const int axis = __builtin_ctz(a ^ b);
    front[e] = false;
    for (int k = 0; k < 3; k++)
      if (k != axis && visible[k][(a >> k) & 1])
        front[e] = true;
    if (front[e]) {
      front_vert[a] = true;
      front_vert[b] = true;
    }
  }

  uint8_t buf[16][16]{};
  for (int e = 0; e < 12; e++) {
    const int a = EDGES[e][0], b = EDGES[e][1];
    line_aa(buf, fx[a], fy[a], world[a][2], fx[b], fy[b], world[b][2], front[e]);
  }
  // Sub-pixel bilinear vertex glow on front corners anchors the 3D silhouette
  // without integer-grid snapping jitter.
  for (int i = 0; i < 8; i++) {
    if (front_vert[i]) {
      const float boost = depth_level(world[i][2], true) + 22.0f;
      const int vx = (int) floorf(fx[i]);
      const int vy = (int) floorf(fy[i]);
      const float wx = fx[i] - (float) vx;
      const float wy = fy[i] - (float) vy;
      plot_max(buf, vx, vy, boost * (1.0f - wx) * (1.0f - wy));
      plot_max(buf, vx + 1, vy, boost * wx * (1.0f - wy));
      plot_max(buf, vx, vy + 1, boost * (1.0f - wx) * wy);
      plot_max(buf, vx + 1, vy + 1, boost * wx * wy);
    }
  }

  for (int y = 0; y < 16; y++)
    for (int x = 0; x < 16; x++)
      if (buf[y][x] > 0)
        canvas.set(x, y, buf[y][x]);
}

}  // namespace cube
}  // namespace esphome
