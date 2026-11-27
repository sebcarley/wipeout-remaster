#!/usr/bin/env python3
"""Run harness races one after another, each with an explicit environment.

Every variable is a dict entry, so nothing is word-split by a shell - the zsh
trap in CLAUDE.md ("set -- $CFG" handed every run of an A/B batch the SAME
environment, and the two numbers agreed closely because they were one
configuration twice). Each run's stdout goes to <out>/<tag>.log, its first line
the WIPEOUT_* environment it ran with; a run fails if the boot line names an
unrecognised variable or a shot is missing.

	import sys; sys.path.insert(0, 'test')
	from harness import run
	run('shots/x', 'noon', {'WIPEOUT_REMASTER': 1, 'WIPEOUT_SUN': 1}, [8.0, 30.0], 0.05)

Standard library only.
"""
import os, subprocess, sys, time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(REPO, 'build-xcode/Debug/wipeout')

# Arridos, Venom, seeded and pinned, the AUTOPILOT weapon flying the centre of
# the road on the CLASSIC autopilot, nothing inherited from save.dat that
# would change a capture: no CRT, no FPS readout, no reconstruction.
BASE = {
	'WIPEOUT_AUTOPILOT': '1',
	'WIPEOUT_SEED': '1',
	'WIPEOUT_PILOT': '0',
	'WIPEOUT_FIXED_STEP': '1',
	'WIPEOUT_ENTERS_ON_GAME_CLOCK': '1',
	'WIPEOUT_RENDERER': '1',
	'WIPEOUT_CIRCUIT': '4',
	'WIPEOUT_AUTO_DRIVE': '1',
	'WIPEOUT_AUTOPILOT_PRO': '0',
	'WIPEOUT_DRAW_STATS': '0',
	'WIPEOUT_POST': '0',
	'WIPEOUT_RECON': '0',
	'WIPEOUT_MUTE': '1',
	'WIPEOUT_TIMEOUT': '400',
	# The screen comes from test/screen.txt (screen_env, below), read at every
	# run; the laptop's own if there is no such file.
	'WIPEOUT_DISPLAY': 'builtin',
	# NOON unless a recipe says otherwise: since 8 Oct the save carries a
	# TIME OF DAY, which a run would otherwise inherit.
	'WIPEOUT_SUN': '1',
	# An SDR window unless a recipe asks: since 8 Oct the save can carry HDR
	# OUTPUT, and an HDR window renders the display chain in half-float, so
	# even CLASSIC differs from an SDR capture by a level everywhere.
	'WIPEOUT_EDR': '0',
	# HEADLAMPS unless a recipe says otherwise: since 9 Oct the save carries
	# NIGHT LIGHTS, and F5 in play rewrites it.
	'WIPEOUT_NIGHT_LIGHTS': '0',
	# NATIVE resolution: never the save's SCREEN RESOLUTION. The author, watching runs
	# on the MSI at 240p and 480p (17 Oct): "set the resolution setting to
	# native instead of 480p". A recipe may ask for SSAA (3, 4 - the flicker
	# gate's references) but not for less than native (run(), below).
	'WIPEOUT_RES': '0',
	# UNCAPPED unless a recipe says otherwise: since 7 Oct the save carries a
	# FRAME RATE, and a capped run reads every frame at the cap - an in-run
	# cost A/B on 10 Oct read 16.6 ms in both halves and measured nothing.
	'WIPEOUT_FRAME_CAP': '0',
}

# The ASSISTS off unless a recipe says otherwise: since 17 Oct the author's save has
# them all on, and a slipstream or a fair AI changes the race. Passed only to a
# binary that knows them (one built before them would reject the names as
# unrecognised - and does not read those save fields anyway).
ASSISTS_OFF = {
	'WIPEOUT_EASY_START': '0',
	'WIPEOUT_REWIND': '0',
	'WIPEOUT_AI_FAIR': '0',
	'WIPEOUT_SLIPSTREAM': '0',
	'WIPEOUT_GHOST': '0',
}
_knows_assists = {}

