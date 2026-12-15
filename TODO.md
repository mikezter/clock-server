# TODO

Open hardware and firmware tasks. Product ideas and the longer roadmap live in `VISION.md`.

## BCM grey levels on the D1 Mini

Grey levels on the current HSPI wiring (`VISION.md`, "Grey levels"; how the wiring got there: `HSPI_JOURNEY.md`). At 8 MHz a 256-bit plane shifts in 32 µs into the double-buffered shift registers, so an `IRAM_ATTR` Timer1 ISR replacing `esp8266_pwm` has >10× headroom for a 333 µs LSB slot (4-bit @ 200 Hz). The canvas is prepared (`PLANES`, see `components/obegraensad_panel/NOTES.md`).
