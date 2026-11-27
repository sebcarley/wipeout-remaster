#!/usr/bin/env python3
"""THE FIXES REEL: the mixup format again, about half an hour, each segment
picked to show something fixed on 8 Nov.

The author, 8 Nov: "a new mixup showreel I can watch, same type of format as before,
but ably showcasing the fixes."

The same machinery as test/showcase_mixup.py (CINEMATIC at BALANCED, uncapped,
FPS on screen, fullscreen on the MSI, sound on, real time, PRO autopilot), plus
place markers on and every forced weapon named by the announcer.

	python3 test/showcase_fixes.py              the reel, on the MSI
	python3 test/showcase_fixes.py --list       the running order and its length
	python3 test/showcase_fixes.py --from 9     start at segment 9 (after a stop)
	python3 test/showcase_fixes.py --only 9     one segment
	python3 test/showcase_fixes.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-fixes-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_mixup as m
from showcase_mixup import (CINE, STD, RAINBOW, WO1, XL, WO3, VENOM, RAPIER, PHANTOM,
	AG, AURICOM, QIREX, FEISAR, ASSEGAI, GOTEKI, PIRANHA, ICARAS,
	ALTIMA, KARBONIS, ARRIDOS, GARE, ODESSA, VOSTOK, SPILSKINANKE,
	PORTO, MEGAMALL, SAMPA, HIFUMII, STANZA, TERMINAL, MANOR, PMAR,
	MORNING, NOON, EVENING, NIGHT, LIVE_WEAPONS, gallery)

# Held in the chase view for the whole race, to watch something under the ship.
HOLD_CHASE = {'WIPEOUT_KEYS': 'go+0.5:view'}
# The player fires plasma - fatal unless shielded - and rivals can be finished
# off (the player's energy is still held), for "contender eliminated".
HUNT = {'WIPEOUT_XL_IMMORTAL': 1,
        'WIPEOUT_FIRE_AT': gallery([12, 2, 12, 3, 12, 11], LIVE_WEAPONS, first=8.0, every=8.0)}

# What each shows, then (name, circuit, sun, class, kind, look, ship game, ship
# team, weapons + HUD game, extra env).
SEGMENTS = [
	# Hi-Fumii's grid on the road; WipEout 3's announcer.
	('Hi-Fumii',      HIFUMII,      NOON,    VENOM,   'weapons', CINE,    WO3, GOTEKI,  WO3, {}),
	# Lit tunnels, self-lit cat's eyes, alone on the road.
	('Terminal',      TERMINAL,     NIGHT,   RAPIER,  'zen',     CINE,    WO3, ASSEGAI, WO3, {}),
	# Chrome statues at the start, the new city, replay cut to rivals.
	("Gare d'Europa", GARE,         NOON,    VENOM,   'replay',  CINE,    WO1, QIREX,   XL,  {}),
	# Vector: neon effects that clear quickly, no headlamps.
	('Sampa Run',     SAMPA,        NIGHT,   VENOM,   'mayhem',  STD,     XL,  PIRANHA, XL,  {}),
	# The shadow over the humps, in the chase view; the new city.
	('Odessa Keys',   ODESSA,       NOON,    RAPIER,  'weapons', CINE,    XL,  FEISAR,  XL,  HOLD_CHASE),
	# "Contender eliminated"; Porto Kora's dark stretches at night.
	('Porto Kora',    PORTO,        NIGHT,   VENOM,   'weapons', CINE,    WO3, ICARAS,  WO3, HUNT),
	# Trees in the morning mist; the drone without the shake.
	('Karbonis V',    KARBONIS,     MORNING, PHANTOM, 'replay',  CINE,    WO3, PIRANHA, WO1, {}),
	# The halls lit, through the hours a zone run steps through.
	('Mega Mall',     MEGAMALL,     NOON,    PHANTOM, 'zone',    CINE,    WO3, AG,      WO3, {}),
	# Vector rainbow: rings, trails and the quake.
	('Stanza Inter',  STANZA,       NIGHT,   RAPIER,  'weapons', RAINBOW, WO3, ASSEGAI, XL,  {}),
	# The city at dusk; the replay camera kept in the world.
	('Spilskinanke',  SPILSKINANKE, EVENING, VENOM,   'replay',  CINE,    WO3, GOTEKI,  WO3, {}),
	# Dark stretches and cat's eyes, raced and replayed.
	('Manor Top',     MANOR,        NIGHT,   PHANTOM, 'replay',  CINE,    XL,  PIRANHA, WO3, {}),
	# Vector on a WipEout circuit: amber, explosions as rings and spokes.
	('Altima VII',    ALTIMA,       NIGHT,   RAPIER,  'mayhem',  STD,     WO1, AURICOM, WO1, {}),
	# P-Mar's long dark runs, alone on the road.
	('P-Mar Project', PMAR,         NIGHT,   VENOM,   'zen',     CINE,    WO3, ICARAS,  WO3, {}),
	# The replay camera staying out of the rock on the drop into the cavern.
	('Vostok Island', VOSTOK,       NIGHT,   VENOM,   'replay',  CINE,    WO1, FEISAR,  XL,  {}),
	# Sampa's runs by day; 2097's quake sound and no smoke under WipEout's rules.
	('Sampa Run',     SAMPA,        NOON,    RAPIER,  'weapons', CINE,    WO3, AG,      WO1, {}),
	# Self-lit studs in the mine at night; place markers.
	('Arridos IV',    ARRIDOS,      NIGHT,   VENOM,   'weapons', CINE,    WO1, QIREX,   WO1, {}),
	# Terminal by day; more eliminations, 2097's voice this time.
	('Terminal',      TERMINAL,     NOON,    PHANTOM, 'weapons', CINE,    XL,  QIREX,   XL,  HUNT),
	# A vector zone run: a palette a zone.
	('Porto Kora',    PORTO,        NIGHT,   PHANTOM, 'zone',    STD,     WO3, PIRANHA, WO3, {}),
	# A vector replay: the ropes as helixes, and the director.
	('Mega Mall',     MEGAMALL,     NIGHT,   RAPIER,  'replay',  RAINBOW, WO3, GOTEKI,  WO3, {}),
	# The city's lit windows and the chrome at dusk, the director filming.
	("Gare d'Europa", GARE,         EVENING, PHANTOM, 'zen',     CINE,    WO3, PIRANHA, WO3, {}),
	# Three laps to the line where the reel began, at night.
	('Hi-Fumii',      HIFUMII,      NIGHT,   PHANTOM, 'finale',  CINE,    WO3, PIRANHA, WO3, {}),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE FIXES REEL'
m.OUT_PREFIX = 'showcase-fixes-'
m.EXTRA_ENV = {'WIPEOUT_PLACE_MARKERS': 1, 'WIPEOUT_FIRE_ANNOUNCE': 1}

if __name__ == '__main__':
	m.main()