# Later settings pinned off the same way, each only for a binary that knows
# its name: PLACE MARKERS (18 Oct) draws over the frame.
PINS_IF_KNOWN = {
	'WIPEOUT_PLACE_MARKERS': '0',
	# DYNAMIC SHARPEN (19 Nov): off, whatever the save's trial row says.
	'WIPEOUT_DYNAMIC_UP': '0',
	# PHOSPHOR TRAILS (18 Nov): off, or the save's row streaks every capture.
	'WIPEOUT_RPP_PERSIST': '0',
	# 2097 TRACK (24 Oct): off, so a recipe races the circuit it names.
	'WIPEOUT_XL_TRACK': '0',
	# WIP3OUT (1 Nov): off, likewise.
	'WIPEOUT_WO3_TRACK': '0',
	'WIPEOUT_WEAPON_BANK': '0',
	# TRACK MAP (15 Nov): off, it draws over the frame.
	'WIPEOUT_TRACK_MAP': '0',
	# PILOT PACE (18 Nov): honest, whatever the save says.
	'WIPEOUT_PILOT_PACE': '0',
	# MENU STYLE (14 Nov): the 1995 menus, whatever the save says.
	'WIPEOUT_MENU_STYLE': '0',
	'WIPEOUT_BILLBOARD_CAM': '0',
	# DYNAMIC RES (22 Oct): off, so a capture's scene size is the row's.
	'WIPEOUT_DYNAMIC_RES': '0',
	'WIPEOUT_WEATHER': '0',
	# DISPLAY CALIBRATION (18 Oct): neutral, so the author's own setting never
	# leaks into a recipe.
	'WIPEOUT_CAL_BLACK': '10',
	'WIPEOUT_CAL_PEAK': '0',
	# VECTOR LOOK (23 Oct, VECTREX.md): off unless a recipe asks for it.
	'WIPEOUT_VECTOR': '0',
	# VECTOR HUD (14 Nov): amber unless a recipe asks for green.
	'WIPEOUT_VECTOR_HUD': '0',
	# RESOLUTION (9 Nov): the desktop's unless a recipe asks.
	'WIPEOUT_OUTPUT_RES': '0',
}
_knows = {}


def knows(binary, name):
	if (binary, name) not in _knows:
		try:
			with open(binary, 'rb') as f:
				# The whole name: WIPEOUT_VECTOR_HUD is the start of an older
				# binary's WIPEOUT_VECTOR_HUD_SCENE (14 Nov).
				_knows[(binary, name)] = (name.encode() + b'\0') in f.read()
		except OSError:
			_knows[(binary, name)] = False
	return _knows[(binary, name)]


def knows_assists(binary):
	if binary not in _knows_assists:
		try:
			with open(binary, 'rb') as f:
				_knows_assists[binary] = b'WIPEOUT_EASY_START' in f.read()
		except OSError:
			_knows_assists[binary] = False
	return _knows_assists[binary]


def shot_list(times):
	"""Each time a millisecond early, so a shot fires on exactly the frame it
	names: a time that is an exact multiple of the tick can land a frame late
	by rounding and share a frame with the next shot."""
	ts = [max(t - 0.001, 0.0005) for t in times]
	return ','.join('%.4f' % t for t in ts), [int(t * 100.0) for t in ts]


# WHICH SCREEN A RUN GOES ON is the author's to say, and he changes it - the laptop
# one hour ("I need the MSI screen back"), the MSI fullscreen the next ("please
# do all work fs on the msi"). So it is ONE WORD in test/screen.txt, read when
# each run starts, by every session working in this checkout and by
# test/fast.py: `msi` (fullscreen at the MSI's own mode) or `laptop` (the
# built-in screen, windowed, 1280x720). It wins over a recipe's own display
# settings - a script written on the other day must not overrule him. Not
# tracked by git: it is a preference of the moment, not part of the tool.
SCREEN_FILE = os.path.join(REPO, 'test', 'screen.txt')
SCREENS = {
	'laptop': {'WIPEOUT_DISPLAY': 'builtin'},
	'msi': {'WIPEOUT_DISPLAY': 'MAG', 'WIPEOUT_FULLSCREEN': '1', 'WIPEOUT_WINDOW': '0',
	        'SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS': '0'},
}


def screen():
	try:
		word = open(SCREEN_FILE).read().split()[0].lower()
	except (OSError, IndexError):
		return 'laptop'
	return word if word in SCREENS else 'laptop'


def screen_env():
	return SCREENS[screen()]


# AT MOST FOUR GAMES AT ONCE, WHATEVER CALLS THIS (the author, 20 Nov: dozens of copies
# froze the machine and forced two hard restarts; the M5 copes with 4-6, so 4 is
# the cap). A slot is an flock on one of MAX_GAMES files, held for the run, so
# the cap holds across separate Python processes and shell loops, not only
# threads in one script. A caller asking for more parallel runs simply waits.
MAX_GAMES = int(os.environ.get('WIPEOUT_HARNESS_MAX_GAMES', '4'))   # The author may raise it for a batch
SLOT_DIR = '/tmp/wipeout-harness-slots'

import contextlib, fcntl

@contextlib.contextmanager
def game_slot():
	os.makedirs(SLOT_DIR, exist_ok=True)
	while True:
		for i in range(MAX_GAMES):
			fd = os.open(os.path.join(SLOT_DIR, 'slot%d' % i), os.O_CREAT | os.O_RDWR)
			try:
				fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
			except OSError:
				os.close(fd)
				continue
			try:
				yield
			finally:
				fcntl.flock(fd, fcntl.LOCK_UN)
				os.close(fd)
			return
		time.sleep(1.0)

