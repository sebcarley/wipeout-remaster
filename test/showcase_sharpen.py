#!/usr/bin/env python3
"""THE SHARPEN REEL: DYNAMIC SHARPEN (CINEMATIC_FPS_2.md E) for the author's eye.

The author, 19 Nov: "do a showreel ... for cinematic 720p and 1080p and I'll judge
it. If you can label the screen or the terminal window with which effect is in
play I'll feedback based on that."

Thirteen CINEMATIC races of 70 s at RACE PACE on the MSI, seven at 1920x1080
and six at 1280x720, the chase view held, no frame cap. Each says at the top
of the screen what it is showing and how many lines the scene is being drawn
with RIGHT NOW, and this window prints the same before each one:

	SHARPEN OFF            today's game: the scene at RACE PACE's own lines
	SHARPEN ON TARGET n    DYNAMIC RESOLUTION at n fps with DYNAMIC SHARPEN:
	                       the lines climb while frames are quicker than n,
	                       and fall back when they are not

Watch the SCENE ... LINES figure: when it changes, did you see the picture
change? After each segment this window prints how often it stepped and the
lines it ran between.

	python3 test/showcase_sharpen.py              the reel, on the MSI
	python3 test/showcase_sharpen.py --list       the running order
	python3 test/showcase_sharpen.py --from 5     start at segment 5
	python3 test/showcase_sharpen.py --only 5     one segment
	python3 test/showcase_sharpen.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-sharpen-<date>/.
NOT DRY-RUN (the author: "no dry runs").
"""
import sys, os, re, time, argparse, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run
from timedemo import BIN, PHOTOREAL
from showcase import REPO, MORNING, NOON, EVENING, NIGHT, fires

LIVE = 70.0
ALTIMA, KARBONIS, TERRAMAX, KORODERA, ARRIDOS, SILVERSTREAM, FIRESTAR = range(7)
SUNS = {MORNING: 'morning', NOON: 'noon', EVENING: 'evening', NIGHT: 'night'}
P1080, P720 = 1, 2   # WIPEOUT_OUTPUT_RES

# name, circuit, sun, output, target fps (0: sharpen off)
SEGMENTS = [
	('Karbonis V',   KARBONIS,     MORNING, P1080, 0),
	('Karbonis V',   KARBONIS,     MORNING, P1080, 90),
	('Karbonis V',   KARBONIS,     MORNING, P1080, 60),
	('Altima VII',   ALTIMA,       NIGHT,   P1080, 0),
	('Altima VII',   ALTIMA,       NIGHT,   P1080, 60),
	('Korodera',     KORODERA,     NOON,    P1080, 90),
	('Arridos IV',   ARRIDOS,      NOON,    P1080, 90),
	('Karbonis V',   KARBONIS,     MORNING, P720,  0),
	('Karbonis V',   KARBONIS,     MORNING, P720,  120),
	('Karbonis V',   KARBONIS,     MORNING, P720,  90),
	('Altima VII',   ALTIMA,       NIGHT,   P720,  90),
	('Silverstream', SILVERSTREAM, NIGHT,   P720,  90),
	('Terramax',     TERRAMAX,     EVENING, P720,  120),
]


def label(seg):
	name, c, sun, res, target = seg
	size = '1080P' if res == P1080 else '720P'
	return '%s  SHARPEN %s' % (size, ('ON  TARGET %d FPS' % target) if target else 'OFF')


def describe(i, seg):
	return '%2d  %-13s %-8s %s' % (i + 1, seg[0], SUNS[seg[2]], label(seg))


def steps_of(log):
	# The controller's own lines: how often it switched, and between what.
	try:
		text = open(log, 'rb').read().decode('utf-8', 'replace')
	except OSError:
		return 'no log'
	sizes = re.findall(r'dynamic resolution step \d+: (\d+)x(\d+)', text)
	first = re.findall(r'metal: scalers (\d+)x(\d+) -> (\d+)x(\d+)', text)
	out = ('output %sx%s' % (first[-1][2], first[-1][3])) if first else ''
	if not sizes:
		return out + (', scene %s lines throughout' % first[-1][1] if first else '')
	lines = [int(h) for w, h in sizes]
	return '%s, %d steps, scene between %d and %d lines, ended at %d' % (out, len(lines), min(lines), max(lines), lines[-1])


