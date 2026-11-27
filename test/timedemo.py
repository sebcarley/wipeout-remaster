#!/usr/bin/env python3
"""THE TIMEDEMO: every circuit raced in full, as fast as the GPU will draw it.

The author, 13 Oct: "like timedemo in quake, so we see stock racing away at 1000 fps+
and the tracks take seconds ... A proper psychedelic experience on the MSI at
240 Hz". Every circuit in the menu's order -

	Altima, Karbonis, Terramax, Korodera, Arridos, Silverstream, Firestar

- and on each of them the four tiers (the author, 16 Oct: "Stock, Enhanced, Remaster,
Cinematic"), four three-lap races:

	STOCK       the 1995 game
	ENHANCED    OpenGL with the GFXperiment effects on (bloom, SSAO, baked AO,
	            ship lighting, fog, speed effects, light shafts, emissive)
	REMASTER    a whole day in one race
	CINEMATIC   a whole day in one race

Since 17 Oct (the author: "use all team ships variously ... advance the time
throughout the race every few seconds so we see a full day and night cycle in
one race ... rotate through chase cams and cockpit cams every 15 seconds"):

- THE SHIPS: each circuit's four races are four different teams - AG
  Systems, Auricom, Qirex, FEISAR, turning one place a circuit, so every tier
  sees every team - and the two pilots of a team take alternate circuits.
- THE DAY: Remaster and Cinematic start at the MORNING sun and the harness
  moves the clock on about every eight seconds of race (the time-of-day scrub,
  a trigger held for a moment), 24 hours over the first 85% of the race's
  usual length: noon, sunset, the lamps coming on, the moon across the sky,
  and dawn again near the finish. Between steps the clock stands, so the light
  is rebaked as it is in play - which costs frames, so these fps are not
  comparable with the 16 Oct morning and night races. Stock and Enhanced have
  no time of day.
- THE CAMERAS: chase from GO+0.5, then the view key every 15 seconds - far
  (low) chase, cockpit, chase, and round again.

Twenty-eight races in all, VENOM class (--rapier for RAPIER).

How it runs fast: the simulation advances a FIXED 1/60 s for every frame drawn
(WIPEOUT_FIXED_DT), with vsync off - so a frame drawn in a millisecond is a
sixtieth of a second of race, and the race runs at (fps / 60) x real time. The
stock races go on the OpenGL renderer with every GFXperiment effect off, the
enhanced ones on OpenGL with every one on (the CRT post effect aside); the
REMASTER and CINEMATIC ones on Metal with SPATIAL, FXAA, HDR and NIGHT LIGHTS
BOTH, and your own save's other settings (render scale, the CINEMATIC page).

PRO AUTOPILOT flies your ship the whole way. MAYHEM hands every ship - yours
included - a weapon every second or two and fires it at the ship ahead, on
ULTRA AI. Each race ends three seconds after you cross the line. The game's
FPS readout is on, and the sound is on (--mute for none).

	python3 test/timedemo.py [--mute] [--rapier] [--markers] [--only CIRCUIT] [--pick WORD]

--markers draws the PLACE MARKERS over the rivals (18 Oct); without it they
are off whatever the save says, as in every harness run.

--only arridos runs one circuit's four races; --pick cinematic runs only the
races whose label holds the word (stock, enhanced, remaster, cinematic). A
summary - fps, the 1% low and the wall time of every race, then a grid of
circuit against race - is printed at the end and written to timedemo-<date>/.
Needs build-xcode/Debug/wipeout. Standard library only.
"""
import sys, os, subprocess, time, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run, REPO

BIN = os.path.join(REPO, 'build-xcode/Debug/wipeout')
CIRCUITS = [(0, 'Altima'), (1, 'Karbonis'), (2, 'Terramax'), (3, 'Korodera'),
            (4, 'Arridos'), (5, 'Silverstream'), (6, 'Firestar')]
# game.c's pilot table: pilots 2t and 2t+1 fly for team t.
TEAMS = ['AG Systems', 'Auricom', 'Qirex', 'FEISAR']
PILOTS = ['John Dekka', 'Daniel Chang', 'Arial Tetsuo', 'Anastasia Cherovoski',
          'Kel Solaar', 'Arian Tetsuo', 'Sofia de la Rente', 'Paul Jackson']
