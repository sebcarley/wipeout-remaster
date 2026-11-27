#!/usr/bin/env python3
"""Set the game's data up from what the user put in assets/.

    python3 tools/setup_assets.py                 do everything that is not done
    python3 tools/setup_assets.py --check         report only
    python3 tools/setup_assets.py --no-materials  do not download the CC0 material sets
    python3 tools/setup_assets.py --force         redo games that are already set up

assets/README.md says what goes where. This copies assets/wipeout/ to
./wipeout/, reads any PlayStation disc image (.cue) found under assets/ and
runs the right extractor for it (test/extract2097.py; test/extract3.py and
test/wo3voices.py), converts a WipEout 3 HUD texture dump (test/wo3hud.py)
and fetches the material sets (tools/fetch-content.py). A disc is recognised
by what is on it, not by its folder or file name. Nothing under assets/ is
written to. Standard library only.
"""
import argparse, os, shutil, subprocess, sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'test'))
import extract2097 as disc_tools  # noqa: E402


def has(root, *parts):
	return os.path.exists(os.path.join(root, *parts))


def ready_wipeout(root):
	d = os.path.join(root, 'wipeout')
	return has(d, 'common', 'allsh.prm') and has(d, 'textures') and has(d, 'track01')


def ready_2097(root):
	d = os.path.join(root, 'wipeout2097')
	return has(d, 'common', 'terry.prm') and has(d, 'track01', 'track.trs')


def ready_wo3(root):
	d = os.path.join(root, 'wipeout3')
	return has(d, 'track01') and has(d, 'common')


def find_cues(assets):
	out = []
	for base, dirs, names in os.walk(assets, followlinks=True):
		out += [os.path.join(base, n) for n in sorted(names) if n.lower().endswith('.cue')]
	return out


def identify(cue):
	"""'2097', 'wo3', 'wipeout' (a 1995 disc: not usable as it is) or None."""
	try:
		disc = disc_tools.Disc(disc_tools.data_track(cue))
	except SystemExit as e:
		print('  %s: %s' % (os.path.basename(cue), e))
		return None
	tops = set(p.split('/')[1].upper() for p in disc.files if p.count('/') > 1)
	if 'WIPEOUT3' in tops:
		return 'wo3'
	if 'WIPEOUT2' in tops:
		return '2097'
	if 'WIPEOUT' in tops:
		return 'wipeout'
	return None


