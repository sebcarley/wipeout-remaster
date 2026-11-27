#!/usr/bin/env python3
"""The FAST SUITE: the gates every change has to pass, in about two minutes.

The author, 15 Oct: "avoid excessive GATES runs ... We need an efficient test suite".
The full gates (clipping, flicker, the soak) stay for changes that can move
them; this is what runs after every change, and it is three races of the new
binary - two more of the baseline the first time, cached after that:

  look   Metal, one race through every look on keys: CLASSIC at noon, F1 to
         REMASTER, F3 twice to NIGHT, F1 to CINEMATIC. The CLASSIC and
         REMASTER frames must be byte-identical to the baseline's; the
         CINEMATIC frame is reported, never failed - it is what is changing.
  gl     the GL arm, byte-identical to the baseline's.
  cine   Metal, CINEMATIC from the grid, noon then night - the frames to look
         at, and the standings, which must equal the look race's.

Every race fires a rocket and takes an incoming missile under
WIPEOUT_WEAPON_DEBUG, and the standings lines must be identical between the
baseline and the new binary, between GL and Metal, and between CINEMATIC and
the look race: the camera and every effect feed rendering and sound only.

  --validate  a fourth race under the Metal validation layer: CINEMATIC at
              night with FXAA and SPATIAL. Slower; run it when a pass,
              pipeline or binding changed.

	python3 test/fast.py --base /path/to/baseline-binary [--msi] [--validate] [--env K=V ...]

The baseline's races are cached by the binary's hash, so a session builds its
baseline once (a copy of HEAD's binary) and pays only for the new one after.
A REMASTER or CLASSIC frame that differs by at most 2 levels on at most 0.002%
of its pixels is NEAR - a grown shader's codegen moved a rounding (CINEMATIC
session 1 saw 1-3 pixels at one level) - and passes with the numbers shown.

Exit status 0 when everything passes. Standard library only.
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from harness import run, REPO, BIN, BASE, screen
import pngcmp

# On the MSI, fullscreen at its own mode (the author, 15 Oct: "use the MSI FS at
# 1080 at 240 Hz for this session's work"); the harness's default otherwise -
# the laptop's screen, windowed, 1280x720.
MSI = {'WIPEOUT_DISPLAY': 'MAG', 'WIPEOUT_FULLSCREEN': '1', 'WIPEOUT_WINDOW': '0',
       'SDL_VIDEO_MINIMIZE_ON_FOCUS_LOSS': '0'}

TICK = 0.05
SCREEN_WORD = None   # --laptop: the laptop whatever test/screen.txt says
QUIT = 24.0
# The race every run shares: the chase camera (so the ships and the camera are
# in shot), a rocket fired and a missile incoming, the standings every two
# seconds of the lap clock.
COMMON = {
	'WIPEOUT_KEYS': 'go+0.5:view',
	'WIPEOUT_FIRE_AT': '3.0:3',
	'WIPEOUT_INCOMING_AT': '6.0:2',
	'WIPEOUT_WEAPON_DEBUG': '1',
	'WIPEOUT_HULL_FIX': '0',
	'WIPEOUT_AA': '0',
}
RACES = {
	# Name: (environment, shot times, which shots are the gate's).
	'look': ({'WIPEOUT_REMASTER': '0', 'WIPEOUT_SUN': '1',
	          'WIPEOUT_KEYS': 'go+0.5:view,go+4:remaster,go+7:sun,go+7.6:sun,go+11:remaster'},
	         [3.0, 6.5, 10.0, 13.5], {3.0: 'CLASSIC noon', 6.5: 'REMASTER noon', 10.0: 'REMASTER night', 13.5: 'CINEMATIC night'}),
	'gl': ({'WIPEOUT_RENDERER': '0'}, [3.0, 10.0], {3.0: 'GL', 10.0: 'GL'}),
	'cine': ({'WIPEOUT_REMASTER': '2', 'WIPEOUT_SUN': '1', 'WIPEOUT_KEYS': 'go+0.5:view,go+7:sun,go+7.6:sun'},
	         [5.0, 10.0], {5.0: 'CINEMATIC noon', 10.0: 'CINEMATIC night'}),
}
GATED = {'look': (3.0, 6.5, 10.0), 'gl': (3.0, 10.0)}


def sha(path):
	h = hashlib.sha1()
	with open(path, 'rb') as f:
		for b in iter(lambda: f.read(1 << 20), b''):
			h.update(b)
	return h.hexdigest()[:12]


def standings(log):
	return [l.strip() for l in open(log) if l.startswith('weapons: t=') and 'standings' in l]


def shot_path(out, tag, t):
	return os.path.join(out, '%s-%04d.png' % (tag, int((t - 0.001) * 100.0)))


def race(out, tag, name, binary, circuit, msi, extra=None):
	env, times, _ = RACES[name]
	e = dict(COMMON)
	e.update(env)
	e['WIPEOUT_CIRCUIT'] = str(circuit)
	if msi:
		e.update(MSI)
	if extra:
		e.update(extra)
	ok = run(out, tag, e, times, TICK, quit_after=QUIT, binary=binary, screen_word=SCREEN_WORD)
	log = open(os.path.join(out, tag + '.log')).read()
	size = re.findall(r'metal: scalers \S+ -> (\d+x\d+)', log)
	return ok, (size[-1] if size else '?')


def diff_stats(a, b):
	"""(pixels differing, max level, mean over differing) between two PNGs."""
	wa, ha, ca, pa = pngcmp.load(a)
	wb, hb, cb, pb = pngcmp.load(b)
	if (wa, ha) != (wb, hb):
		return None
	n = wa * ha
	diff = 0
	mx = 0
	tot = 0
	for i in range(n):
		oa, ob = i * ca, i * cb
		d = max(abs(pa[oa] - pb[ob]), abs(pa[oa + 1] - pb[ob + 1]), abs(pa[oa + 2] - pb[ob + 2]))
		if d:
			diff += 1
			tot += d
			if d > mx:
				mx = d
	return diff, n, mx, (tot / diff if diff else 0.0)


def compare(a, b):
	if open(a, 'rb').read() == open(b, 'rb').read():
		return 'IDENTICAL', ''
	s = diff_stats(a, b)
	if s is None:
		return 'DIFFER', 'sizes differ'
	diff, n, mx, mean = s
	if diff == 0:
		return 'IDENTICAL', '(pixels equal, files not)'
	note = '%d px (%.4f%%), max %d, mean %.1f' % (diff, 100.0 * diff / n, mx, mean)
	if mx <= 2 and diff <= n * 0.00002:
		return 'NEAR', note
	return 'DIFFER', note


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('--base', help='the baseline binary (a copy of HEAD\'s); identity is skipped without it')
	ap.add_argument('--new', default=BIN)
	ap.add_argument('--out', default=None)
	ap.add_argument('--msi', action='store_true', help='fullscreen on the MSI at its own mode (the default when test/screen.txt says msi)')
	ap.add_argument('--laptop', action='store_true', help='the laptop screen, windowed, whatever test/screen.txt says')
	ap.add_argument('--circuit', type=int, default=4)
	ap.add_argument('--validate', action='store_true')
	ap.add_argument('--env', action='append', default=[], metavar='K=V',
	                help='set on the new binary\'s races only - to switch a deliberate change off and prove the rest identical')
	ap.add_argument('--cache', default=os.path.join(os.environ.get('TMPDIR', '/tmp'), 'wipeout-fastcache'))
	a = ap.parse_args()
	# The screen is test/screen.txt's (harness.screen) whatever --msi says, so
	# the baseline's cache key follows what actually runs.
	if not a.laptop and a.msi != (screen() == 'msi'):
		print('fast: test/screen.txt says %s - running there' % screen(), flush=True)
	a.msi = screen() == 'msi'
	global SCREEN_WORD
	if a.laptop:
		a.msi = False
		SCREEN_WORD = 'laptop'
	# The harness runs the game from the repo root, so a relative path given
	# here would not be found there - every race "failed" in no time at all.
	a.new = os.path.abspath(a.new)
	if a.base:
		a.base = os.path.abspath(a.base)

	out = os.path.abspath(a.out or os.path.join(os.environ.get('TMPDIR', '/tmp'), 'wipeout-fast', time.strftime('%Y%m%d-%H%M%S')))
	os.makedirs(out, exist_ok=True)
	t0 = time.time()
	lines = []
	fails = 0

	def say(s):
		print(s, flush=True)
		lines.append(s)

	# The baseline's cache key: the recipe, the harness's own defaults and
	# The author's save.dat as it is now - he plays between runs, and a cache taken
	# before he did failed every frame and standing (17 Oct).
	save_sha = sha(os.path.join(REPO, 'save.dat')) if os.path.exists(os.path.join(REPO, 'save.dat')) else '-'
	recipe = hashlib.sha1(json.dumps([COMMON, RACES, TICK, QUIT, a.circuit, a.msi, BASE, save_sha], sort_keys=True).encode()).hexdigest()[:8]
	base_dir = None
	if a.base:
		base_dir = os.path.join(a.cache, '%s-%s' % (sha(a.base), recipe))
		os.makedirs(base_dir, exist_ok=True)
		for name in ('look', 'gl'):
			if not os.path.exists(os.path.join(base_dir, name + '.done')):
				ok, size = race(base_dir, name, name, a.base, a.circuit, a.msi)
				if not ok:
					say('FAIL  baseline %s race failed' % name)
					fails += 1
				open(os.path.join(base_dir, name + '.done'), 'w').write(size)
			else:
				print('baseline %s: cached (%s)' % (name, base_dir), flush=True)

	sizes = {}
	extra = dict(kv.split('=', 1) for kv in a.env)
	for name in ('look', 'gl', 'cine'):
		ok, sizes[name] = race(out, name, name, a.new, a.circuit, a.msi, extra)
		if not ok:
			say('FAIL  %s race failed' % name)
			fails += 1

	# Identity against the baseline.
	if base_dir:
		for name, gated in GATED.items():
			for t in gated:
				label = RACES[name][2][t]
				pa, pb = shot_path(base_dir, name, t), shot_path(out, name, t)
				if not (os.path.exists(pa) and os.path.exists(pb)):
					say('FAIL  %-16s GO+%-5s missing shot' % (label, t))
					fails += 1
					continue
				verdict, note = compare(pa, pb)
				if verdict == 'DIFFER':
					fails += 1
				say('%-5s %-16s GO+%-5s %s %s' % ('PASS' if verdict != 'DIFFER' else 'FAIL', label, t, verdict, note))
		# The CINEMATIC frame: reported, never failed.
		pa, pb = shot_path(base_dir, 'look', 13.5), shot_path(out, 'look', 13.5)
		if os.path.exists(pa) and os.path.exists(pb):
			verdict, note = compare(pa, pb)
			say('info  %-16s GO+%-5s %s %s' % ('CINEMATIC night', 13.5, verdict, note))

	# Standings.
	def check(label, la, lb):
		if not la or not lb:
			say('FAIL  standings %-28s no lines (%d / %d)' % (label, len(la), len(lb)))
			return 1
		if la != lb:
			first = next((i for i in range(min(len(la), len(lb))) if la[i] != lb[i]), min(len(la), len(lb)))
			say('FAIL  standings %-28s differ from line %d of %d' % (label, first + 1, max(len(la), len(lb))))
			return 1
		say('PASS  standings %-28s %d lines identical' % (label, len(la)))
		return 0

	new_look = standings(os.path.join(out, 'look.log'))
	fails += check('CINEMATIC against the looks', new_look, standings(os.path.join(out, 'cine.log')))
	fails += check('GL against Metal', new_look, standings(os.path.join(out, 'gl.log')))
	if base_dir:
		fails += check('against the baseline', standings(os.path.join(base_dir, 'look.log')), new_look)

	if a.validate:
		e = {'MTL_DEBUG_LAYER': '1', 'WIPEOUT_REMASTER': '2', 'WIPEOUT_SUN': '3', 'WIPEOUT_AA': '1', 'WIPEOUT_RECON': '2'}
		if a.msi:
			e.update(MSI)
		e.update({k: v for k, v in COMMON.items() if k not in e})
		e['WIPEOUT_CIRCUIT'] = str(a.circuit)
		# --env reaches this race too (17 Nov): without it, a validation asked
		# for under the vector look ran plain CINEMATIC.
		e.update(extra)
		ok = run(out, 'validate', e, [5.0], TICK, quit_after=10.0, binary=a.new, screen_word=SCREEN_WORD)
		log = open(os.path.join(out, 'validate.log')).read()
		bad = [l for l in log.splitlines() if re.search(r'validateFunctionArguments|failed assertion|MTLDebug|-\[MTL\w+ \w+.*error', l)]
		if bad or not ok:
			fails += 1
			say('FAIL  validation  %s' % (bad[0][:160] if bad else 'the race failed'))
		else:
			say('PASS  validation  clean (CINEMATIC night, FXAA, SPATIAL)')

	say('%s  %d failure(s), %.0f s, frames %s, out %s' % ('PASS' if fails == 0 else 'FAIL', fails, time.time() - t0,
		'/'.join(sorted(set(v for v in sizes.values() if v != '?'))) or '?', out))
	open(os.path.join(out, 'summary.txt'), 'w').write('\n'.join(lines) + '\n')
	sys.exit(0 if fails == 0 else 1)


if __name__ == '__main__':
	main()
