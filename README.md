# clock-server

256 pixels. Three wires. One message.

Turns the IKEA **Obegränsad** 16×16 LED wall panel into a network-connected pixel display: an ESP8266 running ESPHome shows the time, and a small Cloudflare Worker tells it when to show something else instead: an image, an animation, a drawing, or the temperature at home.

```
[ phone / browser ] ──POST──▶ [ Cloudflare Worker ] ◀──poll every 2 s── [ panel (ESP8266) ]
[ panel-climate   ] ──POST──▶        (state in a Durable Object)
```

The panel only makes outbound requests, so it works behind NAT without a broker or open ports.

## What's in the repo

| Path | What |
|------|------|
| `obegraensad-clock.yaml` | Main device: clock + whatever the Worker asks for |
| `obegraensad-simple.yaml` | Minimal second device: clock and dimming only, no network services |
| `components/obegraensad_panel/` | Native ESPHome display driver for the panel: logical canvas, rotation, scene transitions (dissolve, wipe, fall, brightness dip), brightness |
| `components/matrix_rain/` | Matrix code rain animation as its own ESPHome component; shows the time every 30 s |
| `components/snake/` | Playable & self-playing Snake (reverts to AI after 5 s idle): 2-step turn queue in manual play, 70% tail fade, default `smooth` mode (sub-pixel BCM glide + breathing food) or `stepped`, switchable via YAML `mode:` and the `"Snake Smooth"` UI toggle |
| `components/tetris/` | Playable & self-playing Tetris (reverts to AI after 5 s idle): bright active block over light-gray brick wall, settling fade + optional lock-bleed diffusion, optional landing shadow, selectable Game Boy vs NES line clear |
| `components/game_input/` | Non-blocking lwIP UDP controller receiver (port 4210, `obegraensad-clock.yaml` only) routing Bluetooth DS4 input to all 7 playable games and game selection |
| `components/{breakout,pong,cave_flyer,invaders,game_2048}/` | Five additional playable & self-playing 10-bit BCM games (images 18–22): Breakout, Pong (1P vs AI or 2P on one DS4), Cave Flyer, Space Invaders, and 2048; each reverts to AI after 5 s idle |
| `components/life/` | Conway's Game of Life; every new minute the time seeds the board and decays into life |
| `components/maze/` | A maze carves itself, gets flooded by a BCM light-wave from the entrance and solved from start to finish; unified lit-wall style with YAML options `mode: 8x8` (default, 1 px corridors with Top+Right outer walls) | `7x7` (`wide_7x7: none|centered|random`) | `5x5` (2 px corridors) and `flood_all: true` (default) / `false` |
| `components/cube/` | Rotating wireframe cube with hidden edges removed |
| `components/lava/` | Slowly morphing metaballs |
| `components/worker_sync/` | Non-blocking polling of the Worker |
| `sim/` | Host simulator: runs the animations on the PC, terminal/GIF output (`sim/README.md`) |
| `worker/` | Cloudflare Worker: control page, pixel editor, image library, panel state |
| `climate/` | Go service that shows SwitchBot temperature/humidity on the panel |
| `gamepad/` | Go service (`panel-gamepad`) bridging a paired Bluetooth DualShock 4 to Tetris and Snake over LAN UDP |
| `build.sh` | `esphome` wrapper with a shared build cache |
| `docs/` | Hardware reference, porting guide, origins and sources, blog posts, logs |

## What the panel shows

Image ids, as returned by the Worker's `GET /state`:

