#!/usr/bin/env python3
"""THE ARCADE REEL (the mode the code calls FUN): kart rules on WipEout's circuits (FUN_MODE.md, session 14).

Fifteen segments, about 25 minutes, 1280x720 at a 240 cap on the MSI,
fullscreen, VISUALS at RACE PACE, the ship flown by PILOT+ and firing what it
draws. Each live stretch is captioned.

	CARTOON     1-6: races under the CARTOON look - the sky show, the new
	            items (HUNTER, OVERDRIVE, STATIC, PULSE, DART), boost hoops,
	            Korodera's lightning, Silverstream's gusts, a night race, and
	            one with the director's replay.
	VECTRON     7-8: FUN under the vector look.
	HUNT        9-10: the battle mode, CARTOON then VECTRON - three cells,
	            three minutes, every pad an attack item.
	MISSIONS    11-13: three cards flown to their medal (HOOP RUN, TOP SHOT,
	            CLIMB).
	CUP         14: the SPARK CUP, four rounds of one lap, to its podium.
	FINALE      15: three laps of Altima at night to the line.

	python3 test/showcase_fun.py              the reel, on the MSI
	python3 test/showcase_fun.py --list       the running order and its length
	python3 test/showcase_fun.py --from 4     start at segment 4 (after a stop)
	python3 test/showcase_fun.py --only 4     one segment
	python3 test/showcase_fun.py --mute       no sound
	python3 test/showcase_fun.py --laptop --mute --tick 0.05     a dry run

Ctrl+C in the Terminal stops it. Logs go to showcase-fun-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, STD, WO1, XL, WO3, VENOM, RAPIER,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ALTIMA, KARBONIS, TERRAMAX, ARRIDOS, SILVERSTREAM, FIRESTAR, KORODERA, GARE, TALON,
	PORTO, MORNING, NOON, EVENING, NIGHT)

# FUN is rules value 3 under the harness (4 is HUNT). It has no energy, so the
# reels' immortality is off; the ship fires what it draws (the PILOT's own
# weapon rules), plus the showpieces a segment names.
FUN = {'WIPEOUT_RULES_GAME': 3, 'WIPEOUT_XL_IMMORTAL': 0, 'WIPEOUT_PRO_PLAYER': 1, 'WIPEOUT_FIRE_AT': '',
	'WIPEOUT_HOLD_RANK': 3, 'WIPEOUT_FUN_MODE': 0}
VECTRON = {'WIPEOUT_FUN_MODE': 1, 'WIPEOUT_VECTOR': 1}
HUNT = {'WIPEOUT_RULES_GAME': 4, 'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_PILOT_CHASE': 0, 'WIPEOUT_QUIT_AT_FINISH': 6, '_live': 200.0}


def fun(text, *more, **kw):
	"""A FUN segment's environment: the rules, a caption, and anything else."""
	env = dict(FUN)
	for d in more:
		env.update(d)
	env.update(kw)
	env['WIPEOUT_CAPTION'] = text
	env['WIPEOUT_CAPTION_PLAIN'] = 1
	return env


def card(n, text):
	"""A mission card: it sets its own circuit, class and laps, and the reel
	leaves six seconds after its results come up."""
	return fun(text, {'WIPEOUT_FUN_MISSION': n, 'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_PILOT_CHASE': 0,
		'WIPEOUT_QUIT_AT_FINISH': 6, '_live': 200.0})


# The new items, one every nine seconds: hunter, overdrive, static, pulse, dart.
ITEMS = '8:18,17:19,26:20,35:21,44:22,53:18,62:19'

