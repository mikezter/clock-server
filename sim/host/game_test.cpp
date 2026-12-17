// Host unit tests for playable Tetris + visual redesign and playable Snake.
// Compiles directly against components/tetris/tetris.cpp and
// components/snake/snake.cpp using the simulator stubs.

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "breakout/breakout.h"
#include "cave_flyer/cave_flyer.h"
#include "esphome/components/obegraensad_panel/canvas.h"
#include "game_2048/game_2048.h"
#include "invaders/invaders.h"
#include "pong/pong.h"
#include "snake/snake.h"
#include "tetris/tetris.h"

namespace esphome {

static uint32_t g_now = 0;
static uint32_t g_rng = 1;

uint32_t millis() { return g_now; }

uint32_t random_uint32() {
  g_rng ^= g_rng << 13;
  g_rng ^= g_rng >> 17;
  g_rng ^= g_rng << 5;
  return g_rng;
}

}  // namespace esphome

using esphome::breakout::Breakout;
using esphome::cave_flyer::CaveFlyer;
using esphome::game_2048::Game2048;
using esphome::invaders::SpaceInvaders;
using esphome::obegraensad_panel::Canvas;
using esphome::pong::Pong;
using esphome::snake::SnakeGame;
using esphome::tetris::Tetris;

namespace {

int g_failures = 0;

#define CHECK(cond, msg)                                                   \
  do {                                                                     \
    if (!(cond)) {                                                         \
      fprintf(stderr, "FAIL (%s:%d): %s\n", __FILE__, __LINE__, (msg));    \
      g_failures++;                                                        \
    }                                                                      \
  } while (0)

// Expose protected internals for deterministic testing without changing API.
class TestTetris : public Tetris {
 public:
  void set_row(int y, uint16_t mask) { this->rows_[y] = mask; }
  uint16_t get_row(int y) const { return this->rows_[y]; }
  uint16_t get_glow(int x, int y) const { return this->glow_[y][x]; }
  int get_px() const { return this->px_; }
  int get_py() const { return this->py_; }
  uint8_t get_rot() const { return this->rot_; }
  uint8_t get_type() const { return this->type_; }
  bool in_wipe() const { return this->phase_ == Phase::WIPE; }
  bool in_game_over() const { return this->phase_ == Phase::GAME_OVER; }
  void force_piece(uint8_t type, uint8_t rot, int8_t px, int8_t py) {
    this->type_ = type;
    this->rot_ = rot;
    this->px_ = px;
    this->py_ = py;
    this->prev_px_ = px;
    this->prev_py_ = py;
    this->slide_interp_ = false;
    this->phase_ = Phase::DROP;
  }
};

class TestSnake : public SnakeGame {
 public:
  int head_x() const { return this->body_[this->head_] % W; }
  int head_y() const { return this->body_[this->head_] / W; }
  int8_t dir() const { return this->dir_; }
  uint8_t pause_left() const { return this->pause_; }
};

void test_tetris_brightness_and_shadow() {
  esphome::g_now = 0;
  esphome::g_rng = 42;
  TestTetris t;
  t.set_update_interval(90);
  t.set_ghost(true);
  t.setup();
  // O-piece at (6, 0) -> active occupies (6,0),(7,0),(6,1),(7,1), ghost at (6,14)..(7,15)
  t.force_piece(1, 0, 6, 0);

  Canvas c;
  t.render(c);
  CHECK(c.get(6, 0) >= 250, "active piece should be brightest (~255)");
  CHECK(c.get(6, 15) >= 35 && c.get(6, 15) <= 65, "shadow should be drawn when ghost=true");

  t.set_ghost(false);
  c.clear();
  t.render(c);
  CHECK(c.get(6, 0) >= 250, "active piece stays brightest when ghost=false");
  CHECK(c.get(6, 15) == 0, "shadow must disappear when ghost=false");
}

void test_tetris_settle_darken_and_bleed() {
  // 1. Bleed OFF: settled piece darkens from 255 -> ~120 without heating adjacent wall bricks.
  esphome::g_now = 0;
  esphome::g_rng = 7;
  TestTetris t;
  t.set_update_interval(90);
  t.set_ghost(false);
  t.set_lock_bleed(false);
  t.setup();
  t.on_input(Tetris::Input::KEEPALIVE);
  // Pre-existing brick wall on row 15 cols 0..14 (leave col 15 empty so no line clear).
  t.set_row(15, 0x7FFF);
  // Drop an O-piece onto cols 6..7 (lands at rows 13..14, touching wall bricks at (6,15) and (7,15)).
  t.force_piece(1, 0, 6, 0);
  t.on_input(Tetris::Input::HARD_DROP);

  CHECK(t.get_glow(6, 14) == 4095, "freshly locked cell starts at full glow");
  CHECK(t.get_glow(6, 15) == 0, "neighboring wall brick starts at 0 glow");

  Canvas c;
  t.render(c);
  CHECK(c.get(6, 14) >= 250, "freshly locked cell renders at 255");
  CHECK(c.get(6, 15) >= 110 && c.get(6, 15) <= 130, "wall brick renders at light gray (~120)");

  // Advance 128 ms (8 diffusion/decay steps).
  for (int i = 0; i < 8; i++) {
    esphome::g_now += 16;
    c.clear();
    t.render(c);
  }
  CHECK(t.get_glow(6, 14) < 3500 && t.get_glow(6, 14) > 500, "bleed OFF: locked cell darkens gradually");
  CHECK(t.get_glow(6, 15) == 0, "bleed OFF: adjacent wall brick stays unheated");

  // Advance 1000 ms: glow fully vanishes into WALL_LEVEL.
  for (int i = 0; i < 65; i++) {
    esphome::g_now += 16;
    c.clear();
    t.render(c);
  }
  CHECK(t.get_glow(6, 14) == 0, "bleed OFF: glow vanishes to 0");
  CHECK(c.get(6, 14) >= 110 && c.get(6, 14) <= 130, "settled brick rests at WALL_LEVEL");

  // 2. Bleed ON: whiteness diffuses into occupied wall neighbors, NEVER into empty air.
  esphome::g_now = 0;
  TestTetris tb;
  tb.set_update_interval(90);
  tb.set_ghost(false);
  tb.set_lock_bleed(true);
  tb.setup();
  tb.on_input(Tetris::Input::KEEPALIVE);
  tb.set_row(15, 0x7FFF);  // wall at bottom
  tb.force_piece(1, 0, 6, 0);
  tb.on_input(Tetris::Input::HARD_DROP);

  for (int i = 0; i < 6; i++) {
    esphome::g_now += 16;
    c.clear();
    tb.render(c);
  }
  CHECK(tb.get_glow(6, 15) > 200, "bleed ON: whiteness bleeds downward into wall brick");
  CHECK(tb.get_glow(5, 14) == 0, "bleed ON: empty air neighbor stays 0 (no leak into air)");
  CHECK(c.get(5, 14) == 0, "bleed ON: empty air pixel stays dark");

  // Advance 1500 ms: bleed vanishes completely into the wall.
  for (int i = 0; i < 95; i++) {
    esphome::g_now += 16;
    c.clear();
    tb.render(c);
  }
  CHECK(tb.get_glow(6, 14) == 0 && tb.get_glow(6, 15) == 0, "bleed ON: glow vanishes completely");
}

void test_tetris_wipe_gb_and_nes() {
  // Game Boy wipe: ~1080 ms total with smooth pulsing then collapse.
  esphome::g_now = 0;
  TestTetris t;
  t.set_update_interval(90);
  t.set_ghost(false);
  t.set_wipe_style(Tetris::WipeStyle::GAME_BOY);
  t.setup();
  t.on_input(Tetris::Input::KEEPALIVE);
  // Leave cols 6..7 open on rows 14..15, drop O-piece to complete both rows!
  t.set_row(14, static_cast<uint16_t>(0xFFFFu & ~(3u << 6)));
  t.set_row(15, static_cast<uint16_t>(0xFFFFu & ~(3u << 6)));
  t.force_piece(1, 0, 6, 0);
  t.on_input(Tetris::Input::HARD_DROP);
  CHECK(t.in_wipe(), "GB: completing rows enters WIPE");

  Canvas c0, c150, c300;
  t.render(c0);
  esphome::g_now = 150;
  t.render(c150);
  esphome::g_now = 300;
  t.render(c300);
  CHECK(c0.get(0, 15) > 200, "GB: starts bright");
  CHECK(c150.get(0, 15) < 50 && c150.get(0, 15) > 0, "GB: smooth dim trough (not harsh off)");
  CHECK(c300.get(0, 15) > 200, "GB: pulses back bright");
  CHECK(t.in_wipe(), "GB: still wiping at 300 ms");

  esphome::g_now = 1090;
  Canvas cdone;
  t.render(cdone);
  CHECK(!t.in_wipe(), "GB: collapses after 1080 ms");
  CHECK(t.get_row(15) == 0, "GB: cleared rows collapsed");

  // NES wipe: center sweeps before edges, leaving trailing afterglow, collapses at 760 ms.
  esphome::g_now = 0;
  TestTetris tn;
  tn.set_update_interval(90);
  tn.set_ghost(false);
  tn.set_wipe_style(Tetris::WipeStyle::NES);
  tn.setup();
  tn.on_input(Tetris::Input::KEEPALIVE);
  tn.set_row(14, static_cast<uint16_t>(0xFFFFu & ~(3u << 6)));
  tn.set_row(15, static_cast<uint16_t>(0xFFFFu & ~(3u << 6)));
  tn.force_piece(1, 0, 6, 0);
  tn.on_input(Tetris::Input::HARD_DROP);
  CHECK(tn.in_wipe(), "NES: completing rows enters WIPE");

  esphome::g_now = 150;  // center hit at 0 ms (still in 280 ms afterglow!), edge not hit until 420 ms
  Canvas cnes;
  tn.render(cnes);
  CHECK(cnes.get(7, 15) > 40 && cnes.get(7, 15) < 200, "NES: center cell in glowing afterglow at 150 ms");
  CHECK(cnes.get(0, 15) >= 210, "NES: outer edge still bright before sweep reaches it");

  esphome::g_now = 320;  // center afterglow done (>280 ms), outer edge still unswept
  cnes.clear();
  tn.render(cnes);
  CHECK(cnes.get(7, 15) == 0, "NES: center dark after afterglow ends");
  CHECK(cnes.get(0, 15) >= 210, "NES: outer edge still lit before 420 ms");

  esphome::g_now = 770;
  cnes.clear();
  tn.render(cnes);
  CHECK(!tn.in_wipe(), "NES: collapses after 760 ms");
  CHECK(tn.get_row(15) == 0, "NES: cleared rows collapsed");
}

void test_tetris_manual_and_ai_handover() {
  esphome::g_now = 0;
  esphome::g_rng = 99;
  TestTetris t;
  t.set_update_interval(90);
  t.setup();

  // Force an I-piece near left wall and test movement + CCW/CW rotation with wall kick.
  t.force_piece(0, 1, -2, 4);  // vertical I-piece on column 0 (cell x=2 -> px+2 = 0)
  t.on_input(Tetris::Input::ROTATE_CW);
  CHECK(t.is_manual(), "input enables manual mode");
  CHECK(t.get_rot() == 2, "I-piece rotates against left wall via wall kick");
  CHECK(t.get_px() >= 0, "wall kick pushed piece cleanly inside bounds");

  const int x_before = t.get_px();
  t.on_input(Tetris::Input::RIGHT);
  CHECK(t.get_px() == x_before + 1, "RIGHT moves piece immediately");
  t.on_input(Tetris::Input::LEFT);
  CHECK(t.get_px() == x_before, "LEFT moves piece immediately");

  // Wait 4.9 s: still manual.
  Canvas c;
  for (uint32_t ms = 16; ms <= 4900; ms += 16) {
    esphome::g_now = ms;
    t.render(c);
  }
  CHECK(t.is_manual(), "still manual at 4.9 s without input");

  // Cross 5.0 s: AI takes back control cleanly without false GAME_OVER!
  esphome::g_now = 5050;
  t.render(c);
  CHECK(!t.is_manual(), "AI takes over after 5.0 s without input");
  CHECK(!t.in_game_over(), "mid-fall AI handover must not falsely game over");

  // Run AI ticks for 2 seconds and confirm pieces keep dropping & locking normally.
  for (uint32_t ms = 5100; ms <= 7500; ms += 90) {
    esphome::g_now = ms;
    t.render(c);
    t.update();
  }
  CHECK(!t.is_manual() && !t.in_game_over(), "AI continues playing smoothly after handover");
}

void test_snake_manual_queue_and_ai_handover() {
  esphome::g_now = 0;
  esphome::g_rng = 123;
  TestSnake s;
  s.set_update_interval(200);
  s.setup();
  // Starts at (7, 8) heading right (dir=1).
  Canvas c;
  s.render(c);

  // Attempt 180-degree reversal (LEFT while heading RIGHT): must be ignored!
  s.on_input(SnakeGame::Input::LEFT);
  CHECK(s.is_manual(), "input enables snake manual mode");
  esphome::g_now = 200;
  s.render(c);
  s.update();
  CHECK(s.dir() == 1 && s.head_x() == 8 && s.head_y() == 8, "180-degree reversal ignored");

  // Queue rapid 2-step U-turn: DOWN then LEFT within one 200 ms interval.
  s.on_input(SnakeGame::Input::DOWN);
  s.on_input(SnakeGame::Input::LEFT);

  esphome::g_now = 400;
  s.render(c);
  s.update();
  CHECK(s.dir() == 2 && s.head_x() == 8 && s.head_y() == 9, "first queued turn (DOWN) executed");

  esphome::g_now = 600;
  s.render(c);
  s.update();
  CHECK(s.dir() == 3 && s.head_x() == 7 && s.head_y() == 9, "second queued turn (LEFT) executed");

  // Wait 5.0 s without input -> AI takes over smoothly!
  for (uint32_t ms = 800; ms <= 5400; ms += 200) {
    esphome::g_now = ms;
    s.render(c);
    s.update();
  }
  CHECK(!s.is_manual(), "snake reverts to AI after 5.0 s without input");
}

void test_breakout_manual_and_timeout() {
  esphome::g_now = 0;
  esphome::g_rng = 77;
  Breakout b;
  b.setup();
  Canvas c;
  b.render(c);
  CHECK(c.lit_count() > 64, "breakout renders bricks, paddle, and ball");

  b.on_input(Breakout::Input::LEFT);
  b.on_input(Breakout::Input::ACTION);
  CHECK(b.is_manual(), "breakout enters manual mode on input");

  // Regression: input arriving mid-frame (ahead of last_step_ms_ + STEP_MS) must
  // never underflow the 5 s timeout and kick back to AI on the next render!
  esphome::g_now = 25;
  b.on_input(Breakout::Input::RIGHT);
  esphome::g_now = 32;
  c.clear();
  b.render(c);
  CHECK(b.is_manual(), "breakout stays manual when input timestamp is ahead of step_ms");

  for (uint32_t ms = 48; ms <= 4900; ms += 16) {
    esphome::g_now = ms;
    c.clear();
    b.render(c);
  }
  CHECK(b.is_manual(), "breakout stays manual before 5 s");
  for (uint32_t ms = 4916; ms <= 5200; ms += 16) {
    esphome::g_now = ms;
    c.clear();
    b.render(c);
  }
  CHECK(!b.is_manual(), "breakout reverts to AI after 5 s idle");
}

void test_pong_dual_manual_timers() {
  esphome::g_now = 0;
  esphome::g_rng = 88;
  Pong p;
  p.setup();
  Canvas c;
  p.render(c);
  CHECK(c.lit_count() > 10, "pong renders paddles, net, and ball");

  // Regression: mid-frame input ahead of last_step_ms_ + STEP_MS.
  esphome::g_now = 25;
  p.on_input(Pong::Input::P1_UP);
  p.on_input(Pong::Input::P2_DOWN);
  esphome::g_now = 32;
  c.clear();
  p.render(c);
  CHECK(p.is_p1_manual() && p.is_p2_manual(), "both Pong paddles stay manual after mid-frame input");

  // Keep P1 alive at t=3s while P2 stays idle.
  for (uint32_t ms = 48; ms <= 5200; ms += 16) {
    esphome::g_now = ms;
    if (ms == 3008)
      p.on_input(Pong::Input::P1_DOWN);
    c.clear();
    p.render(c);
  }
  CHECK(p.is_p1_manual(), "P1 stays manual after input at 3 s");
  CHECK(!p.is_p2_manual(), "P2 reverts independently to AI after 5 s idle");

  for (uint32_t ms = 5216; ms <= 8200; ms += 16) {
    esphome::g_now = ms;
    c.clear();
    p.render(c);
  }
  CHECK(!p.is_manual(), "both paddles back on AI after 5 s idle");
}

void test_cave_flyer_manual_and_timeout() {
  esphome::g_now = 0;
  esphome::g_rng = 55;
  CaveFlyer cf;
  cf.setup();
  Canvas c;
  cf.render(c);
  CHECK(c.lit_count() > 40, "cave_flyer renders cavern and flyer");

  cf.on_input(CaveFlyer::Input::FLAP);
  CHECK(cf.is_manual(), "cave_flyer enters manual mode on flap");

  for (uint32_t ms = 16; ms <= 5200; ms += 16) {
    esphome::g_now = ms;
    c.clear();
    cf.render(c);
  }
  CHECK(!cf.is_manual(), "cave_flyer reverts to AI after 5 s idle");
}

void test_invaders_manual_and_timeout() {
  esphome::g_now = 0;
  esphome::g_rng = 66;
  SpaceInvaders si;
  si.setup();
  Canvas c;
  si.render(c);
  CHECK(c.lit_count() >= 30, "invaders renders formation, shields, and ship");

  si.on_input(SpaceInvaders::Input::RIGHT);
  si.on_input(SpaceInvaders::Input::FIRE);
  CHECK(si.is_manual(), "invaders enters manual mode on input");

  for (uint32_t ms = 16; ms <= 5200; ms += 16) {
    esphome::g_now = ms;
    c.clear();
    si.render(c);
  }
  CHECK(!si.is_manual(), "invaders reverts to AI after 5 s idle");
}

void test_2048_manual_and_timeout() {
  esphome::g_now = 0;
  esphome::g_rng = 44;
  Game2048 g;
  g.setup();
  Canvas c;
  g.render(c);
  CHECK(c.lit_count() >= 2, "2048 renders starting tiles");

  g.on_input(Game2048::Input::LEFT);
  CHECK(g.is_manual(), "2048 enters manual mode on slide");

  for (uint32_t ms = 16; ms <= 5200; ms += 16) {
    esphome::g_now = ms;
    c.clear();
    g.render(c);
  }
  CHECK(!g.is_manual(), "2048 reverts to AI after 5 s idle");
}

}  // namespace

int main() {
  test_tetris_brightness_and_shadow();
  test_tetris_settle_darken_and_bleed();
  test_tetris_wipe_gb_and_nes();
  test_tetris_manual_and_ai_handover();
  test_snake_manual_queue_and_ai_handover();
  test_breakout_manual_and_timeout();
  test_pong_dual_manual_timers();
  test_cave_flyer_manual_and_timeout();
  test_invaders_manual_and_timeout();
  test_2048_manual_and_timeout();
  if (g_failures == 0) {
    printf("game_test: all tests passed\n");
    return 0;
  }
  fprintf(stderr, "game_test: %d failure(s)\n", g_failures);
  return 1;
}
