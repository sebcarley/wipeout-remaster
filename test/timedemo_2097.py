#!/usr/bin/env python3
"""THE 2097 TIMEDEMO: the eight WipEout 2097 circuits raced in full under
CINEMATIC, VENOM, at RENDER SCALE BALANCED.

The author, 25 Oct: "please prepare a timedemo for the 2097 tracks. Venom only,
balanced only." In 2097's race order (GAMEPLAY > 2097 TRACK):

	Talon's Reach, Sagarmatha, Valparaiso, Phenitia Park,
	Gare d'Europa, Odessa Keys, Vostok Island, Spilskinanke

Each race as test/timedemo_race.py races one - a fair field round you, held in
fourth by PRO AUTOPILOT, MEDIUM AI with STANDARD AI WEAPONS and EXTRA WEAPONS,
the billboard cam and the place markers on, chase / low chase / cockpit every
15 s, a fixed sixtieth of race a frame, vsync off, Metal SPATIAL FXAA HDR,
NIGHT LIGHTS BOTH, the screen from test/screen.txt - with three differences:

- EACH CIRCUIT IN ITS OWN LIGHT: the time of day its content pack defaults to
  (XL_REMASTER.md) - Talon's Reach, Gare d'Europa, Odessa Keys and Vostok
  Island at night, Phenitia Park and Spilskinanke at evening, Sagarmatha and
  Valparaiso in the morning - and NO CLOCK STEPS by default (--steps N adds
  five-hour steps, never on Talon's Reach, which is indoors and has one
  light).
- 2097'S RULES apply - energy, the pits, 2097's weapons - but YOUR ship cannot
  be eliminated (WIPEOUT_XL_IMMORTAL), or a race could end at the third rocket
  and measure nothing. The rivals can be.
- RENDER SCALE BALANCED (5/8 of the output) whatever your save says.

	python3 test/timedemo_2097.py [--mute] [--no-markers] [--only CIRCUIT] [--steps N] [--quit-at S]

--only takes a circuit's name without spaces or apostrophes (talons,
sagarmatha, valparaiso, phenitia, gare, odessa, vostok, spilskinanke). The
summary - fps, the 1% low, weapons fired, the finish and the wall time of
each race - is printed at the end and written, with every race's log and
frame log, to timedemo-2097-<date>/. Needs build-xcode/Debug/wipeout and
The author's 2097 data in ./wipeout2097/ (test/extract2097.py). Standard library
only.
"""
import sys, os, re, time, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run, screen
from timedemo import BIN, TEAMS, PILOTS, PHOTOREAL, view_keys
from timedemo_race import race_scrub, STEP_HOURS, HOLD_RANK

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# (WIPEOUT_XL_TRACK, name, short name, WIPEOUT_SUN: 0 morning, 2 evening,
# 3 night - each pack's default_mood in content.c)
CIRCUITS = [
	(1, "Talon's Reach", 'talons', 3),
	(2, 'Sagarmatha', 'sagarmatha', 0),
	(3, 'Valparaiso', 'valparaiso', 0),
	(4, 'Phenitia Park', 'phenitia', 2),
	(5, "Gare d'Europa", 'gare', 3),
	(6, 'Odessa Keys', 'odessa', 3),
	(7, 'Vostok Island', 'vostok', 3),
	(8, 'Spilskinanke', 'spilskinanke', 2),
]
MOODS = ['morning', 'noon', 'evening', 'night']
# A three-lap VENOM race is not yet measured on these circuits: a generous
# guess, used only for the camera schedule, the clock steps and the estimate.
# The race ends at the finish whatever this says.
RACE_S = 170.0
BALANCED = 0   # save.render_scale: 0 BALANCED, 1 QUALITY, 2 PERFORMANCE, 3 ARCADE


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('--mute', action='store_true')
	ap.add_argument('--only', default=None, help='one circuit by short name')
	ap.add_argument('--no-markers', action='store_true', help='no PLACE MARKERS over the rivals')
	ap.add_argument('--steps', type=int, default=0, help='clock steps of five hours (default 0)')
	ap.add_argument('--quit-at', type=float, default=None, help='end every race this many seconds after GO (a dry run)')
	a = ap.parse_args()
	if not os.path.exists(BIN):
		sys.exit('No build at %s' % BIN)
	if not os.path.isdir(os.path.join(REPO, 'wipeout2097')):
		sys.exit('No 2097 data in ./wipeout2097 - run test/extract2097.py first')
	plan = [c for c in CIRCUITS if not a.only or c[2] == a.only.lower()]
	if not plan:
		sys.exit('Nothing to race: check --only')
	out = os.path.join(REPO, time.strftime('timedemo-2097-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	minutes = len(plan) * RACE_S * 1.3 / 60.0
	print('2097 TIMEDEMO - %d races, VENOM, CINEMATIC at BALANCED, three laps each, held in %dth, on the %s - about %.0f minutes. Leave it running.'
	      % (len(plan), HOLD_RANK, 'MSI fullscreen' if screen() == 'msi' else 'laptop screen', minutes), flush=True)
	t_all = time.time()
	rows = []
	for i, (xl, name, short, sun) in enumerate(plan):
		tag = '%02d-%s-venom' % (i + 1, short)
		# A team a race, turning one place a race through the four; the team's
		# two pilots take turns every second time round.
		pilot = (i % 4) * 2 + (i // 4) % 2
		steps = 0 if xl == 1 else a.steps
		scrub, steps, every = race_scrub(RACE_S, steps)
		what = MOODS[sun] + ((', %d steps of %.0f h every %.1f s' % (steps, STEP_HOURS, every)) if steps else '')
		print('\n[%d/%d] %s - VENOM - %s (%s), %s'
		      % (i + 1, len(plan), name.upper(), TEAMS[pilot // 2], PILOTS[pilot], what), flush=True)
		env = dict(PHOTOREAL)
		env.update({
			'WIPEOUT_REMASTER': 2, 'WIPEOUT_SUN': sun, 'WIPEOUT_RENDER_SCALE': BALANCED,
			'WIPEOUT_XL_TRACK': xl, 'WIPEOUT_XL_IMMORTAL': 1,
			'WIPEOUT_CIRCUIT': 0, 'WIPEOUT_CLASS': 0, 'WIPEOUT_PILOT': pilot,
			'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 1,
			'WIPEOUT_HOLD_RANK': HOLD_RANK,
			'WIPEOUT_MAYHEM': 0, 'WIPEOUT_AI_DIFFICULTY': 1, 'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_EXTRA_WEAPONS': 1,
			'WIPEOUT_QUIT_AT_FINISH': 1, 'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_WEAPON_DEBUG': 1,
			'WIPEOUT_BILLBOARD_CAM': 1,
			'WIPEOUT_PLACE_MARKERS': 0 if a.no_markers else 1,
			'WIPEOUT_KEYS': view_keys(RACE_S), 'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_NO_VSYNC': 1,
			'WIPEOUT_MUTE': 1 if a.mute else 0,
			'WIPEOUT_DISPLAY': 'MAG', 'WIPEOUT_FULLSCREEN': 1, 'WIPEOUT_WINDOW': '0',
			'SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS': '0', 'SDL_MAC_BACKGROUND_APP': '0',
			'WIPEOUT_FRAME_LOG': os.path.join(out, tag + '.csv'), 'WIPEOUT_TIMEOUT': 1500,
		})
		if scrub:
			env['WIPEOUT_TOD_SCRUB'] = scrub
		t0 = time.time()
		run(out, tag, env, [], 1.0 / 60.0, quit_after=a.quit_at or 900, binary=BIN)
		wall = time.time() - t0
		log = open(os.path.join(out, tag + '.log'), errors='replace').read()
		fps, low, finish, bakes = '-', '-', None, []
		for l in log.splitlines():
			if l.startswith('autopilot: PERF'):
				kv = dict(x.split('=') for x in l.split()[2:] if '=' in x)
				fps = kv.get('mean_fps', '-')
				lo = kv.get('low1%', '').rstrip('ms')
				low = '%.0f' % (1000.0 / float(lo)) if lo else '-'
			if l.startswith('autopilot: FINISH at GO+'):
				finish = float(l.split('GO+')[1].rstrip('s'))
			if l.startswith('gi: baked') and 'swapped in' in l:
				m = re.search(r'over (\d+) frames \(([\d.]+) ms', l)
				if m:
					bakes.append('%s frames (%.1f s)' % (m.group(1), float(m.group(2)) / 1000.0))
		shots = log.count(' fired type ')
		out_of_race = log.count(' ELIMINATED')
		drawn = [l.split('scalers ')[1].split(',')[0] for l in log.splitlines() if l.startswith('metal: scalers ')]
		if drawn:
			print('    drawn at %s' % drawn[-1], flush=True)
		if bakes:
			print('    rebakes: %s' % '; '.join(bakes), flush=True)
		rows.append((name, TEAMS[pilot // 2], MOODS[sun], fps, low, wall, shots, out_of_race, finish))
		print('    %s fps, 1%% low %s fps, %d weapons fired, %d rivals eliminated, finished at GO+%s, %.0f s%s'
		      % (fps, low, shots, out_of_race, '%.0f s' % finish if finish else '-', wall,
		         '' if finish else '  (did not finish)'), flush=True)
	lines = ['%-14s %-11s %-8s %6s fps  1%% low %5s fps  %4d weapons  %d out  race %9s  %5.0f s wall'
	         % (n, t, m, f, lo, sh, el, '%.0f s' % fin if fin else 'no finish', w)
	         for n, t, m, f, lo, w, sh, el, fin in rows]
	lines.append('\n%d races in %.1f minutes' % (len(rows), (time.time() - t_all) / 60.0))
	text = '\n'.join(lines) + '\n'
	open(os.path.join(out, 'summary.txt'), 'w').write(text)
	print('\n' + text)


if __name__ == '__main__':
	main()
