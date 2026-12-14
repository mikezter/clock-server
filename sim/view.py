#!/usr/bin/env python3
"""Show a frame stream: live in the terminal, as an animated GIF or as a contact sheet.

Reads the stream format from sim/README.md (stdin or a file); it does not care
whether the frames came from animsim, sources.py or anything else.

  sim/build/animsim --scene tetris:20 | .env/bin/python sim/view.py --term
  sim/build/animsim --scene rain:30   | .env/bin/python sim/view.py --gif rain.gif
  .env/bin/python sim/sources.py img 3 | .env/bin/python sim/view.py --sheet heart.png

Needs Pillow for --gif/--sheet (it is in the ESPHome venv .env).
"""

import argparse
import sys
import time

SIZE = 16


def read_stream(f):
    """Yield (t_ms, levels) per frame; levels[y][x] in 0..255."""
    planes = 1
    for line in f:
        line = line.strip()
        if not line:
            continue
        if line.startswith("#"):
            for field in line[1:].split():
                if field.startswith("planes="):
                    planes = int(field[7:])
            continue
        # Optional trailing "@N": whole-panel brightness 0..255 (PWM), e.g. a DIP transition.
        brightness = 255
        if "@" in line:
            line, b = line.rsplit("@", 1)
            brightness = int(b)
        head, *rest = line.split(None, 1)
        parts = rest[0].split("|") if rest else []
        if len(parts) != planes:
            raise SystemExit(f"view.py: frame at {head} has {len(parts)} planes, header says {planes}")
        levels = [[0] * SIZE for _ in range(SIZE)]
        # Plane 0 is the most significant bit of the brightness level.
        for p, part in enumerate(parts):
            rows = [int(v, 16) for v in part.split()]
            if len(rows) != SIZE:
                raise SystemExit(f"view.py: frame at {head} plane {p} has {len(rows)} rows")
            weight = 1 << (planes - 1 - p)
            for y, row in enumerate(rows):
                for x in range(SIZE):
                    if row & (0x8000 >> x):
                        levels[y][x] += weight
        full = (1 << planes) - 1
        yield int(head), [[v * brightness // full for v in r] for r in levels]


def select(frames, start, end):
    for t, lv in frames:
        if t < start * 1000:
            continue
        if end is not None and t >= end * 1000:
            break
        yield t, lv


def ansi_frame(levels):
    out = []
    for y in range(0, SIZE, 2):
        line = []
        for x in range(SIZE):
            top, bot = levels[y][x], levels[y + 1][x]
            line.append(f"\x1b[38;2;{top};{top // 4};0m\x1b[48;2;{bot};{bot // 4};0m▀")
        out.append("".join(line) + "\x1b[0m")
    return "\n".join(out)


def play_term(frames, speed):
    first = True
    t0 = None
    wall0 = time.monotonic()
    for t, lv in frames:
        if t0 is None:
            t0 = t
        delay = (t - t0) / 1000 / speed - (time.monotonic() - wall0)
        if delay > 0:
            time.sleep(delay)
        if not first:
            sys.stdout.write(f"\x1b[{SIZE // 2}A")
        first = False
        sys.stdout.write(ansi_frame(lv) + f"\n")
        sys.stdout.flush()


def render(levels, scale):
    from PIL import Image, ImageDraw

    img = Image.new("RGB", (SIZE * scale, SIZE * scale), (12, 10, 10))
    d = ImageDraw.Draw(img)
    pad = max(1, scale // 6)
    for y in range(SIZE):
        for x in range(SIZE):
            v = levels[y][x]
            # Off LEDs stay faintly visible, like the real panel's diffuser.
            colour = (30, 26, 24) if v == 0 else (40 + v * 215 // 255, 30 + v * 190 // 255, 20 + v * 140 // 255)
            d.ellipse(
                (x * scale + pad, y * scale + pad, (x + 1) * scale - pad - 1, (y + 1) * scale - pad - 1),
                fill=colour,
            )
    return img


def write_gif(frames, path, scale, speed):
    # Merge runs of identical frames: smaller file, exact timing.
    images, durations = [], []
    prev, prev_t = None, None
    for t, lv in frames:
        if lv == prev:
            continue
        if prev is not None:
            durations.append(t - prev_t)
            images.append(render(prev, scale))
        prev, prev_t = lv, t
    if prev is None:
        raise SystemExit("view.py: no frames")
    durations.append(33)
    images.append(render(prev, scale))
    # GIF timing is in 10 ms steps: carry the rounding error to the next frame.
    out, carry = [], 0.0
    for d in durations:
        want = d / speed + carry
        cs = max(2, round(want / 10))
        carry = want - cs * 10
        out.append(cs * 10)
    images[0].save(path, save_all=True, append_images=images[1:], duration=out, loop=0, disposal=1)
    print(f"{path}: {len(images)} distinct frames, {sum(durations) / 1000:.1f} s", file=sys.stderr)


def write_sheet(frames, path, scale, every, cols):
    from PIL import Image, ImageDraw

    picked = [(t, lv) for i, (t, lv) in enumerate(frames) if i % every == 0]
    if not picked:
        raise SystemExit("view.py: no frames")
    cell = SIZE * scale
    rows = (len(picked) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * (cell + 4), rows * (cell + 16)), (0, 0, 0))
    d = ImageDraw.Draw(sheet)
    for i, (t, lv) in enumerate(picked):
        x, y = (i % cols) * (cell + 4), (i // cols) * (cell + 16)
        sheet.paste(render(lv, scale), (x, y))
        d.text((x + 2, y + cell + 2), f"{t / 1000:.2f}s", fill=(160, 160, 160))
    sheet.save(path)
    print(f"{path}: {len(picked)} frames", file=sys.stderr)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input", nargs="?", default="-", help="frame stream file (default: stdin)")
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--term", action="store_true", help="play in the terminal in real time")
    mode.add_argument("--gif", metavar="PATH", help="write an animated GIF")
    mode.add_argument("--sheet", metavar="PATH", help="write a PNG contact sheet")
    ap.add_argument("--start", type=float, default=0, help="skip frames before this second")
    ap.add_argument("--end", type=float, help="stop at this second")
    ap.add_argument("--speed", type=float, default=1.0, help="playback speed factor")
    ap.add_argument("--scale", type=int, default=12, help="pixels per LED (gif/sheet)")
    ap.add_argument("--every", type=int, default=15, help="sheet: take every Nth frame")
    ap.add_argument("--cols", type=int, default=10, help="sheet: frames per row")
    args = ap.parse_args()

    f = sys.stdin if args.input == "-" else open(args.input)
    frames = select(read_stream(f), args.start, args.end)
    if args.term:
        try:
            play_term(frames, args.speed)
        except (KeyboardInterrupt, BrokenPipeError):
            pass
    elif args.gif:
        write_gif(frames, args.gif, args.scale, args.speed)
    else:
        write_sheet(list(frames), args.sheet, args.scale, args.every, args.cols)


if __name__ == "__main__":
    main()
