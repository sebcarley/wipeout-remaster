#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include <math.h>
#include "autopilot.h"
#include "input.h"
#include "platform.h"
#include "render.h"
#include "system.h"
#include "utils.h"
#include "wipeout/game.h"
#include "wipeout/race.h"
#include "wipeout/ui.h"

// Environment interface (all optional except WIPEOUT_AUTOPILOT):
//
//   WIPEOUT_AUTOPILOT=1      enable the harness
//   WIPEOUT_ENTERS=7         menu-select presses to walk into a race
//   WIPEOUT_ENTER_START=1.5  seconds before the first press
//   WIPEOUT_ENTER_GAP=0.2    seconds between presses
//   WIPEOUT_SHOTS=1.0,3.0    capture times after the starting GO, in seconds.
//                            With WIPEOUT_FIXED_DT set these are GAME seconds,
//                            so two configurations running at different frame
//                            rates still capture the same point in the race.
//   WIPEOUT_SHOT_DIR=/tmp/x  where the PNGs go (default ".")
//   WIPEOUT_TAG=before       filename tag, giving <dir>/<tag>-0100.png
//   WIPEOUT_QUIT=6.0         exit this long after GO (default: last shot + 0.5)
//   WIPEOUT_TIMEOUT=90       hard wall-clock limit, so a failed run never
//                            leaves a window open (default 90 s)
//   WIPEOUT_FIXED_DT=0.0166  force a constant simulation tick
//   WIPEOUT_NO_THRUST=1      coast instead of accelerating
//   WIPEOUT_LOOK=b,e         the camera just above the player's ship, looking
//                            toward world bearing b and elevation e degrees
//   WIPEOUT_SHOWCASE=a,e,m   the camera held at bearing a degrees from the
//                            player's heading (0 behind, 90 right), e up, m
//                            metres away, looking at the ship
//   WIPEOUT_AUTO_DRIVE=1     hold the in-game AUTOPILOT weapon on for the whole
//                            run: the ship flies the centre of the road rather
//                            than grinding the walls, which is the only way to
//                            capture the long clean sight lines a player
//                            actually races down. Note it also blocks pickups
//                            and boost pads, as the weapon does
//   WIPEOUT_SEED=1           pin the RNG instead of seeding from the clock
//   WIPEOUT_NO_VSYNC=1       uncap the frame rate, so cost is measurable
//   WIPEOUT_KEYS=            scripted presses, "<s>:<key>" comma separated, e.g.
//                            "1.5:down,2.0:right". Keys: up down left right
//                            select back view. Pair with WIPEOUT_ENTERS=0 to
//                            stop the default menu walk starting a race. Times
//                            are seconds from boot on the wall clock; prefix
//                            one "go+" ("go+3:view") to time it from GO on the
//                            harness clock instead - game time under a pinned
//                            tick - which is the only way to land a press in
//                            a race, since a pinned run outpaces the wall. The
//                            race opens in the cockpit; "view" (the default
//                            change-view key, A) toggles the chase camera, the
//                            only way to see anything the player leaves behind
//   WIPEOUT_SHOTS_FROM_BOOT=1  time shots from process start, not from GO -
//                            needed for menu captures, which never see a GO
//
// Overrides applied on top of the player's save, never written back:
//
//   WIPEOUT_MUTE=1           silence both mixers (default 1 under autopilot)
//   WIPEOUT_RES=n            0 native, 1 240p, 2 480p, 3 SSAA 1.5x, 4 SSAA 2x
//   WIPEOUT_POST=n           display post effect: 0 none, 1 CRT. Without this a
//                            capture inherits whatever the player last chose in
//                            the menu, and a CRT frame cannot be compared with
//                            a plain one - the scanlines and the vignette swamp
//                            any difference being measured
//   WIPEOUT_ENHANCED, WIPEOUT_BLOOM, WIPEOUT_SSAO, WIPEOUT_BAKED_AO,
//   WIPEOUT_SHIP_LIGHTING, WIPEOUT_FOG, WIPEOUT_SPEED_FX,
//   WIPEOUT_LIGHT_SHAFTS, WIPEOUT_EMISSIVE
//                            force an effect on (1) or off (0)
//   WIPEOUT_EXTRA_WEAPONS=1  force the EXTRA WEAPONS toggle (flare, rev con in
//                            the player's draw) on or off
//   WIPEOUT_AI_WEAPONS=1     force AI WEAPONS to FULL (1) or STANDARD (0)
//   WIPEOUT_SKY_BLUR=12      how many texels tall the sky reads when the haze
//                            and the distance fade mix toward it (default 12).
//                            0 samples the capture pixel for pixel, as both did
//                            before 2026-09-15 - which painted the detail in the
//                            sky texture (Arridos' horizon of mesas) onto distant
//                            rock and track. The A/B control, and the tuning knob
//   WIPEOUT_SKY_FADE=0       restore the stock ALPHA far fadeout, which made
//                            distant geometry see-through. The A/B control for
//                            the 2026-08-20 change that dissolves it into the
//                            captured sky instead - and, on the Metal arm's
//                            photoreal path, for the M3 see-through gate's fade
//                            into its analytic sky
//   WIPEOUT_SPLIT_TIMES=1    force the SPLIT TIMES toggle on or off. A run
//                            still never writes the reference file
//   WIPEOUT_RIVALS=1         force the RIVALS toggle on or off
//   WIPEOUT_AUTOPILOT_PRO=1  force the AUTOPILOT toggle to PRO (1) or CLASSIC
//                            (0); with WIPEOUT_AUTO_DRIVE the whole run is PRO
//   WIPEOUT_FIXED_STEP=1     force the fixed-step simulation on (0 off). With
//                            WIPEOUT_FIXED_DT pinning the FRAME, the
//                            accumulator slices it, so the same lap at 1/60,
//                            1/120 and 1/240 is a test this harness can run
//   WIPEOUT_SSAO_DEBUG=1     render the SSAO occlusion term on its own
//   WIPEOUT_LIGHT_DEBUG=n    game-shader intermediates: 1 = the ship normal as
//                            colour, 2 = the raw rim term, 3 = fragment alpha
//                            (green opaque, red fully faded), which is how the
//                            stock far fadeout is seen - past RENDER_FADEOUT_NEAR
//                            geometry is drawn translucent and whatever was
//                            drawn behind it shows through.
//                            4 = the lighting term alone, no albedo, which is
//                            how the sun and the sky irradiance are read off a
//                            capture without the 1995 texture in the way.
//                            5 = the sun shadow alone (Metal, photoreal), grey
//                            where the surface faces away from the sun.
//                            6 = the tunnel lamps' emission alone (Metal,
//                            photoreal), for telling a clipped LAMP pixel -
//                            outside the clipping gate - from anything else.
//                            7 = the ray-traced ambient occlusion alone (Metal,
//                            photoreal; read it with WIPEOUT_EV100=0
//                            WIPEOUT_TONEMAP=0), white unoccluded.
//                            8 = the aerial perspective's in-scattered light
//                            alone, 9 = its transmittance (white clear air),
//                            10 = the table coordinate it was read at (r
//                            azimuth from the sun, g elevation, b distance) -
//                            Metal, photoreal; read 9 and 10 with
//                            WIPEOUT_EV100=0 WIPEOUT_TONEMAP=0.
//                            11 = the share of each view ray the sun reaches
//                            (the air's shadow; white all of it).
//                            NOTE mode 1's contract changed with first light:
//                            under the photoreal scene module the track and the
//                            scene props carry normals too, so they render as
//                            normal colours as well. Under CLASSIC the old rule
//                            still holds - nothing but the ships may
//   WIPEOUT_SPEED_FORCE=0.7  pin the speed effects to a fixed 0..1 amount. The
//                            real overspeed spike lasts a fraction of a second,
//                            so a capture otherwise lands on a dead frame
//   WIPEOUT_SHAFT_FORCE=1.0  same, for the tunnel light shafts, which only fire
//                            inside a tunnel
//   WIPEOUT_CIRCUIT=n        race this circuit instead of the one the menu walk
//                            lands on (0 Altima, 1 Karbonis, 2 Terramax,
//                            3 Korodera, 4 Arridos, 5 Silverstream, 6 Firestar).
//                            Scripted key presses cannot move the circuit page,
//                            so without this only Altima is ever measured
//   WIPEOUT_CLASS=n          race class, 0 Venom (default) or 1 Rapier - the
//                            Rapier tracks are separate assets with their own
//                            scene and sky
//   WIPEOUT_RENDERER=n       force the backend: 0 OpenGL, 1 Metal. Read before
//                            the window is created, so it cannot be an ordinary
//                            save override
//   WIPEOUT_METAL_PROBE=n    Metal only: make the drawable readable and blit
//                            frame n back, reporting its pixels. Until the
//                            Metal arm can screenshot, this is the ONLY proof
//                            that a frame reached the screen - a pipeline that
//                            silently failed to build leaves the clear colour,
//                            which looks identical to a working one
//   WIPEOUT_ENTERS_ON_GAME_CLOCK=1
//                            time the menu walk's Return presses in GAME frames
//                            rather than on the wall clock. Needs a pinned tick.
//                            Required for any menu capture compared between two
//                            renderers or two frame rates - otherwise the faster
//                            one is simply on a different page
//   WIPEOUT_DRAW_STATS=n     0 off, 1 FPS, 2 debug. Set it to 0 for any capture
//                            meant to be COMPARED: the readout is a live frame
//                            rate in white on a dark HUD, so it is the biggest
//                            delta in any parity comparison and hides the rest
//   WIPEOUT_ATLAS_DUMP=1     write the texture atlas to <dir>/<tag>-atlas.png
//                            (2: also at every shot)
//                            once the race has loaded. The parity instrument
//                            that comes BEFORE comparing frames: a picture
//                            cannot tell a sampling difference from a packing
//                            one, and the atlas is CPU-deterministic, so unlike
//                            a capture it can be compared byte for byte
//   WIPEOUT_RECON=n          Metal only: 0 native, 1 MetalFX temporal, 2 MetalFX
//                            spatial. The same thing F2 cycles. Engages only in
//                            a race - the menus never cross the scene/HUD seam,
//                            so there is nowhere to reconstruct them
//   WIPEOUT_JITTER_SIGN=-1   Metal only: flip the sign handed to MetalFX as the
//                            jitter offset. PHOTOREAL.md records that every
//                            earlier probe passed it mis-signed and that
//                            correcting it moved static correlation from 0.22
//                            to 0.84 - a permanently blurred picture that looks
//                            exactly like the scaler simply being soft. This
//                            exists so the two can be RACED rather than argued
//   WIPEOUT_MFX_CREATE_AT=<s> create a MetalFX scaler this many seconds after
//                            GO, which the design forbids. The point is to
//                            prove the damage is a stall and nothing else -
//                            creating one re-seeds libc rand() (4 of 4, M1), so
//                            a poked run must still match its control
//   WIPEOUT_EDR=1            Metal only: ask the layer for extended dynamic
//                            range (RGBA16Float, extended sRGB). Off by
//                            default and decided ONCE at boot, because the
//                            drawable's format is what every render pipeline
//                            state is built against
//   WIPEOUT_PILOT=n          force the player's pilot, 0-7. The menu walk cannot
//                            choose one and attract mode draws it at random, so
//                            without this a seeded run could drive a different
//                            ship depending only on how the wall-clock menu
//                            presses happened to land - which moved the whole
//                            starting grid between tick rates
//   WIPEOUT_RACE_TYPE=n      0 championship (what the menu walk selects - it
//                            is the page's first entry; measured 17 Oct from
//                            the grid, which a championship away from Altima
//                            draws up from the standings), 1 single race,
//                            2 time trial. Same reason as CIRCUIT: scripted
//                            presses cannot reach a page they do not know
//                            about, so a race type cannot be chosen
//   WIPEOUT_BAKE_DEBUG=1     print the per-section enclosure profile, the
//                            occluder soup contents, and what the 1995 track
//                            data actually holds for anything meaning to light
//                            it: whether the face normals are unit length and
//                            face the sky, and how much shading and chroma sit
//                            in the per-face colours
//   WIPEOUT_WINDOW=WxH       the drawable size for the run, 1280x720 unless
//                            set, on ANY display: the high-DPI flag is dropped
//                            so a Retina panel cannot double it. 0 leaves the
//                            game's own window, for a measurement at the real
//                            target size. Read by platform_sdl.c
//   WIPEOUT_PACK=n           Metal only: force the photoreal content-pack gate
//                            either way. Only Arridos has a pack, and a circuit
//                            without one stays stock under REMASTER - so this is
//                            the only way to put the photoreal path on a track
//                            it was not authored for and compare
//   WIPEOUT_WORLD_LIGHT=0    Metal only: turn the photoreal scene content off -
//                            BOTH the analytic sky and the light it casts, which
//                            are one model and therefore one switch - while
//                            REMASTER's linear space stays on. This is the
//                            configuration that proves the linear round trip:
//                            with WIPEOUT_TONEMAP=0 and WIPEOUT_EV100=0 the
//                            content is 1995's again and REMASTER must land on
//                            CLASSIC (measured mean 0.031, 99.98% within 1)
//   WIPEOUT_SHIMMER=f        Metal only: heat shimmer, 0 off, over the pack;
//                            WIPEOUT_SHIMMER_DEBUG=1 draws its amount alone
//   WIPEOUT_CLOUDS=n         Metal only: 0 no clouds, 1 cirrus, 2 cumulus,
//                            over the pack (ARRIDOS_POLISH 6); _CLOUD_COVER 0-1
//   WIPEOUT_DUST=f           Metal only: the ground dust layer, f times clean
//                            air's aerosol at the ground (ARRIDOS_POLISH 6);
//                            WIPEOUT_DUST_HEIGHT=km its scale height (0.2)
//   WIPEOUT_HAZE=f           Metal only: aerosol as a multiple of clean-air Mie.
//   WIPEOUT_EXPOSURE_BIAS=d,n  stops darker than the meter by day and night.
//   WIPEOUT_AEROSOL=r,g,b    Metal only: the aerosol's single-scattering albedo
//                            per channel (KORODERA's smog), over the pack's.
//   WIPEOUT_CATSEYE_STYLE=n  the studs: 0 UK dashes, 1 Korodera's round powered
//                            edge studs; WIPEOUT_CATSEYE_FAILING=f the share
//                            of them that flicker (Korodera 0.02).
//                            The physical lever on how deep a shadow is
//   WIPEOUT_BAKED_STRENGTH=f Metal only: how much of the 1995 face colour's
//                            LEVEL survives as occlusion, 0-1. Its hue is kept
//                            whole either way
//   WIPEOUT_SUN_OCC=f        Metal only: how much of that occlusion reaches the
//                            sun term, where a ray-traced shadow is the right
//                            answer and is not here yet
//   WIPEOUT_AMBIENT=f        Metal only: the sky irradiance's weight
//   WIPEOUT_SUN_SHADOW=0     Metal only: the ray-traced sun shadow off, which
//                            is the A/B for what a ray costs and what it buys
//   WIPEOUT_SHADOW_BIAS=f    Metal only: how far along the normal a shadow ray
//                            starts, in world units. Too small and a surface
//                            shadows itself in stripes; too large and the
//                            shadow detaches from what casts it
//   WIPEOUT_SHADOW_STRENGTH=f Metal only: how much of the sun a shadowed pixel
//                            loses, 0-1
//   WIPEOUT_SHADOW_PREPASS=0 Metal only: skip the depth/G-buffer prepass and
//                            trace the shadow inline in the shading instead.
//                            The A/B for what the prepass costs, and the only
//                            way to see the HARD shadow it replaced
//   WIPEOUT_SHADOW_FILTER=f  Metal only: the penumbra filter's search radius in
//                            pixels. It bounds how soft a shadow can become
//   WIPEOUT_PENUMBRA=f       Metal only: a multiplier on the SUN'S OWN angular
//                            radius. At 1 the penumbra is the real one, which
//                            is only a few pixels; 8 exaggerates it so that
//                            whether the filter works can be seen at all
//   WIPEOUT_MATERIALS=0      Metal only: the CC0 materials off, leaving the
//                            1995 texels under the photoreal light. The A/B
//                            for what a material costs and what it buys
//   WIPEOUT_MAT_DEBUG=1      Metal only: one flat colour per bound material,
//                            so a binding can be checked without an albedo to
//                            argue with - red the first, green the second, blue
//                            the third. Unbound geometry draws as itself
//   WIPEOUT_MAT_BUMP=f       Metal only: normal-map strength, 1 as authored
//   WIPEOUT_MAT_SPEC=f       Metal only: the sun's GGX lobe, 1 as computed
//   WIPEOUT_ROAD_TINT=f      Metal only: how much of the 1995 road texel is
//                            laid over the asphalt as PAINT, 0-1
//   WIPEOUT_MAT_MACRO=f      Metal only: how much of the 1995 rock texel a
//                            surface material keeps as macro variation - the
//                            strata a three-metre tile cannot carry
//   WIPEOUT_MAT_HEX=0        Metal only: the rock materials tile plainly again,
//                            the A/B for hex-tiling (The author's repeating hill);
//                            1 hexes the colour, normal and arm on each
//                            pixel's dominant plane, 2 the colour only
//   WIPEOUT_MAT_HEX_SKIP=f   Metal only: a hex tile whose weight is under this
//                            is not fetched (0.1); 0.01 is Mikkelsen's own
//   WIPEOUT_MAT_FAR=f        Metal only: a second, larger scale faded in with
//                            distance, f times the near tile; off by default
//                            (The author's pick on cost), 6 is the one measured
//   WIPEOUT_MAT_FAR_AMOUNT=f Metal only: how much of the far scale's level is
//                            taken at distance (0.6), 0 off
//   WIPEOUT_AB_FRAMES=n      Metal only: the feature under test off for n
//                            frames, on for n, alternately, in ONE run, the
//                            frame log's 'ab' column saying which (1 = off) -
//                            a cost A/B that run-to-run drift cannot swamp.
//                            test/abcost.py reads it
//   WIPEOUT_AB=air           Metal only: the in-run A/B switches the air's
//                            shadow instead of the hex tiling
//   WIPEOUT_AB=forest        Metal only: the in-run A/B switches Altima's sprite
//                            forest (session 5), which is drawn from scene.c
//   WIPEOUT_AIR_SHADOW=0     Metal only: the haze lights the air between the
//                            eye and a surface with the whole sun again, hill
//                            in the way or not - the A/B for the air's shadow
//                            (The author's evening glow on the tunnel-mouth hill)
//   WIPEOUT_AIR_POINTS=n     Metal only: points per view ray that ask whether
//                            the sun reaches them (6)
//   WIPEOUT_AIR_STRENGTH=f   Metal only: how much of the shaded share of the
//                            sun's scattering the haze loses (1)
//   WIPEOUT_GI=0             Metal only: the irradiance volume off, leaving the
//                            ambient to the sky table alone. The A/B for what
//                            the bounce light costs and what it buys
//   WIPEOUT_GI_DEBUG=1       Metal only: the ambient term on its own, no sun
//                            and no albedo - the bounce field as baked.
//                            2 = the volume's raw irradiance at the flat normal,
//                            3 = the same quantity TRACED from the pixel with
//                            the bake's 64 directions - the leak-free reference
//                            to compare 2 against (a debug pipeline; slow, so
//                            pair it with a coarse WIPEOUT_FIXED_DT).
//                            4 = which way the volume was read: green, every
//                            probe could see the point; amber, some could;
//                            red, none could (plain trilinear fallback)
//   WIPEOUT_GI_LAMP_NEE=0    Metal only: the bake leaves the lamps to its fixed
//                            directions again instead of sampling every lamp
//                            triangle on purpose - the old bake
//   WIPEOUT_GI_NONLINEAR=1   Metal only: read the irradiance volume's L1 probes
//                            through Hazel's non-linear reconstruction (lost by
//                            day; off)
//   WIPEOUT_GI_DETAIL=0      Metal only: no fine 2 m probes over the tunnels,
//                            the coarse 8 m volume alone - the A/B control
//   WIPEOUT_REFERENCE_SPP=n  Metal only, REMASTER at WIPEOUT_RECON=0: at every
//                            shot, stop time and accumulate a CONVERGED
//                            REFERENCE of the same frame - the sun's
//                            visibility and the ambient path-traced, the rest
//                            the game's own shading - to n samples a pixel,
//                            written beside the shot as <tag>-<t>-ref.png.
//                            The race then carries on from where it stopped.
//   WIPEOUT_REFERENCE_PATHS  paths a pixel per frame (default 4)
//   WIPEOUT_REFERENCE_BOUNCES bounces a path (default 4)
//   WIPEOUT_REFERENCE_TERMS  1 replace the sun's visibility alone, 2 the
//                            ambient alone, 3 both (default)
//   WIPEOUT_EXPLOSIONS=0     photoreal only: the 1995 fire burst instead of the
//                            new explosion (the A/B control)
//   WIPEOUT_EXPLOSION_AT=s[:n] set an explosion off on the road n sections
//                            ahead of the player (default 4) at GO+s
//   WIPEOUT_EXPLOSION_LIGHT  scale on its light pulse (default 1)
//   WIPEOUT_EXPLOSION_GLOW   scale on its flash, fire and ring (default 1)
//   WIPEOUT_TRAILS=0         photoreal only: the 1995 rocket and missile trail
//                            instead of the lit smoke and the motor (the A/B
//                            control)
//   WIPEOUT_TRAIL_DENSITY    scale on the smoke's opacity (default 1, which is
//                            The author's 1.8 of the first calibration)
//   WIPEOUT_TRAIL_LIFE       scale on how long the smoke lasts (default 1)
//   WIPEOUT_TRAIL_SPACING    metres of flight between puffs (default 1.5)
//   WIPEOUT_TRAIL_FLAME      scale on the motor's flame and its glow (default 1,
//                            The author's pick of 0.5 / 1 / 2)
//   WIPEOUT_TRAIL_LIGHT      scale on the motor's point light (default 1)
//   WIPEOUT_TRAIL_DIAMONDS=0 the motor's flame without its Mach diamonds
//   WIPEOUT_AA=n             ANTIALIASING on top of the save: 0 off, 1 FXAA,
//                            2 TAA; WIPEOUT_TAA_GAMMA (1.25, the clip box in
//                            sigma, 0 the min/max box) and _ALPHA (0.1, the
//                            new frame's share) and _JITTER (0.5 of MetalFX
//                            temporal's) tune it
//                            (photoreal only; ARRIDOS_POLISH 5)
//   WIPEOUT_FRAME_CAP=n      FRAME RATE on top of the save: 0 uncapped, 1 120,
//                            2 80, 3 60 frames a second (ARRIDOS_POLISH 4)
//   WIPEOUT_MARKS=0          photoreal only: no blast marks on the road (the
//                            A/B for ARRIDOS_POLISH 3)
//   WIPEOUT_ZAPS=0           photoreal only: the e-bolt and the quake keep the
//                            1995 green sprites - the A/B for ARRIDOS_POLISH 2
//   WIPEOUT_ZAP_COLOUR=n     their palette: 0 the 1995 green, 1 blue-white,
//                            2 a green core with blue arcs
//   WIPEOUT_ZAP_GLOW=f       a scale on all of their light (1)
//   WIPEOUT_SHIP_EXHAUST=0   photoreal only: the ships' 1995 exhaust cones
//                            instead of a flame at each nozzle (the control)
//   WIPEOUT_EXHAUST_SHAPE=0  photoreal only: every ship's flame round, 1.6
//                            times its ring's mean radius, as before 17 Oct -
//                            the control for the flames sized to each hull's
//                            own nozzle
//   WIPEOUT_TRAIL_DEBUG=1    print the puffs alive, drawn and the motors every
//                            frame
//   WIPEOUT_DISPLAY=n        open the window on display n, or "builtin" for
//                            the laptop's own panel (read by platform_sdl.c;
//                            the displays are listed at boot)
//   WIPEOUT_FULLSCREEN=1     run fullscreen at the display's own mode, as the
//                            game does with FULLSCREEN on - a run is windowed
//                            otherwise. For a soak at the size the author plays at;
//                            the `metal: scalers` line gives the size it got
//   WIPEOUT_MAG_CUSHION=n    force the GAMEPLAY page's MAG CUSHION, 0 or 1
//   WIPEOUT_XL_TRACK=n       force the GAMEPLAY page's 2097 TRACK (1-8, 2097's race order)
//   WIPEOUT_WO3_TRACK=n      race one of WipEout 3's circuits (1-8, its order; WIP3OUT)
//   WIPEOUT_XL_HIT=s:p:pts   2097 energy damage to pilot p at GO+s (a list), before the 1.5
//   WIPEOUT_LANDING_DEBUG=1  print every touchdown and every bottoming out of
//                            the player's ship: closing speed, pitch, speed
//   WIPEOUT_SHADOW_SMOOTH=0  photoreal only: ships cast their shadows from the
//                            bouncing hull, not an eased ride height
//   WIPEOUT_LAUNCH_AT=s      photoreal: force a rocket launch s seconds after
//                            the race loads (negative: that long BEFORE it); _KM its distance,
//                            _SCALE its plume, _BEARING degrees off the straight
//   WIPEOUT_CONTRAILS=n      photoreal: contrails in the sky, 0-4
//   WIPEOUT_SUN=3            Metal only: NIGHT, the moon (ARRIDOS_POLISH 8a);
//                            any WIPEOUT_SUN also overrides the save's TIME OF
//                            DAY. The night's knobs: _MOON_SCALE stops under
//                            the sun (9), _MOON_EL / _MOON_AZ where it stands
//                            (24 up; azimuth from the circuit's most open
//                            bearing), _MOON_COLOUR 0 physical / 1 cool,
//                            _MOON_SIZE x the real disc (4), _MOON_DISC its
//                            displayed level, WIPEOUT_STARS the brightest
//                            star's (0 none), WIPEOUT_NIGHT_UNDER stops under
//                            the moon's reading (3), _NIGHT_GRADE the
//                            day-for-night blue (0.7), _NIGHT_DUST the share
//                            of the haze and dust left at night (0.25),
//                            _NIGHT_TUNNEL_OFFSET the tunnels' exposure from
//                            the light ahead (6). WIPEOUT_AB=stars costs the
//                            stars
//   WIPEOUT_MARK_EMBERS=0    photoreal only: blast marks without their embers
//   WIPEOUT_SPARKS=0         photoreal only: no sparks where a hull meets a
//                            wall; WIPEOUT_SPARK_GLOW=f scales their light
//   WIPEOUT_NIGHT_LIGHTS=n   force GRAPHICS > NIGHT LIGHTS: 0 headlamps, 1
//                            powered studs (no headlamps), 2 both.
//                            WIPEOUT_LAMP_LEVEL=0 the lamps fixed to the hull
//                            rather than
//                            auto-levelled; WIPEOUT_LAMP_AIM=m where the
//                            levelled axis meets the road (metres);
//                            WIPEOUT_LAMP_LIMIT=f the most light the lamps
//                            make a surface reflect, exposed (3; 0 none); WIPEOUT_LAMP_TILES=0
//                            no tiled culling (every pixel walks every lamp);
//                            WIPEOUT_LAMP_BEAM=0 a round cone, not the flat-
//                            topped rectangle
//   WIPEOUT_TERRAIN=0        photoreal only: no terrain beyond the circuit
//   WIPEOUT_FIREBALL=0       photoreal only: the first explosion's fire puffs,
//                            not the flipbook fireball
//   WIPEOUT_STREETLAMPS=0    photoreal night only: Altima's lamp arms bare, no
//                            heads and no light; _SCALE=f their irradiance,
//                            _COLOUR=n 0 the pack's, 1 low-pressure sodium,
//                            2 high-pressure, 3 the 1995 road's tint
//   WIPEOUT_GLOBE_SCALE=f    how bright Altima's cyan globes look;
//                            WIPEOUT_GLOBE_LIGHT=f the light they cast
//   WIPEOUT_TOWN_GLOW=f      the town's light over a ridge at night, times
//                            the pack's (0 none)
//   WIPEOUT_HULL_FIX=n       force GRAPHICS > WALL CLIPPING: 0 stock, 1 the
//                            drawn hull kept out of the walls (physics untouched)
//   WIPEOUT_HULLS=0          Metal only: the ships' 1995 matte surfaces, no
//                            clear coat, metal or glass (ARRIDOS_POLISH 7);
//                            WIPEOUT_HULL_GLOSS=f the paint's roughness,
//                            WIPEOUT_HULL_DEBUG=1 each texture's class in colour
//   WIPEOUT_WALL_DEBUG=1     print, once a frame, every ship whose drawn hull
//                            is inside a wall: depth, hull part, section
//   WIPEOUT_CUSHION_STRENGTH=f, _THRESHOLD=f, _RANGE=f, _NOSE_DOWN=f
//                            override the cushion's constants (ship.h), for a
//                            sweep
//   WIPEOUT_PITCH=up|down    hold the nose up (the down key) or down (the up
//                            key) while the player's ship is in the air and
//                            1.5 s after, so landings can be measured at
//                            either attitude
//   WIPEOUT_RACE_LOOP=1      at the finish, start the race again (as RESTART
//                            on the pause menu does) instead of leaving the
//                            results screen up: three laps are about four and
//                            a half minutes and a soak is ten. QUIT still
//                            counts from the first GO. 2 alternates VENOM and
//                            RAPIER instead, loading the race again each time
//                            as choosing the other class from the menus would
//                            - each class has its own variant of the track
//   WIPEOUT_RELOAD_AT=s      load the race again through the scene switch at
//                            GO+s, as the next circuit of a championship or a
//                            second race from the menus arrives - which drops
//                            every texture made since boot. A run is one race
//                            otherwise, so anything made lazily mid-race (the
//                            explosion's textures) was never seen surviving
//                            it. The harness clock carries on through it
//   WIPEOUT_SEE_THROUGH=1    Metal only, REMASTER at WIPEOUT_RECON=0: the
//                            see-through gate. Every world surface draws its
//                            distance at its real alpha, a ray per pixel says
//                            what should be there, and each frame prints the
//                            clusters (4 px or more) where the eye reached
//                            PAST the first surface or saw sky through it -
//                            near, and inside the far fade's band - with a
//                            summary at exit. The capture shows them magenta
//                            (near) and orange (band); pair with
//                            WIPEOUT_TONEMAP=0 WIPEOUT_EV100=0 to read it.
//   WIPEOUT_HULL_DETAIL=k   CINEMATIC 1: scale the hulls' seams, grime and coat
//                           variation together (_HULL_SEAMS, _GRIME, _COAT each);
//                           WIPEOUT_LIGHT_DEBUG=17 shows them
//   WIPEOUT_CONTACT=k       CINEMATIC 1: the contact shading's strength, 0 off
//   WIPEOUT_SEE_THROUGH_AT=x,y  print the gate's numbers at one pixel every
//                            frame: what was drawn, what the ray reached, the
//                            tolerance and the blended alpha
//   WIPEOUT_SHADOW_ALPHA=0   Metal only: the sun's shadow ray treats a cut-out
//                            texture (a decal, a lattice) as solid, as before
//                            2026-10-11, instead of testing its alpha.
//   WIPEOUT_CUTOUT=0         Metal only: photoreal surfaces blend the 1995
//                            texel's alpha again instead of cutting out at half
//                            coverage - the A/B control for the gate's fix
//   WIPEOUT_FRAME_LOG=path   Metal only: every frame's GPU time and interval,
//                            as CSV at exit, for test/soak.py
//   WIPEOUT_GLOW=0           Metal only: no glow (bloom) on the photoreal path
//   WIPEOUT_GLOW_STRENGTH=f  the fraction of the glow's blur mixed in (0.04)
//   WIPEOUT_TEXEL_AA=0       Metal only: photoreal texels magnified NEAREST again,
//                            hard edges and all - the A/B control for the
//                            flicker gate's texel-edge antialiasing
//   WIPEOUT_TEXEL_SMOOTH=0   Metal only: photoreal 1995 texels magnified as crisp
//                            squares again (texel-edge AA) instead of bilinear
//   WIPEOUT_BUMP_TERMINATOR=0 Metal only: a normal-mapped surface turned away
//                            from the sun is lit where its bumps lean toward it
//                            again - the A/B control for "sun through rocks"
//   WIPEOUT_ATLAS_LINEAR=1   Metal only: the atlas filtered at every resolution,
//                            for a flicker reference under WIPEOUT_RES=4 (which
//                            otherwise samples nearest, as the GL arm does)
//   WIPEOUT_GI_DIRS=n        Metal only: directions each probe gathers along
//                            (default 256; 64 until the probe check showed
//                            its error correlated along whole stretches)
//   WIPEOUT_GI_PASSES=n      Metal only: bake passes (default 3), each a bounce
//   WIPEOUT_GI_SKY_TAIL=1    Metal only: the first pass lights what its rays
//                            hit by the open sky as well as the sun (the old
//                            bake; off by default since it errs bright)
//   WIPEOUT_GI_SUN_CAP=0     Metal only: no dedicated rays round the sun's
//                            aureole (the old sampling)
//   WIPEOUT_GI_PROBE_CHECK=n Metal only: at GO, gather every irradiance probe
//                            near the road again from its own position to n
//                            samples and print how the stored values compare
//   WIPEOUT_GI_REF_L1=1      Metal only: GI_DEBUG=3 gathers the whole sphere and
//                            reads it through the volume's L1 basis - a probe
//                            exactly at the pixel - to split basis from position
//   WIPEOUT_GI_SEEN=0        Metal only: read the volume by plain trilinear
//                            interpolation again, through walls and roofs -
//                            the A/B control for the probe visibility test
//   WIPEOUT_GI_EXACT=0       Metal only: blend the seen probes by one sample at
//                            their weighted centre again, which leaks the probes
//                            behind a wall not square to the grid - the A/B
//                            control for "sun shines through rocks"
//   WIPEOUT_GI_CELL=f        Metal only: probe spacing in world units, 1120 (8 m)
//                            unless set. The volume is sized to the world
//   WIPEOUT_GI_ALBEDO=f      Metal only: a multiplier on the bounce albedo,
//                            per triangle or the sandstone constant alike
//   WIPEOUT_GI_TRI_ALBEDO=0  Metal only: bounce every ray off the one measured
//                            sandstone constant again instead of the albedo of
//                            the triangle it hit. The A/B control
//   WIPEOUT_AERIAL=0         Metal only: no aerial perspective - the air between
//                            the camera and a surface stops scattering or
//                            dimming anything. The A/B control
//   WIPEOUT_LAMPS=0          Metal only: the content pack's tunnel lamps stop
//                            emitting, in the picture and in the volume alike.
//                            The A/B control for them
//   WIPEOUT_LAMP_SCALE=f     Metal only: a multiplier on every lamp's strength
//   WIPEOUT_LAMP_VISIBLE=f   Metal only: how bright a lamp LOOKS, as a fraction of
//                            the light it casts - the strips on the wall only;
//                            the irradiance volume still bakes the full strength
//   WIPEOUT_PAD_GLOW=f       Metal only: how strongly the boost and live pickup
//                            pads glow, in the sun's units (1.5; 0 is the pads as
//                            road paint, the A/B control)
//   WIPEOUT_TUNNEL_EXPOSURE=1 Metal only: expose an enclosed stretch at one fixed
//                            EV100 at every sun (0 is the A/B control: the
//                            open-air meter, clamped to the mood, everywhere)
//   WIPEOUT_TUNNEL_EV=f      the EV100 a tunnel is exposed at (2.5)
//   WIPEOUT_TONEMAP_TOE=f    Metal only: how much of the tonemap's toe - PBR
//                            Neutral's offset of up to 0.04, which crushes the
//                            shade - is applied, 0-1 (0; 1 is Khronos' own,
//                            and the A/B control)
//   WIPEOUT_AO=0             Metal only: no ray-traced ambient occlusion - the
//                            ambient is the irradiance volume's alone again.
//                            The A/B control
//   WIPEOUT_AO_RADIUS=u      how far its rays reach, in world units (420, 3 m)
//   WIPEOUT_AO_RAYS=n        directions over the whole sphere (16; about half
//                            face into the surface and are skipped)
//   WIPEOUT_AO_STRENGTH=f    how much of it the ambient takes, 0-1 (1)
//   WIPEOUT_GI_OCC=f         Metal only: how much of the 1995 face level still
//                            counts as occlusion against the volume, 0-1
//   WIPEOUT_AUTO_EXPOSURE=0  Metal only: the exposure meter off, back to the
//                            fixed EV100 of 3. The A/B control for the meter.
//                            WIPEOUT_EV100 switches it off too
//   WIPEOUT_EXPOSURE_CARD=f  Metal only: the linear value a sunlit horizontal
//                            18% grey card renders at - the calibration
//   WIPEOUT_EXPOSURE_COMP=f  Metal only: how much of the change in light
//                            between suns the exposure takes out, 0-1. 1 is a
//                            pure incident meter; NOON is the pivot and never
//                            moves
//   WIPEOUT_EXPOSURE_RANGE=f Metal only: how far, in EV, the reading where the
//                            camera is may move from the open-ground reading
//   WIPEOUT_EXPOSURE_ADAPT=s Metal only: seconds of game time to cover 90% of
//                            any change in the reading
//   WIPEOUT_EXPOSURE_LOOKAHEAD=s  how many seconds of road ahead, at the
//                            ship's speed, the meter reads (default 0.75)
//   WIPEOUT_EXPOSURE_DEBUG=1 Metal only: print the meter every frame - EV, the
//                            step, the target, both readings, how open the
//                            road ahead is and the ambient read along it
//   WIPEOUT_SMOOTH_NORMALS=0 photoreal only: light the track and the scene with
//                            their flat per-face normals again, as before the
//                            crease-angle smoothing. The A/B control for it
//   WIPEOUT_TERRAIN_CREASE=d the crease angle for scenery both of whose faces
//                            are terrain in the content pack (default 65); the
//                            rest of the scenery and the track use 35
//   WIPEOUT_ROAD_CLOSE=t     Metal only: how wide a 1995 road line, in texels,
//                            is closed over rather than painted as bare
//                            asphalt (default 1.5). 0 keeps the tile's thin
//                            panel lines - the A/B control
//   WIPEOUT_ROAD_BASE=0      Metal only: road paint starts at a fixed 0.06 again
//                            rather than above each tile's own base colour -
//                            so the purple Arridos deck is paint, not asphalt
//   WIPEOUT_DRAW_DISTANCE=u  Metal only: how far a photoreal frame draws, in
//                            world units (320000 - the whole circuit, with
//                            reversed-Z); 64000 or less is the stock line and
//                            depth convention again
//   WIPEOUT_DRAPE=0          no DRAPE under the scenery's open bottom edges or
//                            raised track - both as the 1995 data has them (the
//                            A/B control); 1 the scenery's only, 2 the track's
//                            embankments only, 3 both (default); WIPEOUT_DRAPE_TAPER=f how far out
//                            the drape flares per unit of drop (default 0.25);
//                            WIPEOUT_DRAPE_DEBUG=1 draws it magenta and prints
//                            what it hung from
//   WIPEOUT_SHROUD=n         the rock over the scenery the pack shrouds (Altima's
//                            cave shell): 0 none, 1 a MOUND over the valley floor's
//                            copy of the shell, 2 the mound with the floor left out
//                            from under the shell (default), 3 session 3's 14 m
//                            skin. WIPEOUT_SHROUD_UP=m the mound's roof over the
//                            shell's (15), _SIDE=k the walls' reach as a multiple
//                            of the tube's radius (0.6), _CAP=m the most of that
//                            radius counted (50)
//   WIPEOUT_HILL=0           no hill over the shroud (session 5: the mound was
//                            still a tube; the hill fills the hollow round it,
//                            the mouths left as portals). WIPEOUT_HILL_REACH=m
//                            its closing radius (80), _CLEAR=m its crest over
//                            the shell's roof (12), _PORTAL=m the half-width of
//                            the cut round a road at a mouth (45)
//   WIPEOUT_FOREST=0         no conifers on the terrain's forest stands
//                            (session 4); WIPEOUT_FOREST_DENSITY=f scales the count
//   WIPEOUT_PIERS=0          no piers under raised road (session 7)
//   WIPEOUT_FOREST_DEBUG=1   print how far each tree was moved onto the drawn
//                            ground, the worst ones, and paint the moved
//                            ones red (session 7)
//   WIPEOUT_HILL_ZONE=f      the no-hill zone round a mouth, in portal
//                            half-widths (1.5)
//   WIPEOUT_HILL_DOME=m      the hill's dome, metres above the shell's local
//                            top (the pack's, Altima 50; 0 the closing alone)
//   WIPEOUT_HILL_BUMPS=k     scale of the hill's noise bumps (1; 0 the smooth
//                            closing of session 5).
//   WIPEOUT_HILL_SPAN=m      a hill triangle spanning more than this vertically
//                            is a wall and is not drawn (12).
//   WIPEOUT_VALLEY_FLOOR=0   the terrain sunk out of sight near the circuit
//                            again, rather than laid under the 1995 ground
//   WIPEOUT_LAMP_SURFACES=0  Metal only: the tunnel lamp textures keep their
//                            1995 painting - black and white, texel squares -
//                            on walls and road alike
//   WIPEOUT_AO_SCENE=0       bake the AO against the track alone, as it was
//                            before scene.prm joined the occluders - the A/B
//                            control for that change
//   WIPEOUT_SHAFT_DEBUG=1    print when the light-shaft gate opens and closes,
//                            with the section it happened in
//   WIPEOUT_RAND_POKE_AT=<s> re-seed the process-wide libc rand() and draw from
//                            it this many seconds after GO, with a seed taken
//                            off the wall clock. The stand-in for what creating
//                            a MetalFX scaler does to rand() (PHOTOREAL.md M1)
//                            until Metal is linked. The point is that the
//                            disturbance is NOT reproducible: a seeded run that
//                            still matches its control has proved the game's own
//                            generator is isolated, rather than repeated the
//                            same disturbance twice. Prints to stderr, so the
//                            stdout a gate diffs is unchanged
//   WIPEOUT_FIRE_AT=8.0:11   give the player weapon type n at this many seconds
//                            after GO and fire it at once, bypassing both the
//                            pickup and the input. Types are WEAPON_TYPE_* in
//                            weapon.h (1 mine, 2 missile, 3 rocket, 5 ebolt,
//                            6 flare, 7 rev con, 8 shield, 9 turbo, 10 super
//                            rocket, 11 quake). A homing type acquires its
//                            target first, as a held one would. A weapon cannot
//                            otherwise be fired under a scripted run, and a
//                            pickup cannot be chosen
//   WIPEOUT_INCOMING_AT=8.0:2  an AI ship fires weapon type n at the player (a list: 8:2,9:2)
//                            this many seconds after GO, as if from two
//                            sections behind - the projectile is placed there,
//                            no ship moves. The scripted player starts last
//                            and never steers, so no AI is ever "just behind"
//                            it, which is the only place the AI fires from;
//                            the player-as-victim half of every homing weapon
//                            (the e-bolt's yank, the rev con's mirror, a flare
//                            taking the hit) is unreachable without it.
//                            Projectiles only: 2 missile, 3 rocket, 5 ebolt,
//                            7 rev con
//   WIPEOUT_AI_DECIDE=8.0:60  the AI ship nearest the player runs its armed
//                            "just behind" attack decision this many seconds
//                            after GO with this chance (0-63: below 48 it
//                            blocks, above it announces and fires 1.1 s
//                            later - see ship_ai_decide_attack for the bands).
//                            The scripted player is last, so that decision
//                            never runs on its own under a run; this is how
//                            the AI WEAPONS bands are exercised at all
//   WIPEOUT_GRUDGE_AT=3.0:6  the AI ship closest behind pilot n is handed a
//                            grudge against n, and a pickup to spend on it,
//                            this many seconds after GO - the RIVALS spend path.
//                            Under a run nothing hits an AI ship from a place
//                            it could answer (every shot goes forward, and the
//                            shooter stays behind), so a planted grudge is the
//                            only way to watch one being spent
//   WIPEOUT_GRUDGE_EVERY=12  every this many seconds after GO, the AI ship
//                            closest behind the player (within 10 sections)
//                            takes one grudge against it and NO pickup - the
//                            player's own hits on the field, which the harness
//                            never lands, standing in for RIVALS
//   WIPEOUT_HOLD_RANK=3      under PRO autopilot the player never passes the AI
//                            ship placed one above this rank, so it races the
//                            whole run in that place with the field round it -
//                            how the AI's attacks on a player in 3rd are
//                            counted (the scripted player otherwise finishes
//                            last, or PRO leads alone)
//   WIPEOUT_AI_ATTACK=56,1,1  the running AI DIFFICULTY's attack row in
//                            ship_ai.c, replaced: fire_from (a just-behind
//                            look fires at or above this chance of 64; 48 is
//                            one in four), one_look, one_shot - how a tuning
//                            is measured without a rebuild
//   WIPEOUT_AI_PACE=1.1      the running AI DIFFICULTY's pace multiplier
//                            (ship.c: top speed and acceleration go as its
//                            square root times the team's), replaced
//   WIPEOUT_AI_CATCHUP=1.1   the running AI DIFFICULTY's catch-up multiplier
//                            on a ship left behind (ship_ai.c), replaced
//   WIPEOUT_PRO_PACE=3410    under PRO autopilot, this pace (the AI's units)
//                            instead of the best AI's plus ten per cent - a
//                            fixed yardstick against which every difficulty's
//                            field can be raced; 3410 is a Venom's own top
//                            speed on a straight
//   WIPEOUT_STEER=8.0:left:1.0  hold a steering key (left or right) from this
//                            many seconds after GO for this long, so a
//                            steering response can be read off a capture -
//                            the rev con's mirror is only visible that way
//   WIPEOUT_WEAPON_DEBUG=1   print every weapon fired, every ship a weapon
//                            hits with its speed before and after, and a
//                            standings line every two seconds so the cost of a
//                            hit can be read off as sections lost
//   WIPEOUT_DRAW_LEAD=0      draw the hulls and the camera at the last step
//                            simulated, with no lead (the control; race.c)
//   WIPEOUT_QUIT_AFTER_REPLAY=3  exit this many seconds after a replay
//                            started by WIPEOUT_REPLAY_AT ends (the showcase
//                            reel: a stretch of race, its replay, the next)
//   WIPEOUT_REPLAY_CHECK=1   check a replay against the race it recorded:
//                            every ship field at the grid, recorded against
//                            put back, and a hash of the simulation after
//                            every step, so the first step a playback leaves
//                            the race is named, with the ships that left it
//   WIPEOUT_AUDIO_DEBUG=1    print the tunnel reverb's target as it rises and
//                            falls, with the section and its enclosure - how
//                            the reverb gate is judged, not by ear
//   WIPEOUT_RESCUE_AT=6.0    throw the player off the track this many seconds
//                            after GO, so the rescue droid can be timed. A
//                            rescue cannot be provoked by scripted input - the
//                            harness holds the accelerator and drives forward -
//                            so without this the droid path is unreachable and
//                            untestable. Prints RESCUE begin/end with the
//                            elapsed time, which is the measurement

