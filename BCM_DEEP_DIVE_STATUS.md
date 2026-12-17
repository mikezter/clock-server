# Shift-Register LED Matrices & Binary Code Modulation: Status, Architecture Synthesis, and Next Ideas

*A merged engineering reference, timing/measurement guide, and hobbyist deep dive comparing our ESP8266 IKEA OBEGRÄNSAD driver (`HSPI_JOURNEY.md`, `BCM_JOURNEY.md`) with Spritesmods, Batsocks, `eldstal/blinkenbox`, `ph1p/ikea-led-obegraensad`, `VIPnytt/Frekvens`, MIBAM, HUB75 DMA drivers, and 60 fps live video pipelines — 2026-12-17.*

---

## 1. Short Overview: Where We Stand & What Everyone Else Does

The IKEA **OBEGRÄNSAD** and **FREKVENS** 16×16 LED panels are both **static (1:1 duty) shift-register displays**: 16 daisy-chained 16-channel constant-current LED drivers (**SCT2024** or drop-in **MBI5024**), exposing just four digital lines — **Clock**, **Data**, **Latch**, and **Output Enable (`OE`/`EN`, active-low)**. There is no row multiplexing and no built-in per-pixel PWM; every pixel is either 100% ON or 100% OFF in hardware.

Getting smooth greyscale out of a 1-bit shift-register chain turns out to be a surprisingly rich embedded-systems playground. Across the community, **six distinct architectures** have emerged:

| Project / Source | Hardware & MCU | Modulation Strategy | Transfer Engine | Refresh / Depth | Frame RAM (Double-Buf) | Signature Trick |
|---|---|---|---|---|---|---|
| **Our Driver** (`components/obegraensad_panel/`) | IKEA OBEGRÄNSAD (5 V) + Wemos D1 Mini (ESP8266 @ 80 MHz) | **7-bit BCM** (`4/6/7/8-bit` presets); global brightness folded into BCM + graceful LSB plane-drop | Direct `SPI1` HSPI 64 B FIFO @ **8 MHz** + FRC1 **NMI** 3-state ISR | **~198 Hz** @ 7-bit (128 lvls), ~90.6% peak duty | **448 B** (`2 × 7 × 32 B`) | **0 mA quiet-rail shift** (`EN` HIGH ≥ 30 µs before every burst) → zero flicker at 3.3 V into 5 V without a level shifter; GPIO12 kept free of MISO |
| **[Spritesmods FREKVENS](https://spritesmods.com/?art=frekvens&page=4)** ([`Spritetm/esp32-frekvens`](https://github.com/Spritetm/esp32-frekvens)) | IKEA FREKVENS (4 V) + ESP32-CAM | **8-bit BAM** (`BAM_DIV = 50 µs`), `EN` tied LOW continuously | ESP32 HSPI @ **10 MHz** in FreeRTOS task + `TIMERG0` ISR | **~78.3 Hz** @ 8-bit (256 lvls), **99.9%** duty | **512 B** (`2 × 8 × 32 B`) | **Overlapped shift-during-show** (shifts plane $p+1$ while plane $p$ glows → ~0 µs dead time); **CIE 1931 LUT** (`val2pwm.c`); live camera AE/LED-bleed/reflection-blinding hacks |
| **[Batsocks BCM (pp. 1–5)](https://www.batsocks.co.uk/readme/art_bcm_3.htm)** | 8-channel LEDs + ATmega8 @ 8 MHz | **8-bit BCM** (`64`-cycle tick) | Direct `PORTD` write in `TIMER2_COMP` ISR | **488 Hz** (up to **15 kHz** with LSB roll-up) | **8 B** | Pre-computed bit-plane masks; **≥ 240 Hz** peripheral-flicker rule; **cycle-counted LSB roll-up** inside one ISR; notes >8-bit needed for smooth gamma |
| **[`eldstal/blinkenbox`](https://github.com/eldstal/blinkenbox)** | IKEA FREKVENS (4 V) + Raspberry Pi Pico W (RP2040) | **Time-unrolled 5-bit BCM** (`32` repeated subframes) + 8 MHz PWM on `EN` | 10-instruction **RP2040 PIO** @ 12.5 MHz + **2 chained DMA channels** | **~62.5 Hz** @ 5-bit (32 lvls) *(2,000 raw fps stated)* | **2,048 B** (`2 × 32 × 32 B`) | **0% CPU / 0-IRQ autonomous refresh**; lock-free 32-bit pointer swap via `trigger_dma`; `FIFO_FULL` atomic burst; `PATTERN_MAP` policy/mechanism split (`framebuddy.c`); RLE video + TCP binary frame server |
| **[`ph1p/ikea-led-obegraensad`](https://github.com/ph1p/ikea-led-obegraensad)** | IKEA OBEGRÄNSAD + ESP32 / ESP8266 | **Bit-reversed uniform PWM** (`200 µs` fixed timer ticks) | Arduino `SPI.writeBytes()` @ 10 MHz inside Timer ISR | **156 Hz** @ 32 lvls *(312 Hz @ 16 lvls)* | **2,048 B** (at 32 lvls) | **Bit-reversed thresholds** spread dim pulses across the cycle; **per-pixel phase staggering (`idx * 37`)** flattens peak LED current; `MIN_EDGE_BRIGHTNESS` anti-blink floor |
| **[`VIPnytt/Frekvens`](https://github.com/VIPnytt/Frekvens)** | Both IKEA FREKVENS & OBEGRÄNSAD + ESP32 | **255-plane uniform PWM** + hardware LEDC `GAMMA 2.8` fade on `OE` | `SPI.transferBytes()` in Timer ISR | Configurable (`fps × 255` transfers/s) | **8,160 B** (`255 × 32 B`, single-buf) | **`O(pixels + planes)` counting-sort delta builder** (`flush()`); clean `LED_MAP` + physical pitch abstraction across both IKEA panels |
| **MIBAM & HUB75 Drivers** ([`hzeller/rpi-rgb-led-matrix`](https://github.com/hzeller/rpi-rgb-led-matrix), [`ESP32-HUB75-MatrixPanel-DMA`](https://github.com/mrfaptastic/ESP32-HUB75-MatrixPanel-DMA)) | Generic shift-register & row-scanned HUB75 matrices | **Mirror-Image BAM (MIBAM)**, OE latch blanking, temporal FRC dithering | Parallel GPIO / I2S DMA / PIO | 200–1,000+ Hz @ 8–12 bit | Variable | Eliminates BAM midpoint jump (`0111`↔`1000`); `--led-pwm-dither-bits` sub-LSB temporal dithering; OE pulse truncation |

### What We Already Do the Same (Validated Choices)
- **Pre-packed wire-order bit-planes in DRAM:** Like Batsocks (`led_encode_timeslices`), Spritesmods (`bam_bitplane_draw`), and Blinkenbox (`framebuddy.c`), all coordinate mapping and bit packing stays out of the ISR.
- **Hardware SPI with MISO left unused:** Like Spritesmods (`miso_io_num = -1`, `spics_io_num = -1`), we drive `CLK`/`DATA` via hardware SPI and handle `LATCH` on a plain GPIO. Programming ESP8266 `SPI1` registers directly even saves `GPIO12` (MISO) for `CLA` latch.
- **Atomic double-buffer swap at plane 0:** Matches Spritesmods (`bam_bit == 0`), `ph1p` (`tick == 0`), and Blinkenbox (`trigger_dma` reload between full cycles), preventing mid-cycle grey-level tearing.
- **Decoupled animation FPS and BCM refresh:** Batsocks explicitly recommends separating animation cadence (our 60 fps `update()`) from LED refresh (~200 Hz).
- **Wiring hygiene:** Blinkenbox's README warns *"Separate the red VSYS cable from the signal wires!!"* — the exact EMI/ground-bounce lesson we independently hit and solved in [HSPI_JOURNEY.md](HSPI_JOURNEY.md).

### What Takes We Had *Not* Considered Yet
1. **Overlapped shift-during-show (Zero dead time):** Because SCT2024/MBI5024 shift registers are double-buffered, shifting plane $p+1$ *while* plane $p$ is glowing costs **0 µs of blanking** and collapses a 3-state ISR into a **1-state ISR** — as long as logic levels have sufficient noise margin (4 V FREKVENS natively, or 5 V OBEGRÄNSAD behind a €0.30 `74AHCT125`).
2. **Batsocks' inline LSB roll-up (`ccount` short-pulse timing):** Timing short ON pulses (`< 15 µs`, down to `~1 µs`) inline inside `LATCH_AND_SHOW` with `ESP.getCycleCount()` breaks through our `10 µs` Timer1 floor, **eliminates night-mode LSB plane-dropping**, cuts NMI rate by 14–28%, and pushes refresh past Batsocks' **240 Hz** peripheral-flicker bar.
3. **Per-pixel CIE 1931 lightness correction (+ temporal FRC dithering):** We curve *global* brightness (`level²`), but per-pixel values in `Canvas` are still linear (`level >> (7 - p)`). Human vision compresses highlights and stretches shadows — Sprite_tm uses a CIE 1931 $L^*$ LUT, and Batsocks notes >8-bit effective depth is needed for truly smooth dark fades.
4. **Midpoint transition flicker & MIBAM / split-MSB:** Fading across binary half-points (`63 = 0111111` → `64 = 1000000`) shifts the light centroid abruptly across the frame. Splitting the MSB into two half-slices (`MSB/2 ... MSB/2`) or alternating plane order removes the flash and doubles effective bright-pixel flicker rate to ~400 Hz.
5. **Per-pixel phase staggering for peak-current smoothing (`ph1p`):** In uniform PWM (`ph1p`), shifting each pixel's threshold by `idx * 37` spreads LED turn-on times so all 256 LEDs never draw peak current simultaneously — directly relevant to our **Image 11 (all white)** WiFi brownout.
6. **Live video streaming & camera/BCM interaction:** A 16×16 8-bit grayscale frame is **256 bytes** — one single UDP/DDP packet, only **15.4 KB/s at 60 fps**, easily handled by our existing ESP8266 without hardware changes. And if a camera ever films (or sits inside) the panel, Sprite_tm's lessons on BCM-vs-auto-exposure beating and reflection blinding apply directly.

### Tricks & Quirks Specifically Extracted from `eldstal/blinkenbox`
- **Trick — Chained Ping-Pong DMA (`main_dma` ↔ `trigger_dma`):** `trigger_dma` writes a single 4-byte `FRONT_BUFFER_PTR_ADDR` into `main_dma`'s `M3_READ_ADDR_TRIG_REG` whenever `main_dma` completes all 32 subframes. Zero interrupts, zero CPU, atomic pointer-only `flip()`.
- **Trick — `FIFO_FULL` Atomic Burst Gate (`SM0_EXECCTRL |= 0x1F`):** Joining PIO RX+TX FIFOs creates an exact 8-word (256-bit) buffer; PIO waits until all 8 words are loaded before clocking out a single bit at 12.5 MHz (`25 MHz` SM, 2 cycles/bit) and pulsing `LATCH` via `.side(0b01)`.
- **Trick — Policy/Mechanism Split (`PATTERN_MAP` + `framebuddy.c`):** Separating *what bit sequence encodes intensity `i`* (PWM, PDM `0x15151515`, BCM, MIBAM) from *how pixels scatter into wire-order `uint32_t` words* lets one fast C routine drive any modulation scheme.
- **Quirk — Time-Unrolled BCM Scales as $O(2^N)$:** Blinkenbox's `bcm32` repeats the MSB subframe **16 times in RAM** (`copies = [1, 2, 4, 8, 16]` = 31 bits out of 32, leaving bit 31 always 0 and losing 1/32 peak brightness!). Great for 5-bit (32 frames = 1 KB/buf @ 62 Hz), but 8-bit would require 256 frames (8 KB/buf) and drop refresh 8×. Our timer-weighted BCM scales as $O(N)$ (7 planes = 224 B/buf @ 198 Hz).
- **Quirk — 8 MHz `PWM(ENABLE)` on RP2040 (`matrix.py`):** At 125 MHz sysclk, an 8 MHz PWM has only ~15 discrete duty steps (~4-bit dimming) and a 125 ns period — shorter than the SCT2024's 180 ns minimum `OE` pulse width. Folding global dimming into BCM (our approach) or running a 20–50 kHz hardware PWM (`VIPnytt`) avoids OE clipping and beat frequencies.
- **Bonus — Compact Video & Live Socket Prototypes:** `videoplayer/video.py` plays RLE-compressed 16×16 8-bpp `.fk` files, and `pix/socketserver.py` implements a minimal 4-byte-header (`cmd, size`) binary frame socket.

---

## 2. Full Timing, Event & Measurement Reference Table

### 2.1 Hardware & Silicon Timing Floor (SCT2024 / MBI5024 + ESP8266)

| Parameter | Datasheet / Measured Value | Why It Matters |
|---|---|---|
| **Max shift clock (`f_CLK`)** | **25 MHz** (SCT2024 & MBI5024 rated); **8 MHz** clean on our 3.3 V→5 V OBEGRÄNSAD (**16 MHz** stays blank) | 256 bits takes `32.0 µs` @ 8 MHz, `25.6 µs` @ 10 MHz, `20.5 µs` @ 12.5 MHz, `16.0 µs` @ 16 MHz |
| **CMOS Logic High (`V_IH min`)** | **`0.7 × V_DD`** → **3.5 V** on 5 V OBEGRÄNSAD; **2.8 V** on 4 V FREKVENS | **The root electrical divide:** 3.3 V MCU into 5 V OBEGRÄNSAD is 0.2 V *below* worst-case spec — any ground bounce during LED current kills shift integrity. Into 4 V FREKVENS, 3.3 V has +0.5 V margin |
| **Min `OE` pulse width (`t_w(OE)`)** | **180 ns** (SCT2024) / **70 ns** (MBI5024) | Absolute physical floor for the shortest dimmed LSB ON-pulse. At 80 MHz CPU, `1 µs = 80 cycles` is >5× above SCT2024's floor |
| **Min `LATCH` pulse (`t_w(LE)`)** | **20–40 ns** | Our current `1 µs` (`80` CPU cycles) has 25× margin; safe down to `~250 ns` (`20` cycles) if tested |
| **Quiet-rail settle (`t_settle`)** | **21 µs** empirical clean floor at ≥ 91% brightness (`15 µs` glitched first 3–5 bits of plane 3); currently **`30 µs`** | Wait time after `EN` goes HIGH (0 mA) before HSPI starts, letting shared `5V`/`GND` wiring transients decay on unshifted 5 V panels |
| **ESP8266 HSPI FIFO capacity** | **64 bytes = 16 × `uint32_t` = 512 bits** (`SPI1W0..SPI1W15`) | One 16×16 panel (256 bits = 8 words) or even **two chained panels** (512 bits = 16 words) shifts in **one uninterrupted hardware burst** with zero mid-burst CPU involvement |
| **ESP8266 Timer1 FRC1 tick** | `TIM_DIV16` = 80 MHz / 16 = **5 MHz (0.2 µs/tick)**; 23-bit max = `1.677 s` | Runs on NMI (`ETS_FRC_TIMER1_NMI_INTR_ATTACH`) — zero WiFi ISR jitter, but **must** detach before flash/OTA writes (`stop_bcm()`) |
| **NMI entry/exit + body cost** | **~2–4 µs** per NMI at 80 MHz (~1–2 µs at 160 MHz) | Sets our `10 µs` (`50`-tick) Timer1 minimum ON-time and `9,000 IRQs/s` WiFi safety cap (`display.py`) |

### 2.2 What Happens When: Microsecond-by-Microsecond Plane Timeline

#### A. Our Current 3-State Quiet-Rail NMI Driver (No Level Shifter, 5 V OBEGRÄNSAD)

| Phase / State | Trigger | Exact Operations Inside ISR | Pin States (`EN`, `CLK/IN`, `CLA`) | Duration (7-bit default, 100% bright) | Why Timing Matters Here |
|---|---|---|---|---|---|
| **1. `BLANK_SETTLE`** | Timer1 NMI at end of previous plane's `on_us` | `GPOS = oe_mask_` (LEDs OFF); advance `bcm_plane_`; if wrapping to `0` & `bcm_swap_pending_`, flip `bcm_front_ ^= 1`; skip planes with `on_us == 0`; arm `T1L = settle_us * 5` | `EN=HIGH` (0 mA), SPI idle, `CLA=LOW` | **`30 µs`** *(longer when dimmed: `max(30, off_us - 38) + dropped_us`)* | Must be `≥ 21 µs` on unshifted 5 V panel so LED current collapse doesn't corrupt the first bits of the upcoming HSPI burst; atomic buffer swap at plane 0 guarantees tear-free frames |
| **2. `SHIFT_START`** | Timer1 NMI after `settle_us` | Confirm `!(SPI1CMD & SPIBUSY)`; copy 8 `uint32_t` words from `bcm_buf_[front].words[plane]` into `SPI1W0..7`; `__sync_synchronize()`; `SPI1CMD \|= SPIBUSY`; arm `T1L = 38 * 5` | `EN=HIGH` (0 mA), **HSPI 8 MHz active (32 µs)**, `CLA=LOW` | **`38 µs`** *(32.0 µs wire + 6 µs margin; ~2 µs CPU)* | Shifts entire 256-bit plane into SCT2024 shadow registers on a completely quiet 0 mA rail. CPU returns to main loop/WiFi while HSPI hardware clocks out all 256 bits |
| **3. `LATCH_AND_SHOW`** | Timer1 NMI after `38 µs` | Spin `SPIBUSY` (already 0); `GPOS = latch_mask_`; spin `80` CPU cycles (`1 µs`); `GPOC = latch_mask_`; `GPOC = oe_mask_` (LEDs ON); arm `T1L = on_us * 5` | `CLA` 1 µs pulse → **`EN=LOW` (LEDs ON)**, SPI idle | **`on_us[p]`**: `2304, 1152, 576, 288, 144, 72, 36 µs` | Exact binary `2:1` ratios between planes are mandatory — ISR jitter or truncated pulses on LSB planes visibly distort low grey levels |
| **Main loop `update()`** | Every `16 ms` (60 fps) | Clear `screen_`, run animation lambda + transition; clear `bcm_swap_pending_`; `__sync_synchronize()`; permute + pack all `PLANES` into `bcm_buf_[back]`; set `bcm_swap_pending_ = true` | Unchanged (background) | `~0.5–1.5 ms` CPU (varies by animation) | Clearing `bcm_swap_pending_` before reading `bcm_front_` makes the lock-free handoff NMI-safe even though `noInterrupts()` cannot mask an NMI |

#### B. Contrast: Overlapped 1-State BCM (Spritesmods / Level-Shifted OBEGRÄNSAD / 4 V FREKVENS)

| Step | Trigger | Operations | Dead Time | NMI / IRQ Count |
|---|---|---|---|---|
| **1. `LATCH_AND_KICK`** | Timer expires at end of plane $p$'s ON-time | Pulse `LATCH` (`~0.25–1 µs`) to display pre-shifted plane $p+1$; load `SPI1W0..7` with plane $p+2$ and kick `SPIBUSY` **while plane $p+1$ glows**; arm Timer for `on_us[p+1]` | **`~1–2 µs`** (or `max(0, t_shift - on_us)` on ultra-short LSBs) | **1 IRQ/plane** (3× fewer than 3-state!) |

#### C. Contrast: Blinkenbox Autonomous PIO + DMA (RP2040)

| Step | Trigger | Operations | Dead Time | CPU / IRQ Count |
|---|---|---|---|---|
| **Continuous Loop** | `DREQ_PIO0_TX0` pacing | `main_dma` feeds `32 × 8 = 256` words to PIO TX FIFO → PIO waits `FIFO_FULL` (8 words) → shifts 256 bits @ 12.5 MHz (`20.5 µs`) → `.side(0b01)` 1-cycle latch → repeats 32 subframes → chains to `trigger_dma` → reloads `FRONT_BUFFER_PTR_ADDR` | **0 µs** between subframes | **0% CPU, 0 IRQs** |

### 2.3 Preset & Upgrade Performance Matrix (Verified Calculations)

| Configuration | Planes (Levels) | `LSB_US` | Dead Time / Plane | Full Period `T` | Peak Refresh | Peak Duty | Peak NMI Rate | Est. ISR CPU | Active Planes @ 3% Night Mode | Frame RAM (2×) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| **Current `4bit_30fps`** | 4 (16) | 320 µs | 68 µs | 5,072 µs | 197.2 Hz | 94.6% | 2,366 /s | ~0.7% | **4 / 4** (16 lvls) | 256 B |
| **Current `6bit_60fps`** | 6 (64) | 72 µs | 68 µs | 4,944 µs | 202.3 Hz | 91.7% | 3,641 /s | ~1.1% | 3 / 6 (8 lvls) | 384 B |
| **Current `7bit_60fps` *(default)*** | 7 (128) | 36 µs | 68 µs | 5,048 µs | 198.1 Hz | 90.6% | 4,160 /s | ~1.2% | 3 / 7 (8 lvls) | 448 B |
| **Current `8bit_60fps`** | 8 (256) | 20 µs | 68 µs | 5,644 µs | 177.2 Hz | 90.4% | 4,252 /s | ~1.3% | 4 / 8 (16 lvls) | 512 B |
| *Spritesmods ESP32 (ref)* | 8 (256) | 50 µs | ~2 µs | 12,766 µs | 78.3 Hz | 99.9% | ~627 /s | ~0.2% | n/a (`EN` fixed LOW) | 512 B |
| *Blinkenbox RP2040 (ref)* | 5 (32) | ~500 µs | 0 µs | ~16,000 µs | 62.5 Hz | ~100% | **0 /s** | **0.0%** | External 8 MHz PWM | 2,048 B |
| **Prop. SW: Tight dead (`57 µs`) + Inline `≤16 µs` @ 7-bit** | 7 (128) | 29 µs | 57 µs | 4,082 µs | **245.0 Hz** | 90.2% | 5,145 /s | ~1.5% | **7 / 7 (128 lvls!)** | 448 B |
| **Prop. SW: Tight dead (`57 µs`) + Inline `≤16 µs` @ 8-bit** | 8 (256) | 14 µs | 57 µs | 4,026 µs | **248.4 Hz** | 88.7% | 5,713 /s | ~2.1% | **7 / 8 (128 lvls!)** | 512 B |
| **Prop. SW: 9-bit CIE + Inline `≤16 µs`** | 9 (512) | 7 µs | 57 µs | 4,090 µs | **244.5 Hz** | 87.5% | 6,112 /s | ~2.3% | **7 / 9 (128 lvls!)** | 576 B |
| **Prop. HW (74AHCT125 / FREKVENS): Overlapped 8 MHz, 8-bit** | 8 (256) | 10 µs | ~2 µs* | 2,600 µs | **384.6 Hz** | **98.1%** | **3,077 /s** | ~1.3% | **8 / 8 (256 lvls!)** | 512 B |
| **Prop. HW (74AHCT125 / FREKVENS): Overlapped 16 MHz, 10-bit CIE** | 10 (1024) | 3 µs | ~2 µs* | 3,116 µs | **320.9 Hz** | **98.5%** | **3,209 /s** | ~1.6% | **8 / 10 (256 lvls!)** | 640 B |

*\*Overlapped mode adds `max(0, t_shift - on_us)` only on LSB planes shorter than `t_shift`.*

### 2.4 How to Measure Everything (Field Verification Cookbook)

| What You Are Measuring | Tool / Technique | Pass Criteria & Diagnostic Meaning |
|---|---|---|
| **Exact shift-out / packing CPU time** | Wrap block in `ESP.getCycleCount()` (`rsr ccount`, 12.5 ns resolution @ 80 MHz); track `min / avg / max` over 10 s (already built in via `log_timing: true`) | `min` = pure hardware + code path (`37.6 µs` @ 8 MHz HSPI); `max - min` = WiFi/NMI preemption jitter. Watch for `min` dropping to half expected → register write order bug (`HSPI_JOURNEY.md` #1)! |
| **Glitch source isolation (panel vs. shift collision)** | Set `update_interval: 2s` in YAML (or pause `bcm_swap_pending_`) and display a high-contrast checkerboard | If glitches vanish at `2s`, the panel/LEDs are fine — corruption happens **during transfers** (ground lift, `EN` edge collision, or `t_settle` too short) |
| **Minimum safe `t_settle`** | Display a full-brightness gradient + bright solid block (high current) and step `BCM_SETTLE_US` down (`30 → 25 → 21 → 15 µs`); inspect the first 5 shifted LEDs (`0..4`) | First symptom of rail bounce is sparkle/dimming in the first 3–5 shifted bits right after `EN` turns off; keep ≥ 25% margin above the first clean value |
| **Logic-level / frequency ceiling** | Sweep `spi_frequency` (`1 → 4 → 8 → 10 → 16 MHz`) on a checkerboard pattern (`0xAAAA` maximizes bit transitions!) | Never test only all-white (`1 → 1` hides missed clock edges!). Lock in at ≤ 50–60% of the first failing frequency |
| **Peripheral / saccadic flicker** | Wave a pencil or flick your gaze rapidly past a 50%-grey vertical bar in a dim room (Batsocks' thought experiment, safely without flying AAA batteries) | Smooth blur = ≥ 240 Hz; broken dotted trail = visible flicker (< 200 Hz or MIBAM midpoint artifact) |
| **Camera rolling-shutter / AE beating** | Film the panel with a smartphone in manual shutter mode (`1/500 s`, `1/1000 s`) and auto video (`30/60 fps`) | Slow rolling dark bars = BCM frequency is beating against shutter/frame rate; raising BCM ≥ 240–300 Hz or locking an integer multiple of 60 fps suppresses banding |
| **Exact ISR & pin waveforms** | 4-channel cheap USB logic analyzer (`CH0=CLK`, `CH1=DATA`, `CH2=LATCH`, `CH3=EN`) triggered on `LATCH` rising edge | Verify: (1) `EN` stays HIGH ≥ `t_settle` before first `CLK` edge and until after `LATCH` falls; (2) exact `2:1` `EN=LOW` pulse widths on consecutive planes; (3) no `SPIBUSY` stall inside `LATCH_AND_SHOW` |
| **Power-rail bounce & WiFi impact** | Log ESPHome WiFi RSSI + free heap while toggling all-white (256 LEDs ON) vs. clock; probe `5V` and `GND` across the D1 Mini with an oscilloscope (AC coupled) | > 200 mV GND dip explains both Image 11 WiFi drops and 3.3 V logic glitches; fix with 470–1000 µF bulk cap + thick `5V`/`GND` + separating power wires off the PCB antenna |

---

## 3. Deep Dive: Driving 256 Shift-Register LEDs Like a Mini GPU

*A hobbyist's field guide to squeezing smooth, flicker-free greyscale — and even live video — out of dumb 1-bit shift registers.*

### The Illusion of Greyscale on 1-Bit Hardware

Crack open an IKEA OBEGRÄNSAD wall lamp or a FREKVENS light cube and you'll find something refreshingly hackable: **no scary multiplexed matrix**, no proprietary FPGA, just **16 identical SCT2024 constant-current shift registers** wired end-to-end like a 256-bit bucket brigade. Push 256 bits in on `DATA` + `CLK`, blip `LATCH`, and all 256 LEDs snap to their new state simultaneously. Pull `EN` (Output Enable) LOW and they light up; pull it HIGH and they go dark.

That simplicity is awesome for a binary clock, but the moment you want glowing Snake trails, anti-aliased rotating wireframes, Lava metaballs, or live video, you hit a wall: **every LED can only be fully ON or fully OFF.**

The textbook answer is **PWM (Pulse Width Modulation)**: to get 8-bit greyscale (256 levels) at 200 Hz, divide each 5 ms frame into 255 equal `19.6 µs` slices and shift a brand-new 256-bit frame out *every single slice*. Do the math: `255 × 200 Hz = 51,000` frames per second → **13.1 Mbps of continuous SPI traffic**, 8 KB of framebuffers, and an interrupt firing every 19 µs. On an ESP32 with dedicated hardware, `VIPnytt/Frekvens` actually *does* 255-plane uniform PWM (at lower FPS, using a clever counting-sort delta builder so updating a frame takes $O(\text{pixels} + \text{planes})$ instead of $O(\text{pixels} \times \text{planes})$). On an 80 MHz ESP8266 sharing one CPU core with WiFi, 51,000 IRQs/s would melt the chip instantly.

### Enter Binary Code Modulation (BCM / BAM)

As Nigel Batten's classic [Batsocks guide](https://www.batsocks.co.uk/readme/art_bcm_3.htm) explains, **Binary Code Modulation** exploits a gorgeous trick of binary numbers: the bits of a pixel's brightness (`b7 b6 b5 b4 b3 b2 b1 b0`) *already* have weights `128 : 64 : 32 : 16 : 8 : 4 : 2 : 1`.

Instead of shifting **255** equal slices per frame, you only shift **8** bit-planes — and simply hold each plane on screen twice as long as the one before it:

```mermaid
sequenceDiagram
    participant CPU as Main Loop (60 fps)
    participant Buf as Double Buffer (DRAM)
    participant ISR as Timer1 NMI ISR (~200 Hz)
    participant SPI as HSPI 8 MHz + SCT2024

    CPU->>Buf: Pack 7 planes into back buffer
    CPU->>Buf: Set bcm_swap_pending = true
    Note over ISR,SPI: Plane 0 boundary (~5 ms)
    ISR->>Buf: Atomic flip front ^= 1
    loop Each active plane p = 0..6 (weights 64..1)
        ISR->>SPI: BLANK_SETTLE: EN=HIGH (0 mA, 30 us)
        ISR->>SPI: SHIFT_START: Load SPI1W0..7, kick 8 MHz burst (32 us)
        ISR->>SPI: LATCH_AND_SHOW: Pulse CLA (1 us), EN=LOW for on_us[p]
    end
```

Immediately, **SPI bandwidth, RAM, and interrupt rate drop by 32×** — from 255 frames per cycle down to 8 (or 7 for 128 levels, costing just **224 bytes** per buffer!).

That's the theory. In the real world, six subtle traps jump out of the bushes the moment you flash your board. Every project we studied discovered — and solved — a different slice of these traps.

### Trap 1: The `0.7 × V_DD` Mystery (Why FREKVENS Overlaps Shifting and OBEGRÄNSAD Doesn't)

Look at Jeroen Domburg's [Spritesmods ESP32 FREKVENS driver](https://github.com/Spritetm/esp32-frekvens/blob/master/main/display.c): he ties `EN` permanently LOW (LEDs always ON!), blasts SPI at 10 MHz, and shifts plane $p+1$ **while plane $p$ is actively glowing**. Because SCT2024 shift registers have separate shift and output-latch stages, the audience never sees the bits sliding by until `LAK` pulses. Result: **99.9% peak duty cycle and zero dead time.**

When we tried shifting while LEDs were ON on our IKEA OBEGRÄNSAD (`HSPI_JOURNEY.md`), we got mysterious random glitches every few seconds — even at 100% brightness with zero PWM edges! Why did Sprite_tm's FREKVENS work effortlessly while our OBEGRÄNSAD glitched?

Check the SCT2024 datasheet:
$$V_{IH(\min)} = 0.7 \times V_{DD}$$

- **IKEA FREKVENS** runs off a **4.0 V** power supply → $0.7 \times 4.0\text{ V} = \mathbf{2.8\text{ V}}$. A 3.3 V ESP32 or RP2040 sits a comfy **+0.5 V above** the logic-HIGH threshold.
- **IKEA OBEGRÄNSAD** runs off **5.0 V** USB-C → $0.7 \times 5.0\text{ V} = \mathbf{3.5\text{ V}}$. A 3.3 V ESP8266 is already **0.2 V below** the guaranteed worst-case CMOS threshold! When 100+ LEDs are drawing current through thin shared `GND` wires, just 150 mV of ground lift shrinks the apparent 3.3 V signal to 3.15 V — right on the razor's edge where an 8 MHz clock edge gets misread.

Our software workaround was **0 mA quiet-rail shifting**: pull `EN` HIGH for `30 µs` (`≥ 21 µs` empirically needed for the power rail to settle), shift all 256 bits over 8 MHz HSPI at zero LED current, latch, and turn `EN` back LOW. Zero extra components, rock-solid across all brightness levels — at the price of `68 µs` of dead time per plane (~9.4% duty loss at 7-bit 200 Hz) and 3 NMIs per plane instead of 1.

Add a €0.30 **74AHCT125** level shifter (`V_IH = 2.0 V`, outputs full `5.0 V`!) + a bulk capacitor — *or* run the exact same driver on a 4 V FREKVENS — and that entire `68 µs` penalty evaporates. You immediately get Sprite_tm's overlapped shifting **and** 16 MHz HSPI (`16 µs` per plane!).

### Trap 2: The Timer Latency Wall (and Batsocks' "Masochistic" Escape Hatch)

Every BCM driver eventually smacks into the **LSB floor**. Suppose you want 8-bit BCM at 250 Hz (`4,000 µs` period): your LSB slice is `4000 / 255 = 15.7 µs`. Now dim the panel to 10% night-mode brightness: your LSB slice shrinks to **`1.57 µs`**.

On an 80 MHz ESP8266, simply entering and exiting a Timer1 ISR takes **~2–4 µs**. If you try to arm Timer1 for `1.57 µs`, the timer wraps before the CPU even finishes saving registers, distorting the binary `2:1` ratios and making dark gradients blow up. That's why our current driver enforces `BCM_MIN_ON_US = 10 µs` and **gracefully sheds LSB planes** at low brightness — folding their slot time into plane 0's settle so refresh stays locked at ~200 Hz, at the cost of dropping from 7-bit (128 levels) down to 3–4 bit (8–16 levels) at 3% night-mode brightness.

Read the fine print at the bottom of [Batsocks page 3](https://www.batsocks.co.uk/readme/art_bcm_3.htm), though, and he hands us the key:
> *"it is possible to roll-up the shorter duration ticks (with lots of careful cycle counting) into a single trip through the interrupt handler."*

Inside `LATCH_AND_SHOW`, our ISR *already* uses `ESP.getCycleCount()` (`rsr ccount`, 12.5 ns/tick) to time the `1 µs` latch pulse! For any plane whose `on_us` is short (`1..14 µs`), we don't need to leave the ISR and wait for another Timer1 NMI just to turn `EN` back off:
1. Pull `EN` LOW (LEDs ON).
2. Spin `ccount` for `on_us * 80` cycles (down to `1 µs = 80` cycles — still >5× longer than the SCT2024's `180 ns` OE minimum!).
3. Pull `EN` HIGH (LEDs OFF) and immediately jump straight into `BLANK_SETTLE` for the next plane!

The total inline busy-wait for `1 + 2 + 4 + 8 = 15 µs` once per `5,000 µs` frame is **0.3% CPU** — completely harmless to WiFi — while **eliminating night-mode plane-dropping**, **cutting 1 full NMI per short plane**, and letting 7-bit or 8-bit BCM cruise past **245–320 Hz**!

### Trap 3: Your Eyes Lie (Linear Duty Cycle vs. CIE 1931 Lightness)

Drive an LED at 50% duty cycle and ask a room full of people how bright it looks. Almost everyone says *"about 70–75%."* As both Spritesmods (`val2pwm.c`) and Batsocks (page 4) highlight, human vision follows a steep perceptual curve — **CIE 1931 $L^*$** (piecewise linear near zero, cubic above $L^* = 8$, closely approximated by $\gamma \approx 2.2\text{–}2.8$):

- Jumping from `1% → 2%` duty looks like a huge step.
- Jumping from `98% → 99%` duty is completely invisible.

Right now, our driver applies `level²` to the *global* brightness slider, but individual pixels inside `Canvas` are linear. That means 7-bit animations waste half their codes (`64..127`) on subtle near-white differences while dark Lava embers and Snake tail tips step abruptly from off → `1/127` → `2/127`.

Applying a 256-byte **CIE 1931 LUT** per pixel fixes the curve immediately — *and* reveals Batsocks' corollary: once you squash the bottom 30 perceptual levels into duty cycles `0, 1, 2, 3`, 7-bit hardware runs out of dark-end rungs! Two clean solutions exist:
1. **More BCM bits (9–10 bit)** unlocked by inline short-pulse timing (`1..512 µs` → 1,024 linear steps, plenty of dark resolution after CIE mapping!).
2. **2-bit Temporal FRC Dithering (`hzeller`'s `--led-pwm-dither-bits`):** At 200+ Hz BCM refresh, alternating a pixel between `k` and `k+1` across 2 or 4 consecutive BCM cycles synthesizes **8–9 bits of effective smooth brightness** from 7-bit hardware with zero extra shifts!

### Trap 4: Peripheral Flicker, Midpoint Blips, and Peak-Current Brownouts

Three subtle visual/electrical phenomena round out the BCM story:

- **Saccadic / Peripheral Flicker (Batsocks p. 4):** *"24 fps is enough for cinema, so 48 Hz is enough for LEDs"* is a classic trap. Cinema blurs motion across a shutter; LEDs blink with razor-sharp nanosecond edges. Whenever your eyes flick across the room, a < 200 Hz LED draws a dotted trail across your retina. Batsocks sets **240 Hz** as the practical floor — our current 198 Hz sits *just* below it, and tightening dead-time + inline LSBs gets us cleanly above **245 Hz**.
- **The Midpoint Transition Glitch & MIBAM:** In standard BCM (`64, 32, 16, 8, 4, 2, 1`), fading a pixel from `63` (`0111111`) to `64` (`1000000`) moves all of its light from the second half of the cycle into the first half. If an animation frame flips right on that boundary, two lit halves can land back-to-back (a bright flash!) or two dark halves back-to-back (a dip!). **Mirror Image BAM (MIBAM)** — or simply **splitting the MSB into two half-slices** placed at opposite ends of the cycle (`32a, 16, 8, 4, 2, 1, 32b, 32_bit5`) — keeps the temporal centroid balanced, halves the midpoint jump, and doubles effective bright-pixel flicker frequency to **~400 Hz** for just 1 extra shift per cycle.
- **Bit-Reversed Phase-Staggered PWM (`ph1p`) & Our "Image 11" WiFi Mystery:** Why did our all-white Image 11 crash WiFi? Because in standard PWM or BCM, **all 256 LEDs switch ON at the exact same instant**, slamming the 5 V supply with a sharp current step. `ph1p/ikea-led-obegraensad` solves this brilliantly for uniform PWM: it visits thresholds in **bit-reversed order** (`reverseBits(tick)`) so dim pixels pulse evenly across the cycle, *and* offsets every pixel's phase by **`idx * 37`**. For any partial-brightness image, the current draw flattens out dramatically! *(Note: pure BCM shares global bit-plane durations across all pixels so it cannot freely phase-shift individual pixels without losing its $O(N)$ bandwidth advantage — which makes bulk supply decoupling capacitance + modest current/brightness capping on all-white scenes the right companion fix for BCM.)*

### Trap 5: CPU vs. Peripheral Offloading (AVR → ESP8266 → ESP32 → RP2040)

Comparing all four MCU platforms reveals how deeply silicon architecture shapes the optimal driver:

- **AVR (Batsocks):** Direct single-cycle `PORTD` writes, no DMA, tiny RAM → classic timer-ISR BCM with manual cycle-counted LSB roll-up.
- **ESP8266 (Our Driver):** Single 80 MHz core shared with WiFi, no SPI DMA (I2S DMA exists, but lacks a 256-bit latch strobe), **64-byte HSPI FIFO** + **FRC1 NMI** → our direct-register HSPI + NMI state machine hits the exact sweet spot (~1.2% CPU, ~200–250 Hz, 448 B RAM).
- **ESP32 (Spritesmods / `ph1p` / `VIPnytt`):** Dual cores, SPI DMA, hardware LEDC PWM → core 1 can dedicate a FreeRTOS task or DMA-linked SPI descriptor chain to continuous zero-jitter shifting while core 0 handles WiFi, camera, or web UI.
- **RP2040 (`eldstal/blinkenbox`):** Programmable I/O (**PIO**) + **chained DMA** → completely eliminates the CPU from display refresh (`0% CPU`, `0 IRQs`), at the cost of either time-unrolling subframes in RAM ($O(2^N)$) or adding a tiny second PIO state machine to vary `OE` hold times per plane (combining true $O(N)$ BCM *with* 0% CPU!).

---

## 4. Adapting Our Driver to IKEA FREKVENS & Arbitrary Shift-Register Panels

Because our driver already isolates physical pixel wiring inside `build_perm()` (`components/obegraensad_panel/panel_map.h`) and keeps the entire `Canvas` + `Transition` + animations hardware-agnostic, **95% of our codebase is already panel-independent.**

### 4.1 IKEA OBEGRÄNSAD vs. IKEA FREKVENS vs. Generic Chains

| Feature | IKEA OBEGRÄNSAD | IKEA FREKVENS | Generic Shift-Register Panel (74HC595 / MBI5024 / TLC5916) |
|---|---|---|---|
| **Shift Registers** | 16× SCT2024 / MBI5024 (256 bits) | 16× SCT2024 (256 bits) | $K \times 8$ or $K \times 16$ bits (up to **512 bits** = 2 chained 16×16 panels in **one** ESP8266 HSPI FIFO burst!) |
| **Supply / Logic** | 5 V ($V_{IH}=3.5\text{ V}$) → needs `quiet_rail_blank` (or 74AHCT125), 8 MHz max | **4 V** ($V_{IH}=2.8\text{ V}$) → 3.3 V safe! **10–12.5 MHz**, overlapped shift works | 3.3 V or 5 V → expose `overlap_shift: bool` and `settle_us` in YAML |
| **PCB Pad Labels** | `CLK`, `IN` (`DI`), `CLA`, `EN`, `SW` | `CLK`, `DA`, `LAK`, `EN`, `BTN1/2` | `SCLK/SHCP`, `SDI/DS`, `LE/STCP`, `OE` |
| **Pixel Pitch** | 20 mm × 30 mm (**2:3 rectangular**) | **6 mm × 6 mm (1:1 square)** | Panel-specific (relevant for `sim/` and Worker `/draw` preview) |
| **Pixel Mapping `led_index(x, y)`** | 2×8 serpentine pairs of columns (`LOOKUP_TOP`/`LOOKUP_BOTTOM`) | **Two 8×16 vertical halves, row-major:** `(x >= 8 ? 128 : 0) + y * 8 + (x & 7)` *(verified across `VIPnytt`, `blinkenbox`, `Spritetm`)* | Linear row-major, row-serpentine, column-serpentine, or custom YAML `led_map` |
| **Bit Order** | LSB-first (`SPI1C = SPICWBO`) | MSB-first in `VIPnytt`/`Spritetm`, LSB-first in `blinkenbox` PIO — absorbed transparently inside `build_perm()`! | Configurable `bit_order` (or absorbed in `build_perm()`) |
| **Signal Polarity** | `EN` active-low, `CLA` rising pulse | `EN` active-low, `LAK` rising pulse | Configurable `oe_inverted` & `latch_inverted` (swap `GPOS`/`GPOC`) |

### 4.2 Exact Engineering Delta to Support FREKVENS & Generic Static Panels
1. **Pluggable `led_index()` in `panel_map.h`:** Add `enum class PanelType { OBEGRAENSAD, FREKVENS, LINEAR, SERPENTINE }` and pass it to `build_perm()`. For `FREKVENS`:
   ```cpp
   static inline uint8_t led_index_frekvens(int x, int y) {
     return static_cast<uint8_t>((x >= 8 ? 128 : 0) + y * 8 + (x & 7));
   }
   ```
   *(Check physical orientation once on hardware — `rotation: 0/90/180/270` handles any 90° mount differences automatically!)*
2. **Configurable `overlap_shift` mode (`display.py` + `obegraensad_panel.cpp`):** Default `false` on unshifted 5 V OBEGRÄNSAD; set `true` on 4 V FREKVENS or level-shifted OBEGRÄNSAD to shift plane $p+1$ while plane $p$ glows (1-state ISR, ~99% duty!).
3. **Arbitrary static chain length up to 512 bits:** Replace hardcoded `8` words (`255u << SPILMOSI`) with `WORDS = (W * H + 31) / 32` and `(W * H - 1) << SPILMOSI`. Two daisy-chained 16×16 panels (`32 × 16 = 512` LEDs) still fit inside `SPI1W0..SPI1W15` in a single `64 µs` burst at 8 MHz! Beyond 512 bits requires multi-chunk SPI transfers (or migrating to ESP32 SPI DMA / RP2040 PIO).
4. **Where Static Panels End — Multiplexed Panels (HUB75, 1/8 or 1/16 scan):** Multiplexed panels share column shift registers across $R$ row banks (`A, B, C, D` address pins). That multiplies shift-and-ISR frequency by $R$ (e.g. `16 rows × 7 planes × 200 Hz = 22,400` shifts/sec) — past the ESP8266's NMI WiFi budget. Static 1:1 shift-register chains are a clean drop-in for our driver; multiplexed HUB75 matrices belong on DMA-capable MCUs (ESP32 I2S/LCD-CAM or RP2040 PIO).

---

## 5. Live Video Idea Collection: Bringing Moving Pictures to 16×16

Two complementary live-video paths stand out from our research — and the first one works **today on our existing Wemos D1 Mini with zero hardware changes**.

### Path A — Live Network Video Streaming on Our Existing ESP8266 (UDP / DDP @ 60 fps)

A full **16 × 16, 8-bit grayscale video frame** is astonishingly tiny:

| Resolution & Depth | Frame Size | @ 15 fps | @ 30 fps | @ 60 fps | Fits in 1 UDP Packet? |
|---|---:|---:|---:|---:|---|
| **16×16, 1-bit** *(like `blinkenbox/socketserver.py`)* | 32 B | 0.47 KB/s | 0.94 KB/s | 1.88 KB/s | Yes |
| **16×16, 8-bit grayscale (raw UDP)** | **256 B** | 3.75 KB/s | 7.50 KB/s | **15.0 KB/s** (123 kbps) | **Yes (1 packet!)** |
| **16×16, 8-bit grayscale ([DDP](http://www.3waylabs.com/ddp/) port 4048)** | **266 B** (10 B hdr) | 3.90 KB/s | 7.79 KB/s | **15.6 KB/s** (128 kbps) | **Yes (1 packet!)** |
| **16×16, RGB24 (DDP / WLED / xLights → luma on ESP)** | 778 B | 11.4 KB/s | 22.8 KB/s | 45.6 KB/s | **Yes (1 packet!)** |

```mermaid
flowchart LR
    Src["Live Source (Webcam / Screen / FFmpeg / Bad Apple / Audio Viz / Browser)"]
    Host["Host Encoder: crop 2:3 aspect + scale 16x16 + luma"]
    UDP["1 UDP / DDP Packet (266 B @ 30-60 fps)"]
    ESP["ESP8266 AsyncUDP / lwIP Callback (non-blocking)"]
    LUT["CIE 1931 LUT + Fused Pack -> bcm_buf_[back]"]
    Panel["Timer1 NMI BCM (~245 Hz, tear-free)"]

    Src --> Host --> UDP --> ESP --> LUT --> Panel
```

**Why UDP / DDP fits our ESP8266 firmware rules perfectly:**
- **Zero blocking, zero TLS, zero TCP handshake:** Unlike HTTP polling (`worker_sync`), a raw lwIP `udp_recv()` callback copies 256 bytes into a staging buffer in **< 10 µs** and sets a `video_active_until_ms = millis() + 3000` lease.
- **Instant fallback:** Stop streaming and after 3 seconds the panel seamlessly transitions back to the clock / Worker state.
- **Standard tooling out of the box:** Supporting **DDP (port 4048)** makes the panel show up immediately as a live display target for **xLights**, **WLED sync**, **LedFX (audio-reactive visualizers!)**, and a 20-line Python/`ffmpeg` pipeline:
  - *Live webcam mirror / motion-tracking eye* (running OpenCV/MediaPipe on a desktop or Raspberry Pi, streaming 16×16 8-bit frames at 30–60 fps!).
  - *Live desktop / music / Spotify spectrum / ambient lamp mirror* (using aspect-aware `2:3` downsampling for OBEGRÄNSAD's rectangular pixel pitch!).
  - *Iconic retro demos* (Bad Apple, Doom, Game Boy feed, shader toys, weather radar loop).
  - *Browser webcam / canvas streamer* via a tiny local WebSocket→UDP relay (or direct LAN bridge).
- **Offline Flash Clips (`blinkenbox/videoplayer` style):** For standalone short loops (e.g. an eye-blink sprite bank like Sprite_tm's `eye.raw` or a 10-second RLE `.fk` animation), 150 frames × 256 B = ~38 KB raw (~10–20 KB RLE) fits comfortably in ESP8266 `PROGMEM` flash (read in the main loop, *never* inside the NMI ISR!).

### Path B — On-Device Camera & Reactive Vision (Spritesmods ESP32-CAM Style)

If we ever build a second unit (e.g. a FREKVENS cube or an ESP32-S3-CAM OBEGRÄNSAD) with an embedded camera, Sprite_tm's four hard-won engineering tricks are gold:
1. **Disable camera Auto-Gain & Auto-Exposure:** Otherwise the camera shutter beats against the BCM refresh cycle and pumps brightness wildly. Implement slow manual exposure control *excluding* pixels illuminated by the panel's own LEDs.
2. **Startup LED-bleed calibration mask:** Take two calibration frames at boot (near-camera LEDs ON vs. far LEDs ON), subtract them, and permanently mask out contaminated sensor pixels.
3. **Physical optical baffle:** Aluminum tape bezel + matte black acrylic paint around the diffuser aperture stops internal light piping into the lens.
4. **Blind motion detection during display changes:** In a dark room, the panel's own blink reflects off nearby furniture and tricks motion tracking into chasing itself. Pause motion updates for 1–2 camera frames whenever the LED image changes.

---

## 6. Proposed Performance & Quality Upgrades (Actionable Roadmap)

Ranked from lowest-risk pure-software wins (zero rewiring) to optional hardware and live-video upgrades.

| Priority | Proposal | Hardware Needed? | Key Impact | Effort / Risk |
|---|---|---|---|---|
| **P1** | **Dirty-canvas packing skip + fused single-pass `canvas_to_hspi_words()`** | None | **~95% less `update()` CPU** on static screens (clock/bitmaps) while ISR still refreshes hardware at 200 Hz; **~35% faster** active-frame packing; deletes intermediate `frame_[16]` | Low / Very safe (bit-exact host test) |
| **P2** | **Inline `ccount` short-pulse LSB roll-up (`on_us < 15 µs`) + tightened dead time (`24 + 33 = 57 µs`)** | None | Drops ON-time floor from **10 µs → ~1 µs**: **keeps all 7/8 planes (128–256 levels) down to 3% night-mode brightness** (zero plane-dropping!), cuts NMI rate 14–28% when dimmed, pushes 7/8-bit refresh to **245–248 Hz** (above Batsocks' 240 Hz floor & exact **4× VSync** of 60 fps!) | Medium / Visual + hardware verify |
| **P3** | **Per-pixel CIE 1931 lightness LUT (+ optional 2-frame FRC temporal dithering)** | None | Visually uniform per-pixel greyscales across Lava, Cube, Snake, Maze, and live video; 2-frame FRC at 245 Hz gives **8–9 bit perceived smoothness** at 7-bit hardware cost | Low–Med / Tune in `sim/` + hardware |
| **P4** | **Pluggable `panel_type` (`obegraensad` / `frekvens` / `linear`) + `overlap_shift` mode** | Optional (`74AHCT125` for 5 V OBEGRÄNSAD; **none** for 4 V FREKVENS!) | Drop-in FREKVENS & generic panel support; with `overlap_shift: true`, dead time collapses **68 µs → ~2 µs/plane**, NMI rate drops **33–66%**, peak duty hits **~99%**, and 16 MHz HSPI unlocks **10-bit CIE @ 320 Hz** | Medium / Clean YAML switch |
| **P5** | **Split-MSB / MIBAM plane ordering (or alternating cycle direction)** | None | Eliminates BCM midpoint fade flicker (`63 ↔ 64`) and doubles apparent bright-pixel flicker rate (~400 Hz) for 0–1 extra shifts/cycle | Low–Med / Easy A/B test |
| **P6** | **Non-blocking 60 fps UDP / DDP live video component (`components/udp_video/`)** | None | Turns the panel into a 30–60 fps live video / visualizer display (266 B/frame, 15.6 KB/s) with automatic 3 s timeout back to clock/Worker | Medium / New component + host sender script |
| **Bonus** | **160 MHz ESP8266 CPU clock (`board_build.f_cpu: 160000000L`)** | None | Halves ISR entry/exit latency, animation render time, packing time, and UDP parsing time; Timer1 (`TIM_DIV16`) and HSPI still derive from the 80 MHz peripheral bus (only `BCM_LATCH_CYCLES` scales `80 → 160`) | Trivial / Check thermal & WiFi stability |

### Quick Code Sketches for the Top Two Software Wins

**P1 — Dirty-frame skip + fused single-pass packing (`obegraensad_panel.cpp` / `panel_map.h`):**
```cpp
// In BCM mode, the Timer1 NMI ISR continuously resends bcm_buf_[bcm_front_] at ~200 Hz,
// so glitched frames still heal every 5 ms even if update() skips re-packing identical frames.
if (memcmp(this->screen_.plane, this->last_packed_.plane, sizeof(this->screen_.plane)) == 0) {
  return;
}
this->last_packed_ = this->screen_;
// Precompute word_perm_[8][32] once in setup() so each plane packs straight into uint32_t words[8]
// with zero intermediate frame_[16] buffer and zero second pack_frame_words() pass.
```

**P2 — Batsocks-style inline `ccount` short-pulse roll-up (`LATCH_AND_SHOW`):**
```cpp
if (!this->bcm_off_ && on_us > 0 && on_us < BCM_INLINE_THRESHOLD_US) {
  // Time short ON pulses (1..14 us) directly with CPU cycles:
  // eliminates the 10 us Timer1 floor, prevents night-mode plane-dropping,
  // and saves 1 full NMI per short plane.
  const uint32_t on_cycles = static_cast<uint32_t>(on_us) * BCM_CYCLES_PER_US;
  GPOC = this->oe_mask_;  // LEDs ON
  const uint32_t t_on = ESP.getCycleCount();
  while ((ESP.getCycleCount() - t_on) < on_cycles) {
  }
  GPOS = this->oe_mask_;  // LEDs OFF (0 mA rail)
  // Advance directly to next plane and arm BLANK_SETTLE in this same ISR trip.
}
```

### Recommended Execution Order (Whenever Ready)
1. **Start with P1 + P2** (pure software, immediate win: ~245 Hz VSync-aligned refresh, zero night-mode plane-dropping, 95% lower idle CPU).
2. **Add P3** (per-pixel CIE 1931 LUT — makes existing animations *and* future live video look dramatically richer).
3. **Add P6** (UDP/DDP live video receiver + tiny Python/`ffmpeg` webcam/video streamer) to unlock live video right on the current D1 Mini.
4. **Add P4 + optional `74AHCT125`** whenever adapting to a FREKVENS unit or pushing past 8-bit / 300+ Hz.

---

## 7. Sources & References

- **Local engineering notes:** [HSPI_JOURNEY.md](HSPI_JOURNEY.md), [BCM_JOURNEY.md](BCM_JOURNEY.md), [components/obegraensad_panel/NOTES.md](components/obegraensad_panel/NOTES.md)
- **Spritesmods (Jeroen Domburg):** [Frekvens LED box hack — Page 2 (Teardown)](https://spritesmods.com/?art=frekvens&page=2), [Page 3 (Hardware)](https://spritesmods.com/?art=frekvens&page=3), [Page 4 (Software & BAM)](https://spritesmods.com/?art=frekvens&page=4), and source [`Spritetm/esp32-frekvens`](https://github.com/Spritetm/esp32-frekvens) (`main/display.c`, `main/val2pwm.c`)
- **Batsocks (Nigel Batten):** [LED dimming using Binary Code Modulation — Page 3 (BCM & Roll-Up)](https://www.batsocks.co.uk/readme/art_bcm_3.htm), [Page 4 (Flicker & Gamma)](https://www.batsocks.co.uk/readme/art_bcm_4.htm), [Page 5 (Summary)](https://www.batsocks.co.uk/readme/art_bcm_5.htm)
- **Blinkenbox:** [`eldstal/blinkenbox`](https://github.com/eldstal/blinkenbox) (`matrix.py`, `fb.py`, `fb_ffi/src/framebuddy.c`, `videoplayer/video.py`, `pix/socketserver.py`)
- **IKEA Panel Ecosystem:** [`ph1p/ikea-led-obegraensad`](https://github.com/ph1p/ikea-led-obegraensad) (`src/screen.cpp`), [`VIPnytt/Frekvens`](https://github.com/VIPnytt/Frekvens) (`DisplayService.cpp`, `IkeaFrekvens.h`, `IkeaObegransad.h`), [`frumperino/FrekvensPanel`](https://github.com/frumperino/FrekvensPanel)
- **BCM / Matrix Theory & Standards:** CIE 1931 lightness ([ledshield.wordpress.com](https://ledshield.wordpress.com/2012/11/13/led-brightness-to-your-eye-gamma-correction-no/)), MIBAM (Mirror-Image BAM), [`hzeller/rpi-rgb-led-matrix`](https://github.com/hzeller/rpi-rgb-led-matrix), [`mrfaptastic/ESP32-HUB75-MatrixPanel-DMA`](https://github.com/mrfaptastic/ESP32-HUB75-MatrixPanel-DMA), SCT2024 / MBI5024 constant-current shift-register datasheets, and [DDP (Distributed Display Protocol)](http://www.3waylabs.com/ddp/)
