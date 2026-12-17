// animsim: runs the panel's animation components on the host and writes the
// frames they draw as a frame stream (see sim/README.md) to stdout.
//
// The components are the real sources from components/, compiled against the
// stub headers in sim/stubs: millis() is a virtual clock, random_uint32() is
// seeded (--seed), so every run is reproducible. Like the device, every
// polling component gets update() on its own interval (the games pause
// themselves while they are not drawn); once per frame (16 ms / 60 fps by
// default) the shown
// scene is drawn into a cleared canvas, and a scene change runs the panel's
// transition code (components/obegraensad_panel/transition.cpp), as
// ObegraensadPanel::update() does.
//
//   animsim [--seed N] [--time HH:MM[:SS] | --no-time] [--frame-ms N]
//           [--interval NAME=MS] [--snake-mode smooth|stepped]
//           [--tetris-ghost | --tetris-no-ghost]
//           [--tetris-bleed | --tetris-no-bleed]
//           [--tetris-wipe gb|nes]
//           [--maze-mode 5x5|7x7|8x8] [--maze-7x7-wide none|centered|random]
//           [--maze-flood-all | --maze-no-flood-all]
//           [--transition KIND | --no-transitions]
//           --scene SPEC [--scene SPEC ...]
//
// KIND forces one transition kind: dissolve, wipe, fall, dip (default: random
// like the device); wipe and fall take a direction, where the new picture
// comes from: wipe-left, wipe-top, wipe-right, wipe-bottom, fall-left, ... During a DIP the frame line ends in "@<0..255>", the
// brightness factor.
//
// SPEC is NAME:SECONDS, where NAME is an animation (rain, tetris, snake, ...),
// "blank", or file=PATH: a 16x16 bitmap as 16 integers (decimal or 0x hex,
// one per row, MSB = leftmost pixel), exactly what GET /img/<id> serves.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "esphome/components/obegraensad_panel/canvas.h"
#include "esphome/components/obegraensad_panel/transition.h"
#include "esphome/components/time/real_time_clock.h"
#include "breakout/breakout.h"
#include "cave_flyer/cave_flyer.h"
#include "cube/cube.h"
#include "game_2048/game_2048.h"
#include "invaders/invaders.h"
#include "lava/lava.h"
#include "life/life.h"
#include "matrix_rain/matrix_rain.h"
#include "maze/maze.h"
#include "pong/pong.h"
#include "snake/snake.h"
#include "tetris/tetris.h"

namespace esphome {

static uint32_t g_now = 0;
static uint32_t g_rng = 1;

uint32_t millis() { return g_now; }

uint32_t random_uint32() {  // xorshift32, seeded with --seed
  g_rng ^= g_rng << 13;
  g_rng ^= g_rng >> 17;
  g_rng ^= g_rng << 5;
  return g_rng;
}

}  // namespace esphome

using esphome::obegraensad_panel::Canvas;
using esphome::obegraensad_panel::Transition;