// 256, not 16: the flicker gate (test/flicker.py) wants runs of consecutive
// ticks - three stretches of 40 frames is 120 shots.
#define AUTOPILOT_SHOTS_MAX 256
#define AUTOPILOT_ENTERS_MAX 32
#define AUTOPILOT_KEYS_MAX 128   // 32 until 14 Nov: test/menushots.py walks every menu page in one run

// Every name the harness reads. An unrecognised WIPEOUT_* in the environment
// used to be silently ignored - env_int returns the fallback for anything it
// does not know - so a stale recipe, or a typo in the control variable of an
// A/B, still ran, still wrote PNGs, and quietly produced images that were not
// comparable with the ones it was meant to. Now it is named at boot.
static const char *known_names[] = {
	"WIPEOUT_AUTOPILOT", "WIPEOUT_ENTERS", "WIPEOUT_ENTER_START", "WIPEOUT_ENTER_GAP",
	"WIPEOUT_SHOTS", "WIPEOUT_SHOT_DIR", "WIPEOUT_TAG", "WIPEOUT_QUIT", "WIPEOUT_TIMEOUT",
	"WIPEOUT_FIXED_DT", "WIPEOUT_NO_THRUST", "WIPEOUT_SHOWCASE", "WIPEOUT_LOOK", "WIPEOUT_SEED", "WIPEOUT_NO_VSYNC",
	"WIPEOUT_MOVIE", "WIPEOUT_MOVIE_FPS", "WIPEOUT_MOVIE_SIZE", "WIPEOUT_MOVIE_FROM", "WIPEOUT_MOVIE_AT", "WIPEOUT_MOVIE_SECONDS", "WIPEOUT_MOVIE_MBPS", "WIPEOUT_MOVIE_SHARE", "WIPEOUT_MOVIE_SHARE_MBPS", "WIPEOUT_MOVIE_QUIT", "WIPEOUT_MOVIE_ARM", "WIPEOUT_MOVIE_DIR", "WIPEOUT_FEED_HAZE", "WIPEOUT_VIBE_STRENGTH", "WIPEOUT_TERRAIN_LOD", "WIPEOUT_TERRAIN_DIAG", "WIPEOUT_VECTOR_AUDIT", "WIPEOUT_VECTOR_HUD_SCENE", "WIPEOUT_VIBE_EQ", "WIPEOUT_VIBE_SYNC_MS", "WIPEOUT_STUD_PERSPECTIVE", "WIPEOUT_SMOKE_LAMP", "WIPEOUT_ROAD_KEEP", "WIPEOUT_STUD_CUSTOM", "WIPEOUT_XL_HALO", "WIPEOUT_STUD_FAR", "WIPEOUT_KEYS", "WIPEOUT_SHOTS_FROM_BOOT", "WIPEOUT_MUTE", "WIPEOUT_RES", "WIPEOUT_POST",
	"WIPEOUT_DRAW_STATS", "WIPEOUT_ENTERS_ON_GAME_CLOCK",
	"WIPEOUT_ENHANCED", "WIPEOUT_BLOOM", "WIPEOUT_SSAO", "WIPEOUT_BAKED_AO",
	"WIPEOUT_SHIP_LIGHTING", "WIPEOUT_FOG", "WIPEOUT_SPEED_FX", "WIPEOUT_LIGHT_SHAFTS", "WIPEOUT_EMISSIVE",
	"WIPEOUT_FIXED_STEP", "WIPEOUT_SSAO_DEBUG", "WIPEOUT_LIGHT_DEBUG",
	"WIPEOUT_SPEED_FORCE", "WIPEOUT_SHAFT_FORCE", "WIPEOUT_CIRCUIT", "WIPEOUT_CLASS",
	"WIPEOUT_PILOT",
	"WIPEOUT_RENDERER", "WIPEOUT_WINDOW",
	// Read by platform_metal.m, not by this file - but they have to be named
	// here or the run warns about its own recipe.
	"WIPEOUT_METAL_PROBE", "WIPEOUT_EDR", "WIPEOUT_ATLAS_DUMP",
	"WIPEOUT_RECON", "WIPEOUT_JITTER_X", "WIPEOUT_JITTER_Y", "WIPEOUT_JITTER_SCALE",
	"WIPEOUT_MFX_CREATE_AT", "WIPEOUT_MIP_BIAS", "WIPEOUT_MOTION", "WIPEOUT_REACTIVE", "WIPEOUT_MFX_BYPASS", "WIPEOUT_MFX_RESET", "WIPEOUT_RECON_SCALE", "WIPEOUT_JITTER_FIXED",
	"WIPEOUT_REMASTER", "WIPEOUT_EV100", "WIPEOUT_TONEMAP", "WIPEOUT_SUN", "WIPEOUT_SKY_SCALE",
	"WIPEOUT_PACK", "WIPEOUT_HAZE", "WIPEOUT_DUST", "WIPEOUT_DUST_HEIGHT", "WIPEOUT_CLOUDS", "WIPEOUT_CLOUD_COVER", "WIPEOUT_SHIMMER", "WIPEOUT_SHIMMER_DEBUG", "WIPEOUT_WORLD_LIGHT", "WIPEOUT_BAKED_STRENGTH", "WIPEOUT_SUN_OCC", "WIPEOUT_AMBIENT", "WIPEOUT_SUN_SHADOW", "WIPEOUT_SHADOW_BIAS", "WIPEOUT_SHADOW_STRENGTH", "WIPEOUT_SHADOW_SKIP",
	"WIPEOUT_SHADOW_FILTER", "WIPEOUT_SHADOW_PREPASS", "WIPEOUT_PENUMBRA",
	"WIPEOUT_MATERIALS", "WIPEOUT_MAT_BUMP", "WIPEOUT_MAT_SPEC", "WIPEOUT_ROAD_TINT", "WIPEOUT_MAT_MACRO", "WIPEOUT_MAT_HEX", "WIPEOUT_MAT_HEX_SKIP", "WIPEOUT_MAT_FAR", "WIPEOUT_MAT_FAR_AMOUNT", "WIPEOUT_AB_FRAMES", "WIPEOUT_AB", "WIPEOUT_AIR_SHADOW", "WIPEOUT_AIR_POINTS", "WIPEOUT_AIR_STRENGTH", "WIPEOUT_MAT_DEBUG", "WIPEOUT_MAT_ANISO",
	"WIPEOUT_MISSILE_GUIDE", "WIPEOUT_LIGHTS", "WIPEOUT_LIGHTS_DEBUG", "WIPEOUT_LIGHTS_KB_TEST", "WIPEOUT_DESK_KEYBOARD", "WIPEOUT_GRAVITY_PULL", "WIPEOUT_VEC_SKY", "WIPEOUT_VEC_SKY_STARS", "WIPEOUT_VIBE_EQ_MIRROR", "WIPEOUT_VEC_START_GLOW", "WIPEOUT_TT_ENDLESS", "WIPEOUT_LEAN", "WIPEOUT_CAPTION", "WIPEOUT_CAPTION_PLAIN", "WIPEOUT_DYNAMIC_UP", "WIPEOUT_DYN_DEBUG", "WIPEOUT_MUSIC", "WIPEOUT_TRACK_MAP", "WIPEOUT_MAP_MARKER", "WIPEOUT_HOLD_GAP", "WIPEOUT_GI", "WIPEOUT_GI_CELL", "WIPEOUT_GI_ALBEDO", "WIPEOUT_GI_OCC", "WIPEOUT_GI_DEBUG", "WIPEOUT_GI_TRI_ALBEDO", "WIPEOUT_GI_LAMP_NEE", "WIPEOUT_ENCLOSURE_RANGE", "WIPEOUT_DRAPE", "WIPEOUT_VALLEY_FLOOR", "WIPEOUT_SHROUD", "WIPEOUT_SHROUD_UP", "WIPEOUT_SHROUD_SIDE", "WIPEOUT_SHROUD_CAP", "WIPEOUT_HILL", "WIPEOUT_HILL_REACH", "WIPEOUT_HILL_CLEAR", "WIPEOUT_HILL_PORTAL", "WIPEOUT_HILL_BUMPS", "WIPEOUT_HILL_WOODS", "WIPEOUT_HILL_SPAN", "WIPEOUT_HILL_DOME", "WIPEOUT_HILL_ZONE", "WIPEOUT_PIERS", "WIPEOUT_FOREST_DEBUG", "WIPEOUT_SPRITE_DEBUG", "WIPEOUT_FOREST", "WIPEOUT_FOREST_DENSITY", "WIPEOUT_TERRAIN_PREPASS", "WIPEOUT_TERRAIN_GI", "WIPEOUT_TERRAIN_EARLY", "WIPEOUT_SURFACE_HUE", "WIPEOUT_DRAPE_TAPER", "WIPEOUT_DRAPE_DEBUG", "WIPEOUT_GI_NONLINEAR", "WIPEOUT_GI_SEEN", "WIPEOUT_GI_EXACT", "WIPEOUT_GI_DETAIL", "WIPEOUT_GI_REF_L1", "WIPEOUT_REFERENCE_SPP", "WIPEOUT_REFERENCE_PATHS", "WIPEOUT_REFERENCE_BOUNCES", "WIPEOUT_REFERENCE_TERMS", "WIPEOUT_GI_PASSES", "WIPEOUT_GI_SKY_TAIL", "WIPEOUT_REFERENCE_LIFT", "WIPEOUT_REFERENCE_L1", "WIPEOUT_GI_PROBE_CHECK", "WIPEOUT_GI_DIRS", "WIPEOUT_GI_SUN_CAP", "WIPEOUT_GI_PROBE_CHECK_REACH", "WIPEOUT_GI_PROBE_CHECK_SECTIONS", "WIPEOUT_EXPLOSIONS", "WIPEOUT_EXPLOSION_AT", "WIPEOUT_EXPLOSION_LIGHT", "WIPEOUT_EXPLOSION_GLOW", "WIPEOUT_TRAILS", "WIPEOUT_TRAIL_DENSITY", "WIPEOUT_TRAIL_LIFE", "WIPEOUT_TRAIL_SPACING", "WIPEOUT_TRAIL_FLAME", "WIPEOUT_TRAIL_LIGHT", "WIPEOUT_TRAIL_DIAMONDS", "WIPEOUT_SHIP_EXHAUST", "WIPEOUT_EXHAUST_SHAPE", "WIPEOUT_TRAIL_DEBUG", "WIPEOUT_ZAPS", "WIPEOUT_MARKS", "WIPEOUT_FRAME_CAP", "WIPEOUT_AA", "WIPEOUT_TAA_GAMMA", "WIPEOUT_TAA_ALPHA", "WIPEOUT_TAA_JITTER", "WIPEOUT_ZAP_COLOUR", "WIPEOUT_ZAP_GLOW", "WIPEOUT_DISPLAY", "WIPEOUT_FULLSCREEN", "WIPEOUT_RACE_LOOP", "WIPEOUT_MAG_CUSHION", "WIPEOUT_LANDING_DEBUG", "WIPEOUT_WALL_DEBUG", "WIPEOUT_SPARKS", "WIPEOUT_SPARK_GLOW", "WIPEOUT_LAUNCH_AT", "WIPEOUT_LAUNCH_KM", "WIPEOUT_LAUNCH_SCALE", "WIPEOUT_LAUNCH_BEARING", "WIPEOUT_CONTRAILS", "WIPEOUT_SKY_DEBUG", "WIPEOUT_MOON_SCALE", "WIPEOUT_MOON_EL", "WIPEOUT_MOON_AZ", "WIPEOUT_MOON_COLOUR", "WIPEOUT_NIGHT_UNDER", "WIPEOUT_NIGHT_GRADE", "WIPEOUT_MOON_SIZE", "WIPEOUT_MOON_PHASE", "WIPEOUT_RAIN_LENS", "WIPEOUT_SOFT_BUMP", "WIPEOUT_AI_LINE", "WIPEOUT_AI_LINE_DEBUG", "WIPEOUT_AI_CLIP_DEBUG", "WIPEOUT_AI_FIELD_SCALE", "WIPEOUT_AI_BAND", "WIPEOUT_AI_BAND_FAR", "WIPEOUT_AI_BAND_STEP", "WIPEOUT_AI_BAND_CAP", "WIPEOUT_AI_BAND_BASE", "WIPEOUT_AI_STANDOFF", "WIPEOUT_AI_STRING", "WIPEOUT_AI_BEHIND", "WIPEOUT_AI_ROWS_POW", "WIPEOUT_AI_WALLS", "WIPEOUT_AI_CURVE", "WIPEOUT_AI_ERRORS", "WIPEOUT_AI_TRAFFIC", "WIPEOUT_AI_FIGHT", "WIPEOUT_VIBE_AURORA", "WIPEOUT_RAIN_RINGS", "WIPEOUT_MOON_DISC", "WIPEOUT_STARS", "WIPEOUT_NIGHT_DUST", "WIPEOUT_NIGHT_SHEEN", "WIPEOUT_LIT_SPRITES", "WIPEOUT_HEADLAMPS", "WIPEOUT_LAMP_SHADOWS", "WIPEOUT_HEADLAMP_SCALE", "WIPEOUT_BEAMS", "WIPEOUT_HEADLAMP_COLOUR", "WIPEOUT_CATSEYES", "WIPEOUT_CATSEYE_GLOW", "WIPEOUT_CATSEYE_STYLE", "WIPEOUT_CATSEYE_FAILING", "WIPEOUT_PLUMES", "WIPEOUT_WATER", "WIPEOUT_TUNNEL_LIGHTS", "WIPEOUT_SNOW", "WIPEOUT_GPU_PASSES", "WIPEOUT_DEPTH_REUSE", "WIPEOUT_RENDER_SCALE", "WIPEOUT_VISUALS", "WIPEOUT_OUTPUT_RES", "WIPEOUT_OUTPUT_SIZE", "WIPEOUT_BAKED_KEEP", "WIPEOUT_HULL_TINT", "WIPEOUT_FXAA_SUBPIX", "WIPEOUT_SHIELD_GLOW", "WIPEOUT_AIRGLOW", "WIPEOUT_SPOT_GAIN", "WIPEOUT_SPRAY", "WIPEOUT_RAIN_FLOOR", "WIPEOUT_SFX_DUMP", "WIPEOUT_AB_SCALE", "WIPEOUT_BEAM_DIV", "WIPEOUT_DRIFTS", "WIPEOUT_FROST", "WIPEOUT_FROST_HEAT", "WIPEOUT_FROST_FEATHER", "WIPEOUT_FROST_SPARKLE", "WIPEOUT_FROST_SCATTER", "WIPEOUT_WIND_SOUND", "WIPEOUT_SNOW_WIND", "WIPEOUT_SNOW_DEBUG", "WIPEOUT_FALL_LOCAL", "WIPEOUT_XL_WATERFALL", "WIPEOUT_FOLIAGE_GAIN", "WIPEOUT_UV_LIGHT", "WIPEOUT_SIGN_GLOW", "WIPEOUT_TRACK_AMBIENCE", "WIPEOUT_DECALS", "WIPEOUT_DECAL_DEBUG", "WIPEOUT_STORM_RECORDED", "WIPEOUT_FINISHES", "WIPEOUT_AEROSOL", "WIPEOUT_EXPOSURE_BIAS", "WIPEOUT_AEROSOL_G", "WIPEOUT_NIGHT_LIGHTS", "WIPEOUT_LAMP_LEVEL", "WIPEOUT_LAMP_AIM", "WIPEOUT_LAMP_BEAM", "WIPEOUT_LAMP_LIMIT", "WIPEOUT_LAMP_TILES", "WIPEOUT_TERRAIN", "WIPEOUT_FIREBALL", "WIPEOUT_HDR_PEAK", "WIPEOUT_HDR_COMPARE", "WIPEOUT_NIGHT_PAD", "WIPEOUT_NIGHT_GLOW", "WIPEOUT_NIGHT_TUNNEL_OFFSET", "WIPEOUT_SHADOW_SMOOTH", "WIPEOUT_MARK_EMBERS", "WIPEOUT_HULL_FIX", "WIPEOUT_HULLS", "WIPEOUT_HULL_GLOSS", "WIPEOUT_HULL_DEBUG", "WIPEOUT_CUSHION_STRENGTH", "WIPEOUT_CUSHION_THRESHOLD", "WIPEOUT_CUSHION_RANGE", "WIPEOUT_CUSHION_NOSE_DOWN", "WIPEOUT_PITCH", "WIPEOUT_RELOAD_AT", "WIPEOUT_SEE_THROUGH", "WIPEOUT_SEE_THROUGH_AT", "WIPEOUT_CUTOUT", "WIPEOUT_SHADOW_ALPHA", "WIPEOUT_ATLAS_LINEAR", "WIPEOUT_TEXEL_AA", "WIPEOUT_BUMP_TERMINATOR", "WIPEOUT_TEXEL_SMOOTH", "WIPEOUT_GLOW", "WIPEOUT_GLOW_STRENGTH", "WIPEOUT_FRAME_LOG", "WIPEOUT_LAMPS", "WIPEOUT_LAMP_SCALE", "WIPEOUT_LAMP_VISIBLE", "WIPEOUT_PAD_GLOW", "WIPEOUT_TUNNEL_EXPOSURE", "WIPEOUT_TUNNEL_EV", "WIPEOUT_TONEMAP_TOE", "WIPEOUT_AO", "WIPEOUT_AO_RADIUS", "WIPEOUT_AO_RAYS", "WIPEOUT_AO_STRENGTH", "WIPEOUT_AERIAL", "WIPEOUT_MIST", "WIPEOUT_MIST_MOOD", "WIPEOUT_MIST_DEBUG", "WIPEOUT_FLARES", "WIPEOUT_LOADING", "WIPEOUT_DUMP_TRI", "WIPEOUT_HUD_UPSCALE", "WIPEOUT_SEAL", "WIPEOUT_TERRAIN_PROBE", "WIPEOUT_TERRAIN_DEBUG", "WIPEOUT_TRACK_DEBUG", "WIPEOUT_STORM", "WIPEOUT_STORM_AT", "WIPEOUT_STORM_DEBUG", "WIPEOUT_STORM_VOLUME", "WIPEOUT_FLOOR_PITS", "WIPEOUT_HULL_DETAIL", "WIPEOUT_HULL_SEAMS", "WIPEOUT_HULL_GRIME", "WIPEOUT_HULL_COAT", "WIPEOUT_CONTACT", "WIPEOUT_CAMERA", "WIPEOUT_CAMERA_DEBUG", "WIPEOUT_CAMERA_LAG", "WIPEOUT_CAMERA_LEAN", "WIPEOUT_CAMERA_LOOK", "WIPEOUT_CAMERA_SHAKE", "WIPEOUT_CAMERA_KICK", "WIPEOUT_MOTION_BLUR", "WIPEOUT_MBLUR_SHUTTER", "WIPEOUT_MBLUR_DEBUG", "WIPEOUT_LENS", "WIPEOUT_GRAIN", "WIPEOUT_GRADE", "WIPEOUT_GRADE_STRENGTH", "WIPEOUT_GRADE_SPLIT", "WIPEOUT_PAPER_WHITE", "WIPEOUT_BLACKS", "WIPEOUT_LENS_DEBUG", "WIPEOUT_EXHAUST_HAZE", "WIPEOUT_ROAD_DUST", "WIPEOUT_REFLECT", "WIPEOUT_WET", "WIPEOUT_REPLAY_AT", "WIPEOUT_QUIT_AFTER_REPLAY", "WIPEOUT_REPLAY_CHECK", "WIPEOUT_REPLAY_SEED", "WIPEOUT_REPLAY_PIP", "WIPEOUT_REPLAY_SHOTS", "WIPEOUT_WIDE", "WIPEOUT_MBLUR_FULL", "WIPEOUT_DUST_VORTEX", "WIPEOUT_POST_FULL", "WIPEOUT_REFLECT_DIV", "WIPEOUT_AO_WEAVE", "WIPEOUT_HALF_DENOISE", "WIPEOUT_GI_LAMP_LIST", "WIPEOUT_REFLECT_HONEST", "WIPEOUT_GI_ASYNC", "WIPEOUT_GI_SLICE", "WIPEOUT_GI_SLICE_MS", "WIPEOUT_GI_START_ASYNC", "WIPEOUT_WATER_CHOP", "WIPEOUT_CORRIDOR_PROBE", "WIPEOUT_HULL_ENV", "WIPEOUT_HULL_SHEEN", "WIPEOUT_HULL_ALBEDO", "WIPEOUT_SHIELD_FX", "WIPEOUT_SHIELD_BEND", "WIPEOUT_MINES", "WIPEOUT_CHASE_FAR", "WIPEOUT_SOFT_SHADOW", "WIPEOUT_COCKPIT_EYE", "WIPEOUT_PLACE_MARKERS", "WIPEOUT_MIST_PACK", "WIPEOUT_MIST_LEVEL", "WIPEOUT_MIST_DEPTH", "WIPEOUT_FIELDS", "WIPEOUT_FIELD_SIZE", "WIPEOUT_HEDGES", "WIPEOUT_ROCKS", "WIPEOUT_ROCK_OBJECT", "WIPEOUT_FIELD_DEBUG", "WIPEOUT_ROCK_SIZE", "WIPEOUT_SCRUB", "WIPEOUT_SLOPE_GRASS", "WIPEOUT_WEAPON_BANK", "WIPEOUT_XL_VFD", "WIPEOUT_WEAPON_CAM", "WIPEOUT_BILLBOARD_CAM", "WIPEOUT_AO_SHIPS", "WIPEOUT_EXHAUST_LIGHT", "WIPEOUT_CAL_BLACK", "WIPEOUT_CAL_PEAK", "WIPEOUT_NIGHT_LIFT", "WIPEOUT_NIGHT_FILL", "WIPEOUT_CLOUD_DECK", "WIPEOUT_CLOUD_DECK_FAIR", "WIPEOUT_SKY_TRAFFIC", "WIPEOUT_TRAFFIC_AT", "WIPEOUT_MEADOW_VAR", "WIPEOUT_GRASS", "WIPEOUT_CROWD", "WIPEOUT_CROWD_T", "WIPEOUT_NEAR_TREES", "WIPEOUT_NEAR_TREE_M", "WIPEOUT_FOLIAGE", "WIPEOUT_DECK_SKIP", "WIPEOUT_GI_LAMP_GRID", "WIPEOUT_GI_LAMP_REACH_M", "WIPEOUT_AA_SCENE", "WIPEOUT_SMOKE_HALF", "WIPEOUT_DUST_WAKE", "WIPEOUT_DUST_PALE", "WIPEOUT_DYNAMIC_RES", "WIPEOUT_TERRAIN_RAYS", "WIPEOUT_FIREWORKS", "WIPEOUT_FIREWORKS_AT", "WIPEOUT_WEATHER", "WIPEOUT_DOF", "WIPEOUT_SOUND_LAYERS", "WIPEOUT_VECTOR", "WIPEOUT_VECTOR_LINE", "WIPEOUT_VECTOR_FILL", "WIPEOUT_VECTOR_WIDTH", "WIPEOUT_VECTOR_GLOW", "WIPEOUT_VECTOR_HEAT", "WIPEOUT_VECTOR_POSTERS", "WIPEOUT_SIGN_DEBUG", "WIPEOUT_NIGHT_FOLLOW", "WIPEOUT_LANDMARKS", "WIPEOUT_NEON", "WIPEOUT_PACK_SET", "WIPEOUT_VECTOR_PALETTE", "WIPEOUT_VECTOR_MIX", "WIPEOUT_VECTOR_PLUS", "WIPEOUT_RPP_TEAM", "WIPEOUT_RPP_UNDERGLOW", "WIPEOUT_RPP_TUBE", "WIPEOUT_RPP_UV", "WIPEOUT_RPP_FRINGE", "WIPEOUT_RPP_STUDS", "WIPEOUT_RPP_LADDER", "WIPEOUT_RPP_RINGS", "WIPEOUT_RPP_RING_LINES", "WIPEOUT_RPP_TRAILWAVE", "WIPEOUT_RPP_SUN", "WIPEOUT_RPP_HORIZON", "WIPEOUT_RPP_STARS", "WIPEOUT_RPP_RIPPLE", "WIPEOUT_RPP_DRONES", "WIPEOUT_RPP_FORM", "WIPEOUT_RPP_LANDMARKS", "WIPEOUT_RPP_CITY", "WIPEOUT_RPP_BEARING", "WIPEOUT_VIBE_SURVEY", "WIPEOUT_RPP_DROP", "WIPEOUT_RPP_PERSIST", "WIPEOUT_VECTOR_CLEAN", "WIPEOUT_RPP_PERSIST_ALL", "WIPEOUT_VECTOR_TRACE", "WIPEOUT_VECTOR_CLEAN_BIAS", "WIPEOUT_VECTOR_HUD", "WIPEOUT_MENU_STYLE", "WIPEOUT_UI_SCALE", "WIPEOUT_TEXT_CLASH", "WIPEOUT_SMOKE_LAST", "WIPEOUT_FX_LOD", "WIPEOUT_AIR_NIGHT", "WIPEOUT_SHADOW_HALF", "WIPEOUT_NEAR_MERGE", "WIPEOUT_BEAM_THIRD", "WIPEOUT_STREAK_SHORT", "WIPEOUT_FAR_CHEAP", "WIPEOUT_FAR_M", "WIPEOUT_LADDER", "WIPEOUT_XL_TRACK", "WIPEOUT_WO3_TRACK", "WIPEOUT_XL_HIT", "WIPEOUT_TUNNEL_EV_NIGHT", "WIPEOUT_NIGHT_EXIT_HOLD", "WIPEOUT_BAKED_LIGHT", "WIPEOUT_HALL_LIGHTS", "WIPEOUT_START_LIGHTS", "WIPEOUT_XL_IMMORTAL", "WIPEOUT_GAME_MENU", "WIPEOUT_REAR_FIRE", "WIPEOUT_PIT_FX", "WIPEOUT_PHOTO_AT", "WIPEOUT_PHOTO_SPP", "WIPEOUT_JUNCTION", "WIPEOUT_SFX_OCCLUSION", "WIPEOUT_REPLAY_SAVE", "WIPEOUT_REPLAY_LOAD", "WIPEOUT_ATTRACT_DIRECTOR", "WIPEOUT_GRID_INTRO", "WIPEOUT_CITY", "WIPEOUT_ART_UPSCALE", "WIPEOUT_SPRITE_AIR", "WIPEOUT_SKY_GROUND", "WIPEOUT_MENU_UPSCALE", "WIPEOUT_HUD_AUTOPILOT", "WIPEOUT_SHIP_GAME", "WIPEOUT_SHIP_TEAM", "WIPEOUT_RULES_GAME", "WIPEOUT_FIELD_MIX", "WIPEOUT_GRID", "WIPEOUT_HANDLING", "WIPEOUT_SLIP_DEBUG", "WIPEOUT_DRIVE_TRACE", "WIPEOUT_MODEL_CHECK", "WIPEOUT_STEER_AMOUNT", "WIPEOUT_SLIP_RETURN", "WIPEOUT_WALL_GRIND", "WIPEOUT_RIDE_DEBUG", "WIPEOUT_HOVER_DAMP", "WIPEOUT_NOSE_DROP", "WIPEOUT_ROLL_SIGN", "WIPEOUT_WALL_PARTS", "WIPEOUT_WALL_JUMP_LEAD", "WIPEOUT_WALL_FACE_DEBUG", "WIPEOUT_AI_WALL_FACES", "WIPEOUT_ROLL_DEBUG", "WIPEOUT_STEER_FALLOFF", "WIPEOUT_MAGNET_HOLD", "WIPEOUT_MAGNET_FREE", "WIPEOUT_MAGNET_LEAST", "WIPEOUT_MAG_PULL", "WIPEOUT_PILOT_PLAN", "WIPEOUT_PILOT_WING", "WIPEOUT_PILOT_SPEED", "WIPEOUT_PILOT_HEAD", "WIPEOUT_PILOT_PAD", "WIPEOUT_PILOT_PITCH", "WIPEOUT_PILOT_PITCH_MODE", "WIPEOUT_PILOT_PITCH_T", "WIPEOUT_PILOT_BEND_S", "WIPEOUT_PILOT_LIFT_AT", "WIPEOUT_PILOT_DEBUG_DT", "WIPEOUT_PILOT_JUMPS", "WIPEOUT_PILOT_UNPIN", "WIPEOUT_PILOT_PLUS_LOST", "WIPEOUT_PILOT_PLUS_LANDED", "WIPEOUT_PILOT_CHASE_OVER", "WIPEOUT_PILOT_PHANTOM_CAP", "WIPEOUT_PILOT_CHASE", "WIPEOUT_PILOT_DIAL_MODE", "WIPEOUT_PILOT_DIAL_GRIP", "WIPEOUT_PILOT_PACE", "WIPEOUT_PILOT_PLUS_LANE", "WIPEOUT_PILOT_PLUS_JUNCTIONS", "WIPEOUT_PILOT_PACE_MULT", "WIPEOUT_PILOT_PLUS_SURE", "WIPEOUT_PILOT_PLUS_FAR", "WIPEOUT_PILOT_PLUS_LOOK", "WIPEOUT_PILOT_PLUS_GAIN", "WIPEOUT_PILOT_PLUS_POLICY", "WIPEOUT_PILOT_PLUS_TMAX", "WIPEOUT_PILOT_PLUS_WPAD", "WIPEOUT_PILOT_PLUS_BPAD", "WIPEOUT_PILOT_PLUS_DIST", "WIPEOUT_PILOT_PLUS_T1", "WIPEOUT_PILOT_PLUS_CARRY", "WIPEOUT_PILOT_PLUS_HEAD", "WIPEOUT_PILOT_PLUS_WING", "WIPEOUT_PILOT_PLUS_WALL", "WIPEOUT_PILOT_PLUS_SHIP", "WIPEOUT_PILOT_PLUS_SMOOTH", "WIPEOUT_PILOT_PLUS_PLAN", "WIPEOUT_PILOT_PLUS_DROPS", "WIPEOUT_PILOT_PLUS_AIR", "WIPEOUT_PILOT_PLUS_T1B", "WIPEOUT_PILOT_PLUS_DROP_REACH", "WIPEOUT_PILOT_PLUS_PAST_LANDING", "WIPEOUT_PILOT_PLUS_DROP_TMAX", "WIPEOUT_PILOT_PLUS_DROP_TURN", "WIPEOUT_PILOT_PLUS_LIP_LAG", "WIPEOUT_PILOT_PLUS_TURN_SPAN", "WIPEOUT_PILOT_PLUS_TURN_STEP", "WIPEOUT_PILOT_PLUS_APPROACH", "WIPEOUT_PILOT_PLUS_PAD_BOOST", "WIPEOUT_PILOT_PLUS_LIP_WING", "WIPEOUT_PILOT_PLUS_HAIRPINS", "WIPEOUT_PILOT_PLUS_THRUST_RAMP", "WIPEOUT_PILOT_PLUS_ROUTE", "WIPEOUT_PILOT_PLUS_ROUTE_TOP", "WIPEOUT_PILOT_PLUS_ROUTE_W", "WIPEOUT_PILOT_PLUS_ROUTE_MARGIN", "WIPEOUT_PILOT_PLUS_ROUTE_ONLY", "WIPEOUT_PILOT_WEAPON_MIND", "WIPEOUT_PILOT_PLUS_HAIR_TURN", "WIPEOUT_PILOT_PLUS_HAIR_TMAX", "WIPEOUT_PILOT_PLUS_HAIR_PAST", "WIPEOUT_PILOT_PLUS_HAIR_PLAN", "WIPEOUT_PILOT_PLUS_HAIR_MOVES", "WIPEOUT_PILOT_PLUS_HAIR_LAG", "WIPEOUT_PILOT_PLUS_LIP", "WIPEOUT_PILOT_JUMP_V", "WIPEOUT_PILOT_BRAKING", "WIPEOUT_PILOT_REACT", "WIPEOUT_PILOT_DEBUG_PATH", "WIPEOUT_LAPS", "WIPEOUT_RACE_LIGHT", "WIPEOUT_DRAW_LEAD", "WIPEOUT_SHADOW_UP_EDGE", "WIPEOUT_PRO_TRAFFIC", "WIPEOUT_BLACK_WATCH", "WIPEOUT_NAN_GUARD", "WIPEOUT_MIST_TREE_AIR", "WIPEOUT_MIST_TREE_SUN", "WIPEOUT_AI_SHIP_FOLLOW", "WIPEOUT_PILOT_VPITCH", "WIPEOUT_PILOT_VPITCH_LEAD", "WIPEOUT_PILOT_VPITCH_GAIN", "WIPEOUT_PILOT_VPITCH_TRIM", "WIPEOUT_PILOT_VPITCH_DEBUG", "WIPEOUT_PILOT_VPITCH_REACH", "WIPEOUT_PILOT_VPITCH_LAND_T", "WIPEOUT_RIVAL_PILOT", "WIPEOUT_RIVAL_PILOT_PLUS", "WIPEOUT_RIVAL_PILOT_NEAR", "WIPEOUT_RIVAL_PILOT_FAR", "WIPEOUT_RIVAL_DECIDE", "WIPEOUT_RIVAL_LANE", "WIPEOUT_RIVAL_PACE_FB", "WIPEOUT_RIVAL_SKILL", "WIPEOUT_PILOT_SKILL", "WIPEOUT_RIVAL_HONEST", "WIPEOUT_RIVAL_COMMIT", "WIPEOUT_HEADLESS", "WIPEOUT_RIVAL_PLAN_LITE", "WIPEOUT_RIVAL_NO_LANES", "WIPEOUT_RIVAL_LANE_NEAR", "WIPEOUT_RIVAL_LANE_FAR", "WIPEOUT_RIVAL_ERR_TURN", "WIPEOUT_RIVAL_FAR_HURRY",
	"WIPEOUT_AUTO_EXPOSURE", "WIPEOUT_EXPOSURE_CARD", "WIPEOUT_EXPOSURE_COMP", "WIPEOUT_EXPOSURE_RANGE", "WIPEOUT_EXPOSURE_ADAPT",
	"WIPEOUT_EXPOSURE_DEBUG", "WIPEOUT_EXPOSURE_LOOKAHEAD", "WIPEOUT_SMOOTH_NORMALS", "WIPEOUT_TERRAIN_CREASE", "WIPEOUT_ROAD_CLOSE", "WIPEOUT_ROAD_BASE", "WIPEOUT_DRAW_DISTANCE", "WIPEOUT_LAMP_SURFACES", "WIPEOUT_LAMP_PAINTED",
	"WIPEOUT_RAND_POKE_AT",
	// PILOT+ IN TIGHT TUNNELS (24 Nov).
	"WIPEOUT_PILOT_PLUS_BEND", "WIPEOUT_PILOT_PLUS_BEND_W", "WIPEOUT_PILOT_PLUS_CREST_A", "WIPEOUT_PILOT_PLUS_ZONE_PLAN", "WIPEOUT_PILOT_PLUS_CREST_SHED", "WIPEOUT_PILOT_PLUS_BEND_K", "WIPEOUT_PILOT_PLUS_BEND_REACT", "WIPEOUT_PILOT_PLUS_BEND_SHED", "WIPEOUT_PILOT_PLUS_REVERSED", "WIPEOUT_PILOT_PLUS_NOSE_OK", "WIPEOUT_PILOT_PLUS_NOSE_W", "WIPEOUT_PILOT_PLUS_BRAKE2", "WIPEOUT_PILOT_PLUS_NOSE_WAY", "WIPEOUT_PILOT_PLUS_OFF_WALL", "WIPEOUT_PILOT_PLUS_LIFT2",
	"WIPEOUT_RACE_TYPE", "WIPEOUT_BAKE_DEBUG", "WIPEOUT_AO_SCENE", "WIPEOUT_SHAFT_DEBUG",
	"WIPEOUT_FIRE_AT", "WIPEOUT_FIRE_ANNOUNCE", "WIPEOUT_REPLAY_AFTER_LAPS", "WIPEOUT_WEAPON_DEBUG", "WIPEOUT_AUDIO_DEBUG", "WIPEOUT_RESCUE_AT",
	"WIPEOUT_INCOMING_AT", "WIPEOUT_MINE_AT", "WIPEOUT_STEER", "WIPEOUT_AI_DECIDE", "WIPEOUT_GRUDGE_AT", "WIPEOUT_GRUDGE_EVERY", "WIPEOUT_HOLD_RANK", "WIPEOUT_PRO_PLAYER", "WIPEOUT_HOLD_FINAL", "WIPEOUT_HOLD_YIELD", "WIPEOUT_REPLAY_AFTER_FINISH", "WIPEOUT_HOLD_FINAL_GAP", "WIPEOUT_AI_ATTACK", "WIPEOUT_AI_PACE", "WIPEOUT_AI_CATCHUP", "WIPEOUT_PRO_PACE", "WIPEOUT_PRO_PACE_MULT", "WIPEOUT_PRO_CHASE", "WIPEOUT_PHANTOM_PACE", "WIPEOUT_ZEN", "WIPEOUT_WO3_CORNERS", "WIPEOUT_WO3_HUD_SCALE", "WIPEOUT_WO3_SCENERY", "WIPEOUT_WO3_SCENERY_LEAD", "WIPEOUT_BIRDS",
	"WIPEOUT_AUTO_DRIVE", "WIPEOUT_BENCHMARK", "WIPEOUT_BENCHMARK_SHOT",
	"WIPEOUT_EXTRA_WEAPONS", "WIPEOUT_EASY_START", "WIPEOUT_REWIND", "WIPEOUT_AI_FAIR", "WIPEOUT_SLIPSTREAM", "WIPEOUT_GHOST", "WIPEOUT_REWIND_AT", "WIPEOUT_EARLY_THRUST", "WIPEOUT_GHOST_LEAD", "WIPEOUT_TOD_SCRUB", "WIPEOUT_FACE_HASH", "WIPEOUT_AI_WEAPONS", "WIPEOUT_AI_DIFFICULTY", "WIPEOUT_QUIT_AT_FINISH", "WIPEOUT_QUIT_AFTER_LAPS", "WIPEOUT_MAYHEM", "WIPEOUT_SPLIT_TIMES", "WIPEOUT_RIVALS", "WIPEOUT_AUTOPILOT_PRO",
	"WIPEOUT_SKY_FADE", "WIPEOUT_SKY_BLUR",
	// ALTIMA VII (session 1, 2026-10-09).
	"WIPEOUT_STREETLAMPS", "WIPEOUT_STREETLAMP_SCALE", "WIPEOUT_STREETLAMP_COLOUR", "WIPEOUT_SHAFT_GLOW", "WIPEOUT_ADDITIVE_GLOW",
	"WIPEOUT_GLOBE_SCALE", "WIPEOUT_GLOBE_LIGHT", "WIPEOUT_TOWN_GLOW",
};

