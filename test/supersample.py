#!/usr/bin/env python3
"""Box-downsample a supersampled capture into a reconstruction reference.

WHY THIS EXISTS. Gradient energy (pngcmp --sharpness) measures how much detail
an image carries, and the obvious reference - an ordinary native-resolution
frame - is the WRONG one, because it is aliased. Measured on Arridos: a native
1440p frame scores D = 1.40 against the supersampled truth, carrying forty per
cent MORE gradient than the scene actually contains, because every staircased
edge is extra gradient. Judged against that, any antialiasing looks like a loss
and every reconstruction scores far worse than it deserves.

PHOTOREAL.md quotes D against a "native 1440p 16-subframe reference" for exactly
this reason. This is that reference's cheaper cousin: capture with
WIPEOUT_RES=4 (SSAA 2X, so 2x on each axis) and average each 2x2 block back
down. Four samples a pixel rather than sixteen, from one frame rather than an
accumulation, which is enough to stop the yardstick being aliased.

    WIPEOUT_RES=4 ... WIPEOUT_TAG=ref ./wipeout
    test/supersample.py shots/ref-0500.png shots/reference.png
    test/pngcmp.py shots/candidate.png shots/reference.png --sharpness
"""
import sys, zlib, struct, os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngcmp import load


def write_rgba(path, w, h, buf):
	def chunk(kind, data):
		c = kind + data
		return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c))
	raw = bytearray()
	for y in range(h):
		raw.append(0)                       # filter type 0, no prediction
		raw += buf[y * w * 4:(y + 1) * w * 4]
	hdr = struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)
	with open(path, 'wb') as f:
		f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', hdr)
		        + chunk(b'IDAT', zlib.compress(bytes(raw))) + chunk(b'IEND', b''))


def downsample(src, dst, factor=2):
	w, h, ch, d = load(src)
	if w % factor or h % factor:
		raise SystemExit(f'{src}: {w}x{h} does not divide by {factor}')
	ow, oh = w // factor, h // factor
	out = bytearray(ow * oh * 4)
	area = factor * factor
	for y in range(oh):
		for x in range(ow):
			for c in range(3):
				s = 0
				for dy in range(factor):
					row = (factor * y + dy) * w
					for dx in range(factor):
						s += d[(row + factor * x + dx) * ch + c]
				out[(y * ow + x) * 4 + c] = s // area
			out[(y * ow + x) * 4 + 3] = 255
	write_rgba(dst, ow, oh, out)
	print(f'{src} {w}x{h} -> {dst} {ow}x{oh} ({area} samples per pixel)')


if __name__ == '__main__':
	if len(sys.argv) < 3:
		raise SystemExit(__doc__)
	downsample(sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 2)
