# TODO

Open hardware and firmware tasks. The product idea is in [VISION.md](VISION.md), finished work in the git history and [docs/log/](docs/log/).

## Check on the panel

- **Settle time of 22 µs.** 21 µs was clean, 15 µs was not, and it was 30 µs until 17 Dec 2026. Test at ≥ 91% brightness with a gradient and a solid block, watch the first five LEDs of the chain. Raise `BCM_SETTLE_US` and `BCM_DEAD_US` if they sparkle.
- **16 MHz HSPI.** The panel stayed dark, but the measured 30.2 µs doesn't fit 16 MHz (expected: about 22). Read the registers back before blaming the voltage. [docs/hardware.md](docs/hardware.md#fault-finding)
- **Image 11 (all white).** WiFi dropped while it was shown, cause unverified. Try a 470–1000 µF capacitor and thicker supply wires, then enable it again.

## Driver

- **Other panels:** `panel_type: frekvens | linear | serpentine`. Steps in [docs/porting.md](docs/porting.md#changes-in-the-driver).
- **Shifting while lit** as an option for panels with enough signal margin (FREKVENS, or OBEGRÄNSAD behind a 74AHCT125). One interrupt per plane instead of three and almost no dark time.

## Features

- **Live video over UDP.** A grey frame is 256 bytes, one packet, 15 KB/s at 60 fps. Receive it like `components/game_input/` (lwIP callback copies, `loop()` does the rest) and fall back to the clock after 2–3 s without packets. [DDP](http://www.3waylabs.com/ddp/) on port 4048 would work with xLights and LedFx. Needs a small sender script (ffmpeg to 16×16 grey; mind the 2:3 LED spacing).
- **Grey images from the Worker.** Bitmaps are still 1 bit per pixel. Needs a versioned format at `/img/<id>` and a level picker in the pixel editor.
