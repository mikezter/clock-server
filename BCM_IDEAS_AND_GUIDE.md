# Shift-Register LED Matrices, BCM/BAM & Live Video: A Field Guide and Idea Collection

*A cohesive technical reference, timing handbook, and hobbyist guide merging our IKEA OBEGRÄNSAD ESP8266 driver journey ([HSPI_JOURNEY.md](HSPI_JOURNEY.md), [BCM_JOURNEY.md](BCM_JOURNEY.md)) with six major community approaches: **Spritesmods** (`esp32-frekvens`), **Batsocks** (`art_bcm`), **Blinkenbox** (`eldstal/blinkenbox`), **`ph1p/ikea-led-obegraensad`**, **`VIPnytt/Frekvens`**, and the **MIBAM / HUB75** literature.*

---

## 1. Short Overview: What We Share, What We Missed, and What Comes Next

Every IKEA **OBEGRÄNSAD** and **FREKVENS** 16×16 LED panel is electrically the same beast: **16 constant-current 16-channel shift registers** (`SCT2024` / `MBI5024`) wired in one 256-bit daisy chain with four signals — `CLK` (clock), `IN`/`DA` (data), `CLA`/`LAK` (storage latch), and `EN`/`OE` (active-low output enable). The chips have **zero built-in grayscale**: every LED is strictly ON or OFF. Getting smooth grey shades without flickering or starving Wi-Fi is purely a firmware and signal-integrity game.

### What we already do in the same (or a stronger) way

- **Hardware SPI burst transfers:** Like Spritesmods (`esp32-frekvens`), `ph1p`, and `VIPnytt`, we push all 256 bits via hardware SPI instead of bit-banging. On the ESP8266 we write the `SPI1` registers directly (`8 MHz`, `32.0 µs` wire burst into the 64-byte hardware FIFO `SPI1W0..7`) so `GPIO12` (`D6`, MISO) stays free for `CLA` Latch without touching boot-strapping pin `GPIO15`.
- **Binary Code Modulation (BCM / BAM):** Like Batsocks and Spritesmods, we trade 255 uniform PWM slices for `N` binary-weighted bit planes (`1 : 2 : 4 : … : 2^(N-1)`), cutting SPI traffic and RAM by **16×–32×**.
- **Pre-transposed double-buffered bit planes:** Just like Batsocks' `g_timeslice[8]` and Blinkenbox's pre-packed DMA buffers, our `BcmBuffer::words[PLANES][8]` keeps every plane ready as 8 × `uint32_t` words in DRAM (only `448 B` total at 7-bit, `512 B` at 8-bit) and swaps atomically at plane 0.
- **Signal/power isolation:** Blinkenbox's README warns in all caps to separate the power wire from the signal harness to stop weird artifacts; we hit the same physics and solved it both physically (+8 dB Wi-Fi RSSI after rerouting) and electrically (guaranteeing `EN = HIGH` / `0 mA` LED load during every 8 MHz shift).

### High-value takes we hadn't tapped yet

