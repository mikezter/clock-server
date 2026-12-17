#include "game_2048.h"

#include <cmath>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

namespace esphome {
namespace game_2048 {

static const char *const TAG = "game_2048";

static inline uint32_t smooth256(uint32_t u) {
  if (u >= 256u)
    return 256u;
  return (u * u * (768u - 2u * u)) >> 16;
}

void Game2048::setup() { this->new_game_(); }

void Game2048::dump_config() { ESP_LOGCONFIG(TAG, "2048"); }

void Game2048::new_game_() {
  const uint32_t now = millis();
  memset(this->board_, 0, sizeof(this->board_));
  this->anim_active_ = false;
  this->anim_count_ = 0;
  this->game_over_ = false;
  this->last_ai_ms_ = now;
  this->last_render_ms_ = now;
  this->spawn_tile_(now);
  this->spawn_tile_(now);
}

void Game2048::spawn_tile_(uint32_t now) {
  int empty[16], cnt = 0;
  for (int r = 0; r < N; r++) {
    for (int c = 0; c < N; c++) {
      if (this->board_[r][c] == 0)
        empty[cnt++] = r * N + c;
    }
  }
  if (cnt == 0) {
    this->spawn_r_ = -1;
    this->spawn_c_ = -1;
    return;
  }
  const int pick = empty[random_uint32() % static_cast<uint32_t>(cnt)];
  const int r = pick / N;
  const int c = pick % N;
  this->board_[r][c] = (random_uint32() % 10u) == 0u ? 2u : 1u;  // 90% "2", 10% "4"
  this->spawn_r_ = static_cast<int8_t>(r);
  this->spawn_c_ = static_cast<int8_t>(c);
  this->spawn_start_ms_ = now;
}

// Slide a single line of 4 indices (given by (r[i], c[i])) toward index 0.
static bool slide_line(const uint8_t src[4][4], uint8_t dst[4][4], const int rr[4], const int cc[4], int &merges,
                       uint8_t *anim_cnt, uint8_t anim_tier[16], uint8_t anim_fr[16], uint8_t anim_fc[16],
                       uint8_t anim_tr[16], uint8_t anim_tc[16], bool anim_m[16]) {
  uint8_t vals[4];
  int from_idx[4];
  int n = 0;
  for (int i = 0; i < 4; i++) {
    const uint8_t v = src[rr[i]][cc[i]];
    if (v > 0) {
      vals[n] = v;
      from_idx[n] = i;
      n++;
    }
  }

  uint8_t out[4] = {0, 0, 0, 0};
  int out_pos = 0;
  bool changed = false;

  for (int i = 0; i < n; i++) {
    if (i + 1 < n && vals[i] == vals[i + 1] && vals[i] < 15) {
      const uint8_t nt = static_cast<uint8_t>(vals[i] + 1u);
      out[out_pos] = nt;
      merges++;
      changed = true;
      if (anim_cnt != nullptr && *anim_cnt + 2 <= 16) {
        const int a = (*anim_cnt)++;
        anim_tier[a] = vals[i];
        anim_fr[a] = static_cast<uint8_t>(rr[from_idx[i]]);
        anim_fc[a] = static_cast<uint8_t>(cc[from_idx[i]]);
        anim_tr[a] = static_cast<uint8_t>(rr[out_pos]);
        anim_tc[a] = static_cast<uint8_t>(cc[out_pos]);
        anim_m[a] = true;
        const int b = (*anim_cnt)++;
        anim_tier[b] = vals[i + 1];
        anim_fr[b] = static_cast<uint8_t>(rr[from_idx[i + 1]]);
        anim_fc[b] = static_cast<uint8_t>(cc[from_idx[i + 1]]);
        anim_tr[b] = static_cast<uint8_t>(rr[out_pos]);
        anim_tc[b] = static_cast<uint8_t>(cc[out_pos]);
        anim_m[b] = true;
      }
      i++;
      out_pos++;
    } else {
      out[out_pos] = vals[i];
      if (from_idx[i] != out_pos)
        changed = true;
      if (anim_cnt != nullptr && *anim_cnt < 16) {
        const int a = (*anim_cnt)++;
        anim_tier[a] = vals[i];
        anim_fr[a] = static_cast<uint8_t>(rr[from_idx[i]]);
        anim_fc[a] = static_cast<uint8_t>(cc[from_idx[i]]);
        anim_tr[a] = static_cast<uint8_t>(rr[out_pos]);
        anim_tc[a] = static_cast<uint8_t>(cc[out_pos]);
        anim_m[a] = false;
      }
      out_pos++;
    }
  }

  for (int i = 0; i < 4; i++)
    dst[rr[i]][cc[i]] = out[i];
  return changed;
}

bool Game2048::simulate_move_(const uint8_t src[N][N], uint8_t dir, uint8_t dst[N][N], int &merges) {
  merges = 0;
  bool changed = false;
  for (int line = 0; line < N; line++) {
    int rr[4], cc[4];
    for (int i = 0; i < 4; i++) {
      switch (dir) {
        case 0:  // UP
          rr[i] = i;
          cc[i] = line;
          break;
        case 1:  // RIGHT
          rr[i] = line;
          cc[i] = 3 - i;
          break;
        case 2:  // DOWN
          rr[i] = 3 - i;
          cc[i] = line;
          break;
        default:  // LEFT (3)
          rr[i] = line;
          cc[i] = i;
          break;
      }
    }
    changed |= slide_line(src, dst, rr, cc, merges, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
  }
  return changed;
}

bool Game2048::apply_move_(uint8_t dir, uint32_t now) {
  uint8_t next[N][N]{};
  int merges = 0;
  uint8_t cnt = 0;
  uint8_t tier[16], fr[16], fc[16], tr[16], tc[16];
  bool m[16];
  bool changed = false;

  for (int line = 0; line < N; line++) {
    int rr[4], cc[4];
    for (int i = 0; i < 4; i++) {
      switch (dir) {
        case 0:
          rr[i] = i;
          cc[i] = line;
          break;
        case 1:
          rr[i] = line;
          cc[i] = 3 - i;
          break;
        case 2:
          rr[i] = 3 - i;
          cc[i] = line;
          break;
        default:
          rr[i] = line;
          cc[i] = i;
          break;
      }
    }
    changed |= slide_line(this->board_, next, rr, cc, merges, &cnt, tier, fr, fc, tr, tc, m);
  }
  if (!changed)
    return false;

  memcpy(this->board_, next, sizeof(this->board_));
  this->anim_count_ = cnt;
  for (uint8_t i = 0; i < cnt; i++)
    this->anims_[i] = {tier[i], fr[i], fc[i], tr[i], tc[i], m[i]};
  this->anim_start_ms_ = now;
  this->anim_active_ = true;

  this->spawn_tile_(now);
  if (!this->has_any_move_()) {
    this->game_over_ = true;
    this->game_over_ms_ = now;
  }
  return true;
}

bool Game2048::has_any_move_() const {
  uint8_t tmp[N][N];
  int merges = 0;
  for (uint8_t d = 0; d < 4; d++) {
    if (simulate_move_(this->board_, d, tmp, merges))
      return true;
  }
  return false;
}

// Snake-corner heuristic: rewards keeping high tiles ordered in the top-left
// snake pattern, empty cells, and adjacent matching pairs.
int Game2048::eval_board_(const uint8_t b[N][N]) {
  static constexpr int16_t WEIGHT[4][4] = {
      {64, 32, 16, 8},
      {1, 2, 4, 6},
      {0, 0, 0, 0},
      {0, 0, 0, 0},
  };
  int score = 0;
  int empty = 0;
  for (int r = 0; r < N; r++) {
    for (int c = 0; c < N; c++) {
      const uint8_t v = b[r][c];
      if (v == 0) {
        empty++;
        continue;
      }
      score += static_cast<int>(v) * static_cast<int>(v) * WEIGHT[r][c];
      if (c + 1 < N && b[r][c + 1] == v)
        score += static_cast<int>(v) * 18;
      if (r + 1 < N && b[r + 1][c] == v)
        score += static_cast<int>(v) * 18;
    }
  }
  return score + empty * 36;
}

int Game2048::pick_ai_move_() const {
  int best_dir = -1;
  int best_score = -1000000;
  for (uint8_t d = 0; d < 4; d++) {
    uint8_t tmp[N][N];
    int merges = 0;
    if (!simulate_move_(this->board_, d, tmp, merges))
      continue;
    int s = eval_board_(tmp) + merges * 24 + static_cast<int>(random_uint32() % 9u);
    if (best_dir < 0 || s > best_score) {
      best_dir = d;
      best_score = s;
    }
  }
  return best_dir;
}

void Game2048::on_input(Input action) {
  const uint32_t now = millis();
  this->last_input_ms_ = now;
  this->manual_ = true;

  if (action == Input::RESTART) {
    this->new_game_();
    return;
  }
  if (action == Input::KEEPALIVE || this->game_over_)
    return;

  // Debounce during slide animation so DAS repeats never fire multiple slides at once.
  if (this->anim_active_ && (now - this->anim_start_ms_) < SLIDE_MS)
    return;

  const uint8_t d = static_cast<uint8_t>(action);
  if (d < 4)
    this->apply_move_(d, now);
}

// Render one 3x3 tile at sub-pixel origin (ox, oy) with distinct brightness +
// geometric monochrome pattern per tier (1..11 = 2..2048).
void Game2048::draw_tile_(obegraensad_panel::Canvas &canvas, float ox, float oy, uint8_t tier, uint32_t scale_256,
                          uint32_t pop_256, uint32_t now) {
  if (tier == 0 || scale_256 == 0)
    return;
  const int ix = static_cast<int>(ox + 0.5f);
  const int iy = static_cast<int>(oy + 0.5f);

  // 3x3 pattern weights (0..255 relative brightness) per tier.
  // 0 = off, 1 = primary shade, 2 = dim core, 3 = bright core.
  uint8_t base = 255;
  uint8_t pat[3][3]{};
  switch (tier) {
    case 1:  // 2: single center dot
      base = 98;
      pat[1][1] = 1;
      break;
    case 2:  // 4: 2 diagonal dots
      base = 122;
      pat[0][0] = 1;
      pat[2][2] = 1;
      break;
    case 3:  // 8: horizontal 3-bar
      base = 142;
      pat[1][0] = 1;
      pat[1][1] = 1;
      pat[1][2] = 1;
      break;
    case 4:  // 16: plus sign
      base = 160;
      pat[0][1] = 1;
      pat[1][0] = 1;
      pat[1][1] = 1;
      pat[1][2] = 1;
      pat[2][1] = 1;
      break;
    case 5:  // 32: X-cross
      base = 176;
      pat[0][0] = 1;
      pat[0][2] = 1;
      pat[1][1] = 1;
      pat[2][0] = 1;
      pat[2][2] = 1;
      break;
    case 6:  // 64: hollow 3x3 ring
      base = 190;
      for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
          pat[y][x] = (x == 1 && y == 1) ? 0 : 1;
      break;
    case 7:  // 128: hollow ring + dim center
      base = 198;
      for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
          pat[y][x] = (x == 1 && y == 1) ? 2 : 1;
      break;
    case 8:  // 256: filled 3x3 block
      base = 180;
      for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
          pat[y][x] = 1;
      break;
    case 9:  // 512: filled 3x3 + bright core
      base = 206;
      for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
          pat[y][x] = (x == 1 && y == 1) ? 3 : 1;
      break;
    case 10: {  // 1024: pulsing bright 3x3
      const uint32_t ph = (now / 4u) & 255u;
      const uint32_t tri = ph < 128u ? ph * 2u : (255u - ph) * 2u;
      base = static_cast<uint8_t>(205u + ((50u * tri) >> 8));
      for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
          pat[y][x] = 1;
      break;
    }
    default:  // 2048+: blazing 255 solid block
      base = 255;
      for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
          pat[y][x] = 1;
      break;
  }

  for (int dy = 0; dy < 3; dy++) {
    for (int dx = 0; dx < 3; dx++) {
      const uint8_t kind = pat[dy][dx];
      if (kind == 0)
        continue;
      uint32_t shade = base;
      if (kind == 2)
        shade = 105u;
      else if (kind == 3)
        shade = 255u;
      if (pop_256 > 0u)
        shade = shade + (((255u - shade) * pop_256) >> 8);
      shade = (shade * scale_256) >> 8;
      if (shade > 0u)
        canvas.set_max(ix + dx, iy + dy, static_cast<uint8_t>(shade > 255u ? 255u : shade));
    }
  }
}

void Game2048::render(obegraensad_panel::Canvas &canvas) {
  const uint32_t now = millis();
  if (now - this->last_render_ms_ > 500u)
    this->last_ai_ms_ = now;
  this->last_render_ms_ = now;

  if (this->manual_ && static_cast<int32_t>(now - this->last_input_ms_) >= static_cast<int32_t>(MANUAL_TIMEOUT_MS)) {
    this->manual_ = false;
    this->last_ai_ms_ = now;
  }

  if (this->game_over_) {
    if (now - this->game_over_ms_ >= GAME_OVER_MS)
      this->new_game_();
  } else if (!this->manual_ && (now - this->last_ai_ms_ >= AI_MOVE_MS)) {
    this->last_ai_ms_ = now;
    const int d = this->pick_ai_move_();
    if (d >= 0) {
      this->apply_move_(static_cast<uint8_t>(d), now);
    } else {
      this->game_over_ = true;
      this->game_over_ms_ = now;
    }
  }

  const uint32_t anim_age = this->anim_active_ ? (now - this->anim_start_ms_) : (SLIDE_MS + MERGE_POP_MS);
  const bool sliding = this->anim_active_ && anim_age < SLIDE_MS;
  const bool popping = this->anim_active_ && anim_age >= SLIDE_MS && anim_age < (SLIDE_MS + MERGE_POP_MS);
  if (this->anim_active_ && anim_age >= (SLIDE_MS + MERGE_POP_MS))
    this->anim_active_ = false;

  if (sliding) {
    const uint32_t s = smooth256((anim_age * 256u) / SLIDE_MS);
    const float t = static_cast<float>(s) / 256.0f;
    for (uint8_t i = 0; i < this->anim_count_; i++) {
      const auto &a = this->anims_[i];
      const float ox = (static_cast<float>(a.fc) * (1.0f - t) + static_cast<float>(a.tc) * t) * 4.0f;
      const float oy = (static_cast<float>(a.fr) * (1.0f - t) + static_cast<float>(a.tr) * t) * 4.0f;
      draw_tile_(canvas, ox, oy, a.tier, 256u, 0u, now);
    }
  } else {
    uint32_t pop_256 = 0u;
    if (popping) {
      const uint32_t rem = 256u - ((anim_age - SLIDE_MS) * 256u) / MERGE_POP_MS;
      pop_256 = smooth256(rem);
    }
    for (int r = 0; r < N; r++) {
      for (int c = 0; c < N; c++) {
        const uint8_t tier = this->board_[r][c];
        if (tier == 0)
          continue;
        uint32_t scale = 256u;
        if (r == this->spawn_r_ && c == this->spawn_c_) {
          const uint32_t sp_age = now - this->spawn_start_ms_;
          if (sp_age < SLIDE_MS) {
            scale = 0u;
          } else if (sp_age < SLIDE_MS + SPAWN_MS) {
            scale = smooth256(((sp_age - SLIDE_MS) * 256u) / SPAWN_MS);
          }
        }
        bool merged_cell = false;
        if (popping) {
          for (uint8_t i = 0; i < this->anim_count_; i++) {
            if (this->anims_[i].merged && this->anims_[i].tr == r && this->anims_[i].tc == c) {
              merged_cell = true;
              break;
            }
          }
        }
        draw_tile_(canvas, static_cast<float>(c * 4), static_cast<float>(r * 4), tier, scale,
                   merged_cell ? pop_256 : 0u, now);
      }
    }
  }

  // Subtle progress pips along bottom row (y = 15) showing max achieved tier.
  uint8_t max_tier = 0;
  for (int r = 0; r < N; r++)
    for (int c = 0; c < N; c++)
      if (this->board_[r][c] > max_tier)
        max_tier = this->board_[r][c];
  for (int x = 0; x < max_tier && x < 16; x++)
    canvas.set_max(x, 15, 36);
}

}  // namespace game_2048
}  // namespace esphome