extern char **environ;

static void warn_unknown_names(void) {
	for (char **e = environ; e && *e; e++) {
		if (strncmp(*e, "WIPEOUT_", 8) != 0) {
			continue;
		}
		const char *eq = strchr(*e, '=');
		size_t n = eq ? (size_t)(eq - *e) : strlen(*e);
		bool known = false;
		for (int i = 0; i < (int)len(known_names); i++) {
			if (strlen(known_names[i]) == n && strncmp(*e, known_names[i], n) == 0) {
				known = true;
				break;
			}
		}
		if (!known) {
			printf("autopilot: WARNING - unrecognised variable %.*s is being IGNORED\n", (int)n, *e);
		}
	}
}

// A scripted key press: "<seconds>:<name>", times measured from process start.
typedef struct {
	double at;
	button_t button;
	int state;   // 0 pending, 1 held, 2 done
	bool from_go; // "go+" prefix: timed from GO on the harness clock, not from boot
} autopilot_key_t;

static autopilot_key_t keys[AUTOPILOT_KEYS_MAX];
static int keys_len = 0;
static bool shots_from_boot = false;

static bool active = false;
static bool started = false;         // GO has fired
static double t_boot = 0;            // process start
static double t_go = 0;              // wall clock at GO
static long frames_since_go = 0;
static long frames_since_boot = 0;

