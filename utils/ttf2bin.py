#!/usr/bin/env python3

# Copyright 2026 Rafael Peixoto
#
# Permission is hereby granted, free of charge, to any person obtaining a copy of this
# software and associated documentation files (the "Software"), to deal in the Software
# without restriction, including without limitation the rights to use, copy, modify,
# merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
# permit persons to whom the Software is furnished to do so.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
# PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
# HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION
# OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
# SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

# It basically like, TTF to Bin, what did you execpt from "TTF2BIN" name?

"""Convert a CP437 bitmap TTF into a 4096-byte 8x16 glyph table."""
import sys
from PIL import Image, ImageDraw, ImageFont

W, H = 8, 16

# Python's cp437 codec maps 0x00-0x1F and 0x7F to control characters,
# so their visible glyphs are listed by hand.
LOW = "\0☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼"


def cp437_char(code):
    if code < 0x20:
        return LOW[code]
    if code == 0x7F:
        return "⌂"
    return bytes([code]).decode("cp437")


def main():
    if len(sys.argv) != 3:
        sys.exit(f"usage: {sys.argv[0]} font.ttf out.bin")

    font = ImageFont.truetype(sys.argv[1], H)
    table = bytearray()

    for code in range(256):
        img = Image.new("1", (W, H), 0)
        if code != 0:
            draw = ImageDraw.Draw(img)
            draw.fontmode = "1"  # no anti-aliasing
            draw.text((0, 0), cp437_char(code), font=font, fill=1)
        # Mode "1" packs 8 pixels per byte, leftmost pixel in bit 7.
        table += img.tobytes()

    with open(sys.argv[2], "wb") as f:
        f.write(table)
    print(f"wrote {len(table)} bytes to {sys.argv[2]}")


if __name__ == "__main__":
    main()