#!/usr/bin/env python3
"""THE CINEMATIC TIMEDEMO: every circuit raced in full under CINEMATIC, VENOM
and then RAPIER, a whole day in each race.

The author, 19 Oct: "rewrite the last timedemo for venom and rapier cinematic full
races per track incorporating these new features. changing time throughout
the race as before". test/timedemo.py races the four tiers; this races only
the top one, both classes, fourteen races:

	Altima, Karbonis, Terramax, Korodera, Arridos, Silverstream, Firestar
	each VENOM, then RAPIER

What every race carries since the last timedemo (18 Oct), on top of the
CINEMATIC page as your save has it:

- THE BILLBOARD DIRECTOR CAM on: the race on the video walls, the overhead
  board on every circuit, Korodera's failing.
- PLACE MARKERS over the rivals (--no-markers for none).
- And what CINEMATIC now draws by itself: the livelier crowd, the
  volumetric cloud deck, the 2060 sky
  (air taxis, the airship, the satellite train at night), the jets as line
  lights at night, soft shadows, the moonlit fill and lift, honest
  reflections (SUBTLE unless your save says FULL), Terramax's rainbow road
  and Altima's fields, hedgerows and rocks.

Not the 3D near trees or the verge grass: both parked 19 Oct after the first
run (the trees overflowed the vertex ring in Altima's drop).

Not the WEAPON BANK: MAYHEM fires straight from the harness and the autopilot
blocks pickups, so there is nothing to bank in a timedemo.

THE DAY, as before: each race starts at the MORNING sun and the clock moves on
about every eight seconds of race (the harness's time-of-day scrub), 24 hours
over the first 85% of the race - noon, sunset, the lamps and studs coming on,
the moon across the sky, dawn near the finish. Between steps the clock stands
and the light is rebaked as in play. The day is fitted to each class's own
race length, MEASURED (13 and 16-17 Oct): a RAPIER race is 0.70-0.76 of a
VENOM one, not the 0.85 test/timedemo.py guesses.

THE CAMERAS, as before: chase from GO+0.5, then the view key every 15 s -
low chase, cockpit, chase and round again. THE SHIPS: a different team in
each race, turning through AG Systems, Auricom, Qirex and FEISAR, the two
pilots of a team taking turns, so the two classes on one circuit are always
two different teams.

How it runs fast, as before: a fixed sixtieth of a second of race per frame
drawn, vsync off, so the race runs at (fps / 60) x real time. Metal, SPATIAL,
FXAA, HDR, NIGHT LIGHTS BOTH. PRO AUTOPILOT flies your ship; MAYHEM arms
every ship every second or two on ULTRA AI; each race ends three seconds past
the line. The FPS readout is on, the sound on (--mute for none). The screen is
test/screen.txt's, as for every harness run.

	python3 test/timedemo_cinematic.py [--mute] [--no-markers] [--venom | --rapier] [--only CIRCUIT]

A summary - fps, the 1% low, weapons fired and the wall time of every race,
then a grid of circuit against class - is printed at the end and written to
timedemo-cinematic-<date>/. Needs build-xcode/Debug/wipeout. Standard
library only.
"""
import sys, os, time, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run, REPO, screen
from timedemo import BIN, CIRCUITS, TEAMS, PILOTS, PHOTOREAL, MORNING, day_scrub, view_keys