| Id | Content | Lives in |
|----|---------|----------|
| 0 | Clock (NTP, Europe/Berlin) | firmware |
| 1–7 | Test pattern, smiley, heart, cloud, sun, lightning, battery | Worker (`worker/src/IMAGES.js`) |
| 8–10 | Matrix rain, Tetris, snake | firmware (`components/matrix_rain/`, `tetris/`, `snake/`) |
| 11 | All white (disabled) | — |
| 12 | Free drawing from the pixel editor | Worker (Durable Object) |
| 13–15 | Game of Life, maze, cube | firmware (`components/life/`, `maze/`, `cube/`) |
| 16 | Current weather ("Weather now" on the control page, drawn by the Worker from Open-Meteo) | Worker (Durable Object) |
| 17 | Lava (organic morphing metaballs) | firmware (`components/lava/`) |
| 18–22 | Breakout, Pong (1P/2P), Cave Flyer, Space Invaders, 2048 (playable via BT DS4, 5 s AI takeover) | firmware (`components/breakout/`, `pong/`, `cave_flyer/`, `invaders/`, `game_2048/`) |
| 17 | Lava | firmware (`components/lava/`) |

Bitmaps are fetched on demand from `GET /img/<id>` (16 lines, one `uint16_t` per row, MSB = leftmost pixel; a drawing with greys adds a line with 256 levels). New library images therefore only need a Worker deploy, no reflash. The panel keeps only the current bitmap in RAM; images 12 and 16 are refetched when their revision changes.

Images expire on the Worker (TTL), then the panel goes back to the clock.

## Hardware

- IKEA Obegränsad
- Wemos D1 Mini (ESP8266)
- `5V`, `G` and four signal wires to the panel's pads, plus one to the button:

| Panel signal | GPIO | Wemos D1 Mini | |
|--------------|------|---------------|---|
| Latch (`CLA`) | 12 | `D6` | frame commit (kept free of MISO via direct HSPI regs) |
| Clock (`CLK`) | 14 | `D5` | HSPI SCLK (8 MHz) |
| Data (`IN`) | 13 | `D7` | HSPI MOSI |
| Enable / brightness (`EN`) | 5 | `D1` | output enable, active low; timed by the driver |
| Button | 4 | `D2` | input, pull-up, inverted |

The LEDs sit 20 mm apart horizontally and 30 mm vertically, so bitmaps are drawn squat. The pixel editor previews with the real spacing.

Photos, logic levels, driver chips and fault finding: [docs/hardware.md](docs/hardware.md).

## Firmware

Requires ESPHome ≥ 2025.11.0. The repo root is the ESPHome config directory.

```bash
cp secrets.yaml.example secrets.yaml      # WiFi + fallback hotspot password
esphome run obegraensad-clock.yaml        # or ./build.sh run obegraensad-clock.yaml
```

The Worker URL (`clock-server.mikezter.workers.dev`) is hardcoded in `obegraensad-clock.yaml`; change it if you deploy your own. Polling uses plain HTTP on purpose: TLS handshakes tripped the ESP8266's watchdog.

**Button:** while an image is shown, it dismisses it (back to the clock, `POST /reset`). On the clock it steps the brightness: off → 5 → 20 → 45 → 75 → 100%.

**Home Assistant / web UI** (`http://<device-ip>`): brightness slider (0–100%), on/off switch, `"Snake Smooth"` switch, `"Snake Step"` slider (50–700 ms, default 200 ms), `"Tetris Shadow"` switch, `"Tetris Lock Bleed"` switch, `"Tetris Line Clear"` select (`Game Boy` / `NES`), "Dimmstufe weiter" and "Back to Clock" buttons, free-heap sensor. OTA works as usual.

To use just the driver in your own config:

```yaml
external_components:
  - source: github://mikezter/clock-server@master
    components: [ obegraensad_panel ]

display:
  - platform: obegraensad_panel
    id: panel
    rotation: 90
    latch_pin: 12
    clock_pin: 14
    data_pin: 13
    spi: true
    spi_frequency: 8MHz
    bcm: true
    oe_pin: 5
    bcm_preset: 10bit_60fps
    tone_curve: cie1931
    update_interval: 16ms
    lambda: |-
      it.filled_rectangle(4, 4, 8, 8);

# The driver's timer must stop before flash is written.
ota:
  - platform: esphome
    on_begin:
      then:
        - lambda: 'id(panel).stop_bcm();'
```