def run(args):
	print('  $ ' + ' '.join(os.path.relpath(a, REPO) if os.path.isabs(a) and a.startswith(REPO) else a for a in args[1:]), flush=True)
	return subprocess.run(args, cwd=REPO).returncode == 0


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument('--check', action='store_true', help='report what is ready and stop')
	ap.add_argument('--no-materials', action='store_true', help='do not download the CC0 material sets')
	ap.add_argument('--force', action='store_true', help='redo games that are already set up')
	ap.add_argument('--assets', default=os.path.join(REPO, 'assets'), help='the folder the user filled (default assets/)')
	ap.add_argument('--root', default=REPO, help='where the game folders are written (default the repository)')
	a = ap.parse_args()
	assets, root = os.path.abspath(a.assets), os.path.abspath(a.root)
	py = sys.executable

	if not a.check:
		# 1. The 1995 game: a folder, copied as it is.
		src = os.path.join(assets, 'wipeout')
		if ready_wipeout(root) and not a.force:
			print('WipEout: already set up.')
		elif has(src, 'common') and has(src, 'textures'):
			print('WipEout: copying assets/wipeout/ ...')
			shutil.copytree(src, os.path.join(root, 'wipeout'), dirs_exist_ok=True,
				ignore=shutil.ignore_patterns('PUT_FILES_HERE.txt', '.DS_Store'))
		else:
			print('WipEout: nothing usable in assets/wipeout/ (it needs common/, textures/ and the track folders).')

		# 2. Disc images, recognised by their contents.
		cues = find_cues(assets)
		if cues:
			print('Disc images found: %d' % len(cues))
		done = set()
		for cue in cues:
			kind = identify(cue)
			name = os.path.basename(cue)
			if kind == '2097' and kind not in done:
				done.add(kind)
				if ready_2097(root) and not a.force:
					print('WipEout 2097: already set up.')
				else:
					print('WipEout 2097: reading %s (about a minute: the music is converted) ...' % name)
					run([py, os.path.join(REPO, 'test', 'extract2097.py'), cue, '--out', os.path.join(root, 'wipeout2097')])
			elif kind == 'wo3' and kind not in done:
				done.add(kind)
				out = os.path.join(root, 'wipeout3')
				if ready_wo3(root) and not a.force:
					print('WipEout 3: already set up.')
				else:
					print('WipEout 3: reading %s (about a minute) ...' % name)
					ok = run([py, os.path.join(REPO, 'test', 'extract3.py'), cue, '--out', out])
					ok = ok and run([py, os.path.join(REPO, 'test', 'extract3.py'), '--name', '--out', out])
					ok and run([py, os.path.join(REPO, 'test', 'wo3voices.py'), cue, out])
			elif kind == 'wipeout':
				print('  %s is a 1995 WipEout disc. The game cannot read that disc directly: it needs the prepared data folder in assets/wipeout/ (see assets/README.md).' % name)
			elif kind is None:
				print('  %s: not a WipEout 2097 or WipEout 3 disc; left alone.' % name)

		# 3. WipEout 3's HUD, from an emulator's texture dump.
		dump = os.path.join(assets, 'wipeout3-hud')
		pngs = [n for n in os.listdir(dump)] if os.path.isdir(dump) else []
		if any(n.lower().endswith('.png') for n in pngs):
			if has(root, 'wipeout3', 'hud') and os.listdir(os.path.join(root, 'wipeout3', 'hud')) and not a.force:
				print("WipEout 3's HUD: already set up.")
			elif ready_wo3(root):
				print("WipEout 3's HUD: converting the texture dump ...")
				run([py, os.path.join(REPO, 'test', 'wo3hud.py'), dump, os.path.join(root, 'wipeout3')])

		# 4. The CC0 material sets.
		if not a.no_materials:
			print('Materials: fetching anything missing into content/ (about 600 MB the first time) ...')
			run([py, os.path.join(REPO, 'tools', 'fetch-content.py')])

	# The report.
	hud = has(root, 'wipeout3', 'hud') and bool(os.listdir(os.path.join(root, 'wipeout3', 'hud')))
	mats = os.path.isdir(os.path.join(REPO, 'content', 'materials')) and bool(os.listdir(os.path.join(REPO, 'content', 'materials')))
	rows = [
		('WipEout (1995)', ready_wipeout(root), 'REQUIRED: put the data folder in assets/wipeout/'),
		('  its music', has(root, 'wipeout', 'music', 'track01.qoa'), 'optional: music/track01.qoa onward'),
		('  its intro film', has(root, 'wipeout', 'intro.mpeg'), 'optional: intro.mpeg'),
		('WipEout 2097', ready_2097(root), 'optional: put the disc image (.cue and .bin) in assets/wipeout2097/'),
		('WipEout 3', ready_wo3(root), 'optional: put the disc image (.cue and .bin) in assets/wipeout3/'),
		("  its announcer", has(root, 'wipeout3', 'sound'), 'comes with the WipEout 3 disc'),
		("  its own HUD", hud, 'optional: put a DuckStation texture dump in assets/wipeout3-hud/'),
		('Remaster materials', mats, 'optional: run without --no-materials to download them'),
	]
	print('\n%-20s %s' % ('', 'STATUS'))
	for name, ok, hint in rows:
		print('%-20s %s' % (name, 'ready' if ok else 'missing - ' + hint))
	if not ready_wipeout(root):
		sys.exit('\nThe game cannot start without the 1995 WipEout data. See assets/README.md.')
	print('\nReady. Build and run the game (README.md).')


if __name__ == '__main__':
	main()
