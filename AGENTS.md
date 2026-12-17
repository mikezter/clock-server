# clock-server

ESPHome firmware for an IKEA OBEGRÄNSAD 16×16 LED panel on a Wemos D1 Mini (ESP8266), the Cloudflare Worker that tells it what to show, and a local climate service. User docs and image ids: `README.md`. Product idea: `VISION.md`. Open tasks only: `TODO.md`. Machine and network context lives outside the repo in `~/werkstatt` (card `projekte/clock-server.md`).

Load only what the task needs: this file, then the one note for the folder you touch.

## Layout (the repo root is the ESPHome config dir)

- `common.yaml`: shared base for both devices (board, network/OTA/web, panel wiring, brightness), pulled in via `packages: base: !include common.yaml`
- `obegraensad-clock.yaml`: main device (node `obegraensad-clock`): clock plus whatever the Worker asks for. `obegraensad-simple.yaml`: second device, clock and dimming only
- `components/obegraensad_panel/`: display driver, canvas, LED mapping, scene transitions, brightness. **Read `NOTES.md` there before changing it** (bit-exact invariants, pins)
- `components/worker_sync/`: non-blocking Worker polling over ESPAsyncTCP. **Read `NOTES.md` there before changing it** (WDT history, request budget)
- `components/game_input/`: non-blocking lwIP raw UDP receiver on port 4210 (`obegraensad-clock.yaml` only, not in `common.yaml`) routing desktop DS4 input to all 7 playable games + `WorkerSync`. **Read `NOTES.md` there before changing it**
- `components/{tetris,snake,matrix_rain,life,maze,cube,lava,breakout,pong,cave_flyer,invaders,game_2048}/`: one animation/game each; static bitmaps live in the Worker, there is no `images.h` any more (images 9, 10, 8, 13, 14, 15, 17, 18–22). The header comment of each `.h` explains the rules; the display lambda in `obegraensad-clock.yaml` calls `id(<component id>).render(canvas)`. `life` uses `id: game_of_life` (the id `life` clashes with an ESPHome integration). All 7 games (`tetris`, `snake`, `breakout`, `pong`, `cave_flyer`, `invaders`, `game_2048`) support playable manual mode with 5 s auto-AI takeover (`on_input()`); `breakout..game_2048` are declared in `obegraensad-clock.yaml` only (not `common.yaml`).
- `sim/`: host simulator (C++ `animsim` from the real components, Go tools `sources`/`view`; `make -C sim` and `make -C sim test`) and golden test (`sim/README.md`). Try animation changes here before flashing
- `worker/`: Cloudflare Worker `clock-server` (control page, pixel editor, `/state`, `/img/<id>`, Durable Object state). Read `worker/AGENTS.md`
- `climate/`: Go service `panel-climate` (desktop user unit, symlinked from `climate/panel-climate.service`): SwitchBot temp/humidity and Open-Meteo weather as drawing 12 every 15 min. README "Climate display"; meter MAC in `main.go`, weather in `weather.go`, pictograms + font in `weather-icons.json` (shared with the Worker page `/weather`)
- `gamepad/`: Go service `panel-gamepad` (desktop user unit, symlinked from `gamepad/panel-gamepad.service`): Bluetooth DualShock 4 `evdev` bridge to `obegraensad-clock.local:4210` (UDP) + Worker sync on L1/R1/L2/R2/Share + Right Stick P2 Pong
- `docs/`: `hardware.md` (wiring, logic levels, chips, fault finding), `porting.md` (other panels), `prior-art.md` (origins, comparison, all sources), `blog/` (two posts for outside readers), `log/` (engineering logs, kept as written), `img/`. Each fact has one home: driver timing and presets only in `components/obegraensad_panel/NOTES.md`; finished tasks leave `TODO.md`
- `build.sh`: `esphome` wrapper with a shared build cache. `.env/`: uv venv with `esphome` (absolute paths: after moving the repo run `uv venv .env --python 3.12` + `uv pip install --python .env/bin/python esphome==<version>`; ESPHome ≥ 2026.11 needs Python ≥ 3.12)
- `secrets.yaml` (gitignored, template `secrets.yaml.example`), `.esphome/` (build cache), `.device-builder*` (gitignored)

The YAML loads components from the local path (`external_components: source: {type: local, path: components}`); don't reintroduce a `github://` source.

## Commands

Flashing the panel and deploying the Worker need no confirmation, but commit first, so what runs matches a commit.

```bash
./build.sh config  obegraensad-clock.yaml   # validate
./build.sh compile obegraensad-clock.yaml   # build (~1 min cold)
./build.sh run     obegraensad-clock.yaml   # build + OTA flash
.env/bin/esphome logs obegraensad-clock.yaml --device obegraensad-clock.local
sim/golden.sh                               # animations unchanged?
cd worker && npx vitest run && npx wrangler deploy
```

Device: DHCP on the FritzBox (192.168.178.27 in Dec 2026), found via mDNS `obegraensad-clock.local` (no `use_address`); web UI on port 80. Decode a crash backtrace with `~/.platformio/packages/toolchain-xtensa/bin/xtensa-lx106-elf-addr2line -pfiaC -e .esphome/build/obegraensad-clock/.pioenvs/obegraensad-clock/firmware.elf <addr…>`. Show an image: `POST /set {"img":N,"ttl":S}` on the Worker (`ttl: 0` = until dismissed). The Device Builder is not a service; run `esphome-device-builder .` (its version history is disabled in `.device-builder-preferences.json` on purpose).

## Rules for the firmware

- Nothing may block the main loop: frames stage every 16 ms (60 fps on `obegraensad-clock`, 33 ms / 30 fps on `obegraensad-simple`) while the Timer1 NMI ISR refreshes BCM planes at ~200 Hz. Animations are timed by `millis()` or their own `update_interval` (never by counting display frames), so changing `bcm_preset` / `display_update_interval` works transparently. No `http_request`, no TLS on the device (details: `components/worker_sync/NOTES.md`).
- BCM presets (`4bit_30fps`..`10bit_60fps`, clock default `10bit_60fps` + `tone_curve: cie1931` + `split_msb: true`) and custom `bcm_planes`/`bcm_lsb_us` overrides are validated at config time in `components/obegraensad_panel/display.py` (flicker floor ≥ 120 Hz, BCM/FPS ratio ≥ 2.5×, NMI cap ≤ 9,000/s). Animations draw purely in perceptual `0..255` space (zero panel guards). Details: `components/obegraensad_panel/NOTES.md`.
- Animations draw only from `render()`; games pause their `update()` after 1 s without `render()` and continue where they stopped.
- Frames are resent every update on purpose (a glitched frame heals at once). Don't skip unchanged frames without a periodic resend.
- Keep big constant tables and string literals out of components: on the ESP8266 `.rodata` sits in RAM (see the sine in `components/cube/cube.cpp`).
- No `lib_deps`; ESPAsyncTCP comes in via `web_server`.

## Git

`origin` = `mikezter/clock-server` (not a fork). Until Nov 2026 the firmware lived in `mikezter/esphome-ikea-led-matrix` (archived fork of `phiten/...`; whole chain in `docs/prior-art.md`, `ph1p` is not part of it) and the Worker in its own repo; both histories are merged here. Nothing to pull from any upstream or fork (`sascha-hemi` is deleted, `allenporter` only has the Frekvens driver). The Frekvens component was removed; recover it from history if needed.