1. **The 4 V vs. 5 V `$V_{IH}$` threshold revelation (Spritesmods + SCT2024 datasheet):** FREKVENS runs at **4 V** ($V_{IH} = 0.7 \times 4\text{ V} = 2.8\text{ V}$), giving 3.3 V logic `+0.5 V` of noise margin — that's why Sprite_tm could leave `EN` permanently LOW and **overlap** shifting plane `p+1` while plane `p` is glowing (`1` ISR/plane, `0 µs` dead time). OBEGRÄNSAD runs at **5 V** ($V_{IH} = 3.5\text{ V}$), giving bare 3.3 V logic *negative* margin — which explains why our unblanked 100% brightness shifts glitched until we blanked `EN`. Adding a €0.30 `74AHCT125` level shifter (or running on a 4 V FREKVENS) unlocks overlapped shifting on our driver too.
2. **Sub-10 µs inline LSB roll-up (Batsocks' "masochistic optimization"):** Instead of dropping LSB planes below a `10 µs` Timer1 ISR floor (which capped full-depth dimming at `28%` on 7-bit and `50%` on 8-bit), timing short `2..9 µs` pulses inline with `ESP.getCycleCount()` inside the same NMI saves an entire interrupt *and* keeps full 7-bit depth down to `5.6%` (and 8-bit down to `10%`). *(Implemented in Package 2!)*
3. **Per-pixel CIE 1931 lightness LUT (Spritesmods `val2pwm.c` & Batsocks part 4):** We currently curve only the *global* brightness slider (`level²`), not individual pixels. Once per-pixel CIE gamma compresses the dark end, **`8bit_60fps` stops being overkill and becomes essential** — and combining it with 1–2 bits of **temporal dithering (FRC)** (like `hzeller/rpi-rgb-led-matrix`) synthesizes perceptual 9–10 bit fades.
4. **240 Hz saccade flicker floor & Split-MSB / MIBAM:** Batsocks explains why 48 Hz film math fails for LEDs — darting eyes turn low-frequency LEDs into dotted trails — recommending `≥ 240 Hz`. Meanwhile, **Mirror-Image BAM (MIBAM)** splits the long MSB pulse (`MSB/2`, lower planes, `MSB/2`) to halve the longest continuous glow and kill `127 ↔ 128` midpoint transition flashes.
5. **Per-pixel phase staggering (`ph1p`):** Spreading pixel turn-on phases (`idx * 37`) flattens peak current draw — directly illuminating why all-white (Image 11) browned out our D1 Mini's Wi-Fi.
6. **Direct single-pass HSPI packing & identical/zero-plane shortcuts (inspired by Blinkenbox `framebuddy.c` & `ph1p`):** Skipping intermediate `frame_[16]` buffers, short-circuiting all-zero planes, and `memcpy`-ing identical planes (which cuts clock/bitmap packing work by **~85%**!). *(Implemented in Package 2!)*
7. **Live Video at 60 fps over plain UDP / DDP:** A 16×16 8-bit grayscale frame is **256 bytes** — one single UDP packet (`15.4 KB/s` at 60 fps!). Alongside Blinkenbox's offline RLE video player and Spritesmods' local ESP-CAM, a non-blocking lwIP UDP/DDP receiver turns the panel into a real-time 60 fps grayscale video monitor over Wi-Fi.

---

## 2. Full Timing, Architecture & Measurement Tables

### 2.1 Cross-Project Architecture Comparison

All numbers below are verified directly from each project's source code and datasheets.

| Project / Driver | MCU & Clock | Shift Transport | Modulation Strategy | Grey Levels | Full-Cycle Refresh | IRQs / sec | Frame RAM (double-buf) | Global Dimming |
|---|---|---|---|---:|---:|---:|---:|---|
| **Ours (`7bit_60fps`, baseline)** | ESP8266 80 MHz | HSPI 8 MHz (`32 µs`) | 7-bit BCM, 0 mA blanked (`68 µs` dead) | 128 | **198.1 Hz** | 4,160 | **448 B** | Integrated BCM + LSB drop `< 10 µs` |
| **Ours (`7bit_60fps`, Pkg 2 roll-up)** | ESP8266 80/160 MHz | HSPI 8 MHz (`32 µs`) | 7-bit BCM, 0 mA blanked + `2..9 µs` inline roll-up | 128 | **198.1–218.7 Hz** | 4,160 (↓ on dim) | **448 B** | Full 7-bit down to **5.6%**; 6-bit @ 3% |
| **Ours (`8bit_60fps`, Pkg 2 roll-up)** | ESP8266 80/160 MHz | HSPI 8 MHz (`32 µs`) | 8-bit BCM, 0 mA blanked + `2..9 µs` inline roll-up | 256 | **177.2–195 Hz** | 4,252 (↓ on dim) | **512 B** | Full 8-bit down to **10%**; 6-bit @ 3% |
| **Ours (Projected Overlapped + 74AHCT125 / 4 V)** | ESP8266 80/160 MHz | HSPI 8 MHz (`32 µs`) | 8-bit BCM (`LSB=16 µs`), shift-while-lit + tail-blank | 256 | **243.0 Hz** | ~2,200 | **512 B** | Integrated BCM + inline roll-up |
| **Spritesmods (`esp32-frekvens`)** | ESP32 240 MHz | SPI 10 MHz (`25.6 µs`) | 8-bit BAM (`LSB=50 µs`), overlapped + CIE 1931 | 256 | 78.3 Hz | 627 | 512 B | None (`EN` tied LOW) |
| **Blinkenbox (`eldstal`)** | RP2040 125 MHz | PIO (25 MHz) + 2× DMA | 5-bit Pre-expanded BCM (32 uniform frames) | 32 | ~62.5 Hz | **0** | 2,048 B | Async 8 MHz PWM on `EN` |
| **`ph1p/ikea-led-obegraensad`** | ESP8266 / ESP32 | SPI 10 MHz | 64-slice Bit-Reversed + Phase-Staggered PWM | 64 | 48.8 / 78.1 Hz | 3,125 / 5,000 | 4,096 B | Multiplied into pixel values |
| **`VIPnytt/Frekvens`** | ESP32 240 MHz | SPI | 255-slice Counting-Sort PWM | 256 | ~72 Hz | ~18,360 | 8,160 B (1×) | Hardware LEDC PWM (`γ = 2.8`) |
| **Batsocks (`art_bcm_3`)** | ATmega8 8 MHz | Direct Port D (8 LEDs) | 8-bit BCM (64-cycle tick) | 256 | 488 Hz | 3,906 | 8 B | None |

### 2.2 Hardware & Bus Electrical Limits

| Parameter | SCT2024 / MBI5024 Spec | 4 V FREKVENS | 5 V OBEGRÄNSAD (bare 3.3 V ESP) | 5 V OBEGRÄNSAD (+ 74AHCT125) |
|---|---|---|---|---|
| Supply voltage $V_{DD}$ | 3.3 V – 5.5 V | **4.0 V** | **5.0 V** | **5.0 V** |
| Input High threshold $V_{IH(\min)}$ | $0.7 \times V_{DD}$ | **2.80 V** | **3.50 V** | **2.00 V** (TTL input on AHCT) |
| ESP8266 / ESP32 $V_{OH}$ margin | $V_{OH} \approx 3.3\text{ V}$ | **+0.50 V** (safe) | **−0.20 V** (relies on typ. threshold + 0 mA rail!) | **+1.30 V** into AHCT, **+1.50 V** into SCT2024 |
| Max cascade clock $f_{CLK(\max)}$ | 25 MHz | 10–12.5 MHz tested | **8 MHz** tested clean (`16 MHz` blank!) | 16–20 MHz reachable (`16 µs` / 256 bits) |
| Min Latch pulse $t_{w(LE)}$ | ~20–40 ns | 1 µs (`ets_delay_us(1)`) | **1 µs** (`cpu_mhz_` cycles) | ≥ 100 ns |
| Min Output-Enable pulse $t_{w(OE)}$ | 70 ns (MBI5024) / 180 ns (SCT2024) | unused | **2 µs** (inline floor, >10× margin) | **2 µs** (or sub-µs) |
| ESP8266 HSPI FIFO capacity | — | — | **64 bytes = 512 bits** (`SPI1W0..15`) | 1× panel = 32 B; **2× chained = 64 B** |

### 2.3 What Happens When: Microsecond-by-Microsecond Event Timeline

#### A. Current 0 mA Quiet-Rail State Machine (`obegraensad_panel.cpp`, `7bit_60fps`, 100% brightness)

```mermaid
sequenceDiagram
    participant Loop as Main Loop (16 ms / 60 fps)
    participant ISR as Timer1 NMI ISR (5 MHz, 0.2 µs/tick)
    participant SPI as HSPI FIFO (8 MHz, 32 µs/burst)
    participant Panel as SCT2024 Chain (CLA / EN)

    Note over Loop: Render animation -> Canvas (7 planes)
    Loop->>Loop: bcm_swap_pending_ = false + __sync_synchronize()
    Loop->>Loop: Direct single-pass pack -> bcm_buf_[back].words[0..6]
    Loop->>Loop: __sync_synchronize() + bcm_swap_pending_ = true

    rect rgb(35, 45, 65)
    Note over ISR,Panel: Per Active Plane p (e.g. p=0 MSB = 2304 µs ... p=6 LSB = 36 µs)
    ISR->>Panel: [t=0 µs] State 0 BLANK_SETTLE: GPOS = oe_mask_ (EN HIGH, 0 mA)
    Note over ISR: If next==0 and swap_pending: bcm_front_ ^= 1 (atomic)
    ISR->>ISR: Arm T1L = settle_us[p] * 5 (>= 30 µs rail settle) -> return (~2 µs)
    ISR->>SPI: [t=30 µs] State 1 SHIFT_START: Copy 8x uint32_t -> SPI1W0..7, kick SPIBUSY
    ISR->>ISR: Arm T1L = 38 * 5 (190 ticks = 38 µs) -> return (~3 µs)
    Note over SPI: Hardware shifts 256 bits @ 8 MHz (32.0 µs wire) while CPU runs Wi-Fi/loop
    ISR->>Panel: [t=68 µs] State 2 LATCH_AND_SHOW: CLA HIGH 1 µs -> LOW, GPOC = oe_mask_ (EN LOW)
    alt on_us[p] >= 10 µs (Timer path)
        ISR->>ISR: Arm T1L = on_us[p] * 5 -> return (~3 µs)
        Note over Panel: LEDs glow for on_us[p] µs
    else 2 <= on_us[p] < 10 µs (Inline LSB roll-up, dimmed)
        ISR->>ISR: Busy-wait ccount for on_us[p] * cpu_mhz_ cycles (2..9 µs)
        ISR->>Panel: GPOS = oe_mask_ (EN HIGH, 0 mA), advance to next plane
        ISR->>ISR: Arm T1L = settle_us[next] * 5 -> return (saves 1 full NMI!)
    end
    end
```

#### B. Exact Timing Budget Across Configurations

Every row below obeys $T_{\text{frame}} = \sum_{p=0}^{N-1} t_{\text{on},p} + N \cdot t_{\text{dead}}$, $f_{\text{BCM}} = 10^6 / T_{\text{frame}}$, and $\text{Duty}_{\text{peak}} = \frac{\sum t_{\text{on}}}{T_{\text{frame}}}$.

| Mode / Configuration | Planes ($N$) | Levels | `LSB_US` | Dead / Plane | Lit Total | Dead Total | Frame Period | Refresh | Peak Duty | NMI / s | Full-Depth Dim Floor |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `4bit_30fps` (baseline) | 4 | 16 | 320 µs | 68 µs | 4,800 µs | 272 µs | 5,072 µs | 197.2 Hz | 94.6% | 2,366 | 3.1% (timer) / 3.0% (cap) |
| `6bit_60fps` (Pkg 2 roll-up) | 6 | 64 | 72 µs | 68 µs | 4,536 µs | 408 µs | 4,944 µs | 202.3 Hz | 91.7% | 3,641 | **3.0%** (all 6 planes stay active!) |
| **`7bit_60fps` (clock default, Pkg 2)** | **7** | **128** | **36 µs** | **68 µs** | **4,572 µs** | **476 µs** | **5,048 µs** | **198.1 Hz** | **90.6%** | **4,160** | **5.6%** full 7-bit; **6-bit @ 3%** |
| **`8bit_60fps` (Pkg 2)** | **8** | **256** | **20 µs** | **68 µs** | **5,100 µs** | **544 µs** | **5,644 µs** | **177.2 Hz** | **90.4%** | **4,252** | **10.0%** full 8-bit; **6-bit @ 3%** |
| Custom `7bit` fast (Pkg 2 roll-up) | 7 | 128 | 24 µs | 68 µs | 3,048 µs | 476 µs | 3,524 µs | **283.8 Hz** | 86.5% | 5,959 | 8.3% full 7-bit |
| Custom `8bit` fast (Pkg 2 roll-up) | 8 | 256 | 12 µs | 68 µs | 3,060 µs | 544 µs | 3,604 µs | **277.5 Hz** | 84.9% | 6,659 | 16.7% full 8-bit |
| Projected Overlapped (4 V / 74AHCT125) | 7 | 128 | 36 µs | ~2 µs | 4,572 µs | 14 µs | 4,586 µs | **218.1 Hz** | **99.7%** | **1,526** | 5.6% full 7-bit |
| Projected Overlapped 8-bit (4 V / 74AHCT125) | 8 | 256 | 16 µs | 2 µs (+18 µs tail on LSB) | 4,080 µs | 34 µs | 4,114 µs | **243.1 Hz** | **99.2%** | **~2,200** | 12.5% full 8-bit |

#### C. Dimming Behavior Comparison: Before vs. After Package 2 Inline LSB Roll-Up (`7bit_60fps`, `LSB = 36 µs`)

| Brightness (Duty) | Before (`BCM_MIN_ON_US = 10 µs`) | After (`2..9 µs` inline roll-up) | Gain |
|---|---|---|---|
| **100%** (100%) | 7 planes (`2304, 1152, 576, 288, 144, 72, 36`) | 7 planes (`2304, 1152, 576, 288, 144, 72, 36`) | Identical |
| **20%** (~42% slider) | 6 planes (`461, 230, 115, 58, 29, 14, —`) | **7 planes** (`461, 230, 115, 58, 29, 14, 7*`) | **2× grey levels** (128 vs 64), −1 NMI on p6 |
| **10%** (~27% slider) | 5 planes (`230, 115, 58, 29, 14, —, —`) | **7 planes** (`230, 115, 58, 29, 14, 7*, 4*`) | **4× grey levels** (128 vs 32), −2 NMIs |
| **3%** (1% night slider) | 4 planes (`69, 35, 17, 10, —, —, —`) | **6 planes** (`69, 35, 17, 9*, 4*, 2*, —`) | **4× grey levels** (64 vs 16), −3 NMIs |

*\* = timed inline via cycle counter (`ESP.getCycleCount()`) inside `LATCH_AND_SHOW` — zero extra Timer1 interrupt!*

### 2.4 Real Measurements & How to Measure Everything

Measured on our Wemos D1 Mini (ESP8266 @ 80 MHz) via `ESP.getCycleCount()` over 5 × 10 s windows (see [HSPI_JOURNEY.md](HSPI_JOURNEY.md) & [BCM_JOURNEY.md](BCM_JOURNEY.md)):

| Measurement | Tool / Method | Observed Result | What It Proved |
|---|---|---|---|
| Bit-bang frame shift | `log_timing: true` (`ccount`) | `769.9 / 773.9 / 832.5 µs` (min/avg/max) | `+60 µs` spikes when Wi-Fi ISRs hit mid-shift; too slow for BCM |
| HSPI 1 / 4 / 8 / 16 MHz sweep | `log_timing: true` (`ccount`) | `262.8` / `69.7` / **`37.6`** / `30.2 µs` (blank!) | **8 MHz** (`32 µs` wire + `5.6 µs` overhead) is the 3.3 V ceiling with 2× margin |
| Flicker root-cause isolation | Set `display_update_interval: 2s` | Rock-solid while SPI idle | 100% of glitches came from shift-out colliding with LED current / `EN` edges |
| Rail turn-off settle threshold | Sweep `BCM_SETTLE_US` at ≥ 91% duty | `15 µs`: slight 3–5 bit glitch; `21 µs`: clean; **`30 µs`**: locked in | Shared `5V`/`GND` capacitance + LED turn-off needs ≥ 21 µs to hit 0 mA |
| Timer1 IRQ 9 vs. NMI debug | Dump `T1C`, `T1L`, `T1V`, `TEIE`, `IE`, `isr` | `TCIS=1` yet `isr=0` on IRQ 9; NMI fires reliably | ESP8266 Arduino core routes FRC1 cleanly via `ETS_FRC_TIMER1_NMI_INTR_ATTACH` |
| Bit-exactness regression | Host C++ test comparing old vs. new path across all 4 rotations | 0 mismatches (verified to fail on injected bug) | Safe refactoring of `panel_map.h` without touching hardware |
| Animation regression | `sim/golden.sh` (host `animsim`) | Exact hash match across all animations | Animations stay decoupled from driver internals |

---

## 3. The Deep Dive: Understanding Shift-Register BCM (Hobbyist Edition)

### Why Plain PWM Collapses on 256 LEDs — and Why BCM / BAM Saves the Day

If you dim a single LED on an Arduino with `analogWrite()`, a hardware timer counts from `0` to `255` and flips one pin. Try doing that across **256 LEDs behind a serial shift-register chain** and the math explodes: to get 8-bit grayscale (256 brightness levels) at a flicker-free `200 Hz`, you would have to shift all 256 bits **255 times per frame** — `200 × 255 = 51,000` full frames per second, or `13.1 MHz` of nonstop SPI traffic with zero pauses, burning `8 KB` of RAM just to store 255 bitmaps (which is why `VIPnytt/Frekvens` on a 240 MHz ESP32 needs 8 KB of DRAM and ~18,360 IRQs/sec just to hold ~72 Hz).

**Binary Code Modulation (BCM)** — also called **Bit Angle Modulation (BAM)**, two names for the exact same trick — asks a much smarter question: *if a pixel's brightness is already written in binary, why repeat the same state 128 times when you can just leave it ON for 128 ticks?*

Take an 8-bit brightness value like `85` (`01010101` in binary, ~33%):
- Show **bit 0** for **1 unit** of time (`1 × LSB_US`)
- Show **bit 1** for **2 units**
- Show **bit 2** for **4 units**
- …
- Show **bit 7** for **128 units**

Sum up the ON slices: `1 + 4 + 16 + 64 = 85` out of `255` ticks — the exact same average light output as 255-slice PWM, using only **8 shifts instead of 255** (a **32× reduction** in bus traffic, interrupts, and RAM!). And as Batsocks points out, BCM's CPU cost scales only with *bit depth*, never with *channel count*: 8 LEDs and 256 LEDs both take 8 interrupts per cycle.

### Where 8-Bit BAM Already Sits in Our Journey (and Why 7-Bit Won First)

Before our [HSPI rewire](HSPI_JOURNEY.md), bit-banging 256 bits took `770 µs`. Eight planes would burn `6.16 ms` just shifting — game over before the LEDs even lit up. Moving to direct-register **8 MHz HSPI** dropped a plane to `32 µs` on the wire, which immediately unlocked 4-, 6-, 7-, and **8-bit BAM** on an 80 MHz ESP8266.

In fact, we **already have** a validated `8bit_60fps` preset in [display.py](components/obegraensad_panel/display.py):
- `LSB_US = 20 µs` → plane ON-times `2560, 1280, 640, 320, 160, 80, 40, 20 µs` (`5,100 µs` lit) + `8 × 68 µs` (`544 µs` blank+shift dead time) = `5,644 µs` → **177.2 Hz**, ~4,250 NMI IRQs/s, and only `512 B` of double-buffered DRAM.
- [canvas.h](components/obegraensad_panel/canvas.h) already accepts 8-bit pixel levels (`0..255`) and slices `level >> (7 - p)`, so `8bit_60fps` uses all 8 bits natively.

So why did we default `obegraensad-clock.yaml` to **`7bit_60fps`** instead of `8bit_60fps`? Two honest engineering reasons:
1. **Dimming headroom vs. the Timer1 floor:** Originally, our ISR enforced a `10 µs` minimum Timer1 pulse. With `LSB_US = 20 µs`, global dimming dropped bit 0 the moment duty dipped below `50%` (`2×` headroom), while `7bit_60fps` (`36 µs`) held full depth down to `28%` and ran faster (**198.1 Hz** vs. **177.2 Hz**, closer to Batsocks' `240 Hz` saccade guideline). *(With Package 2's inline `2..9 µs` cycle-counted LSB roll-up, `8bit_60fps` now holds full 8-bit depth all the way down to `10%`, and `7bit_60fps` down to `5.6%`!)*
2. **Per-pixel CIE lightness isn't wired up yet:** Human vision is roughly logarithmic — the jump from `1%` to `2%` duty looks huge, while `98%` to `99%` is invisible. Without a per-pixel CIE 1931 lookup table (like Sprite_tm's `val2pwm.c`), bit 0 at the bright end is wasted. **The moment you add per-pixel CIE gamma** — for silky animations, anti-aliased shapes, or **live video** — dark shades get compressed heavily into the bottom few percent of duty cycle, and that is exactly where 8-bit BAM (especially paired with temporal dithering) stops being nice-to-have and becomes night-and-day better.

