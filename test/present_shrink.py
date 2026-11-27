#!/usr/bin/env python3
"""Shrink supersampled captures to the window, as the game's present pass does.

A capture is the BACKBUFFER, so under SCREEN RESOLUTION's SSAA 1.5X or 2X it is
1.5 or 2 times the window - and what the player sees is that picture shrunk by
the present pass: ONE bilinear tap per window pixel at its centre, from a
clamped, unmipped sampler. To score an SSAA run against a flicker reference
(test/flicker.py wants the test at the window's size), shrink it the same way
first; a better filter than the game's would flatter it. At 2X the tap falls
exactly between four texels, so it is their mean.

	test/present_shrink.py shots/t-ssaa shots/t-ssaa-shrunk 1.5
	test/flicker.py shots/t-ssaa-shrunk shots/r --band 130,610

Writes <out prefix>-<name>.png for every <in prefix>-<name>.png. Standard
library only, and slow - a few seconds a frame.
"""
import sys, os, glob, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngcmp import load
from sheet import write_png


def taps(n_out, n_in, factor):
	t = []
	for x in range(n_out):
		u = min(max((x + 0.5) * factor - 0.5, 0.0), n_in - 1.0)
		x0 = int(u)
		f = u - x0
		t.append((x0, min(x0 + 1, n_in - 1), 1.0 - f, f))
	return t


def shrink(path, factor):
	w, h, c, px = load(path)
	W, H = int(round(w / factor)), int(round(h / factor))
	tx, ty = taps(W, w, factor), taps(H, h, factor)
	out = bytearray(W * H * 3)
	row = w * c
	o = 0
	for (y0, y1, wy0, wy1) in ty:
		r0, r1 = y0 * row, y1 * row
		for (x0, x1, wx0, wx1) in tx:
			a, b = r0 + x0 * c, r0 + x1 * c
			d, e = r1 + x0 * c, r1 + x1 * c
			for k in range(3):
				v = (px[a + k] * wx0 + px[b + k] * wx1) * wy0 + (px[d + k] * wx0 + px[e + k] * wx1) * wy1
				out[o] = int(v + 0.5)
				o += 1
	return W, H, bytes(out)


def main():
	if len(sys.argv) != 4:
		print(__doc__)
		sys.exit(1)
	src, dst, factor = sys.argv[1], sys.argv[2], float(sys.argv[3])
	n = 0
	for p in sorted(glob.glob(src + '-*.png')):
		m = re.match(re.escape(src) + r'-(\d{4})\.png$', p)
		if not m:
			continue
		W, H, rgb = shrink(p, factor)
		write_png('%s-%s.png' % (dst, m.group(1)), W, H, rgb)
		n += 1
	print('%d frames shrunk by %g to %s-*.png' % (n, factor, dst))


if __name__ == '__main__':
	main()
