# CLAUDE.md

Project **clock-server**: ESPHome firmware for an IKEA Obegränsad 16×16 LED panel on a Wemos D1 Mini (ESP8266), plus the Cloudflare Worker that tells it what to show (`worker/`) and a local climate service (`climate/`). Product vision and roadmap: `VISION.md`. User-facing docs: `README.md`.

## Layout (the repo root is the ESPHome config dir)

- `common.yaml`: the shared base for both devices (board, network/OTA/web stack, panel wiring, brightness stack), pulled in with `packages: base: !include common.yaml`
- `obegraensad-clock.yaml`: the main device config (node `obegraensad-clock`); on top of the base it polls the Worker and shows images/animations. The device is on DHCP and found via mDNS (`obegraensad-clock.local`); no `use_address`
- `obegraensad-simple.yaml`: minimal second device (node `obegraensad-simple`), clock only, no Worker/images
- `components/obegraensad_panel/`: the display driver (`display.py`, `obegraensad_panel.{h,cpp}`) plus three ESPHome-free parts the simulator shares: `canvas.h` (the logical 16x16 picture everything draws into: rows, MSB = leftmost, `PLANES` bit planes of brightness), `panel_map.h` (LED mapping, rotation permutation, canvas -> frame) and `transition.{h,cpp}` (scene transitions: dissolve, wipe, fall, brightness dip, picked at random). The display lambda calls `id(panel).set_scene(key)` each frame; a key change starts a transition from the picture last shown. The panel also owns the brightness: the brightness number calls `id(panel).set_brightness(0..1)`, the panel writes it to `brightness_output` (so both device displays need `id: panel` and `brightness_output: matrix_brightness`)
- `components/tetris/`: self-playing Tetris (image 9) as a `PollingComponent`; `update_interval` = one tick (rotate, slide or fall a row), the display lambda calls `id(demo_tetris).render(canvas)`. All seven tetrominoes from a shuffled 7-bag; the AI scores every reachable placement (lines, height, holes, bumpiness) plus random `NOISE`, which sets how long games last
- There is no `images.h` any more: the static bitmaps live in the Worker (`GET /img/<id>`), every animation is its own component; the old C arrays and animations are in git history
- `components/snake/`: self-playing Snake (image 10) as a `PollingComponent`; `update_interval` = one move, the display lambda calls `id(demo_snake).render(canvas)`. Bitboard (`uint16_t` per row); a move is safe if the head can still reach the tail afterwards, among safe moves it takes the shortest real path (BFS) to the food; host stats: mean length ~104 of 128, ~8 % of games reach `WIN_LEN`
- `components/matrix_rain/`: the matrix rain animation (image 8) as its own component (`matrix_rain: id: rain, time_id: ntp_time`); the display lambda calls `id(rain).render(canvas)`. Glyphs written by falling heads fade per cell at random thresholds (no temporal dithering), density swells over a 30 s cycle, and from 12 to 22 s of each cycle the time (3x5 digits) is held on a wiped plate. Restarts from dark after >1 s without `render()`
- `components/life/`: Conway's Game of Life (image 13, `id: game_of_life`; the id `life` clashes with an ESPHome integration name) as a `PollingComponent`, one generation per `update_interval`; torus bitboard, bit-sliced neighbour count. Every new minute the time (3x5 digits from `obegraensad_panel/digits.h`) seeds the board; otherwise it cycles classic starts. A ring of 8 board hashes detects still lifes and oscillators (period ≤ 8), `MAX_GENERATIONS` ends endless glider runs
- `components/maze/`: maze (image 14, `id: demo_maze`): 8x8 cells on 15x15 pixels, recursive-backtracker carving, BFS flood from the top left, solution traced back, fade, repeat. Only corridors are lit (≤ 127 LEDs)
- `components/cube/`: rotating wireframe cube (image 15, `id: demo_cube`), a plain `Component` timed by `millis()`; hidden edges are drawn at a low level (dark today). Uses its own sine on integer phases: newlib's `sinf`/`cosf` pull in ~1 KB of range-reduction tables, and on the ESP8266 `.rodata` sits in RAM. Keep big constant tables and string literals out of new components for the same reason
- `components/worker_sync/`: non-blocking Worker sync (see Remote image source)
- `sim/`: host simulator (see `sim/README.md`). `animsim` builds the real animation sources against ESPHome stubs and writes a frame stream (time + 16 hex rows per line); `sources.py` makes frames from Worker bitmaps and the clock face; `view.py` plays them in the terminal or writes GIF/PNG. `sim/golden.sh` checks 60 s of each animation against `sim/golden.txt`: a refactoring that should not change the picture must keep those hashes. Try animation changes here before flashing
- `worker/`: Cloudflare Worker `clock-server` (control page, pixel editor, `/state`, `/img/<id>`). Own docs in `worker/CLAUDE.md`. Deploy: `cd worker && npx wrangler deploy` (no need to ask; run the tests and commit first); tests: `cd worker && npx vitest run`
- `climate/`: Go service `panel-climate` (user systemd unit, linked from here) that reads two SwitchBot meters (living room E0:A3:40:DB:F7:3C = dot 1 bottom left, freezer D7:35:34:35:17:7E = dot 2) via BlueZ D-Bus every 5 min and shows temp/humidity as drawing 12 for 1 min every 15 min, alternating every 15 s, then restores the previous state. Missing value = `--`, value older than 1 h = dot bottom right. A meter connected to the SwitchBot app (sync) stops advertising meanwhile. `systemctl --user reload panel-climate` = show now. Rebuild: `cd climate && go build -o panel-climate .`
- `secrets.yaml` (gitignored; template in `secrets.yaml.example`), `.esphome/` (build cache), `.device-builder*` (Device Builder state, gitignored)
- `.env/`: Python venv (uv) with `esphome`. It has absolute paths: after moving the repo, recreate it (`uv venv .env --python 3.12` + `uv pip install esphome==<version>`; ESPHome ≥ 2026.11 needs Python ≥ 3.12)