Set the brightness with `id(panel).set_brightness(0..1)`. `obegraensad-simple.yaml` is a complete minimal example.

## Worker

`worker/` is the Cloudflare Worker `clock-server` (runs on Workers Free):

- `GET /`: control page (buttons for the library images, the animations and back to clock; images show for 60 s). Above them the transition: random, dissolve, wipe, fall or dip, wipe and fall in four directions, the arrow shows where the new picture moves (remembered in the browser; the pixel editor uses it too)
- `GET /draw`: 16×16 pixel editor with the panel's real aspect ratio and 16 grey levels to paint with. "Save" stores the drawing with a name and an icon in the gallery; C arrays can be copied out and pasted in (several at once too)
- `GET /gallery`: the saved drawings; tap one to show it, or edit or delete it
- `POST /set` `{img, ttl, transition?}`, `POST /reset`, `GET /state`, `GET /status` (the same with the time left, as a body for `/set`), `GET /img/<id>`, `GET|POST /custom`
- Transition code: `kind * 4 + direction`, 0 = random; kinds 1 dissolve, 2 wipe, 3 fall, 4 dip; directions (where the new picture comes from) 0 left, 1 top, 2 right, 3 bottom. `/state` then answers `"<img> <rev> <transition>"` (rev 0 except for 12); the way back to the clock is random

State is kept in a SQLite Durable Object (strongly consistent). Details in `worker/AGENTS.md`.

```bash
cd worker
npx vitest run         # tests
npx wrangler deploy
```

## Climate display

