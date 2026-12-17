# obegraensad_panel: notes for changes here

Read before touching the driver, the canvas, the LED mapping or the pins. Entry point for the repo: `../../AGENTS.md`. This file is the only place for driver timing and presets. Wiring, logic levels and fault finding: `../../docs/hardware.md`. Other panels: `../../docs/porting.md`. How it came about: `../../docs/log/`.

## What lives here

- `display.py`, `obegraensad_panel.{h,cpp}`: the display driver.
- Four parts without ESPHome, shared with the simulator:
  - `canvas.h`: the logical 16x16 picture everything draws into (rows, MSB = leftmost, `PLANES` bit planes).
  - `tone_curve.h`: perceived brightness to duty cycle.
  - `panel_map.h`: LED mapping, rotation permutation, canvas to shift-out words.
  - `transition.{h,cpp}`: scene transitions (dissolve, wipe, fall, brightness dip; wipe and fall in four directions).
- **Scenes:** the display lambda calls `id(panel).set_scene(key, transition)` each frame. A key change starts a transition from the picture last shown: the Worker's code (`kind * 4 + direction`, `Transition::start_coded()`), or a random one for code 0 (then fall always comes from the top).
- **Brightness:** the panel owns it. The brightness number calls `id(panel).set_brightness(0..1)`, so both devices need `id: panel`. With `bcm: true` the ISR applies it through `EN`; without, the panel writes to `brightness_output`.

## Invariants

- The LED mapping (`LOOKUP_TOP`/`LOOKUP_BOTTOM` + `led_index()`) and the shift-out order must stay bit-exact: LED `i` lives at `frame_[i % 16]`, bit `i / 16`; words go out in order, LSB first, then a latch pulse. Getting this wrong scrambles the image.
- Everything is drawn in logical coordinates into `screen_`. `set_rotation()` is overridden so the base class keeps rotation 0; the rotation lives only in the permutation built once in `setup()` (`build_perm()` / `build_hspi_perm()`). Its transform must mirror `DisplayBuffer::draw_pixel_at()`.
- Animations draw only from `render()`, in perceived brightness 0..255. They never deal with planes or curves.
- The picture on the panel is resent all the time, so a wrong bit heals at once: with BCM by the ISR, without by `update()`. Don't skip unchanged frames on the non-BCM path.
- No `lib_deps`. ESPAsyncTCP comes in via `web_server`.

**Host tests.** Two throwaway tests checked earlier rewrites; rebuild one for changes here and make sure it fails on a deliberate bug.
- Dec 2026: canvas to frame, bit-exact against the old path, all four rotations, random draw sequences.
- Nov 2026: every pin write against the old Adafruit-based driver, `git show 12d993d^:components/obegraensad_panel/obegraensad-driver.cpp` (stub `Arduino.h`, `Adafruit_GFX.h` and the ESPHome headers).

## BCM: the cycle

`bcm: true` with `oe_pin` hands `EN` and Timer1 (FRC1, 5 MHz ticks) to the driver. One slot per plane, three ISR states:

| State | Does | Then waits |
|---|---|---|
| `BLANK_SETTLE` | `EN` high, next slot; at slot 0 swap buffers if one is pending | 22 µs, or the unused ON-time when dimmed |
| `SHIFT_START` | 8 words into `SPI1W0..7`, start the burst | 33 µs (32 µs on the wire) |
| `LATCH_AND_SHOW` | latch pulse (1 µs), `EN` low | the slot's ON-time |

- **Dead time:** 55 µs per slot. `BCM_SETTLE_US` 22 + `BCM_SHIFT_US` 33 in the `.cpp` must match `BCM_DEAD_US` in `display.py`.
- **Settle time:** at ≥ 91% brightness, 15 µs left glitches on the first 3-5 shifted bits; 21 µs was clean. It was 30 µs until 17 Dec 2026. 22 µs leaves little margin, and no panel test of that value is recorded (see `TODO.md`).
- **Short pulses:** ON-times of 2-9 µs are counted in CPU cycles inside `LATCH_AND_SHOW`, because entering and leaving the ISR takes a few µs. This also saves an interrupt.
- **`split_msb: true`** (default): plane 0 is shown as two halves, `[p0/2, p1, p0/2, p2..pN-1]`. Halves the longest pulse, doubles the flicker rate around mid-grey, avoids the jump between 511 and 512. One more slot, no extra RAM.
- **CPU clock:** `common.yaml` sets 160 MHz. Timer1 and HSPI still run from 80 MHz; cycle counts scale with `cpu_mhz_`.

### Presets

At full brightness, with `split_msb`, calculated from the timing above (`display.py` uses the same formula):

