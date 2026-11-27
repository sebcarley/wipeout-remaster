#!/usr/bin/env python3
"""Who used the GPU during a soak - the "with attribution" in PHOTOREAL.md's
soak gate.

The GPU is shared. PHOTOREAL.md measured background clients holding 2-9
GPU-seconds per 10 s during its verification, enough to turn a 12.85 ms median
into 11% of frames over budget - so a slow frame means nothing until it is
known whether the game or somebody else spent the time. macOS keeps a running
total per GPU client (IOKit, AGXDeviceUserClient -> AppUsage ->
accumulatedGPUTime, nanoseconds); sampling it on an interval and differencing
gives each process's GPU time per interval.

    test/gpu_attribution.py record out.csv [--every 5] [--for 660]
    test/gpu_attribution.py report out.csv [--top 8] [--game wipeout]

Record while the soak runs; report prints each process's share and the
intervals in which anything other than the game took more than a few percent
of the GPU. Standard library only (it runs `ioreg`).
"""
import sys, subprocess, re, time, argparse, csv
from collections import defaultdict

CREATOR = re.compile(r'"IOUserClientCreator" = "pid (\d+), ([^"]*)"')
USAGE = re.compile(r'"accumulatedGPUTime"=(\d+)')


def sample():
	"""Total accumulated GPU nanoseconds per (pid, name), right now.

	Read ONE CLIENT AT A TIME: each "+-o AGXDeviceUserClient" block lists its
	AppUsage BEFORE its IOUserClientCreator, so a parser that credits usage to
	the last creator it saw hands every client's time to the one before it -
	which is exactly what the first version did, and it reported an icon
	service holding a quarter of the GPU during a soak."""
	out = subprocess.run(['ioreg', '-r', '-c', 'AGXDeviceUserClient', '-l'],
	                     capture_output=True, text=True).stdout
	totals = defaultdict(int)
	who, used = None, 0

	def flush():
		if who is not None:
			totals[who] += used

	for line in out.splitlines():
		if line.lstrip().startswith('+-o'):
			flush()
			who, used = None, 0
			continue
		m = CREATOR.search(line)
		if m:
			who = (int(m.group(1)), m.group(2))
		elif '"AppUsage"' in line:
			used += sum(int(v) for v in USAGE.findall(line))
	flush()
	return totals


def record(path, every, duration):
	start = time.time()
	prev = sample()
	with open(path, 'w', newline='') as f:
		w = csv.writer(f)
		w.writerow(['t', 'seconds', 'pid', 'name', 'gpu_ms'])
		while time.time() - start < duration:
			time.sleep(every)
			now = sample()
			t = time.time() - start
			for who, ns in now.items():
				d = ns - prev.get(who, ns)
				if d > 0:
					w.writerow([f'{t:.2f}', every, who[0], who[1], f'{d / 1e6:.2f}'])
			f.flush()
			prev = now


def report(path, top, game):
	per = defaultdict(float)
	by_t = defaultdict(lambda: defaultdict(float))
	span = defaultdict(float)
	with open(path) as f:
		for r in csv.DictReader(f):
			key = r['name']
			ms = float(r['gpu_ms'])
			per[key] += ms
			by_t[float(r['t'])][key] += ms
			span[float(r['t'])] = float(r['seconds'])
	if not per:
		sys.exit('no samples')
	total_s = sum(span.values())
	print(f'{len(by_t)} intervals over {total_s:.0f} s')
	print(f'  GPU time per process (seconds, and share of wall time):')
	for name, ms in sorted(per.items(), key=lambda kv: -kv[1])[:top]:
		print(f'    {name:28s} {ms / 1000:8.2f} s   {100 * ms / 1000 / total_s:6.2f}%')
	others = [(t, sum(v for k, v in d.items() if game not in k)) for t, d in sorted(by_t.items())]
	busy = [(t, ms) for t, ms in others if ms / 1000 / span[t] > 0.05]
	print(f'  intervals where everything but "{game}" took over 5% of the GPU: {len(busy)} of {len(others)}')
	for t, ms in busy[:20]:
		names = sorted(((k, v) for k, v in by_t[t].items() if game not in k), key=lambda kv: -kv[1])[:3]
		print(f'    t={t:7.1f}  {ms / 1000 / span[t] * 100:5.1f}%  ' + ', '.join(f'{k} {v:.0f} ms' for k, v in names))


def main():
	ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
	sub = ap.add_subparsers(dest='cmd', required=True)
	r = sub.add_parser('record')
	r.add_argument('out')
	r.add_argument('--every', type=float, default=5.0)
	r.add_argument('--for', dest='duration', type=float, default=660.0)
	p = sub.add_parser('report')
	p.add_argument('log')
	p.add_argument('--top', type=int, default=8)
	p.add_argument('--game', default='wipeout')
	a = ap.parse_args()
	if a.cmd == 'record':
		record(a.out, a.every, a.duration)
	else:
		report(a.log, a.top, a.game)


if __name__ == '__main__':
	main()
