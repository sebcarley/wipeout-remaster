// THE ROWS OF material_params (the float4 table at buffer 4 of the scene's
// shaders). One list for the C side and the shaders: the enum below names
// each row for render_metal.m and its parts, and MP_ROWS_MSL declares the
// same names as constants ahead of the shader source (MSL_SOURCE stringifies
// its argument, so a #define never reaches a shader). A row that begins a
// run is the run's FIRST row; index past it with "+ n".
//
// APPEND ONLY IN SPIRIT: rows were added at the end as features arrived, and
// nothing is gained by moving one. A new row goes at the end, MP_ROW_COUNT
// grows, and the shader's struct (float4 p[N] in render_metal_shaders.h) and
// MATERIAL_PARAM_ROWS must say the same number - both sides assert the size.
//
//   MP_MAT0             0-3    materials 1-4: x units a repeat, y is road, z macro
//   MP_LAMP             4-7    the four emitter strengths (w: the lamp surfaces)
//   MP_HEX              8      hex tiling of the rock materials
//   MP_HULL             9      hull roughnesses (w on, and the class shown by the debug view)
//   MP_MAT4             10-11  materials 5 and 6, as rows 0-3
//   MP_FROST            12     hull frost (x amount), y lit sprites' ambient read once, z water chop, w wind
//   MP_HULL_DETAIL      13     CINEMATIC hull detail: x seams, y grime, z coat variation
//   MP_GRIME            14     the circuit's road-grime colour
//   MP_HULL_COAT        15     x coat reads its surroundings, y grazing cap, z texel as albedo, w GI scale while the clock moves
//   MP_FIELDS           16     fields on the meadow
//   MP_GROUND           17     slope grass; z the terrain/sprite A/B switches, w verge grass
//   MP_CROWD            18     the crowd texture's atlas rectangle
//   MP_VEC_PALETTE      19-24  the vector look's palette: floor, barrier, scenery, terrain, hull, jet
//   MP_FAR              25     x, y the far field's cheap shading; z the baked light
//   MP_FROST_NOZZLES    26-74  hull heat for ships 1-8 (26 the burns, then six rows a ship from 27)
//   MP_FROST_BOXES      75-90  frost edge boxes for ships 1-8, two rows a ship
//   MP_MISC             91     x sprites out of the air's shadow, y road keeps its tile, z smoke's lamp cap, w feed haze off
//   MP_VEC_PALETTE_FROM 92-97  the palette being faded from
//   MP_VEC_FADE         98     x the fade, y and z each palette's rainbow roles
//   MP_VIBE             99     RAINBOW+: x the beat's phase, y pulse, z loudness, w how much
//   MP_RAIN             100    x rain on the puddles; y-w the vector audit
//   MP_FROST_NOZZLES_B  101-124 hull heat for ships 9-12
//   MP_FROST_BOXES_B    125-132 frost edge boxes for ships 9-12
//   MP_RPP              133    RAINBOW++: x on, y team neon, z underglow, w its reach
//   MP_RPP_NEON         134-145 each ship's neon colour (w 1 the player)
//   MP_RPP_GLOW         146-157 where each ship's glow falls on the road (w strength)
//   MP_RPP_STAGES       158    x neon tube, y blacklight, z ladder, w landmarks and city
//   MP_RPP_DROP         159    x breakdown, y seconds since the drop, z ring strength, w cut-out outline bias
//   MP_RPP_PULSES       160-171 four tunnel pulses: centres, then directions, then colours
//   MP_EYE              172    the player's eye (w 1 set), for RAINBOW+'s road-edge ring
//   MP_TOON_DECK        173    ARCADE's cartoon road: the deck's albedo (w on)
//   MP_TOON_KERB_A      174    kerb colour A (w the band's height)
//   MP_TOON_KERB_B      175    kerb colour B (w how many arrows)
//   MP_TOON_ARROWS      176-211 twelve arrows, three rows each
#ifndef RENDER_METAL_ROWS_H
#define RENDER_METAL_ROWS_H

#define MP_ROWS_LIST(X) \
	X(MP_MAT0, 0) X(MP_LAMP, 4) X(MP_HEX, 8) X(MP_HULL, 9) X(MP_MAT4, 10) \
	X(MP_FROST, 12) X(MP_HULL_DETAIL, 13) X(MP_GRIME, 14) X(MP_HULL_COAT, 15) \
	X(MP_FIELDS, 16) X(MP_GROUND, 17) X(MP_CROWD, 18) X(MP_VEC_PALETTE, 19) \
	X(MP_FAR, 25) X(MP_FROST_NOZZLES, 26) X(MP_FROST_BOXES, 75) X(MP_MISC, 91) \
	X(MP_VEC_PALETTE_FROM, 92) X(MP_VEC_FADE, 98) X(MP_VIBE, 99) X(MP_RAIN, 100) \
	X(MP_FROST_NOZZLES_B, 101) X(MP_FROST_BOXES_B, 125) X(MP_RPP, 133) \
	X(MP_RPP_NEON, 134) X(MP_RPP_GLOW, 146) X(MP_RPP_STAGES, 158) X(MP_RPP_DROP, 159) \
	X(MP_RPP_PULSES, 160) X(MP_EYE, 172) X(MP_TOON_DECK, 173) X(MP_TOON_KERB_A, 174) \
	X(MP_TOON_KERB_B, 175) X(MP_TOON_ARROWS, 176)

#define MP_ROW_ENUM(name, row) name = row,
enum { MP_ROWS_LIST(MP_ROW_ENUM) MP_ROW_COUNT = 212 };
#undef MP_ROW_ENUM

// The same names for the shaders, as text to put ahead of their source.
#define MP_ROW_MSL(name, row) "constant int " #name " = " #row ";\n"
#define MP_ROWS_MSL MP_ROWS_LIST(MP_ROW_MSL)

#endif
