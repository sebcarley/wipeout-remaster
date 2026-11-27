#!/usr/bin/env python3
"""The cost of a feature, A/B'd INSIDE one run (WIPEOUT_AB_FRAMES=n).

Two runs of the same binary drifted by 0.9 ms between rounds of one batch on
4 Oct 2026 - more than the hex tiling being costed - so interleaving whole
runs could not resolve it. With WIPEOUT_AB_FRAMES=n the renderer switches the
feature off for n frames and on for n, alternately, and the frame log's 'ab'
column says which (1 = off). Both halves share one thermal state and one
machine load.

    test/abcost.py frames.csv [frames2.csv ...] [--skip 4] [--col interval]

--col interval scores the wall-clock interval between frames instead of the
GPU span of each frame's command buffer. Read that one for frame rate: on 16
Oct the span read 13.6-14.5 ms against intervals of 11.5-12.3, because a
frame's first pass starts while the frame before is still shading, so the
spans overlap (the "scene pass opened" stage is that overlap, not work), and an
A/B of the open pass's clears read +11 ms on the span and 0.1 ms on the
interval. --col cpu scores the CPU's own work on each frame (the update and
the encoding, no waits).

Race frames only. The first --skip frames after each switch are dropped,
because up to three frames are in flight when the CPU flips the switch. Each
ON block is paired with the OFF block before it, so the spread of the paired
deltas says how far to trust the mean. Standard library only.
"""
import sys, csv, argparse, statistics as st


def blocks(path, skip, col='gpu_ms'):
	"""Runs of consecutive race frames with one 'ab' value: (ab, [gpu_ms])."""
	out = []
	cur, vals, since = None, [], 0
	with open(path) as f:
		for r in csv.DictReader(f):
			if r.get('race') != '1' or 'ab' not in r:
				continue
			ab, g = int(r['ab']), float(r[col])
			if ab != cur:
				if vals:
					out.append((cur, vals))
				cur, vals, since = ab, [], 0
			since += 1
			if since > skip and g > 0:
				vals.append(g)
	if vals:
		out.append((cur, vals))
	return out


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('logs', nargs='+')
	ap.add_argument('--skip', type=int, default=4)
	ap.add_argument('--col', choices=('gpu', 'interval', 'cpu'), default='gpu')
	args = ap.parse_args()
	for path in args.logs:
		bl = blocks(path, args.skip, {'gpu': 'gpu_ms', 'interval': 'interval_ms', 'cpu': 'cpu_ms'}[args.col])
		off = [g for ab, v in bl if ab == 1 for g in v]
		on = [g for ab, v in bl if ab == 0 for g in v]
		pairs = []
		for i in range(1, len(bl)):
			if bl[i][0] == 0 and bl[i - 1][0] == 1 and bl[i][1] and bl[i - 1][1]:
				pairs.append(st.mean(bl[i][1]) - st.mean(bl[i - 1][1]))
		if not off or not on:
			print(f'{path}: no A/B frames (was WIPEOUT_AB_FRAMES set?)')
			continue
		print(f'{path}: off {st.mean(off):.3f} ms (median {st.median(off):.3f}, {len(off)} frames)  '
			f'on {st.mean(on):.3f} ms (median {st.median(on):.3f}, {len(on)} frames)')
		if pairs:
			ps = sorted(pairs)
			print(f'  delta {st.mean(on) - st.mean(off):+.3f} ms; {len(pairs)} paired blocks: '
				f'median {st.median(ps):+.3f}, p10 {ps[len(ps) // 10]:+.3f}, p90 {ps[(9 * len(ps)) // 10]:+.3f}')


if __name__ == '__main__':
	main()
