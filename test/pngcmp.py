#!/usr/bin/env python3
"""Compare two wipEout PNG captures, block by block.

The cross-backend parity comparator for the photorealism arc (PHOTOREAL.md M2:
"block-map parity against GL"). Committed to test/ rather than left in a
session scratchpad, for the reason QuakeM5's equivalent spells out: a parity
gate that dies with the session is not an instrument.

It is a port of that tree's tgacmp.py to the PNG that src/autopilot.c writes,
and it needs nothing installed - the standard library's zlib is the whole
decoder. Non-interlaced 8-bit RGB/RGBA only, which is all stb_image_write emits.

Reports two gate families:
  - the hard 2D gate  (max delta <= 2, >= 99.9% of pixels within 1), for menus,
    the HUD and anything else drawn in screen space, where two backends drawing
    the same quad through the same atlas have no excuse to differ at all
  - the 3D world gate (mean <= 0.3, p99.9 <= 4, < 0.5% of pixels > 8), which
    allows for two rasterisers disagreeing about which side of a pixel centre
    an edge falls on, and nothing more

plus a 16x16 BLOCK MAP, because a whole-frame number cannot tell a vertical
flip from a wrong colour and the two want opposite fixes.

READ THIS BEFORE BELIEVING A RESULT. Two captures of the SAME binary are not
byte-identical (CLAUDE.md): the simulation is pinned but the number of frames
rendered before GO still depends on wall-clock speed, so time-driven animation
- props, particles, the exhaust plume - is at a slightly different phase. Always
capture a same-binary control as well and read the across-change difference
against that floor. A difference inside the floor has shown nothing.

Exit status: 0 if the gate named by --gate passes, 1 otherwise.
"""
import sys, zlib, struct, argparse


def load(path):
	"""Return (width, height, channels, bytes) for a PNG. RGB or RGBA, 8-bit."""
	d = open(path, 'rb').read()
	if d[:8] != b'\x89PNG\r\n\x1a\n':
		raise ValueError(f'{path}: not a PNG')

	pos = 8
	idat = []
	width = height = depth = colour = None
	while pos < len(d):
		(length,) = struct.unpack('>I', d[pos:pos + 4])
		kind = d[pos + 4:pos + 8]
		body = d[pos + 8:pos + 8 + length]
		pos += 12 + length          # length + type + data + crc

		if kind == b'IHDR':
			width, height, depth, colour, _comp, _filt, interlace = struct.unpack('>IIBBBBB', body)
			if depth != 8:
				raise ValueError(f'{path}: {depth}-bit, only 8 is supported')
			if colour not in (2, 6):
				raise ValueError(f'{path}: colour type {colour}, only 2 (RGB) and 6 (RGBA)')
			if interlace:
				raise ValueError(f'{path}: interlaced')
		elif kind == b'IDAT':
			idat.append(body)
		elif kind == b'IEND':
			break

	channels = 3 if colour == 2 else 4
	raw = zlib.decompress(b''.join(idat))
	stride = width * channels

	# Undo the per-scanline filters. bytearray throughout: this runs over a
	# 2560x1440 frame and a list of ints is about twenty times slower.
	out = bytearray(height * stride)
	prev = bytearray(stride)
	src = 0
	for y in range(height):
		ft = raw[src]; src += 1
		line = bytearray(raw[src:src + stride]); src += stride
		if ft == 1:
			for i in range(channels, stride):
				line[i] = (line[i] + line[i - channels]) & 0xff
		elif ft == 2:
			for i in range(stride):
				line[i] = (line[i] + prev[i]) & 0xff
		elif ft == 3:
			for i in range(stride):
				left = line[i - channels] if i >= channels else 0
				line[i] = (line[i] + ((left + prev[i]) >> 1)) & 0xff
		elif ft == 4:
			for i in range(stride):
				a = line[i - channels] if i >= channels else 0
				b = prev[i]
				c = prev[i - channels] if i >= channels else 0
				p = a + b - c
				pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
				pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
				line[i] = (line[i] + pr) & 0xff
		elif ft != 0:
			raise ValueError(f'{path}: unknown filter {ft} on row {y}')
		out[y * stride:(y + 1) * stride] = line
		prev = line

	return width, height, channels, out