namespace {

struct Anim {
  const char *name;
  bool used;  // appears in a scene: only these are set up and updated
  esphome::Component *component;
  esphome::PollingComponent *polling;  // nullptr: drawn per frame only
  void (*render)(Canvas &);
  uint32_t interval;  // default update interval (ms), as in obegraensad-clock.yaml
  uint32_t next_update;
};

esphome::time::RealTimeClock g_clock;
esphome::matrix_rain::MatrixRain g_rain;
esphome::tetris::Tetris g_tetris;
esphome::snake::SnakeGame g_snake;
esphome::life::Life g_life;
esphome::maze::Maze g_maze;
esphome::cube::Cube g_cube;
esphome::lava::Lava g_lava;
esphome::breakout::Breakout g_breakout;
esphome::pong::Pong g_pong;
esphome::cave_flyer::CaveFlyer g_cave_flyer;
esphome::invaders::SpaceInvaders g_invaders;
esphome::game_2048::Game2048 g_game_2048;

// Intervals as in obegraensad-clock.yaml; override with --interval NAME=MS.
std::vector<Anim> g_anims = {
    {"rain", false, &g_rain, nullptr, [](Canvas &c) { g_rain.render(c); }, 0, 0},
    {"tetris", false, &g_tetris, &g_tetris, [](Canvas &c) { g_tetris.render(c); }, 90, 0},
    {"snake", false, &g_snake, &g_snake, [](Canvas &c) { g_snake.render(c); }, 200, 0},
    {"life", false, &g_life, &g_life, [](Canvas &c) { g_life.render(c); }, 150, 0},
    {"maze", false, &g_maze, &g_maze, [](Canvas &c) { g_maze.render(c); }, 60, 0},
    {"cube", false, &g_cube, nullptr, [](Canvas &c) { g_cube.render(c); }, 0, 0},
    {"lava", false, &g_lava, nullptr, [](Canvas &c) { g_lava.render(c); }, 0, 0},
    {"breakout", false, &g_breakout, nullptr, [](Canvas &c) { g_breakout.render(c); }, 0, 0},
    {"pong", false, &g_pong, nullptr, [](Canvas &c) { g_pong.render(c); }, 0, 0},
    {"cave_flyer", false, &g_cave_flyer, nullptr, [](Canvas &c) { g_cave_flyer.render(c); }, 0, 0},
    {"invaders", false, &g_invaders, nullptr, [](Canvas &c) { g_invaders.render(c); }, 0, 0},
    {"game_2048", false, &g_game_2048, nullptr, [](Canvas &c) { g_game_2048.render(c); }, 0, 0},
};

struct Scene {
  int anim;  // index into g_anims, -1 = static bitmap
  uint16_t rows[16];
  uint32_t ms;
};

[[noreturn]] void die(const char *fmt, const char *arg) {
  fprintf(stderr, "animsim: ");
  fprintf(stderr, fmt, arg);
  fprintf(stderr, "\n");
  exit(2);
}

int find_anim(const std::string &name) {
  for (size_t i = 0; i < g_anims.size(); i++)
    if (name == g_anims[i].name)
      return (int) i;
  return -1;
}

void load_rows(const std::string &path, uint16_t *rows) {
  FILE *f = path == "-" ? stdin : fopen(path.c_str(), "r");
  if (f == nullptr)
    die("cannot open %s", path.c_str());
  for (int i = 0; i < 16; i++) {
    char buf[64];
    if (fscanf(f, "%63s", buf) != 1)
      die("%s: expected 16 rows", path.c_str());
    rows[i] = (uint16_t) strtoul(buf, nullptr, 0);
  }
  if (f != stdin)
    fclose(f);
}

Scene parse_scene(const std::string &spec) {
  size_t colon = spec.rfind(':');
  if (colon == std::string::npos)
    die("scene needs NAME:SECONDS, got %s", spec.c_str());
  std::string name = spec.substr(0, colon);
  Scene s{};
  s.ms = (uint32_t) (atof(spec.c_str() + colon + 1) * 1000.0);
  if (name.rfind("file=", 0) == 0) {
    s.anim = -1;
    load_rows(name.substr(5), s.rows);
  } else if (name == "blank") {
    s.anim = -1;
  } else {
    s.anim = find_anim(name);
    if (s.anim < 0)
      die("unknown animation %s (see g_anims in sim/host/main.cpp; blank, file=PATH)", name.c_str());
    g_anims[s.anim].used = true;
  }
  return s;
}

int32_t parse_time(const char *arg) {
  int h = 0, m = 0, sec = 0;
  if (sscanf(arg, "%d:%d:%d", &h, &m, &sec) < 2)
    die("--time needs HH:MM[:SS], got %s", arg);
  return h * 3600 + m * 60 + sec;
}

}  // namespace