### The 0.2 V Hardware Trap: Why Sprite_tm Shifted While Lit and We Couldn't

Comparing `Spritetm/esp32-frekvens` with our OBEGRÄNSAD uncovers a classic mixed-signal lesson every LED hacker hits eventually:

Both panels use `SCT2024` / `MBI5024` constant-current shift registers whose CMOS Schmitt inputs specify:
$$V_{IH(\min)} = 0.7 \times V_{DD}$$

- On IKEA **FREKVENS**, the internal power supply is **4.0 V** → $V_{IH(\min)} = 2.80\text{ V}$. A 3.3 V ESP32/ESP8266 output clears that bar by **`+0.50 V`**. Sprite_tm could leave `EN` tied LOW forever and shift plane `p+1` over 10 MHz SPI *while plane `p` was still glowing* — taking advantage of the shift register's internal double buffer (`shift register` → `CLA` → `output latch`) for **zero dead time and 1 interrupt per plane**.
- On IKEA **OBEGRÄNSAD**, the internal supply is **5.0 V** → $V_{IH(\min)} = 3.50\text{ V}$. A bare 3.3 V ESP8266 pin actually sits **`0.20 V` below** the worst-case datasheet threshold! It works in practice because typical silicon trips around ~3.0–3.2 V — *until* 200 LEDs turn on through thin shared `5V`/`GND` wires, lifting ground by just `0.2 V` and pushing a `3.3 V` clock edge right into the dead zone.

