# TODO

Open hardware and firmware tasks. Product ideas and the longer roadmap live in `VISION.md`.

## Move the panel onto hardware SPI (ESP8266)

Today `write_frame_()` bit-bangs the 256 bits with `ISRInternalGPIOPin` and a 1 µs clock pulse per bit (`components/obegraensad_panel/obegraensad_panel.cpp`). The ESP8266's HSPI can only clock out on fixed pins, so this needs a rewire on the D1 Mini.

**Rewire** (pin constraints: `components/obegraensad_panel/NOTES.md`, "Pins and SPI"):

| Signal     | now            | with HSPI                                                     |
|------------|----------------|---------------------------------------------------------------|
| clock      | GPIO4 (D1)     | GPIO14 (D5, HSPI CLK)                                         |
| data       | GPIO5 (D2)     | GPIO13 (D7, HSPI MOSI)                                        |
| latch      | GPIO12 (D6)    | GPIO12 if MISO stays unclaimed, else GPIO15 (D8, boot pin, pulled low: fine for a latch) |
| button     | GPIO13 (D7)    | GPIO4 (D1)                                                    |
| brightness | GPIO14 (D5)    | GPIO5 (D2), still `esp8266_pwm` 300 Hz                        |

Both devices share the wiring through `common.yaml`, so the simple device moves too.

**Firmware:** drive HSPI directly (registers, or the Arduino core's `SPI` without `SPI.begin()` claiming GPIO12), LSB first, the 16 words as 32 bytes in the current order, then the latch pulse. No `lib_deps`. Keep the bit-bang path selectable until the SPI path is confirmed on the panel, and keep the output bit-exact (host test as described in NOTES.md, "Driver invariants"). Start at a low SPI clock (1 MHz) and raise it step by step; the panel's long ribbon and its driver chip limit how fast it can go.

**Measure before and after** (same firmware build otherwise, same brightness levels):

1. Time of `write_frame_()`: `ESP.getCycleCount()` around the call, log min/avg/max every 10 s. Baseline first, on the current wiring.
2. Loop time and the "took a long time" warnings in `esphome logs`.
3. Glitches at partial brightness (stage 5 and 20): wrong pixels per minute on a static image and on the clock, counted by eye or on video. Same at full brightness as control.
4. Optional, if a logic analyser is at hand: clock/latch edges against the PWM edges.

**What we expect:**

- Shift-out drops from several hundred µs (bit-bang, about 1.3–2 µs per bit) to roughly 30–40 µs at 8 MHz, plus the latch. The CPU gains about 1–1.5 % at 30 fps: not noticeable on its own.
- Fewer glitches from WiFi interrupts landing mid-frame, because the window is 10–20× shorter and HSPI keeps clocking during an interrupt (only the latch remains a CPU write).
- No help for the partial-brightness flicker if the PWM-coupling hypothesis in `VISION.md` ("Flicker and brightness PWM") is right; steeper, faster clock edges could even make it worse. If the flicker stays unchanged after the switch, that supports the hypothesis and points at the RC fixes listed there.
- The real gain is headroom: a plane in ~35 µs is the precondition for BCM grey levels (`VISION.md`, "Grey levels"). Even with SPI the ESP8266 stays tight for that because of WiFi jitter, so this is also a test of how far the D1 Mini can go before moving to an ESP32.