static int enters = 7;
static double enter_start = 1.5;
static double enter_gap = 0.2;
static double enter_hold = 0.08;
static int enters_done = 0;
static bool enters_on_game_clock = false;
static bool enter_down = false;

static double shots[AUTOPILOT_SHOTS_MAX];
static bool shots_taken[AUTOPILOT_SHOTS_MAX];
// The converged reference: the shot it belongs to while one accumulates,
// else -1. Time is stopped for the whole of it, so the frame count that
// times the shots stops too.
static int ref_spp = 0;
static int ref_shot = -1;
static double ref_started = 0;
static int shots_len = 0;
static const char *shot_dir = ".";
static const char *tag = "shot";

static double rand_poke_at = 0;
static bool rand_poke_done = false;
static double mfx_create_at = 0;
static bool mfx_create_done = false;
static double rescue_at = 0;
static bool rescue_fired = false;
static bool rescue_ended = false;

// Up to eight, "s:type,s:type" (18 Oct, for the weapon bank).
#define FIRE_AT_MAX 48   // 8 until 14 Nov: a reel working the weapon bank lists six a cycle, and the rest were dropped silently
static double fire_at_list[FIRE_AT_MAX];
static int fire_type_list[FIRE_AT_MAX];
static bool fire_done_list[FIRE_AT_MAX];
static int fire_len = 0;
// THE TIMEDEMO (test/timedemo.py, 13 Oct): end the run when the race is over,
// and MAYHEM - every ship handed a weapon and firing it every second or two.
static int quit_at_finish = 0;
static int quit_after_laps = 0;   // WIPEOUT_QUIT_AFTER_LAPS: out once the player has completed this many
static double laps_seen = -1.0;
static double quit_after_replay = -1.0;   // WIPEOUT_QUIT_AFTER_REPLAY
static double replay_ended_at = -1.0;
static bool finish_armed = false;
static double finish_seen = -1;
static int mayhem = 0;
static double mayhem_next[16];
static uint32_t mayhem_count[16];
static double reload_at = 0;
static int race_loop = 0;        // 1 restart at the finish, 2 alternate the class
static bool race_loop_armed = false;
static int races_looped = 0;
static int loop_class = -1;       // the class a mixed loop has moved to
static bool landing_debug = false;
static bool wall_debug = false;
static bool camera_debug = false;
static bool camera_trace = false;   // WIPEOUT_CAMERA_DEBUG=2: the director's camera every frame
static bool draw_lead = true;     // WIPEOUT_DRAW_LEAD: the replay's render-time lead (race.c)
static int replay_seed = -1;   // WIPEOUT_REPLAY_SEED: the director's mix, fixed
static int replay_pip = 1;     // WIPEOUT_REPLAY_PIP: 0 none, 1 the director's choice, 2 every shot that can
static const char *replay_shots = "";   // WIPEOUT_REPLAY_SHOTS: the director's shot modes, forced, in a cycle
static int pitch_hold = 0;        // +1 nose up, -1 nose down, while in the air
static double cushion_strength = -1, cushion_threshold = -1, cushion_range = -1, cushion_nose_down = -1;
static bool reload_done = false;
// WIPEOUT_INCOMING_AT: a list since 24 Oct ("5:2,7:2"), in time order.
#define INCOMING_MAX 16
static double incoming_at_list[INCOMING_MAX];
static int incoming_type_list[INCOMING_MAX];
static int incoming_len = 0, incoming_next = 0;
static double incoming_at = 0;   // the first, for the boot line
static int incoming_type = 0;
// WIPEOUT_XL_HIT=<seconds>:<pilot>:<points>[,...]: 2097 TRACK's energy damage
// dealt to a pilot directly, in time order - an AI ship cannot be hit to
// order, so this is how its elimination is tested.
#define XL_HIT_MAX 16
static double xl_hit_at[XL_HIT_MAX];
static int xl_hit_pilot[XL_HIT_MAX];
static float xl_hit_points[XL_HIT_MAX];
static int xl_hit_len = 0, xl_hit_next = 0;
// WIPEOUT_MINE_AT: a list since 21 Nov ("12:-150,30:-150"), in time order.
#define MINE_PLACE_MAX 16
static double mine_place_at_list[MINE_PLACE_MAX];
static float mine_place_m_list[MINE_PLACE_MAX];
static int mine_place_len = 0, mine_place_next = 0;
static double decide_at = 0;
static int decide_chance = -1;
static bool decide_done = false;
static double grudge_at = 0;
static int grudge_pilot = -1;
static bool grudge_done = false;
static double grudge_every = 0;
static double grudge_every_next = 0;
static int hold_rank = 0;
static int ai_attack_set = 0;
static double ai_pace = 0, ai_catchup = 0, pro_pace = 0, ai_ship_follow = -1;
static int ai_attack_fire_from = 48, ai_attack_one_look = 0, ai_attack_one_shot = 0;
static double steer_at = 0;
static button_t steer_brake = 0;
static const char *steer_label = NULL;   // what the STEER lines call the hold, when it is not a plain turn
static double steer_hold = 0;
static button_t steer_button = INPUT_INVALID;
static int steer_state = 0;
static bool weapon_debug = false;
static bool replay_check = false;
static bool audio_debug = false;

static double quit_after_go = 0;
static double timeout = 90.0;
static double fixed_tick = 0;
static bool thrust = true;
static bool auto_drive = false;
static bool benchmark_on = false;   // race.c's benchmark is running
static bool ov_on = false;          // a replay file's driver (autopilot_drive_override)
static autopilot_drive_t ov;

static double env_double(const char *name, double fallback) {
	const char *v = getenv(name);
	if (!v || !v[0]) {
		return fallback;
	}
	return strtod(v, NULL);
}

static int env_int(const char *name, int fallback) {
	const char *v = getenv(name);
	if (!v || !v[0]) {
		return fallback;
	}
	return (int)strtol(v, NULL, 10);
}

static const char *env_str(const char *name, const char *fallback) {
	const char *v = getenv(name);
	return (v && v[0]) ? v : fallback;
}

// "1.0,2.5,4" -> shots[]. Anything unparseable simply ends the list; this is a
// development switch, not user input.
static void parse_shots(const char *spec) {
	const char *p = spec;
	while (*p && shots_len < AUTOPILOT_SHOTS_MAX) {
		char *end;
		double t = strtod(p, &end);
		if (end == p) {
			break;
		}
		shots[shots_len++] = t;
		p = end;
		while (*p == ',' || *p == ' ') {
			p++;
		}
	}
}

// "1.5:down,2.0:right,2.4:select" -> keys[]. Menus cannot be reached with
// Return alone, so without this a menu change cannot be screenshotted at all.
static void parse_keys(const char *spec) {
	static const struct { const char *name; button_t button; } names[] = {
		{"up", INPUT_KEY_UP},       {"down", INPUT_KEY_DOWN},
		{"left", INPUT_KEY_LEFT},   {"right", INPUT_KEY_RIGHT},
		{"select", INPUT_KEY_RETURN}, {"back", INPUT_KEY_ESCAPE},
		{"view", INPUT_KEY_A},  // the default A_CHANGE_VIEW binding; the race starts in the cockpit
		{"fire", INPUT_KEY_Z},  // the default A_FIRE binding - cancels a PRO autopilot
		{"recon", INPUT_KEY_F2},
		{"remaster", INPUT_KEY_F1},
		{"sun", INPUT_KEY_F3}, // flips REMASTER/CLASSIC, so that key can be exercised too
		{"wprev", INPUT_KEY_Q}, {"wnext", INPUT_KEY_E},   // the weapon bank's selection
	};

	const char *p = spec;
	while (*p && keys_len < AUTOPILOT_KEYS_MAX) {
		bool from_go = false;
		if (strncmp(p, "go+", 3) == 0) {
			from_go = true;
			p += 3;
		}
		char *end;
		double at = strtod(p, &end);
		if (end == p || *end != ':') {
			break;
		}
		p = end + 1;

		button_t button = INPUT_INVALID;
		for (int i = 0; i < (int)len(names); i++) {
			size_t n = strlen(names[i].name);
			if (strncmp(p, names[i].name, n) == 0) {
				button = names[i].button;
				p += n;
				break;
			}
		}
		if (button == INPUT_INVALID) {
			printf("autopilot: unknown key name in WIPEOUT_KEYS at \"%s\"\n", p);
			break;
		}

		keys[keys_len++] = (autopilot_key_t){.at = at, .button = button, .state = 0, .from_go = from_go};
		while (*p == ',' || *p == ' ') {
			p++;
		}
	}
}

