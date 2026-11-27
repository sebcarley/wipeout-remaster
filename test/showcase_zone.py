#!/usr/bin/env python3
"""THE ZONE REEL: PILOT+ in a ZONE run until it can go no faster.

The author, 24 Nov: "how fast a continuous run in zone mode can you get PILOT++ to
get to? in excess of phantom? I'd love to see it run faster and faster on a
fairly quick circuit like talons reach, terramax or altima. can you trial and
then publish a reel".

A ZONE run raises the ship's thrust ceiling by 4.5% of its class's every 20
seconds; the steering and the magnet stay as they are, so the corners do not
get wider, and every wall contact costs energy. The run ends when the energy
is gone. PILOT+ flies it on the ship's own physics, alone on the track, from
PHANTOM's pace: three circuits, each a whole run, the last the longest.

	1  Altima VII      CINEMATIC          from morning, an hour of the clock a zone
	2  Terramax        VECTOR RAINBOW++   a palette a zone, RAINBOW++ throughout
	3  Talon's Reach   VECTOR             a palette a zone - the record run

Measured on the build of 24 Nov (headless, the same simulation): Altima to
zone 46, Terramax to zone 51, Talon's Reach to zone 59 - nearly twenty
minutes, the thrust ceiling 3.9 times Phantom's, the speedo past 3,000.

	python3 test/showcase_zone.py               the reel, on the MSI
	python3 test/showcase_zone.py --list        the running order and its length
	python3 test/showcase_zone.py --only 3      one run
	python3 test/showcase_zone.py --dry         every run fast, small and muted on the
	                                            laptop: the zone each reaches

Ctrl+C in the Terminal stops it. Logs go to showcase-zone-<date>/.
"""
import sys, os, re, time, argparse, subprocess
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import harness
from harness import run
from timedemo import BIN, PHOTOREAL
from showcase import MOODS, LOAD_S, MORNING, NIGHT
from showcase_mixup import WO1, XL, PHANTOM, CLASSES, ALTIMA, TERRAMAX, TALON

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CINE, VEC, RPP = 'cine', 'vec', 'rpp'
LOOKS = {CINE: 'CINEMATIC', VEC: 'VECTOR', RPP: 'VECTOR RAINBOW++'}

# (name, circuit, light, class, look, minutes the dry run measured)
SEGMENTS = [
	('Altima VII',    ALTIMA,   MORNING, PHANTOM, CINE, 15.5),
	('Terramax',      TERRAMAX, NIGHT,   PHANTOM, RPP,  17.0),
	("Talon's Reach", TALON,    NIGHT,   PHANTOM, VEC,  19.7),
]

HOLD_END = 8          # seconds on ZONE ENDED before the next run
VIEW_EVERY = 40.0     # the view key: chase, low chase, cockpit, round again


def view_keys(minutes):
	t, keys = 0.5, []
	while t < minutes * 60.0 and len(keys) < 100:
		keys.append('go+%.1f:view' % t)
		t += VIEW_EVERY
	return ','.join(keys)


def describe(i, seg):
	name, where, sun, cls, look, mins = seg
	return '%d  %-14s %-8s %-7s %-17s about %.0f min' % (i + 1, name, CLASSES[cls], MOODS[sun], LOOKS[look], mins)


def env_of(seg, mute, dry):
	name, where, sun, cls, look, mins = seg
	game, index = where
	env = dict(PHOTOREAL)
	env.update({
		'WIPEOUT_REMASTER': 2, 'WIPEOUT_SUN': sun,
		'WIPEOUT_CIRCUIT': index if game == WO1 else 0,
		'WIPEOUT_XL_TRACK': index if game == XL else 0,
		'WIPEOUT_WO3_TRACK': 0,
		'WIPEOUT_CLASS': cls, 'WIPEOUT_SEED': 7,
		# A ZONE run, alone: the thrust automatic, the ceiling climbing, the
		# energy the only end. Nothing fired, no autopilot banner.
		'WIPEOUT_RACE_TYPE': 3, 'WIPEOUT_XL_IMMORTAL': 0,
		'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 3, 'WIPEOUT_PRO_PLAYER': 0,
		'WIPEOUT_EXTRA_WEAPONS': 0, 'WIPEOUT_HUD_AUTOPILOT': 0, 'WIPEOUT_TRACK_MAP': 0,
		# 1280x720 at a 240 cap, VISUALS at RACE PACE, FXAA, the FPS counter.
		'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
		'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_DRAW_STATS': 1,
		'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_BILLBOARD_CAM': 1,
		'WIPEOUT_MUTE': 1 if (mute or dry) else 0,
		'WIPEOUT_WEAPON_DEBUG': 1, 'WIPEOUT_TIMEOUT': 2400, 'WIPEOUT_NO_VSYNC': 1 if dry else 0,
		'SDL_MAC_BACKGROUND_APP': '1' if dry else '0',
		'WIPEOUT_KEYS': view_keys(mins + 2.0),
		# ZONE ENDED on screen a moment, then the next run.
		'WIPEOUT_QUIT_AT_FINISH': HOLD_END,
		# The desk lights (LightSwitch, "Let games control the lights").
		'WIPEOUT_LIGHTS': 1,
	})
	if look != CINE:
		env['WIPEOUT_VECTOR'] = 1      # a zone run deals its own palettes
		if look == RPP:
			env['WIPEOUT_VECTOR_PLUS'] = 1
	if dry:
		env.update({'WIPEOUT_WINDOW': '320x180', 'WIPEOUT_LIGHTS': 0, 'WIPEOUT_DRIVE_TRACE': 0.25,
			'WIPEOUT_QUIT_AT_FINISH': 1})
		for k in ('WIPEOUT_OUTPUT_RES', 'WIPEOUT_FRAME_CAP'):
			env.pop(k, None)
	return env


