#!/usr/bin/env python3
"""Text clashes in the action (the HUDs, pause and results), found by the game.

	python3 test/clashcheck.py <out dir> [--release] [--only NAME] [--results]

Each run is one race with WIPEOUT_TEXT_CLASH=1: the game notes every string it
draws and, at each shot, prints the pairs whose boxes overlap and any that
leave the screen (ui.c). This prints those lines per run and shot; the PNGs
are beside the logs for looking at. The menus have the same check in
test/menushots.py. --results adds the end-of-race pages (a whole race, slow).

Text over a picture or a bar is not text over text: look at the shots too.

Standard library only.
"""
import sys, os, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run, REPO

# Everything that writes on the HUD at once: three weapons banked, a lock, the
# place markers, split times, the slipstream bar, the PRO autopilot's banner.
BUSY = {
	'WIPEOUT_TEXT_CLASH': 1, 'WIPEOUT_REMASTER': 2, 'WIPEOUT_WEAPON_BANK': 1, 'WIPEOUT_PLACE_MARKERS': 1,
	'WIPEOUT_SPLIT_TIMES': 1, 'WIPEOUT_SLIPSTREAM': 1, 'WIPEOUT_AUTOPILOT_PRO': 1, 'WIPEOUT_HOLD_RANK': 4,
	'WIPEOUT_EXTRA_WEAPONS': 1, 'WIPEOUT_FIRE_AT': '3:-2,3.2:-3,3.4:-11', 'WIPEOUT_DRAW_STATS': 1,
	'WIPEOUT_KEYS': 'go+9.0:wnext,go+14.0:back,go+15.0:down,go+15.2:down,go+15.4:down,go+15.6:select',
}
SHOTS = [1.0, 5.0, 9.1, 12.0, 14.6, 16.2]
NAMES = ['GO', 'bank held', 'bank shifting', 'racing', 'paused', 'music']

RUNS = [
	('wo1', {}),
	('wo1-4x', {'WIPEOUT_UI_SCALE': 4}),
	('wo1-classicmenu', {'WIPEOUT_MENU_STYLE': 0}),
	('2097', {'WIPEOUT_XL_TRACK': 1}),
	('2097-4x', {'WIPEOUT_XL_TRACK': 1, 'WIPEOUT_UI_SCALE': 4}),
	('wo3', {'WIPEOUT_WO3_TRACK': 1}),
	('wo3-4x', {'WIPEOUT_WO3_TRACK': 1, 'WIPEOUT_UI_SCALE': 4}),
	('wo1-vector', {'WIPEOUT_VECTOR': 1}),
	('2097-vector', {'WIPEOUT_XL_TRACK': 1, 'WIPEOUT_VECTOR': 1}),
	('wo3-vector', {'WIPEOUT_WO3_TRACK': 1, 'WIPEOUT_VECTOR': 1}),
	('timetrial', {'WIPEOUT_RACE_TYPE': 2, 'WIPEOUT_GHOST': 1}),
	('zone', {'WIPEOUT_RACE_TYPE': 3}),
	('zone-wo3', {'WIPEOUT_RACE_TYPE': 3, 'WIPEOUT_WO3_TRACK': 1}),
]


def report(log, names):
	shot, pending, total = 0, [], 0
	for line in open(log, errors='replace'):
		if line.startswith('clash:'):
			pending.append(line.strip()[7:])
			if ' found among ' in line:
				if not line.startswith('clash: 0 found'):
					print('  %s' % (names[shot] if shot < len(names) else '?'))
					for l in pending[:-1]:
						print('    ' + l)
						total += 1
				pending = []
				shot += 1
	return total


if __name__ == '__main__':
	ap = argparse.ArgumentParser()
	ap.add_argument('out')
	ap.add_argument('--release', action='store_true')
	ap.add_argument('--only')
	ap.add_argument('--results', action='store_true')
	a = ap.parse_args()
	out = os.path.abspath(a.out)
	binary = os.path.join(REPO, 'build-xcode', 'Debug' if a.release else 'Debug', 'wipeout')
	total = 0
	for name, extra in RUNS:
		if a.only and a.only != name:
			continue
		env = dict(BUSY, WIPEOUT_MENU_STYLE=1)
		env.update(extra)
		run(out, name, env, SHOTS, 1 / 60.0, quit_after=17.0, binary=binary)
		total += report(os.path.join(out, name + '.log'), NAMES)
	if a.results:
		# A championship race to the line (FINISH at GO+210 s on Arridos Venom
		# under PRO autopilot at this tick), then each page after it.
		for style in (1, 0):
			name = 'results-modern' if style else 'results-classic'
			run(out, name, {'WIPEOUT_TEXT_CLASH': 1, 'WIPEOUT_MENU_STYLE': style, 'WIPEOUT_REMASTER': 0,
				'WIPEOUT_AUTOPILOT_PRO': 1, 'WIPEOUT_TIMEOUT': 300,
				'WIPEOUT_KEYS': 'go+213:select,go+216:select,go+219:select'},
				[212.0, 215.0, 218.0, 221.0], 0.05, quit_after=222, binary=binary)
			total += report(os.path.join(out, name + '.log'), ['race stats', 'race points', 'championship table', 'hall of fame'])
	print('%d clash(es)' % total)
	sys.exit(0 if total == 0 else 1)
