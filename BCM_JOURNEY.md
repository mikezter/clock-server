# BCM Grey Levels on an ESP8266 at 8 MHz HSPI

*Engineering notes from adding Binary Code Modulation (BCM), safe multi-bit/FPS presets, and greyscale animations to the IKEA OBEGRÄNSAD 16×16 LED matrix on a Wemos D1 Mini, 2026-12-16.*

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
- **Zero busy-waiting in the ISR:** Each state does direct register writes (`GPOS`/`GPOC`, FIFO load, `SPI1CMD`, `T1L`) and returns in ~2–4 µs. At ~200 Hz × 7 planes × 3 states = ~4,200 IRQs/s, total CPU overhead stays under ~2%.
- **Guaranteed 0 mA quiet-rail shift on every plane:** `EN` is always HIGH for ≥ 30 µs before every 8 MHz HSPI burst and stays HIGH until after `CLA` latches. No PWM edge collisions, no ground bounce at any brightness `0..100`%. (15 µs left a slight turn-off transient on the first 3–5 shifted bits of plane 3 at ≥ 91% brightness; 21 µs was clean, 30 µs gives comfortable margin.)
- **Race-free double buffering at 60 fps:** `ObegraensadPanel::update()` (16 ms main loop on `obegraensad-clock`) clears `bcm_swap_pending_` with a memory barrier before reading `bcm_front_` and packing all `Canvas::PLANES` planes into the back buffer (`uint32_t words[PLANES][8]`, 224 B each at 7-bit), then sets `bcm_swap_pending_ = true`. The ISR flips `bcm_front_` atomically at plane 0 (~5 ms).
- **Zero float math in the ISR:** `apply_brightness_()` precomputes integer `on_us[PLANES]` and `settle_us[PLANES]` in DRAM whenever brightness or a DIP transition changes.

### Safe Presets & Compile-Time Validation (`display.py`)

`Canvas::PLANES` is configured at compile time via `-DOBEGRAENSAD_BCM_PLANES=N` (from `bcm_preset` or `bcm_planes` in YAML), so there is zero runtime RAM waste or ISR indirection. `display.py` validates every preset or custom `(bcm_planes, bcm_lsb_us, update_interval)` against four hardware safety invariants: `bcm_lsb_us >= 10 µs`, peak BCM refresh `>= 120 Hz`, `bcm_hz >= 2.5 × animation_fps`, and peak NMI rate `<= 9,000 IRQs/s`.

| Preset | Planes | Levels | `LSB_US` | Peak BCM Refresh | Default FPS | Full-plane dimming |
|---|---:|---:|---:|---:|---:|---|
| `4bit_30fps` | 4 | 16 | 320 µs | 197.2 Hz | 30 fps (`33ms`) | 32.0× (down to 3.1%) |
| `6bit_60fps` | 6 | 64 | 72 µs | 202.3 Hz | 60 fps (`16ms`) | 7.2× (+ plane-drop to 3%) |
| `7bit_60fps` *(clock default)* | 7 | 128 | 36 µs | 198.1 Hz | 60 fps (`16ms`) | 3.6× (+ plane-drop to 3%) |
| `8bit_60fps` | 8 | 256 | 20 µs | 177.2 Hz | 60 fps (`16ms`) | 2.0× (+ plane-drop to 3%) |

`obegraensad-clock.yaml` runs `7bit_60fps` (`16ms`), while the clock-only `obegraensad-simple.yaml` stays on `4bit_30fps` (`33ms`).

### Timing & Graceful LSB Plane-Drop (`7bit_60fps`: `PLANES = 7`, `LSB_US = 36 µs`, `SETTLE_US = 30 µs`, `SHIFT_US = 38 µs`)

With `LSB_US = 36 µs`, keeping all 7 planes above the `10 µs` Timer1 floor would cap minimum brightness at `10/36 = 27.8%` duty. Instead, `apply_brightness_()` uses a consistent ~3% global dimming floor across all presets and **gracefully sheds LSB planes** whose scaled ON-time falls below `10 µs` (`on_us[p] = 0`). The ISR skips disabled planes without shifting them, and their slot duration is folded into plane 0's blank settle so refresh stays locked near ~200 Hz:

| Global Brightness (slider) | Active Planes | Plane ON times (µs) | Frame Period | Refresh |
|---|---|---|---|---|
| **100%** (100%) | 7 (128 levels) | `2304, 1152, 576, 288, 144, 72, 36` | 5,048 µs | **198.1 Hz** (90.6% peak duty) |
| **50% duty** (~70%) | 7 (128 levels) | `1152, 576, 288, 144, 72, 36, 18` | 4,654 µs | **214.9 Hz** |
| **20% duty** (~42%) | 6 (64 levels) | `461, 230, 115, 58, 29, 14, —` | 4,572 µs | **218.7 Hz** |
| **Min (~3% duty, slider 1%)** | 4 (16 levels) | `69, 35, 17, 10, —, —, —` | 4,572 µs | **218.7 Hz** |
| **0% (off)** | 0 | `EN` held HIGH | 1 ms idle poll | 0 mA, SPI idle |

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

- **Matrix Rain (`img: 8`, `components/matrix_rain/`):** Trailing glyphs now decay along a quadratic perceptual curve (capped at `180/255` so full-brightness drop heads and held time digits pop clearly), while keeping per-cell `cut_` thresholds for shimmering glyph gaps and falling back to 1-bit when `PLANES == 1`.
- **Snake (`img: 10`, `components/snake/`):** Trailing 40% of the snake's body fades with a quadratic perceptual ramp down to `TAIL_MIN_LEVEL = 24` (dim-but-visible tail tip), replacing the old 1-bit `chasing_tail_()` dark-head hack.
- **Life (`img: 13`, `components/life/`):** Dying cells show one generation of dimmed afterglow (`AFTERGLOW_LEVEL = 64`).
- **Cube (`img: 15`, `components/cube/`):** Upgraded from integer-snapped binary Bresenham lines to sub-pixel **Xiaolin Wu anti-aliased** edges with per-pixel **Z-depth shading** (bright near edges `145..255`, dimmed translucent back edges `32..88`) and subtle front-vertex highlights.
- **Lava (`img: 17`, `components/lava/`, Worker button `🫧 Lava`):** 4 soft metaballs on incommensurate Lissajous orbits with breathing radii + a subtle diagonal shoreline wave, mapped through a soft-threshold smoothstep curve for bright cores, feathered edges, and dimmed merging bridges.

All animations are timed by `millis()` or their own `PollingComponent::update_interval`, so switching `bcm_preset` and `display_update_interval` works transparently across both firmware and `sim/`.

---

## Possible next steps

- **Temporal dithering (FRC):** At 60 fps + 7-bit BCM, frame-rate control across consecutive frames could add another ~1–2 bits of perceived shadow smoothness if ever desired.
- **Merge `bcm` into `master`** once happy with the brightness curve and animations.