That single equation explains **three** mysteries across our sources:
1. Why our OBEGRÄNSAD glitched at 100% brightness (no PWM edges at all!) until we briefly pulled `EN` HIGH (`0 mA`) for every shift.
2. Why `16 MHz` SPI stayed completely blank on bare 3.3 V logic while `8 MHz` was rock-solid.
3. Why Blinkenbox's README warns *"Separate the red VSYS cable from the signal wires!! Otherwise you'll likely get strange artefacts."*

And it hands us a clean upgrade path: if you ever drop a €0.30 **`74AHCT125`** (TTL-threshold 3.3 V → 5 V buffer) onto `CLK`/`IN`/`CLA`, our ESP8266 gets `+1.5 V` of margin and can switch to **overlapped shift-while-lit** — slashing NMI load by **3×**, jumping peak brightness from 90.6% to **99.5%**, and pushing full **8-bit BAM to 243 Hz** (`LSB = 16 µs`, tail-blanking only the single `16 µs` LSB plane by `18 µs` while the 32 µs SPI burst finishes)!

### Four Philosophies of Shift-Register Grayscale

Looking across all six repositories reveals four distinct ways makers bend shift registers into grayscale displays:

1. **Timer-Weighted BCM (Ours, Spritesmods, Batsocks):**
   `N` planes in RAM, exponentially weighted hold times. Best RAM footprint (`512 B` for 8-bit double-buffered), highest refresh rates (`177–280+ Hz`), lowest bus bandwidth. Needs either a quiet-rail blank (safe on bare 3.3 V → 5 V) or overlapped shift (requires clean logic margins).
