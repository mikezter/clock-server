# 4-Bit BCM Grey Levels on an ESP8266 at 8 MHz HSPI

*Engineering notes from adding Binary Code Modulation (BCM) and greyscale animations to the IKEA OBEGRÄNSAD 16×16 LED matrix on a Wemos D1 Mini, 2026-12-16.*

---

## Starting point

After the [HSPI rewire](HSPI_JOURNEY.md), shifting a 256-bit plane at **8 MHz** took **32 µs** on the wire (~38 µs total), with zero flicker across all brightness levels thanks to shifting only while `EN` (`GPIO5`, active-low) was HIGH (0 mA LED load, zero ground bounce).

To get per-pixel grey levels without adding hardware, the panel needed **Binary Code Modulation (BCM)**: shifting `N` bit planes per refresh cycle and holding each plane lit for binary-weighted on-times (`8 : 4 : 2 : 1` for 4-bit = 16 levels).

---

## Architecture: 3-state non-blocking Timer1 ISR

Instead of fighting `esp8266_pwm` on `GPIO5`, the panel driver (`bcm: true`, `oe_pin: GPIO5`) takes over `EN` and Timer1 (`FRC1`, `TIM_DIV16` = 5 MHz = 0.2 µs/tick) directly. Both **per-pixel BCM weights** and **global brightness dimming** live in one 3-state `IRAM_ATTR` state machine:

```text
BLANK_SETTLE  ->  EN = HIGH (0 mA), swap double-buffer at plane 0, wait max(30 µs, off_us - 38 µs)
SHIFT_START   ->  Copy 8 pre-packed uint32_t words to SPI1W0..7, kick SPI1CMD |= SPIBUSY, wait 38 µs
LATCH_AND_SHOW -> Pulse CLA (1 µs via ccount), EN = LOW (LEDs ON), wait on_us[plane]
```

### Why it works cleanly on an 80 MHz ESP8266
- **Zero busy-waiting in the ISR:** Each state does direct register writes (`GPOS`/`GPOC`, FIFO load, `SPI1CMD`, `T1L`) and returns in ~2–4 µs. At 200 Hz × 4 planes × 3 states = 2,400 IRQs/s, total CPU overhead is **< 1%**.
- **Guaranteed 0 mA quiet-rail shift on every plane:** `EN` is always HIGH for ≥ 30 µs before every 8 MHz HSPI burst and stays HIGH until after `CLA` latches. No PWM edge collisions, no ground bounce at any brightness `0..100`%. (15 µs left a slight turn-off transient on the first 3–5 shifted bits of plane 3 at ≥ 91% brightness; 21 µs was clean, 30 µs gives comfortable margin.)
- **Tear-free double buffering:** `ObegraensadPanel::update()` (33 ms main loop) renders all 4 planes into the back buffer (`uint32_t words[4][8]`, 128 B each) and sets `bcm_swap_pending_ = true`. The ISR flips `bcm_front_` atomically at plane 0 (~5 ms).
- **Zero float math in the ISR:** `apply_brightness_()` precomputes integer `on_us[4]` and `settle_us[4]` in DRAM whenever brightness or a DIP transition changes.

### Timing (`PLANES = 4`, `LSB_US = 320 µs`, `SETTLE_US = 30 µs`, `SHIFT_US = 38 µs`)

| Global Brightness | Plane 0–3 ON (µs) | Frame Period | Refresh |
|---|---|---|---|
| **100%** | `2560, 1280, 640, 320` | 5,072 µs | **197.2 Hz** (94.6% peak duty) |
| **50%** (slider ~70%) | `1280, 640, 320, 160` | 4,800 µs | **208.3 Hz** |
| **Min (~3.1%, slider 1%)** | `80, 40, 20, 10` | 4,800 µs | **208.3 Hz** (all 4 planes active) |
| **0% (off)** | `EN` held HIGH | 1 ms idle poll | 0 mA, SPI idle |

Global dimming uses a fresh `0..100`% slider with a quadratic perceptual curve floored at `MIN_ON_US / LSB_US` (`10 / 320 = 3.125%`) so all 4 bit planes preserve exact `8:4:2:1` greyscale ratios even at minimum brightness (no old `esp8266_pwm` `min_power: 16/255` calibration needed).

---

## Quirk & plot twist: Why standard `timer1_attachInterrupt` stayed completely black

The first BCM flash booted cleanly onto WiFi with zero crashes — and a **completely black panel**.

