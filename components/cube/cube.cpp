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

static void line(obegraensad_panel::Canvas &canvas, int x0, int y0, int x1, int y1, uint8_t level) {
  const int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  const int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for (;;) {
    canvas.set(x0, y0, level);
    if (x0 == x1 && y0 == y1)
      return;
    const int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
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
  int px[8], py[8];
  for (int i = 0; i < 8; i++) {
    const float v[3] = {(i & 1) ? s : -s, (i & 2) ? s : -s, (i & 4) ? s : -s};
    for (int k = 0; k < 3; k++)
      world[i][k] = r[k][0] * v[0] + r[k][1] * v[1] + r[k][2] * v[2];
    const float f = VIEW_DISTANCE / (VIEW_DISTANCE + world[i][2]);
    px[i] = (int) floorf(8.0f + world[i][0] * f);
    py[i] = (int) floorf(8.0f + world[i][1] * f);
  }

  // Face (axis k, side +/-) is visible if its outward normal points toward
  // the eye at (0, 0, -VIEW_DISTANCE): normal . (face centre - eye) < 0.
  // The outward normal of the side is +/- column k of R; the face centre is
  // that normal times s.
  bool visible[3][2];
  for (int k = 0; k < 3; k++) {
    for (int side = 0; side < 2; side++) {
      const float sign = side ? 1.0f : -1.0f;
      const float n[3] = {sign * r[0][k], sign * r[1][k], sign * r[2][k]};
      const float dot = n[0] * (n[0] * s) + n[1] * (n[1] * s) + n[2] * (n[2] * s + VIEW_DISTANCE);
      visible[k][side] = dot < 0.0f;
    }
  }

  // An edge is in front if one of its two faces is visible. The faces of an
  // edge along axis a are the sides of the two other axes its vertices share.
  bool front[12];
  for (int e = 0; e < 12; e++) {
    const int a = EDGES[e][0], b = EDGES[e][1];
    const int axis = __builtin_ctz(a ^ b);
    front[e] = false;
    for (int k = 0; k < 3; k++)
      if (k != axis && visible[k][(a >> k) & 1])
        front[e] = true;
  }
  // Back edges first, so the front edges win where they cross.
  for (int pass = 0; pass < 2; pass++)
    for (int e = 0; e < 12; e++)
      if (front[e] == (pass == 1))
        line(canvas, px[EDGES[e][0]], py[EDGES[e][0]], px[EDGES[e][1]], py[EDGES[e][1]],
             front[e] ? obegraensad_panel::Canvas::FULL : BACK_LEVEL);
}

}  // namespace cube
}  // namespace esphome
