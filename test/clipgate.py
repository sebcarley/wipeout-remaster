#!/usr/bin/env python3
"""The clipping gate, and luminance statistics over harness captures.

PHOTOREAL.md's gate: "<= 0.5% of non-emitter pixels clipped over a lap".

clip <test prefix> <mask prefix> [--lamps <prefix>] [--grid N]
	A pixel CLIPS when its brightest channel is 255 in the test frame. The mask
	is a WIPEOUT_LIGHT_DEBUG=6 WIPEOUT_LAMPS=0 capture of the same tick: every
	lit surface draws black there, so a clipped pixel that is black in the mask
	is a lit surface and one that is not is sky, HUD or unlit. With --lamps (a
	LIGHT_DEBUG=6 capture with the lamps ON) a lit-surface clip that lights up
	there is a lamp, which the gate excludes. --grid N keeps only frames whose
	name is a multiple of N hundredths (less one: the harness fires a shot a
	millisecond early), so extra shots in a run do not weight the lap mean.

lum <prefix> [--band y0,y1] [--only lo-hi]
	Rec. 709 luma percentiles per frame, and the share at >= 250 and <= 5.

pool <prefix> <label:lo-hi> ... [--band y0,y1]
	The same, pooled over the frames named lo..hi - a tunnel, say - per label.

Standard library only.
"""
import sys, os, glob, re, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pngcmp import load


def frames(prefix):
	out = {}
	for p in glob.glob(prefix + '-*.png'):
		m = re.match(re.escape(prefix) + r'-(\d{4})\.png$', p)
		if m:
			out[int(m.group(1))] = p
	return out


def clipped_pixels(px, c):
	"""Indices of pixels with a colour channel at 255 (alpha ignored)."""
	hits = set()
	i = px.find(b'\xff')
	while i >= 0:
		if c == 3 or (i % 4) != 3:
			hits.add(i // c)
		i = px.find(b'\xff', i + 1)
	return hits


def is_black(px, c, p, thr=3):
	i = p * c
	return px[i] <= thr and px[i + 1] <= thr and px[i + 2] <= thr


def cmd_clip(a):
	T, M = frames(a.test), frames(a.mask)
	L = frames(a.lamps) if a.lamps else {}
	names = sorted(set(T) & set(M))
	if a.grid:
		names = [n for n in names if (n + 1) % a.grid == 0]
	rows = []
	for n in names:
		w, h, c, tp = load(T[n])
		_, _, cm, mp = load(M[n])
		N = w * h
		hits = clipped_pixels(tp, c)
		surf = [p for p in hits if is_black(mp, cm, p)]
		lamp = 0
		if n in L:
			_, _, cl, lp = load(L[n])
			keep = [p for p in surf if is_black(lp, cl, p)]
			lamp = len(surf) - len(keep)
			surf = keep
		rows.append((n, len(hits) / N * 100, len(surf) / N * 100, lamp / N * 100))
	print('%7s %9s %10s %8s' % ('t', 'frame%', 'surface%', 'lamp%'))
	for r in rows:
		print('%7.2f %9.4f %10.4f %8.4f' % (r[0] / 100.0, r[1], r[2], r[3]))
	if rows:
		k = len(rows)
		worst = max(rows, key=lambda r: r[2])
		print('mean    %9.4f %10.4f %8.4f   over %d frames' % (
			sum(r[1] for r in rows) / k, sum(r[2] for r in rows) / k, sum(r[3] for r in rows) / k, k))
		print('worst surface frame t=%.2f: %.4f%%' % (worst[0] / 100.0, worst[2]))


def luma_hist(path, band):
	w, h, c, px = load(path)
	y0, y1 = band if band else (0, h)
	hist = [0] * 256
	for y in range(y0, y1):
		base = y * w * c
		for x in range(w):
			i = base + x * c
			hist[(54 * px[i] + 183 * px[i + 1] + 19 * px[i + 2]) >> 8] += 1
	return hist


def pct(hist, q):
	target = q * sum(hist)
	acc = 0
	for v, k in enumerate(hist):
		acc += k
		if acc >= target:
			return v
	return 255


def band_of(a):
	return tuple(int(v) for v in a.band.split(',')) if a.band else None


def cmd_lum(a):
	F = frames(a.prefix)
	if a.only:
		lo, hi = (int(v) for v in a.only.split('-'))
		F = {k: v for k, v in F.items() if lo <= k <= hi}
	print('%7s %4s %4s %4s %4s %7s %7s' % ('t', 'p10', 'p50', 'p90', 'p99', '>=250%', '<=5%'))
	for n in sorted(F):
		hi = luma_hist(F[n], band_of(a))
		tot = sum(hi)
		print('%7.2f %4d %4d %4d %4d %7.3f %7.3f' % (n / 100.0, pct(hi, .10), pct(hi, .50), pct(hi, .90), pct(hi, .99),
			sum(hi[250:]) / tot * 100, sum(hi[:6]) / tot * 100))


def cmd_pool(a):
	F = frames(a.prefix)
	for spec in a.ranges:
		label, rng = spec.split(':')
		lo, hi = (int(v) for v in rng.split('-'))
		H = [0] * 256
		n = 0
		for k in sorted(F):
			if lo <= k <= hi:
				H = [x + y for x, y in zip(H, luma_hist(F[k], band_of(a)))]
				n += 1
		tot = sum(H) or 1
		print('%-28s n=%2d  p10 %3d  p50 %3d  p75 %3d  p90 %3d  p99 %3d  p99.9 %3d  >=200 %6.3f%%  <=5 %5.1f%%' % (
			os.path.basename(a.prefix) + ' ' + label, n, pct(H, .10), pct(H, .50), pct(H, .75), pct(H, .90),
			pct(H, .99), pct(H, .999), sum(H[200:]) / tot * 100, sum(H[:6]) / tot * 100), flush=True)


if __name__ == '__main__':
	ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
	sub = ap.add_subparsers(dest='cmd', required=True)
	c = sub.add_parser('clip')
	c.add_argument('test'); c.add_argument('mask'); c.add_argument('--lamps'); c.add_argument('--grid', type=int)
	l = sub.add_parser('lum')
	l.add_argument('prefix'); l.add_argument('--band'); l.add_argument('--only')
	p = sub.add_parser('pool')
	p.add_argument('prefix'); p.add_argument('ranges', nargs='+'); p.add_argument('--band')
	a = ap.parse_args()
	{'clip': cmd_clip, 'lum': cmd_lum, 'pool': cmd_pool}[a.cmd](a)
