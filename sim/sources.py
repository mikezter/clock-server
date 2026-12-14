#!/usr/bin/env python3
"""Frame sources that do not come from a firmware animation.

Writes a 16x16 bitmap as 16 rows (decimal, MSB = leftmost pixel), the format
GET /img/<id> serves and animsim's file=PATH scene reads. With --stream S it
writes a frame stream of S seconds instead, for sim/view.py.

  sources.py img 3                  # bitmap 3 from the Worker
  sources.py clock 12:34            # the clock face as the device draws it
  sources.py clock --no-time        # "--" over "--" (no NTP time yet)
  sources.py img 12 --stream 2 | sources.py ... | view.py --sheet x.png

The clock is rasterised like ESPHome's font component does it (FreeType,
monochrome, 04B03.ttf at size 8, offsets from the ascender) and placed like
the display lambda: HH at (4, 0), MM at (4, 8).
"""

import argparse
import math
import os
import sys
import urllib.request

SIZE = 16
WORKER = "http://clock-server.mikezter.workers.dev"
FONT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "04B03.ttf")
FONT_SIZE = 8


def fetch_img(img_id, base):
    # Cloudflare answers urllib's default User-Agent with 403.
    req = urllib.request.Request(f"{base}/img/{img_id}", headers={"User-Agent": "obegraensad-sim"})
    with urllib.request.urlopen(req, timeout=10) as r:
        body = r.read().decode()
    rows = [int(v) for v in body.split()]
    if len(rows) != SIZE:
        raise SystemExit(f"sources.py: /img/{img_id} returned {len(rows)} rows")
    return rows


def pt_to_px(pt):
    return math.ceil(pt / 64)


def glyph(face, ch):
    """(bitmap rows, advance, offset_x, offset_y) like esphome/components/font."""
    import freetype

    face.set_pixel_sizes(FONT_SIZE, 0)
    face.load_char(ch, freetype.FT_LOAD_RENDER | freetype.FT_LOAD_TARGET_MONO)
    bm = face.glyph.bitmap
    pixels = [[bool(bm.buffer[y * bm.pitch + x // 8] & (0x80 >> (x % 8))) for x in range(bm.width)] for y in range(bm.rows)]
    ascender = pt_to_px(face.size.ascender) or FONT_SIZE
    return pixels, pt_to_px(face.glyph.metrics.horiAdvance), face.glyph.bitmap_left, ascender - face.glyph.bitmap_top


def print_text(rows, face, x, y, text):
    for ch in text:
        pixels, advance, ox, oy = glyph(face, ch)
        for gy, line in enumerate(pixels):
            for gx, on in enumerate(line):
                px, py = x + ox + gx, y + oy + gy
                if on and 0 <= px < SIZE and 0 <= py < SIZE:
                    rows[py] |= 0x8000 >> px
        x += advance


def clock(hhmm):
    import freetype

    face = freetype.Face(FONT)
    rows = [0] * SIZE
    hh, mm = ("--", "--") if hhmm is None else ("%02d" % int(hhmm.split(":")[0]), "%02d" % int(hhmm.split(":")[1]))
    print_text(rows, face, 4, 0, hh)
    print_text(rows, face, 4, 8, mm)
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("img", help="bitmap from the Worker's GET /img/<id>")
    p.add_argument("id", type=int)
    p.add_argument("--base", default=WORKER, help=f"Worker URL (default {WORKER})")
    p = sub.add_parser("clock", help="the clock face")
    p.add_argument("time", nargs="?", default="12:34", help="HH:MM (default 12:34)")
    p.add_argument("--no-time", action="store_true", help="draw -- -- like before NTP sync")
    for p in sub.choices.values():
        p.add_argument("--stream", type=float, metavar="S", help="write a frame stream of S seconds")
    args = ap.parse_args()

    rows = fetch_img(args.id, args.base) if args.cmd == "img" else clock(None if args.no_time else args.time)
    out = sys.stdout
    if args.stream is None:
        out.write("\n".join(str(r) for r in rows) + "\n")
    else:
        out.write("#obeg v1 size=16 planes=1 frame_ms=33\n")
        frame = " ".join("%04x" % r for r in rows)
        for t in range(0, max(1, int(args.stream * 1000)), 33):
            out.write(f"{t} {frame}\n")


if __name__ == "__main__":
    main()
