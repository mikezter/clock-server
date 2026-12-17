# 1,024 grey levels from LEDs that only know on and off

*Driving an IKEA OBEGRÄNSAD from an ESP8266, part 2 of 2. [Part 1](part-1-quiet-rail.md) covers the wiring and the transfer.*

At the end of part 1, the ESP8266 could push a full picture into the panel in 38 µs, provided the LEDs were off while it did so. Each LED was still either on or off. This part is about everything in between: grey levels without flicker, on a single-core chip that also has to keep WiFi alive.

## Why ordinary dimming doesn't fit

To dim one LED, you switch it on and off quickly and vary the ratio. For 256 brightness levels, you divide each cycle into 255 slices and decide for each slice whether the LED is on.

Here, every slice means a new picture for the whole panel. At 200 cycles per second, that is 51,000 pictures per second, or one every 19.6 µs. At 8 MHz, a picture spends 32 µs on the wire alone. It isn't a matter of optimising. It does not fit.

## Let the binary digits do the work

Binary code modulation (BCM) gets there with far fewer pictures. Take a brightness of 85, which is `01010101` in binary. The digits already say what it is made of: 64 + 16 + 4 + 1.

So you don't show 255 equal slices. You show eight pictures, one per binary digit, and leave each one on twice as long as the next. The LED with value 85 is lit in four of them, and 85 out of 255 units of time is exactly what you wanted.

