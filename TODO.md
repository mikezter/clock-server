# TODO

Open hardware and firmware tasks. Product ideas and the longer roadmap live in `VISION.md`.

## BCM grey levels on the D1 Mini

- **Done (`10bit_60fps` + `tone_curve: cie1931` + `split_msb: true`):** Implemented via FRC1 NMI Timer1 ISR + 8 MHz HSPI ([BCM_JOURNEY.md](BCM_JOURNEY.md), [components/obegraensad_panel/NOTES.md](components/obegraensad_panel/NOTES.md)), direct single-pass HSPI plane packing, sub-10 µs inline LSB roll-up (`2..9 µs`), interleaved Split-MSB / MIBAM, 0-RAM `PROGMEM` CIE 1931 lightness LUT, and butter-smooth 60 fps pure-perceptual animations.
- **Next ideas ([BCM_IDEAS_AND_GUIDE.md](BCM_IDEAS_AND_GUIDE.md)):** `panel_type: frekvens` / multi-panel portability (+ optional overlapped shift for 4 V FREKVENS or 74AHCT125), optional 160 MHz ESP8266 CPU clock, and non-blocking UDP/DDP 256-byte live grayscale video streaming.
