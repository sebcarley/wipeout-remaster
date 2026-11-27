#!/usr/bin/env python3
"""MOVIE EXPORT (27 Nov): the game renders a race or its replay to an HEVC movie
with its own sound, frame-perfect at any frame rate (src/movie.h).

Not a screen recording. The whole game runs on the movie's clock, one movie
frame per frame drawn, however long a frame takes, so a 120 fps movie of the
CINEMATIC look supersampled at twice the size plays without a dropped frame.
The sound is mixed in game time and never reaches the speakers.

    python3 test/movie.py silverstream-replay.mov --circuit 5 --replay
    python3 test/movie.py rainbow.mov --circuit 2 --look rainbowpp --seconds 40

Writes <out> (the master: HEVC at --fps, --mbps) and, unless --no-share, a
60 fps copy at about 10 Mbit/s beside it (<out>-share.mov) for sending: in
WhatsApp, attach it as a Document to keep the full 1080p.

--replay races --live seconds unseen (drawn one frame in four), then exports the
replay director's film of them. Without it, the race itself from GO in the chase
view. The quality defaults are the best the game draws: CINEMATIC, PHOTO FINISH,
scene at full size (--ssaa 1 to supersample 2x, about four times slower).
"""
import argparse, os, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import harness

LOOKS = {
	'cinematic': {},
	'rainbowpp': {'WIPEOUT_VECTOR': 1, 'WIPEOUT_VECTOR_PALETTE': 4 | 64 | 128},
	'rainbow': {'WIPEOUT_VECTOR': 1, 'WIPEOUT_VECTOR_PALETTE': 4},
}
SUNS = {'morning': 0, 'noon': 1, 'evening': 2, 'night': 3}


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument('out', help='the movie to write (.mov)')
	ap.add_argument('--circuit', type=int, default=4, help='WipEout circuit 0-6 (0 Altima, 2 Terramax, 4 Arridos, 5 Silverstream)')
	ap.add_argument('--wo3', type=int, default=0, help='a WipEout 3 circuit 1-8 instead')
	ap.add_argument('--xl', type=int, default=0, help='a 2097 circuit 1-8 instead')
	ap.add_argument('--cls', type=int, default=1, help='0 Venom, 1 Rapier, 2 Phantom, 3 Venom+')
	ap.add_argument('--sun', default='noon', choices=SUNS)
	ap.add_argument('--look', default='cinematic', choices=LOOKS)
	ap.add_argument('--replay', action='store_true', help='export the replay of the race')
	ap.add_argument('--live', type=float, default=30.0, help='seconds of race before the replay')
	ap.add_argument('--seconds', type=float, default=30.0, help='at most this long (0: the whole replay)')
	ap.add_argument('--at', type=float, default=0.0, help='without --replay: seconds after GO to start')
	ap.add_argument('--fps', type=int, default=120)
	ap.add_argument('--size', default='1920x1080')
	ap.add_argument('--mbps', type=float, default=80.0)
	ap.add_argument('--ssaa', type=int, default=0, help='1: draw at twice the size and filter down (about four times slower)')
	ap.add_argument('--seed', type=int, default=7)
	ap.add_argument('--no-share', action='store_true')
	ap.add_argument('--set', action='append', default=[], help='K=V: any other WIPEOUT_ setting')
	a = ap.parse_args()

	out = os.path.abspath(a.out)
	base = out[:-4] if out.endswith('.mov') else out
	logs = base + '-logs'
	env = {
		'WIPEOUT_MOVIE': out, 'WIPEOUT_MOVIE_FPS': a.fps, 'WIPEOUT_MOVIE_SIZE': a.size,
		'WIPEOUT_MOVIE_MBPS': a.mbps,
		'WIPEOUT_MUTE': 0,
		# The best the game draws: CINEMATIC, every extra, the scene at the
		# output's size, and (by default) supersampled 2x with filtered texels.
		'WIPEOUT_REMASTER': 2, 'WIPEOUT_VISUALS': 3, 'WIPEOUT_RECON': 0,
		'WIPEOUT_RES': 4 if a.ssaa else 0, 'WIPEOUT_ATLAS_LINEAR': 1 if a.ssaa else 0,
		'WIPEOUT_SUN': SUNS[a.sun], 'WIPEOUT_CLASS': a.cls, 'WIPEOUT_SEED': a.seed,
		'WIPEOUT_CIRCUIT': a.circuit, 'WIPEOUT_RACE_TYPE': 1,
		# A race worth watching: PILOT+ in the field, the rivals fighting.
		'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 3, 'WIPEOUT_PILOT_CHASE': 0.3,
		'WIPEOUT_HOLD_RANK': 4, 'WIPEOUT_AI_DIFFICULTY': 1, 'WIPEOUT_AI_WEAPONS': 1,
		'WIPEOUT_EXTRA_WEAPONS': 1, 'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_BILLBOARD_CAM': 1,
		'WIPEOUT_HUD_AUTOPILOT': 0, 'WIPEOUT_DRAW_STATS': 0, 'WIPEOUT_MENU_STYLE': 1,
		'WIPEOUT_TIMEOUT': 7200,
		**LOOKS[a.look],
	}
	if a.wo3:
		env['WIPEOUT_WO3_TRACK'] = a.wo3
	if a.xl:
		env['WIPEOUT_XL_TRACK'] = a.xl
	if a.replay:
		env.update({'WIPEOUT_MOVIE_FROM': 'replay', 'WIPEOUT_REPLAY_AT': a.live,
			'WIPEOUT_QUIT_AFTER_REPLAY': 2, 'WIPEOUT_KEYS': 'go+0.5:view',
			# The race before the replay is simulated, not watched: one frame in four.
			'WIPEOUT_HEADLESS': 4})
	else:
		env.update({'WIPEOUT_MOVIE_FROM': 'go', 'WIPEOUT_MOVIE_AT': a.at, 'WIPEOUT_KEYS': 'go+0.5:view'})
	if a.seconds > 0:
		env['WIPEOUT_MOVIE_SECONDS'] = a.seconds
	if not a.no_share:
		env['WIPEOUT_MOVIE_SHARE'] = base + '-share.mov'
	for kv in a.set:
		k, v = kv.split('=', 1)
		env[k if k.startswith('WIPEOUT_') else 'WIPEOUT_' + k] = v
	t0 = time.time()
	harness.run(logs, 'movie', env, [], 1.0 / a.fps, quit_after=3600 if a.replay else a.at + a.seconds + 20)
	log = open(os.path.join(logs, 'movie.log'), errors='replace').read()
	for line in log.splitlines():
		if line.startswith('movie:') and ('wrote' in line or 'FAILED' in line or 'cannot' in line):
			print(line)
	print('%.1f minutes' % ((time.time() - t0) / 60.0))


if __name__ == '__main__':
	main()