`climate/` is `panel-climate`, a small Go service for a Linux box with Bluetooth. It reads a SwitchBot meter (living room) from its BLE advertisements via BlueZ, no pairing, and the weather for Berlin 10243 from [Open-Meteo](https://open-meteo.com/) (no key, one request per show). Every 15 minutes it shows the panel for one minute, switching every 15 s between indoor temperature/humidity and the weather, then restores whatever was shown before.

The weather frame is a pictogram on top (from the WMO weather code; sun or moon by `is_day`) and the current temperature below. A dot right of the number means it will be at least 1 °C warmer (top) or colder (bottom) in 3 hours; it is left out when the number is too wide (`-12°`). Pictograms and the 3×5 font live in `climate/weather-icons.json`, embedded by the Go service and shown on the Worker page `/weather`, where a tap puts any of them on the panel.

It needs no firmware support: the frames are rendered in Go and sent to the Worker as the free drawing (image 12). A dot bottom right means the value is over an hour old, `--` means no reading yet. With several meters (`-sensors a,b`), a dot bottom left says which one. `-weather=false` turns the weather off, `-lat`/`-lon` move it.

```bash
cd climate && go build -o panel-climate .
./panel-climate -print                       # scan + fetch once, print icons and frames, don't touch the panel
./panel-climate -weather-now                 # weather on the panel now for 1 min (-show 5m: longer), then restore
systemctl --user enable --now panel-climate  # unit: climate/panel-climate.service
systemctl --user reload panel-climate        # show now
```

Note: a meter that is connected to the SwitchBot app stops advertising meanwhile.

## Playable Games (Bluetooth DualShock 4)

`gamepad/` is `panel-gamepad`, a pure-Go Linux `evdev` service that auto-detects a paired Sony DualShock 4 (`054c:05c4`/`054c:09cc`) and sends 6-byte UDP packets straight to `obegraensad-clock.local:4210` (`components/game_input/`). Any controller input immediately switches the active game into manual play; after 5 seconds without input, the AI seamlessly resumes from the current board state.

- **Global:** `L1` = Tetris, `R1` = Snake, `L2` = previous game, `R2` / `Share` = next game (cycles all 7 playable games with instant UDP + async Worker `POST /set` `ttl: 0`), `PS` = Back to Clock.
- **Tetris (9):** D-pad / Left Stick = move (DAS/ARR) & soft drop, `Cross` = rotate CW, `Triangle` = rotate CCW (with wall kicks), `Square` / `Up` = hard drop, `Options` = restart.
- **Snake (10):** D-pad / Left Stick = steer (2-step turn queue, 180° reversals ignored), `Options` = restart.
- **Breakout (18):** D-pad / Left Stick L/R = slide paddle, `Cross` / `Up` = launch ball, `Options` = restart.
- **Pong (19):** D-pad / Left Stick U/D = Player 1 (left paddle), **Right Stick U/D = Player 2** (right paddle, independent 5 s AI timer for instant 1P or 2P on one DS4), `Cross` = quick serve, `Options` = restart.
- **Cave Flyer (20):** `Cross` / `Up` = flap, `Options` = restart.
- **Space Invaders (21):** D-pad / Left Stick L/R = move ship, `Cross` / `Up` = fire laser, `Options` = restart.
- **2048 (22):** D-pad / Left Stick = slide tiles, `Options` = restart.

```bash
cd gamepad && go test ./... && go build -o panel-gamepad .
systemctl --user enable --now panel-gamepad  # unit: gamepad/panel-gamepad.service
```

## The driver

`components/obegraensad_panel` is a native ESPHome display driver without external libraries. Every LED can show 1,024 brightness levels, although the panel's chips only know on and off:

- **Hardware SPI** sends all 256 bits in 32 µs (8 MHz). Bit-banging took 770 µs.
- **Binary code modulation** shows ten bit planes of different length, about 213 times per second, timed by a hardware timer.
- **No flicker from the 3.3 V signals:** the LEDs are off while bits are shifted, so no level shifter is needed.
- **CIE 1931 tone curve:** animations work with perceived brightness.

How it came about: [part 1, the transfer](docs/blog/part-1-quiet-rail.md) and [part 2, grey levels](docs/blog/part-2-grey-levels.md). Timing, presets and rules for changes: [NOTES.md](components/obegraensad_panel/NOTES.md). Other panels, e.g. the FREKVENS: [docs/porting.md](docs/porting.md).

## Known limitations

- **Never block the main loop:** the Worker sync is the non-blocking `components/worker_sync` (ESPAsyncTCP), not ESPHome's `http_request`, which waits inside the main loop and froze the animations on every poll. One HTTP request at a time (heap).
- **No auth yet:** `/set` can be gated by an optional `TOKEN` secret (`X-Token` header), currently unused.
- **Polling, not push:** up to 2 s delay (~1 s on average). MQTT remains an option for push and many panels; see `VISION.md`.

## Origins and credits

The firmware began as a fork of [phiten/esphome-ikea-led-matrix](https://github.com/phiten/esphome-ikea-led-matrix), an ESPHome component. The line before and after it:

1. [frumperino/FrekvensPanel](https://github.com/frumperino/FrekvensPanel): Arduino library for the FREKVENS
2. [prashnts](https://github.com/prashnts/esphome-frekvens-panel) (Prashant Sinha): made it an ESPHome component; [Palakis](https://github.com/Palakis/esphome-frekvens-panel) (Stéphane Lepin) updated it
3. [phiten](https://github.com/phiten/esphome-ikea-led-matrix): added the OBEGRÄNSAD, with thanks to [SpeckiJ](https://github.com/SpeckiJ/esphome-ikea-led-matrix); later fixes by Sascha Seidel and Markus Langer
4. This repository: driver rewritten in Nov 2026, the FREKVENS part dropped. phiten's LED table is still in use.

In Nov 2026 the firmware repository (`mikezter/esphome-ikea-led-matrix`, archived) and the Worker repository were merged here, with both histories kept. [ph1p/ikea-led-obegraensad](https://github.com/ph1p/ikea-led-obegraensad) is an independent project and not an ancestor.

Comparison with other drivers and all sources: [docs/prior-art.md](docs/prior-art.md). Font: 04B_03 by Yuji Oshimoto.

Product idea: [VISION.md](VISION.md). Open tasks: [TODO.md](TODO.md).