// Applied inside game_init(), which runs before autopilot_init(), so this
// checks the enable flag for itself.
void autopilot_apply_save_overrides(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return;
	}

	if (env_int("WIPEOUT_MUTE", 1)) {
		save.sfx_volume = 0;
		save.music_volume = 0;
	}
	// Windowed unless WIPEOUT_FULLSCREEN=1: a soak of the size the author plays at
	// (1920x1080 on a 1920x1080 panel) does not fit in a window.
	save.fullscreen = env_int("WIPEOUT_FULLSCREEN", 0) ? true : false;

	save.screen_res = env_int("WIPEOUT_RES", save.screen_res);
	save.post_effect = env_int("WIPEOUT_POST", save.post_effect);
	// A capture with the FPS counter on can never pass a parity gate: the two
	// things being compared are a live frame rate, and it is white text on a
	// dark HUD, so it lands as the largest delta in the frame and buries
	// whatever the comparison was actually about. Measured GL against Metal:
	// every one of the twelve worst pixels was a glyph in this readout.
	save.draw_stats = env_int("WIPEOUT_DRAW_STATS", save.draw_stats);
	// Through the save rather than straight to the renderer: game_init applies
	// save.remaster after render_metal_init has read the environment, so an
	// override that did not go through here would be overwritten a moment later.
	save.remaster = env_int("WIPEOUT_REMASTER", save.remaster);
	save.enhanced = env_int("WIPEOUT_ENHANCED", save.enhanced);
	save.bloom = env_int("WIPEOUT_BLOOM", save.bloom);
	save.ssao = env_int("WIPEOUT_SSAO", save.ssao);
	save.baked_ao = env_int("WIPEOUT_BAKED_AO", save.baked_ao);
	save.ship_lighting = env_int("WIPEOUT_SHIP_LIGHTING", save.ship_lighting);
	save.fog = env_int("WIPEOUT_FOG", save.fog);
	save.speed_fx = env_int("WIPEOUT_SPEED_FX", save.speed_fx);
	save.light_shafts = env_int("WIPEOUT_LIGHT_SHAFTS", save.light_shafts);
	save.emissive = env_int("WIPEOUT_EMISSIVE", save.emissive);
	save.fixed_step = env_int("WIPEOUT_FIXED_STEP", save.fixed_step);
	save.extra_weapons = env_int("WIPEOUT_EXTRA_WEAPONS", save.extra_weapons);
	save.ai_weapons = env_int("WIPEOUT_AI_WEAPONS", save.ai_weapons);
	save.ai_difficulty = (uint8_t)env_int("WIPEOUT_AI_DIFFICULTY", save.ai_difficulty);
	save.split_times = env_int("WIPEOUT_SPLIT_TIMES", save.split_times);
	save.rivals = env_int("WIPEOUT_RIVALS", save.rivals);
	save.autopilot_pro = env_int("WIPEOUT_AUTOPILOT_PRO", save.autopilot_pro);
	save.mag_cushion = env_int("WIPEOUT_MAG_CUSHION", save.mag_cushion);
	save.xl_track = env_int("WIPEOUT_XL_TRACK", save.xl_track);
	save.start_boost_easy = env_int("WIPEOUT_EASY_START", save.start_boost_easy);
	save.rewind = env_int("WIPEOUT_REWIND", save.rewind);
	save.ai_fair = env_int("WIPEOUT_AI_FAIR", save.ai_fair);
	save.slipstream = env_int("WIPEOUT_SLIPSTREAM", save.slipstream);
	save.ghost = env_int("WIPEOUT_GHOST", save.ghost);
	save.place_markers = env_int("WIPEOUT_PLACE_MARKERS", save.place_markers);
	save.pilot_pace = env_int("WIPEOUT_PILOT_PACE", save.pilot_pace);   // PILOT PACE: 0 honest, 1-3 a tenth a step
	save.track_map = env_int("WIPEOUT_TRACK_MAP", save.track_map);   // 1 in the race's HUD; 2 also held up all through a replay (a capture)
	save.weapon_bank = env_int("WIPEOUT_WEAPON_BANK", save.weapon_bank);
	save.weapon_cam = env_int("WIPEOUT_WEAPON_CAM", save.weapon_cam);
	save.dynamic_sharpen = env_int("WIPEOUT_DYNAMIC_UP", save.dynamic_sharpen);
	save.billboard_cam = env_int("WIPEOUT_BILLBOARD_CAM", save.billboard_cam);   // 2 the feed always, 3 a wipe held half way
	save.vector_hud = env_int("WIPEOUT_VECTOR_HUD", save.vector_hud);
	save.menu_style = env_int("WIPEOUT_MENU_STYLE", save.menu_style);   // MENU_POLISH.md: 0 the 1995 menus, 1 the modern ones
	save.ui_scale = env_int("WIPEOUT_UI_SCALE", save.ui_scale);   // 0 AUTO, 1-4: a menu capture at each size
	if (env_int("WIPEOUT_VECTOR_MIX", 0)) { save.vector_palette = VECTOR_PALETTE_MIX_UP; }
	// RAINBOW++ as the saved choice for the run, so a zone run keeps it
	// (WIPEOUT_VECTOR_PALETTE forces one palette and replaces the zones' deal).
	if (env_int("WIPEOUT_VECTOR_PLUS", 0)) { save.vector_palette = VECTOR_PALETTE_RAINBOW_PLUS_PLUS; }
	save.vector_look = env_int("WIPEOUT_VECTOR", save.vector_look);   // VECTREX.md; _LINE, _FILL, _WIDTH, _GLOW are read by the renderer
	save.frame_cap = env_int("WIPEOUT_FRAME_CAP", save.frame_cap);
	save.antialiasing = env_int("WIPEOUT_AA", save.antialiasing);
	save.render_scale = env_int("WIPEOUT_RENDER_SCALE", save.render_scale);
	save.visuals = env_int("WIPEOUT_VISUALS", save.visuals);
	save.output_res = env_int("WIPEOUT_OUTPUT_RES", save.output_res);
	save.camera_style = env_int("WIPEOUT_CAMERA", save.camera_style);
	save.motion_blur = env_int("WIPEOUT_MOTION_BLUR", save.motion_blur);
	save.lens = env_int("WIPEOUT_LENS", save.lens);
	save.grain = env_int("WIPEOUT_GRAIN", save.grain);
	save.grade = env_int("WIPEOUT_GRADE", save.grade);
	save.paper_white = env_int("WIPEOUT_PAPER_WHITE", save.paper_white);
	save.deep_blacks = env_int("WIPEOUT_BLACKS", save.deep_blacks);
	save.cal_black = env_int("WIPEOUT_CAL_BLACK", save.cal_black);
	save.cal_peak = env_int("WIPEOUT_CAL_PEAK", save.cal_peak);
	save.reflections = env_int("WIPEOUT_REFLECT", save.reflections);
	save.wide_colour = env_int("WIPEOUT_WIDE", save.wide_colour);

	render_set_sky_fade(env_int("WIPEOUT_SKY_FADE", 1) != 0);
	double sky_blur = env_double("WIPEOUT_SKY_BLUR", -1.0);
	if (sky_blur >= 0.0) {
		render_set_sky_blur((float)sky_blur);
	}
	render_set_ssao_debug(env_int("WIPEOUT_SSAO_DEBUG", 0));
	render_set_light_debug(env_int("WIPEOUT_LIGHT_DEBUG", 0));
	render_set_speed_override(env_double("WIPEOUT_SPEED_FORCE", -1.0));
	render_set_shaft_override(env_double("WIPEOUT_SHAFT_FORCE", -1.0));

	printf("autopilot: res=%d post=%d enhanced=%d bloom=%d ssao=%d baked_ao=%d ship_lighting=%d fog=%d speed_fx=%d light_shafts=%d emissive=%d fixed_step=%d extra_weapons=%d ai_weapons=%d split_times=%d rivals=%d autopilot_pro=%d mag_cushion=%d ssao_debug=%d circuit=%d class=%d\n",
		save.screen_res, save.post_effect, save.enhanced, save.bloom, save.ssao, save.baked_ao,
		save.ship_lighting, save.fog, save.speed_fx, save.light_shafts, save.emissive, save.fixed_step,
		save.extra_weapons, save.ai_weapons, save.split_times, save.rivals, save.autopilot_pro, save.mag_cushion,
		env_int("WIPEOUT_SSAO_DEBUG", 0), env_int("WIPEOUT_CIRCUIT", -1), env_int("WIPEOUT_CLASS", -1));
}

// -1 when no seed was asked for (seed from the clock as usual); otherwise the
// seed, which may legitimately be 0. It used to return 0 for "unset", so
// WIPEOUT_SEED=0 was indistinguishable from not setting it at all.
int autopilot_seed(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return -1;
	}
	return env_int("WIPEOUT_SEED", -1);
}

int autopilot_circuit(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return -1;
	}
	return env_int("WIPEOUT_CIRCUIT", -1);
}

int autopilot_wo3_track(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return 0;
	}
	return env_int("WIPEOUT_WO3_TRACK", 0);
}

int autopilot_race_class(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return -1;
	}
	if (loop_class >= 0) {
		return loop_class;
	}
	return env_int("WIPEOUT_CLASS", -1);
}

// The pilot the player drives, for the same reason CIRCUIT exists: the menu
// walk cannot reach the choice, and attract mode draws it at random. -1 leaves
// whatever the menus chose.
// The renderer backend: 0 OpenGL, 1 Metal, -1 (the default) leaves the save's
// own choice alone. Read from save_load(), before the window exists, so unlike
// every other override it cannot go through autopilot_apply_save_overrides().
// Deliberately NOT gated on WIPEOUT_AUTOPILOT: it is as useful for a hand-run
// A/B as it is for a capture.
int autopilot_renderer(void) {
	return env_int("WIPEOUT_RENDERER", -1);
}

void autopilot_dump_atlas(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0) || !env_int("WIPEOUT_ATLAS_DUMP", 0)) {
		return;
	}
	char path[512];
	snprintf(path, sizeof(path), "%s/%s-atlas.png", shot_dir, tag);
	render_textures_dump(path);
	printf("autopilot: wrote %s\n", path);
}

int autopilot_pilot(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return -1;
	}
	return env_int("WIPEOUT_PILOT", -1);
}

int autopilot_race_type(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return -1;
	}
	return env_int("WIPEOUT_RACE_TYPE", -1);
}

bool autopilot_explosions_off(void) {
	return active && env_int("WIPEOUT_EXPLOSIONS", 1) == 0;
}

// THE STORM: WIPEOUT_STORM=n strikes a minute in place of the pack's (0 none,
// unset the pack's); WIPEOUT_STORM_AT=s one strike 600 m ahead-left of the
// camera at that race time, for a capture.
float autopilot_storm_rate(void) {
	return active ? (float)env_double("WIPEOUT_STORM", -1.0) : -1.0f;
}

// WIPEOUT_STORM_VOLUME scales the thunder (1; 0 silent).
float autopilot_storm_volume(void) {
	return active ? (float)env_double("WIPEOUT_STORM_VOLUME", 1.0) : 1.0f;
}

float autopilot_storm_at(void) {
	return active ? (float)env_double("WIPEOUT_STORM_AT", -1.0) : -1.0f;
}

// WIPEOUT_STORM_AT=s:m - the forced strike's distance in metres (600).
float autopilot_storm_at_m(void) {
	const char *v = active ? getenv("WIPEOUT_STORM_AT") : NULL;
	const char *c = v ? strchr(v, ':') : NULL;
	return c ? (float)atof(c + 1) : 600.0f;
}

float autopilot_explosion_light_scale(void) {
	return active ? (float)env_double("WIPEOUT_EXPLOSION_LIGHT", 1.0) : 1.0f;
}

float autopilot_explosion_glow_scale(void) {
	return active ? (float)env_double("WIPEOUT_EXPLOSION_GLOW", 1.0) : 1.0f;
}

bool autopilot_trails_off(void) {
	return active && env_int("WIPEOUT_TRAILS", 1) == 0;
}

float autopilot_trail_density(void) {
	return active ? (float)env_double("WIPEOUT_TRAIL_DENSITY", 1.0) : 1.0f;
}

float autopilot_trail_life(void) {
	return active ? (float)env_double("WIPEOUT_TRAIL_LIFE", 1.0) : 1.0f;
}

float autopilot_trail_spacing(void) {
	return active ? (float)env_double("WIPEOUT_TRAIL_SPACING", 1.5) : 1.5f;
}

float autopilot_trail_flame(void) {
	return active ? (float)env_double("WIPEOUT_TRAIL_FLAME", 1.0) : 1.0f;
}

float autopilot_trail_light(void) {
	return active ? (float)env_double("WIPEOUT_TRAIL_LIGHT", 1.0) : 1.0f;
}

bool autopilot_trail_diamonds(void) {
	return !active || env_int("WIPEOUT_TRAIL_DIAMONDS", 1) != 0;
}

// WIPEOUT_CAPTION_PLAIN=1: the caption alone, without the scene's lines under it.
bool autopilot_caption_plain(void) {
	static int v = -1;
	if (v < 0) {
		v = active ? env_int("WIPEOUT_CAPTION_PLAIN", 0) : 0;
	}
	return v != 0;
}

bool autopilot_marks_on(void) {
	return !active || env_int("WIPEOUT_MARKS", 1) != 0;
}

bool autopilot_look(float *bearing, float *elevation) {
	const char *v = active ? getenv("WIPEOUT_LOOK") : NULL;
	return v && sscanf(v, "%f,%f", bearing, elevation) == 2;
}

bool autopilot_showcase(float *az, float *el, float *dist) {
	const char *v = active ? getenv("WIPEOUT_SHOWCASE") : NULL;
	return v && sscanf(v, "%f,%f,%f", az, el, dist) == 3;
}

// WIPEOUT_CATSEYES: the studs' colours - 0 UK (red, white, amber), 1 all
// white, 2 blue down the middle; WIPEOUT_CATSEYE_GLOW a scale on them.
int autopilot_catseye_colours(int fallback) {
	return active ? env_int("WIPEOUT_CATSEYES", fallback) : fallback;
}

// WIPEOUT_CATSEYE_STYLE forces the studs' style (0 UK, 1 Korodera's round,
// powered edge studs) over the pack's; WIPEOUT_CATSEYE_FAILING the share of
// them that flicker.
int autopilot_catseye_style(int fallback) {
	return active ? env_int("WIPEOUT_CATSEYE_STYLE", fallback) : fallback;
}

// WIPEOUT_PLUMES=0: no smoke from the chimneys nor steam from the towers.
bool autopilot_plumes(void) {
	return active ? env_int("WIPEOUT_PLUMES", 1) != 0 : true;
}

bool autopilot_flares(void) {
	return active ? env_int("WIPEOUT_FLARES", 1) != 0 : true;
}

bool autopilot_loading_screen(void) {
	return !active || env_int("WIPEOUT_LOADING", 1) != 0;
}


float autopilot_catseye_failing(float fallback) {
	return active ? (float)env_double("WIPEOUT_CATSEYE_FAILING", fallback) : fallback;
}

// WIPEOUT_XL_HALO: how ragged 2097's exhaust halo is (0 round; -1 the old
// halo baked into the star).
float autopilot_xl_halo(void) {
	return active ? (float)env_double("WIPEOUT_XL_HALO", 0.7) : 0.7f;
}

// WIPEOUT_STUD_CUSTOM=0: every circuit's studs as they were.
bool autopilot_stud_custom(void) {
	return active ? env_int("WIPEOUT_STUD_CUSTOM", 1) != 0 : true;
}

// WIPEOUT_STUD_FAR=0: lit studs stop at 300 m, as they did before 9 Nov.
bool autopilot_stud_far(void) {
	return active ? env_int("WIPEOUT_STUD_FAR", 1) != 0 : true;
}

float autopilot_catseye_glow(void) {
	return active ? (float)env_double("WIPEOUT_CATSEYE_GLOW", 1.0) : 1.0f;
}

// WIPEOUT_NIGHT_LIGHTS forces GRAPHICS > NIGHT LIGHTS: 0 headlamps, 1 powered
// studs, 2 both.
// WIPEOUT_MUSIC=<track name> plays that track, and only that track, for the
// run (a showcase reel choosing its mood: exact name as the MUSIC page shows
// it, e.g. "COLD COMFORT"). NULL when unset or the harness is off.
// WIPEOUT_CAPTION=<text>: a line at the top of the race's HUD saying what a
// reel's segment is showing, with the scene's lines beside it (A-Z, 0-9, '.'
// and ':' only - the 1995 font). NULL when unset or the harness is off.
const char *autopilot_caption(void) {
	const char *e = active ? getenv("WIPEOUT_CAPTION") : NULL;
	return (e && e[0]) ? e : NULL;
}

const char *autopilot_music(void) {
	// Not `active`: the first track is chosen in game_init, before
	// autopilot_init runs.
	const char *on = getenv("WIPEOUT_AUTOPILOT");
	if (!on || atoi(on) == 0) {
		return NULL;
	}
	const char *e = getenv("WIPEOUT_MUSIC");
	return e && e[0] ? e : NULL;
}

int autopilot_night_lights(int fallback) {
	return active ? env_int("WIPEOUT_NIGHT_LIGHTS", fallback) : fallback;
}

// WIPEOUT_LAMP_LEVEL=0: the headlamps fixed to the hull, as first built,
// against the auto-levelled aim (1, the default). WIPEOUT_LAMP_AIM=m where
// the levelled beam's axis meets the road ahead, in metres.
bool autopilot_lamp_level(void) {
	return !active || env_int("WIPEOUT_LAMP_LEVEL", 1) != 0;
}

// WIPEOUT_LAMP_BEAM=0: the round cone of the first build, against the
// rectangle with a flat cut-off (1, the default).
bool autopilot_lamp_rect(void) {
	return !active || env_int("WIPEOUT_LAMP_BEAM", 1) != 0;
}

float autopilot_lamp_aim(float fallback) {
	return active ? (float)env_double("WIPEOUT_LAMP_AIM", fallback) : fallback;
}

// WIPEOUT_FIREBALL=0: the first explosion's eight noisy discs in place of the
// flipbook fireball (ARRIDOS_POLISH 11).
bool autopilot_fireball(void) {
	return !active || env_int("WIPEOUT_FIREBALL", 1) != 0;
}

// WIPEOUT_HEADLAMP_COLOUR: 0 LED white (the default), 1 warm.
int autopilot_headlamp_colour(void) {
	return active ? env_int("WIPEOUT_HEADLAMP_COLOUR", 0) : 0;
}

bool autopilot_shadow_smooth(void) {
	return autopilot_shadow_mode() != 0;
}

// 0 the hull's true pose, 1 the eased height of 8 Oct - 14 Nov, 2 the caster
// anchored to the road (28 Nov, the default).
int autopilot_shadow_mode(void) {
	return active ? env_int("WIPEOUT_SHADOW_SMOOTH", 2) : 2;
}

float autopilot_launch_at(float fallback) {
	return active && getenv("WIPEOUT_LAUNCH_AT") ? (float)env_double("WIPEOUT_LAUNCH_AT", fallback) : fallback;
}

float autopilot_launch_km(float fallback) {
	return active ? (float)env_double("WIPEOUT_LAUNCH_KM", fallback) : fallback;
}

float autopilot_launch_scale(float fallback) {
	return active ? (float)env_double("WIPEOUT_LAUNCH_SCALE", fallback) : fallback;
}

float autopilot_launch_bearing(void) {
	return active ? (float)env_double("WIPEOUT_LAUNCH_BEARING", 0.0) : 0.0f;
}

int autopilot_contrails(int fallback) {
	return active ? env_int("WIPEOUT_CONTRAILS", fallback) : fallback;
}

// ALTIMA's street lamps (streetlamps_build): WIPEOUT_STREETLAMPS=0 leaves the
// arms bare (the control), _SCALE multiplies the pack's irradiance, _COLOUR
// picks 0 the pack's, 1 low-pressure sodium, 2 high-pressure, 3 the 1995
// road's own tint. The globes: _GLOBE_SCALE multiplies how bright they look,
// _GLOBE_LIGHT the light they cast. _TOWN_GLOW multiplies the pack's.
bool autopilot_streetlamps(void) {
	return !active || env_int("WIPEOUT_STREETLAMPS", 1) != 0;
}

float autopilot_streetlamp_scale(void) {
	return active ? (float)env_double("WIPEOUT_STREETLAMP_SCALE", 1.0) : 1.0f;
}

// MANOR_TOP_PS1.md: the searchlights' shafts and the additive cards, scaled.
float autopilot_shaft_glow(void) {
	return active ? (float)env_double("WIPEOUT_SHAFT_GLOW", 1.0) : 1.0f;
}

float autopilot_additive_glow(void) {
	return active ? (float)env_double("WIPEOUT_ADDITIVE_GLOW", 1.0) : 1.0f;
}

int autopilot_streetlamp_colour(void) {
	return active ? env_int("WIPEOUT_STREETLAMP_COLOUR", 0) : 0;
}

float autopilot_globe_scale(void) {
	return active ? (float)env_double("WIPEOUT_GLOBE_SCALE", 1.0) : 1.0f;
}

float autopilot_globe_light(void) {
	return active ? (float)env_double("WIPEOUT_GLOBE_LIGHT", 1.0) : 1.0f;
}

// A pack's finishes (content.h): 0 leaves those textures as the 1995 ones.
bool autopilot_finishes(void) {
	return !active || env_int("WIPEOUT_FINISHES", 1) != 0;
}

// The tunnel lights (content.h, tunnel_light_irradiance): a scale on the
// pack's strength, 0 none - the A/B control and the sweep.
// THE BLIZZARD (SILVERSTREAM_REMASTER.md): the snowfall's amount as a
// multiple of the pack's (0 none), the wind's speed in m/s over the pack's,
// and a line a second of what is drawn.
// WIPEOUT_FALL_LOCAL=0: a pack's local fall (fall_runs) over the whole lap,
// as before 15 Nov. WIPEOUT_STORM_RECORDED=0: the synthesised thunder where a
// pack asks for the recorded one.
bool autopilot_fall_local(void) {
	return active ? env_int("WIPEOUT_FALL_LOCAL", 1) != 0 : true;
}

// WIPEOUT_XL_WATERFALL=0: Valparaiso's waterfall still, as before 15 Nov.
// WIPEOUT_DECALS=0: no pack-placed decals or banners.
bool autopilot_decals(void) {
	return active ? env_int("WIPEOUT_DECALS", 1) != 0 : true;
}

// WIPEOUT_TRACK_AMBIENCE=0: no ambience loop off a WipEout 3 disc.
bool autopilot_track_ambience(void) {
	return active ? env_int("WIPEOUT_TRACK_AMBIENCE", 1) != 0 : true;
}

// WIPEOUT_SIGN_GLOW: a multiple of the pack's sign glow (0 none).
float autopilot_sign_glow(void) {
	return active ? (float)env_double("WIPEOUT_SIGN_GLOW", 1.0) : 1.0f;
}

// WIPEOUT_UV_LIGHT: a multiple of the pack's ultraviolet pull (0 none).
float autopilot_uv_light(void) {
	return active ? (float)env_double("WIPEOUT_UV_LIGHT", 1.0) : 1.0f;
}

// WIPEOUT_FOLIAGE_GAIN: a multiple of the pack's foliage gain (a sweep).
float autopilot_foliage_gain(void) {
	return active ? (float)env_double("WIPEOUT_FOLIAGE_GAIN", 1.0) : 1.0f;
}

bool autopilot_xl_waterfall(void) {
	return active ? env_int("WIPEOUT_XL_WATERFALL", 1) != 0 : true;
}

bool autopilot_storm_recorded(void) {
	return active ? env_int("WIPEOUT_STORM_RECORDED", 1) != 0 : true;
}

float autopilot_snow(void) {
	return active ? (float)env_double("WIPEOUT_SNOW", 1.0) : 1.0f;
}

float autopilot_rain_floor(void) {
	return active ? (float)env_double("WIPEOUT_RAIN_FLOOR", 0.45) : 0.45f;
}

float autopilot_spray(void) {
	return active ? (float)env_double("WIPEOUT_SPRAY", 1.0) : 1.0f;
}

float autopilot_spot_gain(void) {
	return active ? (float)env_double("WIPEOUT_SPOT_GAIN", 1.0) : 1.0f;
}

float autopilot_airglow(void) {
	return active ? (float)env_double("WIPEOUT_AIRGLOW", 1.0) : 1.0f;
}

float autopilot_shield_glow(float fallback) {
	return active ? (float)env_double("WIPEOUT_SHIELD_GLOW", fallback) : fallback;
}

float autopilot_drifts(void) {
	return active ? (float)env_double("WIPEOUT_DRIFTS", 1.0) : 1.0f;
}

float autopilot_wind_sound(void) {
	return active ? (float)env_double("WIPEOUT_WIND_SOUND", 1.0) : 1.0f;
}

float autopilot_snow_wind(float pack) {
	return active ? (float)env_double("WIPEOUT_SNOW_WIND", pack) : pack;
}

bool autopilot_snow_debug(void) {
	return active && env_int("WIPEOUT_SNOW_DEBUG", 0) != 0;
}

float autopilot_tunnel_lights(void) {
	return active ? (float)env_double("WIPEOUT_TUNNEL_LIGHTS", 1.0) : 1.0f;
}

// WIPEOUT_HALL_LIGHTS scales the hall lights (content.h), 0 none.
float autopilot_hall_lights(void) {
	return active ? (float)env_double("WIPEOUT_HALL_LIGHTS", 1.0) : 1.0f;
}

// Whether the GI bake samples lamps on purpose (render_metal.m reads the same
// variable): with it, the globes light the scene through the volume rather
// than as spots. WIPEOUT_GI_LAMP_NEE=0 is the old bake.
bool autopilot_gi_lamp_nee(void) {
	return active ? env_int("WIPEOUT_GI_LAMP_NEE", 1) != 0 : true;
}

float autopilot_town_glow(void) {
	return active ? (float)env_double("WIPEOUT_TOWN_GLOW", 1.0) : 1.0f;
}

bool autopilot_mark_embers(void) {
	return !active || env_int("WIPEOUT_MARK_EMBERS", 1) != 0;
}

bool autopilot_sparks_on(void) {
	return !active || env_int("WIPEOUT_SPARKS", 1) != 0;
}

float autopilot_spark_glow(void) {
	return active ? (float)env_double("WIPEOUT_SPARK_GLOW", 1.0) : 1.0f;
}

int autopilot_hull_fix(int fallback) {
	return active ? env_int("WIPEOUT_HULL_FIX", fallback) : fallback;
}

bool autopilot_zaps_off(void) {
	return active && env_int("WIPEOUT_ZAPS", 1) == 0;
}

int autopilot_zap_colour(int fallback) {
	return active ? env_int("WIPEOUT_ZAP_COLOUR", fallback) : fallback;
}

float autopilot_zap_glow(void) {
	return active ? (float)env_double("WIPEOUT_ZAP_GLOW", 1.0) : 1.0f;
}

bool autopilot_exhausts_off(void) {
	return active && env_int("WIPEOUT_SHIP_EXHAUST", 1) == 0;
}

bool autopilot_exhaust_round(void) {
	return active && env_int("WIPEOUT_EXHAUST_SHAPE", 1) == 0;
}

// The 2097 start lights held in one state for a capture: 1 red, 2 amber, 3
// green, 4 the chase; 0 leaves them to the countdown.
// WIPEOUT_XL_IMMORTAL=1: under 2097's rules the player's energy never runs out
// (test/timedemo_2097.py); 2: nor does any rival's (a reel's MAYHEM race would
// otherwise empty the track in half a minute).
int autopilot_xl_immortal(void) {
	if (ov_on) {
		return ov.xl_immortal;
	}
	if (benchmark_on) {
		return 2;
	}
	return active ? env_int("WIPEOUT_XL_IMMORTAL", 0) : 0;
}

// Forced fires (WIPEOUT_FIRE_AT) of a missile or an e-bolt in a 2097 race go
// back at the rear lock, as DOWN held while firing does.
bool autopilot_rear_fire(void) {
	if (ov_on) {
		return ov.rear_fire != 0;
	}
	return active && env_int("WIPEOUT_REAR_FIRE", 0) != 0;
}

