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

# I only made this for testing Terminal ANSI, so it can show ENDOOM lump, it not serious thing for Program but hey
# i love DOOM, and i love that happy floating meatball

#                      --+*=+**=-
#                    .--::=::----=:
#                      -=.:-:::-+
#                       --.  :::.:=:
#         --* ...   .*%+:..%%%:.:%*:   ... -:
#        -:..       .=*+..:#%#=.:*+:.      .:=:
#      -:.-         :=+.  :*#+: .++=.        -..
#     ==.  .-=.    --:.:.. -%*: . -++    .++...-=:
#   -*:      .:::::. .=#*::.*-:*#=..:=----.     .==.
#   =.           .+-:-=+-.    .:==.+#.             :
#   =.         .+::+*:     ..    .**++*:           ::
#  :::        :=:+*   .  -.@%.-      =:.=-         .:
# .: ::.      .-=-.     -%%##%%:  .. .==-:
# ::==.:=       .  ..   .:%%%%+..   ...       ..-*:.=
#  ::: :-=+..= :=+*#*-.      .    :+**+=:..:=: -    .
#        . .-=.:--=++++. :=*#+: .+*++=-:. =- .
#                .::::. .:=++=:: ::::....   .
#            ...        ..::::..        ...
#         ....:. ..=:.=          :.:=.. .:..:.
#         .-=-.  .-:.              .:-.  .++-.
#        ..=+:.  -+.:=-          :-=.+-  .=*=..
#         :==:   -+.                .+-   :+=:
#         -=-:   -+..--          ---.+-   :==:
#          =-:   -+.  +          +  .+-   :-=
#                :=::==-.       .==::=:
#          .:-   ..=-:.          .:-=..   -:.
#           .::    ..              ..   --..
#            .:=-                     --:.
#              .:-=:::-             -:..

# Yes, this is Freedoom Trilobite, Orginial image is in Freedoom IWAD Lumps OR Freedoom GitHub: https://github.com/freedoom/freedoom/blob/master/sprites/heada1.png

"""Show a WAD's ENDOOM screen in rafaterm or stdout redirect to ANS file."""
import struct
import sys

# VGA color order -> ANSI color order
ANSI = [0, 4, 2, 6, 1, 5, 3, 7]


def read_lump(path, name):
    with open(path, "rb") as f:
        _, count, directory = struct.unpack("<4sii", f.read(12))
        f.seek(directory)
        entries = [struct.unpack("<ii8s", f.read(16)) for _ in range(count)]
        for pos, size, raw in reversed(entries):
            if raw.rstrip(b"\0") == name:
                f.seek(pos)
                return f.read(size)
    sys.exit(f"{path}: no {name.decode()} lump")


def main():
    if len(sys.argv) != 2:
        sys.exit(f"usage: {sys.argv[0]} file.wad")

    data = read_lump(sys.argv[1], b"ENDOOM")
    # clear, home, and show bytes below 32 as glyphs
    out = bytearray(b"\x1b[H\x1b[J\x1b[11m")

    for i in range(0, min(len(data), 4000) - 1, 2):
        ch, attr = data[i], data[i + 1]
        if ch in (0, 7, 8, 9, 10, 11, 12, 13, 27):
            ch = ord(" ")  # these would act as control codes
        fg = (90 if attr & 8 else 30) + ANSI[attr & 7]
        bg = 40 + ANSI[(attr >> 4) & 7]  # bit 7 is blink, ignored
        out += b"\x1b[%d;%dm%c" % (fg, bg, ch)

    out += b"\x1b[m"
    sys.stdout.buffer.write(out)


if __name__ == "__main__":
    main()
