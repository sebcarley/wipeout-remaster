#!/usr/bin/env python3
"""THE MASTER REEL: an arc from calm to violent and back, twelve replays in it.

The author, 15 Nov: "proceed through an arc of zen like slow zone / time trail
replays in snow or rain or night with chill ambient music through to violent
aggressive races with thumping techno beats in the day / night / rainbow+, at
rapier / phantom then slow it back down in the final few segments", then
"rewrite it ... to include more replays".

Twenty-four segments at 1280x720 and a 240 cap, fullscreen on the MSI, VISUALS
at RACE PACE, the new menus. Each segment names its own music track
(WIPEOUT_MUSIC), chosen by measured kick rate and loudness, not by ear.

	CALM       1-5: zen time trials and a zone run at VENOM in a blizzard,
	           rain, snow, night and mist, the director filming.
	BUILDING   6-11: RAPIER. Two races working the weapon bank for the HUDs
	           (2097's VFD with the track map, the beam HUD), and four
	           missile-cam replays.
	VIOLENT    12-21: MAYHEM at PHANTOM by day, night and in RAINBOW+: two
	           raced live, five raced and replayed, three missile-cam replays.
	DOWN       22-24: a zen trial, a vector zone run, and Altima's night alone.

TWELVE REPLAYS (7, 9-11, 13-15, 17-21). Each shows the rebuilt weapon cam -
chase from launch, slow-down, super slow motion at the hit, the aftermath - on
the best shots the race's audit holds, and the track map now and then (the
start, each lap line, every weapon-cam ride). In 14 and 18 rivals can be
eliminated, and a kill is taken before any other shot.

	python3 test/showcase_master.py              the whole reel, from the calm opening
	python3 test/showcase_master.py --from 6     from where it builds
	python3 test/showcase_master.py --from 12    from where it turns violent
	python3 test/showcase_master.py --from 22    the wind-down alone
	python3 test/showcase_master.py --only 5     one segment
	python3 test/showcase_master.py --list       the running order and its length
	python3 test/showcase_master.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-master-<date>/.
DRY RUNS: three missile-cam segments as they then stood were run for the
weapon cam (logs only). This running order was not run - only --list.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_playtest import bank
from showcase_vectorhud import AMBER, GREEN
from showcase_mixup import (CINE, STD, RAINBOW_PLUS, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ARRIDOS, ALTIMA, TERRAMAX, KARBONIS, KORODERA, SILVERSTREAM, FIRESTAR,
	SAGARMATHA, VALPARAISO, GARE, ODESSA, PORTO, SAMPA, HIFUMII,
	MORNING, NOON, EVENING, NIGHT)

RP = RAINBOW_PLUS
LIVE_REPLAY = 40.0
STORM = {'WIPEOUT_STORM': 8}


def tune(name, env=None):
	"""A segment's own music track (WIPEOUT_MUSIC), by the name the MUSIC page shows."""
	return dict(env or {}, WIPEOUT_MUSIC=name)


# THE MISSILE CAM. A replay rides a shot only where it lands with you on one
# end of it, and the ride is as long as the flight - so these five races are
# laid out for long flights that land: the ship held well back in the field
# (sixth) with targets strung out ahead, a homing missile every five seconds
# with the odd rocket and bolt between, the field on HARD firing back. `rear`
# (2097's and WipEout 3's rules) holds the ship second and fires every missile
# and bolt BACKWARDS at the ships behind. Each was dry-run and its weapon-cam
# rides counted in the log (CAMERA_DEBUG prints one line a ride).
MISSILES = {WO1: (2, 2, 3, 2, 5, 2, 2, 3), XL: (2, 2, 3, 2, 2, 12, 2, 3), WO3: (2, 2, 3, 2, 2, 12, 2, 3)}
REAR = (2, 2, 5, 2, 2, 2, 5, 2)


