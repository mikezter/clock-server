# Hardware reference

Wiring, logic levels, driver chips and fault finding for the OBEGRÄNSAD and similar shift-register panels. Driver timing and presets live in [`components/obegraensad_panel/NOTES.md`](../components/obegraensad_panel/NOTES.md), other panels in [porting.md](porting.md).

## Panel signals

The OBEGRÄNSAD has 16 constant-current driver chips (SCT2024 or the compatible MBI5024) in one 256-bit chain, one output per LED, no row scanning. An LED is on or off; the chips have no grey levels.

| Signal | OBEGRÄNSAD | FREKVENS | Other names | Rule |
|---|---|---|---|---|
| Data | `IN` | `DA` | `SDI`, `DS`, `SER` | sampled on the rising clock edge (SPI mode 0) |
| Clock | `CLK` | `CLK` | `SHCP`, `SRCLK` | idles low |
| Latch | `CLA` | `LAK` | `LE`, `STCP`, `RCLK` | low while shifting, pulse high to show the new bits |
| Output enable | `EN` | `EN` | `OE`, `BLANK` | active low; high turns all LEDs off and keeps the data |

## Wiring (Wemos D1 Mini)

| Signal | Pad | GPIO | D1 Mini | Note |
|---|---|---:|---|---|
| Latch | `CLA` | 12 | `D6` | HSPI's MISO pin; stays a GPIO because the driver skips `SPI.begin()` |
| Clock | `CLK` | 14 | `D5` | HSPI clock, fixed pin |
| Data | `IN` | 13 | `D7` | HSPI data, fixed pin |
| Output enable | `EN` | 5 | `D1` | driven by the Timer1 interrupt |
| Button | old controller's pad | 4 | `D2` | input, pull-up, inverted |

Plus `5V` and `G`. Before December 2026: clock 4, data 5, button 13, `EN` 14, latch unchanged.

![The wiring since December 2026](img/wiring-after.png)

Photo before the rewire: [wiring-before.png](img/wiring-before.png). Annotated plan of the rewire: [obegraensad-hspi-rewire.png](img/obegraensad-hspi-rewire.png).

- Keep wires off the WiFi antenna. Clearing it took reception from -67 to -59 dB.
- Route power and `EN` away from clock and data.

## Logic levels: 3.3 V into a 5 V panel

SCT2024 and MBI5024 guarantee a high input only from 0.7 × VDD.

| Panel | VDD | Needs | Margin at 3.3 V |
|---|---:|---:|---:|
| FREKVENS | 4.0 V | 2.8 V | +0.5 V |
| **OBEGRÄNSAD** | **5.0 V** | **3.5 V** | **-0.2 V** |
| OBEGRÄNSAD behind a 74AHCT125 | 5.0 V | 2.0 V at the shifter | +1.3 V |

The margins assume a full 3.3 V output. The ESP8266 datasheet only guarantees 0.8 × 3.3 V = 2.64 V.

The OBEGRÄNSAD therefore works outside its specification. Our unit is reliable at 8 MHz as long as the LEDs are off while bits are shifted. The likely reason is that LED current lifts the shared ground, but this was never measured.

Evidence from others, read carefully:

- ph1p's firmware shifts at 10 MHz into an OBEGRÄNSAD with `EN` permanently low. It sends at least 3,000 pictures per second, so a wrong bit lasts about 0.3 ms instead of a whole 33 ms frame. Whether it has no errors or just invisible ones is unknown.
- Blinkenbox drives a FREKVENS from a Pi Pico with 3.3 V signals at 12.5 MHz and does not blank for it.
- Sprite_tm also shifts while lit, but his ESP32 runs directly from the FREKVENS' 4 V supply. It says nothing about 3.3 V signals.

### Level shifter (not built yet)

Use a 74AHCT125. BSS138 I²C shifter boards are too slow for this.