The YAML loads the component from the local path (`external_components: source: {type: local, path: components}`), so driver edits need no push. Don't reintroduce a `github://` source for this device.

## Commands

Flashing the panel and deploying the Worker need no confirmation, but always commit first, so what runs on the device/Worker matches a commit.

```bash
.env/bin/esphome config  obegraensad-clock.yaml   # validate
.env/bin/esphome compile obegraensad-clock.yaml   # build (~1 min cold)
.env/bin/esphome run     obegraensad-clock.yaml   # build + OTA flash (no need to ask; commit first)
```

The Device Builder is not installed as a service right now; run it against the repo root with `esphome-device-builder .`. Its version history is disabled in `.device-builder-preferences.json` on purpose; otherwise it would commit into this repo.

## Driver invariants

- The LED mapping (`LOOKUP_TOP`/`LOOKUP_BOTTOM` + `led_index()`) and the shift-out order must stay bit-exact: LED `i` lives at `frame_[i % 16]`, bit `i / 16`; words go out in order, LSB first, then a latch pulse. Getting this wrong scrambles the image.
- Everything is drawn in logical coordinates into the canvas `screen_`: `set_rotation()` is overridden so the ESPHome base class keeps rotation 0, and the display rotation lives only in the permutation built once in `setup()` (`build_perm()` in `panel_map.h`), which turns the canvas into the frame. Its transform must mirror `DisplayBuffer::draw_pixel_at()`. A throwaway host test (Dec 2026) checked the canvas -> permutation -> frame path bit-exact against the old path (base-class rotation -> `led_index()` per pixel) for all four rotations with random on/off draw sequences, and failed on a deliberate bug; rebuild such a test for changes here.
- Grey levels (BCM) are prepared, not built: animations draw with brightness levels (`Canvas::set(x, y, level)`), the canvas has `PLANES` bit planes (1 today: lit from level 128). BCM would raise `PLANES` and shift out the planes with weighted on-times in `update()` (and probably time the OE/PWM pin, which the panel already owns); the animations and transitions would not change.
- The Nov 2026 rewrite was checked by a throwaway host test that recorded every pin write of the old Adafruit-based driver and the new one. For further driver changes, rebuild such a test against `git show 12d993d^:components/obegraensad_panel/obegraensad-driver.cpp` (stub `Arduino.h`/`Adafruit_GFX.h` and the ESPHome headers), and check that it fails on a deliberate bug.
- The shift-out uses `ISRInternalGPIOPin` (direct register writes). `InternalGPIOPin::digital_write` on the ESP8266 goes through Arduino `digitalWrite` (with waveform/PWM checks), so keep it out of the hot loop. Keep the 1 µs clock/latch pulses unless tested on hardware.
- Animations draw into the canvas only from `render()`; Tetris, Snake and the other games pause their `update()` when they were not rendered for 1 s, and continue where they stopped.
- Frames are sent on every update (currently 33 ms) on purpose, so a glitched frame is fixed right away. Don't add "skip unchanged frames" without a periodic resend.
- No `lib_deps`. Adafruit GFX/BusIO/Wire/SPI were removed; ESPAsyncTCP comes in via `web_server`.

