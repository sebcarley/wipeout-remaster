#!/usr/bin/env python3
"""Walk the front end's menus and shoot every page (MENU_POLISH.md, step 0).

	python3 test/menushots.py <out dir> [--style 0|1|both] [--release] [--scale N] [--ui-scale N]

One harness run a style: scripted presses on the game clock, a shot after each
page comes up, then contact sheets (<out>/<tag>-sheet-N.png, six pages each).
--style 0 is the 1995 menus, 1 the modern ones, both (the default) runs the
two so a change is judged against what it replaces. The screen is whichever
test/screen.txt names, as for every harness run.

The walk: the front page, every settings page of that style, the quit
confirm, race type, the ship page on each game's tab, and the three pages
after it (pilot or setup, setup or circuit, circuit or a
race loading - which depends on the ship the save last chose).

Standard library only.
"""
import sys, os, argparse, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run, REPO

STEP = 0.4   # game seconds between presses: a page is up well inside it

# (presses, name of the page then showing). The two styles have different
# pages (MODERN regroups the settings), so a walk each.
# From the ship page the tabs and what follows depend on the ship the save
# last chose: with a WipEout ship there is a pilot page before the setup.
TAIL = [
	(['select'], 'ship-a'),
	(['right'], 'ship-b'),
	(['select'], 'next-1'),
	(['select'], 'next-2'),
]
TAIL_MODERN = TAIL + [(['select'], 'next-3')]

WALK_CLASSIC = [
	(['select'], 'title'),                    # the first press only skips the intro
	(['select'], 'front'),
	(['down', 'select'], 'options'),
	(['down', 'select'], 'video'),
	(['down', 'down', 'down', 'down'], 'video-row5'),
	(['back', 'down', 'select'], 'graphics'),
	(['up', 'select'], 'cinematic'),          # the last row, round the top
	(['back', 'back', 'down', 'select'], 'gameplay'),
	(['up', 'select'], 'assists'),
	(['back', 'back', 'down', 'select'], 'audio'),
	(['down'], 'audio-row2'),
	(['back', 'back', 'down', 'down', 'down', 'select'], 'confirm'),
	(['select', 'up', 'up', 'up', 'up', 'select'], 'racetype'),
] + TAIL

WALK_MODERN = [
	(['select'], 'title'),
	(['select'], 'front'),
	(['down', 'down', 'down', 'down', 'select'], 'options'),   # RACE, FUN, REPLAYS, BEST TIMES, OPTIONS, QUIT
	(['select'], 'display'),
	(['down', 'down', 'down', 'down', 'down', 'select'], 'hdr'),
	(['down', 'down'], 'hdr-black'),
	(['back', 'back', 'down', 'select'], 'picture'),
	(['up', 'select'], 'advanced'),           # the last row, round the top
	(['up'], 'advanced-end'),
	(['back', 'up', 'select'], 'vector'),
	(['back', 'back', 'down', 'select'], 'race'),
	(['up'], 'race-end'),                     # scrolled to the foot
	(['up', 'up', 'up', 'up'], 'race-camera'),  # a row that cannot act, when not CINEMATIC
	(['back', 'down', 'select'], 'controls'),
	(['down', 'down', 'down', 'down', 'down', 'down', 'down', 'down', 'down', 'down', 'down'], 'controls-bank'),
	(['back', 'down', 'select'], 'audio'),
	(['up', 'select'], 'nowplaying'),         # the last row, round the top
	(['back', 'back', 'back', 'up', 'select'], 'besttimes'),
	(['back', 'down', 'down', 'select'], 'confirm'),
	(['select', 'up', 'up', 'up', 'up', 'up', 'select'], 'racetype'),
] + TAIL_MODERN + [
	# The circuit page's preview: over the circuit, then along it, for each game
	# (where the walk above ended on that page).
	(['wait3'], 'track-over'),
	(['wait7'], 'track-fly'),
	(['down', 'right', 'wait3'], 'track-b-over'),
	(['wait6'], 'track-b-fly'),
	(['right', 'wait3'], 'track-c-over'),
	(['wait6'], 'track-c-fly'),
]


