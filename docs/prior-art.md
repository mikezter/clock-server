# Origins, other projects and sources

## Where this repository comes from

The firmware started as a fork. The line runs through the git history of this repository:

| When | Who | What |
|---|---|---|
| 2020 | [frumperino/FrekvensPanel](https://github.com/frumperino/FrekvensPanel) | Arduino library for the FREKVENS |
| 2021 | [prashnts/esphome-frekvens-panel](https://github.com/prashnts/esphome-frekvens-panel) (Prashant Sinha) | first ESPHome component, using frumperino's driver |
| 2022 | [Palakis/esphome-frekvens-panel](https://github.com/Palakis/esphome-frekvens-panel) (Stéphane Lepin) | fork with ESPHome fixes |
| 2022 | [phiten/esphome-ikea-led-matrix](https://github.com/phiten/esphome-ikea-led-matrix) (Philipp) | fork that added the OBEGRÄNSAD driver and its LED table; credits [SpeckiJ](https://github.com/SpeckiJ/esphome-ikea-led-matrix) |
| 2023 | Sascha Seidel, Markus Langer | updates, merged back into phiten's repository in 2024 |
| 2026 | `mikezter/esphome-ikea-led-matrix` (archived), then this repository | rewrite without Adafruit GFX, hardware SPI, grey levels |

The driver was rewritten in November 2026. The LED table (`LOOKUP_TOP`, `LOOKUP_BOTTOM`) and the shift-out order are still phiten's.

[ph1p/ikea-led-obegraensad](https://github.com/ph1p/ikea-led-obegraensad) is **not** an ancestor. The name is similar, but it is a separate Arduino project with no shared history. Its LED table describes the same wiring: converted to chain order and rotated, it matches ours in all 256 positions.

**Licence:** frumperino's library and the forks name none; phiten's README says so explicitly. This repository has none either.

## How other drivers make grey levels

Read from the source code in December 2026, not measured. "Cycles/s" is one full pass through all levels.

| Project | Panel, chip | Method | Levels | Cycles/s | Interrupts/s | Buffers |
|---|---|---|---:|---:|---:|---:|
| **This one** | OBEGRÄNSAD, ESP8266 | 10-bit BCM, dark while shifting, longest plane split | 1,024 | 213–244 | 4,400–7,000 | 640 B |
| [esp32-frekvens](https://github.com/Spritetm/esp32-frekvens) | FREKVENS, ESP32 | 8-bit BCM, 50 µs units, shifts while lit | 256 | 78 | 627 | 512 B |
| [ikea-led-obegraensad](https://github.com/ph1p/ikea-led-obegraensad) | OBEGRÄNSAD, ESP8266 / ESP32 | 64 equal slices in bit-reversed order, phase offset per pixel | 64 | 49 / 78 | 3,125 / 5,000 | 4,096 B |
| [Frekvens](https://github.com/VIPnytt/Frekvens) | both, ESP32 | 255 equal slices, built with a counting sort | 256 | 72 at 240 MHz | 18,360 | 8,160 B |
| [blinkenbox](https://github.com/eldstal/blinkenbox) | FREKVENS, RP2040 | 5-bit BCM written out as 32 frames, PIO and two chained DMA channels | 32 | 62 | 0 | 2,048 B |
| [Batsocks](https://www.batsocks.co.uk/readme/art_bcm_3.htm) | 8 LEDs, ATmega8 | 8-bit BCM | 256 | 488 | 3,906 | 8 B |

Worth knowing:

- **ph1p:** keeps `EN` low and shifts while lit, on the same 5 V panel as ours. The reordered slices make dim pixels blink often within a cycle, so it flickers less than 49 Hz suggests. The phase offset spreads the LED current. It needs equal slices, so it can't be combined with BCM, and it doesn't lower the peak for an all-white picture.
- **Blinkenbox:** one DMA channel feeds the PIO, the second restarts the first. Memory doubles with every extra bit. An ESP8266 can't copy this: its I2S has no signal that could serve as a latch every 256 bits.
- **Sprite_tm's camera:** automatic exposure fought with the BCM cycle until he controlled it by hand.

## Sources

Methods
- [Batsocks, LED dimming using Binary Code Modulation](https://www.batsocks.co.uk/readme/art_bcm_3.htm): BCM, inline timing of short pulses; [part 4](https://www.batsocks.co.uk/readme/art_bcm_4.htm): 240 Hz and gamma
- [Darrel Taylor, MIBAM](https://dt.picbasic.co.uk/CODEX/MIBAM) and the [forum thread](https://picbasic.co.uk/forum/showthread.php?t=10564): mirrored bit order, after a remark by RadikalQ3. Our split of the longest plane is a smaller variant.
- [ledshield, CIE 1931 table](https://ledshield.wordpress.com/2012/11/13/led-brightness-to-your-eye-gamma-correction-no/), used by Sprite_tm
- [hzeller/rpi-rgb-led-matrix](https://github.com/hzeller/rpi-rgb-led-matrix): temporal dithering for HUB75 panels
- [ESP8266 Arduino core, `core_esp8266_waveform_pwm.cpp`](https://github.com/esp8266/Arduino/blob/master/cores/esp8266/core_esp8266_waveform_pwm.cpp): Timer1 on the NMI
- [DDP](http://www.3waylabs.com/ddp/): protocol for sending pixel frames over UDP

Panels
- Spritesmods, FREKVENS: [teardown](https://spritesmods.com/?art=frekvens&page=2), [hardware](https://spritesmods.com/?art=frekvens&page=3), [software](https://spritesmods.com/?art=frekvens&page=4)
- Datasheets: linked in the [chip table](hardware.md#driver-chips); also [SN74AHCT125](https://www.ti.com/lit/ds/symlink/sn74ahct125.pdf) and [ESP8266EX](https://www.espressif.com/sites/default/files/documentation/0a-esp8266ex_datasheet_en.pdf)

Used in this repository
- [ESPHome](https://esphome.io/) and ESPAsyncTCP (through ESPHome's `web_server`)
- Font [04B_03](https://www.dafont.com/04b-03.font) by Yuji Oshimoto (`04B03.ttf`)
- [emojibase-data](https://github.com/milesj/emojibase) (MIT) for the icon chooser in the pixel editor
- [Open-Meteo](https://open-meteo.com/) for the weather
