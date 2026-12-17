# Shift-Register LED Panel Porting & Hardware Guide

*A practical hardware and firmware guide for adapting our ESP8266 HSPI + BCM driver (`components/obegraensad_panel/`) to IKEA FREKVENS, daisy-chained panels, and custom shift-register LED matrices — companion to [HSPI_JOURNEY.md](HSPI_JOURNEY.md), [BCM_JOURNEY.md](BCM_JOURNEY.md), and [BCM_DEEP_DIVE_STATUS.md](BCM_DEEP_DIVE_STATUS.md).*

---

## 1. The Universal 4-Wire Shift-Register Contract

Nearly every non-multiplexed monochrome LED matrix — IKEA **OBEGRÄNSAD**, IKEA **FREKVENS**, commercial scoreboards, and DIY boards built from `74HC595`, `TLC5916`, `STP16CPC26`, `MBI5024`, or `SCT2024` — speaks the exact same **4-wire SPI-like protocol**:

```mermaid
flowchart LR
    MCU["MCU (ESP8266 / ESP32 / RP2040)"]
    SR1["Chip 0 (bits 0..15)<br/>Shift Reg -> Storage Latch -> Outputs"]
    SR2["Chip 1 (bits 16..31)<br/>Shift Reg -> Storage Latch -> Outputs"]
    SRN["Chip N-1 (...255)<br/>Shift Reg -> Storage Latch -> Outputs"]

    MCU -->|"DATA (MOSI)"| SR1
    SR1 -->|"SDO -> SDI"| SR2
    SR2 -->|"SDO -> SDI"| SRN
    MCU -.->|"CLK (SCLK) shared"| SR1
    MCU -.->|"CLK shared"| SR2
    MCU -.->|"CLK shared"| SRN
    MCU -.->|"LATCH (CLA/LAK) shared"| SR1
    MCU -.->|"OE (EN, active-low) shared"| SR1
```

