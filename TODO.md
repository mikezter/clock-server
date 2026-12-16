# TODO

Open hardware and firmware tasks. Product ideas and the longer roadmap live in `VISION.md`.

## BCM grey levels on the D1 Mini

- **Done (4-bit @ ~200 Hz, branch `bcm`):** Implemented via FRC1 NMI Timer1 ISR + 8 MHz HSPI (`BCM_JOURNEY.md`, `components/obegraensad_panel/NOTES.md`), with Snake tail fade, anti-aliased depth-shaded Cube, and Lava metaballs (image 17).
- **Optional follow-up:** Try 5-bit BCM (`Canvas::PLANES = 5`, 32 levels @ ~155 Hz, `LSB_US = 200 µs`) for finer dark-end gradients, tune brightness curve if desired, and merge `bcm` into `master`.