def compare(a_path, b_path, gate, blocks, worst_n=0, rect=None):
	aw, ah, ac, a = load(a_path)
	bw, bh, bc, b = load(b_path)
	if (aw, ah) != (bw, bh):
		print(f'FAIL: {aw}x{ah} against {bw}x{bh} - different sizes')
		return False

	# --rect narrows the comparison to one region, which is how the 2D gate is
	# reached at all: the menus cannot be compared frame for frame, because the
	# harness presses Return on the WALL CLOCK while the menus advance on game
	# time (CLAUDE.md), so a faster backend is simply on a different page. The
	# race HUD is drawn in the same screen space by the same code and IS pinned,
	# so a rectangle over it answers the same question.
	x0, y0, x1, y1 = rect if rect else (0, 0, aw, ah)
	x0 = max(0, x0); y0 = max(0, y0); x1 = min(aw, x1); y1 = min(ah, y1)
	rw, rh = x1 - x0, y1 - y0
	if rw <= 0 or rh <= 0:
		print('FAIL: the rectangle is empty')
		return False

	# Alpha is ignored: the captures are opaque frames and a backend is free to
	# leave whatever it likes in a channel nothing presents.
	n = 0
	total = 0
	hist = [0] * 256
	bx = by = blocks
	block_max = [[0] * bx for _ in range(by)]

	for y in range(y0, y1):
		ro = y * aw * ac
		gy = (y - y0) * by // rh
		row_max = block_max[gy]
		for x in range(x0, x1):
			i = ro + x * ac
			d = max(abs(a[i] - b[i]), abs(a[i + 1] - b[i + 1]), abs(a[i + 2] - b[i + 2]))
			hist[d] += 1
			total += d
			n += 1
			gx = (x - x0) * bx // rw
			if d > row_max[gx]:
				row_max[gx] = d

	mean = total / n
	worst_delta = max(i for i, c in enumerate(hist) if c)
	within1 = sum(hist[:2]) / n
	over8 = sum(hist[9:]) / n

	# p99.9 by walking the histogram.
	target = n * 0.999
	run = 0
	p999 = 0
	for i, c in enumerate(hist):
		run += c
		if run >= target:
			p999 = i
			break

	where = f'{aw}x{ah}' if not rect else f'{rw}x{rh} at ({x0},{y0})'
	print(f'{where}   mean {mean:.4f}   max {worst_delta}   p99.9 {p999}')
	print(f'  within 1: {within1 * 100:.4f}%    over 8: {over8 * 100:.4f}%')

	print(f'  block map, max delta per {bx}x{by} cell '
	      f'(. = 0, 1-9 = that value, + = 10-31, # = 32 or more):')
	for gy in range(by):
		row = ''
		for gx in range(bx):
			m = block_max[gy][gx]
			row += '.' if m == 0 else (str(m) if m < 10 else ('+' if m < 32 else '#'))
		print(f'    {row}')

	# WHERE, not just how much. A difference at a geometry EDGE is two
	# rasterisers disagreeing about which side of a pixel centre the edge falls
	# on, and is nothing to fix; the same number in the INTERIOR of a texture is
	# a sampling or filtering difference, and is. A whole-frame statistic cannot
	# tell them apart, and neither can a block map.
	if worst_n:
		found = []
		for y in range(y0, y1):
			ro = y * aw * ac
			for x in range(x0, x1):
				i = ro + x * ac
				d = max(abs(a[i] - b[i]), abs(a[i + 1] - b[i + 1]), abs(a[i + 2] - b[i + 2]))
				if d > p999:
					found.append((d, x, y,
						(a[i], a[i + 1], a[i + 2]), (b[i], b[i + 1], b[i + 2])))
		found.sort(reverse=True)
		print(f'  {len(found)} pixels above p99.9; the worst {min(worst_n, len(found))}:')
		for d, x, y, pa, pb in found[:worst_n]:
			print(f'    ({x:5d},{y:5d}) delta {d:3d}   a {pa[0]:3d},{pa[1]:3d},{pa[2]:3d}'
			      f'   b {pb[0]:3d},{pb[1]:3d},{pb[2]:3d}')

	if gate == '2d':
		ok = worst_delta <= 2 and within1 >= 0.999
		print(f'  2D gate (max <= 2, within 1 >= 99.9%): {"PASS" if ok else "FAIL"}')
	elif gate == '3d':
		ok = mean <= 0.3 and p999 <= 4 and over8 < 0.005
		print(f'  3D gate (mean <= 0.3, p99.9 <= 4, over 8 < 0.5%): {"PASS" if ok else "FAIL"}')
	else:
		ok = True
		print('  no gate asked for - numbers only')
	return ok


