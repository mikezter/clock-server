# 256 bits and a quiet rail

*Driving an IKEA OBEGRÄNSAD from an ESP8266, part 1 of 2. [Part 2](part-2-grey-levels.md) adds the grey levels.*

My OBEGRÄNSAD wall lamp shows the time. A Wemos D1 Mini replaced IKEA's controller, running ESPHome with a driver I had inherited through a [chain of forks](#where-the-driver-comes-from). For months that was good enough, apart from one flaw: when the lamp was dimmed, a few wrong pixels lit up for a single frame every few seconds.

I wanted to go further and give each pixel its own brightness. That needs a lot more data pushed into the panel, so the transfer had to become faster and the wrong pixels had to go. Both took one evening and no new parts. The second problem turned out to be the interesting one.

## What is inside the lamp

Many LED matrices light one row at a time and rely on your eye to fill in the rest. The OBEGRÄNSAD doesn't. It has 16 driver chips with 16 outputs each, one output per LED, so all 256 LEDs can be on at once. The chips (SCT2024 or the compatible MBI5024) form one long shift register:

| Pad | Job |
|---|---|
| `IN` | Data. One bit per LED goes in here. |
| `CLK` | Each rising edge moves every bit one place down the chain. |
| `CLA` | Latch. A pulse copies all 256 shifted bits to the outputs at once. |
| `EN` | Output enable, active low. High switches every LED off but keeps the data. |

Two details matter later. Shifting and showing are separate: you can push in a new picture while the old one is still lit. And an LED is either on or off. The chip has no notion of "half".

## 770 µs is too slow

My driver toggled the clock and data pins in software. One picture took 770 µs, and up to 830 µs when WiFi interrupted it halfway.

For a clock at 30 frames per second, that is fine. For grey levels it isn't, because those need about 1,400 to 2,400 pictures per second. The ESP8266 has a hardware SPI port for this job, HSPI, but it is tied to fixed pins: clock on `GPIO14`, data on `GPIO13`. I had the brightness signal and the button there, so four wires had to move.

| Signal | Panel pad | Before | After |
|---|---|---|---|
| Clock | `CLK` | `D2` (`GPIO4`) | `D5` (`GPIO14`) |
| Data | `IN` | `D1` (`GPIO5`) | `D7` (`GPIO13`) |
| Button | at the old controller | `D7` (`GPIO13`) | `D2` (`GPIO4`) |
| Brightness | `EN` | `D5` (`GPIO14`) | `D1` (`GPIO5`) |
| Latch | `CLA` | `D6` (`GPIO12`) | `D6`, unchanged |

Most guides say the latch has to move as well, because HSPI claims `GPIO12` as its input. That only happens if you call Arduino's `SPI.begin()`. The panel never sends anything back, so I skipped that call, set up the SPI registers directly and switched only the two pins I needed:

```cpp
pinMode(14, SPECIAL);  // HSPI clock
pinMode(13, SPECIAL);  // HSPI data
// GPIO12 stays an ordinary output and keeps driving the latch.
```

The SPI port also has a 64-byte buffer. One picture is 32 bytes, so it goes out in a single burst while the CPU does something else.

| Before | After |
|---|---|
| ![The D1 Mini before the rewire, with wires crossing the antenna](../img/wiring-before.png) | ![The D1 Mini after the rewire, with wires routed around the board](../img/wiring-after.png) |

Before unplugging the board to solder, I flashed the new pin numbers with the old, slow code. That way, a dark panel would have meant a bad solder joint and nothing else. It came back up at once. WiFi reception had also improved, from -67 to -59 dB, because the wires no longer ran across the antenna.

## Frozen at 20:52

Then I switched on the SPI code. The board joined WiFi and cheerfully logged a new picture every 33 ms. The panel showed 20:52 and kept showing it.

The log held the clue. I had started at a cautious 1 MHz, where 256 bits take 256 µs. The driver reported 134 µs. No amount of tuning makes a wire faster than its clock, so the clock couldn't be what I thought it was.

Reading the registers back confirmed it. I had written the clock divider first and the general SPI settings afterwards, and the lower bits of the divider were now zero. The port ran at twice the intended speed and, worse, never moved the clock pin. The panel received no edges, so it kept its last picture.

Writing the divider last fixed it. The same measurement now said 263 µs: 256 on the wire, 7 for everything around it.

This is the habit I'd recommend from the whole evening: **work out how long the transfer must take, then compare.** A wrong number tells you more than a dark panel.

## How fast can it go?

| Transfer | Shortest | Average | Longest | Panel |
|---|---:|---:|---:|---|
| Software, new wiring | 769.8 µs | 780.8 µs | 861.5 µs | fine |
| HSPI 1 MHz | 262.8 µs | 271.2 µs | 298.1 µs | fine |
| HSPI 4 MHz | 69.7 µs | 77.6 µs | 106.6 µs | fine |
| **HSPI 8 MHz** | **37.6 µs** | **47.8 µs** | **64.7 µs** | **fine** |
| HSPI 16 MHz | 30.2 µs | 34.6 µs | 44.3 µs | dark |

I stayed at 8 MHz, about 20 times faster than before.

By my own rule, the last row deserves suspicion. At 16 MHz the burst should take 16 µs, plus about 6 µs around it. I measured 30. So I know that setting doesn't work, but I can't say whether the panel gave up or my clock setup did. Treat it as "8 MHz is tested", not as "16 MHz is the limit of the panel".

## The wrong pixels