def walk(style):
	keys, shots, t = [], [], 1.0
	for presses, name in (WALK_MODERN if style else WALK_CLASSIC):
		for k in presses:
			if k.startswith('wait'):          # nothing pressed for that long
				t += float(k[4:])
				continue
			keys.append('%.2f:%s' % (t, k))
			t += STEP
		shots.append((t - STEP * 0.25, name))
	return ','.join(keys), shots, t + 0.5


def clashes(log, names):
	"""Print the clash lines of a run's log under the page each belongs to."""
	if not os.path.exists(log):
		return
	page, pending = 0, []
	for line in open(log, errors='replace'):
		if line.startswith('autopilot: shot'):
			pending = []
		elif line.startswith('clash:'):
			pending.append(line.strip())
			if ' found among ' in line:
				name = names[page] if page < len(names) else '?'
				if not line.startswith('clash: 0 found'):
					print('  %s' % name)
					for l in pending[:-1]:
						print('    ' + l[7:])
				page += 1


SCREEN_WORD = None   # --laptop: the laptop whatever test/screen.txt says


def shoot(out, style, binary, scale, cols, ui_scale=None):
	tag = ('modern' if style else 'classic') + ('-ui%d' % ui_scale if ui_scale is not None else '')
	keys, shots, end = walk(style)
	extra = {'WIPEOUT_UI_SCALE': ui_scale} if ui_scale is not None else {}
	ok = run(out, tag, {**extra,
		'WIPEOUT_ENTERS': 0, 'WIPEOUT_KEYS': keys, 'WIPEOUT_SHOTS_FROM_BOOT': 1,
		'WIPEOUT_GAME_MENU': 1, 'WIPEOUT_XL_TRACK': 0, 'WIPEOUT_WO3_TRACK': 0,
		'WIPEOUT_MENU_STYLE': style, 'WIPEOUT_TIMEOUT': 120, 'WIPEOUT_TEXT_CLASH': 1,
	}, [t for t, _ in shots], 1 / 60.0, quit_after=end, binary=binary, screen_word=SCREEN_WORD)
	# What the game's own text clash check found at each shot (ui.c).
	clashes(os.path.join(out, tag + '.log'), [n for _, n in shots])
	# The harness names a shot by its time; name it by its page.
	named = []
	for t, name in shots:
		src = os.path.join(out, '%s-%04d.png' % (tag, int(max(t - 0.001, 0.0005) * 100.0)))
		dst = os.path.join(out, '%s-%s.png' % (tag, name))
		if os.path.exists(src):
			os.replace(src, dst)
			named.append(dst)
	per = cols * 3
	for n in range(0, len(named), per):
		sheet = os.path.join(out, '%s-sheet-%d.png' % (tag, n // per + 1))
		subprocess.run([sys.executable, os.path.join(REPO, 'test', 'sheet.py'), 'sheet', sheet]
			+ named[n:n + per] + ['--cols', str(cols), '--scale', str(scale)], check=False)
		print('  ' + sheet)
	return ok


if __name__ == '__main__':
	ap = argparse.ArgumentParser()
	ap.add_argument('out')
	ap.add_argument('--style', default='both')
	ap.add_argument('--laptop', action='store_true', help='the laptop screen whatever test/screen.txt says')
	ap.add_argument('--release', action='store_true')
	ap.add_argument('--scale', type=int, default=2, help='each page shrunk by this in the sheets')
	ap.add_argument('--cols', type=int, default=2)
	ap.add_argument('--ui-scale', type=int, default=None, help='force UI SCALE (1-4; 0 auto)')
	a = ap.parse_args()
	if a.laptop:
		SCREEN_WORD = 'laptop'
	binary = os.path.join(REPO, 'build-xcode', 'Debug' if a.release else 'Debug', 'wipeout')
	styles = [0, 1] if a.style == 'both' else [int(a.style)]
	good = True
	for s in styles:
		good = shoot(os.path.abspath(a.out), s, binary, a.scale, a.cols, a.ui_scale) and good
	sys.exit(0 if good else 1)
