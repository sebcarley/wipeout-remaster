#!/usr/bin/env python3
"""LURCH: how much a frame's LARGE-SCALE brightness changes from one frame to
the next - a pool of light swinging about, not a pixel crawling (that is
flicker.py's job). Each frame is cut into blocks (64 px by default), each
block's mean luma taken from every 4th pixel, and consecutive frames compared
block by block: the mean absolute change in levels, and the share of blocks
that moved more than 4 levels. Runs of consecutive shots (frame numbers one
apart) are scored separately and pooled.

Written for the headlamps (ARRIDOS_POLISH 8b.1, the author: "very flickery in play,
as we are turning and pitching"). Score the same recipe with the feature off
as the baseline - the camera's own motion moves blocks too.

	python3 test/lurch.py shots/tag [--block 64] [--band y0,y1] [--step 4]

Standard library only.
"""
import argparse, glob, os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngcmp import load


def frames(prefix):
	out = []
	for p in glob.glob(prefix + '-*.png'):
		m = re.match(re.escape(prefix) + r'-(\d{4})\.png$', p)
		if m:
			out.append((int(m.group(1)), p))
	return sorted(out)


def blocks(path, block, step, band):
	w, h, ch, px = load(path)
	y0, y1 = band if band else (0, h)
	bw, bh = w // block, (y1 - y0) // block
	sums = [0.0] * (bw * bh)
	counts = [0] * (bw * bh)
	stride = w * ch
	for y in range(y0, y0 + bh * block, step):
		row = y * stride
		by = (y - y0) // block
		for x in range(0, bw * block, step):
			i = row + x * ch
			l = 0.2126 * px[i] + 0.7152 * px[i + 1] + 0.0722 * px[i + 2]
			k = by * bw + x // block
			sums[k] += l
			counts[k] += 1
	return [s / max(c, 1) for s, c in zip(sums, counts)]


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('prefix')
	ap.add_argument('--block', type=int, default=64)
	ap.add_argument('--step', type=int, default=4)
	ap.add_argument('--band')
	a = ap.parse_args()
	band = tuple(int(v) for v in a.band.split(',')) if a.band else None
	fs = frames(a.prefix)
	runs, cur = [], []
	for n, p in fs:
		if cur and n - cur[-1][0] > 2:
			runs.append(cur)
			cur = []
		cur.append((n, p))
	if cur:
		runs.append(cur)
	pooled_d, pooled_big, pooled_n = 0.0, 0, 0
	for r in runs:
		prev = None
		d_sum, big, n = 0.0, 0, 0
		for _, p in r:
			b = blocks(p, a.block, a.step, band)
			if prev:
				for u, v in zip(prev, b):
					d = abs(u - v)
					d_sum += d
					big += d > 4.0
					n += 1
			prev = b
		print('%s from %d: mean change %.2f levels, blocks over 4: %.1f%%' % (
			os.path.basename(a.prefix), r[0][0], d_sum / max(n, 1), 100.0 * big / max(n, 1)))
		pooled_d += d_sum
		pooled_big += big
		pooled_n += n
	print('%s pooled: mean change %.2f levels, blocks over 4: %.1f%%' % (
		os.path.basename(a.prefix), pooled_d / max(pooled_n, 1), 100.0 * pooled_big / max(pooled_n, 1)))


if __name__ == '__main__':
	main()
