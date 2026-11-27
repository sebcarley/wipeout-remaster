#!/usr/bin/env python3
"""The seven-circuit bench, runnable by hand with nothing else open.

REMASTER_REVIEW.md's bench was taken with the Claude desktop app holding 36% of
the GPU. This runs the same thing from a plain Terminal so it can be taken on a
quiet machine: every photoreal circuit at its default time of day and at night
(Altima: night and noon), fullscreen on the MSI at 1920x1080, Release, vsync on,
HDR on, real time, the autopilot flying, about 80 s from GO each - about 25
minutes in all. A GPU-usage recorder runs alongside, and a summary is written
at the end.

	python3 test/bench_all.py [out dir]

Results go to bench-<date-time>/ in the repo root (summary.txt, a frame log
and a game log per run, gpu.csv). Needs build-xcode/Debug/wipeout. Standard
library only.
"""
import sys, os, subprocess, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run, REPO

BIN = os.path.join(REPO, 'build-xcode/Debug/wipeout')
CIRCUITS = [(4, 'arridos', 1), (0, 'altima', 3), (3, 'korodera', 1), (2, 'terramax', 1),
            (1, 'karbonis', 1), (5, 'silverstream', 1), (6, 'firestar', 2)]


def main():
	out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(REPO, time.strftime('bench-%Y%m%d-%H%M'))
	out = os.path.abspath(out)
	os.makedirs(out, exist_ok=True)
	if not os.path.exists(BIN):
		sys.exit('No build at %s' % BIN)
	print('Bench into %s - about 25 minutes. Leave the machine alone.' % out, flush=True)
	gpu = subprocess.Popen([sys.executable, os.path.join(REPO, 'test/gpu_attribution.py'), 'record',
	                        os.path.join(out, 'gpu.csv'), '--every', '5', '--for', '1800'],
	                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
	runs = []
	try:
		for c, name, mood in CIRCUITS:
			for tag, sun in (('day', mood), ('night', 3)):
				if tag == 'night' and mood == 3:
					sun, tag = 1, 'noon'
				label = '%s-%s' % (name, tag)
				env = {
					'WIPEOUT_CIRCUIT': c, 'WIPEOUT_REMASTER': 1, 'WIPEOUT_HULL_FIX': 0,
					'WIPEOUT_KEYS': 'go+0.5:view', 'WIPEOUT_SUN': sun,
					'WIPEOUT_DISPLAY': 'MAG', 'WIPEOUT_EDR': 1, 'WIPEOUT_FULLSCREEN': 1,
					'WIPEOUT_WINDOW': '0', 'SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS': '0',
					'WIPEOUT_FRAME_LOG': os.path.join(out, label + '.csv'), 'WIPEOUT_TIMEOUT': 300,
					# The in-game FPS readout on screen, so the run can be watched
					# (the harness hides it by default to keep captures comparable;
					# it costs nothing a bench can see).
					'WIPEOUT_DRAW_STATS': 1,
					# As the author plays: SPATIAL reconstruction, the default since 12 Oct
					# (the harness pins NATIVE for captures).
					'WIPEOUT_RECON': 2,
					# GPU time by stage, every 10 s, into each run's log.
					'WIPEOUT_GPU_PASSES': 1,
				}
				run(out, label, env, [5, 75], 0, quit_after=80, binary=BIN)
				runs.append(label)
	finally:
		gpu.terminate()

	lines = []
	for label in runs:
		r = subprocess.run([sys.executable, os.path.join(REPO, 'test/soak.py'), os.path.join(out, label + '.csv'),
		                    '--race-only', '--refresh', '240'], capture_output=True, text=True).stdout
		size = ''
		for l in open(os.path.join(out, label + '.log')):
			if l.startswith('metal: scalers'):
				size = l.split('->')[1].split(',')[0].strip()
		first = r.splitlines()[0] if r else 'no frames'
		gpu_line = next((l.strip() for l in r.splitlines() if l.strip().startswith('GPU ms')), '')
		low = next((l.strip() for l in r.splitlines() if l.strip().startswith('1% low')), '')
		lines.append('%-20s %s | %s | %s | %s' % (label, first, gpu_line, low, size))
	report = subprocess.run([sys.executable, os.path.join(REPO, 'test/gpu_attribution.py'), 'report',
	                         os.path.join(out, 'gpu.csv'), '--top', '6'], capture_output=True, text=True).stdout
	text = '\n'.join(lines) + '\n\n' + '\n'.join(report.splitlines()[:9]) + '\n'
	open(os.path.join(out, 'summary.txt'), 'w').write(text)
	print('\n' + text)
	print('Done. Summary in %s' % os.path.join(out, 'summary.txt'))


if __name__ == '__main__':
	main()
