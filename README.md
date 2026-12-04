# wipEout — a macOS remaster fork of wipeout-rewrite

A fork of [phoboslab/wipeout-rewrite](https://github.com/phoboslab/wipeout-rewrite),
the C reimplementation of the 1995 PlayStation game *WipEout*. This fork targets
**Apple Silicon Macs (macOS 26 or later) only** and adds a Metal renderer, a
ray-traced photoreal look, a vector look, the circuits of *WipEout 2097* and
*WipEout 3*, and a good deal of gameplay work.

**No game data is in this repository.** You need your own copies of the games;
see [Game data](#game-data).

![Time of day](docs/images/time-of-day.jpg)
*One circuit through a night, a sunrise and a sunset: the sky, the sun's
ray-traced shadow and the exposure follow the clock.*

![The vector look](docs/images/vector-palettes.jpg)
*The vector look: every polygon edge a glowing line, in five palettes.*

## What the fork adds

**Rendering**
- A second renderer in Metal beside the original OpenGL one, chosen at boot.
- Four look tiers: **Stock** (the 1995 picture), **Enhanced** (OpenGL with
  bloom, SSAO, baked ambient occlusion, fog and light shafts), **Remaster**
  and **Cinematic** (Metal, photoreal).
- Photoreal lighting: a physically based atmosphere, a ray-traced soft sun
  shadow, ray-traced ambient occlusion, a GPU-baked irradiance volume for
  bounce light, metered exposure, HDR output, MetalFX upscaling.
- Ship shadows anchored to the road, so they no longer stray from the ship
  at speed or over bumps as they do in the original and upstream.
- CC0 PBR materials laid over the 1995 textures, keyed by texture content
  hash, with a content pack per circuit (weather, air, lamps, terrain).
- Time of day with a moving sun and moon, night races with headlamps and
  cat's eyes, weather (rain, snow, mist, storms, blossom, aurora).
- Cinematic extras: motion blur, lens effects, ray-traced reflections on wet
  roads and hulls, a sprung chase camera, volumetric clouds.
- A **vector look**: lines on black, with music-reactive palettes.
- A **cartoon look** for Arcade: flat colour, ink lines drawn on true
  geometry edges, a toy road and its own HUD.

**Game**
- All eight *WipEout 2097* circuits and all eight *WipEout 3* circuits, loaded
  from your own discs, with their ships, HUDs, weapons rules and music.
- Ship, weapons/HUD and circuit can each come from a different game.
- Speed classes Venom, Venom+, Rapier and Phantom; a Zone mode; fields of 8
  or 12; three to five laps; series championships.
- New and reworked weapons, a weapon bank, rival AI that races a line, makes
  errors and fights among itself.
- Reworked handling (damped hover, continuous road, nearest-face wall test),
  a fixed 240 Hz simulation step, deterministic seeded races.
- Exact replays with an event-driven camera director, saved to disk; rewind;
  time-trial ghosts; a photo mode; a benchmark.
- Movie export: the game renders a replay or a race to a 120 fps HEVC file
  with its own sound, frame by frame rather than as a screen recording.
- Three autopilots, the best of which flies the player's real ship by
  model-predictive control.
- **Arcade**: kart-racer rules on the same circuits (spin-outs in place of
  damage, an item roulette, boost hoops, cups, a points battle and mission
  cards), in a cartoon look or a music-reactive vector one.

Everything that changes the stock experience sits behind a menu setting.

## Building

Requirements: an Apple Silicon Mac, macOS 26.4 or later, Xcode, and
[Homebrew](https://brew.sh).

```sh
brew install cmake sdl2
cmake -S . -B build-xcode -G Xcode -DDEV_BUILD=ON -DPLATFORM=SDL2 -DRENDERER=GL
xcodebuild -project build-xcode/wipeout-rewrite.xcodeproj -target wipeout -configuration Debug build
./build-xcode/Debug/wipeout
```

`DEV_BUILD=ON` makes the game read its data from, and write its save to, the
repository root. The Debug configuration is built optimised (`-g -O2`) and is
the only configuration in use. Both renderers are linked into the one binary
whatever `-DRENDERER` says; the Metal one is chosen in the menus.

The other platforms of the upstream project (Linux, Windows, Emscripten, the
Sokol backend, the software renderer) are not maintained in this fork and are
probably broken.

## Game data

**No game data is included. You provide it once, in the `assets/` folder, and
one command sets it up:**

1. Put what you have in `assets/`:

   | Put here | What | Needed? |
   |---|---|---|
   | `assets/wipeout/` | The 1995 *WipEout* data folder (NTSC PlayStation files, plus the PC version's `common/` models and the music as `.qoa`), as the [upstream project](https://github.com/phoboslab/wipeout-rewrite#running) describes | **Yes** |
   | `assets/wipeout2097/` | Your *WipEout 2097* / *Wipeout XL* PlayStation disc image (`.cue` and `.bin`) | Optional |
   | `assets/wipeout3/` | Your *WipEout 3: Special Edition* PlayStation disc image (`.cue` and `.bin`) | Optional |
   | `assets/wipeout3-hud/` | A DuckStation texture dump of a WipEout 3 race | Optional |

2. Run, from the repository's root:

   ```sh
   python3 tools/setup_assets.py
   ```

It recognises each disc by its contents, extracts and converts what the game
reads (about a minute a disc), downloads the free CC0 material sets the
remastered looks use (about 600 MB; `--no-materials` skips them), and prints
what is ready and what is missing. It is safe to run again. Nothing it
produces is tracked by git.

[assets/README.md](assets/README.md) has the detail. Without the optional
discs the game offers the 1995 circuits only.

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — source layout, conventions,
  the two renderers, the save file.
- [docs/ENGINE_NOTES.md](docs/ENGINE_NOTES.md) — facts about this engine and
  its 1995 data that cost debugging time.
- [docs/TESTING.md](docs/TESTING.md) — the scripted harness, the fast
  regression suite and the measuring tools in `test/`.

The source carries long comments explaining why each thing is the way it is,
with the measurements behind it. They are the detailed record. Some refer to
working notes by file name (`CLAUDE.md`, `PHOTOREAL.md` and others) that are
not part of this repository.

## Licence and credits

The upstream project has no licence; its README explains why under
[License](https://github.com/phoboslab/wipeout-rewrite#license). This fork is
offered on the same footing: no licence, no warranty.
*WipEout* and its data belong to their owners.

- The original rewrite: Dominic Szablewski and the wipeout-rewrite
  contributors.
- Vendored libraries in `src/libs/` carry their own licences.
- Material sets fetched by `tools/fetch-content.py` are CC0, from Poly Haven
  and ambientCG; `content/MANIFEST.json` lists each.
- The 2097 formats were understood partly by reading the
  [wipeout-xl-rewrite](https://github.com/Yash-Singh1/wipeout-xl-rewrite)
  decompilation as documentation; no code was copied from it.