def main():
	ap = argparse.ArgumentParser(description='The sharpen reel.')
	ap.add_argument('--list', action='store_true')
	ap.add_argument('--from', dest='start', type=int, default=1)
	ap.add_argument('--only', type=int, default=None)
	ap.add_argument('--mute', action='store_true')
	a = ap.parse_args()
	plan = [(i, s) for i, s in enumerate(SEGMENTS) if (a.only is None and i + 1 >= a.start) or a.only == i + 1]
	print('THE SHARPEN REEL - %d segments, about %.0f minutes, CINEMATIC at RACE PACE, on the MSI.'
	      % (len(plan), len(plan) * (LIVE + 22.0) / 60.0))
	for i, s in plan:
		print('    ' + describe(i, s))
	if a.list:
		return
	if not os.path.exists(BIN):
		sys.exit('\nNo build at %s - build it in Xcode first (Cmd+B).' % BIN)
	out = os.path.join(REPO, time.strftime('showcase-sharpen-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	print('\nLogs in %s. Ctrl+C here stops the reel.\n' % out, flush=True)
	for n, (i, seg) in enumerate(plan):
		name, c, sun, res, target = seg
		tag = '%02d-%s-%s-%s' % (i + 1, name.lower().split()[0], '1080' if res == P1080 else '720', target or 'off')
		print('[%d/%d] %s' % (n + 1, len(plan), describe(i, seg).strip()), flush=True)
		env = dict(PHOTOREAL)
		env.update({
			'WIPEOUT_REMASTER': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1, 'WIPEOUT_SUN': sun,
			'WIPEOUT_OUTPUT_RES': res, 'WIPEOUT_FRAME_CAP': 0,
			'WIPEOUT_DYNAMIC_RES': target, 'WIPEOUT_DYNAMIC_UP': 1 if target else 0,
			'WIPEOUT_CAPTION': label(seg),
			'WIPEOUT_CIRCUIT': c, 'WIPEOUT_XL_TRACK': 0, 'WIPEOUT_WO3_TRACK': 0,
			'WIPEOUT_CLASS': 1, 'WIPEOUT_PILOT': 0, 'WIPEOUT_SEED': 31,
			'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1,
			'WIPEOUT_AUTOPILOT_PRO': 3, 'WIPEOUT_PILOT_CHASE': 0.3,
			'WIPEOUT_HOLD_RANK': 4, 'WIPEOUT_MAYHEM': 0, 'WIPEOUT_AI_DIFFICULTY': 1,
			'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_EXTRA_WEAPONS': 1,
			'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_BILLBOARD_CAM': 1,
			'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_MUTE': 1 if a.mute else 0,
			'WIPEOUT_HUD_AUTOPILOT': 0, 'WIPEOUT_TIMEOUT': 900,
			'WIPEOUT_NO_VSYNC': 0, 'SDL_MAC_BACKGROUND_APP': '0',
			# The chase view, held: the picture's sharpness is the subject.
			'WIPEOUT_KEYS': 'go+2:view',
			'WIPEOUT_FIRE_AT': fires(0, LIVE, first=15.0, every=15.0),
		})
		try:
			run(out, tag, env, [], 0.0, quit_after=LIVE, binary=BIN, screen_word='msi')
		except KeyboardInterrupt:
			subprocess.run(['pkill', '-x', 'wipeout'])
			print('\nStopped at segment %d. Resume with: python3 test/showcase_sharpen.py --from %d' % (i + 1, i + 1))
			return
		print('    ' + steps_of(os.path.join(out, tag + '.log')), flush=True)
	print('\nThe end.')


if __name__ == '__main__':
	main()
