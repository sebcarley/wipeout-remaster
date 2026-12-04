# Testing and measuring

There is no unit-test suite. `src/autopilot.c` is a scripted-input and
PNG-capture harness built into the game, and `test/` holds Python tools
(standard library only) that drive it and score the results.

## The harness

Inert unless `WIPEOUT_AUTOPILOT=1`. It walks the menus, drives a race and
writes PNGs at offsets from the starting GO.

```sh
WIPEOUT_AUTOPILOT=1 WIPEOUT_SEED=1 WIPEOUT_FIXED_DT=0.0166667 \
WIPEOUT_CIRCUIT=4 WIPEOUT_SHOTS=5,20 WIPEOUT_TAG=before \
WIPEOUT_SHOT_DIR=/tmp/shots ./build-xcode/Debug/wipeout
```

- `WIPEOUT_SEED` pins the simulation stream and `WIPEOUT_FIXED_DT` the frame
  tick, so two runs are comparable frame for frame.
- Every setting has a `WIPEOUT_*` override; the full list with comments is at
  the top of `src/autopilot.c`, and every name is listed in
  `src/autopilot_names.h`. **An unrecognised name is reported at boot:**
  read the `autopilot:` line.
- A harness run never writes `save.dat`.
- `WIPEOUT_HEADLESS=N` draws one frame in N for fast sweeps. Never for
  anything timed.
- Things the scripted player cannot reach have injectors: `WIPEOUT_FIRE_AT`,
  `WIPEOUT_INCOMING_AT`, `WIPEOUT_RESCUE_AT`, `WIPEOUT_MINE_AT`,
  `WIPEOUT_EXPLOSION_AT`, `WIPEOUT_REPLAY_AT`, `WIPEOUT_TOD_SCRUB`.
- `WIPEOUT_WEAPON_DEBUG=1` prints fires, hits and a standings line every two
  seconds of the simulation's clock, which is how two runs are diffed.

Prefer `test/harness.py`:

```python
from harness import run
run(out, tag, env={'WIPEOUT_CIRCUIT': 4}, times=[5, 20], tick=1/60)
```

It pins a known recipe, starts the game in the background, fails on an
unknown variable or a missing shot, and caps how many games run at once.
`test/screen.txt` (untracked; `laptop` or a display name) says where windows
open.

## The fast suite

```sh
python3 test/fast.py                 # standings across renderers and looks
python3 test/fast.py --base <binary> # plus frames against a baseline build
python3 test/fast.py --validate      # plus a Metal validation-layer race
```

About a minute. Stock, Remaster and OpenGL frames must match the baseline
and the seeded standings must be identical across renderers. Without
`--base` only standings are compared. Build the baseline in a separate clone
with its own build directory.

## Tools in `test/`

| Tool | Purpose |
|---|---|
| `pngcmp.py` | Compare two captures: mean, p99.9, share over a threshold, a block map. |
| `clipgate.py` | Share of lit surfaces clipped to white; luma percentiles. |
| `flicker.py`, `present_shrink.py`, `supersample.py` | Temporal aliasing against a supersampled reference. |
| `refcmp.py` | A frame against the converged path-traced reference. |
| `abcost.py`, `cine_ab.py` | A feature's GPU cost from one run that toggles it every N frames. |
| `soak.py`, `soak_monitor.py`, `gpu_attribution.py` | Long runs: frame times, memory, who else used the GPU. |
| `pilotbench.py`, `rivalsweep.py` | Autopilot and rival-AI benches over many circuits. |
| `textures.py` | Decode and hash the 1995 archives as the game does, for keying content packs. |
| `tunnelcheck.py`, `vecaudit.py`, `clashcheck.py`, `menushots.py` | Enclosure, vector-look, text-overlap and menu checks. |
| `timedemo*.py`, `bench_all.py` | Frame-rate benches. |
| `showcase*.py` | Scripted reels of the game. |
| `movie.py` | Render a replay or a race to a movie file. |
| `extract2097.py`, `extract3.py`, `wo3hud.py`, `wo3voices.py` | Copy game data from the user's own discs. |

## Measuring: rules learnt the hard way

- **Compare captures only with identical recipes.** Force the display post
  effect, the stats overlay, the window size and every setting the save could
  supply. A capture's noise floor is zero when everything is pinned.
- **Judge a GPU cost in one run** with `WIPEOUT_AB_FRAMES`, vsync off; run-to-
  run drift on a fanless machine exceeds most features' cost.
- **Read frame rate from the frame interval**, not the GPU span: spans of
  consecutive frames overlap.
- **A frame paced by vsync hides headroom**: the GPU clocks down to fill the
  interval.
- **Score aliasing against a supersampled reference**, never a native frame.
- **Run memory soaks without the Metal validation layer**; it leaks by itself.
- **Diagnose by switching one input off at a time** on the same frame before
  changing anything. The debug views (`WIPEOUT_LIGHT_DEBUG=1..22`) isolate
  normals, shadow, ambient, lamps, materials and more.
- **A shell loop that does not word-split its variable runs the same
  configuration every time**, and the agreement looks like a result.