// The menus' SELECT GAME page (WIPEOUT / WIPEOUT 2097) is skipped in a
// harness run, whose Return presses expect the race class next; 1 shows it.
bool autopilot_game_menu(void) {
	return !active || env_int("WIPEOUT_GAME_MENU", 0) != 0;
}

// THE THREE-GAME MIX (5 Nov): the race pages' choices for a harness run, each
// -1 when not asked for (the circuit's own game, the save's light).
// WIPEOUT_SHIP_GAME and WIPEOUT_RULES_GAME: 0 WIPEOUT, 1 2097, 2 WIPEOUT 3.
// WIPEOUT_FIELD_MIX=1: the rivals' hulls from all three.
// WIPEOUT_RACE_LIGHT: 1 MIDNIGHT, 2 NOON, 3 DUSK.
int autopilot_ship_game(void) {
	return active ? env_int("WIPEOUT_SHIP_GAME", -1) : -1;
}

// WIPEOUT_SHIP_TEAM: the player's ship team (game.h, THE OTHER TEAMS): 0-3
// the grid's, 4 ASSEGAI, 5 GOTEKI 45, 6 PIRANHA, 7 ICARAS. One of the other
// four moves the player into the second seat of the grid team it is paired
// with (game.c applies it where the pilot is pinned).
int autopilot_ship_team(void) {
	return active ? env_int("WIPEOUT_SHIP_TEAM", -1) : -1;
}

int autopilot_rules_game(void) {
	return active ? env_int("WIPEOUT_RULES_GAME", -1) : -1;
}

// WIPEOUT_LAPS=3|4: the race's length (4 only in Rapier and Phantom).
// WIPEOUT_TT_ENDLESS=1: a time trial under the harness runs on past its third
// lap as the player's does; without it, it still ends there (the benches).
bool autopilot_tt_endless(void) {
	return active && env_int("WIPEOUT_TT_ENDLESS", 0) != 0;
}

int autopilot_laps(void) {
	return active ? env_int("WIPEOUT_LAPS", -1) : -1;
}

// WIPEOUT_GRID=8|12: the field's size whatever the rules (GRID_12).
int autopilot_grid(void) {
	return active ? env_int("WIPEOUT_GRID", -1) : -1;
}

int autopilot_field_mix(void) {
	return active ? env_int("WIPEOUT_FIELD_MIX", -1) : -1;
}

int autopilot_race_light(void) {
	return active ? env_int("WIPEOUT_RACE_LIGHT", -1) : -1;
}

int autopilot_start_lights(void) {
	return active ? env_int("WIPEOUT_START_LIGHTS", 0) : 0;
}

bool autopilot_trail_debug(void) {
	return active && env_int("WIPEOUT_TRAIL_DEBUG", 0) != 0;
}

// Once, on the first check at or after WIPEOUT_EXPLOSION_AT seconds from GO,
// on the clock the shots are taken on - so a capture can land a known number of
// frames into the explosion.
bool autopilot_explosion_due(int *ahead) {
	static bool done = false;
	if (!active || !started || done) {
		return false;
	}
	const char *v = getenv("WIPEOUT_EXPLOSION_AT");
	if (!v) {
		return false;
	}
	double at = 0;
	*ahead = 4;
	if (sscanf(v, "%lf:%d", &at, ahead) < 1 || at <= 0) {
		return false;
	}
	double elapsed = (fixed_tick > 0) ? frames_since_go * fixed_tick : platform_now() - t_go;
	if (elapsed < at) {
		return false;
	}
	done = true;
	printf("autopilot: EXPLOSION %d sections ahead at GO+%.3fs\n", *ahead, elapsed);
	return true;
}

// Once, at WIPEOUT_FIREWORKS_AT seconds from GO: the race-end fireworks.
float autopilot_city(void) {
	const char *v = getenv("WIPEOUT_CITY");
	return v ? (float)atof(v) : 1.0f;
}

bool autopilot_attract_director(void) {
	return env_int("WIPEOUT_ATTRACT_DIRECTOR", 1) != 0;
}

bool autopilot_grid_intro(void) {
	return env_int("WIPEOUT_GRID_INTRO", 1) != 0;
}

// WIPEOUT_HUD_AUTOPILOT=0: the AUTOPILOT / FIRE TO CANCEL banner is not drawn.
// For the showcase reels, which race the whole way under PRO autopilot and
// are meant to show the HUD the banner sits across (4 Nov).
bool autopilot_hud_autopilot(void) {
	return env_int("WIPEOUT_HUD_AUTOPILOT", 1) != 0;
}

const char *autopilot_replay_save_name(void) {
	return active ? getenv("WIPEOUT_REPLAY_SAVE") : NULL;
}

const char *autopilot_replay_load_name(void) {
	return active ? getenv("WIPEOUT_REPLAY_LOAD") : NULL;
}

// PRO AUTOPILOT's traffic sense (ship_ai.c): 0 is the old driving, which
// rammed whatever was in front - the A/B control.
bool autopilot_pro_traffic(void) {
	if (ov_on) {
		return ov.pro_traffic != 0;
	}
	return active ? env_int("WIPEOUT_PRO_TRAFFIC", 1) != 0 : true;
}

int autopilot_junction(void) {
	if (ov_on) {
		return ov.junction;
	}
	return active ? env_int("WIPEOUT_JUNCTION", -1) : -1;
}

static bool photo_held = false;

// WIPEOUT_HEADLESS=N (20 Nov): after GO, under a pinned tick, draw one frame
// in N - and every frame a shot falls on - and simulate every frame as ever.
// A profile of a sweep's race put a quarter of each game's time in waiting
// for a drawable and a few per cent in drawing; the simulation does not read
// the picture, so skipping it changes no result (checked line for line).
bool autopilot_headless_skip(void) {
	static int n = -1;
	if (n < 0) {
		n = active ? env_int("WIPEOUT_HEADLESS", 0) : 0;
	}
	if (n <= 1 || !started || fixed_tick <= 0 || shots_from_boot || ref_shot >= 0 || photo_held) {
		return false;
	}
	double next = (frames_since_go + 1) * fixed_tick;
	for (int i = 0; i < shots_len; i++) {
		if (!shots_taken[i] && next >= shots[i]) {
			return false;
		}
	}
	return (frames_since_go + 1) % n != 0;
}

void autopilot_hold(bool held) {
	photo_held = held;
}

bool autopilot_photo_due(float *az, float *el, float *dist) {
	static bool done = false;
	if (!active || !started || done) {
		return false;
	}
	const char *v = getenv("WIPEOUT_PHOTO_AT");
	if (!v) {
		return false;
	}
	float at = 0, a = 35, e = 10, d = 9;
	int n = sscanf(v, "%f:%f,%f,%f", &at, &a, &e, &d);
	if (n < 1) {
		return false;
	}
	double elapsed = (fixed_tick > 0) ? frames_since_go * fixed_tick : platform_now() - t_go;
	if (at <= 0 || elapsed < at) {
		return false;
	}
	done = true;
	*az = a;
	*el = e;
	*dist = d;
	printf("autopilot: PHOTO at GO+%.3fs from %.0f,%.0f,%.1f\n", elapsed, a, e, d);
	return true;
}

int autopilot_photo_spp(int fallback) {
	return active ? env_int("WIPEOUT_PHOTO_SPP", fallback) : fallback;
}

bool autopilot_photo_path(char *buf, int len) {
	if (!active) {
		return false;
	}
	snprintf(buf, len, "%s/%s-photo.png", shot_dir, tag);
	return true;
}

bool autopilot_fireworks_due(void) {
	static bool done = false;
	if (!active || !started || done) {
		return false;
	}
	const char *v = getenv("WIPEOUT_FIREWORKS_AT");
	if (!v) {
		return false;
	}
	double at = atof(v);
	double elapsed = (fixed_tick > 0) ? frames_since_go * fixed_tick : platform_now() - t_go;
	if (at <= 0 || elapsed < at) {
		return false;
	}
	done = true;
	printf("autopilot: FIREWORKS at GO+%.3fs\n", elapsed);
	return true;
}

bool autopilot_bake_debug(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return false;
	}
	return env_int("WIPEOUT_BAKE_DEBUG", 0) != 0;
}

// Fires true exactly once, on the first frame at or after WIPEOUT_RESCUE_AT
// seconds from GO. Zero or unset means never.
// Fires once, on the first simulation slice at or after WIPEOUT_RAND_POKE_AT
// seconds from GO. Not a _due() accessor: there is nothing for the game to do
// with the answer, the whole act is libc-side.
//
// Creating a MetalFX scaler re-seeds the process-wide libc rand() to a fixed
// state (PHOTOREAL.md M1, measured 4 of 4 creations) and Apple's GL driver
// already moves it on the first glGenerateMipmap (CLAUDE.md). This stands in
// for both until Metal is linked. The seed comes off the WALL clock on purpose:
// a fixed poke applied to both runs of an A/B would cancel and prove nothing. A
// run that matches its control under a poke that differed between them has
// proved the game's own generator is isolated.
//
// stderr, not stdout: a gate diffs stdout line for line, and the control has no
// poke line to match.
void autopilot_poke_rand(void) {
	if (!active || !started || rand_poke_at <= 0 || rand_poke_done) {
		return;
	}
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	if (elapsed < rand_poke_at) {
		return;
	}
	rand_poke_done = true;
	// fmod first: platform_now() is seconds since an arbitrary epoch, so
	// multiplying it straight to microseconds saturates an unsigned int and the
	// "wall clock" seed comes out as UINT_MAX every time - which would make the
	// disturbance reproducible, the one thing it must not be.
	unsigned int poke = (unsigned int)fmod(platform_now() * 1000000.0, 4294967296.0);
	srand(poke);
	int drawn = rand();
	fprintf(stderr, "autopilot: POKED libc rand() at GO+%.3fs with seed %u, drew %d\n", elapsed, poke, drawn);
}

// The real thing the poke above stands in for: create a MetalFX scaler in the
// middle of a race, which the design forbids. The gate is that a run doing this
// still produces byte-identical standings, because the simulation draws from
// its own PCG32 and nothing the scaler does to libc rand() can reach it.
//
// stderr for the same reason as the poke: a gate diffs stdout line for line and
// the control has no such line to match.
void autopilot_create_scaler(void) {
	if (!active || !started || mfx_create_at <= 0 || mfx_create_done) {
		return;
	}
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	if (elapsed < mfx_create_at) {
		return;
	}
	mfx_create_done = true;
	fprintf(stderr, "autopilot: creating a MetalFX scaler at GO+%.3fs\n", elapsed);
	render_debug_remint_scalers();
}

// WIPEOUT_ZEN=s: from GO+s the replay director films the LIVE race - its
// cameras, a letterbox and no HUD (race.c) - for a reel's time trials. True
// once, on the first frame at or after that moment.
bool autopilot_zen_due(void) {
	static bool fired = false;
	static double zen_at = -2.0;
	if (!active || !started || fired) {
		return false;
	}
	if (zen_at < -1.0) {
		zen_at = env_double("WIPEOUT_ZEN", -1.0);
	}
	if (zen_at < 0) {
		return false;
	}
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	if (elapsed < zen_at) {
		return false;
	}
	fired = true;
	printf("autopilot: ZEN - the director films the race from GO+%.3fs\n", elapsed);
	return true;
}

bool autopilot_rescue_due(void) {
	if (!active || !started || rescue_at <= 0 || rescue_fired) {
		return false;
	}
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	if (elapsed < rescue_at) {
		return false;
	}
	rescue_fired = true;
	printf("autopilot: RESCUE begin at GO+%.3fs\n", elapsed);
	return true;
}

// Returns the weapon type to give the player and fire right now, exactly once,
// on the first frame at or after WIPEOUT_FIRE_AT seconds from GO. 0 otherwise.
int autopilot_fire_due(void) {
	if (!active || !started || fire_len == 0) {
		return 0;
	}
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	for (int i = 0; i < fire_len; i++) {
		if (!fire_done_list[i] && elapsed >= fire_at_list[i]) {
			fire_done_list[i] = true;
			printf("autopilot: FIRE weapon type %d at GO+%.3fs\n", fire_type_list[i], elapsed);
			return fire_type_list[i];
		}
	}
	return 0;
}

// WIPEOUT_FIRE_ANNOUNCE=1: a forced fire names its weapon, as a pickup does.
int autopilot_fire_announce(void) {
	return active ? env_int("WIPEOUT_FIRE_ANNOUNCE", 0) : 0;
}

// WIPEOUT_MAYHEM: the weapon a ship should fire now, or 0. Every ship - the
// player's under PRO AUTOPILOT too, whose pickup slot the autopilot holds -
// fires a weapon every 1.0-2.6 s of game time (MAYHEM=2: twice as often),
// the type and the interval from a hash of the pilot and a count, never from
// the game's random numbers. A showcase, not a race: harness only.
int autopilot_mayhem_due(int pilot) {
	if (!active || !started || !mayhem || pilot < 0 || pilot >= 16) {
		return 0;
	}
	double elapsed = (fixed_tick > 0) ? frames_since_go * fixed_tick : platform_now() - t_go;
	if (elapsed < 2.0) {
		return 0;
	}
	uint32_t h = (uint32_t)pilot * 0x9e3779b9u ^ (mayhem_count[pilot] + 1u) * 0x85ebca6bu;
	h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
	if (mayhem_next[pilot] <= 0) {
		mayhem_next[pilot] = 2.0 + (h & 0xff) / 255.0 * 2.0;
		return 0;
	}
	if (elapsed < mayhem_next[pilot]) {
		return 0;
	}
	mayhem_count[pilot]++;
	double gap = (1.0 + ((h >> 8) & 0xff) / 255.0 * 1.6) / (mayhem >= 2 ? 2.0 : 1.0);
	mayhem_next[pilot] = elapsed + gap;
	// Weighted toward what shows: rockets, missiles, e-bolts, quakes, mines.
	static const int types[] = { 3, 3, 2, 2, 5, 5, 11, 11, 10, 1, 1, 7, 8, 6, 9 };
	return types[(h >> 16) % (sizeof(types) / sizeof(types[0]))];
}

// As autopilot_fire_due, for WIPEOUT_INCOMING_AT.
int autopilot_incoming_due(void) {
	if (!active || !started || incoming_next >= incoming_len) {
		return 0;
	}
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	if (elapsed < incoming_at_list[incoming_next]) {
		return 0;
	}
	int type = incoming_type_list[incoming_next++];
	printf("autopilot: INCOMING weapon type %d at GO+%.3fs\n", type, elapsed);
	return type;
}

bool autopilot_xl_hit_due(int *pilot, float *points) {
	if (!active || !started || xl_hit_next >= xl_hit_len) {
		return false;
	}
	double elapsed = (fixed_tick > 0) ? frames_since_go * fixed_tick : platform_now() - t_go;
	if (elapsed < xl_hit_at[xl_hit_next]) {
		return false;
	}
	*pilot = xl_hit_pilot[xl_hit_next];
	*points = xl_hit_points[xl_hit_next++];
	printf("autopilot: XL_HIT p%d %.1f at GO+%.3fs\n", *pilot, *points, elapsed);
	return true;
}

// WIPEOUT_EARLY_THRUST=<seconds>: the throttle held from that long before GO,
// to measure the start boost's window (17 Oct). 0 when not set.
float autopilot_early_thrust(void) {
	if (ov_on) {
		return ov.early_thrust;
	}
	static float v = -1.0f;
	if (v < 0.0f) {
		v = active ? (float)env_double("WIPEOUT_EARLY_THRUST", 0.0) : 0.0f;
	}
	return v;
}

// WIPEOUT_MINE_AT=<seconds>:<metres>: a mine set down that far ahead of the
// player once, so a still camera can look at one close (the remastered mine,
// 16 Oct). Metres when due, else 0.
float autopilot_mine_place_due(void) {
	if (!active || !started || mine_place_next >= mine_place_len) {
		return 0;
	}
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	if (elapsed < mine_place_at_list[mine_place_next]) {
		return 0;
	}
	float m = mine_place_m_list[mine_place_next++];
	printf("autopilot: MINE placed %.1f m ahead at GO+%.3fs\n", m, elapsed);
	return m;
}

// As autopilot_fire_due, for WIPEOUT_AI_DECIDE; -1 when nothing is due.
int autopilot_ai_decide_due(void) {
	if (!active || !started || decide_at <= 0 || decide_done) {
		return -1;
	}
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	if (elapsed < decide_at) {
		return -1;
	}
	decide_done = true;
	printf("autopilot: AI DECIDE chance %d at GO+%.3fs\n", decide_chance, elapsed);
	return decide_chance;
}

// As autopilot_fire_due, for WIPEOUT_GRUDGE_AT; -1 when nothing is due.
int autopilot_grudge_due(void) {
	if (!active || !started || grudge_at <= 0 || grudge_done) {
		return -1;
	}
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	if (elapsed < grudge_at) {
		return -1;
	}
	grudge_done = true;
	printf("autopilot: GRUDGE against p%d planted at GO+%.3fs\n", grudge_pilot, elapsed);
	return grudge_pilot;
}

bool autopilot_grudge_every_due(void) {
	if (!active || !started || grudge_every <= 0) {
		return false;
	}
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	if (elapsed < grudge_every_next) {
		return false;
	}
	grudge_every_next += grudge_every;
	return true;
}

bool autopilot_ai_attack(int *fire_from, int *one_look, int *one_shot) {
	if (!active || !ai_attack_set) {
		return false;
	}
	*fire_from = ai_attack_fire_from;
	*one_look = ai_attack_one_look;
	*one_shot = ai_attack_one_shot;
	return true;
}

float autopilot_ai_ship_follow(float fallback) {
	if (ov_on) {
		return ov.ai_ship_follow >= 0 ? ov.ai_ship_follow : fallback;
	}
	return (active && ai_ship_follow >= 0) ? (float)ai_ship_follow : fallback;
}

float autopilot_ai_pace(float fallback) {
	return (active && ai_pace > 0) ? (float)ai_pace : fallback;
}

float autopilot_ai_catchup(float fallback) {
	return (active && ai_catchup > 0) ? (float)ai_catchup : fallback;
}

// WIPEOUT_WO3_CORNERS=0: WipEout 3's track faces keep their corners as filed
// (track.c puts them in the 1995 order) - the control for the fall-through fix.
bool autopilot_wo3_corners(void) {
	return !active || env_int("WIPEOUT_WO3_CORNERS", 1) != 0;
}

// WIPEOUT_WO3_HUD_SCALE=x: the WipEout 3 HUD's size in screen pixels a
// PlayStation pixel (0: its own rule - the PlayStation's proportion, the
// screen's height over 240; 2 was the size before 6 Nov at 720p).
float autopilot_wo3_hud_scale(void) {
	return active ? (float)env_double("WIPEOUT_WO3_HUD_SCALE", 0.0) : 0.0f;
}

// WIPEOUT_WO3_SCENERY=0: WipEout 3's scripted scenery stands still and its
// start boards stay as loaded (scene.c) - the control.
bool autopilot_wo3_scenery(void) {
	return !active || env_int("WIPEOUT_WO3_SCENERY", 1) != 0;
}

// WIPEOUT_WO3_SCENERY_LEAD=s: the scripts that run from the load start s
// seconds in, so one camera can shoot a crane or a train at two moments.
float autopilot_wo3_scenery_lead(void) {
	return active ? (float)env_double("WIPEOUT_WO3_SCENERY_LEAD", 0.0) : 0.0f;
}

// WIPEOUT_BIRDS=0: no gulls (scene.c).
float autopilot_birds(void) {
	return active ? (float)env_double("WIPEOUT_BIRDS", 1.0) : 1.0f;
}

// The PHANTOM class's pace against Rapier's, for a sweep (0: the game's own).
float autopilot_phantom_pace(void) {
	return active ? (float)env_double("WIPEOUT_PHANTOM_PACE", 0) : 0.0f;
}

float autopilot_pilot_pace(void) {
	if (ov_on) {
		return ov.pilot_pace_mult > 0.0f ? ov.pilot_pace_mult : 1.0f;
	}
	static double mult = -1.0;
	if (mult < 0) {
		mult = active ? env_double("WIPEOUT_PILOT_PACE_MULT", 1.0) : 1.0;
	}
	return (float)mult;
}

// RIVALS ON THE PILOT, each read once from the harness or from a replay file.
int autopilot_rival_pilot(void) {
	if (ov_on) {
		return ov.rival_pilot;
	}
	if (!active) {
		// RACE > RIVAL FLYING: the nearest five (20 Nov, the author: "tighten it" -
		// with all eleven eligible the catch-up kept 6-7 on PILOT+ at once,
		// all eleven 6-9% of the time). The harness keeps WIPEOUT_RIVAL_PILOT.
		return save.rival_flying ? 5 : 0;
	}
	static int v = -1;
	if (v < 0) { v = active ? env_int("WIPEOUT_RIVAL_PILOT", 0) : 0; }
	return v;
}
bool autopilot_rival_pilot_plus(void) {
	if (ov_on) {
		return ov.rival_plus != 0;
	}
	static int v = -1;
	if (v < 0) { v = active ? env_double("WIPEOUT_RIVAL_PILOT_PLUS", 1) > 0.5 : 1; }   // PILOT+ since 20 Nov: a third of the wall contacts
	return v != 0;
}
int autopilot_rival_pilot_near(void) {
	if (ov_on) {
		return ov.rival_near > 0 ? ov.rival_near : 15;   // an older file: the range it was raced with
	}
	static int v = -1;
	// 8 sections, about 110 m (15 before 20 Nov): what a player sees racing.
	if (v < 0) { v = active ? env_int("WIPEOUT_RIVAL_PILOT_NEAR", 8) : 8; }
	return v;
}
int autopilot_rival_pilot_far(void) {
	if (ov_on) {
		return ov.rival_far > 0 ? ov.rival_far : 20;   // an older file: the range it was raced with
	}
	static int v = -1;
	// 12 sections, about 170 m (20 before 20 Nov), given back past it.
	if (v < 0) { v = active ? env_int("WIPEOUT_RIVAL_PILOT_FAR", 12) : 12; }
	return v;
}
bool autopilot_rival_decide(void) {
	if (ov_on) {
		return ov.rival_no_decide == 0;
	}
	static int v = -1;
	if (v < 0) { v = active ? env_double("WIPEOUT_RIVAL_DECIDE", 1) > 0.5 : 1; }
	return v != 0;
}
float autopilot_rival_lane(void) {
	if (ov_on) {
		return ov.rival_lane > 0.0f ? ov.rival_lane : 500.0f;
	}
	static double v = -1.0;
	if (v < 0) { v = active ? env_double("WIPEOUT_RIVAL_LANE", 500.0) : 500.0; }
	return (float)v;
}

float autopilot_rival_pace_fb(void) {
	if (ov_on) {
		return ov.rival_pace_fb > 0.0f ? ov.rival_pace_fb - 1.0f : 1.0f;
	}
	static double v = -1.0;
	if (v < 0) { v = active ? env_double("WIPEOUT_RIVAL_PACE_FB", 1.0) : 1.0; }
	return (float)v;
}

bool autopilot_rival_honest(void) {
	if (ov_on) {
		return ov.rival_honest > 0 && ov.rival_honest - 1 != 0;
	}
	static int v = -1;
	if (v < 0) { v = active ? env_int("WIPEOUT_RIVAL_HONEST", 1) : 1; }
	return v != 0;
}

float autopilot_rival_commit(void) {
	if (ov_on) {
		return ov.rival_commit;
	}
	static double v = -1.0;
	if (v < 0) { v = active ? env_double("WIPEOUT_RIVAL_COMMIT", 0.0) : 0.0; }
	return (float)v;
}

float autopilot_player_skill(void) {
	if (ov_on) {
		return ov.player_skill > 0.0f ? ov.player_skill - 1.0f : 1.0f;
	}
	static double v = -1.0;
	if (v < 0) { v = active ? env_double("WIPEOUT_PILOT_SKILL", 1.0) : 1.0; }
	return (float)v;
}

float autopilot_rival_skill(void) {
	if (ov_on) {
		return ov.rival_skill > 0.0f ? ov.rival_skill - 1.0f : 1.0f;   // a file from before the tiers: every rival at 1
	}
	static double v = -1.0;
	if (v < 0) { v = active ? env_double("WIPEOUT_RIVAL_SKILL", 0.0) : 0.0; }   // 0: the tier's
	return (float)v;
}

float autopilot_pilot_chase(void) {
	if (ov_on) {
		return ov.pilot_chase;
	}
	static double chase = -1.0;
	if (chase < 0) {
		chase = active ? env_double("WIPEOUT_PILOT_CHASE", 0.0) : 0.0;
	}
	return (float)chase;
}