Eight pictures instead of 255, and the number only grows by one for each extra bit. [Batsocks](https://www.batsocks.co.uk/readme/art_bcm_3.htm) has the classic explanation, with diagrams.

## Three steps per picture

Part 1 left me with a rule: never shift while the LEDs are lit. So every picture goes through three steps, each started by a hardware timer:

```text
1. Dark    EN high, LEDs off. Wait for the supply to settle.
2. Shift   Start the SPI burst and leave. The hardware sends the bits.
3. Show    Pulse the latch, EN low. LEDs on for this picture's share of time.
```

Each step takes a few microseconds of CPU time and returns. Overall brightness needs no separate dimming signal any more: it just shortens step 3 for every picture.

The settling time had to be found by eye. With 15 µs, the first three to five LEDs in the chain still sparkled at high brightness. At 21 µs they were clean. I used 30 µs at first and now run 22, which is close to the edge. If the sparkle ever returns, that is the first number I'll raise.

The main program paints into one buffer while the timer code reads from another, and they swap only at the start of a cycle. That way, no cycle ever mixes two frames.

## A perfectly healthy black panel

The first version started cleanly, joined WiFi, and showed nothing at all.

The registers made no sense together. The timer was counting. It reported that it had fired. Its interrupt was enabled. My function had been called zero times.

I found the way out in the ESP8266 Arduino core, in the PWM code that had dimmed this very panel for months. It doesn't use the timer's normal interrupt. It hooks into the non-maskable one (NMI), which nothing can postpone:

```cpp
timer1_disable();
ETS_FRC_TIMER1_INTR_ATTACH(NULL, NULL);
ETS_FRC_TIMER1_NMI_INTR_ATTACH(my_isr);
timer1_enable(TIM_DIV16, TIM_EDGE, TIM_SINGLE);
```

That worked at once. I still don't know why the normal interrupt stayed silent in my build. [Another OBEGRÄNSAD project](https://github.com/ph1p/ikea-led-obegraensad) uses it on the same chip.

The NMI has a welcome side effect, since WiFi can't delay it. It also has a sharp edge: it fires even while the flash memory is being written, when no code can be read from flash. Everything it touches has to sit in RAM, and it must be switched off before a firmware update over WiFi. My update hook now does that first.

## The shortest picture sets the limit

With 7 bits (128 levels), the shortest picture was lit for 36 µs and the longest for 2,304 µs. The whole cycle ran at 198 Hz.

Dimming broke it. At 10% brightness, those 36 µs become 3.6 µs, and that is about as long as it takes to enter and leave an interrupt. I had set a lower limit of 10 µs and dropped every picture that fell below it. At night, when you look most closely at dark shades, 128 levels shrank to 16.

Batsocks mentions the remedy in a small-print note, for readers "feeling masochistic". Don't leave the interrupt for the shortest pulses. Switch the LEDs on, count CPU cycles, switch them off, and carry on.

For pulses of 2 to 9 µs, that is what the driver does now. It wastes a few microseconds per cycle and saves an interrupt each time. It also opens up something bigger: if a 4 µs pulse is reliable, the shortest picture can *start* at 4 µs, and ten bits fit into a cycle:

| | 16 December | 17 December |
|---|---:|---:|
| Levels | 128 | 1,024 |
| Shortest pulse | 36 µs | 4 µs |
| Dark time per picture | 68 µs | 55 µs |
| Cycles per second, full brightness | 198 | 213 |
| Levels left at 10% brightness | 32 | 256 |
| Levels left at the dimmest setting (3%) | 16 | 64 |

(Cycle rates and remaining levels are calculated from the driver's timing, not measured with a scope.)

## Why 1,024 levels aren't too many

An LED that is on half the time looks about three quarters as bright as one that is fully on. Our eyes spread out the dark end and squeeze the bright end, so evenly spaced duty cycles look anything but even. The jump from 1% to 2% is obvious. From 98% to 99%, you'd never notice.

The CIE 1931 lightness formula describes this, and a small table corrects for it: animations ask for a *perceived* brightness from 0 to 255, and the table returns the matching duty cycle. A value of 64, a quarter of full brightness to the eye, comes out at just 4.4%.

This is where the bits go. After the correction, the darkest quarter of the scale has to fit into the lowest 4% of the range:

| Bits | Different steps in the darkest quarter | Different steps overall |
|---:|---:|---:|
| 4 | 2 | 16 |
| 7 | 6 | 123 |
| 8 | 12 | 174 |
| **10** | **44** | **236** |

With 7 bits, the last quarter of a fade into black has six steps. With 10, it has 44. [Sprite_tm's FREKVENS](https://spritesmods.com/?art=frekvens&page=4) uses the same correction. The table lives in flash and costs no RAM.

## Splitting the longest picture

BCM has one awkward spot, halfway up the scale. Level 512 is a single long pulse in the first half of the cycle. Level 511 is all the other pictures, in the second half. If a pixel fades from 511 to 512, two bright halves land back to back, and you can see a flash. In the other direction, you get a gap.

The fix is to cut the longest picture in two and slide another one in between:

```text
before:  [ 2048 µs ][ 1024 ][ 512 ][ 256 ] ...
after:   [ 1024 ][ 1024 ][ 1024 ][ 512 ][ 256 ] ...
           big/2   2nd     big/2
```

Now 511 and 512 are both lit in two evenly spaced portions, only in opposite ones. Crossing from one to the other moves the light by a quarter of a cycle instead of half. For mid-grey, the flicker rate doubles as well, to about 426 Hz. The price is one extra transfer per cycle and no memory, since it shows the same picture twice.

The idea comes from MIBAM, short for mirror-image bit angle modulation, by [Darrel Taylor](https://dt.picbasic.co.uk/CODEX/MIBAM) on the PICBASIC forum, who credits a remark by forum member RadikalQ3. His version plays the whole sequence forwards and then backwards. Mine only splits the longest picture, which costs less.

That matters because 213 Hz isn't quite where I'd like it to be. Batsocks recommends at least 240 Hz, as the eye picks up flicker when it sweeps across a light. My panel gets there only at the dim end, where the dark time disappears into pauses that exist anyway.

## How others solved it

I compared my driver with four other projects for IKEA's two panels. The figures come from reading their source code in December 2026, not from running them:

| Project | Chip | Method | Levels | Full cycles/s | Interrupts/s | Picture memory |
|---|---|---|---:|---:|---:|---:|
| This one | ESP8266 | BCM, dark while shifting | 1,024 | 213–244 | 4,400–7,000 | 640 B |
| [esp32-frekvens](https://github.com/Spritetm/esp32-frekvens) | ESP32 | BCM, shifts while lit | 256 | 78 | 630 | 512 B |
| [ikea-led-obegraensad](https://github.com/ph1p/ikea-led-obegraensad) | ESP8266 / ESP32 | 64 equal slices, reordered | 64 | 49 / 78 | 3,100 / 5,000 | 4,096 B |
| [Frekvens](https://github.com/VIPnytt/Frekvens) | ESP32, 240 MHz | 255 equal slices | 256 | 72 | 18,400 | 8,160 B |
| [Blinkenbox](https://github.com/eldstal/blinkenbox) | Pi Pico W | BCM, unrolled in memory | 32 | 62 | **0** | 2,048 B |

Full cycles per second aren't the whole story. `ikea-led-obegraensad` shuffles its slices so that a dim pixel blinks many times per cycle, which flickers far less than the number suggests.

Blinkenbox is the odd one out. It lets the Pico's programmable I/O and two DMA channels feed the panel in an endless loop, and the processor is never involved. The ESP8266 has nothing like it, so mine has to be frugal instead.

## Taking it to another panel

Nothing in this method is specific to the OBEGRÄNSAD. Three questions decide whether it fits yours:

1. **Does every LED have its own output?** If rows are scanned, as on HUB75 panels, the number of transfers multiplies by the number of rows. Use an ESP32 or a Pico with DMA for those.
2. **What does the panel need as a high signal?** Compare 0.7 times its supply with your 3.3 V. With clear headroom, or a level shifter, you can shift while the LEDs are lit. Most of the dark time disappears, along with two of the three interrupts. I haven't built that yet.
3. **Which bit is which LED?** Don't trace the board. Shift in a single 1, then only zeros, latch after each step, and film the dot as it wanders through the chain.

The ESP8266's SPI buffer holds 512 bits, so two chained 16×16 panels would still go out in one burst.

## What's left

A FREKVENS version is on the list. So is live video: one greyscale frame for this panel is 256 bytes and fits into a single network packet. Sixty of those per second come to 15 KB/s, which even an ESP8266 shrugs off.

Very little of this was about computing power. The chip spends its time waiting: for a supply to settle, for a shift to finish, for a 4 µs pulse to end. The work was finding out which of those waits were needed.

---

## Sources

Methods:

- [Batsocks, "LED dimming using Binary Code Modulation"](https://www.batsocks.co.uk/readme/art_bcm_3.htm): BCM, the [240 Hz advice](https://www.batsocks.co.uk/readme/art_bcm_4.htm) and the trick with short pulses
- [Darrel Taylor, MIBAM](https://dt.picbasic.co.uk/CODEX/MIBAM): the mirrored sequence
- [ledshield, "LED brightness to your eye"](https://ledshield.wordpress.com/2012/11/13/led-brightness-to-your-eye-gamma-correction-no/): the CIE 1931 table, which Sprite_tm uses as well
- [ESP8266 Arduino core](https://github.com/esp8266/Arduino/blob/master/cores/esp8266/core_esp8266_waveform_pwm.cpp): how to attach the timer to the NMI

Other drivers, besides the table above:

- [Spritesmods, FREKVENS hack](https://spritesmods.com/?art=frekvens&page=4), the article about `esp32-frekvens`

My driver goes back to a [fork of phiten's ESPHome component](https://github.com/phiten/esphome-ikea-led-matrix); [part 1](part-1-quiet-rail.md#where-the-driver-comes-from) has the whole chain. The code is in [mikezter/clock-server](https://github.com/mikezter/clock-server), the driver in [`components/obegraensad_panel`](https://github.com/mikezter/clock-server/tree/master/components/obegraensad_panel). To adapt it, start with the [porting guide](https://github.com/mikezter/clock-server/blob/master/docs/porting.md).