int main(int argc, char **argv) {
  std::vector<Scene> scenes;
  uint32_t seed = 1;
  uint32_t frame_ms = 16;
  bool transitions = true;
  int forced_kind = -1;
  int forced_dir = -1;  // -1: as at random
  int32_t start = parse_time("12:34:00");
  for (auto &a : g_anims)
    if (a.polling != nullptr)
      a.polling->set_update_interval(a.interval);

  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto value = [&]() -> const char * {
      if (i + 1 >= argc)
        die("%s needs a value", a.c_str());
      return argv[++i];
    };
    if (a == "--scene") {
      scenes.push_back(parse_scene(value()));
    } else if (a == "--seed") {
      seed = (uint32_t) strtoul(value(), nullptr, 0);
    } else if (a == "--time") {
      start = parse_time(value());
    } else if (a == "--no-time") {
      start = -1;
    } else if (a == "--no-transitions") {
      transitions = false;
    } else if (a == "--transition") {
      static const char *const NAMES[] = {"dissolve", "wipe", "fall", "dip"};
      static const char *const DIRS[] = {"left", "top", "right", "bottom"};
      std::string v = value();
      std::string kind = v, dir;
      size_t dash = v.find('-');
      if (dash != std::string::npos) {
        kind = v.substr(0, dash);
        dir = v.substr(dash + 1);
      }
      for (int k = 0; k < 4; k++)
        if (kind == NAMES[k])
          forced_kind = k + 1;  // Transition::Kind, NONE = 0
      for (int d = 0; d < 4; d++)
        if (dir == DIRS[d])
          forced_dir = d;
      const bool directed = forced_kind == 2 || forced_kind == 3;
      if (forced_kind < 0 || (!dir.empty() && (!directed || forced_dir < 0)))
        die("--transition needs dissolve, wipe[-DIR], fall[-DIR] or dip (DIR: left, top, right, bottom), got %s",
            v.c_str());
    } else if (a == "--frame-ms") {
      frame_ms = (uint32_t) atoi(value());
    } else if (a == "--interval") {
      std::string v = value();
      size_t eq = v.find('=');
      int idx = eq == std::string::npos ? -1 : find_anim(v.substr(0, eq));
      if (idx < 0 || g_anims[idx].polling == nullptr)
        die("--interval needs NAME=MS for a polling animation, got %s", v.c_str());
      g_anims[idx].polling->set_update_interval((uint32_t) atoi(v.c_str() + eq + 1));
    } else if (a == "--snake-mode") {
      std::string v = value();
      if (v == "smooth") {
        g_snake.set_smooth(true);
      } else if (v == "stepped") {
        g_snake.set_smooth(false);
      } else {
        die("--snake-mode needs smooth or stepped, got %s", v.c_str());
      }
    } else if (a == "--maze-mode") {
      std::string v = value();
      if (v == "5x5") {
        g_maze.set_mode(esphome::maze::Maze::Mode::WIDE_5X5);
      } else if (v == "7x7") {
        g_maze.set_mode(esphome::maze::Maze::Mode::DENSE_7X7);
      } else if (v == "8x8") {
        g_maze.set_mode(esphome::maze::Maze::Mode::DENSE_8X8);
      } else {
        die("--maze-mode needs 5x5, 7x7 or 8x8, got %s", v.c_str());
      }
    } else if (a == "--maze-7x7-wide") {
      std::string v = value();
      if (v == "none") {
        g_maze.set_wide_7x7(esphome::maze::Maze::Wide7x7::NONE);
      } else if (v == "centered") {
        g_maze.set_wide_7x7(esphome::maze::Maze::Wide7x7::CENTERED);
      } else if (v == "random") {
        g_maze.set_wide_7x7(esphome::maze::Maze::Wide7x7::RANDOM);
      } else {
        die("--maze-7x7-wide needs none, centered or random, got %s", v.c_str());
      }
    } else if (a == "--maze-flood-all") {
      g_maze.set_flood_all(true);
    } else if (a == "--maze-no-flood-all") {
      g_maze.set_flood_all(false);
    } else if (a == "--tetris-ghost") {
      g_tetris.set_ghost(true);
    } else if (a == "--tetris-no-ghost") {
      g_tetris.set_ghost(false);
    } else if (a == "--tetris-bleed") {
      g_tetris.set_lock_bleed(true);
    } else if (a == "--tetris-no-bleed") {
      g_tetris.set_lock_bleed(false);
    } else if (a == "--tetris-wipe") {
      std::string v = value();
      if (v == "gb" || v == "game_boy") {
        g_tetris.set_wipe_style(esphome::tetris::Tetris::WipeStyle::GAME_BOY);
      } else if (v == "nes") {
        g_tetris.set_wipe_style(esphome::tetris::Tetris::WipeStyle::NES);
      } else {
        die("--tetris-wipe needs gb or nes, got %s", v.c_str());
      }
    } else {
      die("unknown argument %s", a.c_str());
    }
  }
  if (scenes.empty())
    die("%s", "nothing to show: give at least one --scene");
  if (frame_ms == 0)
    die("%s", "--frame-ms must be > 0");

  esphome::g_rng = seed != 0 ? seed : 1;
  g_clock.set_start(start);
  g_rain.set_time(&g_clock);
  g_life.set_time(&g_clock);
  // Only the animations that are shown get set up and updated. They share
  // random_uint32(), so this keeps an animation's output independent of
  // which other animations exist (sim/golden.sh relies on that).
  for (auto &a : g_anims) {
    if (!a.used)
      continue;
    a.component->setup();
    if (a.polling != nullptr)
      a.next_update = a.polling->get_update_interval();
  }

  printf("#obeg v1 size=16 planes=%d frame_ms=%u seed=%u\n", Canvas::PLANES, frame_ms, seed);
  uint32_t scene_start = 0;
  Canvas shown{};
  Transition transition;
  bool first = true;
  for (const Scene &scene : scenes) {
    bool changed = !first;  // the panel starts a transition on every scene change
    first = false;
    for (uint32_t t = scene_start; t < scene_start + scene.ms; t++) {
      esphome::g_now = t;
      for (auto &a : g_anims) {
        if (!a.used || a.polling == nullptr || t < a.next_update)
          continue;
        a.polling->update();
        a.next_update += a.polling->get_update_interval();
      }
      if (t % frame_ms != 0)
        continue;
      Canvas screen;
      if (scene.anim >= 0) {
        g_anims[scene.anim].render(screen);
      } else {
        screen.load_rows(scene.rows);
      }
      if (changed && transitions) {
        uint32_t r = esphome::random_uint32();
        if (forced_kind > 0 && forced_dir >= 0) {
          transition.start(shown, t, r, (Transition::Kind) forced_kind, (uint8_t) forced_dir);
        } else if (forced_kind > 0) {
          transition.start(shown, t, r, (Transition::Kind) forced_kind);
        } else {
          transition.start(shown, t, r);
        }
      }
      changed = false;
      float brightness = transition.active() ? transition.apply(screen, t) : 1.0f;
      shown = screen;
      printf("%u", t);
      for (int p = 0; p < Canvas::PLANES; p++) {
        if (p > 0)
          printf(" |");
        for (uint16_t row : screen.plane[p])
          printf(" %04x", row);
      }
      if (brightness < 1.0f)
        printf(" @%d", (int) (brightness * 255.0f + 0.5f));
      printf("\n");
    }
    scene_start += scene.ms;
  }
  return 0;
}