# (label, look) - look -1 ENHANCED, 0 STOCK, 1 REMASTER, 2 CINEMATIC
RACES = [
	('Stock',      0),
	('Enhanced',  -1),
	('Remaster',   1),
	('Cinematic',  2),
]
# A three-lap VENOM race's length in seconds from GO, measured on 16 Oct
# (Kel Solaar, PRO autopilot, ULTRA): what the day is fitted to. Another
# team's ship or RAPIER is a little faster or slower, hence 85% of it.
RACE_S = {0: 198, 1: 124, 2: 133, 3: 205, 4: 172, 5: 141, 6: 163}
RAPIER_PACE = 0.85           # a guess: RAPIER's race against VENOM's
SCRUB_HOURS_A_SECOND = 2.0   # race.c's TOD_SCRUB_RATE at a full press
VIEW_EVERY = 15.0
MORNING = 0                  # WIPEOUT_SUN: the clock starts at about 06:50
# Stock means 1995: GL, no REMASTER, and none of the GFXperiment effects.
STOCK = {
	'WIPEOUT_RENDERER': 0, 'WIPEOUT_REMASTER': 0, 'WIPEOUT_ENHANCED': 0, 'WIPEOUT_BLOOM': 0,
	'WIPEOUT_SSAO': 0, 'WIPEOUT_BAKED_AO': 0, 'WIPEOUT_SHIP_LIGHTING': 0, 'WIPEOUT_FOG': 0,
	'WIPEOUT_SPEED_FX': 0, 'WIPEOUT_LIGHT_SHAFTS': 0, 'WIPEOUT_EMISSIVE': 0, 'WIPEOUT_POST': 0,
}
# Enhanced: the OpenGL arm with every GFXperiment effect, the CRT post aside.
ENHANCED = {
	'WIPEOUT_RENDERER': 0, 'WIPEOUT_REMASTER': 0, 'WIPEOUT_ENHANCED': 1, 'WIPEOUT_BLOOM': 1,
	'WIPEOUT_SSAO': 1, 'WIPEOUT_BAKED_AO': 1, 'WIPEOUT_SHIP_LIGHTING': 1, 'WIPEOUT_FOG': 1,
	'WIPEOUT_SPEED_FX': 1, 'WIPEOUT_LIGHT_SHAFTS': 1, 'WIPEOUT_EMISSIVE': 1, 'WIPEOUT_POST': 0,
}
PHOTOREAL = {
	'WIPEOUT_RENDERER': 1, 'WIPEOUT_RECON': 2, 'WIPEOUT_AA': 1,
	'WIPEOUT_EDR': 1, 'WIPEOUT_NIGHT_LIGHTS': 2,
}


def day_scrub(race_s):
	"""WIPEOUT_TOD_SCRUB for a whole day over 85% of the race: a step about
	every eight seconds, 12 to 24 of them, each a full press held just long
	enough to move the clock 24/steps hours."""
	span = 0.85 * race_s
	steps = max(12, min(24, int(round(span / 8.0))))
	every = span / steps
	hold = 24.0 / steps / SCRUB_HOURS_A_SECOND
	return '%.3f:1:%.4f:%.3f:%d' % (every, hold, every, steps), steps, every