def gradient_energy(path, rect=None):
	"""Mean squared luma gradient over a region: how much detail an image holds.

	The sharpness half of the instrument. A reconstruction's quality cannot be
	read from a difference statistic, because a blurred frame and a sharp one
	can differ from the reference by the same mean - the blurred one is simply
	wrong in a smoother way. PHOTOREAL.md quotes D, the ratio of this against a
	native reference, and every reconstruction number in that plan is in those
	terms.

	Luma, not per channel: this is about structure, not colour. Forward
	differences, which is what a Sobel would reduce to here without the extra
	smoothing that would flatter a blurred image.

	THE REFERENCE MUST BE SUPERSAMPLED, NOT NATIVE. An ordinary native frame is
	aliased, and a staircased edge is extra gradient - measured on Arridos, a
	native 1440p frame scores D = 1.40 against the supersampled truth. Judged
	against that yardstick every antialiasing pass looks like a loss. Build the
	reference with test/supersample.py.
	"""
	w, h, ch, d = load(path)
	x0, y0, x1, y1 = rect if rect else (0, 0, w, h)
	x0 = max(0, x0); y0 = max(0, y0); x1 = min(w, x1 - 1); y1 = min(h, y1 - 1)
	total = 0.0
	n = 0
	for y in range(y0, y1):
		ro = y * w * ch
		no = (y + 1) * w * ch
		for x in range(x0, x1):
			i = ro + x * ch
			# Rec. 601 luma, integer weights to keep this loop cheap
			l  = (d[i] * 299 + d[i + 1] * 587 + d[i + 2] * 114)
			r  = (d[i + ch] * 299 + d[i + ch + 1] * 587 + d[i + ch + 2] * 114)
			j  = no + x * ch
			b  = (d[j] * 299 + d[j + 1] * 587 + d[j + 2] * 114)
			gx = (r - l) / 1000.0
			gy = (b - l) / 1000.0
			total += gx * gx + gy * gy
			n += 1
	return (total / n) if n else 0.0


if __name__ == '__main__':
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument('a')
	ap.add_argument('b')
	ap.add_argument('--gate', choices=['2d', '3d', 'none'], default='none')
	ap.add_argument('--sharpness', action='store_true',
		help='report gradient energy for both, and D = test/reference (b is the reference)')
	ap.add_argument('--blocks', type=int, default=16)
	ap.add_argument('--rect', default=None,
		help='compare only x0,y0,x1,y1 - the way to gate the HUD without the world')
	ap.add_argument('--worst', type=int, default=0,
		help='list the N worst pixels by position, with both arms\' colours')
	args = ap.parse_args()
	rect = tuple(int(v) for v in args.rect.split(',')) if args.rect else None
	if args.sharpness:
		ea = gradient_energy(args.a, rect)
		eb = gradient_energy(args.b, rect)
		where = 'whole frame' if not rect else f'{rect}'
		print(f'gradient energy over {where}:')
		print(f'  a (test)      {ea:.5f}   {args.a}')
		print(f'  b (reference) {eb:.5f}   {args.b}')
		print(f'  D = {ea / eb:.4f}' if eb else '  D undefined (the reference has no gradient)')
		sys.exit(0)
	sys.exit(0 if compare(args.a, args.b, args.gate, args.blocks, args.worst, rect) else 1)