def missile(rules, hud=None, rear=False, rank=6):
	env = {
		'WIPEOUT_FIRE_AT': m.gallery(REAR if rear else MISSILES[rules], LIVE_REPLAY, first=5.0, every=3.5),
		'WIPEOUT_HOLD_RANK': 2 if rear else rank,
		# Five sections off the ship ahead (the lock reaches ten). On its tail a
		# flight was a fifth of a second; at eight sections most missiles met
		# a wall first and the ship swapped places with the one behind all race
		# (the dry run: 2 hits, 93 passes).
		'WIPEOUT_HOLD_GAP': 3 if rear else 5,
		'WIPEOUT_REAR_FIRE': 1 if rear else 0,
		'WIPEOUT_WEAPON_CAM': 1, 'WIPEOUT_WEAPON_BANK': 0, 'WIPEOUT_CAMERA_DEBUG': 1,
	}
	if rules != WO1:
		# Rivals can be ELIMINATED here (you cannot): a plasma bolt that lands is
		# a kill, which the weapon cam takes before any other shot.
		env['WIPEOUT_XL_IMMORTAL'] = 1
	env.update(hud or {})
	return env


def mayhem_replay(rules, hud=None, kills=False):
	"""A MAYHEM race and then its replay: every ship firing, so the audit has
	plenty to choose from and the weapon cam takes the longest flights. With
	`kills` (2097's or WipEout 3's rules) rivals can be eliminated."""
	env = {'WIPEOUT_MAYHEM': 1, 'WIPEOUT_WEAPON_CAM': 1, 'WIPEOUT_WEAPON_BANK': 0, 'WIPEOUT_CAMERA_DEBUG': 1}
	if kills and rules != WO1:
		env['WIPEOUT_XL_IMMORTAL'] = 1
	env.update(hud or {})
	return env


MAP = {'WIPEOUT_TRACK_MAP': 1}     # the track map in the race's own HUD


def both(*envs):
	out = {}
	for e in envs:
		out.update(e)
	return out