The faster transfer did not cure the wrong pixels. On a checkerboard pattern, something still flashed every 4 to 10 seconds. (Don't test with an all-white picture. If every bit is a 1, a missed clock edge changes nothing you could see.)

The most useful experiment was also the cheapest. I changed the refresh from every 33 ms to every 2 seconds. That means 60 times fewer transfers, and the picture was rock solid. So the LEDs were fine, the latched data was fine, and the damage was done *during* those 38 µs of transfer.

What else was going on at that moment? Dimming. Brightness came from switching `EN` on and off 300 times per second, which gives an edge every 1.7 ms. Around 2.3% of transfers collide with one, or about one every second and a half. Not every collision flips a visible bit, so an error every few seconds fits.

I made the driver wait for an edge, give it 15 µs to settle, and transfer in the quiet stretch that followed. Dimmed, the panel was now clean.

At full brightness there are no edges at all, because `EN` simply stays low. There, of all places, a rare glitch remained.

## It was the current

At full brightness, nothing switches, but every lit LED draws current while the bits go in. I tried the opposite: turn the LEDs off for 53 µs, transfer, turn them back on. That is 0.16% of a frame, far too short to notice.

The glitch was gone, at every brightness level.

The datasheet offers an explanation. The SCT2024 only promises to read a signal as "high" from 0.7 times its supply voltage:

| Panel | Supply | Needs at least | Left over from 3.3 V |
|---|---:|---:|---:|
| OBEGRÄNSAD | 5.0 V | 3.5 V | **-0.2 V** |
| FREKVENS (its smaller IKEA sibling) | 4.0 V | 2.8 V | +0.5 V |

My 3.3 V signals are officially too low. They work because real chips are better than their guaranteed limits. But the LED current flows back through the same thin ground wire the signals refer to. If that lifts the panel's ground by a fraction of a volt, the little headroom there is disappears, and a clock edge gets lost.

I haven't put a scope on it, so this is the best explanation I have and not a measurement. It does fit what others saw. [Blinkenbox](https://github.com/eldstal/blinkenbox) drives a FREKVENS from a Raspberry Pi Pico, also with 3.3 V signals, and shifts at 12.5 MHz without switching the LEDs off for it. Its README still warns you, with two exclamation marks, to keep the power wire away from the signal wires. [Sprite_tm](https://spritesmods.com/?art=frekvens&page=4) leaves the LEDs on permanently, too. He powers his ESP32 straight from the FREKVENS' 4 V supply, so his signals are higher to begin with.

Not everyone needs the pause, even on the same lamp. The other well-known OBEGRÄNSAD firmware, [ph1p's](https://github.com/ph1p/ikea-led-obegraensad), shifts at 10 MHz with the LEDs on. It also sends a new picture at least 3,000 times per second, so a wrong bit is gone after a third of a millisecond. Mine stayed for 33. And boards, wires and power supplies differ. Take the pause as what my panel needed, not as a law.

The textbook fix for a 5 V panel is a level shifter such as a 74AHCT125, which accepts 3.3 V as high and puts out 5 V. I haven't needed one yet.

## If you want to copy this

- Keep the latch on `GPIO12` and skip `SPI.begin()`.
- Write the ESP8266's SPI clock register last.
- Test with a checkerboard, not with white.
- If you see glitches, slow the refresh to 2 seconds. If they stop, look at the transfer, not at the LEDs.
- If that's where the glitches come from, switch the LEDs off while you shift, or use a level shifter.
- Keep wires off the antenna, and keep power and `EN` away from clock and data.

A picture now takes 38 µs instead of 770, and my driver has one rule: never shift while the LEDs are lit. Switching off for 53 µs was free at 30 pictures per second. In [part 2](part-2-grey-levels.md) the panel needs more than 2,000, and the pause becomes the thing to fight.

---

## Where the driver comes from

I didn't start from zero. The repository began as a fork, and these people came before me:

- [frumperino](https://github.com/frumperino/FrekvensPanel) wrote the Arduino library for the FREKVENS.
- [Prashant Sinha](https://github.com/prashnts/esphome-frekvens-panel) turned it into an ESPHome component in 2021, and [Stéphane Lepin](https://github.com/Palakis/esphome-frekvens-panel) kept it working.
- [phiten](https://github.com/phiten/esphome-ikea-led-matrix) added the OBEGRÄNSAD in 2022 and worked out which bit belongs to which LED, with thanks to [SpeckiJ](https://github.com/SpeckiJ/esphome-ikea-led-matrix). Sascha Seidel and Markus Langer contributed later fixes.

I have since rewritten the driver, but phiten's LED table is still in it, unchanged.

## Sources

- [SCT2024 datasheet](http://www.starchips.com.tw/pdf/datasheet/SCT2024V01_03.pdf) and [MBI5024 datasheet](https://belchip.by/sitedocs/00006155.pdf): logic levels
- [SN74AHCT125 datasheet](https://www.ti.com/lit/ds/symlink/sn74ahct125.pdf): the level shifter
- [Spritesmods, FREKVENS hack](https://spritesmods.com/?art=frekvens&page=3) and [`esp32-frekvens`](https://github.com/Spritetm/esp32-frekvens): the 4 V supply, and shifting while lit
- [`blinkenbox`](https://github.com/eldstal/blinkenbox): 3.3 V signals into a FREKVENS
- [`ikea-led-obegraensad`](https://github.com/ph1p/ikea-led-obegraensad): shifting while lit on the same panel

My code is in [mikezter/clock-server](https://github.com/mikezter/clock-server), the driver in [`components/obegraensad_panel`](https://github.com/mikezter/clock-server/tree/master/components/obegraensad_panel). The unedited notes from that evening are in the [HSPI log](https://github.com/mikezter/clock-server/blob/master/docs/log/HSPI_JOURNEY.md).
