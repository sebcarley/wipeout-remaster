# Architecture

C11 on SDL2, with an OpenGL 2.1 renderer and a Metal renderer in the same
binary. No test framework and no CI: verification is a scripted harness
([TESTING.md](TESTING.md)) and playing the game.

## Layout

| Path | What |
|---|---|
| `src/system.c` | Frame loop: prepare, `game_update`, end frame, clear input. Owns the fixed-step accumulator. |
| `src/mem.c` | The allocator: one static hunk, two ends. |
| `src/types.c/.h` | Vectors, matrices, colours, `vertex_t`, `tris_t`. |
| `src/utils.c/.h` | File I/O, the two random streams, `die()` / `error_if()`, macros. |
| `src/input.c` | Layered bindings, rebinding capture. |
| `src/render.h` | The renderer interface: a push API, state setters, a texture registry. |
| `src/render_gl.c` | The OpenGL renderer. Shaders are C string literals. |
| `src/render_metal.m` + `render_metal_*.h` | The Metal renderer: one translation unit, its code in part headers included in order; MSL in stringified headers. `render_metal_rows.h` names the rows of the shared parameter table for C and MSL alike. |
| `src/platform_sdl.c` | `main()`, events, gamepads, audio device, paths. The only working platform. |
| `src/movie.m`, `movie.h` | Movie export: frames and the mixer's sound written to HEVC through AVFoundation. |
| `src/autopilot.c`, `autopilot_names.h` | The scripted-input and capture harness, and the list of every switch it knows. Inert unless `WIPEOUT_AUTOPILOT=1`. |
| `src/libs/` | Vendored single-header dependencies. |

`src/wipeout/`:

| File | What |
|---|---|
| `game.c` | Global state `g`, the save, definitions tables, scene switching. |
| `race.c` | Race lifecycle, records, replays (files carry the simulation's version, `RACE_SIM_VERSION`), zone mode, Arcade's rules, benchmark. Owns the scene/HUD seam. |
| `track.c` | Track loading (three games' formats) and the load-time bakes. |
| `scene.c` | Scenery, sky, animated props, procedural terrain, forest, city. |
| `object.c` | PRM model loading and drawing. |
| `ship.c`, `ship_player.c`, `ship_ai.c` | Shared ship code, the player's flight and autopilots, the rivals. |
| `weapon.c` | Weapons: firing, flight, hits, the three games' rules. |
| `particle.c` + `particle_*.h` | Every effect: explosions, trails, sparks, weather, studs, lamps, drones, Arcade's items and sky. One translation unit, its code in part headers included in order. |
| `camera.c` | Race cameras and the replay director. |
| `hud.c`, `ui.c`, `menu.c`, `main_menu.c`, `ingame_menus.c` | HUDs for three games, text, menus. |
| `content.c` | The per-circuit content packs for the photoreal tiers. |
| `sfx.c`, `reverb.c` | Mixer, music, synthesised sounds, PSX SPU reverb. |
| `splits.c` | Split times and time-trial ghosts. |
| `lights.h` | Optional desk-lighting output over local UDP. |

## Conventions

- `snake_case`, `subsystem_verb_noun` functions, `_t` types, tabs, K&R braces.
- **No `malloc` in game code.** `mem_bump()` allocates from the front of the
  hunk and is rewound on a scene change; `mem_temp_alloc()` from the back must
  be freed within the frame (asserted every frame). `file_load()` returns temp
  memory. Large content bypasses the hunk through
  `platform_load_asset_optional`.
- **Errors abort.** `error_if()` prints and exits; nothing returns an error.
  `die` is an unbraced multi-statement macro: never in a braceless `if`.
- **Render state changes flush.** Geometry is batched; every `render_set_*`
  flushes first. New per-draw state must follow `render_set_model_mat`.
- **New behaviour goes behind a menu setting**: a field appended to `save_t`
  plus a menu row. There is no `#ifdef DEBUG` scheme.
- **The simulation is written per `system_tick()`**, never per call. With the
  fixed step (the default) a race advances in 1/240 s slices and is
  byte-identical at any frame rate.

## The save file

`save.dat` is a raw dump of `save_t`, migrated by prefix: the loader copies
`min(file size, sizeof(save_t))` bytes. Consequences:

- **Append only.** Never insert, reorder, resize or delete a field; retire
  one in place instead. An array sized by an enum count must not grow with
  the enum (see `HIGHSCORES_LONG_CLASSES`).
- A shorter, older file leaves new fields at their defaults.
- The file is written atomically (temp file, `fsync`, `rename`) and ends with
  a footer of magic, length and checksum. The footer says "intact", never
  "current"; it is not a version.

## Random numbers

The game has its own PCG32 in two streams, because libc `rand()` is moved by
Apple's GL driver and by MetalFX:

- **Simulation**: `rand_float` / `rand_int` — physics, AI, pickups, the grid.
- **Cosmetic**: `rand_cosmetic_*` — effects, shake, music choice.

A draw must never cross streams, and a draw-time effect should take one
cosmetic draw for a seed and be a pure function of that seed and its age.
The audio thread and the track bake each have a private generator.

## The two renderers

`save.renderer` picks OpenGL or Metal before the window exists. OpenGL is the
reference for the stock picture and is not changed to suit the Metal arm.

- OpenGL is a **2.1 / GLSL 1.20** legacy context. Shaders compile at runtime,
  so newer GLSL syntax builds cleanly and fails at launch.
- Both shader sources are stringified: comments and `#define`s do not reach
  the compiler, so constants inside shaders are literals kept in step by
  hand. The Metal arm prepends the atlas size from the C defines.
- Metal differences that are correctness fixes: depth to [0,1] (reversed-Z
  with an infinite far plane on photoreal frames), an explicit front-face
  winding, no row flip on screenshots.
- A Metal encoder's bindings are sticky: any pass with its own pipeline must
  call `bind_game_resources()` before game draws resume.
- C and MSL uniform structs are `float4` throughout and assert their sizes.

### The scene/HUD seam

`race.c` calls `render_scene_post()` once, between the particles and the 2D
view. Everything before it is scene (post effects, upscaling, tonemap);
everything after is HUD at full resolution. Menus never cross the seam.

### Photoreal frames

`render_photoreal()` is true on the Metal arm under the Remaster or Cinematic
look, on a circuit with a content pack. A frame then runs: sky tables →
shadow prepass (G-buffer, ray-traced sun shadow, AO, air shadow, reflections,
filtered at reduced size) → scene pass reusing the prepass depth → post
(mist, beams, distortion, motion blur) → MetalFX → glow, lens, tonemap, FXAA
→ HUD. `WIPEOUT_GPU_PASSES=1` prints GPU time by stage.

### Content packs

`content.c` holds one `content_pack_t` per circuit: material bindings by
texture content hash, emitters, air and weather, terrain, lamps and many
per-circuit switches. **The packs open with positional initialisers; add new
fields at the end as designators.** `WIPEOUT_BAKE_DEBUG=1` prints what a pack
needs to be filled (texture usage, scenery names, enclosure).

### Load-time bakes

`track_bake()` runs from `race_init()` after the scene loads. It builds one
world-space occluder soup (track faces plus scenery) and from it bakes
per-section enclosure (always), ambient occlusion, the racing line and the
procedural additions. Anything that needs to know "what is around this point"
should cast into the soup rather than infer from normals or the screen.

## Speed classes

`RACE_CLASS_VENOM` and `RACE_CLASS_RAPIER` have rows in the 1995 tables.
`PHANTOM` and `VENOM_PLUS` have none: `race_class_table()` says whose tables
a class reads and `race_class_pace()` its pace against them. Enum values are
appended, never reordered (saves and replays store them); menus use
`race_class_by_order()`.

## Replays

A replay is the grid's state (random stream, pickups, settings) plus each
simulation step's time and inputs. Playback re-runs the simulation, so any
change to the simulation invalidates saved replays. `WIPEOUT_REPLAY_CHECK=1`
hashes every step and names the first that diverges.