2. **Pre-Expanded Autonomous DMA + PIO BCM (Blinkenbox):**
   Repeats each bit plane `1, 2, 4, 8, 16` times in memory (`abbccccddddddddeeeeeeeeeeeeeeee` = 32 uniform 32-byte frames = `1 KB/buffer`), then chains two RP2040 DMA channels (`main_dma` pumps frames into a 12-instruction PIO shifter, then triggers `trigger_dma` which reloads `FRONT_BUFFER_PTR_ADDR` back into `main_dma`!). **Zero CPU, zero interrupts!** The catch: memory and wire bandwidth scale as $2^N$ instead of $N$, so 5-bit (32 frames) is the sweet spot (~62.5 Hz); 8-bit would need `8 KB/buffer` and `255` bursts. *(Note: people often ask if ESP8266's **I2S DMA** can copy Blinkenbox. Not without external glue — I2S outputs `BCK`, `DATA`, and `WS`, where `WS` toggles every 16/32 bits rather than once every 256 bits, so it can't drive `CLA` natively.)*
3. **Bit-Reversed, Phase-Staggered Uniform PWM (`ph1p/ikea-led-obegraensad`):**
   Uses 64 uniform slices (`4 KB` double-buffered), visiting thresholds in **bit-reversed order** (`0, 32, 16, 48, 8, 40, …`) so dim pixels pulse evenly across the frame instead of clumping at the start, *and* adds a per-pixel prime offset (`idx * 37 * step`) so LEDs never all turn on in the same tick. Clever current-smoothing! The tradeoff: 8–9× more RAM and much lower full-cycle refresh (`49 Hz` on ESP8266) than BCM.