| Signal | Common PCB / Datasheet Names | Role | Critical Rule |
|---|---|---|---|
| **Data** | `IN`, `DI`, `DA`, `SDI`, `DS`, `SER` | Serial pixel bits fed into chip 0's `SDI`; overflows from `SDO` (`Q7'`) to next chip | Sampled on the rising edge of `CLK` (SPI Mode 0: `CPOL=0, CPHA=0`) |
| **Clock** | `CLK`, `SCLK`, `SHCP`, `SRCLK` | Shifts every bit one stage further down the chain | Idle LOW; clean rising edges are essential (no long untwisted runs next to power!) |
| **Latch** | `CLA`, `LAK`, `LE`, `STCP`, `RCLK`, `CS` | Copies the hidden shift register into the visible output latches all at once | Keep LOW while shifting; pulse HIGH (`≥ 40 ns`) to commit a complete frame tear-free |
| **Output Enable** | `EN`, `OE`, `/OE`, `BLANK` | Globally turns all LED outputs ON (LOW) or OFF (HIGH) without erasing latched bits | Used for global dimming, BCM timing, and quiet-rail blanking (`≥ 180 ns` min pulse on SCT2024) |

### Static (1:1) vs. Multiplexed (Row-Scanned) Panels

Before porting any panel, check which class it belongs to:

- **Static 1:1 shift-register panels** *(OBEGRÄNSAD, FREKVENS, custom 1-output-per-LED chains)*:
  Every LED has its own dedicated shift-register channel (e.g., 16 × 16-ch chips = 256 LEDs). Peak duty cycle is **100%**, and a 7-bit BCM refresh at 200 Hz only needs `7 × 200 = 1,400` shifts/sec. **Our ESP8266 HSPI + Timer1 NMI driver is an ideal fit.**
- **Row-multiplexed shift-register panels** *(HUB75 RGB panels, 1/8 or 1/16 scan LED tiles, dual-74HC595 8×8 boards)*:
  Column shift registers are shared across $R$ row banks selected by address pins (`A, B, C, D`). Peak duty drops to $1/R$, and shift rate multiplies by $R$ (`16 rows × 7 planes × 200 Hz = 22,400` shifts/sec — far past ESP8266's ~9,000 NMI/s WiFi cap). **For multiplexed panels, move to DMA hardware** (`ESP32-HUB75-MatrixPanel-DMA` over I2S/LCD-CAM, or RP2040 PIO + DMA).

---

## 2. Shift-Register Chip Reference

| Chip | Channels | Output Type | Max Clock | Per-Pin / Total Current | Logic $V_{IH}$ (@ 5 V) | Min `OE` Pulse | Min `LATCH` Pulse | Key Quirks / Notes |
|---|---|---|---|---|---|---|---|---|
| **SCT2024** *(OBEGRÄNSAD & FREKVENS)* | 16 | Constant-current sink (`R_EXT`) | 25 MHz | 3–45 mA/ch | $0.7 \times V_{DD}$ (**3.5 V** @ 5 V; **2.8 V** @ 4 V) | **180 ns** | ~20–40 ns | Drop-in compatible with MBI5024; 3.3 V→5 V has negative worst-case margin |
| **MBI5024** | 16 | Constant-current sink (`R_EXT`) | 25 MHz | 3–45 mA/ch | $0.7 \times V_{DD}$ (3.5 V @ 5 V) | **70 ns** | ~20 ns | Even faster `OE` response than SCT2024; common second-source on IKEA clones |
| **STP16CPC26** | 16 | Constant-current sink (`R_EXT`) | 30 MHz | 5–90 mA/ch | $0.7 \times V_{DD}$ | **150 ns** | ~20 ns | High current capability; thermal pad important when driving >20 mA/ch |
| **TLC5916 / 5917** | 8 | Constant-current sink (`R_EXT`) | 30 MHz | 3–120 mA/ch | $0.7 \times V_{DD}$ | ~100–200 ns | ~20 ns | **Gotcha:** specific `OE`+`LE`+`CLK` pulse sequences enter *Special Mode* (gain/error detect). Never pulse `OE` simultaneously with `CLK` edges! |
| **74HC595** | 8 | Plain CMOS voltage output (needs 1 resistor per LED!) | 25–30 MHz (@ 4.5 V) | ±6 mA rec. (**70 mA max package GND/VCC!**) | $0.7 \times V_{CC}$ (~3.15 V @ 4.5 V; **2.3 V @ 3.3 V**) | ~16 ns (@ 4.5 V) | ~16 ns (@ 4.5 V) | **Package current trap:** driving 8 LEDs at 15 mA = 120 mA > 70 mA limit → overheats chip! Keep ≤ 8 mA/LED or use `TPIC6B595` / constant-current drivers |

---

## 3. Electrical Survival Guide: 3.3 V MCUs Driving 4 V / 5 V Panels

### Why FREKVENS Works Directly at 10–12.5 MHz While OBEGRÄNSAD Needed Quiet-Rail Blanking

All constant-current shift registers above use CMOS Schmitt-trigger inputs with $V_{IH(\min)} = 0.7 \times V_{DD}$:

| Panel / Supply | $V_{DD}$ | Required $V_{IH(\min)}$ | 3.3 V MCU Margin | Result Without Level Shifter |
|---|---:|---:|---:|---|
| **3.3 V DIY `74HC595` / `SCT2024`** | 3.3 V | 2.31 V | **+0.99 V** | Rock solid up to 16+ MHz; overlapped shifting works |
| **IKEA FREKVENS** | **4.0 V** | **2.80 V** | **+0.50 V** | Rock solid @ **10–12.5 MHz** (`Spritetm`, `blinkenbox`); overlapped shifting works |
| **IKEA OBEGRÄNSAD (stock)** | **5.0 V** | **3.50 V** | **−0.20 V** *(out of spec!)* | Glitches during LED current load; tops out at **8 MHz** (`16 MHz` blank); needs **0 mA quiet-rail blanking** (`t_settle ≥ 21 µs`, padded to `30 µs`) |
| **IKEA OBEGRÄNSAD + `74AHCT125`** | 5.0 V | 3.50 V (chip sees 5.0 V; AHCT needs **2.0 V**) | **+1.30 V** into AHCT, **+1.50 V** into panel | Rock solid @ **10–16 MHz**; unlocks **zero-dead-time overlapped shifting**! |

### Adding a €0.30 `74AHCT125` Level Shifter (Recommended for 5 V Panels)

Never use cheap **bidirectional MOSFET I²C level shifters** (BSS138 breakout boards) for SPI shift registers — their 10 kΩ pull-ups produce sluggish rise times that collapse above ~1–2 MHz. Use a unidirectional push-pull **74AHCT125** (or `74HCT245` / `74AHCT1G125`):

- **Power:** `VCC` (pin 14) → **5 V** (with a **100 nF ceramic bypass cap** right across pins 14 & 7); `GND` (pin 7) → **common GND**.
- **Output Enables:** Tie all four gate enables (`1/OE, 2/OE, 3/OE, 4/OE` = pins `1, 4, 10, 13`) directly to **GND** (always enabled).
- **Signal channels (3.3 V in → 5 V out):**
  - `1A` (pin 2) ← ESP8266 `GPIO14` (`SCLK`) → `1Y` (pin 3) → Panel `CLK`
  - `2A` (pin 5) ← ESP8266 `GPIO13` (`MOSI`) → `2Y` (pin 6) → Panel `IN`
  - `3A` (pin 9) ← ESP8266 `GPIO12` (`LATCH`) → `3Y` (pin 8) → Panel `CLA`
  - `4A` (pin 12) ← ESP8266 `GPIO5` (`OE`) → `4Y` (pin 11) → Panel `EN`
- **Bulk decoupling:** Add a **470–1000 µF low-ESR electrolytic capacitor** across panel `5V` and `GND` near the MCU tap to absorb all-white current steps (like our Image 11 WiFi drop).

### Wiring Hygiene Rules (Verified on Both OBEGRÄNSAD & FREKVENS)
1. **Separate power from SPI signals:** Both our [HSPI_JOURNEY.md](HSPI_JOURNEY.md) and `eldstal/blinkenbox`'s README independently hit the exact same bug — bundling `5V`/`VSYS` or `EN` next to `CLK`/`DATA` couples switching noise straight into the shift clock. Route power and `EN` along one edge, `CLK`/`DATA`/`LATCH` together with a short ground return along the other.
2. **Clear the WiFi PCB antenna:** Moving wires off the Wemos D1 Mini gold meander antenna alone gained **+8 dB WiFi RSSI** (`-67 dB → -59 dB`).
3. **FREKVENS 4 V PSU warning (Spritesmods p. 3):** The stock FREKVENS supply outputs **4.0 V**, not 5.0 V! Feeding 4.0 V into a 5 V `VIN`/LDO pin on an ESP8266/ESP32 board can brown out during WiFi TX due to LDO dropout (unless the board has a low-dropout 3.3 V regulator like ME6211/RT9013 — check the dropout spec, or replace the PSU with a 5 V USB supply / buck converter!).

---

## 4. Panel-by-Panel Porting Playbook

### 4.1 IKEA OBEGRÄNSAD (16×16, 20 mm × 30 mm Rectangular Pitch)

- **Pads:** `CLK`, `IN` (or `DI`), `CLA` (latch), `EN` (active-low OE), `SW` (button), `5V`, `G`.
- **Wiring topology:** 2 horizontal halves × 8 vertical pairs of columns. Within each 2-column block, LED indices step by 16 per row, running **down** in even columns and **up** in odd columns (serpentine U-turns).
- **Mapping (already in `components/obegraensad_panel/panel_map.h`):**
  ```cpp
  static const uint8_t LOOKUP_TOP[16]    = {254, 14, 253, 13, 250, 10, 249, 9, 246, 6, 245, 5, 242, 2, 241, 1};
  static const uint8_t LOOKUP_BOTTOM[16] = {255, 15, 252, 12, 251, 11, 248, 8, 247, 7, 244, 4, 243, 3, 240, 0};

  static inline uint8_t led_index_obegraensad(int x, int y) {
    const uint8_t *lookup = (y > 7) ? LOOKUP_BOTTOM : LOOKUP_TOP;
    int offset = (7 - (y % 8)) * 16;
    return (x % 2 == 0) ? lookup[x] - offset : lookup[x] + offset;
  }
  ```
- **Driver profile (no level shifter):** `spi_frequency: 8MHz`, `overlap_shift: false`, `settle_us: 30` (or `24`).
- **Driver profile (with `74AHCT125`):** `spi_frequency: 10MHz` or `16MHz`, `overlap_shift: true`.

### 4.2 IKEA FREKVENS (16×16, 6 mm × 6 mm Square Pitch)

- **Pads:** `CLK`, `DA` (data), `LAK` (latch), `EN` (active-low OE), plus 2 tactile buttons (`BTN_PWR`, `BTN_MODE`) and an analog flat microphone.
- **Wiring topology:** Much simpler than OBEGRÄNSAD! Split into **two 8×16 vertical halves** wired in straightforward row-major order:
  - Left half (`x = 0..7`): bits `0..127` (`row * 8 + col`)
  - Right half (`x = 8..15`): bits `128..255` (`128 + row * 8 + (col - 8)`)
- **Mapping (verified identically across `VIPnytt/Frekvens`, `eldstal/blinkenbox`, and `Spritetm/esp32-frekvens`):**
  ```cpp
  static inline uint8_t led_index_frekvens(int x, int y) {
    return static_cast<uint8_t>((x >= 8 ? 128 : 0) + y * 8 + (x & 7));
  }
  ```
- **Bit-order note:** `VIPnytt` and `Spritesmods` shift **MSB-first**, while `blinkenbox` PIO and our HSPI (`SPI1C = SPICWBO`) shift **LSB-first** within each byte. You do **not** need to touch `SPI1C` — `build_perm()` maps every bit position `(word, bit)` directly from `led_index(x, y)`. If the resulting image is mirrored left-right within 8-pixel halves or upside-down, invert `bit` (`7 - (idx & 7)` or `255 - idx`) once in `led_index_frekvens()` and use `rotation: 0/90/180/270` in YAML.
- **Driver profile (4 V stock PSU, no level shifter needed!):** `spi_frequency: 10MHz` (exact 80 MHz divider: `pre=0, n=7, h=3, l=7`), `overlap_shift: true` → **~99% duty cycle and 1 NMI per plane!**
- **Aspect ratio bonus:** Because FREKVENS pixels are **1:1 square** (6 mm × 6 mm vs. OBEGRÄNSAD's squat 20 mm × 30 mm), circles, fonts, games, and 1:1 cropped live video render without vertical stretch!

### 4.3 Daisy-Chained Panels & Generic `W × H` Shift-Register Matrices

| Layout Type | Formula `led_index(x, y)` (width `W`, height `H`) | Common Examples |
|---|---|---|
| **Linear row-major** | `y * W + x` | Straight daisy-chained 74HC595 / TLC5916 strips and PCB grids |
| **Row-serpentine (zig-zag)** | `y * W + ((y & 1) ? (W - 1 - x) : x)` | Folded LED boards avoiding long flyback traces |
| **Column-serpentine** | `x * H + ((x & 1) ? (H - 1 - y) : y)` | Vertical strip panels |
| **2× Daisy-chained 16×16 (`32 × 16` = 512 LEDs)** | `(x < 16) ? panel_idx(x, y) : 256 + panel_idx(x - 16, y)` | Connect panel 0's `SDO` (last chip's serial out) to panel 1's `IN`/`DA`; share `CLK`, `LATCH`, `OE`! |

#### The ESP8266 HSPI 512-Bit Sweet Spot
ESP8266's `SPI1` hardware FIFO holds **64 bytes = 16 × `uint32_t` = 512 bits** (`SPI1W0..SPI1W15`):
- **≤ 512 LEDs** (e.g., `16×16`, `32×8`, `32×16` = two chained IKEA panels!): Shifts out in **one single uninterrupted hardware burst** (`SPI1U1 = ((total_bits - 1) << SPILMOSI)`). At 8 MHz, 512 bits takes `64 µs` (or `32 µs` at 16 MHz with a `74AHCT125`).
- **> 512 LEDs** (e.g., `32×32` = 1,024 LEDs = four panels): Exceeds the single 64-byte FIFO, so `SHIFT_START` must loop/refill the FIFO twice (~128 µs @ 8 MHz) or move to an **ESP32** (SPI DMA handles arbitrary buffer lengths with zero CPU) or **RP2040** (PIO + DMA).

#### How to Reverse-Engineer an Unknown Panel in 60 Seconds
Never guess a panel's wiring table by staring at PCB traces — let the panel tell you:
1. Hook up `CLK`, `DATA`, `LATCH`, and tie `OE` LOW (dimmed or low current).
2. Run a tiny **"walking-1" sketch**: shift a single `1` bit followed by `N-1` zeros, latch, wait 250 ms, print `index` on serial, and shift one more `0` each step (no full resend needed — the single lit dot marches physically across every LED `0, 1, 2, ..., N-1` in exact shift-register order!).
3. Film it on your phone or jot down `(x, y)` for indices `0..31` and `128..143` — the repeating block rule jumps out immediately!

---

## 5. Software Blueprint: Generalizing `components/obegraensad_panel/`

Making our ESPHome component support OBEGRÄNSAD, FREKVENS, and generic static shift-register panels cleanly requires touching only four files — with **zero runtime cost** because everything folds into the one-time `setup()` permutation table and compile-time/config parameters.

### 5.1 YAML Surface (`display.py`)

```yaml
display:
  - platform: obegraensad_panel
    id: panel
    panel_type: frekvens        # obegraensad (default) | frekvens | linear | serpentine
    width: 16                   # default 16 (supports any W*H <= 512 in 1 HSPI burst)
    height: 16                  # default 16
    rotation: 0
    latch_pin: GPIO12
    clock_pin: GPIO14
    data_pin: GPIO13
    oe_pin: GPIO5
    oe_inverted: true           # true = active-low EN (SCT2024/MBI5024/74HC595)
    latch_inverted: false       # false = active-high rising pulse
    spi: true
    spi_frequency: 10MHz        # 8MHz unshifted 5V; 10-16MHz for 4V FREKVENS or 74AHCT125
    bcm: true
    bcm_preset: 7bit_60fps
    overlap_shift: true         # false = quiet-rail blanking; true = shift during previous ON
    settle_us: 30               # ignored when overlap_shift: true
