#!/usr/bin/env python3
"""A SHORT DESK LIGHTS REEL: the menus and the pause, nothing else.

The author, 23 Nov: "make a short lights reel to test the menus and pause". The
game now streams the speakers' calm breath itself (fce84c6), so this is the
check of that on the desk. Three segments, about four minutes, set up as the
full lights reel is (test/showcase_lights.py): 1280x720 at 240 Hz on the MSI,
LightSwitch running with "Let games control the lights" ticked.

Each segment sits in the MENUS first - the title, then the front page with the
cursor wandering - before walking into a race, and PAUSES the race twice.

	MENUS   the keyboard breathes teal; the speakers stream a breath, teal at
	        the front to violet at the rear, eight seconds a breath, falling
	        to an eighth and never out. It starts three seconds after the
	        menus come up.
	PAUSE   the race's own colours, breathing low, four seconds a breath; the
	        race's lights come straight back when it carries on.

	1  Arridos at noon: warm race colours under the pause.
	2  Altima at night: cool, dim race colours under the pause.
	3  Terramax at night under the vector look's light show: the pause stops
	   the show and breathes; it picks up again with the music.

	python3 test/showcase_lights_menus.py              the reel, on the MSI
	python3 test/showcase_lights_menus.py --list       the running order
	python3 test/showcase_lights_menus.py --only 2     one segment
	python3 test/showcase_lights_menus.py --mute       no sound

Ctrl+C in the Terminal stops it. Logs go to showcase-lights-menus-<date>/.
"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import showcase_lights as L
from showcase_lights import m, cap, calm, both, live, tune, CINE, RAINBOW_PLUS, WO1, AG, QIREX, \
	ARRIDOS, ALTIMA, TERRAMAX, NOON, NIGHT, RAPIER, VENOM


def menus_then_pauses(hold, pauses, race):
	"""`hold` seconds in the menus (the intro skipped, the title, then the
	front page with the cursor wandering and coming back to RACE), then the
	usual walk into the race; each pause is (from, to) in seconds after GO."""
	keys = ['1.5:select', '3.0:select']
	t = 6.0
	while t + 4.0 < hold:
		keys += ['%.1f:down' % t, '%.1f:up' % (t + 2.0)]
		t += 5.0
	keys.append('go+0.5:view')
	for a, b in pauses:
		keys += ['go+%.1f:back' % a, 'go+%.1f:back' % b]
	return calm(both(live(race), {
		# The harness's walk is seven presses; two were spent above.
		'WIPEOUT_ENTER_START': hold, 'WIPEOUT_ENTERS': 5,
		'WIPEOUT_KEYS': ','.join(keys),
	}))


SEGMENTS = [
	('Arridos IV',  ARRIDOS,  NOON,  RAPIER, 'weapons', CINE, WO1, AG, WO1,
		cap('MENUS: TEAL TO VIOLET BREATH. PAUSE AT 12 S: WARM RACE COLOURS BREATHE LOW',
			menus_then_pauses(25.0, [(12.0, 28.0)], 40.0))),
	('Altima VII',  ALTIMA,   NIGHT, RAPIER, 'weapons', CINE, WO1, AG, WO1,
		cap('MENUS AGAIN. PAUSE AT 10 S AND 34 S: NIGHT COLOURS BREATHE LOW',
			menus_then_pauses(15.0, [(10.0, 24.0), (34.0, 44.0)], 52.0))),
	('Terramax',    TERRAMAX, NIGHT, VENOM,  'weapons', RAINBOW_PLUS, WO1, QIREX, WO1,
		cap('LIGHT SHOW. PAUSE AT 20 S: THE SHOW STOPS AND BREATHES. THEN IT PLAYS ON',
			both(menus_then_pauses(15.0, [(20.0, 34.0)], 50.0), tune('AFRO RIDE')))),
]

m.SEGMENTS = SEGMENTS
m.TITLE = 'THE DESK LIGHTS REEL: MENUS AND PAUSE, 1280x720 at 240 Hz'
m.OUT_PREFIX = 'showcase-lights-menus-'

if __name__ == '__main__':
	m.main()