SEGMENTS = [
	# CARTOON RACES.
	('Terramax',       TERRAMAX,     MORNING, VENOM,  'weapons', CINE, XL, FEISAR,  XL, fun('ARCADE: A CARTOON RACE. THE SKY SHOW')),
	('Arridos IV',     ARRIDOS,      EVENING, VENOM,  'weapons', CINE, XL, AG,      XL, fun('ARCADE: HUNTER. OVERDRIVE. STATIC. PULSE. DART', WIPEOUT_FIRE_AT=ITEMS)),
	('Karbonis V',     KARBONIS,     NOON,    RAPIER, 'replay',  CINE, XL, QIREX,   XL, fun('ARCADE: RACE THEN REPLAY')),
	('Korodera',       KORODERA,     EVENING, VENOM,  'weapons', CINE, XL, AURICOM, XL, fun('ARCADE: LIGHTNING ON THE ROAD')),
	('Silverstream',   SILVERSTREAM, NOON,    VENOM,  'weapons', CINE, XL, PIRANHA, XL, fun('ARCADE: GUSTS ACROSS THE ICE')),
	('Firestar',       FIRESTAR,     NIGHT,   RAPIER, 'weapons', CINE, XL, FEISAR,  XL, fun('ARCADE: A NIGHT RACE')),
	# VECTRON.
	("Gare d'Europa",  GARE,         NIGHT,   VENOM,  'weapons', CINE, XL, PIRANHA, XL, fun('ARCADE: VECTRON', VECTRON)),
	('Porto Kora',     PORTO,        NIGHT,   RAPIER, 'weapons', CINE, XL, AG,      XL, fun('ARCADE: VECTRON. THE NEW ITEMS', VECTRON, WIPEOUT_FIRE_AT=ITEMS)),
	# HUNT.
	('Karbonis V',     KARBONIS,     MORNING, VENOM,  'weapons', CINE, XL, QIREX,   XL, fun('HUNT: THREE CELLS. THREE MINUTES. LAST SHIP FLYING', HUNT)),
	("Talon's Reach",  TALON,        NIGHT,   VENOM,  'weapons', CINE, XL, FEISAR,  XL, fun('HUNT: VECTRON', HUNT, VECTRON)),
	# MISSION CARDS (the card names the circuit; the one here is only the label).
	('Mega Mall',      (WO3, 2),     NOON,    VENOM,  'weapons', CINE, XL, AG,      XL, card(9, 'MISSION: HOOP RUN')),
	('Sampa Run',      (WO3, 3),     NOON,    VENOM,  'weapons', CINE, XL, AURICOM, XL, card(15, 'MISSION: TOP SHOT')),
	('Korodera',       KORODERA,     NOON,    VENOM,  'weapons', CINE, XL, PIRANHA, XL, card(25, 'MISSION: CLIMB FROM THE BACK')),
	# A CUP, four rounds of one lap, to its podium.
	('Spark Cup',      ALTIMA,       NOON,    VENOM,  'weapons', CINE, XL, FEISAR,  XL, fun('THE SPARK CUP: FOUR ROUNDS',
		{'WIPEOUT_FUN_CUP': 1, 'WIPEOUT_LAPS': 1, 'WIPEOUT_HOLD_RANK': 0, 'WIPEOUT_RACE_TYPE': 0, '_live': 290.0})),
	# THE FINALE.
	('Altima VII',     ALTIMA,       NIGHT,   VENOM,  'finale',  CINE, XL, QIREX,   XL, fun('ARCADE: THREE LAPS TO THE LINE', WIPEOUT_HOLD_RANK=2)),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE ARCADE REEL, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-fun-'
m.EXTRA_ENV = {
	# 1280x720 at a 240 cap, VISUALS at RACE PACE, FXAA, no dynamic resolution.
	'WIPEOUT_OUTPUT_RES': 2, 'WIPEOUT_VISUALS': 1, 'WIPEOUT_AA': 1,
	'WIPEOUT_FRAME_CAP': 5, 'WIPEOUT_DYNAMIC_RES': 0,
}
m.LAPS = 0
m.LIVE_WEAPONS = 70.0
m.LIVE_REPLAY = 45.0
# Three laps of Altima in VENOM under FUN (the dry run's figure).
m.FINALE_RACE_S = 230.0

if __name__ == '__main__':
	m.main()
