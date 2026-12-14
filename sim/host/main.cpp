// animsim: runs the panel's animation components on the host and writes the
// frames they draw as a frame stream (see sim/README.md) to stdout.
//
// The components are the real sources from components/, compiled against the
// stub headers in sim/stubs: millis() is a virtual clock, random_uint32() is
// seeded (--seed), so every run is reproducible. Like the device, every
// polling component is updated on its own interval the whole time; once per
// frame (33 ms) the shown scene is drawn into a fresh 16x16 buffer.
//
//   animsim [--seed N] [--time HH:MM[:SS] | --no-time] [--frame-ms N]
//           [--interval NAME=MS] --scene SPEC [--scene SPEC ...]
//
// SPEC is NAME:SECONDS, where NAME is an animation (rain, tetris, snake),
// "blank", or file=PATH: a 16x16 bitmap as 16 integers (decimal or 0x hex,
// one per row, MSB = leftmost pixel), exactly what GET /img/<id> serves.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "esphome/components/display/display.h"
#include "esphome/components/time/real_time_clock.h"
#include "matrix_rain/matrix_rain.h"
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

using esphome::display::Display;

namespace {

struct Anim {
  const char *name;
  esphome::Component *component;
  esphome::PollingComponent *polling;  // nullptr: drawn per frame only
  void (*draw)(Display &);
  uint32_t next_update;
};

esphome::time::RealTimeClock g_clock;
esphome::matrix_rain::MatrixRain g_rain;
esphome::tetris::Tetris g_tetris;
esphome::snake::SnakeGame g_snake;

// Defaults as in obegraensad-clock.yaml; override with --interval NAME=MS.
std::vector<Anim> g_anims = {
    {"rain", &g_rain, nullptr, [](Display &it) { g_rain.draw(it); }, 0},
    {"tetris", &g_tetris, &g_tetris, [](Display &it) { g_tetris.draw(it); }, 0},
    {"snake", &g_snake, &g_snake, [](Display &it) { g_snake.draw(it); }, 0},
};
const uint32_t DEFAULT_INTERVALS[] = {0, 90, 300};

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
      die("unknown animation %s (rain, tetris, snake, blank, file=PATH)", name.c_str());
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
  uint32_t frame_ms = 33;
  int32_t start = parse_time("12:34:00");
  for (size_t i = 0; i < g_anims.size(); i++)
    if (g_anims[i].polling != nullptr)
      g_anims[i].polling->set_update_interval(DEFAULT_INTERVALS[i]);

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
    } else if (a == "--frame-ms") {
      frame_ms = (uint32_t) atoi(value());
    } else if (a == "--interval") {
      std::string v = value();
      size_t eq = v.find('=');
      int idx = eq == std::string::npos ? -1 : find_anim(v.substr(0, eq));
      if (idx < 0 || g_anims[idx].polling == nullptr)
        die("--interval needs NAME=MS for tetris or snake, got %s", v.c_str());
      g_anims[idx].polling->set_update_interval((uint32_t) atoi(v.c_str() + eq + 1));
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
  for (auto &a : g_anims) {
    a.component->setup();
    if (a.polling != nullptr)
      a.next_update = a.polling->get_update_interval();
  }

  printf("#obeg v1 size=16 planes=1 frame_ms=%u seed=%u\n", frame_ms, seed);
  uint32_t scene_start = 0;
  for (const Scene &scene : scenes) {
    for (uint32_t t = scene_start; t < scene_start + scene.ms; t++) {
      esphome::g_now = t;
      for (auto &a : g_anims) {
        if (a.polling == nullptr || t < a.next_update)
          continue;
        a.polling->update();
        a.next_update += a.polling->get_update_interval();
      }
      if (t % frame_ms != 0)
        continue;
      Display it;
      if (scene.anim >= 0) {
        g_anims[scene.anim].draw(it);
      } else {
        memcpy(it.rows, scene.rows, sizeof(it.rows));
      }
      printf("%u", t);
      for (uint16_t row : it.rows)
        printf(" %04x", row);
      printf("\n");
    }
    scene_start += scene.ms;
  }
  return 0;
}
