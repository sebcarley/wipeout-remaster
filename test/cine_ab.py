"""THE CINEMATIC COST RECIPE (CINEMATIC_FPS.md, 24 Oct): one CINEMATIC race on
the laptop screen with the GPU stage table, SPATIAL at PERFORMANCE, Release,
vsync off, the race timedemo's field (held in fourth, no mayhem), optionally
an in-run A/B of one feature (WIPEOUT_AB_FRAMES=30, the table split by half).

	python3 test/cine_ab.py OUT TAG CIRCUIT SUN AB [K=V ...]

CIRCUIT 0 Altima .. 6 Firestar; SUN 0 morning, 1 noon, 2 evening, 3 night
(this line had 0 and 1 swapped until 19 Nov, and the plan's tables with it);
AB a WIPEOUT_AB name or '' for the plain table. QUIT=s in the environment
sets the race's length (75 s). Reads the stage table out of OUT/TAG.log:
the "work (less the overlap)" line and each stage's on / off / delta."""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import timedemo_race as td
from harness import run
out, tag, circuit, sun, ab = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
extra = dict(a.split('=', 1) for a in sys.argv[6:])
env = dict(td.PHOTOREAL)
env.update({
	'WIPEOUT_REMASTER': 2, 'WIPEOUT_SUN': sun, 'WIPEOUT_VECTOR': 0, 'WIPEOUT_RENDER_SCALE': 2,
	'WIPEOUT_CIRCUIT': circuit, 'WIPEOUT_CLASS': 0, 'WIPEOUT_PILOT': 0,
	'WIPEOUT_RACE_TYPE': 1, 'WIPEOUT_AUTO_DRIVE': 1, 'WIPEOUT_AUTOPILOT_PRO': 1, 'WIPEOUT_HOLD_RANK': 4,
	'WIPEOUT_MAYHEM': 0, 'WIPEOUT_AI_DIFFICULTY': 1, 'WIPEOUT_AI_WEAPONS': 0, 'WIPEOUT_EXTRA_WEAPONS': 1,
	'WIPEOUT_HULL_FIX': 1, 'WIPEOUT_BILLBOARD_CAM': 1, 'WIPEOUT_PLACE_MARKERS': 1,
	'WIPEOUT_KEYS': 'go+2:view', 'WIPEOUT_DRAW_STATS': 1, 'WIPEOUT_NO_VSYNC': 1, 'WIPEOUT_MUTE': 1,
	'WIPEOUT_WINDOW': '1710x1041', 'WIPEOUT_GPU_PASSES': 1,
	'WIPEOUT_FRAME_LOG': os.path.join(os.path.abspath(out), tag + '.csv'), 'WIPEOUT_TIMEOUT': 400,
})
if ab:
	env['WIPEOUT_AB'] = ab; env['WIPEOUT_AB_FRAMES'] = 30
env.update(extra)
t0 = time.time()
run(out, tag, env, [], 1.0 / 60.0, quit_after=float(os.environ.get('QUIT', '75')), binary=os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'build-xcode/Debug/wipeout'))
print('wall %.0f s' % (time.time() - t0))
