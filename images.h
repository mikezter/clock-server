#pragma once
#include <stdint.h>

// The Tetris animation, drawn by code. Matrix rain and the snake have their
// own components (components/matrix_rain, components/snake).
// The static 16x16 bitmaps (test, smiley, heart, ...) no longer live in the
// firmware: the Worker serves them at GET /img/<id> (see worker/src/IMAGES.js;
// the old C arrays are in git history, e.g. `git show HEAD:images.h`).

// ============================================================
// ANIMATIONS
// Each function is called once per display update and draws directly onto
// the display. Timing is wall-clock based: `now` is millis() from the display
// lambda, so the speed does not depend on update_interval and a stalled main
// loop (e.g. a blocking HTTP request) makes an animation jump, not slow down.
//
// The panel is 1 bit per pixel. Faking brightness by lighting a pixel only on
// some frames reads as flicker at this frame rate; prefer spatial patterns.
//
// Usage in ESPHome lambda:
//   draw_tetris(it, millis());
// ============================================================

// True once per `period_ms`. Advances `last` by whole periods, so a period
// that is not a multiple of the frame time keeps its average rate (100 ms at
// 33 ms frames = steps after 3 or 4 frames). After a long stall it re-syncs
// to `now` instead of catching up with a burst of steps. Wrap-safe (unsigned).
inline bool every(uint32_t now, uint32_t &last, uint32_t period_ms) {
  uint32_t elapsed = now - last;
  if (elapsed < period_ms) return false;
  last = (elapsed < 2 * period_ms) ? last + period_ms : now;
  return true;
}

// ------------------------------------------------------------
// Tetris effect
//
// Pieces fall from the top, lock at the bottom, full rows
// are cleared. Uses a minimal piece set (7 tetrominoes) and
// a simple xorshift PRNG. No rotation — keeps the code simple
// and the 16-wide board readable.
//
// Piece advance rate: 1 row every 400 ms.
// A new game starts automatically when the board fills up.
// ------------------------------------------------------------

// Simple deterministic PRNG (xorshift16).
inline uint16_t xorshift(uint16_t &state) {
  state ^= state << 7;
  state ^= state >> 9;
  state ^= state << 8;
  return state;
}

inline void draw_tetris(esphome::display::Display &it, uint32_t now) {
  // Piece definitions: 4 cells each as {dx, dy} offsets from origin.
  // No rotations — fixed orientation only.
  static const int8_t pieces[7][4][2] = {
    {{ 0,0},{ 1,0},{ 0,1},{ 1,1}},   // O
    {{ 0,0},{ 1,0},{ 2,0},{ 3,0}},   // I (horizontal)
    {{ 0,0},{ 1,0},{ 2,0},{ 2,1}},   // L
    {{ 0,0},{ 1,0},{ 2,0},{ 0,1}},   // J
    {{ 1,0},{ 2,0},{ 0,1},{ 1,1}},   // S
    {{ 0,0},{ 1,0},{ 1,1},{ 2,1}},   // Z
    {{ 0,0},{ 1,0},{ 2,0},{ 1,1}},   // T
  };

  static uint8_t  board[16][16]  = {};   // 0 = empty, 1 = filled
  static int      piece_type     = 0;
  static int      piece_x        = 6;
  static int      piece_y        = 0;
  static uint32_t last_step      = 0;
  static uint16_t rng            = 0xACE1;
  static bool     need_new_piece = true;

  // Spawn a new piece when needed.
  if (need_new_piece) {
    piece_type     = xorshift(rng) % 7;
    piece_x        = 1 + (xorshift(rng) % 11);   // random column, fits 4-wide
    piece_y        = -1;
    need_new_piece = false;
  }

  if (every(now, last_step, 400)) {
    // Try to move down.
    bool blocked = false;
    for (int i = 0; i < 4; i++) {
      int nx = piece_x + pieces[piece_type][i][0];
      int ny = piece_y + pieces[piece_type][i][1] + 1;
      if (ny >= 16 || (ny >= 0 && board[ny][nx])) { blocked = true; break; }
    }

    if (!blocked) {
      piece_y++;
    } else {
      // Lock piece into board.
      for (int i = 0; i < 4; i++) {
        int nx = piece_x + pieces[piece_type][i][0];
        int ny = piece_y + pieces[piece_type][i][1];
        if (ny >= 0 && ny < 16 && nx >= 0 && nx < 16)
          board[ny][nx] = 1;
      }
      // Clear full rows, shift everything down.
      for (int row = 15; row >= 0; row--) {
        bool full = true;
        for (int col = 0; col < 16; col++) if (!board[row][col]) { full = false; break; }
        if (full) {
          for (int r = row; r > 0; r--)
            for (int c = 0; c < 16; c++) board[r][c] = board[r-1][c];
          for (int c = 0; c < 16; c++) board[0][c] = 0;
          row++;   // re-check this row after shift
        }
      }
      // Reset board if top 3 rows are occupied.
      bool overflow = false;
      for (int col = 0; col < 16; col++) if (board[2][col]) { overflow = true; break; }
      if (overflow) memset(board, 0, sizeof(board));

      need_new_piece = true;
    }
  }

  // Draw board.
  for (int y = 0; y < 16; y++)
    for (int x = 0; x < 16; x++)
      if (board[y][x]) it.draw_pixel_at(x, y);

  // Draw active piece.
  for (int i = 0; i < 4; i++) {
    int nx = piece_x + pieces[piece_type][i][0];
    int ny = piece_y + pieces[piece_type][i][1];
    if (ny >= 0 && ny < 16 && nx >= 0 && nx < 16)
      it.draw_pixel_at(nx, ny);
  }
}