// WIPEOUT_PRO_PACE_MULT=f scales the pace PRO works out for itself (the best
// rival's, or the ship's own, plus a tenth): a reel's driver that is shot at
// all race needs a margin to get back to the front.
float autopilot_pro_pace(float fallback) {
	if (ov_on) {
		return ov.pro_pace > 0 ? ov.pro_pace : fallback * ov.pro_pace_mult;
	}
	static double mult = -1.0;
	if (mult < 0) {
		mult = env_double("WIPEOUT_PRO_PACE_MULT", 1.0);
	}
	return (active && pro_pace > 0) ? (float)pro_pace : fallback * (active ? (float)mult : 1.0f);
}

// WIPEOUT_HOLD_GAP=n: how many sections behind the ship above it the held
// player sits (3 by default). A wider gap gives a missile a longer flight -
// the showcase reel's weapon-cam segments.
int autopilot_hold_gap(void) {
	if (ov_on) {
		return ov.hold_gap;
	}
	static int gap = -1;
	if (gap < 0) {
		gap = env_int("WIPEOUT_HOLD_GAP", 3);
	}
	return gap;
}

// WIPEOUT_PRO_PLAYER=1 (16 Nov; the author: "you can improve the autopilot if you
// want. to make it more like a real player", for a reel with "real weapon pad
// selection"): the harness's PRO driver steers for weapon and boost pads,
// takes what the pads give it, and fires with some judgement (ship_player.c,
// ship_ai.c, ship.c). Firing is harness only; since 16 Nov the game's PRO
// autopilot goes for pads and takes them too (ship_pro_driver).
bool autopilot_pro_player(void) {
	if (ov_on) {
		return ov.pro_player != 0;
	}
	static int v = -1;
	if (v < 0) {
		v = env_int("WIPEOUT_PRO_PLAYER", 0);
	}
	return active && v != 0;
}

// WIPEOUT_HOLD_FINAL=n: over the last n sections of the last lap the hold's
// gap becomes WIPEOUT_HOLD_FINAL_GAP (999, the default, lets the player go;
// a negative gap lets it pass and holds it that many sections in front - a
// close win). With WIPEOUT_HOLD_RANK=2 that is how a reel's race is steered to
// a clear win, a close win or a close second.
// WIPEOUT_PRO_CHASE=f: the reel's driver finds up to this share more pace the
// further it is from where its race is meant to have it (ship_player.c) - a
// driver starting twelfth has two minutes to reach the front through traffic
// that is shooting at it, which PRO's flat tenth over the best rival is not.
float autopilot_pro_chase(void) {
	if (ov_on) {
		return ov.pro_chase;
	}
	static double v = -1.0;
	if (v < 0) {
		v = env_double("WIPEOUT_PRO_CHASE", 0.0);
	}
	return active ? (float)v : 0.0f;
}

// WIPEOUT_HOLD_YIELD=1: a held player that finds itself IN FRONT of the ship
// it is held behind (the leader was hit, or made an error) lets it back past,
// so a race meant to end second does.
bool autopilot_hold_yield(void) {
	if (ov_on) {
		return ov.hold_yield != 0;
	}
	static int v = -1;
	if (v < 0) {
		v = env_int("WIPEOUT_HOLD_YIELD", 0);
	}
	return active && v != 0;
}

int autopilot_hold_final(void) {
	if (ov_on) {
		return ov.hold_final;
	}
	static int v = -1;
	if (v < 0) {
		v = env_int("WIPEOUT_HOLD_FINAL", 0);
	}
	return active ? v : 0;
}
int autopilot_hold_final_gap(void) {
	if (ov_on) {
		return ov.hold_final_gap;
	}
	static int v = -100000;
	if (v == -100000) {
		v = env_int("WIPEOUT_HOLD_FINAL_GAP", 999);
	}
	return v;
}

int autopilot_hold_rank(void) {
	if (ov_on) {
		return ov.hold_rank;
	}
	if (benchmark_on) {
		return 4;
	}
	return (active && started) ? hold_rank : 0;
}

bool autopilot_drives(void) {
	if (ov_on) {
		return ov.drives != 0;
	}
	return benchmark_on || (active && started && auto_drive);
}

// The same before GO, on the grid: whether the autopilot will fly this race
// from the start (PILOT+'s start boost).
bool autopilot_drives_from_grid(void) {
	if (ov_on) {
		return ov.drives != 0;
	}
	return benchmark_on || (active && auto_drive);
}

bool autopilot_weapon_debug(void) {
	return active && weapon_debug;
}

bool autopilot_replay_check(void) {
	return active && replay_check;
}

bool autopilot_landing_debug(void) {
	return active && landing_debug;
}

bool autopilot_wall_debug(void) {
	return active && wall_debug;
}

bool autopilot_camera_debug(void) {
	return active && camera_debug;
}

bool autopilot_camera_trace(void) {
	return active && camera_trace;
}

int autopilot_replay_seed(void) {
	return active ? replay_seed : -1;
}

int autopilot_replay_pip(void) {
	return active ? replay_pip : 1;
}

bool autopilot_draw_lead(void) {
	return active ? draw_lead : true;
}

int autopilot_replay_shot(int n) {
	if (!active || !replay_shots[0]) {
		return -1;
	}
	int count = 1;
	for (const char *c = replay_shots; *c; c++) {
		count += *c == ',';
	}
	int k = n % count;
	const char *c = replay_shots;
	for (int i = 0; i < k; i++) {
		c = strchr(c, ',') + 1;
	}
	return atoi(c);
}

// WIPEOUT_TOD_SCRUB=<seconds>:<trigger -1..1>:<hold>[:<every>[:<count>]]: a
// trigger held from GO+s for `hold` seconds, as far as it says (the
// time-of-day scrub, 17 Oct); with `every`, held again every that many
// seconds, `count` times in all (0 or absent: to the end of the race) - the
// timedemo's whole day in one race, a step at a time.
float autopilot_tod_scrub(void) {
	static double at = -2.0, hold = 0.0, every = 0.0;
	static int count = 0;
	static float amount = 0.0f;
	if (at < -1.5) {
		at = -1.0;
		const char *v = env_str("WIPEOUT_TOD_SCRUB", "");
		if (v[0]) {
			char *end;
			at = strtod(v, &end);
			if (*end == ':') {
				amount = (float)strtod(end + 1, &end);
			}
			if (*end == ':') {
				hold = strtod(end + 1, &end);
			}
			if (*end == ':') {
				every = strtod(end + 1, &end);
			}
			if (*end == ':') {
				count = (int)strtol(end + 1, NULL, 10);
			}
		}
	}
	if (!active || at < 0.0) {
		return 0.0f;
	}
	double t = autopilot_race_seconds() - at;
	if (t < 0.0) {
		return 0.0f;
	}
	if (every > 0.0) {
		int n = (int)floor(t / every);
		if (count > 0 && n >= count) {
			return 0.0f;
		}
		t -= n * every;
	}
	return t < hold ? amount : 0.0f;
}

// WIPEOUT_REWIND_AT=<seconds>: one press of REWIND at that time from GO.
bool autopilot_rewind_due(void) {
	static double at = -2.0;
	if (at < -1.5) {
		at = env_double("WIPEOUT_REWIND_AT", -1.0);
	}
	if (!active || at < 0.0 || autopilot_race_seconds() < at) {
		return false;
	}
	at = -1.0;
	printf("autopilot: REWIND pressed at GO+%.3fs\n", autopilot_race_seconds());
	return true;
}

// race.c, when any replay stops: WIPEOUT_QUIT_AFTER_REPLAY counts from here.
void autopilot_note_replay_end(void) {
	if (active && started && replay_ended_at < 0) {
		replay_ended_at = autopilot_race_seconds();
		printf("autopilot: REPLAY ended at GO+%.3fs\n", replay_ended_at);
	}
}

// The player's place at the line and the gaps either side of it, in sections
// (a section is about 13 m): how a reel's dry run reads a race's result.
static void finish_report(double elapsed) {
	ship_t *me = &g.ships[g.pilot];
	int place = 1, ahead = 0, behind = 0;
	bool any_ahead = false, any_behind = false;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *o = &g.ships[i];
		if (i == g.pilot || flags_is(o->flags, SHIP_ELIMINATED)) {
			continue;
		}
		int d = o->total_section_num - me->total_section_num;
		if (o->position_rank < me->position_rank) {
			place++;
			if (!any_ahead || d < ahead) { ahead = d; any_ahead = true; }
		}
		else {
			if (!any_behind || -d < behind) { behind = -d; any_behind = true; }
		}
	}
	printf("autopilot: FINISH at GO+%.3fs, place %d of %d, %d sections behind the ship ahead, %d ahead of the ship behind\n",
		elapsed, me->position_rank, NUM_PILOTS, any_ahead ? ahead : 0, any_behind ? behind : 0);
	printf("autopilot: FINISH order (result %d):", g.race_position);
	for (int r = 1; r <= NUM_PILOTS; r++) {
		for (int i = 0; i < NUM_PILOTS; i++) {
			if (g.ships[i].position_rank == r) {
				printf(" %d:p%d%s/%d/lap%d", r, i, flags_is(g.ships[i].flags, SHIP_ELIMINATED) ? "x" : "", g.ships[i].total_section_num, g.ships[i].lap);
			}
		}
	}
	printf("\n");
	(void)place;
}

bool autopilot_replay_due(void) {
	// WIPEOUT_REPLAY_AFTER_FINISH=s (16 Nov): the replay s seconds after the
	// player's last crossing of the line - a whole race, its result on
	// screen for a moment, then its replay.
	static double after_finish = -2.0, finished_at = -1.0;
	static bool finish_arm = false;
	if (after_finish < -1.5) {
		after_finish = env_double("WIPEOUT_REPLAY_AFTER_FINISH", -1.0);
	}
	if (active && started && after_finish >= 0 && !g.is_attract_mode) {
		if (flags_is(g.ships[g.pilot].flags, SHIP_RACING)) {
			finish_arm = true;
		}
		else if (finish_arm && finished_at < 0) {
			finished_at = autopilot_race_seconds();
			if (!quit_at_finish) {
				finish_report(finished_at);
			}
		}
		if (finished_at >= 0 && autopilot_race_seconds() >= finished_at + after_finish) {
			printf("autopilot: REPLAY after the finish at GO+%.3fs\n", autopilot_race_seconds());
			after_finish = -1.0;
			return true;
		}
	}
	// WIPEOUT_REPLAY_AFTER_LAPS=n (8 Nov): the replay once the player has
	// completed n laps, so a reel's race is never cut off inside a lap.
	static int after_laps = -1;
	if (after_laps < 0) {
		after_laps = env_int("WIPEOUT_REPLAY_AFTER_LAPS", 0);
	}
	if (active && after_laps > 0 && !g.is_attract_mode && g.ships[g.pilot].lap >= after_laps) {
		printf("autopilot: REPLAY after lap %d at GO+%.3fs\n", after_laps, autopilot_race_seconds());
		after_laps = 0;
		return true;
	}
	static double at = -2.0;
	if (at < -1.5) {
		at = env_double("WIPEOUT_REPLAY_AT", -1.0);
	}
	if (!active || at < 0.0 || autopilot_race_seconds() < at) {
		return false;
	}
	at = -1.0;
	return true;
}

void autopilot_cushion_tuning(float *strength, float *threshold, float *range, float *nose_down) {
	if (!active) {
		return;
	}
	if (cushion_strength >= 0) { *strength = cushion_strength; }
	if (cushion_threshold >= 0) { *threshold = cushion_threshold; }
	if (cushion_range >= 0) { *range = cushion_range; }
	if (cushion_nose_down >= 0) { *nose_down = cushion_nose_down; }
}

bool autopilot_audio_debug(void) {
	return active && audio_debug;
}

// Game seconds since GO under a pinned tick, wall-clock otherwise. For the
// debug prints, so a hit can be placed on the same clock as the fire.
double autopilot_race_seconds(void) {
	if (!started) {
		return 0;
	}
	return (fixed_tick > 0) ? frames_since_go * fixed_tick : platform_now() - t_go;
}

// Called when the ship leaves SHIP_IN_RESCUE, to close the measurement.
void autopilot_note_rescue_end(void) {
	if (!active || !rescue_fired || rescue_ended) {
		return;
	}
	rescue_ended = true;
	double elapsed = (fixed_tick > 0)
		? frames_since_go * fixed_tick
		: platform_now() - t_go;
	printf("autopilot: RESCUE end at GO+%.3fs (took %.3fs)\n", elapsed, elapsed - rescue_at);
}

bool autopilot_shaft_debug(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return false;
	}
	return env_int("WIPEOUT_SHAFT_DEBUG", 0) != 0;
}

bool autopilot_smooth_normals(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return true;
	}
	return env_int("WIPEOUT_SMOOTH_NORMALS", 1) != 0;
}

float autopilot_exposure_lookahead(float fallback) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return fallback;
	}
	return (float)env_double("WIPEOUT_EXPOSURE_LOOKAHEAD", fallback);
}

// How far the enclosure bake looks for a roof, in world units, or the given
// default unless WIPEOUT_ENCLOSURE_RANGE is set under a run.
float autopilot_enclosure_range(float fallback) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return fallback;
	}
	return (float)env_double("WIPEOUT_ENCLOSURE_RANGE", fallback);
}

// THE DRAPE (ALTIMA_REMASTER session 3): on unless WIPEOUT_DRAPE=0 under a
// run; its flare and a debug colour.
bool autopilot_drape(void) {
	return active ? env_int("WIPEOUT_DRAPE", 1) != 0 : true;
}

float autopilot_drape_taper(float fallback) {
	return active ? (float)env_double("WIPEOUT_DRAPE_TAPER", fallback) : fallback;
}

// THE SHROUD (session 3): on unless WIPEOUT_SHROUD=0 under a run.
// 0 none, 1 the skin over the floor, 2 the skin with the floor left out
// from under the shell.
int autopilot_shroud(void) {
	return active ? env_int("WIPEOUT_SHROUD", 2) : 2;
}

// The mound's roof over the shell's, in metres, and how far out the walls go
// as a multiple of the tube's radius (session 4).
float autopilot_shroud_up(float fallback) {
	return active ? (float)env_double("WIPEOUT_SHROUD_UP", fallback) : fallback;
}

float autopilot_shroud_side(float fallback) {
	return active ? (float)env_double("WIPEOUT_SHROUD_SIDE", fallback) : fallback;
}

float autopilot_shroud_cap(float fallback) {
	return active ? (float)env_double("WIPEOUT_SHROUD_CAP", fallback) : fallback;
}

// The hill over the shroud (session 5): 0 none; its half-width and its crest
// over the shell's roof, in metres.
int autopilot_hill(void) {
	return active ? env_int("WIPEOUT_HILL", 1) : 1;
}

float autopilot_hill_reach(float fallback) {
	return active ? (float)env_double("WIPEOUT_HILL_REACH", fallback) : fallback;
}

float autopilot_hill_clear(float fallback) {
	return active ? (float)env_double("WIPEOUT_HILL_CLEAR", fallback) : fallback;
}

float autopilot_hill_portal(float fallback) {
	return active ? (float)env_double("WIPEOUT_HILL_PORTAL", fallback) : fallback;
}

// PIERS and the forest's grounding (session 7).
bool autopilot_floor_pits(void) {
	return !active || env_int("WIPEOUT_FLOOR_PITS", 1);
}

bool autopilot_piers(void) {
	return active ? env_int("WIPEOUT_PIERS", 1) != 0 : true;
}

bool autopilot_forest_debug(void) {
	return active && env_int("WIPEOUT_FOREST_DEBUG", 0) != 0;
}

float autopilot_hill_zone(float fallback) {
	return active ? (float)env_double("WIPEOUT_HILL_ZONE", fallback) : fallback;
}

float autopilot_hill_dome(float fallback) {
	return active ? (float)env_double("WIPEOUT_HILL_DOME", fallback) : fallback;
}

float autopilot_hill_bumps(float fallback) {
	return active ? (float)env_double("WIPEOUT_HILL_BUMPS", fallback) : fallback;
}

float autopilot_hill_woods(float fallback) {
	return active ? (float)env_double("WIPEOUT_HILL_WOODS", fallback) : fallback;
}

float autopilot_hill_span(float fallback) {
	return active ? (float)env_double("WIPEOUT_HILL_SPAN", fallback) : fallback;
}

// THE FOREST (session 4): on unless WIPEOUT_FOREST=0 under a run;
// WIPEOUT_FOREST_DENSITY scales how many trees a stand gets.
bool autopilot_forest(void) {
	return active ? env_int("WIPEOUT_FOREST", 1) != 0 : true;
}

float autopilot_forest_density(float fallback) {
	return active ? (float)env_double("WIPEOUT_FOREST_DENSITY", fallback) : fallback;
}

// THE VALLEY FLOOR (session 3): on unless WIPEOUT_VALLEY_FLOOR=0 under a run.
bool autopilot_valley_floor(void) {
	return active ? env_int("WIPEOUT_VALLEY_FLOOR", 1) != 0 : true;
}

// Which drapes: 1 the scenery's, 2 the track's embankments, 3 both.
int autopilot_drape_mode(void) {
	return active ? env_int("WIPEOUT_DRAPE", 3) : 3;
}

int autopilot_drape_debug(void) {
	return active ? env_int("WIPEOUT_DRAPE_DEBUG", 0) : 0;
}

bool autopilot_ao_scene(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return true;
	}
	return env_int("WIPEOUT_AO_SCENE", 1) != 0;
}

bool autopilot_disables_vsync(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return false;
	}
	return env_int("WIPEOUT_NO_VSYNC", 0) != 0;
}

void autopilot_init(void) {
	if (!env_int("WIPEOUT_AUTOPILOT", 0)) {
		return;
	}
	active = true;
	t_boot = platform_now();

	enters = min(env_int("WIPEOUT_ENTERS", 7), AUTOPILOT_ENTERS_MAX);
	enter_start = env_double("WIPEOUT_ENTER_START", 1.5);
	enter_gap = env_double("WIPEOUT_ENTER_GAP", 0.2);
	enters_on_game_clock = env_int("WIPEOUT_ENTERS_ON_GAME_CLOCK", 0) != 0;
	shot_dir = env_str("WIPEOUT_SHOT_DIR", ".");
	tag = env_str("WIPEOUT_TAG", "shot");
	timeout = env_double("WIPEOUT_TIMEOUT", 90.0);
	fixed_tick = env_double("WIPEOUT_FIXED_DT", 0);
	thrust = !env_int("WIPEOUT_NO_THRUST", 0);
	auto_drive = env_int("WIPEOUT_AUTO_DRIVE", 0) != 0;
	rescue_at = env_double("WIPEOUT_RESCUE_AT", 0);
	reload_at = env_double("WIPEOUT_RELOAD_AT", 0);
	race_loop = env_int("WIPEOUT_RACE_LOOP", 0);
	quit_at_finish = env_int("WIPEOUT_QUIT_AT_FINISH", 0);
	quit_after_laps = env_int("WIPEOUT_QUIT_AFTER_LAPS", 0);
	quit_after_replay = env_double("WIPEOUT_QUIT_AFTER_REPLAY", -1.0);
	mayhem = env_int("WIPEOUT_MAYHEM", 0);
	landing_debug = env_int("WIPEOUT_LANDING_DEBUG", 0) != 0;
	wall_debug = env_int("WIPEOUT_WALL_DEBUG", 0) != 0;
	camera_debug = env_int("WIPEOUT_CAMERA_DEBUG", 0) != 0;
	camera_trace = env_int("WIPEOUT_CAMERA_DEBUG", 0) >= 2;
	replay_seed = env_int("WIPEOUT_REPLAY_SEED", -1);
	replay_pip = env_int("WIPEOUT_REPLAY_PIP", 1);
	draw_lead = env_int("WIPEOUT_DRAW_LEAD", 1) != 0;
	replay_shots = env_str("WIPEOUT_REPLAY_SHOTS", "");
	const char *pitch = env_str("WIPEOUT_PITCH", "");
	pitch_hold = strcmp(pitch, "up") == 0 ? 1 : strcmp(pitch, "down") == 0 ? -1 : 0;
	cushion_strength = env_double("WIPEOUT_CUSHION_STRENGTH", -1);
	cushion_threshold = env_double("WIPEOUT_CUSHION_THRESHOLD", -1);
	cushion_range = env_double("WIPEOUT_CUSHION_RANGE", -1);
	cushion_nose_down = env_double("WIPEOUT_CUSHION_NOSE_DOWN", -1);
	rand_poke_at = env_double("WIPEOUT_RAND_POKE_AT", 0);
	mfx_create_at = env_double("WIPEOUT_MFX_CREATE_AT", 0);

	weapon_debug = env_int("WIPEOUT_WEAPON_DEBUG", 0) != 0;
	replay_check = env_int("WIPEOUT_REPLAY_CHECK", 0) != 0;
	audio_debug = env_int("WIPEOUT_AUDIO_DEBUG", 0) != 0;

	// "<seconds>:<type>[,<seconds>:<type>...]"
	const char *fire = env_str("WIPEOUT_FIRE_AT", "");
	for (const char *fp = fire; *fp && fire_len < FIRE_AT_MAX;) {
		char *end;
		double at = strtod(fp, &end);
		int type = 0;
		if (*end == ':') {
			type = (int)strtol(end + 1, &end, 10);
		}
		// A negative type is HELD, not fired (the lock-on reticle; with the
		// weapon bank, a weapon put in the bank).
		if (type == 0) {
			printf("autopilot: WIPEOUT_FIRE_AT needs <seconds>:<type>, got \"%s\" - ignored\n", fire);
			break;
		}
		fire_at_list[fire_len] = at;
		fire_type_list[fire_len++] = type;
		fp = *end == ',' ? end + 1 : end;
		if (*end != ',') {
			break;
		}
	}

	// "<seconds>:<type>[,<seconds>:<type>...]", as WIPEOUT_FIRE_AT
	const char *incoming = env_str("WIPEOUT_INCOMING_AT", "");
	for (const char *c = incoming; *c && incoming_len < INCOMING_MAX;) {
		char *end;
		double at = strtod(c, &end);
		int type = (*end == ':') ? (int)strtol(end + 1, &end, 10) : 0;
		if (type <= 0) {
			printf("autopilot: WIPEOUT_INCOMING_AT needs <seconds>:<type>, got \"%s\" - the rest ignored\n", incoming);
			break;
		}
		incoming_at_list[incoming_len] = at;
		incoming_type_list[incoming_len++] = type;
		c = (*end == ',') ? end + 1 : end;
		if (!*end || *end != ',') {
			break;
		}
	}
	if (incoming_len) {
		incoming_at = incoming_at_list[0];
		incoming_type = incoming_type_list[0];
	}

	const char *xl_hit = env_str("WIPEOUT_XL_HIT", "");
	for (const char *c = xl_hit; *c && xl_hit_len < XL_HIT_MAX;) {
		char *end;
		double at = strtod(c, &end);
		if (*end != ':') { break; }
		int pilot = (int)strtol(end + 1, &end, 10);
		if (*end != ':') { break; }
		float points = strtof(end + 1, &end);
		xl_hit_at[xl_hit_len] = at;
		xl_hit_pilot[xl_hit_len] = pilot;
		xl_hit_points[xl_hit_len++] = points;
		if (*end != ',') { break; }
		c = end + 1;
	}

	// "<seconds>:<metres>"
	const char *mine_place = env_str("WIPEOUT_MINE_AT", "");
	for (const char *c = mine_place; *c && mine_place_len < MINE_PLACE_MAX;) {
		char *end;
		double at = strtod(c, &end);
		float m = 4.0f;
		if (*end == ':') {
			m = (float)strtod(end + 1, &end);
		}
		if (end == c || at <= 0 || m == 0.0f) {
			break;
		}
		mine_place_at_list[mine_place_len] = at;
		mine_place_m_list[mine_place_len++] = m;
		if (*end != ',') { break; }
		c = end + 1;
	}

	// "<seconds>:<chance 0..63>"
	const char *decide = env_str("WIPEOUT_AI_DECIDE", "");
	if (decide[0]) {
		char *end;
		decide_at = strtod(decide, &end);
		if (*end == ':') {
			decide_chance = (int)strtol(end + 1, NULL, 10);
		}
		if (decide_chance < 0 || decide_chance > 63) {
			printf("autopilot: WIPEOUT_AI_DECIDE needs <seconds>:<chance 0-63>, got \"%s\" - ignored\n", decide);
			decide_at = 0;
			decide_chance = -1;
		}
	}

	// "<seconds>:<pilot>"
	const char *grudge = env_str("WIPEOUT_GRUDGE_AT", "");
	if (grudge[0]) {
		char *end;
		grudge_at = strtod(grudge, &end);
		if (*end == ':') {
			grudge_pilot = (int)strtol(end + 1, NULL, 10);
		}
		if (grudge_pilot < 0 || grudge_pilot >= NUM_PILOTS) {
			printf("autopilot: WIPEOUT_GRUDGE_AT needs <seconds>:<pilot 0-%d>, got \"%s\" - ignored\n", NUM_PILOTS - 1, grudge);
			grudge_at = 0;
			grudge_pilot = -1;
		}
	}

	grudge_every = env_double("WIPEOUT_GRUDGE_EVERY", 0);
	grudge_every_next = grudge_every;
	hold_rank = env_int("WIPEOUT_HOLD_RANK", 0);
	ai_pace = env_double("WIPEOUT_AI_PACE", 0);
	ai_ship_follow = env_double("WIPEOUT_AI_SHIP_FOLLOW", -1);
	ai_catchup = env_double("WIPEOUT_AI_CATCHUP", 0);
	pro_pace = env_double("WIPEOUT_PRO_PACE", 0);
	const char *attack = env_str("WIPEOUT_AI_ATTACK", "");
	if (attack[0]) {
		if (sscanf(attack, "%d,%d,%d", &ai_attack_fire_from, &ai_attack_one_look, &ai_attack_one_shot) == 3 &&
			ai_attack_fire_from >= 0 && ai_attack_fire_from < 64) {
			ai_attack_set = 1;
		}
		else {
			printf("autopilot: WIPEOUT_AI_ATTACK needs <fire_from 0-63>,<one_look>,<one_shot>, got \"%s\" - ignored\n", attack);
		}
	}

	// "<seconds>:<left|right>:<hold seconds>"
	const char *steer = env_str("WIPEOUT_STEER", "");
	if (steer[0]) {
		char *end;
		steer_at = strtod(steer, &end);
		if (*end == ':') {
			end++;
			if (strncmp(end, "left", 4) == 0) {
				steer_button = INPUT_KEY_LEFT;
				end += 4;
			}
			else if (strncmp(end, "right", 5) == 0) {
				steer_button = INPUT_KEY_RIGHT;
				end += 5;
			}
			if (*end == ':') {
				steer_hold = strtod(end + 1, &end);
				// ":brake" holds that side's airbrake with it, ":brakeonly"
				// the airbrake alone (16 Nov: the airbrake turn's pivot).
				if (steer_button == INPUT_INVALID) {
					// No side given: left to the "ignored" message below.
				}
				else if (strncmp(end, ":brakeonly", 10) == 0) {
					steer_label = steer_button == INPUT_KEY_LEFT ? "left airbrake alone" : "right airbrake alone";
					steer_button = steer_button == INPUT_KEY_LEFT ? INPUT_KEY_C : INPUT_KEY_V;
				}
				else if (strncmp(end, ":brake", 6) == 0) {
					steer_label = steer_button == INPUT_KEY_LEFT ? "left with its airbrake" : "right with its airbrake";
					steer_brake = steer_button == INPUT_KEY_LEFT ? INPUT_KEY_C : INPUT_KEY_V;
				}
			}
		}
		if (steer_button == INPUT_INVALID || steer_hold <= 0) {
			printf("autopilot: WIPEOUT_STEER needs <seconds>:<left|right>:<hold>, got \"%s\" - ignored\n", steer);
			steer_hold = 0;
		}
	}

	parse_shots(env_str("WIPEOUT_SHOTS", ""));
	parse_keys(env_str("WIPEOUT_KEYS", ""));
	shots_from_boot = env_int("WIPEOUT_SHOTS_FROM_BOOT", 0) != 0;
	ref_spp = env_int("WIPEOUT_REFERENCE_SPP", 0);

	double last_shot = 0;
	for (int i = 0; i < shots_len; i++) {
		last_shot = max(last_shot, shots[i]);
	}
	quit_after_go = env_double("WIPEOUT_QUIT", last_shot + 0.5);

	warn_unknown_names();

	// Everything in force, so a recipe can be checked against what actually
	// ran. The earlier one-liner left out the seed, the shot times, the keys
	// and every debug and force knob - which is most of what an A/B depends on.
	printf("autopilot: %d enters from %.2fs gap %.2fs on the %s clock, quit %.2fs after GO, timeout %.0fs, seed %d, thrust %d, auto_drive %d, vsync %s\n",
		enters, enter_start, enter_gap, enters_on_game_clock ? "game" : "wall", quit_after_go, timeout, env_int("WIPEOUT_SEED", -1), thrust, auto_drive,
		env_int("WIPEOUT_NO_VSYNC", 0) ? "off" : "on");
	printf("autopilot: shots from %s:", shots_from_boot ? "BOOT" : "GO");
	for (int i = 0; i < shots_len; i++) {
		printf(" %.3f", shots[i]);
	}
	printf("%s  keys:", shots_len ? "" : " none");
	for (int i = 0; i < keys_len; i++) {
		printf(" %s%.2f:%d", keys[i].from_go ? "go+" : "", keys[i].at, keys[i].button);
	}
	printf("%s\n", keys_len ? "" : " none");
	if (ref_spp > 0) {
		printf("autopilot: a converged reference of every shot, %d samples a pixel\n", ref_spp);
	}
	printf("autopilot: debug ssao=%d light=%d bake=%d shaft=%d weapon=%d audio=%d  force speed=%.2f shaft=%.2f  ao_scene=%d  rescue_at=%.2f fire_at=%.2f:%d (of %d) incoming_at=%.2f:%d decide_at=%.2f:%d grudge_at=%.2f:%d steer=%.2f:%s:%.2f  race_type=%d\n",
		env_int("WIPEOUT_SSAO_DEBUG", 0), env_int("WIPEOUT_LIGHT_DEBUG", 0), env_int("WIPEOUT_BAKE_DEBUG", 0),
		env_int("WIPEOUT_SHAFT_DEBUG", 0), weapon_debug, audio_debug,
		env_double("WIPEOUT_SPEED_FORCE", -1.0), env_double("WIPEOUT_SHAFT_FORCE", -1.0),
		env_int("WIPEOUT_AO_SCENE", 1), rescue_at, fire_len ? fire_at_list[0] : 0.0, fire_len ? fire_type_list[0] : 0, fire_len, incoming_at, incoming_type,
		decide_at, decide_chance, grudge_at, grudge_pilot, steer_at, steer_button == INPUT_KEY_LEFT ? "left" : steer_button == INPUT_KEY_RIGHT ? "right" : "none", steer_hold,
		env_int("WIPEOUT_RACE_TYPE", -1));
	if (fixed_tick > 0) {
		printf("autopilot: simulation pinned to a %.5fs tick\n", fixed_tick);
	}
}

