# TODO

Open hardware and firmware tasks. Product ideas and the longer roadmap live in `VISION.md`.

## BCM grey levels on the D1 Mini

- **Done (4/6/7/8-bit presets, `7bit_60fps` default):** Implemented via FRC1 NMI Timer1 ISR + 8 MHz HSPI ([BCM_JOURNEY.md](BCM_JOURNEY.md), [components/obegraensad_panel/NOTES.md](components/obegraensad_panel/NOTES.md)), plus direct single-pass HSPI plane packing, sub-10 µs inline LSB roll-up, and dynamic CPU-frequency latch scaling.
- **Next ideas ([BCM_IDEAS_AND_GUIDE.md](BCM_IDEAS_AND_GUIDE.md)):** Per-pixel CIE 1931 lightness LUT + temporal dithering (FRC), Split-MSB (MIBAM) option, `panel_type: frekvens` / multi-panel portability (+ optional overlapped shift for 4 V FREKVENS or 74AHCT125), and non-blocking UDP/DDP 256-byte live grayscale video streaming.
