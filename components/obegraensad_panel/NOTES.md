# obegraensad_panel: notes for changes here

Read before touching the driver, the canvas, the LED mapping or the pins. Entry point for the repo: `../../AGENTS.md`.

## What lives here

- `components/obegraensad_panel/`: the display driver (`display.py`, `obegraensad_panel.{h,cpp}`) plus three ESPHome-free parts the simulator shares: `canvas.h` (the logical 16x16 picture everything draws into: rows, MSB = leftmost, `PLANES` bit planes of brightness), `panel_map.h` (LED mapping, rotation permutation, canvas -> frame) and `transition.{h,cpp}` (scene transitions: dissolve, wipe, fall, brightness dip; wipe and fall in four directions). The display lambda calls `id(panel).set_scene(key, transition)` each frame; a key change starts a transition from the picture last shown: the Worker's transition code (`kind * 4 + direction`, `Transition::start_coded()`), or one picked at random for code 0 (then fall always comes from the top). The panel also owns the brightness: the brightness number calls `id(panel).set_brightness(0..1)`, the panel writes it to `brightness_output` (so both device displays need `id: panel` and `brightness_output: matrix_brightness`)

## Driver invariants

- The LED mapping (`LOOKUP_TOP`/`LOOKUP_BOTTOM` + `led_index()`) and the shift-out order must stay bit-exact: LED `i` lives at `frame_[i % 16]`, bit `i / 16`; words go out in order, LSB first, then a latch pulse. Getting this wrong scrambles the image.
- Everything is drawn in logical coordinates into the canvas `screen_`: `set_rotation()` is overridden so the ESPHome base class keeps rotation 0, and the display rotation lives only in the permutation built once in `setup()` (`build_perm()` in `panel_map.h`), which turns the canvas into the frame. Its transform must mirror `DisplayBuffer::draw_pixel_at()`. A throwaway host test (Dec 2026) checked the canvas -> permutation -> frame path bit-exact against the old path (base-class rotation -> `led_index()` per pixel) for all four rotations with random on/off draw sequences, and failed on a deliberate bug; rebuild such a test for changes here.
- Grey levels (BCM) are prepared, not built: animations draw with brightness levels (`Canvas::set(x, y, level)`), the canvas has `PLANES` bit planes (1 today: lit from level 128). BCM would raise `PLANES` and shift out the planes with weighted on-times in `update()` (and probably time the OE/PWM pin, which the panel already owns); the animations and transitions would not change.
- The Nov 2026 rewrite was checked by a throwaway host test that recorded every pin write of the old Adafruit-based driver and the new one. For further driver changes, rebuild such a test against `git show 12d993d^:components/obegraensad_panel/obegraensad-driver.cpp` (stub `Arduino.h`/`Adafruit_GFX.h` and the ESPHome headers), and check that it fails on a deliberate bug.
- The shift-out uses `ISRInternalGPIOPin` (direct register writes). `InternalGPIOPin::digital_write` on the ESP8266 goes through Arduino `digitalWrite` (with waveform/PWM checks), so keep it out of the hot loop. Keep the 1 µs clock/latch pulses unless tested on hardware.
- Animations draw into the canvas only from `render()`; Tetris, Snake and the other games pause their `update()` when they were not rendered for 1 s, and continue where they stopped.
- Frames are sent on every update (currently 33 ms) on purpose, so a glitched frame is fixed right away. Don't add "skip unchanged frames" without a periodic resend.
- No `lib_deps`. Adafruit GFX/BusIO/Wire/SPI were removed; ESPAsyncTCP comes in via `web_server`.

## Pins and SPI (ESP8266)

- Pins: latch GPIO12, clock GPIO4, data GPIO5, button GPIO13 (input, pullup, inverted), brightness PWM GPIO14 (inverted, `esp8266_pwm`).
- Hardware SPI on the ESP8266 only works with clock GPIO14 and data GPIO13, and `SPI.begin()` also claims GPIO12. Switching to SPI means rewiring (latch → e.g. GPIO15, button/PWM → GPIO4/5). ESPHome software SPI is slower than the current direct writes. On an ESP32 any pins work.
