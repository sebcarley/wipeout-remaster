#!/usr/bin/env python3
"""Percentiles of a soak's frame log (WIPEOUT_FRAME_LOG, Metal arm).

PHOTOREAL.md M3's gate: "quiet paced 10-minute soak with attribution, p99 <=
15.2 ms". The renderer writes one row a frame - seconds since the renderer
started, the wall-clock interval since the frame before, the frame's GPU time
from GPUStartTime/GPUEndTime, and whether it was a race frame (crossed the
scene/HUD seam) - and this reads it.

TWO NUMBERS, BECAUSE THEY ANSWER DIFFERENT QUESTIONS. GPU time is how much work
the frame was; PAGED at 60 Hz it overstates that work, because the GPU clocks
down when it is not saturated (PHOTOREAL.md: 7.95 ms unpaced against 13.2
paced for the same frame), and that is exactly the number the gate is about -
"does it hold 60 Hz". The interval is what a player sees: a frame that missed
its refresh shows as ~33 ms.

    test/soak.py frames.csv [--from S] [--to S] [--race-only] [--refresh HZ] [--per S]

--from/--to cut the window in the log's own seconds (the harness prints GO
relative to boot; the two clocks start within a few milliseconds of each
other). --refresh names the display's rate, and moves the line for "slower than 60
Hz" to half a refresh past 16.7 ms - on a 240 Hz panel the next step up is 20.8
ms, not 33. The interval is the CPU's, frame to frame: when the GPU is the
bottleneck it follows the GPU's time rather than snapping to the refreshes the
frames landed on, so it gives the rate and the stalls, not each frame's time
on screen.
--per breaks the window into stretches of that many seconds, which is how a
machine that slows as it warms - a fanless one above all - shows up. Standard
library only.
"""
import sys, csv, argparse


def pct(sorted_vals, p):
	if not sorted_vals:
		return float('nan')
	k = min(len(sorted_vals) - 1, max(0, int(round(p / 100.0 * (len(sorted_vals) - 1)))))
	return sorted_vals[k]


def main():
	ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
	ap.add_argument('log')
	ap.add_argument('--from', dest='t0', type=float, default=0.0)
	ap.add_argument('--to', dest='t1', type=float, default=float('inf'))
	ap.add_argument('--race-only', action='store_true', help='only frames that crossed the scene/HUD seam')
	ap.add_argument('--budget', type=float, default=15.2, help='the p99 gate in ms (default 15.2)')
	ap.add_argument('--worst', type=int, default=5, help='list the N slowest frames by GPU time')
	ap.add_argument('--refresh', type=float, default=0.0, help="the display's refresh rate in Hz, to count intervals in refreshes")
	ap.add_argument('--per', type=float, default=0.0, help='also report stretches of this many seconds')
	args = ap.parse_args()

	rows = []
	with open(args.log) as f:
		for r in csv.DictReader(f):
			t = float(r['t'])
			if t < args.t0 or t > args.t1:
				continue
			if args.race_only and r['race'] != '1':
				continue
			rows.append((t, float(r['interval_ms']), float(r['gpu_ms'])))
	if not rows:
		sys.exit('no frames in the window')

	gpu = sorted(g for _, _, g in rows if g >= 0)
	iv = sorted(i for _, i, _ in rows if i > 0)
	span = rows[-1][0] - rows[0][0]
	print(f'{len(rows)} frames over {span:.1f} s ({len(rows) / span:.1f} fps)')
	print(f'  GPU ms   p50 {pct(gpu, 50):.2f}  p90 {pct(gpu, 90):.2f}  p99 {pct(gpu, 99):.2f}'
	      f'  p99.9 {pct(gpu, 99.9):.2f}  max {gpu[-1]:.2f}')
	print(f'  interval p50 {pct(iv, 50):.2f}  p90 {pct(iv, 90):.2f}  p99 {pct(iv, 99):.2f}'
	      f'  p99.9 {pct(iv, 99.9):.2f}  max {iv[-1]:.2f}')
	# Slower than 60 Hz: on a 60 Hz panel a missed refresh is ~33 ms, so 25
	# splits them; on a faster one the next step up from 16.7 ms is one more
	# refresh, so the line sits half a refresh past it.
	slow = 1000.0 / 60.0 + 500.0 / args.refresh if args.refresh else 25.0
	over = sum(1 for i in iv if i > slow)
	print(f'  frames slower than 60 Hz (interval > {slow:.1f} ms): {over} ({100.0 * over / len(iv):.3f}%)')
	print(f'  1% low: {1000.0 / pct(iv, 99):.1f} fps (the p99 interval)')
	p99 = pct(gpu, 99)
	print(f'  GATE p99 GPU <= {args.budget} ms: {"PASS" if p99 <= args.budget else "FAIL"} ({p99:.2f})')
	if args.per:
		print(f'  by stretch of {args.per:g} s (start, frames, fps, GPU p50/p99, interval p99, 1% low fps, slower than 60 Hz):')
		t0 = rows[0][0]
		k = 0
		while t0 + k * args.per < rows[-1][0]:
			a, b = t0 + k * args.per, t0 + (k + 1) * args.per
			part = [r for r in rows if a <= r[0] < b]
			k += 1
			if len(part) < 2:
				continue
			g = sorted(x[2] for x in part if x[2] >= 0)
			v = sorted(x[1] for x in part if x[1] > 0)
			n_slow = sum(1 for x in v if x > slow)
			print(f'    {a:8.1f}  {len(part):6d}  {len(part) / (part[-1][0] - part[0][0]):6.1f}'
			      f'  {pct(g, 50):6.2f} {pct(g, 99):6.2f}  {pct(v, 99):6.2f}  {1000.0 / pct(v, 99):6.1f}'
			      f'  {100.0 * n_slow / len(v):6.2f}%')
	if args.worst:
		print(f'  slowest {args.worst} by GPU time (t, GPU ms, interval ms):')
		for t, i, g in sorted(rows, key=lambda r: -r[2])[:args.worst]:
			print(f'    {t:9.3f}  {g:7.2f}  {i:7.2f}')


if __name__ == '__main__':
	main()
