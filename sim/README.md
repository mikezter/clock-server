# Simulator

Runs the panel's animations on the PC and shows what the panel would show,
without flashing. Everything is connected through one **frame stream**, so it
does not matter where the frames come from: a firmware animation, a Worker
bitmap, the clock face or anything else that writes the format.

```sh
make -C sim                                     # builds sim/build/{animsim,sources,view}
sim/build/animsim --scene tetris:30 | sim/build/view --term
sim/build/animsim --scene rain:40   | sim/build/view --gif /tmp/rain.gif
sim/build/sources img 3 > /tmp/heart.rows        # bitmap 3 from the Worker
sim/build/sources clock 07:45 > /tmp/clock.rows
sim/build/animsim --scene file=/tmp/clock.rows:3 --scene snake:20 --scene file=/tmp/heart.rows:3 \
  | sim/build/view --sheet /tmp/mix.png --every 30
sim/golden.sh                                    # regression check, see below
```

## Frame stream

```
#obeg v1 size=16 planes=1 frame_ms=33 seed=1
0 0300 0180 0000 ... (16 rows)
33 0300 0180 0000 ...
```

One line per frame: the time in ms, then the 16 rows as hex, MSB = leftmost
pixel (the same layout as `GET /img/<id>` and `set_bitmap()`). With
`planes=N > 1` a frame has N groups of 16 rows separated by ` | `, the most
significant brightness bit first; `view` shows them as grey levels. An
optional trailing `@N` (0..255) is the whole panel's brightness factor, e.g.
during a brightness-dip transition.

## Pieces

- `host/`: `animsim` compiles the real `components/*/*.cpp` against the stub
  headers in `stubs/esphome/` (component base classes, virtual
  `millis()`, seeded `random_uint32()`, a clock that starts at `--time`; the
  panel's ESPHome-free `canvas.h`/`transition` come in through a symlink). Like
  the device, every polling animation is updated on its own interval all the
  time (the games pause themselves while not drawn, as on the device); once
  per frame the shown scene is rendered into a canvas, and a scene change
  runs the panel's own transition code (`--transition dissolve|wipe|fall|dip`
  forces a kind, `wipe-left` … `fall-bottom` also its direction, where the new
  picture comes from; `--no-transitions` turns them off). Intervals default to the
  values in `obegraensad-clock.yaml` (`--interval tetris=50` overrides; `--snake-mode smooth|stepped` switches Snake's mode; `--maze-mode 5x5|7x7|8x8`, `--maze-7x7-wide none|centered|random`, and `--maze-flood-all`/`--maze-no-flood-all` configure Maze).
  A new animation: add its directory to `ANIMS` in `host/Makefile` and an
  entry in `g_anims` in `host/main.cpp`.
- `sources/` (Go): bitmaps that are not animations. `img <id>` fetches from
  the Worker, `clock HH:MM` rasterises the clock face like ESPHome's font
  component (FreeType mono: pixel centres inside the outline, `04B03.ttf`
  size 8, placed from the ascender) at the lambda's positions; checked
  bit-exact against FreeType for every HH:MM. `--stream S` writes a frame
  stream instead of 16 rows.
- `view/` (Go): `--term` (live, half-block characters), `--gif`, `--sheet`;
  `--start`/`--end` cut, `--speed` changes the playback rate. Applies sRGB gamma 2.2 so linear BCM grey levels match the real panel.
- The Go tools are one module (`sim/go.mod`, only `golang.org/x/image`) like
  `climate/`; Python stays in the repo for ESPHome alone.
- `golden.sh`: hashes 60 s of each animation (seed 1, 12:34; list in the script) against
  `golden.txt`. A refactoring that should not change the picture must keep the
  hashes; after an intended change run `sim/golden.sh --update` and commit.

The simulator shows the logical picture (no display rotation) and the
LEDs as the firmware decides them, plus the brightness factor of a dip
transition; it does not model the PWM's calibration.