4. **Counting-Sort Uniform PWM (`VIPnytt/Frekvens`):**
   Uses an $O(N)$ counting sort to build 255 monotonic bit-planes (`8 KB` RAM) and blasts them out at ~18,360 IRQs/sec on a 240 MHz ESP32, leaving global dimming to hardware LEDC PWM (`γ = 2.8`). Clean on ESP32, impossible on an 80 MHz ESP8266.

### Beating the Human Eye: Flicker, Gamma, MIBAM & Dithering

Even after your oscilloscope shows crisp square waves, human biology has four traps waiting:

- **Saccade flicker (`≥ 240 Hz`):** As Batsocks illustrates, waving a 48 Hz LED in a circle leaves 48 separate bright dots in mid-air; darting your eyes across a wall lamp does the exact same thing. Our ~200 Hz default is already comfortable, and pushing `≥ 240 Hz` makes saccade trails vanish completely.
- **CIE 1931 lightness vs. linear duty:** Your eye's perceived lightness $L^*$ follows a cube-root law ($Y \approx ((L^* + 16)/116)^3$ above 8%). Mapping 8-bit perceptual values `0..255` through a `256`-byte `PROGMEM` CIE table (like Sprite_tm's `val2pwm.c`) maps value `64` (25% perceived) to only ~`4.4%` linear duty (~`11/255`). That's why 4-bit (16 levels) looks posterized once gamma-corrected, 7-bit (128 levels) is decent, and **8-bit + dithering** looks truly photographic.
- **The BCM midpoint transition artifact & MIBAM:** In standard BCM, brightness `127` (`01111111`) is ON for the *second* half of the frame while `128` (`10000000`) is ON for the *first* half. When an animation fades across `127 ↔ 128` (or your eye moves mid-frame), you can see a brief bright/dark flash because two halves accidentally stack or leave a gap! **Mirror-Image BAM (MIBAM)** fixes this by splitting the MSB around the cycle (`MSB/2`, `p1..pN-1`, `MSB/2`) — cutting the longest contiguous glow in half (`2.3 ms → 1.15 ms`) for the cost of just one extra plane slot.
- **Temporal dithering / Frame-Rate Control (FRC):** Borrowed from `hzeller/rpi-rgb-led-matrix` (`--led-pwm-dither-bits`), alternating a pixel between `v` and `v + 1` on alternating `200 Hz` BCM refreshes creates a rock-steady `100 Hz` half-step — giving you **+1 to +2 effective bits** at the darkest end for zero extra shift-register time!

---

## 4. Adapting Our Driver to IKEA FREKVENS & Other Shift-Register Panels

Because our driver already funnels every logical pixel through a single precomputed permutation table (`build_perm()` / `build_hspi_perm()` in [panel_map.h](components/obegraensad_panel/panel_map.h)), **none** of the canvas, transition, animation, or BCM ISR code cares how the shift registers are snaked across the PCB!

### FREKVENS vs. OBEGRÄNSAD vs. Generic Panels

