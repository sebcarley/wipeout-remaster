#!/usr/bin/env python3
"""WipEout 3's HUD art, from an emulator's texture dump.

The disc keeps no loose HUD art: the race HUD's typeface (tDR's F500, named in
the interface overlay's credits) and its icons are uploaded to video memory by
the executable from data no file on the disc holds in a form we can read. What
can be read is the texture dump an emulator writes while a race runs -
DuckStation's Enable Texture Dumping lands every upload in
~/Library/Application Support/DuckStation/textures/<game>/dumps/ as PNGs named
by content hash, so the names are stable from one dump to the next.

    python3 test/wo3hud.py "<the dumps folder>"

picks the HUD pieces out by hash and writes them as 16-bit TIMs into
./wipeout3/hud/ (git-ignored, beside the disc data), which the game's own TIM
loader reads on both renderers. A pure black texel is written as 0, which the
loader draws transparent - the font sheet's ground is black.

Standard library only.
"""
import os
import struct
import sys
import zlib

# (hash prefix of the dump's file name, output name, what it is)
PIECES = [
    ("062B2B30E1275E5D-9A9DD2F8B4113585", "font.tim",
     "the race HUD's font: a-u on the first row, v-z 0-9 : . / + - % on the second, 252x37"),
    # The weapon icons, as the dump holds them in the team's colour (magenta
    # for the ship the author raced; a second palette of some in orange). Written
    # WHITE, so the HUD tints them with the tab's colour and they all match.
    ("B59207B584648984", "icon_rocket.tim", "three arrows"),
    ("141289E0041BD0AD", "icon_missile.tim", "one arrow with a tail"),
    ("418630D427896BC6", "icon_mine.tim", "a row of dots"),
    ("7F41513CC4B75859", "icon_autopilot.tim", "a curved arrow"),
    ("CF4E9FDE3491AE79", "icon_revcon.tim", "two arrows, opposed"),
    ("9445BE234D03CFF4", "icon_turbo.tim", "an arrow into a wedge"),
    ("4A4F9571788DEDB2", "icon_shield.tim", "two arrows into a box"),
    ("1D19E288CF60F937", "icon_epak.tim", "plus and minus"),
]
WHITE = {"font.tim"}   # written as it is; everything else bleached to white


def read_png(path):
    d = open(path, "rb").read()
    pos = 8
    idat = b""
    plte = trns = None
    w = h = bd = ct = 0
    while pos < len(d):
        n = struct.unpack(">I", d[pos:pos + 4])[0]
        t = d[pos + 4:pos + 8]
        c = d[pos + 8:pos + 8 + n]
        if t == b"IHDR":
            w, h, bd, ct = struct.unpack(">IIBB", c[:10])
        elif t == b"IDAT":
            idat += c
        elif t == b"PLTE":
            plte = c
        elif t == b"tRNS":
            trns = c
        pos += 12 + n
    if bd != 8:
        sys.exit("%s: %d-bit PNG, only 8-bit is read" % (path, bd))
    raw = zlib.decompress(idat)
    bpp = {6: 4, 2: 3, 0: 1, 4: 2, 3: 1}[ct]
    stride = w * bpp
    out = []
    prev = bytearray(stride)
    i = 0
    for _ in range(h):
        f = raw[i]
        i += 1
        line = bytearray(raw[i:i + stride])
        i += stride
        if f:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                b = prev[x]
                c = prev[x - bpp] if x >= bpp else 0
                if f == 1:
                    line[x] = (line[x] + a) & 255
                elif f == 2:
                    line[x] = (line[x] + b) & 255
                elif f == 3:
                    line[x] = (line[x] + ((a + b) >> 1)) & 255
                elif f == 4:
                    p = a + b - c
                    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                    pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                    line[x] = (line[x] + pr) & 255
        out.append(bytes(line))
        prev = line
    pixels = []
    for line in out:
        row = []
        for x in range(w):
            if ct == 6:
                row.append(tuple(line[x * 4:x * 4 + 4]))
            elif ct == 2:
                row.append(tuple(line[x * 3:x * 3 + 3]) + (255,))
            elif ct == 0:
                row.append((line[x],) * 3 + (255,))
            elif ct == 4:
                row.append((line[x * 2],) * 3 + (line[x * 2 + 1],))
            else:
                k = line[x]
                a = trns[k] if trns and k < len(trns) else 255
                row.append(tuple(plte[k * 3:k * 3 + 3]) + (a,))
        pixels.append(row)
    return w, h, pixels


def write_tim(path, w, h, pixels, bleach=False):
    """A 16-bit true-colour TIM (type 2): a transparent or pure black texel is
    0, which image.c draws transparent; any other colour is opaque, or white
    when bleached (an icon the HUD tints)."""
    data = bytearray()
    for row in pixels:
        for r, g, b, a in row:
            if a < 128 or (r | g | b) < 8:
                c = 0
            elif bleach:
                c = 0x7fff
            else:
                c = max(1, (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10))
            data += struct.pack("<H", c)
    with open(path, "wb") as f:
        f.write(struct.pack("<II", 0x10, 0x02))
        f.write(struct.pack("<IHHHH", 12 + len(data), 0, 0, w, h))
        f.write(data)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    dumps = sys.argv[1]
    # An optional second argument: the wipeout3 folder to write into.
    out = os.path.join(sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "wipeout3"), "hud")
    os.makedirs(out, exist_ok=True)
    files = os.listdir(dumps)
    for prefix, name, what in PIECES:
        hits = [f for f in files if prefix in f]
        if not hits:
            print("MISSING %s (%s): no dump file carries %s" % (name, what, prefix))
            continue
        w, h, pixels = read_png(os.path.join(dumps, hits[0]))
        write_tim(os.path.join(out, name), w, h, pixels, bleach=name not in WHITE)
        print("%s <- %s (%dx%d): %s" % (name, hits[0], w, h, what))


if __name__ == "__main__":
    main()
