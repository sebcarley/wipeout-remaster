#!/usr/bin/env python3
"""Contact sheets of harness captures, for putting options side by side.

sheet <out.png> <img> ... [--cols N] [--scale S]
	A grid, each capture box-filtered down by S ('-' leaves a cell blank).
crop <out.png> <x0,y0,x1,y1> <img> ... [--zoom Z]
	The same rectangle from each capture, side by side, nearest-upscaled by Z.

Standard library only.
"""
import sys, os, zlib, struct, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngcmp import load


def write_png(path, w, h, rgb):
	raw = bytearray()
	for y in range(h):
		raw.append(0)
		raw += rgb[y * w * 3:(y + 1) * w * 3]

	def chunk(t, d):
		return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
	with open(path, 'wb') as f:
		f.write(b'\x89PNG\r\n\x1a\n')
		f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)))
		f.write(chunk(b'IDAT', zlib.compress(bytes(raw), 6)))
		f.write(chunk(b'IEND', b''))


def shrink(path, s):
	w, h, c, px = load(path)
	W, H = w // s, h // s
	out = bytearray(W * H * 3)
	n = s * s
	for y in range(H):
		for x in range(W):
			r = g = b = 0
			for dy in range(s):
				base = ((y * s + dy) * w + x * s) * c
				for dx in range(s):
					i = base + dx * c
					r += px[i]; g += px[i + 1]; b += px[i + 2]
			o = (y * W + x) * 3
			out[o] = r // n; out[o + 1] = g // n; out[o + 2] = b // n
	return W, H, out


def place(tiles, cols, gap):
	tw = max(t[0] for t in tiles if t)
	th = max(t[1] for t in tiles if t)
	rows = (len(tiles) + cols - 1) // cols
	W = cols * tw + (cols - 1) * gap
	H = rows * th + (rows - 1) * gap
	canvas = bytearray(b'\x30' * (W * H * 3))
	for k, t in enumerate(tiles):
		if not t:
			continue
		ox, oy = (k % cols) * (tw + gap), (k // cols) * (th + gap)
		w, h, px = t
		for y in range(h):
			o = ((oy + y) * W + ox) * 3
			canvas[o:o + w * 3] = px[y * w * 3:(y + 1) * w * 3]
	return W, H, canvas


def cropped(path, x0, y0, x1, y1, z):
	w, h, c, px = load(path)
	W, H = (x1 - x0) * z, (y1 - y0) * z
	out = bytearray(W * H * 3)
	for y in range(H):
		sy = y0 + y // z
		for x in range(W):
			i = (sy * w + x0 + x // z) * c
			o = (y * W + x) * 3
			out[o:o + 3] = px[i:i + 3]
	return W, H, out


if __name__ == '__main__':
	ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
	sub = ap.add_subparsers(dest='cmd', required=True)
	s = sub.add_parser('sheet')
	s.add_argument('out'); s.add_argument('images', nargs='+')
	s.add_argument('--cols', type=int, default=2); s.add_argument('--scale', type=int, default=2)
	c = sub.add_parser('crop')
	c.add_argument('out'); c.add_argument('rect'); c.add_argument('images', nargs='+')
	c.add_argument('--zoom', type=int, default=1)
	a = ap.parse_args()
	if a.cmd == 'sheet':
		W, H, rgb = place([None if p == '-' else shrink(p, a.scale) for p in a.images], a.cols, 4)
	else:
		x0, y0, x1, y1 = (int(v) for v in a.rect.split(','))
		W, H, rgb = place([cropped(p, x0, y0, x1, y1, a.zoom) for p in a.images], len(a.images), 4)
	write_png(a.out, W, H, rgb)