## Hardware / ESP8266 constraints

- Pins: latch GPIO12, clock GPIO4, data GPIO5, button GPIO13 (input, pullup, inverted), brightness PWM GPIO14 (inverted, `esp8266_pwm`).
- Hardware SPI on the ESP8266 only works with clock GPIO14 and data GPIO13, and `SPI.begin()` also claims GPIO12. Switching to SPI means rewiring (latch → e.g. GPIO15, button/PWM → GPIO4/5). ESPHome software SPI is slower than the current direct writes. On an ESP32 any pins work.
- Nothing may block the main loop: the display updates every 33 ms and the animations are timed by it. ESPHome's `http_request` blocks for the whole request on the ESP8266 (measured 119 ms per poll, 1062 ms on a timeout, every 5 s), so the Worker sync is `components/worker_sync` (ESPAsyncTCP, callbacks only set flags, `loop()` does the work). Don't bring `http_request` back for the panel. Plain HTTP only: TLS on the ESP8266 is synchronous (a BearSSL handshake tripped the Soft WDT) and async TLS isn't viable there. One request at a time (heap). Earlier, with `http_request`, starting a request inside another's `on_response` caused a watchdog crash.
- Image 11 (all white) is disabled: WiFi dropped while it was shown, probably from LED current draw (unverified).

## Remote image source

Cloudflare Worker `https://clock-server.mikezter.workers.dev`: `GET /state` → image index (polled every 2 s; 0 = clock, 1..`max_img` = image), `GET /img/<id>` → 16 newline-separated `uint16_t` rows (MSB = leftmost pixel) for ids 1..7 (library bitmaps from `worker/src/IMAGES.js`) and 12 (free drawing; same data as `GET /custom`), 404 otherwise; ids 8..10 and 13..15 are firmware animations and need no fetch, 11 (all white) is disabled. `POST /reset` → clear when dismissed on the panel. The Worker code lives in `worker/` (`cd worker && npx wrangler deploy`); its state lives in a SQLite Durable Object `Panel` (strongly consistent, works on Workers Free), not KV.

`worker_sync` (YAML `id: worker`) polls `/state` every 2 s (`poll_interval`: each poll is one Worker request and one Durable Object request, 43,200/day each of the 100,000/day on Workers Free; 1 s would leave only ~13,600 for everything else, and over the limit Cloudflare answers Error 1027 until midnight UTC; for instant reactions long-polling on `/state` is the next step); only if that names a bitmap it does not have yet (or a new revision of image 12) it fetches `/img/<id>`, retried up to twice 300 ms apart (timeout 3 s; it blocks nothing). `dismiss()` (panel button, "Back to Clock") shows the clock at once and sends `POST /reset` (up to 3 tries); `/state` answers already in flight are dropped via an epoch counter. The host is resolved with lwIP's async DNS and cached (refreshed every 10 min or after 3 failures): an `AsyncClient` must never be deleted while its own DNS lookup is pending, and its destructor calls the disconnect handler synchronously, so `teardown_()` detaches all handlers first. The HTTP parsing (`http_response.h`) is ESPHome-free and was host-tested against captured Worker responses. Until a bitmap arrives, the previous image/clock stays. The display lambda reads `id(worker).showing()/image()/rows()/scene()`. Only the currently shown bitmap is held in RAM; a cache of the last ~5 is a planned next step.

## Git

- `origin` = `mikezter/clock-server` (not a fork). Until Nov 2026 the firmware lived in `mikezter/esphome-ikea-led-matrix` (a fork of `phiten/...`, now archived) and the Worker in its own `clock-server` repo; both histories were merged, the Worker's rewritten into `worker/`. Upstream `phiten/...` is fully merged and inactive. The `sascha-hemi` fork is deleted (404). `allenporter`'s fork only has the Frekvens driver. Nothing to pull from any of them.
- The Frekvens component was removed from this repo; recover it from history if ever needed.