| Feature | IKEA OBEGRÄNSAD | IKEA FREKVENS | Generic Chain (74HC595 / MBI5024 / Chained Panels) |
|---|---|---|---|
| Driver ICs | 16× SCT2024 / MBI5024 | 16× SCT2024 | Any 8- or 16-bit serial-in latch-out shift registers |
| Supply & $V_{IH}$ | 5.0 V ($V_{IH}=3.5\text{ V}$) | **4.0 V** ($V_{IH}=2.8\text{ V}$) | 3.3 V or 5.0 V |
| PCB Pin Labels | `CLK`, `IN`, `CLA`, `EN` | `CLK`, `DA`, `LAK`, `EN` | `SRCLK`, `SER`, `RCLK`, `OE` |
| Pixel Pitch / Aspect | `20 mm × 30 mm` (2:3 squat) | **`6 mm × 6 mm` (1:1 square)** | Varies |
| Physical LED Layout | 2×8 serpentine column pairs (`LOOKUP_TOP`/`LOOKUP_BOTTOM`) | **Two 8×16 halves** (left half `x=0..7` → LEDs `0..127` row-major; right half `x=8..15` → LEDs `128..255` row-major) | Linear row-major, row-serpentine, or tiled blocks |
| Bit Shift Order | LSB-first (`SPICWBO=1`) | Either (just reverse bit index in `led_index()` or toggle `SPICWBO`) | Configurable `LSB_FIRST` / `MSB_FIRST` |
| Chaining Capacity | 1 panel = 256 bits (32 B = 8× `uint32_t`) | 1 panel = 256 bits (32 B) | Up to **512 LEDs** (e.g. **two 16×16 panels = 32×16**) in **one single 64-byte HSPI FIFO burst** (`SPI1W0..15`, `64 µs` @ 8 MHz)! |

### Exact FREKVENS `led_index(x, y)` Formula (Verified Across `VIPnytt`, `Spritetm`, and `Blinkenbox`)

In MSB-first serial order (`VIPnytt/IkeaFrekvens.h`):
```cpp
// Left half (x = 0..7):  y * 8 + x          (indices 0..127)
// Right half (x = 8..15): 128 + y * 8 + (x - 8)  (indices 128..255)
static inline uint8_t led_index_frekvens(int x, int y) {
  return static_cast<uint8_t>(((x & 8) << 4) + (y << 3) + (x & 7));
}
```
*(Depending on whether the panel is wired MSB-first vs. LSB-first relative to `SPI1C = SPICWBO`, flipping `255 - idx` or clearing `SPICWBO` aligns byte/bit order in one line — confirmed in both `Spritetm/display.c` lines 161–164 and `eldstal/fb.py` lines 165–170!)*

### Minimal Changes Needed to Make `obegraensad_panel` Multi-Panel Ready

1. Add `panel_type: obegraensad | frekvens | linear | serpentine` to `display.py` and select the matching `led_index_*()` inside `build_perm()` / `build_hspi_perm()`.
2. Add optional `overlapped_shift: bool` (default `false` for bare 5 V OBEGRÄNSAD; safe to enable as `true` on 4 V FREKVENS or level-shifted boards).
3. For >256-LED chains (up to 512 LEDs): generalize `NUM_WORDS = (W * H) / 32` (`<= 16`), set `SPI1U1 = ((W * H - 1) << SPILMOSI)`, and loop `fifo[i] = w[i]` for `i < NUM_WORDS`.

---

## 5. Live Video on a 16×16 BCM Panel

A 16×16 grayscale frame is **tiny** — and that makes live video surprisingly easy even on an 80 MHz ESP8266:

| Video Mode | Frame Payload | Bandwidth @ 30 fps | Bandwidth @ 60 fps | Latency | Fit for Our D1 Mini |
|---|---:|---:|---:|---|---|
| **1-bit monochrome** | 32 bytes | 0.96 KB/s | 1.92 KB/s | ~2 ms | Trivial |
| **8-bit grayscale (Raw UDP / DDP)** | **256 bytes** (1 single UDP packet!) | **7.7 KB/s** (61 kbps) | **15.4 KB/s** (123 kbps) | **~2–5 ms** | **Ideal! Zero TCP overhead, zero WDT risk** |
| **8-bit RLE file (Blinkenbox `video.py`)** | ~40–180 bytes/frame | — (local flash) | — | 0 ms | Great for offline loops (Bad Apple, eyes, ambient clips) |
| **Local camera (Spritesmods ESP32-CAM)** | 120×160 → 16×16 | 15–30 fps | — | ~30 ms | Needs ESP32 + camera; **must use manual exposure/gain + LED mask** so camera shutter doesn't beat with BCM! |

### Recommended Live Video Architecture for `clock-server`