def view_keys(race_s):
	"""Chase at GO+0.5, then the view key every 15 s - far chase, cockpit,
	chase and round again - to a little past the race's usual end."""
	t, keys = 0.5, []
	while t < race_s * 1.3 + 10 and len(keys) < 32:   # the harness takes 32
		keys.append('go+%.1f:view' % t)
		t += VIEW_EVERY
	return ','.join(keys)


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('--mute', action='store_true')
	ap.add_argument('--only', default=None)
	ap.add_argument('--pick', default=None, help='only races whose label holds this word')
	ap.add_argument('--rapier', action='store_true', help='RAPIER class, not VENOM')
	ap.add_argument('--markers', action='store_true', help='PLACE MARKERS over the rivals (the harness pins them off)')
	a = ap.parse_args()
	if not os.path.exists(BIN):
		sys.exit('No build at %s' % BIN)
	out = os.path.join(REPO, time.strftime('timedemo-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	# Each circuit's races go to four different teams, turning one place a
	# circuit; the team's two pilots take alternate circuits.
	plan = [(c, n, r, (j + k) % 4 * 2 + k % 2)
	        for k, (c, n) in enumerate(CIRCUITS) for j, r in enumerate(RACES)
	        if (not a.only or n.lower() == a.only.lower()) and (not a.pick or a.pick.lower() in r[0].lower())]
	cls = 1 if a.rapier else 0
	# Measured 16 Oct: a stock race about 15 s, enhanced 35, a photoreal one
	# 1.5-2 minutes; the day's rebakes add a little.
	minutes = sum(0.3 if r[1] == 0 else 0.6 if r[1] < 0 else 2.0 for c, n, r, p in plan)
	print('TIMEDEMO - %d races, three laps each, %s, fullscreen on the MSI - about %.0f minutes. Leave it running.'
	      % (len(plan), 'RAPIER' if a.rapier else 'VENOM', minutes), flush=True)
	t_all = time.time()
	rows = []
	for i, (c, name, (label, look), pilot) in enumerate(plan):
		tag = '%02d-%s-%s' % (i + 1, name.lower(), label.lower())
		team = TEAMS[pilot // 2]
		race_s = RACE_S[c] * (RAPIER_PACE if a.rapier else 1.0)
		env = dict(STOCK if look == 0 else ENHANCED if look < 0 else PHOTOREAL)
		day = ''
		if look > 0:
			env['WIPEOUT_REMASTER'] = look
			scrub, steps, every = day_scrub(race_s)
			env['WIPEOUT_TOD_SCRUB'] = scrub
			day = ', a day in %d steps of %.1f h every %.1f s' % (steps, 24.0 / steps, every)
		print('\n[%d/%d] %s - %s - %s (%s)%s' % (i + 1, len(plan), name.upper(), label.upper(),
		      team, PILOTS[pilot], day), flush=True)
		env.update({
			'WIPEOUT_CIRCUIT': c, 'WIPEOUT_CLASS': cls, 'WIPEOUT_PILOT': pilot, 'WIPEOUT_SUN': MORNING,
			'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 1,
			'WIPEOUT_MAYHEM': 1, 'WIPEOUT_AI_DIFFICULTY': 3, 'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_EXTRA_WEAPONS': 1,
			'WIPEOUT_QUIT_AT_FINISH': 1, 'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_WEAPON_DEBUG': 1,
			'WIPEOUT_KEYS': view_keys(race_s), 'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_NO_VSYNC': 1,
			'WIPEOUT_MUTE': 1 if a.mute else 0,
			'WIPEOUT_PLACE_MARKERS': 1 if a.markers else 0,
			'WIPEOUT_DISPLAY': 'MAG', 'WIPEOUT_FULLSCREEN': 1, 'WIPEOUT_WINDOW': '0',
			'SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS': '0', 'SDL_MAC_BACKGROUND_APP': '0',
			'WIPEOUT_FRAME_LOG': os.path.join(out, tag + '.csv'), 'WIPEOUT_TIMEOUT': 1500,
		})
		t0 = time.time()
		# A fixed sixtieth of a second of race per frame drawn; the run ends at
		# the finish (WIPEOUT_QUIT_AT_FINISH), QUIT is only the backstop.
		run(out, tag, env, [], 1.0 / 60.0, quit_after=900, binary=BIN)
		wall = time.time() - t0
		# The game's own reading at exit: "PERF frames=.. mean=..ms low1%=..ms mean_fps=..".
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
		rows.append((name, label, team, fps, low, wall, shots, finish))
		print('    %s fps, 1%% low %s fps, %d weapons fired, finished at GO+%s, %.0f s%s'
		      % (fps, low, shots, '%.0f s' % finish if finish else '-', wall,
		         '' if finish else '  (did not finish)'), flush=True)
	lines = ['%-13s %-10s %-11s %6s fps  1%% low %5s fps  %4d weapons  race %5s  %5.0f s wall'
	         % (n, l, t, f, lo, sh, '%.0f s' % fin if fin else 'no finish', w)
	         for n, l, t, f, lo, w, sh, fin in rows]
	# The grid: a circuit a row, a race a column, "mean (1% low)" fps.
	labels = [r[0] for r in RACES if any(row[1] == r[0] for row in rows)]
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