- Pin 14 to 5 V, pin 7 to ground, 100 nF between them.
- Pins 1, 4, 10, 13 (enables) to ground.
- `GPIO14` → pin 2, pin 3 → `CLK`
- `GPIO13` → pin 5, pin 6 → `IN`
- `GPIO12` → pin 9, pin 8 → `CLA`
- `GPIO5` → pin 12, pin 11 → `EN`

The fourth gate drives `EN`, so its input needs a pull-up if the LEDs should stay dark during boot.

## Driver chips

Checked against the linked datasheets in December 2026, at 5 V unless noted.

| Chip | Outputs | Current | Max clock | High input from | Min `OE` pulse | Min latch pulse |
|---|---:|---|---:|---|---:|---:|
| [SCT2024](http://www.starchips.com.tw/pdf/datasheet/SCT2024V01_03.pdf) | 16 | constant | 25 MHz | 0.7 × VDD | 180 ns | 20 ns |
| [MBI5024](https://belchip.by/sitedocs/00006155.pdf) | 16 | constant, 3–45 mA | 25 MHz | 0.7 × VDD | 70 ns (100 ns at 3.3 V) | 20 ns |
| [STP16CPC26](https://www.st.com/resource/en/datasheet/stp16cpc26.pdf) | 16 | constant | 30 MHz | **0.8 × VDD** | 150 ns | 20 ns |
| [TLC5916](https://www.ti.com/lit/ds/symlink/tlc5916.pdf) | 8 | constant, 3–120 mA | 30 MHz | 0.7 × VDD | **500 ns** | 20 ns |
| [74HC595](https://www.ti.com/lit/ds/symlink/sn74hc595.pdf) | 8 | none, one resistor per LED | 25 MHz | 3.15 V at 4.5 V | – | – |

- **TLC5916:** certain `OE`/`LE`/`CLK` sequences switch it into a special mode. Keep `OE` still while clocking.
- **74HC595:** at most 70 mA through the whole chip, so eight LEDs at 15 mA are too many.

## Fault finding

| Symptom | Likely cause | What to do |
|---|---|---|
| Single wrong pixels for one frame | shifting while LEDs draw current or `EN` switches | set `display_update_interval` to `2s` on the non-BCM path; if it stops, the transfer is at fault, not the LEDs |
| First 3–5 LEDs of the chain sparkle at high brightness | settle time too short | raise `BCM_SETTLE_US` (15 µs failed, 21 µs was clean, 22 µs is set) |
| Panel frozen, transfer takes about half the expected time | SPI clock register written too early | write `SPI1C`, `SPI1U`, `SPI1U1` before `SPI1CLK` |
| Panel black, WiFi fine | Timer1 interrupt never runs | attach to the NMI, see NOTES.md |
| Panel dark at 16 MHz | unknown, see below | stay at 8 MHz |
| Crash during an update over WiFi | NMI fires while flash is written | `id(panel).stop_bcm()` in `ota: on_begin` |
| WiFi drops on an all-white picture | probably LED current (unverified) | image 11 is disabled; try a 470–1000 µF capacitor and thicker supply wires |
| Picture scrambled, mirrored or split | wrong LED mapping or bit order | see [porting.md](porting.md) |

**16 MHz:** the one test measured 30.2 µs per transfer. 16 µs on the wire plus about 6 µs of overhead should give 22. The panel stayed dark, but the cause may have been the clock setup and not the voltage.

## Measuring

| What | How |
|---|---|
| Transfer time | `log_timing: true` (non-BCM path) logs min/avg/max every 10 s. Compare with bits ÷ clock: a mismatch points at a register bug. |
| Where glitches come from | Slow the refresh to 2 s. No transfers, no glitches: the transfer is to blame. |
| Highest clock | Step up on a checkerboard. All-white hides lost clock edges. Stay at half the first failing speed. |
| Shortest settle time | Full brightness, gradient plus a solid block, lower `BCM_SETTLE_US` step by step and watch the first five LEDs of the chain. |
| Flicker | Look past the panel quickly in a dark room, or film it with a fixed short exposure. |
| Pulse lengths | Logic analyser on `CLK`, `IN`, `CLA`, `EN`, triggered by the latch. Not done yet. |