CLASSES = [(0, 'Venom'), (1, 'Rapier')]
# Three-lap race lengths in seconds from GO, PRO autopilot on ULTRA: VENOM from
# the 16-17 Oct timedemos, RAPIER from the 13 Oct one (its stock races). The
# day is fitted to 85% of them, so a team a few seconds quicker still sees it.
RACE_S = {
	0: {0: 198, 1: 124, 2: 133, 3: 205, 4: 172, 5: 141, 6: 163},
	1: {0: 140, 1: 86, 2: 94, 3: 149, 4: 128, 5: 107, 6: 117},
}


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('--mute', action='store_true')
	ap.add_argument('--only', default=None, help='one circuit by name')
	ap.add_argument('--venom', action='store_true', help='VENOM races only')
	ap.add_argument('--rapier', action='store_true', help='RAPIER races only')
	ap.add_argument('--no-markers', action='store_true', help='no PLACE MARKERS over the rivals')
	ap.add_argument('--quit-at', type=float, default=None, help='end every race this many seconds after GO (a dry run)')
	a = ap.parse_args()
	if not os.path.exists(BIN):
		sys.exit('No build at %s' % BIN)
	classes = [c for c in CLASSES if not (a.venom and c[0] == 1) and not (a.rapier and c[0] == 0)]
	plan = [(c, n, k, cn) for c, n in CIRCUITS for k, cn in classes
	        if not a.only or n.lower() == a.only.lower()]
	if not plan:
		sys.exit('Nothing to race: check --only')
	out = os.path.join(REPO, time.strftime('timedemo-cinematic-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	# Measured 17-18 Oct: a CINEMATIC race takes 1.3-1.6 x its race length in
	# wall time with the day's rebakes (60 fps or so at the MSI's 1080p).
	minutes = sum(RACE_S[k][c] * 1.5 for c, n, k, cn in plan) / 60.0
	print('CINEMATIC TIMEDEMO - %d races, three laps each, on the %s - about %.0f minutes. Leave it running.'
	      % (len(plan), 'MSI fullscreen' if screen() == 'msi' else 'laptop screen', minutes), flush=True)
	t_all = time.time()
	rows = []
	for i, (c, name, k, cname) in enumerate(plan):
		tag = '%02d-%s-%s' % (i + 1, name.lower(), cname.lower())
		# A team a race, turning one place a race through the four; the team's
		# two pilots take turns every second time round.
		pilot = (i % 4) * 2 + (i // 4) % 2
		race_s = RACE_S[k][c]
		scrub, steps, every = day_scrub(race_s)
		print('\n[%d/%d] %s - %s - %s (%s), a day in %d steps of %.1f h every %.1f s'
		      % (i + 1, len(plan), name.upper(), cname.upper(), TEAMS[pilot // 2], PILOTS[pilot],
		         steps, 24.0 / steps, every), flush=True)
		env = dict(PHOTOREAL)
		env.update({
			'WIPEOUT_REMASTER': 2, 'WIPEOUT_TOD_SCRUB': scrub, 'WIPEOUT_SUN': MORNING,
			'WIPEOUT_CIRCUIT': c, 'WIPEOUT_CLASS': k, 'WIPEOUT_PILOT': pilot,
			'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 1,
			'WIPEOUT_MAYHEM': 1, 'WIPEOUT_AI_DIFFICULTY': 3, 'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_EXTRA_WEAPONS': 1,
			'WIPEOUT_QUIT_AT_FINISH': 1, 'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_WEAPON_DEBUG': 1,
			# The features since the last timedemo that a harness run pins off.
			'WIPEOUT_BILLBOARD_CAM': 1,
			'WIPEOUT_PLACE_MARKERS': 0 if a.no_markers else 1,
			'WIPEOUT_KEYS': view_keys(race_s), 'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_NO_VSYNC': 1,
			'WIPEOUT_MUTE': 1 if a.mute else 0,
			'WIPEOUT_DISPLAY': 'MAG', 'WIPEOUT_FULLSCREEN': 1, 'WIPEOUT_WINDOW': '0',
			'SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS': '0', 'SDL_MAC_BACKGROUND_APP': '0',
			'WIPEOUT_FRAME_LOG': os.path.join(out, tag + '.csv'), 'WIPEOUT_TIMEOUT': 1500,
		})
		t0 = time.time()
		run(out, tag, env, [], 1.0 / 60.0, quit_after=a.quit_at or 900, binary=BIN)
		wall = time.time() - t0
		log = open(os.path.join(out, tag + '.log')).read()
		fps, low, finish = '-', '-', None
		for l in log.splitlines():
			if l.startswith('autopilot: PERF'):
				kv = dict(x.split('=') for x in l.split()[2:] if '=' in x)
				fps = kv.get('mean_fps', '-')
				lo = kv.get('low1%', '').rstrip('ms')
				low = '%.0f' % (1000.0 / float(lo)) if lo else '-'
			if l.startswith('autopilot: FINISH at GO+'):
				finish = float(l.split('GO+')[1].rstrip('s'))
		shots = log.count(' fired type ')
		# What the scene was drawn at: the last scalers line, "1440x810 -> 1920x1080"
		# (RENDER SCALE in the save - QUALITY 3/4, BALANCED 5/8, PERFORMANCE 1/2).
		drawn = [l.split('scalers ')[1].split(',')[0] for l in log.splitlines() if l.startswith('metal: scalers ')]
		if drawn:
			print('    drawn at %s' % drawn[-1], flush=True)
		rows.append((name, cname, TEAMS[pilot // 2], fps, low, wall, shots, finish))
		print('    %s fps, 1%% low %s fps, %d weapons fired, finished at GO+%s, %.0f s%s'
		      % (fps, low, shots, '%.0f s' % finish if finish else '-', wall,
		         '' if finish else '  (did not finish)'), flush=True)
	lines = ['%-13s %-7s %-11s %6s fps  1%% low %5s fps  %4d weapons  race %9s  %5.0f s wall'
	         % (n, cl, t, f, lo, sh, '%.0f s' % fin if fin else 'no finish', w)
	         for n, cl, t, f, lo, w, sh, fin in rows]
	labels = [cn for k, cn in classes]
	lines.append('')
	lines.append('%-13s' % 'fps (1% low)' + ''.join('%14s' % l for l in labels))
	for c, name in CIRCUITS:
		cells = []
		for l in labels:
			hit = [row for row in rows if row[0] == name and row[1] == l]
			cells.append('%14s' % ('%s (%s)' % (hit[0][3], hit[0][4]) if hit else '-'))
		if any(cell.strip() != '-' for cell in cells):
			lines.append('%-13s' % name + ''.join(cells))
	lines.append('\n%d races in %.1f minutes' % (len(rows), (time.time() - t_all) / 60.0))
	text = '\n'.join(lines) + '\n'
	open(os.path.join(out, 'summary.txt'), 'w').write(text)
	print('\n' + text)


if __name__ == '__main__':
	main()