A 5-second register dump inside `update()` nailed it in two flashes:

1. **With `timer1_attachInterrupt` + `TIM_EDGE`:**
   ```text
   isr=0  GPO=0020 (EN HIGH)  T1C=00000084  T1L=500  T1V=185005  TEIE=00000007  IE=00000731
   ```
   `T1V` was counting down at 5 MHz and wrapping past zero, `TEIE1` (bit 1) was set, CPU `INTENABLE` bit 9 (`ETS_FRC_TIMER1_INUM`) was set — yet `timer1_isr_handler` **never ran once** (`isr=0`).
2. **With `TIM_LEVEL`:**
   ```text
   isr=0  T1C=00000185 (TCIS=1!)  dT1V=524 (5 MHz)  TEIE=00000005  IE=00000731
   ```
   FRC1 was genuinely asserting its interrupt status bit (`TCIS = 1`), yet standard IRQ 9 still never fired.

### The fix: FRC1 NMI (`ETS_FRC_TIMER1_NMI_INTR_ATTACH`)
Checking Arduino-ESP8266's own `core_esp8266_waveform_pwm.cpp` (which had powered `esp8266_pwm` on this exact board for months) showed why: it detaches IRQ 9 and attaches directly to the **FRC1 NMI vector**:

```cpp
timer1_disable();
ETS_FRC_TIMER1_INTR_ATTACH(NULL, NULL);
ETS_FRC_TIMER1_NMI_INTR_ATTACH(ObegraensadPanel::bcm_isr_trampoline_);
timer1_enable(TIM_DIV16, TIM_EDGE, TIM_SINGLE);
timer1_write(BCM_SETTLE_US * BCM_TICKS_PER_US);
```

Inside the `IRAM_ATTR` handler, re-arming is a single register write (`T1L = ticks;`), with zero WiFi ISR jitter as a bonus.

### Critical NMI safety rules on ESP8266
- **Everything touched by the ISR must live in IRAM/DRAM:** No flash-cached functions, no `ESP_LOG*`, no `PROGMEM`, no float math. Even the 1 µs latch pulse uses inline `ESP.getCycleCount()` (`rsr ccount`).
- **Detach before OTA flash writes:** Because NMI cannot be masked by SPI flash erase/program routines, `common.yaml` calls `id(panel).stop_bcm()` in `ota: on_begin:` (and `ObegraensadPanel::on_shutdown()`), which runs `ETS_FRC_TIMER1_NMI_INTR_ATTACH(NULL); timer1_disable(); timer1_isr_init(); GPOS = oe_mask_;`. Live NMI-to-NMI OTA flashes complete cleanly in ~7 s.
- **No runtime flash writes:** `restore_from_flash: false` and `restore_value: false` keep SPI flash idle during normal operation.
- **Removing `esp8266_pwm` activates ESPHome's `waveform_stubs.cpp`:** This frees ~596 B RAM / 464 B flash and guarantees nothing else touches Timer1.

---

## Greyscale animations built on BCM

- **Snake (`img: 10`, `components/snake/`):** Trailing 40% of the snake's body fades with a quadratic perceptual ramp down to `TAIL_MIN_LEVEL = 24` (dim-but-visible tail tip), replacing the old 1-bit `chasing_tail_()` dark-head hack.
- **Cube (`img: 15`, `components/cube/`):** Upgraded from integer-snapped binary Bresenham lines to sub-pixel **Xiaolin Wu anti-aliased** edges with per-pixel **Z-depth shading** (bright near edges `145..255`, dimmed translucent back edges `32..88`) and subtle front-vertex highlights.
- **Lava (`img: 17`, `components/lava/`, Worker button `🫧 Lava`):** 4 soft metaballs on incommensurate Lissajous orbits with breathing radii + a subtle diagonal shoreline wave, mapped through a soft-threshold smoothstep curve for bright cores, feathered edges, and dimmed merging bridges.

---

## Possible next steps

- **5-bit BCM (`PLANES = 5`, 32 levels @ ~155 Hz):** `Canvas::PLANES` is a single constant (`LSB_US = 200 µs` → 31 × 200 + 5 × 53 = 6,465 µs ≈ 155 Hz) if finer low-end dimming is ever wanted; with FRC1 NMI, even a 10 µs minimum LSB pulse has zero WiFi jitter.
- **Merge `bcm` into `master`** once happy with the brightness curve and animations.
