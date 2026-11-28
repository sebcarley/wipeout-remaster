# Engine notes

Facts about this engine and its 1995 data that are not obvious from the
code. Each cost real debugging time.

## Coordinates and geometry

- **The world is Y-down.** A surface facing the sky has a negative normal y.
  The atmosphere code is Y-up; the flip happens in one named place.
- **World scale is 140 units to the metre** for the photoreal work.
- **The models carry no normals.** Lighting in the original is baked into
  vertex colours. Normals are derived: flat per emitted triangle for ships,
  crease-angle smoothed for track and terrain. Do not smooth ship hulls.
- **Ships are single-sided shells; the track is a hollow shell drawn
  double-sided.** There is no underside to anything.
- **Scene object vertices are relative to the object's `origin`.**
- `vec3_normalize` has no zero-length guard and the ship models contain a
  zero-area triangle.
- **1995 vertex colours hold hue and baked shading together.** The lit path
  keeps the hue and demotes the level to occlusion.

## Depth and the sky

- **The sky writes no depth.** To any depth-driven pass it is absent. Its
  colour is available because it is drawn first.
- Particles and the 1995 ship shadows write no depth either.
- Near 16, far 64,000 in the stock path: depth precision is savagely
  non-linear. Photoreal frames use reversed-Z with an infinite far plane and
  draw the whole circuit.
- **A depth-writing draw is a surface on photoreal frames**, drawn opaque.
  Anything translucent must not write depth.
- Distant geometry fades into the sky's colour, never to transparency.

## Textures

- One atlas, 2048 × 4096, filled by a skyline allocator; the stock path
  magnifies it with a nearest filter, which parity with the original needs.
- A second atlas holds upscaled or vectorised copies; a batch reading it
  must have the material lookup off, and anything keyed on a texture's atlas
  rectangle must know which atlas the batch reads.
- **A texture made lazily mid-race must be forgotten at the scene change**
  and counted in `race_later_textures`, or the next race aborts or overflows.
- **A count of free atlas cells cannot say whether textures will fit**; ask
  `render_atlas_fits()`.
- Content is keyed by a texture's content hash. A hash of 0 means "none",
  never "any texture without a hash".
- Per-triangle tables handed to the renderer are in the game's uv space;
  anything sampling the atlas from one must add the texture's atlas offset.

## Simulation

- AI ships are kinematic: they ride the section path at a `speed` in units
  about an eighth of the player's velocity. Their velocity is not how they
  move.
- `g.race_time` is only summed at the end of a race; use `lap_time`.
- A rescue is a handshake between ship and droid with no timeout; anything
  that stops the droid reaching the ship freezes the player.
- A draw function must be safe to call twice in a frame (the shadow prepass
  draws the world again): rewriting state is fine, advancing it is not.
- Input edges are cleared between simulation sub-steps; a key read after
  the sub-step loop has already been discarded.
- The sound nodes are shared with the audio thread without a lock; the mixer
  bounds-checks every sample against the source it is reading.
- Anything that moves a ship's section by hand must expect the lap test to
  read the jump as a crossing.

## Ship shadows

The 1995 game, and the upstream rewrite with it, lets a ship's shadow stray
from the ship at speed and over bumps and changes of height. The cause is
that the shadow's height is measured to the infinite plane of one face of
the nearest section, which steps at every section join and runs on past a
crest, while the ship itself bounces on a lightly damped hover spring.

On photoreal frames the ray-traced sun shadow is cast from a copy of the
hull that is anchored to the road instead (`ships_hull_fix_apply` in
`ship.c`):

- The caster stands a fixed 256 units above the **continuous road** that
  the hover reads (`track_road_height`: the planes of the section under the
  ship and the next, blended), laid in that road's plane with the hull's
  own heading.
- It is computed from the frame's drawn pose, with **no filter in time**. An
  ease over half a second is forty metres of some other road at racing
  speed, and a low sun multiplies any error in the caster's height several
  times along the ground.
- It gives way to the hull's true pose between 450 and 1,200 units above the
  road (a jump) and where the ship is under the road's plane past a crest.
- A hull's own pixels are shadowed by its true pose, so the moved caster
  never shadows the ship it belongs to.

Measured with the autopilot at racing speed on four circuits, the caster's
height over the road stays within 251-260 units, against 140-369 for the
true pose. `WIPEOUT_SHADOW_SMOOTH` (harness) selects it: 2 anchored, 1 the
older eased height, 0 the true pose. `WIPEOUT_WALL_DEBUG` prints a `ride:`
line a frame with the heights. The Stock tier keeps the 1995 blob shadow
unchanged.

## Track formats

- *WipEout* and *2097* tracks share formats; 2097's face flags come from
  `track.tex`, and its tables index sections in a numbering that counts
  branches inline.
- *WipEout 3* tables are little-endian while its models are big-endian;
  model vertices come in permuted 12-byte pairs; a face's corners 1 and 3
  are swapped against WipEout's; the jump flag is 0x02; kerbs are a table of
  their own; scenery animation is a small script format.
- The start line can be the lap's last section number.

## Metal

- Every frame's Metal objects need an autorelease pool; the main loop drains
  one per frame.
- A pipeline's attachments must match the pass's; without the validation
  layer a mismatch is silent.
- `nextDrawable` blocks for the compositor: frame intervals on the Metal arm
  cannot be measured by a frame counter with vsync on.
- MSL `[[early_fragment_tests]]` pipelines exist for geometry that never
  discards; the main scene shader can discard and so cannot reject hidden
  pixels early except through the reused prepass depth.
- A fragment shader that declares an acceleration structure must always have
  one bound; a single degenerate triangle serves as "no world".
- Half-float scene buffers poison bloom-style pyramids with one non-finite
  pixel; a guard pass replaces them.

## What this engine supports badly

Effects that must find geometry not on screen (screen-space reflections
above all) are defeated by the missing sky depth and single-sided models.
World-space precomputation and ray tracing against the occluder soup are the
approaches that work.