def run(out, tag, env_over, times, tick, quit_after=None, binary=BIN, screen_word=None, headless=0):
	# Absolute: the game writes shots relative to ITS working directory, and a
	# directory that does not exist there swallows every shot silently.
	out = os.path.abspath(out)
	os.makedirs(out, exist_ok=True)
	env = {k: v for k, v in os.environ.items() if not k.startswith('WIPEOUT_')}
	env.update(BASE)
	if knows_assists(binary):
		env.update(ASSISTS_OFF)
	env.update({k: v for k, v in PINS_IF_KNOWN.items() if knows(binary, k)})
	# The showcase reels show the MODERN menus (pause, results), as the game
	# does: the 1995 menus are parked (15 Nov) and stay only as this harness's
	# pin, for the fast suite's menu walk and identity.
	if os.path.basename(sys.argv[0]).startswith('showcase') and knows(binary, 'WIPEOUT_MENU_STYLE'):
		env['WIPEOUT_MENU_STYLE'] = '1'
	# A background app never takes the author's focus (2 Oct, at his request).
	env['SDL_MAC_BACKGROUND_APP'] = '1'
	env['WIPEOUT_FIXED_DT'] = '%.7f' % tick
	env.update({k: str(v) for k, v in env_over.items()})
	# HEADLESS (20 Nov): after GO draw one frame in `headless` and every frame
	# a shot falls on; the simulation is untouched (standings identical line
	# for line, normal against headless). For sweeps that read results, never
	# for anything timed: a timedemo measures the drawing it would skip.
	if headless and knows(binary, 'WIPEOUT_HEADLESS'):
		env['WIPEOUT_HEADLESS'] = str(headless)
	# The author's screen of the moment over anything the recipe said about it (on
	# the laptop a recipe's own drawable size stands; fullscreen has none).
	# screen_word names one outright, for a tool the author runs himself (the
	# showcase reel, which he asked for on the MSI).
	word = screen_word if screen_word in SCREENS else screen()
	drop = ['WIPEOUT_DISPLAY', 'WIPEOUT_FULLSCREEN', 'SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS']
	if word == 'msi':
		drop.append('WIPEOUT_WINDOW')
	for k in drop:
		env.pop(k, None)
	env.update(SCREENS[word])
	# On the MSI never the panel's own 2560x1440 (the author, 15 Nov: "no 1440 runs.
	# 1080 or 720 only!!"): 1920x1080 unless the recipe asked for 1280x720 or
	# smaller (WIPEOUT_OUTPUT_RES 1-4). A recipe's 0 (the desktop's mode) and
	# a forced WIPEOUT_OUTPUT_SIZE are overruled.
	if word == 'msi' and knows(binary, 'WIPEOUT_OUTPUT_RES'):
		env.pop('WIPEOUT_OUTPUT_SIZE', None)
		if env.get('WIPEOUT_OUTPUT_RES') not in ('1', '2', '3', '4'):
			env['WIPEOUT_OUTPUT_RES'] = '1'
	if env.get('WIPEOUT_RES') in ('1', '2'):
		env['WIPEOUT_RES'] = '0'   # 240p and 480p: native instead (BASE)
	shots, names = shot_list(times)
	env['WIPEOUT_SHOTS'] = shots
	env['WIPEOUT_SHOT_DIR'] = out
	env['WIPEOUT_TAG'] = tag
	if quit_after is not None:
		env['WIPEOUT_QUIT'] = '%.3f' % quit_after
	log = os.path.join(out, tag + '.log')
	t0 = time.time()
	with open(log, 'w') as f:
		f.write('# ' + ' '.join('%s=%s' % (k, env[k]) for k in sorted(env)
			if k.startswith('WIPEOUT_') and k != 'WIPEOUT_SHOTS') + '\n')
		f.flush()
		# caffeinate: a run on a sleeping display hangs in the swap forever.
		with game_slot():
			p = subprocess.run(['caffeinate', '-dimsu', binary], env=env, stdout=f,
				stderr=subprocess.STDOUT, cwd=REPO)
	dt = time.time() - t0
	text = open(log, errors="replace").read()
	bad = []
	if 'unrecognised variable' in text:
		bad.append('unrecognised variable')
	missing = [n for n in names if not os.path.exists(os.path.join(out, '%s-%04d.png' % (tag, n)))]
	if missing:
		bad.append('%d shots missing (first %s)' % (len(missing), missing[:3]))
	print('%-28s exit %d  %5.1fs  %s' % (tag, p.returncode, dt, 'OK' if not bad else 'FAIL: ' + '; '.join(bad)), flush=True)
	return not bad
