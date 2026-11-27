#!/usr/bin/env python3
"""A game frame against its converged reference, in blocks.

WIPEOUT_REFERENCE_SPP=n writes <tag>-<t>-ref.png beside each <tag>-<t>.png: the
same frame with the sun's visibility and the ambient path-traced, the rest the
game's own shading. Capture both with WIPEOUT_LIGHT_DEBUG=4 (the lighting term,
no albedo), a pinned WIPEOUT_EV100 and WIPEOUT_TONEMAP=0, and the difference
between the two PNGs is the transport error and nothing else (CLAUDE.md).

refcmp.py <prefix> [--block 80] [--band y0,y1] [--floor 4]
	Per frame: the mean over blocks of |game/reference - 1| on linear luma, its
	p90, and the mean signed ratio (above 1 the game is too bright). Blocks whose
	reference is darker than --floor (8-bit, linear-encoded back) are skipped -
	the ratio of two near-blacks is noise. --map out.png writes the worst
	frame's blocks, red too bright and blue too dark.

Standard library only.
"""
import sys, os, glob, re, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngcmp import load

LUT = [((v / 255.0) / 12.92) if v / 255.0 <= 0.04045 else (((v / 255.0) + 0.055) / 1.055) ** 2.4 for v in range(256)]


def block_means(path, block, band):
	w, h, c, px = load(path)
	y0, y1 = band if band else (0, h)
	bw, bh = w // block, (y1 - y0) // block
	sums = [0.0] * (bw * bh)
	for y in range(y0, y0 + bh * block):
		by = (y - y0) // block
		base = y * w * c
		for x in range(bw * block):
			i = base + x * c
			sums[by * bw + x // block] += 0.2126 * LUT[px[i]] + 0.7152 * LUT[px[i + 1]] + 0.0722 * LUT[px[i + 2]]
	n = block * block
	return bw, bh, [s / n for s in sums]


def main():
	ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
	ap.add_argument('prefix')
	ap.add_argument('--block', type=int, default=80)
	ap.add_argument('--band', default=None)
	ap.add_argument('--floor', type=float, default=4.0)
	a = ap.parse_args()
	band = tuple(int(v) for v in a.band.split(',')) if a.band else None
	floor = LUT[int(a.floor)]
	pairs = []
	for p in sorted(glob.glob(a.prefix + '-*-ref.png')):
		m = re.match(re.escape(a.prefix) + r'-(\d{4})-ref\.png$', p)
		if m and os.path.exists(a.prefix + '-%s.png' % m.group(1)):
			pairs.append((int(m.group(1)), a.prefix + '-%s.png' % m.group(1), p))
	print('%7s %7s %7s %7s %6s' % ('t', 'mean|r-1|', 'p90', 'signed', 'blocks'))
	tot = []
	for t, game, ref in pairs:
		bw, bh, g = block_means(game, a.block, band)
		_, _, r = block_means(ref, a.block, band)
		ratios = [gi / ri for gi, ri in zip(g, r) if ri > floor]
		if not ratios:
			continue
		err = sorted(abs(x - 1.0) for x in ratios)
		mean = sum(err) / len(err)
		tot.append(mean)
		print('%7.2f %8.1f%% %6.1f%% %7.3f %6d' % (t / 100.0, mean * 100, err[int(0.9 * (len(err) - 1))] * 100,
			sum(ratios) / len(ratios), len(ratios)))
	if tot:
		print('mean over %d frames: %.1f%%' % (len(tot), sum(tot) / len(tot) * 100))


if __name__ == '__main__':
	main()