Use **DDP (Distributed Display Protocol, UDP port 4048)** or a tiny 4-byte-header raw UDP protocol over **ESP8266 `AsyncUDP` / raw lwIP `udp_recv`**:
1. **Protocol:** DDP uses a 10-byte header + 256-byte luminance payload (compatible out-of-the-box with **xLights**, **WLED** senders, **LedFx**, and a 25-line Python + `ffmpeg` streamer!).
2. **Non-blocking ingest:** lwIP invokes the UDP callback directly on packet arrival — copy the 256 bytes into a staging buffer, record `last_video_ms = millis()`, and return in `< 5 µs`. No blocking sockets, no TCP handshakes, zero Soft-WDT risk.
3. **Display integration:** In `obegraensad-clock.yaml`'s display lambda, if `millis() - last_video_ms < 2000`, render the latest UDP frame through the **CIE 1931 lightness LUT** into `Canvas` (7-bit or 8-bit BCM at 60 fps!); as soon as the stream stops, the panel seamlessly transitions back to the clock/Worker!
4. **Host-side live source (1 command with `ffmpeg`):**
   ```bash
   # Stream any video file, webcam (/dev/video0), or screen region at 30/60 fps:
   ffmpeg -re -i input.mp4 -vf "scale=16:16:flags=area,format=gray" -r 30 -f rawvideo - | python3 tools/stream_video.py obegraensad-clock.local
   ```
   *(Bonus: passing `scale=16:16` with aspect-aware crop `crop=in_w:in_h*1.5` compensates for OBEGRÄNSAD's 2:3 pixel pitch automatically!)*

---

## 6. Prioritized Performance & Feature Roadmap

| Priority | Change | Hardware Needed? | Measured / Expected Gain | Status |
|---|---|---|---|---|
| **P1** | **Direct single-pass HSPI plane packing + all-zero & identical-plane fast paths** (`panel_map.h`, `obegraensad_panel.cpp`) | None | Eliminates intermediate `frame_[16]` pass; **~85% less packing CPU** on clock/bitmaps/Tetris; skips dropped dimmed LSB planes | **Implemented (Package 2)** |
| **P2** | **Sub-10 µs cycle-counted inline LSB roll-up** (`2..9 µs` via `ccount` in `LATCH_AND_SHOW`) | None | Saves 1 NMI per rolled plane; extends full 7-bit dimming from `28% → 5.6%` and 8-bit from `50% → 10%`; unlocks custom `LSB` down to `4 µs` (>275 Hz) | **Implemented (Package 2)** |
| **P3** | **Dynamic `ESP.getCpuFreqMHz()` cycle scaling** (unblocks `160 MHz` ESP8266 mode) | None | Keeps `1 µs` latch & inline LSB exact at both 80 MHz and 160 MHz; **2× faster** animation rendering, packing & Wi-Fi if 160 MHz enabled | **Implemented (Package 2)** |
| **P4** | **Per-pixel CIE 1931 lightness LUT (`PROGMEM`) + 1-bit Temporal Dithering (FRC)** | None | Perceptually linear dark fades; unlocks true payoff of `8bit_60fps` (effective 9-bit dark end) | Proposed (Package 3) |
| **P5** | **Split-MSB (MIBAM) plane order option** | None | Halves longest continuous glow (`2.3 ms → 1.15 ms`), suppresses `127 ↔ 128` midpoint flicker | Proposed (Package 3) |
| **P6** | **`panel_type: obegraensad \| frekvens \| linear \| serpentine`** | None | One driver for OBEGRÄNSAD, FREKVENS, and generic shift-register chains (up to 512 LEDs / 1 burst) | Proposed (Package 4) |
| **P7** | **Overlapped shift-while-lit mode (`overlapped_shift: true`)** | 4 V FREKVENS *or* €0.30 `74AHCT125` on 5 V OBEGRÄNSAD | **3× fewer NMIs** (~4,200 → ~1,500–2,200/s), **99.5% peak duty**, **243 Hz @ full 8-bit**! | Proposed (Package 4) |
| **P8** | **Live Video UDP / DDP 256-byte Grayscale Receiver** + `ffmpeg` streamer | None | Real-time **30–60 fps** live video, webcam, or screen mirror over Wi-Fi (`15.4 KB/s`) | Proposed (Package 5) |

---

## 7. Sources & References

- **Spritesmods — Frekvens LED box hack (Pages 1–5):** `https://spritesmods.com/?art=frekvens&page=4` and firmware `https://github.com/Spritetm/esp32-frekvens` (`main/display.c`, `main/val2pwm.c`)
- **Batsocks — LED dimming using Binary Code Modulation (Parts 1–5):** `https://www.batsocks.co.uk/readme/art_bcm_3.htm` (and parts 4–5 on 240 Hz saccade flicker, gamma, and ISR roll-up)
- **Blinkenbox (RP2040 PIO + Dual-DMA FREKVENS driver):** `https://github.com/eldstal/blinkenbox` (`matrix.py`, `fb.py`, `fb_ffi/src/framebuddy.c`, `videoplayer/video.py`, `pix/socketserver.py`)
- **ph1p — IKEA LED OBEGRÄNSAD (Bit-reversed phase-staggered PWM):** `https://github.com/ph1p/ikea-led-obegraensad` (`src/screen.cpp`, `include/screen.h`)
- **VIPnytt — Frekvens & Obegränsad firmware (`LED_MAP`, counting-sort PWM):** `https://github.com/VIPnytt/Frekvens` (`DisplayService.cpp`, `IkeaFrekvens.h`, `IkeaObegransad.h`)
- **CIE 1931 LED lightness table:** `https://ledshield.wordpress.com/2012/11/13/led-brightness-to-your-eye-gamma-correction-no/`
- **MIBAM & HUB75 BCM/dithering references:** `hzeller/rpi-rgb-led-matrix`, `ESP32-HUB75-MatrixPanel-DMA`, and `SCT2024` / `MBI5024` constant-current LED driver datasheets.
- **This repository's engineering logs:** [HSPI_JOURNEY.md](HSPI_JOURNEY.md), [BCM_JOURNEY.md](BCM_JOURNEY.md), [components/obegraensad_panel/NOTES.md](components/obegraensad_panel/NOTES.md).
