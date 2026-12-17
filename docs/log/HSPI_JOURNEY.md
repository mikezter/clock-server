# From 770 µs Bit-Bang to 38 µs Hardware SPI (and Fixing Flicker Without a Level Shifter)

*Engineering notes from one evening rewiring an IKEA OBEGRÄNSAD 16×16 LED matrix on a Wemos D1 Mini (ESP8266), 2026-12-15.*

> Log, kept as written. The driver has changed since: current numbers are in [NOTES.md](../../components/obegraensad_panel/NOTES.md), the retold version is [blog part 1](../blog/part-1-quiet-rail.md).
>
> Later note on the 16 MHz row: 30.2 µs does not fit 16 µs on the wire plus about 6 µs of overhead, so the blank panel may have been a clock setup problem and not the limit of 3.3 V logic.

---

## Starting point

The IKEA OBEGRÄNSAD is a 256-LED matrix driven by a daisy chain of 5 V constant-current shift registers: three signal lines (`CLK`, `IN`, `CLA` latch) plus an active-low output-enable pin (`EN`) for brightness PWM, and a front pushbutton. Our ESPHome component (`components/obegraensad_panel/`) was bit-banging all 256 bits with direct GPIO register writes (`ISRInternalGPIOPin`) and a 1 µs clock pulse per bit:

- **Frame shift-out time:** **769.9 µs min / 774 µs avg / 832.5 µs max** (~3.0 µs/bit, with +23–62 µs spikes when WiFi ISRs landed mid-frame).
- **Lingering bug:** occasional 1-frame pixel glitches at partial brightness (300 Hz PWM on `EN`).
- **Next goal:** headroom for Binary Code Modulation (BCM) grey levels, which needs a full 256-bit plane shifted out well under a ~300 µs LSB slot.

Moving to the ESP8266's hardware SPI (**HSPI**) meant rewiring, because HSPI is hardwired to `GPIO14` (SCLK) and `GPIO13` (MOSI).

---

## Pitfall: Keeping Latch on `D6` (`GPIO12`) without `SPI.begin()` stealing it

Most ESP8266 HSPI guides tell you that you have to vacate `D6` (`GPIO12`, HSPI MISO) and move Latch to `D8` (`GPIO15`, a boot-strapping pin that hangs boot if ever pulled high).

That's only true if you call Arduino's `SPI.begin()`:

- Every ESP8266 pin sits behind an **IO_MUX** switch connecting the pad either to the normal GPIO block (`GPOS`/`GPOC`) or to a peripheral (`SPECIAL`).
- `SPI.begin()` unconditionally calls `pinMode(MISO, SPECIAL)`, disabling GPIO output on `GPIO12` (`GPEC = 1 << 12`) even when you never read MISO.
- The OBEGRÄNSAD shift registers are write-only. By writing the ESP8266 `SPI1` registers directly and running `pinMode(..., SPECIAL)` **only on `GPIO14` and `GPIO13`**, `GPIO12` (`D6`) stays a normal GPIO for Latch.
- Bonus: the ESP8266 HSPI hardware FIFO is **64 bytes (`SPI1W0`–`SPI1W15`)**. A whole 256-bit frame (32 bytes = 8 × `uint32_t`, explicitly packed to avoid Xtensa unaligned-load crashes) goes out in **one single uninterrupted hardware burst** — Mode 0, LSB-first, zero `lib_deps`.

### Final 4-wire rewire (D1 Mini end only)

All panel-side pads, plus `5V`, `G`, and `D6` (`CLA` Latch) stayed untouched:

| Signal | Panel Pad | Old Pin | New Pin (HSPI) |
|---|---|---|---|
| Clock | `CLK` | `D2` (`GPIO4`) | **`D5`** (`GPIO14`, HSPI SCLK) |
| Data | `IN` | `D1` (`GPIO5`) | **`D7`** (`GPIO13`, HSPI MOSI) |
| Button | MCU pad | `D7` (`GPIO13`) | **`D2`** (`GPIO4`) |
| Brightness | `EN` | `D5` (`GPIO14`) | **`D1`** (`GPIO5`, 300 Hz PWM) |
| Latch | `CLA` | `D6` (`GPIO12`) | **`D6`** (`GPIO12`, untouched) |

![Before/after wiring of the D1 Mini inside the OBEGRÄNSAD: bit-bang on the left, HSPI on the right](../img/obegraensad-hspi-rewire.png)

To verify soldering immediately without risking new SPI code at the same time, we OTA-flashed the new pin map (still bit-bang) right before unplugging power, moved the 4 wires, routed `EN` (PWM) along the bottom away from the SPI lines, and cleared all wires off the gold meander WiFi antenna.

| Before (bit-bang) | After (HSPI) |
|---|---|
| ![D1 Mini wiring before the rewire: wires taped together and running across the WiFi antenna](../img/wiring-before.png) | ![D1 Mini wiring after the rewire: wires routed around the board, clear of the antenna, fixed with hot glue](../img/wiring-after.png) |

On power-up: instant working clock and button, identical bit-bang timing (`769.8 µs`), and an unexpected **+8 dB WiFi RSSI improvement** (`-67 dB` → `-59 dB`) just from getting green wires off the PCB antenna.

---

## Plot twist #1: Frozen at `20:52` and the `134.3 µs` clue

First HSPI flash (`1 MHz`) came back alive on WiFi, happily logging frames every 33 ms — except:
1. The display stayed pixel-perfectly frozen at **`20:52`** (the last bit-bang frame before reboot).
2. `write_frame (hspi)` reported **`min=134.3 µs`** — almost *half* the theoretical `256 µs` at 1 MHz (`128 µs` + ~6 µs overhead).

