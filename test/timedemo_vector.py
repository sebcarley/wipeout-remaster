#!/usr/bin/env python3
"""THE VECTOR TIMEDEMO: the race timedemo under the VECTOR LOOK (VECTREX.md) -
every circuit, VENOM and RAPIER, raced in full as a player races it, with the
cinematic tier's lines on black instead of its shading.

The author, 24 Oct: "write a timedemo for the vector mode all races, venom & rapier".
Everything is test/timedemo_race.py's - a fair field, held in fourth, chase /
low chase / cockpit every 15 s, Metal SPATIAL FXAA HDR, the screen from
test/screen.txt - with WIPEOUT_VECTOR=1 on every race, at NIGHT (the look's
only time of day since 24 Oct) and with no clock steps (--steps N adds them). The summary and the frame logs land in timedemo-vector-<date>/,
and the race timedemo's summary from the same build is the A/B.

	python3 test/timedemo_vector.py [--mute] [--no-markers] [--venom | --rapier] [--only CIRCUIT] [--steps N] [--day] [--quit-at S]

Needs build-xcode/Debug/wipeout. Standard library only.
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import timedemo_race

timedemo_race.TITLE = 'VECTOR TIMEDEMO'
timedemo_race.OUT_PREFIX = 'timedemo-vector'
# The look races at NIGHT (the author, 24 Oct: "all vector tracks at night") and
# keeps the one sun: a clock step is a rebake the look does not need.
timedemo_race.EXTRA_ENV = {'WIPEOUT_VECTOR': 1, 'WIPEOUT_SUN': 3}
timedemo_race.DEFAULT_STEPS = 0

if __name__ == '__main__':
	timedemo_race.main()
