#!/usr/bin/env python3
"""THE MIXED TIMEDEMO: WipEout and WipEout 2097 circuits taken in turn, two
laps each, under CINEMATIC, VENOM, at RENDER SCALE BALANCED or --scale.

The author, 26 Oct: "All Venom, All balanced cinematic, 2 full laps only, getting to
2nd place if possible", in the order

	Altima, Talon's Reach, Karbonis, Sagarmatha, Terramax, Valparaiso,
	Korodera, Phenitia Park, Silverstream, Vostok Island, ...

and on from there in the same alternation: Arridos, Gare d'Europa, Firestar,
Odessa Keys, Spilskinanke.

Each race is test/timedemo_2097.py's (a fair field, MEDIUM AI, STANDARD AI
WEAPONS, EXTRA WEAPONS, the billboard cam and place markers on, chase / low
chase / cockpit every 15 s, vsync off, Metal SPATIAL FXAA HDR, NIGHT LIGHTS
BOTH, fullscreen on the MSI), except:

- TWO LAPS: the race ends a second after the player completes lap 2
  (WIPEOUT_QUIT_AFTER_LAPS).
- HELD IN SECOND by PRO AUTOPILOT: it never passes the ship in first.
- EACH CIRCUIT IN ITS OWN LIGHT, its content pack's default mood, with no
  clock steps.
- 2097's rules on 2097 circuits; your ship cannot be eliminated.

	python3 test/timedemo_mixed.py [--scale performance] [--env K=V] [--tag T] [--mute] [--only NAME] [--quit-at S]

Summary and every race's log and frame log go to timedemo-mixed-<date>/.
Needs build-xcode/Debug/wipeout and ./wipeout2097/. Standard library only.
"""
import sys, os, time, argparse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from harness import run, screen
from timedemo import BIN, TEAMS, PILOTS, PHOTOREAL, view_keys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# (name, short, WIPEOUT_CIRCUIT, WIPEOUT_XL_TRACK, WIPEOUT_SUN: 1 noon,
# 2 evening, 3 night - each pack's default_mood)
CIRCUITS = [
	('Altima VII', 'altima', 0, 0, 3),
	("Talon's Reach", 'talons', 0, 1, 3),
	('Karbonis V', 'karbonis', 1, 0, 1),
	('Sagarmatha', 'sagarmatha', 0, 2, 1),
	('Terramax', 'terramax', 2, 0, 1),
	('Valparaiso', 'valparaiso', 0, 3, 1),
	('Korodera', 'korodera', 3, 0, 1),
	('Phenitia Park', 'phenitia', 0, 4, 2),
	('Silverstream', 'silverstream', 5, 0, 1),
	('Vostok Island', 'vostok', 0, 7, 3),
	('Arridos IV', 'arridos', 4, 0, 1),
	("Gare d'Europa", 'gare', 0, 5, 3),
	('Firestar', 'firestar', 6, 0, 2),
	('Odessa Keys', 'odessa', 0, 6, 3),
	('Spilskinanke', 'spilskinanke', 0, 8, 2),
]
MOODS = {1: 'noon', 2: 'evening', 3: 'night'}
RACE_S = 120.0   # two laps, a guess for the camera schedule only
SCALES = {'balanced': 0, 'quality': 1, 'performance': 2, 'arcade': 3}


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('--mute', action='store_true')
	ap.add_argument('--only', default=None)
	ap.add_argument('--quit-at', type=float, default=None)
	ap.add_argument('--scale', default='balanced', choices=sorted(SCALES))
	ap.add_argument('--env', action='append', default=[], help='K=V on every race (an A/B)')
	ap.add_argument('--tag', default='', help='added to the output folder name')
	a = ap.parse_args()
	plan = [c for c in CIRCUITS if not a.only or c[1] == a.only.lower()]
	out = os.path.join(REPO, time.strftime('timedemo-mixed-%Y%m%d-%H%M') + (('-' + a.tag) if a.tag else ''))
	os.makedirs(out, exist_ok=True)
	print('MIXED TIMEDEMO - %d races, VENOM, CINEMATIC at %s, two laps, held in 2nd, on the %s.'
	      % (len(plan), a.scale.upper(), 'MSI fullscreen' if screen() == 'msi' else 'laptop screen'), flush=True)
	t_all = time.time()
	rows = []
	for i, (name, short, circuit, xl, sun) in enumerate(plan):
		tag = '%02d-%s-venom' % (i + 1, short)
		pilot = (i % 4) * 2 + (i // 4) % 2
		game = '2097' if xl else 'WO1'
		print('\n[%d/%d] %s (%s) - %s (%s), %s' % (i + 1, len(plan), name.upper(), game,
		      TEAMS[pilot // 2], PILOTS[pilot], MOODS[sun]), flush=True)
		env = dict(PHOTOREAL)
		env.update({
			'WIPEOUT_REMASTER': 2, 'WIPEOUT_SUN': sun, 'WIPEOUT_RENDER_SCALE': SCALES[a.scale],
			'WIPEOUT_XL_TRACK': xl, 'WIPEOUT_XL_IMMORTAL': 1 if xl else 0,
			'WIPEOUT_CIRCUIT': circuit, 'WIPEOUT_CLASS': 0, 'WIPEOUT_PILOT': pilot,
			'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 1,
			'WIPEOUT_HOLD_RANK': 2, 'WIPEOUT_QUIT_AFTER_LAPS': 2,
			'WIPEOUT_MAYHEM': 0, 'WIPEOUT_AI_DIFFICULTY': 1, 'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_EXTRA_WEAPONS': 1,
			'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_WEAPON_DEBUG': 1, 'WIPEOUT_BILLBOARD_CAM': 1,
			'WIPEOUT_PLACE_MARKERS': 1, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_GPU_PASSES': 1,
			'WIPEOUT_KEYS': view_keys(RACE_S), 'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_NO_VSYNC': 1,
			'WIPEOUT_MUTE': 1 if a.mute else 0,
			'WIPEOUT_DISPLAY': 'MAG', 'WIPEOUT_FULLSCREEN': 1, 'WIPEOUT_WINDOW': '0',
			'SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS': '0', 'SDL_MAC_BACKGROUND_APP': '0',
			'WIPEOUT_FRAME_LOG': os.path.join(out, tag + '.csv'), 'WIPEOUT_TIMEOUT': 900,
		})
		env.update(dict(kv.split('=', 1) for kv in a.env))
		t0 = time.time()
		run(out, tag, env, [], 1.0 / 60.0, quit_after=a.quit_at or 600, binary=BIN)
		wall = time.time() - t0
		log = open(os.path.join(out, tag + '.log'), errors='replace').read()
		fps, low, laps, place = '-', '-', None, '-'
		for l in log.splitlines():
			if l.startswith('autopilot: PERF'):
				kv = dict(x.split('=') for x in l.split()[2:] if '=' in x)
				fps = kv.get('mean_fps', '-')
				lo = kv.get('low1%', '').rstrip('ms')
				low = '%.0f' % (1000.0 / float(lo)) if lo else '-'
			if l.startswith('autopilot: LAPS'):
				laps = float(l.split('GO+')[1].split('s')[0])
				place = l.rsplit('place ', 1)[1]
		drawn = [l.split('scalers ')[1].split(',')[0] for l in log.splitlines() if l.startswith('metal: scalers ')]
		rows.append((name, game, MOODS[sun], fps, low, laps, place, wall, drawn[-1] if drawn else '-'))
		print('    %s fps, 1%% low %s fps, two laps at GO+%s, place %s, drawn at %s, %.0f s'
		      % (fps, low, '%.0f s' % laps if laps else '-', place, rows[-1][-1], wall), flush=True)
	lines = ['%-14s %-4s %-7s %5s fps  1%% low %4s fps  2 laps %7s  place %s'
	         % (n, gm, m, f, lo, '%.0f s' % la if la else '-', p) for n, gm, m, f, lo, la, p, w, d in rows]
	lines.append('\ndrawn at %s; %d races in %.1f minutes' % (rows[0][-1] if rows else '-', len(rows), (time.time() - t_all) / 60.0))
	text = '\n'.join(lines) + '\n'
	open(os.path.join(out, 'summary.txt'), 'w').write(text)
	print('\n' + text)


if __name__ == '__main__':
	main()