def tag_of(i, seg):
	return '%02d-%s' % (i + 1, seg[0].lower().replace("'", '').replace(' ', '-'))


def result_of(out, tag):
	path = os.path.join(out, tag + '.log')
	if not os.path.exists(path):
		return None
	txt = open(path, errors='replace').read()
	zones = re.findall(r'^zone: (\d+) at lap clock [\d.]+, thrust_max (\d+)', txt, re.M)
	stats = re.findall(r'^drivestat: t=(\d+) ', txt, re.M)
	speeds = [float(v) for v in re.findall(r'^drivetrace: t=[\d.]+ sec \d+ speed (\d+)', txt, re.M)]
	return {
		'zone': int(zones[-1][0]) if zones else 0,
		'thrust': int(zones[-1][1]) if zones else 0,
		'secs': int(stats[-1]) if stats else 0,
		'rescues': len(re.findall(r'^rescue: begins', txt, re.M)),
		'ended': 'ELIMINATED' in txt,
		'peak': max(speeds) * 3.6 / 140.0 if speeds else 0,
	}


def describe_result(r):
	s = 'zone %d, %.1f min, %d rescues%s' % (r['zone'], r['secs'] / 60.0, r['rescues'], '' if r['ended'] else ', NOT ENDED')
	if r['peak']:
		s += ', peak %.0f km/h' % r['peak']
	return s


def main():
	ap = argparse.ArgumentParser(description='The ZONE reel: PILOT+ until it can go no faster.')
	ap.add_argument('--list', action='store_true', help='print the running order and stop')
	ap.add_argument('--from', dest='start', type=int, default=1, help='start at this run')
	ap.add_argument('--only', type=int, default=None, help='this run alone')
	ap.add_argument('--mute', action='store_true', help='no sound')
	ap.add_argument('--dry', action='store_true', help='every run fast, small and muted on the laptop')
	ap.add_argument('--binary', default=BIN, help='the game binary')
	ap.add_argument('--out', default=None, help='the logs folder (default showcase-zone-<date>)')
	a = ap.parse_args()

	plan = [(i, s) for i, s in enumerate(SEGMENTS) if (a.only is None and i + 1 >= a.start) or a.only == i + 1]
	total = sum(s[5] * 60.0 + LOAD_S + HOLD_END for i, s in plan)
	print('THE ZONE REEL, 1280x720 at 240 Hz - %d runs, about %.0f minutes, on the %s.'
	      % (len(plan), total / 60.0, 'laptop screen (a dry run)' if a.dry else 'MSI, fullscreen'))
	for i, s in plan:
		print('    ' + describe(i, s))
	if a.list:
		return
	if not os.path.exists(BIN):
		sys.exit('\nNo build at %s - build it in Xcode first (Cmd+B).' % BIN)
	if not os.path.isdir(os.path.join(REPO, 'wipeout2097')):
		sys.exit('\nNo ./wipeout2097/ - Talon\'s Reach needs the disc data (test/extract2097.py).')
	out = a.out or os.path.join(REPO, time.strftime('showcase-zone-%Y%m%d-%H%M'))
	os.makedirs(out, exist_ok=True)
	if a.dry:
		harness.MAX_GAMES = 3

		def one(item):
			i, seg = item
			run(out, tag_of(i, seg), env_of(seg, True, True), [], 0.05, quit_after=2000, binary=a.binary,
			    screen_word='laptop', headless=30)
			return i, seg
		with ThreadPoolExecutor(3) as ex:
			for i, seg in ex.map(one, plan):
				r = result_of(out, tag_of(i, seg))
				print('    %d  %-14s %s' % (i + 1, seg[0], 'no log' if r is None else describe_result(r)), flush=True)
		return
	print('\nLogs in %s. Ctrl+C here stops the reel.\n' % out, flush=True)
	t_all = time.time()
	for n, (i, seg) in enumerate(plan):
		tag = tag_of(i, seg)
		print('[%d/%d] %s' % (n + 1, len(plan), describe(i, seg).strip()), flush=True)
		t0 = time.time()
		try:
			run(out, tag, env_of(seg, a.mute, False), [], 0.0, quit_after=2000, binary=BIN, screen_word='msi')
		except KeyboardInterrupt:
			subprocess.run(['pkill', '-x', 'wipeout'])
			print('\nStopped at run %d. Resume with: python3 test/showcase_zone.py --from %d' % (i + 1, i + 1))
			return
		r = result_of(out, tag)
		print('    %.0f s%s' % (time.time() - t0, '' if r is None else ' - ' + describe_result(r)), flush=True)
	print('\nThe end - %.1f minutes.' % ((time.time() - t_all) / 60.0))


if __name__ == '__main__':
	main()