A quick diagnostic flash dumping the live `SPI1*` and `GPF*` registers nailed it immediately:

```text
HSPI regs: CLK=0x009c0000 C=0x04000000 U=0x08000040 U1=0x01fe0000
```

We had written `SPI1CLK = 0x009c1001` (`pre=39, N=1, H=0, L=1`) *before* `SPI1C`, and the low 18 bits read back **zero** (`N=0, H=0, L=0`)! With `N=0, H=0, L=0`:
- The clock divider ran 2× fast (`80 MHz / 40 = 2 MHz` → `128 µs` wait), **and**
- With `H=0, L=0`, the clock output stayed flat — zero edges on `GPIO14`, leaving `20:52` frozen in the shift registers.

Initializing `SPI1C`/`SPI1U`/`SPI1U1` *before* `SPI1CLK` and computing an exact 50%-duty divider (`n >= 3`, `l = n`, `h = (n+1)/2 - 1`) fixed it on the first try: `CLK` read back `0x004c3043`, timing snapped to **`262.8 µs`** (`256.0 µs` wire time + `6.8 µs` FIFO pack & latch), and the clock sprang back to life.

---

## Frequency sweep: finding the 3.3 V ceiling

All numbers measured with `ESP.getCycleCount()` over 5 × 10 s windows (~304 frames/window, 80 MHz CPU, zero ESPHome loop warnings):

| Mode | min (µs) | avg (µs) | max (µs) | Speedup (min) | Observation |
|---|---:|---:|---:|---:|---|
| Bit-bang (old wiring) | 769.9 | 773.9 | 832.5 | 1.0× | Baseline; RSSI -67 dB |
| Bit-bang (new wiring) | 769.8 | 780.8 | 861.5 | 1.0× | Same timing; RSSI -59 dB |
| HSPI 1 MHz | 262.8 | 271.2 | 298.1 | 2.9× | Clean (`256 µs` wire + `6.8 µs`) |
| HSPI 4 MHz | 69.7 | 77.6 | 106.6 | 11.0× | Clean (`64 µs` wire + `5.7 µs`) |
| **HSPI 8 MHz** | **37.6** | **47.8** | **64.7** | **20.5×** | **Clean (`32 µs` wire + `5.6 µs`) — locked in** |
| HSPI 16 MHz | 30.2 | 34.6 | 44.3 | — | Panel stays blank (3.3 V into 5 V CMOS limit) |

**8 MHz** sits safely at half the 16 MHz failure ceiling with an exact 50/50 duty cycle (`pre=0, n=9, h=4, l=9`).

---

## Plot twist #2: Solving the flicker purely in software

On black/white test patterns while dimmed, a tiny 1-frame flicker still showed up every 4–10 seconds (invisible on all-white, because shifting `1 → 1` hides a clock glitch!). Before reaching for a 74AHCT125 level shifter and decoupling caps, we ran a 1-line diagnostic:

- Slowed `display: update_interval` from `33ms` to **`2s`** (60× fewer transfers).
- **Result: rock solid.** Zero glitches while SPI was idle between updates.

That proved 100% of the glitches happened **only during the 38 µs `write_frame_()` burst** when a 300 Hz PWM edge on `EN` landed on top of it (even the probability matched: `38 µs / 1667 µs ≈ 2.3%` of frames → at 30 fps, ~1 visible blip every few seconds).

### Software fix #1 — PWM quiet-window sync (`1..238`)
Added `pwm_sync_pin: GPIO5`. Whenever brightness is dimmed (`0 < brightness < 1`), `wait_pwm_quiet_()` watches `GPI & mask` for a fresh **LEDs-OFF** edge (`0 → 1`, for ≤ 85% brightness; or `1 → 0` above 85%), waits **15 µs** for the current transient to settle, and then fires the 38 µs HSPI burst + latch inside a guaranteed quiet window (0 mA LED load, zero PWM edges). Dimmed flicker vanished completely at full **30 fps (`33ms`)**.

### Software fix #2 — The surprise at 100% brightness (`239`)
At max brightness (`239`), a very occasional 1-frame blip *still* appeared — even though `esp8266_pwm` calls `stopWaveform()` at 100% and holds `EN` permanently LOW (no PWM edges at all!).

That revealed the final piece of the puzzle: at 100% brightness, all lit LEDs stayed **ON** during the 8 MHz 3.3 V shift, pulling hundreds of mA through the thin shared `GND`/`5V` wires (slight ground lift eating the narrow 3.3 V logic margin). Briefly pulling `EN` HIGH (`GPOS`) for `53 µs` (`15 µs` settle + `38 µs` HSPI + latch) and back LOW (`GPOC`) — **0.16% of a 33 ms frame, completely invisible** — gave full brightness the exact same 0 mA quiet rail.

Result: **rock-solid across every brightness level `1..239` at 30 fps and 8 MHz, with zero extra hardware.**

---

## What this unlocks next: BCM grey levels

At 8 MHz, shifting a full 256-bit plane takes **32 µs** — and the OBEGRÄNSAD shift registers are double-buffered (`CLK`/`IN` shifts into the shadow register while the current plane glows, until `CLA` latches it). For 4-bit BCM (16 grey levels) at 200 Hz (`5,000 µs` period, weights `1 : 2 : 4 : 8`), the shortest LSB slot is **333 µs** (>10× longer than the background HSPI shift). A tiny `IRAM_ATTR` Timer1 ISR (~4 µs to blank, latch, kick the next non-blocking HSPI burst, and re-arm Timer1) can replace `esp8266_pwm` on this exact D1 Mini wiring.
