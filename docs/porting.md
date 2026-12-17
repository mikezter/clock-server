# Porting the driver to other panels

The driver supports only the OBEGRÄNSAD today. This is what another shift-register panel would need. Electrical basics are in [hardware.md](hardware.md).

## Does the panel fit?

- **One output per LED** (OBEGRÄNSAD, FREKVENS, chained 74HC595 boards): yes.
- **Row-scanned** (HUB75, 8×8 modules with two 74HC595): no. The transfer rate multiplies by the number of rows, e.g. 16 rows × 7 planes × 200 Hz = 22,400 per second. The driver caps interrupts at 9,000 per second to protect WiFi. Use an ESP32 or RP2040 with DMA, for example [ESP32-HUB75-MatrixPanel-DMA](https://github.com/mrfaptastic/ESP32-HUB75-MatrixPanel-DMA).
- **Up to 512 LEDs** go out in one burst, because the ESP8266's SPI buffer holds 64 bytes. Two chained 16×16 panels take 64 µs at 8 MHz.

## Find out which bit is which LED

Shift in a single 1, then only zeros, latch after each step and film the dot. Note the position of bits 0–31 and 128–143; the pattern usually shows at once.

| Layout | Index of pixel (x, y), width W, height H |
|---|---|
| Row by row | `y * W + x` |
| Rows, zig-zag | `y * W + ((y & 1) ? W - 1 - x : x)` |
| Columns, zig-zag | `x * H + ((x & 1) ? H - 1 - y : y)` |
| FREKVENS | `(x >= 8 ? 128 : 0) + y * 8 + (x & 7)` |
| Two panels side by side | `x < 16 ? idx(x, y) : 256 + idx(x - 16, y)` |

The index is the position in the chain, 0 being the bit shifted out first. Our `led_index()` for the OBEGRÄNSAD counts differently: LED `i` sits in `frame_[i % 16]`, bit `i / 16`.

**FREKVENS orientation:** VIPnytt and Blinkenbox use the formula above. Sprite_tm's mapping is mirrored left to right. A mirror image can't be fixed with `rotation`, so test with an asymmetric picture first.

## FREKVENS compared with OBEGRÄNSAD

| | OBEGRÄNSAD | FREKVENS |
|---|---|---|
| Chips | 16× SCT2024 or MBI5024 | 16× SCT2024 |
| Supply | 5 V | 4 V |
| LED spacing | 20 × 30 mm | 6 × 6 mm |
| Wiring | pairs of columns, up and down | two 8×16 halves, row by row |
| 3.3 V signals | out of spec, blank while shifting | within spec at a full 3.3 V |
| Clock used by others | 8 MHz (here), 10 MHz (ph1p) | 10 MHz (Sprite_tm), 12.5 MHz (Blinkenbox) |

The FREKVENS supply is too low for the `5V` pin of some boards. Sprite_tm's ESP32-CAM did not start that way; he fed 4 V into its 3.3 V pin, which exceeds the chip's rating.

## Changes in the driver

1. `panel_type` in `display.py`, selecting the index function in `build_perm()` and `build_hspi_perm()` (`panel_map.h`). Nothing else needs to know the wiring.
2. Word count instead of the fixed 8, and `SPI1U1` set to the number of bits minus one.
3. Optional shifting while lit, for panels with enough signal margin: one interrupt per plane instead of three and almost no dark time. Planes shorter than the transfer (32 µs at 8 MHz) still need a dark remainder.
4. Configurable polarity for `EN` and latch if a panel needs it.

`Canvas` and all animations are fixed at 16×16, so a larger panel is more than a driver change.

## Before flashing

1. Host test: every pixel maps to its own index, none missing, none twice.
2. Compare the table with a second source.
3. Break one entry on purpose and check that the test fails.
4. First flash at 1 MHz without shifting while lit. Show a checkerboard plus single pixels at (0, 0) and (15, 0), then raise the clock.
