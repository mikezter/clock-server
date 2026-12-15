# TODO

Open hardware and firmware tasks. Product ideas and the longer roadmap live in `VISION.md`.

## Move the panel onto hardware SPI (ESP8266) — DONE (Dec 2026)

Rewired the Wemos D1 Mini (4 wires moved on the D1 Mini side, Latch kept on `D6`/GPIO12) and added a selectable direct-register HSPI path (`spi: true`, `spi_frequency: 8MHz`, `pwm_sync_pin: ${brightness_pin}`) in `components/obegraensad_panel/`.

| Signal     | old            | HSPI (now)                                                     |
|------------|----------------|----------------------------------------------------------------|
| clock      | GPIO4 (D2)     | GPIO14 (D5, HSPI SCLK)                                         |
| data       | GPIO5 (D1)     | GPIO13 (D7, HSPI MOSI)                                         |
| latch      | GPIO12 (D6)    | GPIO12 (D6, kept — direct HSPI registers leave MISO untouched) |
| button     | GPIO13 (D7)    | GPIO4 (D2)                                                     |
| brightness | GPIO14 (D5)    | GPIO5 (D1), still `esp8266_pwm` 300 Hz                         |

**Measured `write_frame_()` (5 × 10 s windows, `ESP.getCycleCount()`, 80 MHz CPU, zero loop warnings):**

| Mode | min (µs) | avg (µs) | max (µs) | Speedup (min) | Notes |
|------|---------:|---------:|---------:|--------------:|-------|
| Bit-bang (old wiring) | 769.9 | 773.9 | 832.5 | 1.0× | RSSI -67 dB |
| Bit-bang (new wiring) | 769.8 | 780.8 | 861.5 | 1.0× | RSSI -59 dB (antenna cleared) |
| HSPI 1 MHz | 262.8 | 271.2 | 298.1 | 2.9× | Clean |
| HSPI 4 MHz | 69.7 | 77.6 | 106.6 | 11.0× | Clean; brief 1-frame dimmed blip every 4–10 s |
| **HSPI 8 MHz** | **37.6** | **47.8** | **64.7** | **20.5×** | **Locked in; 32 µs wire + 5.6 µs pack/latch** |
| HSPI 16 MHz | 30.2 | 34.6 | 44.3 | — | Panel stays blank (3.3 V logic ceiling) |

**Flicker finding & fix:** slowing `update_interval` to `2s` eliminated the dimmed flicker completely, proving glitches only happened when a 300 Hz PWM edge on `EN` landed inside the 38 µs transfer window (never while SPI is idle). Aligning each dimmed transfer to the quiet window right after an `EN` edge (`pwm_sync_pin: GPIO5`, +15 µs settle) — plus briefly blanking `EN` for ~53 µs (0.16% of a frame) at 100% brightness where `esp8266_pwm` stops the waveform — eliminated flicker across all levels `1..239` at full 30 fps (`33ms`) with no extra hardware. Full story and measurements: [`HSPI_JOURNEY.md`](HSPI_JOURNEY.md).

**Next step:** BCM grey levels on this exact wiring (`VISION.md`, "Grey levels") — at 8 MHz (32 µs background shift into the double-buffered shift registers) an `IRAM_ATTR` Timer1 ISR replacing `esp8266_pwm` has >10× headroom for a 333 µs LSB slot (4-bit @ 200 Hz).