SEGMENTS = [
	# CALM (1-5): alone on the road in snow, rain and night, the director filming.
	('Silverstream',   SILVERSTREAM, NIGHT,   VENOM,   'zen',     CINE, WO1, AURICOM, WO1, tune('COLD COMFORT')),
	('Korodera',       KORODERA,     NIGHT,   VENOM,   'zen',     CINE, WO1, QIREX,   WO1, tune('MESSIJ')),
	('Sagarmatha',     SAGARMATHA,   MORNING, VENOM,   'zone',    CINE, XL,  FEISAR,  XL,  tune('CANADA')),
	('Altima VII',     ALTIMA,       NIGHT,   VENOM,   'zen',     RP,   WO1, AG,      WO1, tune('BODY IN MOTION', AMBER)),
	('Karbonis V',     KARBONIS,     MORNING, VENOM,   'zen',     CINE, WO3, ICARAS,  WO3, tune('WIPEOUT 3 TRACK 12')),
	# BUILDING (6-11): RAPIER. Two races working the weapon bank for the HUDs,
	# and four missile-cam replays.
	("Gare d'Europa",  GARE,         NIGHT,   RAPIER,  'weapons', CINE, XL,  PIRANHA, XL,  tune('LANDMASS', both(bank(XL, {}), MAP))),
	('Arridos IV',     ARRIDOS,      NOON,    RAPIER,  'replay',  CINE, WO1, FEISAR,  WO1, tune('CARDINAL DANCER', missile(WO1))),
	('Porto Kora',     PORTO,        NIGHT,   RAPIER,  'weapons', RP,   WO3, ICARAS,  WO3, tune('CAIRODROME', bank(WO3, GREEN))),
	('Odessa Keys',    ODESSA,       NIGHT,   RAPIER,  'replay',  RP,   XL,  QIREX,   XL,  tune('V6 MK2', missile(XL, GREEN, rear=True))),
	('Karbonis V',     KARBONIS,     NIGHT,   RAPIER,  'replay',  CINE, XL,  FEISAR,  XL,  tune('AFRO RIDE', missile(XL))),
	('Sampa Run',      SAMPA,        NOON,    RAPIER,  'replay',  CINE, WO3, GOTEKI,  WO3, tune('WIPEOUT 3 TRACK 1', missile(WO3))),
	# VIOLENT (12-21): MAYHEM at PHANTOM and RAPIER by day, by night and in
	# RAINBOW+ - two raced live, five raced and then replayed, and three more
	# missile-cam replays.
	('Firestar',       FIRESTAR,     EVENING, PHANTOM, 'mayhem',  CINE, XL,  PIRANHA, XL,  tune('FIRESTARTER', MAP)),
	('Terramax',       TERRAMAX,     NIGHT,   PHANTOM, 'replay',  RP,   WO3, ASSEGAI, WO3, tune('WIPEOUT 3 TRACK 13', mayhem_replay(WO3, AMBER))),
	('Valparaiso',     VALPARAISO,   NOON,    RAPIER,  'replay',  CINE, XL,  AURICOM, XL,  tune('DUST UP BEATS', missile(XL))),
	('Korodera',       KORODERA,     NOON,    PHANTOM, 'replay',  CINE, WO1, AURICOM, WO1, tune('TRANCEVAAL', both(mayhem_replay(WO1), STORM))),
	('Silverstream',   SILVERSTREAM, NIGHT,   PHANTOM, 'mayhem',  RP,   WO1, FEISAR,  WO1, tune('START SIX', both(GREEN, MAP))),
	('Altima VII',     ALTIMA,       NIGHT,   RAPIER,  'replay',  CINE, WO1, AG,      WO1, tune('LOOPS OF FURY', missile(WO1))),
	('Sagarmatha',     SAGARMATHA,   MORNING, PHANTOM, 'replay',  CINE, XL,  FEISAR,  XL,  tune('WIPEOUT 3 TRACK 5', mayhem_replay(XL, kills=True))),
	("Gare d'Europa",  GARE,         NIGHT,   PHANTOM, 'replay',  RP,   XL,  PIRANHA, XL,  tune('CHEMICAL BEATS', mayhem_replay(XL, GREEN))),
	('Firestar',       FIRESTAR,     NIGHT,   PHANTOM, 'replay',  CINE, WO3, ASSEGAI, WO3, tune('WIPEOUT 3 TRACK 10', missile(WO3))),
	('Arridos IV',     ARRIDOS,      NOON,    PHANTOM, 'replay',  CINE, WO1, FEISAR,  WO1, tune('SEMTEX', mayhem_replay(WO1))),
	# AND DOWN AGAIN (22-24): alone, at VENOM, into the night.
	('Porto Kora',     PORTO,        EVENING, VENOM,   'zen',     CINE, WO3, GOTEKI,  WO3, tune('TIN THERE')),
	('Hi-Fumii',       HIFUMII,      NIGHT,   VENOM,   'zone',    STD,  WO3, ICARAS,  WO3, tune('CANADA')),
	('Altima VII',     ALTIMA,       NIGHT,   VENOM,   'zen',     CINE, WO1, AG,      WO1, tune('COLD COMFORT')),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE MASTER REEL, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-master-'
m.EXTRA_ENV = {
	# 1280x720 at a 240 cap (DISPLAY PROFILE > 720P 240 HZ), VISUALS at RACE
	# PACE, FXAA, no dynamic resolution.
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0, 'WIPEOUT_PLACE_MARKERS': 1,
	# The rivals: HARD, FULL weapons, grudges, and their own fights at two and
	# a half times the usual rate.
	'WIPEOUT_AI_DIFFICULTY': 2, 'WIPEOUT_AI_WEAPONS': 1, 'WIPEOUT_EXTRA_WEAPONS': 1,
	'WIPEOUT_RIVALS': 1, 'WIPEOUT_AI_FIGHT': 2.5,
}
m.LAPS = 0
m.LIVE_WEAPONS = 75.0
m.LIVE_REPLAY = LIVE_REPLAY
m.LIVE_ZEN = 64.0
m.LIVE_ZONE = 70.0

if __name__ == '__main__':
	m.main()