```

### 5.2 Pluggable Mapping in `panel_map.h`

```cpp
enum class PanelType : uint8_t {
  OBEGRAENSAD = 0,
  FREKVENS = 1,
  LINEAR = 2,
  SERPENTINE = 3,
};

static inline uint16_t led_index_for(PanelType type, int x, int y, int width) {
  switch (type) {
    case PanelType::FREKVENS:
      return static_cast<uint16_t>((x >= 8 ? 128 : 0) + y * 8 + (x & 7));
    case PanelType::LINEAR:
      return static_cast<uint16_t>(y * width + x);
    case PanelType::SERPENTINE:
      return static_cast<uint16_t>(y * width + ((y & 1) ? (width - 1 - x) : x));
    case PanelType::OBEGRAENSAD:
    default:
      return led_index(x, y);  // existing LOOKUP_TOP / LOOKUP_BOTTOM
  }
}
```

### 5.3 Supporting `overlap_shift` & Polarity in `obegraensad_panel.cpp`

- **Polarity without branches in the ISR:** Precompute two register pointers in `setup_bcm_()`:
  - `oe_on_reg_ = oe_inverted_ ? &GPOC : &GPOS;`
  - `oe_off_reg_ = oe_inverted_ ? &GPOS : &GPOC;`
  - Inside the `IRAM_ATTR` ISR, turning LEDs on/off is still a single pointer write (`*this->oe_on_reg_ = this->oe_mask_;`)!
- **Overlapped state machine (`overlap_shift: true`):**
  1. On Timer1 NMI at end of plane $p$'s ON-time: verify `!(SPI1CMD & SPIBUSY)`, pulse `LATCH` (`~0.25–1 µs`) to commit pre-shifted plane $p+1$, keep `OE` ON (or arm `on_us[p+1]` — for dimmed planes where `off_us > 0`, blank `OE` after `on_us` before latching the next plane).
  2. Immediately load `SPI1W0..7` with plane $p+2$ and set `SPI1CMD |= SPIBUSY` **in the background while plane $p+1$ glows!**
  3. On ultra-short LSB planes where `on_us[p+1] < t_shift`, wait the remainder `t_shift - on_us` with `OE` blanked before latching.
  - **Result:** Cuts peak NMI rate from `3 × PLANES × Hz` down to **`1 × PLANES × Hz`** (e.g., `4,160 → ~1,500 IRQs/s`), lifts peak duty from `90.6% → ~99%`, and lets `display.py` validate against `BCM_DEAD_US = 2` instead of `68`!

### 5.4 Host Verification Checklist Before Flashing Any New Panel
Following the testing discipline in [components/obegraensad_panel/NOTES.md](components/obegraensad_panel/NOTES.md):
1. **Bijection test:** Verify `led_index_for()` maps all `W × H` logical pixels onto unique indices `0..(W*H - 1)` with zero duplicates and zero out-of-bounds indices.
2. **Ground-truth table check:** Compare `led_index_for(FREKVENS, x, y)` for all 256 coordinates against `VIPnytt/Frekvens`'s `IkeaFrekvens.h` table (and `led_index_for(OBEGRAENSAD, x, y)` against existing `build_perm()` across all four rotations `0°/90°/180°/270°`).
3. **Deliberate-bug check:** Flip one index and confirm the host test fails immediately.
4. **Hardware smoke test:** Start with `spi_frequency: 1MHz` and `overlap_shift: false` on a checkerboard (`0xAAAA`) + single corner pixel `(0, 0)` + `(15, 0)` to confirm orientation and polarity before ramping SPI frequency to `8–16 MHz` and enabling `overlap_shift: true`.

---

## 6. Troubleshooting Matrix

| Symptom | Most Likely Cause | Fast Diagnostic / Fix |
|---|---|---|
| **Panel completely blank at 16 MHz, works at 8 MHz** | 3.3 V logic into 5 V CMOS ($V_{IH} = 3.5\text{ V}$) slew/margin ceiling | Stay at 8 MHz, or insert a `74AHCT125` level shifter |
| **Panel frozen on old frame & `write_frame` takes half expected µs** | `SPI1CLK` written *before* `SPI1C`/`SPI1U`/`SPI1U1`, zeroing low divider bits (`H=0, L=0`) | Always configure `SPI1C`/`SPI1U`/`SPI1U1` *before* `SPI1CLK` (`HSPI_JOURNEY.md`) |
| **Random 1-frame sparkles during bright scenes, gone at `update_interval: 2s`** | Ground lift or `EN` edge colliding with shift burst | Increase `settle_us` (`21 → 30 µs`), separate power from `CLK`/`DATA`, or add `74AHCT125` + bulk cap |
| **First 3–5 shifted LEDs sparkle at ≥ 90% brightness** | `t_settle` slightly too short for power-rail turn-off transient | Raise `BCM_SETTLE_US` above 21 µs (30 µs gives comfortable margin) |
| **Image split in two halves or horizontally mirrored in 8-px stripes** | Wrong `panel_type` (FREKVENS vs. OBEGRÄNSAD) or MSB/LSB bit-order mismatch | Check `led_index_for()` and flip `bit` order (`7 - (idx & 7)`) or `SPI1C` `SPICWBO` |
| **Image rotated 90° / 180° / 270°** | Physical panel mount orientation | Set `rotation: 0 / 90 / 180 / 270` in YAML — `build_perm()` rotates at zero runtime cost |
| **Dark gradients jump or drop to black at low brightness** | `on_us` fell below Timer1 floor (`10 µs`) or linear pixels lack CIE gamma | Enable inline `ccount` short-pulse roll-up (down to `1 µs`) + per-pixel CIE 1931 LUT |
| **WiFi disconnects only on all-white / very bright full-panel images** | Peak LED current pulls shared `5V` rail below ESP8266 regulator dropout | Add 470–1000 µF cap + heavier `5V`/`GND` wires, or cap max all-on brightness |
| **ESP8266 crashes during OTA flash** | Timer1 NMI fired while SPI flash was being erased/written | Ensure `ota: on_begin:` and `on_shutdown()` call `id(panel).stop_bcm()` |
| **TLC5916 shows wrong brightness / locks into weird test pattern** | `OE` toggled during active `CLK` edges, triggering Special Mode | Keep `OE` static during `CLK` bursts (quiet-rail blanking automatically prevents this!) |