bool autopilot_is_active(void) {
	return active;
}

// Seconds since GO on the harness's clock (the shots' clock), -1 before it -
// for debug lines that a capture has to be timed against.
double autopilot_since_go(void) {
	if (!active || t_go <= 0) {
		return -1.0;
	}
	return (fixed_tick > 0) ? frames_since_go * fixed_tick : platform_now() - t_go;
}

// WIPEOUT_TEXT_CLASH=1: every string drawn is noted, and each shot prints the
// pairs that overlap and any that leave the screen (ui.c).
bool autopilot_text_clash(void) {
	static int on = -1;
	if (!active) {
		return false;
	}
	if (on < 0) {
		on = env_int("WIPEOUT_TEXT_CLASH", 0) ? 1 : 0;
	}
	return on == 1;
}

bool autopilot_blocks_save(void) {
	return active || benchmark_on;
}

void autopilot_set_benchmark(bool on) {
	benchmark_on = on;
}

// WIPEOUT_BENCHMARK=0|1: straight into the quick or full benchmark at boot.
int autopilot_benchmark_boot(void) {
	// Read before autopilot_init has run: game_init asks.
	const char *b = getenv("WIPEOUT_BENCHMARK");
	return (b && getenv("WIPEOUT_AUTOPILOT")) ? atoi(b) : -1;
}

double autopilot_fixed_tick(void) {
	return active ? fixed_tick : 0;
}

void autopilot_note_race_start(void) {
	if (!active) {
		return;
	}
	if (started) {
		// A looped race's GO (WIPEOUT_RACE_LOOP). The throttle was let go at
		// the restart, so the countdown could not read it as an over-rev;
		// open it again here. Every clock still runs from the first GO.
		if (race_loop && thrust) {
			input_set_button_state(INPUT_KEY_X, 1.0);
		}
		return;
	}
	started = true;
	t_go = platform_now();
	// Measure only the race, never the menus or the track load.
	game_frame_stats_reset();
	printf("autopilot: GO at %.3fs\n", t_go - t_boot);

	// Open the throttle HERE, on the GO, rather than in the next frame's
	// autopilot_update(). This is called from inside the simulation, and under
	// the fixed step a frame holds several slices: starting a frame later
	// meant the ship thrust one to three slices later at 60 Hz than at 240,
	// which was the one thing that kept two runs at different frame rates from
	// being identical. The intro must not see it, or it reads as an over-rev
	// and stalls the ship at the line - which is why it was never held early.
	if (thrust) {
		input_set_button_state(INPUT_KEY_X, 1.0);
	}

	// The probe check wants the volume the race is using, which is baked by
	// the time the countdown ends. The whole road, one flight point a section.
	int check = env_int("WIPEOUT_GI_PROBE_CHECK", 0);
	if (check > 0) {
		// WIPEOUT_GI_PROBE_CHECK_SECTIONS=a-b narrows it to one stretch.
		static vec3_t points[4096];
		int first = 0, last = g.track.section_count - 1;
		const char *range = getenv("WIPEOUT_GI_PROBE_CHECK_SECTIONS");
		if (range) {
			sscanf(range, "%d-%d", &first, &last);
		}
		int n = 0;
		for (int i = max(first, 0); i <= min(last, g.track.section_count - 1) && n < 4096; i++) {
			points[n++] = track_section_flight_point(&g.track.sections[i]);
		}
		render_gi_probe_check(points, n, check);
	}
}

static void autopilot_report_and_exit(void) {
	float mean_ms, low1_ms;
	int frames;
	game_frame_stats(&mean_ms, &low1_ms, &frames);
	printf("autopilot: PERF frames=%d mean=%.3fms low1%%=%.3fms mean_fps=%.0f\n",
		frames, mean_ms, low1_ms, mean_ms > 0 ? 1000.0 / mean_ms : 0.0);
	platform_exit();
}

void autopilot_update(void) {
	if (!active) {
		return;
	}
	double now = platform_now();
	double since_boot = now - t_boot;

	// Menu presses are on the WALL CLOCK by default, because the track load is
	// wall time and every recipe in ROADMAP.md was written against that.
	//
	// WIPEOUT_ENTERS_ON_GAME_CLOCK=1 times them in game frames instead, and it
	// is what makes a menu capture COMPARABLE ACROSS BACKENDS at all: the menus
	// advance on game time while the presses land on the wall clock, so a
	// faster renderer simply arrives at a different page - measured GL against
	// Metal, the two runs were on different menus at the same nominal second
	// and the comparison reported 94% of pixels differing, which says nothing
	// about either renderer. Needs a pinned tick; without WIPEOUT_FIXED_DT
	// there is no game clock to use and this falls back to the wall clock.
	double enter_clock = (enters_on_game_clock && fixed_tick > 0)
		? frames_since_boot * fixed_tick : since_boot;

	// Walk the menus. Each press is held briefly so the menu sees a clean
	// press-and-release edge, exactly as a keyboard would produce.
	if (enters_done < enters) {
		double due = enter_start + enters_done * enter_gap;
		if (enter_down) {
			if (enter_clock >= due + enter_hold) {
				input_set_button_state(INPUT_KEY_RETURN, 0.0);
				enter_down = false;
				enters_done++;
			}
		}
		else if (enter_clock >= due) {
			input_set_button_state(INPUT_KEY_RETURN, 1.0);
			enter_down = true;
		}
	}

	// Scripted key presses, for walking into a menu page - or, with the "go+"
	// prefix, for pressing something in the race. Boot-relative presses are on
	// the wall clock, which a menu walk wants (the track load is wall time);
	// GO-relative ones are on the harness clock (game time under a pinned
	// tick, as the shots and fires are), because with the tick pinned the race
	// runs several times faster than the wall and a wall-clock press lands
	// after the run has already quit.
	for (int i = 0; i < keys_len; i++) {
		autopilot_key_t *k = &keys[i];
		double clock;
		if (k->from_go) {
			if (!started) {
				continue;
			}
			clock = (fixed_tick > 0) ? frames_since_go * fixed_tick : now - t_go;
		}
		else {
			// With WIPEOUT_ENTERS_ON_GAME_CLOCK=1 these are on the game clock
			// too, so a menu walk's presses and its from-boot shots agree.
			clock = enter_clock;
		}
		if (k->state == 0 && clock >= k->at) {
			input_set_button_state(k->button, 1.0);
			k->state = 1;
		}
		else if (k->state == 1 && clock >= k->at + enter_hold) {
			input_set_button_state(k->button, 0.0);
			k->state = 2;
		}
	}

	// Hold the accelerator once the race is actually under way.
	if (started && thrust) {
		input_set_button_state(INPUT_KEY_X, 1.0);
	}

	// Hold a steering key, timed from GO like the fires, so two runs at the
	// same pinned tick steer on the same frame.
	if (started && steer_hold > 0 && steer_state < 2) {
		double elapsed = (fixed_tick > 0) ? frames_since_go * fixed_tick : now - t_go;
		// The player's yaw at both ends is the measurement: held left, it
		// should fall; mirrored by a rev con, it rises instead.
		if (steer_state == 0 && elapsed >= steer_at) {
			input_set_button_state(steer_button, (float)env_double("WIPEOUT_STEER_AMOUNT", 1.0));
			if (steer_brake) { input_set_button_state(steer_brake, 1.0); }
			steer_state = 1;
			printf("autopilot: STEER %s held from GO+%.3fs, player yaw %.3f\n",
				steer_label ? steer_label : steer_button == INPUT_KEY_LEFT ? "left" : "right", elapsed, g.ships[g.pilot].angle.y);
		}
		else if (steer_state == 1 && elapsed >= steer_at + steer_hold) {
			input_set_button_state(steer_button, 0.0);
			if (steer_brake) { input_set_button_state(steer_brake, 0.0); }
			steer_state = 2;
			printf("autopilot: STEER released at GO+%.3fs, player yaw %.3f\n", elapsed, g.ships[g.pilot].angle.y);
		}
	}
}

void autopilot_frame_end(void) {
	if (!active) {
		return;
	}
	double now = platform_now();

	// A reference accumulating: the world is stopped, so neither clock the
	// shots are timed by may move, and nothing else is due until it is done.
	if (ref_shot >= 0) {
		int spp = render_reference_samples();
		if (spp < 0 || spp >= ref_spp) {
			if (spp >= ref_spp) {
				char path[512];
				snprintf(path, sizeof(path), "%s/%s-%04d-ref.png",
					shot_dir, tag, (int)(shots[ref_shot] * 100.0));
				render_screenshot(path);
				printf("autopilot: reference %s, %d samples a pixel in %.1fs\n", path, spp, now - ref_started);
			}
			else {
				printf("autopilot: no converged reference on this renderer\n");
				ref_spp = 0;
			}
			render_set_reference(false);
			system_time_scale_set(1.0);
			ref_shot = -1;
		}
		if (now - t_boot >= timeout) {
			printf("autopilot: TIMEOUT after %.0fs while a reference accumulated\n", timeout);
			autopilot_report_and_exit();
		}
		return;
	}

	// A photo accumulating (race.c, autopilot_hold): the race is paused and
	// its clock held, so the harness's clock holds with it - a shot timed
	// after the photo lands on the same race second it was written for.
	if (photo_held) {
		if (now - t_boot >= timeout) {
			printf("autopilot: TIMEOUT after %.0fs while a photo accumulated\n", timeout);
			autopilot_report_and_exit();
		}
		return;
	}
	frames_since_boot++;
	if (started) {
		frames_since_go++;
	}
	// WIPEOUT_BLACK_WATCH: every frame tested for a large black block.
	{
		static int watch = -1;
		if (watch < 0) {
			watch = env_int("WIPEOUT_BLACK_WATCH", 0);
		}
		if (watch && started) {
			char w[512];
			snprintf(w, sizeof(w), "@watch:%s/%s-black", shot_dir, tag);
			render_screenshot(w);
		}
	}

	// Menu captures never see a GO, so they time from boot instead.
	bool timing = started || shots_from_boot;
	if (timing) {
		// With a pinned tick, wall clock and game time decouple: a slower
		// configuration simulates fewer ticks in the same second, so a
		// wall-clock capture catches the ship at a different point on the
		// track and the two images cannot be compared. Count game time
		// instead, and the same shot time means the same place in the race
		// however fast the configuration runs.
		double elapsed;
		if (shots_from_boot) {
			// Count game time here too when the tick is pinned. Menu models spin
			// on system_cycle_time(), so a wall-clock capture catches them at a
			// different yaw on every run and two menu shots cannot be compared.
			elapsed = (fixed_tick > 0) ? frames_since_boot * fixed_tick : now - t_boot;
		}
		else if (fixed_tick > 0) {
			elapsed = frames_since_go * fixed_tick;
		}
		else {
			elapsed = now - t_go;
		}

		for (int i = 0; i < shots_len; i++) {
			if (!shots_taken[i] && elapsed >= shots[i]) {
				shots_taken[i] = true;
				char path[512];
				snprintf(path, sizeof(path), "%s/%s-%04d.png",
					shot_dir, tag, (int)(shots[i] * 100.0));
				render_screenshot(path);
				printf("autopilot: shot %s at %s+%.3fs\n", path,
					shots_from_boot ? "BOOT" : "GO", elapsed);
				printf("atlas: %d cells free at the shot\n", render_atlas_free());
				// Where on the lap the shot was taken (15 Nov): the player's
				// section number, to tie a picture to a place.
				if (g.ships && g.ships[g.pilot].section) {
					printf("shot: section %d\n", g.ships[g.pilot].section->num);
				}
				if (env_int("WIPEOUT_TEXT_CLASH", 0)) {
					ui_clash_report();
				}
				// WIPEOUT_ATLAS_DUMP=2: the atlas at every shot too, which is
				// how a texture written while racing (2097's live screens) is
				// seen.
				if (env_int("WIPEOUT_ATLAS_DUMP", 0) == 2) {
					snprintf(path, sizeof(path), "%s/%s-%04d-atlas.png", shot_dir, tag, (int)(shots[i] * 100.0));
					render_textures_dump(path);
				}
				// And its reference, from the very frame just taken: stop
				// time, so every frame from here is this one again.
				if (ref_spp > 0 && ref_shot < 0) {
					system_time_scale_set(0.0);
					render_set_reference(true);
					ref_shot = i;
					ref_started = now;
					break;
				}
			}
		}
		// WIPEOUT_PITCH: hold the nose up or down while the ship is in the air
		// and for 1.5 s after - a ship back over the road after a jump is
		// still metres up and takes about a second to come down, which is
		// when a pilot holds the nose - then let go: a landing at a chosen
		// attitude.
		if (pitch_hold != 0 && !shots_from_boot) {
			static double pitch_until = -1;
			if (flags_is(g.ships[g.pilot].flags, SHIP_FLYING)) {
				pitch_until = elapsed + 1.5;
			}
			input_set_button_state(pitch_hold > 0 ? INPUT_KEY_DOWN : INPUT_KEY_UP, elapsed < pitch_until ? 1.0 : 0.0);
		}

		// SHIP_RACING is set when the ships are made and cleared only at the
		// finish (race_release_control). Armed by seeing it set, so this fires
		// once a race - never during the next race's countdown, and never
		// twice while a reload waits for the next frame's scene switch.
		if (race_loop && !shots_from_boot && !g.is_attract_mode) {
			if (flags_is(g.ships[g.pilot].flags, SHIP_RACING)) {
				race_loop_armed = true;
			}
			else if (race_loop_armed) {
				race_loop_armed = false;
				races_looped++;
				// Let go of the throttle: the countdown would read it as an
				// over-rev. The next GO opens it again.
				input_set_button_state(INPUT_KEY_X, 0.0);
				if (race_loop == 2) {
					loop_class = (g.race_class == RACE_CLASS_VENOM) ? RACE_CLASS_RAPIER : RACE_CLASS_VENOM;
					printf("autopilot: RACE LOOP - race %d, %s, loads at GO+%.3fs\n", races_looped + 1,
						loop_class == RACE_CLASS_RAPIER ? "RAPIER" : "VENOM", elapsed);
					game_set_scene(GAME_SCENE_RACE);
				}
				else {
					race_restart();
					printf("autopilot: RACE LOOP - race %d starts at GO+%.3fs\n", races_looped + 1, elapsed);
				}
			}
		}
		// WIPEOUT_QUIT_AT_FINISH: the player crossed the line for the last
		// time (SHIP_RACING cleared, as the race loop reads it); a moment of the
		// finish on screen, then out - three seconds, or n for a value over 1
		// (the showcase reel holds the finale for its fireworks).
		if (quit_at_finish && !shots_from_boot && !g.is_attract_mode) {
			if (flags_is(g.ships[g.pilot].flags, SHIP_RACING)) {
				finish_armed = true;
			}
			else if (finish_armed && finish_seen < 0) {
				finish_seen = elapsed;
				finish_report(elapsed);
			}
			if (finish_seen >= 0 && elapsed >= finish_seen + (quit_at_finish > 1 ? quit_at_finish : 3.0)) {
				printf("autopilot: done\n");
				autopilot_report_and_exit();
			}
		}
		// WIPEOUT_QUIT_AFTER_LAPS=n (26 Oct, a two-lap timedemo): out a moment
		// after the player completes lap n. ship->lap counts completed laps.
		if (quit_after_laps > 0 && !shots_from_boot && !g.is_attract_mode) {
			if (laps_seen < 0 && g.ships[g.pilot].lap >= quit_after_laps) {
				laps_seen = elapsed;
				printf("autopilot: LAPS %d at GO+%.3fs, place %d\n", quit_after_laps, elapsed, g.ships[g.pilot].position_rank);
			}
			if (laps_seen >= 0 && elapsed >= laps_seen + 1.0) {
				printf("autopilot: done\n");
				autopilot_report_and_exit();
			}
		}
		if (quit_after_replay >= 0 && replay_ended_at >= 0 && elapsed >= replay_ended_at + quit_after_replay) {
			printf("autopilot: done\n");
			autopilot_report_and_exit();
		}
		if (reload_at > 0 && !reload_done && !shots_from_boot && elapsed >= reload_at) {
			reload_done = true;
			printf("autopilot: RELOAD the race at GO+%.3fs\n", elapsed);
			game_set_scene(GAME_SCENE_RACE);
		}
		if (elapsed >= quit_after_go) {
			printf("autopilot: done\n");
			autopilot_report_and_exit();
		}
	}

	if (now - t_boot >= timeout) {
		printf("autopilot: TIMEOUT after %.0fs - the menu walk probably failed\n", timeout);
		autopilot_report_and_exit();
	}
}

void autopilot_drive_capture(autopilot_drive_t *d) {
	bool was = ov_on;
	ov_on = false;
	memset(d, 0, sizeof(*d));
	d->on = 1;
	d->pro_player = autopilot_pro_player();
	d->drives = autopilot_drives();
	d->hold_rank = autopilot_hold_rank();
	d->hold_gap = autopilot_hold_gap();
	d->hold_final = autopilot_hold_final();
	d->hold_final_gap = autopilot_hold_final_gap();
	d->hold_yield = autopilot_hold_yield();
	d->xl_immortal = autopilot_xl_immortal();
	d->junction = autopilot_junction();
	d->pro_traffic = autopilot_pro_traffic();
	d->rear_fire = autopilot_rear_fire();
	d->pro_chase = autopilot_pro_chase();
	float p = autopilot_pro_pace(-1.0f);
	d->pro_pace = p > 0 ? p : 0.0f;
	d->pro_pace_mult = p > 0 ? 1.0f : -p;
	d->ai_ship_follow = autopilot_ai_ship_follow(-1.0f);
	d->early_thrust = autopilot_early_thrust();
	d->pilot_pace_mult = autopilot_pilot_pace();
	d->pilot_chase = autopilot_pilot_chase();
	d->rival_pilot = autopilot_rival_pilot();
	d->rival_plus = autopilot_rival_pilot_plus();
	d->rival_near = autopilot_rival_pilot_near();
	d->rival_far = autopilot_rival_pilot_far();
	d->rival_no_decide = !autopilot_rival_decide();
	d->rival_lane = autopilot_rival_lane();
	d->rival_pace_fb = autopilot_rival_pace_fb() + 1.0f;
	d->rival_skill = autopilot_rival_skill() + 1.0f;
	d->player_skill = autopilot_player_skill() + 1.0f;
	d->rival_honest = autopilot_rival_honest() + 1;
	d->rival_commit = autopilot_rival_commit();
	ov_on = was;
}

void autopilot_drive_override(const autopilot_drive_t *d) {
	ov_on = d && d->on;
	if (ov_on) {
		ov = *d;
	}
}