| Preset | Levels | LSB | Refresh | Lit | Interrupts/s | All planes down to (duty) |
|---|---:|---:|---:|---:|---:|---|
| `4bit_30fps` (simple device) | 16 | 320 µs | 197 Hz | 95% | 2,960 | 3% |
| `6bit_60fps` | 64 | 72 µs | 203 Hz | 92% | 4,270 | 3% |
| `7bit_60fps` | 128 | 36 µs | 200 Hz | 91% | 4,790 | 5.6% |
| `8bit_60fps` | 256 | 20 µs | 179 Hz | 91% | 4,830 | 10% |
| `9bit_60fps` | 512 | 8 µs | 216 Hz | 88% | 6,250 | 25% |
| **`10bit_60fps`** (clock) | 1,024 | 4 µs | 213 Hz | 87% | 6,600 | 50% |

`display.py` rejects a config, including custom `bcm_planes`/`bcm_lsb_us`, with an LSB below 4 µs, a refresh below 120 Hz or below 2.5 × the frame rate, or more than 9,000 interrupts/s (WiFi).

### Dimming

`set_brightness()` maps the slider quadratically to 3-100% duty and scales every slot. Planes that would fall below 2 µs are dropped; their time goes into the pauses of the two MSB halves, so the refresh stays put. `10bit_60fps`:

| Duty | Slider | Planes left | Refresh |
|---:|---:|---:|---:|
| 100% | 100 | 10 | 213 Hz |
| 50% | 70 | 10 | 232 Hz |
| 25% | 48 | 9 | 237 Hz |
| 10% | 27 | 8 | 240 Hz |
| 3% | 1 | 6 | 244 Hz |

### Tone curve

`tone_curve: linear | quad | cie1931` converts perceived 0..255 to duty in `Canvas::set()`. The component's default is `quad`, `common.yaml` sets `cie1931`. The CIE table is in `PROGMEM`, so never read it from the ISR. `set_cie()` and `set_linear()` bypass the setting. With CIE, 10 bits give 236 distinct steps, 44 of them in the darkest quarter (7 bits: 123 and 6).

### Buffers

`update()` clears `bcm_swap_pending_`, then packs the active planes into the back buffer (`uint32_t words[PLANES][8]`, 640 B for both at 10 bits), then sets it again, with memory barriers in between. The order matters: `noInterrupts()` does not mask the NMI. Empty planes and planes equal to plane 0 take a shortcut.

### NMI rules

- Attach with `ETS_FRC_TIMER1_NMI_INTR_ATTACH`, as `core_esp8266_waveform_pwm.cpp` does. `timer1_attachInterrupt` (IRQ 9) never fired in this build; the reason is unknown (`docs/log/BCM_JOURNEY.md`).
- Everything the ISR touches lives in IRAM or DRAM: no flash functions, no `ESP_LOG*`, no `PROGMEM`, no float.
- Detach before any flash write: `ota: on_begin` and `on_shutdown()` call `stop_bcm()`. Keep `restore_from_flash: false` and `restore_value: false`.
- `bcm: true` excludes `esp8266_pwm`, `brightness_output` and `pwm_sync_pin`. Nothing else may use Timer1.

## HSPI

- `spi: true` writes the `SPI1` registers directly and switches only `GPIO14` and `GPIO13` to the peripheral. `GPIO12` stays the latch; `SPI.begin()` would claim it as MISO.
- Write `SPI1C`/`SPI1U`/`SPI1U1` before `SPI1CLK`, or the divider's low bits read back as zero. Use `n >= 3`, `l = n`, `h = (n+1)/2 - 1`.
- 256 bits go out in one burst from the 64-byte FIFO, mode 0, LSB first.
- Transfer incl. packing and latch, min/avg/max at 80 MHz CPU, Dec 2026:

| | min | avg | max |
|---|---:|---:|---:|
| bit-bang | 769.9 µs | 773.9 µs | 832.5 µs |
| 1 MHz | 262.8 µs | 271.2 µs | 298.1 µs |
| 4 MHz | 69.7 µs | 77.6 µs | 106.6 µs |
| **8 MHz** | **37.6 µs** | **47.8 µs** | **64.7 µs** |

16 MHz stayed dark, for reasons not settled (`docs/hardware.md`). The config allows up to 8 MHz.

## Without BCM (`bcm: false`, fallback)

Black and white only, brightness through a PWM output on `EN` (300 Hz; 1 kHz and 5 kHz gave more glitches).

- `pwm_sync_pin`: when dimmed, the transfer waits for a PWM edge plus 15 µs. At 100%, `EN` goes high for about 53 µs around the transfer. Clean at every level at 30 fps.
- `spi: false` bit-bangs with `ISRInternalGPIOPin`. Keep `InternalGPIOPin::digital_write` out of the loop (it goes through Arduino's `digitalWrite`) and keep the 1 µs pulses unless tested on the panel.
- `log_timing: true` logs the transfer time every 10 s.
- If flicker comes back: set `display_update_interval` to `2s`. If that is clean, the transfer collides with `EN` edges or LED current.
