
// macOS
#if defined(__APPLE__) && defined(__MACH__)
	#include <OpenGL/gl.h>
	#include <OpenGL/glext.h>
	
	#define glGenVertexArrays glGenVertexArraysAPPLE
	#define glBindVertexArray glBindVertexArrayAPPLE
	#define glDeleteVertexArrays glDeleteVertexArraysAPPLE

// Linux
#elif defined(__unix__)
	#include <GL/glew.h>
	
// Windows
#elif defined(WIN32)
	#include <windows.h>

	#define GL3_PROTOTYPES 1
	#include <GL/glew.h>
	#include <GL/gl.h>
#endif



#include <stb_image_write.h>
#include <stdlib.h>

#include "system.h"
#include "render.h"
#include "render_api.h"   // this file is the GL arm: it defines render_gl_*
#include "wipeout/camera.h"
#include "mem.h"
#include "utils.h"


// ATLAS_SIZE cells across, ATLAS_ROWS cells up: 2048 x 4096 texels since 6 Nov
// (the three-game mix outgrew a square one). The two shaders below divide uv by
// these as literals - the GLSL is stringified, so a #define cannot reach it.
// The skyline allocator fills the lowest rows first, so every texture that fit
// before lands where it did and the picture is byte-identical, measured.
#define ATLAS_SIZE 64
#define ATLAS_ROWS 128
#define ATLAS_GRID 32
#define ATLAS_BORDER 16

#define RENDER_TRIS_BUFFER_CAPACITY 2048
#define TEXTURES_MAX 1024


#if defined(__EMSCRIPTEN__) || defined(USE_GLES2)
	// WebGL (GLES) needs the `precision` to be set, wheras OpenGL 2 
	// doesn't like that...
	#define SHADER_SOURCE(...) "precision highp float;" #__VA_ARGS__

	// WebGL1 only allows for a 16 bit depth buffer attachment, so
	// we sacrifice a bit of the near plane to get more precision
	// further out
	#define NEAR_PLANE 128.0
	#define FAR_PLANE (RENDER_FADEOUT_FAR)
	#define RENDER_DEPTH_BUFFER_INTERNAL_FORMAT GL_DEPTH_COMPONENT16

	// GLES2/WebGL1 can't reliably sample a depth texture, so keep the
	// write-only renderbuffer there. Depth-based effects (SSAO) are desktop-only.
	#define RENDER_DEPTH_TEXTURE 0
#else
	#define SHADER_SOURCE(...) #__VA_ARGS__

	#define NEAR_PLANE 16.0
	#define FAR_PLANE (RENDER_FADEOUT_FAR)
	#define RENDER_DEPTH_BUFFER_INTERNAL_FORMAT GL_DEPTH_COMPONENT24

	// Desktop GL: attach depth as a sampleable texture for the depth tier
	#define RENDER_DEPTH_TEXTURE 1
#endif
	

typedef struct {
	vec2i_t offset;
	vec2i_t size;
} render_texture_t;

uint16_t RENDER_NO_TEXTURE;

#define use_program(SHADER) \
	glUseProgram((SHADER)->program); \
	glBindVertexArray((SHADER)->vao);

#define bind_va_f(index, container, member, start) \
	glVertexAttribPointer( \
		index, member_size(container, member)/sizeof(float), GL_FLOAT, false, \
		sizeof(container), \
		(GLvoid*)(offsetof(container, member) + start) \
	)

#define bind_va_color(index, container, member, start) \
	glVertexAttribPointer( \
		index, 4,  GL_UNSIGNED_BYTE, true, \
		sizeof(container), \
		(GLvoid*)(offsetof(container, member) + start) \
	)


// Shaders compile at RUNTIME, so a green build proves nothing about them, and
// there are fifteen programs in this file. A failure therefore has to say
// which one - "Error compiling shader" with a driver log and no name was a
// fifteen-way guess.
static GLuint compile_shader(GLenum type, const char *source, const char *name) {
	GLuint shader = glCreateShader(type);
	glShaderSource(shader, 1, &source, NULL);
	glCompileShader(shader);
	
	GLint success;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
	if (!success) {
		int log_written;
		char log[512];
		glGetShaderInfoLog(shader, 512, &log_written, log);
		die("Error compiling %s %s shader: %s\n", name, type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
	}
	return shader;
}

static GLuint create_program(const char *vs_source, const char *fs_source, const char *name) {
	GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_source, name);
	GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_source, name);

	GLuint program = glCreateProgram();
	glAttachShader(program, vs);
	glAttachShader(program, fs);
	glLinkProgram(program);

	// A link failure is otherwise completely silent - a varying mismatch or one
	// sampler too many just draws garbage, with no clue where it came from.
	GLint linked;
	glGetProgramiv(program, GL_LINK_STATUS, &linked);
	if (!linked) {
		int log_written;
		char log[512];
		glGetProgramInfoLog(program, 512, &log_written, log);
		die("Error linking %s shader program: %s\n", name, log);
	}

	glUseProgram(program);
	return program;
}



// -----------------------------------------------------------------------------
// Main game shaders

static const char * const SHADER_GAME_VS = SHADER_SOURCE(
	attribute vec3 pos;
	attribute vec2 uv;
	attribute vec4 color;
	attribute vec3 normal;

	varying vec4 v_color;
	varying vec2 v_uv;
	varying vec3 v_normal;
	varying vec3 v_view;
	varying float v_fade;
	uniform mat4 view;
	uniform mat4 model;
	uniform mat4 projection;
	uniform vec2 screen;
	uniform vec3 camera_pos;
	uniform vec2 fade;
	uniform float time;

	void main(void) {
		vec4 world = model * vec4(pos, 1.0);
		gl_Position = projection * view * world;
		gl_Position.xy += screen.xy * gl_Position.w;
		v_color = color;

		// The far fadeout, handed to the fragment shader rather than applied to
		// alpha here. Fading by alpha made distant geometry SEE-THROUGH, and
		// since the scene props are drawn before the track, a half-faded track
		// section showed the hills straight through it - and a tall object
		// spanning the band went transparent at the top and solid at the base.
		// The fragment shader mixes toward the captured sky instead, so
		// geometry dissolves into the backdrop and is never see-through.
		v_fade = smoothstep(
			fade.y, fade.x, // fadeout far, near
			length(vec4(camera_pos, 1.0) - world)
		);

		v_uv = uv / vec2(2048.0, 4096.0); // ATLAS_GRID * ATLAS_SIZE, ATLAS_GRID * ATLAS_ROWS

		// Rotate the object-space normal into the world. No model matrix in this
		// game carries non-uniform scale, so the upper 3x3 is its own inverse
		// transpose and a w of 0 is enough to drop the translation. A zero
		// normal stays zero and the fragment shader reads that as unlit.
		v_normal = (model * vec4(normal, 0.0)).xyz;
		v_view = camera_pos - world.xyz;
	}
);

static const char * const SHADER_GAME_FS = SHADER_SOURCE(
	varying vec4 v_color;
	varying vec2 v_uv;
	varying vec3 v_normal;
	varying vec3 v_view;
	varying float v_fade;
	uniform sampler2D texture;
	uniform sampler2D sky;      // the backdrop, captured before anything occluded it
	uniform vec2 screen_size;   // of the buffer being drawn into, for gl_FragCoord
	uniform float sky_fade;     // 1 once the sky has been captured this frame
	uniform float sky_lod;      // mip bias into the capture, as the haze uses
	uniform float lighting;
	uniform float light_debug;

	void main(void) {
		vec4 tex_color = texture2D(texture, v_uv);
		vec4 color = tex_color * v_color;
		if (color.a == 0.0) {
			discard;
		}

		// Debug 3: how far into the fadeout is this fragment? Red is fully
		// faded (all backdrop), green is untouched. Past RENDER_FADEOUT_NEAR
		// the fade ramps up; it used to eat alpha, which made distant geometry
		// see-through and is the bug this replaced.
		if (light_debug > 2.5) {
			gl_FragColor = vec4(1.0 - v_fade, v_fade, 0.0, 1.0);
			return;
		}

		color.rgb = color.rgb * 2.0;

		// Only geometry that carries a normal is lit, so the track, sky, HUD and
		// particles are untouched however this is set.
		if (lighting > 0.5 && dot(v_normal, v_normal) > 0.0001) {
			vec3 N = normalize(v_normal);
			vec3 V = normalize(v_view);

			// One normal per face, so flipping it to face the eye cannot put a
			// seam inside a face. That settles the asset's winding convention
			// without measuring it, and with backface culling on it puts
			// dot(N, V) strictly above zero on every visible pixel - so the rim
			// below has no saturating case left.
			if (dot(N, V) < 0.0) { N = -N; }

			// The world is Y-down, so up is -Y. Key from above, front and left.
			vec3 L = normalize(vec3(-0.35, -1.0, -0.25));

			// Wrapped rather than clamped: most of a hull's visible area faces
			// away from this key, and max(dot, 0) pins all of it at one value
			// with no shaping left. Symmetric about 1.0, so this redistributes
			// the vertex colours' existing brightness instead of adding to it -
			// they already carry the artwork's own lighting, and the backbuffer
			// is 8-bit with no headroom to blow.
			float wrap = dot(N, L) * 0.5 + 0.5;
			color.rgb *= mix(0.85, 1.15, wrap);

			// smoothstep, not pow: pow never reaches zero, so every mildly
			// inclined panel picks up a wash, and with one normal per face that
			// wash is a flat tinted plate - a milder replay of the bug this
			// replaced. This is exactly zero until a face is well off the eye,
			// so only the facets ringing the silhouette light up.
			float rim = smoothstep(0.40, 1.0, 1.0 - dot(N, V));

			// Development views. 1 shows the normal as colour, which is the only
			// way to see whether the geometry is being described honestly; 2
			// shows the raw rim term, where a solid white region means the term
			// has saturated rather than falling off.
			if (light_debug > 1.5) { gl_FragColor = vec4(vec3(rim), 1.0); return; }
			if (light_debug > 0.5) { gl_FragColor = vec4(N * 0.5 + 0.5, 1.0); return; }

			// Near-white: a rim that adds more blue than white reads as tinted
			// plastic rather than as light catching an edge.
			color.rgb += vec3(0.85, 0.90, 1.00) * rim * 0.35;
		}

		// Dissolve into the backdrop rather than into transparency. The sky is
		// captured before the props and the track are drawn, so this is the
		// colour that was actually behind this pixel; mixing toward it takes
		// geometry to exactly the backdrop by the far plane, where the frustum
		// clips it anyway. Before the sky exists (the menus, which draw the
		// same models) nothing is far enough for the fade to be anything but
		// 1, so the old alpha path is kept only as an honest fallback.
		if (sky_fade > 0.5) {
			color.rgb = mix(texture2D(sky, gl_FragCoord.xy / screen_size, sky_lod).rgb, color.rgb, v_fade);
		}
		else {
			color.a *= v_fade;
		}

		gl_FragColor = color;
	}
);

typedef struct {
	GLuint program;
	GLuint vao;
	struct {
		GLuint view;
		GLuint model;
		GLuint projection;
		GLuint screen;
		GLuint camera_pos;
		GLuint fade;
		GLuint time;
		GLuint lighting;
		GLuint light_debug;
		GLuint screen_size;
		GLuint sky_fade;
		GLuint sky_lod;
	} uniform;
	struct {
		GLuint pos;
		GLuint uv;
		GLuint color;
		GLuint normal;
	} attribute;
} prg_game_t;

prg_game_t *shader_game_init(void) {
	prg_game_t *s = mem_bump(sizeof(prg_game_t));
	
	s->program = create_program(SHADER_GAME_VS, SHADER_GAME_FS, "game_fs");

	s->uniform.view = glGetUniformLocation(s->program, "view");
	s->uniform.model = glGetUniformLocation(s->program, "model");
	s->uniform.projection = glGetUniformLocation(s->program, "projection");
	s->uniform.screen = glGetUniformLocation(s->program, "screen");
	s->uniform.camera_pos = glGetUniformLocation(s->program, "camera_pos");
	s->uniform.fade = glGetUniformLocation(s->program, "fade");
	s->uniform.lighting = glGetUniformLocation(s->program, "lighting");
	s->uniform.light_debug = glGetUniformLocation(s->program, "light_debug");
	s->uniform.screen_size = glGetUniformLocation(s->program, "screen_size");
	s->uniform.sky_fade = glGetUniformLocation(s->program, "sky_fade");
	s->uniform.sky_lod = glGetUniformLocation(s->program, "sky_lod");

	// The atlas stays on unit 0; the captured sky sits on unit 1.
	glUseProgram(s->program);
	glUniform1i(glGetUniformLocation(s->program, "texture"), 0);
	glUniform1i(glGetUniformLocation(s->program, "sky"), 1);

	s->attribute.pos = glGetAttribLocation(s->program, "pos");
	s->attribute.uv = glGetAttribLocation(s->program, "uv");
	s->attribute.color = glGetAttribLocation(s->program, "color");
	s->attribute.normal = glGetAttribLocation(s->program, "normal");

	glGenVertexArrays(1, &s->vao);
	glBindVertexArray(s->vao);

	glEnableVertexAttribArray(s->attribute.pos);
	glEnableVertexAttribArray(s->attribute.uv);
	glEnableVertexAttribArray(s->attribute.color);
	glEnableVertexAttribArray(s->attribute.normal);

	bind_va_f(s->attribute.pos, vertex_t, pos, 0);
	bind_va_f(s->attribute.uv, vertex_t, uv, 0);
	bind_va_color(s->attribute.color, vertex_t, color, 0);
	bind_va_f(s->attribute.normal, vertex_t, normal, 0);

	return s;
}


// -----------------------------------------------------------------------------
// POST Effect shaders

static const char * const SHADER_POST_VS = SHADER_SOURCE(
	attribute vec3 pos;
	attribute vec2 uv;

	varying vec2 v_uv;

	uniform mat4 projection;
	uniform vec2 screen_size;
	uniform float time;
	
	void main(void) {
		gl_Position = projection * vec4(pos, 1.0);
		v_uv = uv;
	}
);

static const char * const SHADER_POST_FS_DEFAULT = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;
	uniform vec2 screen_size;

	void main(void) {
		gl_FragColor = texture2D(texture, v_uv);
	}
);

// CRT effect based on https://www.shadertoy.com/view/Ms23DR 
// by https://github.com/mattiasgustavsson/
static const char * const SHADER_POST_FS_CRT = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform float time;
	uniform sampler2D texture;
	uniform vec2 screen_size;

	vec2 curve(vec2 uv) {
		uv = (uv - 0.5) * 2.0;
		uv *= 1.1;	
		uv.x *= 1.0 + pow((abs(uv.y) / 5.0), 2.0);
		uv.y *= 1.0 + pow((abs(uv.x) / 4.0), 2.0);
		uv  = (uv / 2.0) + 0.5;
		uv =  uv *0.92 + 0.04;
		return uv;
	}

	void main(){
		vec2 uv = curve(gl_FragCoord.xy / screen_size);
		vec3 color;
		float x =  sin(0.3*time+uv.y*21.0)*sin(0.7*time+uv.y*29.0)*sin(0.3+0.33*time+uv.y*31.0)*0.0017;

		color.r = texture2D(texture, vec2(x+uv.x+0.001,uv.y+0.001)).x+0.05;
		color.g = texture2D(texture, vec2(x+uv.x+0.000,uv.y-0.002)).y+0.05;
		color.b = texture2D(texture, vec2(x+uv.x-0.002,uv.y+0.000)).z+0.05;
		color.r += 0.08*texture2D(texture, 0.75*vec2(x+0.025, -0.027)+vec2(uv.x+0.001,uv.y+0.001)).x;
		color.g += 0.05*texture2D(texture, 0.75*vec2(x+-0.022, -0.02)+vec2(uv.x+0.000,uv.y-0.002)).y;
		color.b += 0.08*texture2D(texture, 0.75*vec2(x+-0.02, -0.018)+vec2(uv.x-0.002,uv.y+0.000)).z;

		color = clamp(color*0.6+0.4*color*color*1.0,0.0,1.0);

		float vignette = (0.0 + 1.0*16.0*uv.x*uv.y*(1.0-uv.x)*(1.0-uv.y));
		color *= vec3(pow(vignette, 0.25));

		color *= vec3(0.95,1.05,0.95);
		color *= 2.8;

		float scanlines = clamp( 0.35+0.35*sin(3.5*time+uv.y*screen_size.y*1.5), 0.0, 1.0);
		
		float s = pow(scanlines,1.7);
		color = color * vec3(0.4+0.7*s);

		color *= 1.0+0.01*sin(110.0*time);
		if (uv.x < 0.0 || uv.x > 1.0)
			color *= 0.0;
		if (uv.y < 0.0 || uv.y > 1.0)
			color *= 0.0;
		
		color*=1.0-0.65*vec3(clamp((mod(gl_FragCoord.x, 2.0)-1.0)*2.0,0.0,1.0));
		gl_FragColor = vec4(color,1.0);
	}
);

typedef struct {
	GLuint program;
	GLuint vao;
	struct {
		GLuint projection;
		GLuint screen_size;
		GLuint time;
	} uniform;
	struct {
		GLuint pos;
		GLuint uv;
	} attribute;
} prg_post_t;

void shader_post_general_init(prg_post_t *s) {
	s->uniform.projection = glGetUniformLocation(s->program, "projection");
	s->uniform.screen_size = glGetUniformLocation(s->program, "screen_size");
	s->uniform.time = glGetUniformLocation(s->program, "time");

	s->attribute.pos = glGetAttribLocation(s->program, "pos");
	s->attribute.uv = glGetAttribLocation(s->program, "uv");

	glGenVertexArrays(1, &s->vao);
	glBindVertexArray(s->vao);

	glEnableVertexAttribArray(s->attribute.pos);
	glEnableVertexAttribArray(s->attribute.uv);

	bind_va_f(s->attribute.pos, vertex_t, pos, 0);
	bind_va_f(s->attribute.uv, vertex_t, uv, 0);
}

prg_post_t *shader_post_default_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_DEFAULT, "default");	
	shader_post_general_init(s);
	return s;
}

prg_post_t *shader_post_crt_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_CRT, "crt");
	shader_post_general_init(s);
	return s;
}

// Subtle colour grade. Chain-only "Enhanced" pass: gentle contrast S-curve,
// a modest saturation lift and a warm-highlight / cool-shadow split tone.
static const char * const SHADER_POST_FS_COLOR_GRADE = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;
	uniform vec2 screen_size;

	void main(void) {
		vec3 c = texture2D(texture, v_uv).rgb;
		c = mix(c, c * c * (3.0 - 2.0 * c), 0.30);
		float l = dot(c, vec3(0.299, 0.587, 0.114));
		c = mix(vec3(l), c, 1.15);
		c += (c - 0.5) * vec3(0.03, 0.0, -0.03);
		gl_FragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
	}
);

// Speed effects: a radial smear away from the centre of the screen, with the
// colour channels sampled at slightly different radii so the smear fringes.
// Both are driven by one signal - how far past its normal speed the ship is -
// so at racing pace there is nothing, and a boost blooms it in and out.
//
// One pass does both: the chromatic split rides the same taps as the blur, so
// the fringing costs nothing beyond a wider sample spread.
static GLuint speed_u_amount;

static const char * const SHADER_POST_FS_SPEED = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;
	uniform vec2 screen_size;
	uniform float amount;   // 0 at normal speed, 1 flat out

	void main(void) {
		vec2 dir = v_uv - vec2(0.5);

		// Leave the middle of the screen alone. That is where you are actually
		// looking, and smearing it reads as a filter over the game rather than
		// as the world going past.
		float reach = amount * smoothstep(0.10, 0.70, length(dir));

		vec3 sum = vec3(0.0);
		for (int i = 0; i < 8; i++) {
			vec2 off = dir * (float(i) / 7.0) * reach * 0.16;
			sum.r += texture2D(texture, v_uv - off * 1.08).r;
			sum.g += texture2D(texture, v_uv - off).g;
			sum.b += texture2D(texture, v_uv - off * 0.92).b;
		}

		gl_FragColor = vec4(sum / 8.0, 1.0);
	}
);

prg_post_t *shader_post_speed_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_SPEED, "speed");
	shader_post_general_init(s);
	speed_u_amount = glGetUniformLocation(s->program, "amount");
	return s;
}

// Distance haze. Every pixel is mixed toward the sky that was actually behind
// it, captured before anything else drew, so the hue is per-pixel correct -
// warm at the horizon, blue at the zenith - with nothing averaged and nothing
// tuned per track.
//
// The sky excludes itself for free: a sky pixel sits at the far plane and so
// takes the full strength, but mixing it toward itself is exactly identity.
prg_post_t *prg_fog;
static GLuint fog_u_near, fog_u_far, fog_u_proj_scale, fog_u_range, fog_u_strength, fog_u_sky_lod;

static const char * const SHADER_POST_FS_FOG = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;   // scene colour
	uniform sampler2D sky;       // the backdrop, before anything occluded it
	uniform sampler2D depth;
	uniform float z_near;
	uniform float z_far;
	uniform vec2 proj_scale;     // (projection[0][0], projection[1][1])
	uniform vec2 range;          // (onset, full) in world units
	uniform float strength;      // ceiling on the mix
	uniform float sky_lod;       // mip bias into the sky capture - see sky_blur_lod()

	float lin(float d) {
		float z = d * 2.0 - 1.0;
		return (2.0 * z_near * z_far) / (z_far + z_near - z * (z_far - z_near));
	}

	void main(void) {
		float d = texture2D(depth, v_uv).r;

		// The sky writes no depth, so it keeps the cleared 1.0 and would take
		// the full mix. That used to be free - a sky pixel mixed toward itself
		// is unchanged - but the backdrop is low-passed now, and mixing the sky
		// toward a blurred copy of itself would soften its own clouds and
		// horizon 40%. Leave it exactly as drawn.
		if (d >= 1.0 - 0.000001) {
			gl_FragColor = vec4(texture2D(texture, v_uv).rgb, 1.0);
			return;
		}

		float eye = lin(d);

		// Radial, not eye-space Z. Haze on a fixed piece of world must not
		// change as the camera yaws, and with a chase camera that pumps
		// visibly - eye-Z would breathe by cos(angle off axis).
		vec2 t = (v_uv * 2.0 - 1.0) / proj_scale;
		float dist = eye * sqrt(1.0 + dot(t, t));

		float f = smoothstep(range.x, range.y, dist) * strength;

		vec3 scene = texture2D(texture, v_uv).rgb;
		// A heavily low-passed level of the capture, not the pixel itself. The
		// sky textures carry detail - Arridos has its whole horizon of mesas and
		// scrub painted into the sky - and mixing toward the exact pixel copied
		// that detail onto solid rock and track 40% strong. Haze tends to the
		// sky's colour, never to a picture of it.
		vec3 back = texture2D(sky, v_uv, sky_lod).rgb;
		gl_FragColor = vec4(mix(scene, back, f), 1.0);
	}
);

prg_post_t *shader_post_fog_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_FOG, "fog");
	shader_post_general_init(s);
	fog_u_near = glGetUniformLocation(s->program, "z_near");
	fog_u_far = glGetUniformLocation(s->program, "z_far");
	fog_u_proj_scale = glGetUniformLocation(s->program, "proj_scale");
	fog_u_range = glGetUniformLocation(s->program, "range");
	fog_u_strength = glGetUniformLocation(s->program, "strength");
	fog_u_sky_lod = glGetUniformLocation(s->program, "sky_lod");
	GLuint u_texture = glGetUniformLocation(s->program, "texture");
	GLuint u_sky = glGetUniformLocation(s->program, "sky");
	GLuint u_depth = glGetUniformLocation(s->program, "depth");
	glUseProgram(s->program);
	glUniform1i(u_texture, 0);
	glUniform1i(u_sky, 1);
	glUniform1i(u_depth, 2);
	return s;
}

// Tunnel light shafts. Inside a tunnel the mouth ahead is the only bright thing
// on screen, so smearing the bright pixels radially away from it turns the
// opening into shafts. Two passes: gather at half resolution, then add.
//
// This is self-limiting in a useful way. It only smears what is actually bright
// on screen, so if the mouth is round a bend and out of sight there is nothing
// to smear and the effect quietly produces nothing, with no special case.
static GLuint shaft_u_light, shaft_u_density, shaft_add_u_amount, shaft_add_u_tint;

static const char * const SHADER_POST_FS_SHAFT = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;   // scene colour
	uniform vec2 light;          // tunnel mouth, in uv
	uniform float density;       // how far along the ray each step walks

	void main(void) {
		vec2 uv = v_uv;
		vec2 step_uv = (uv - light) * (density / 24.0);

		vec3 sum = vec3(0.0);
		float decay = 1.0;
		for (int i = 0; i < 24; i++) {
			vec3 c = texture2D(texture, uv).rgb;

			// Only the opening should cast. Keying on brightness rather than on
			// depth keeps this out of the depth tier entirely, which matters
			// because the sky writes no depth and a tunnel mouth often shows it.
			float l = dot(c, vec3(0.299, 0.587, 0.114));
			sum += c * smoothstep(0.40, 0.85, l) * decay;

			uv -= step_uv;
			decay *= 0.95;
		}

		gl_FragColor = vec4(sum / 24.0, 1.0);
	}
);

static const char * const SHADER_POST_FS_SHAFT_ADD = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;   // scene colour
	uniform sampler2D shafts;
	uniform float amount;
	uniform vec3 tint;

	void main(void) {
		vec3 scene = texture2D(texture, v_uv).rgb;
		vec3 rays = texture2D(shafts, v_uv).rgb;
		gl_FragColor = vec4(scene + rays * tint * amount, 1.0);
	}
);

prg_post_t *shader_post_shaft_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_SHAFT, "shaft");
	shader_post_general_init(s);
	shaft_u_light = glGetUniformLocation(s->program, "light");
	shaft_u_density = glGetUniformLocation(s->program, "density");
	return s;
}

prg_post_t *shader_post_shaft_add_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_SHAFT_ADD, "shaft_add");
	shader_post_general_init(s);
	shaft_add_u_amount = glGetUniformLocation(s->program, "amount");
	shaft_add_u_tint = glGetUniformLocation(s->program, "tint");
	GLuint u_texture = glGetUniformLocation(s->program, "texture");
	GLuint u_shafts = glGetUniformLocation(s->program, "shafts");
	glUseProgram(s->program);
	glUniform1i(u_texture, 0);
	glUniform1i(u_shafts, 1);
	return s;
}

prg_post_t *shader_post_color_grade_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_COLOR_GRADE, "color_grade");
	shader_post_general_init(s);
	return s;
}

// Bloom (chain-only "Enhanced" effect): bright-pass threshold, separable
// Gaussian blur at half resolution, additive composite. Fragment-only,
// orchestrated as several passes by render_bloom().

static const char * const SHADER_POST_FS_BLOOM_THRESHOLD = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;
	uniform vec2 screen_size;

	void main(void) {
		vec3 c = texture2D(texture, v_uv).rgb;
		float l = dot(c, vec3(0.299, 0.587, 0.114));
		gl_FragColor = vec4(c * smoothstep(0.6, 0.9, l), 1.0);
	}
);

static const char * const SHADER_POST_FS_BLOOM_BLUR = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;
	uniform vec2 screen_size;   // blur buffer size
	uniform vec2 direction;     // (1,0) horizontal, (0,1) vertical

	void main(void) {
		vec2 texel = direction / screen_size;
		vec3 c  = texture2D(texture, v_uv).rgb * 0.227027;
		c += texture2D(texture, v_uv + texel * 1.384615).rgb * 0.316216;
		c += texture2D(texture, v_uv - texel * 1.384615).rgb * 0.316216;
		c += texture2D(texture, v_uv + texel * 3.230769).rgb * 0.070270;
		c += texture2D(texture, v_uv - texel * 3.230769).rgb * 0.070270;
		gl_FragColor = vec4(c, 1.0);
	}
);

static const char * const SHADER_POST_FS_BLOOM_COMPOSITE = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;   // base (chain src)
	uniform sampler2D bloom;     // blurred bright-pass
	uniform vec2 screen_size;

	void main(void) {
		vec3 base = texture2D(texture, v_uv).rgb;
		vec3 b    = texture2D(bloom,   v_uv).rgb;
		gl_FragColor = vec4(base + b * 0.8, 1.0);
	}
);

static GLuint bloom_blur_u_direction;
static GLuint bloom_composite_u_bloom;

prg_post_t *shader_post_bloom_threshold_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_BLOOM_THRESHOLD, "bloom_threshold");
	shader_post_general_init(s);
	return s;
}

prg_post_t *shader_post_bloom_blur_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_BLOOM_BLUR, "bloom_blur");
	shader_post_general_init(s);
	bloom_blur_u_direction = glGetUniformLocation(s->program, "direction");
	return s;
}

prg_post_t *shader_post_bloom_composite_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_BLOOM_COMPOSITE, "bloom_composite");
	shader_post_general_init(s);
	bloom_composite_u_bloom = glGetUniformLocation(s->program, "bloom");
	GLuint u_texture = glGetUniformLocation(s->program, "texture");
	glUseProgram(s->program);
	glUniform1i(u_texture, 0);
	glUniform1i(bloom_composite_u_bloom, 1);
	return s;
}

// Emissive geometry (PLAN.md 10.3). Triangles the game pushed through
// render_gl_push_emissive() during the scene draw - boost and pickup pads, the
// ship engine intakes the assets already flag PRM_SHIP_ENGINE - are drawn into
// the bloom source after the bright-pass, so they bloom by identity rather
// than by being bright enough to pass the luminance threshold. The bloom
// buffer carries no depth, so occlusion is settled here against the scene's
// own depth texture: a fragment further from the eye than what the scene drew
// at that pixel is discarded. Compared in eye units with a relative tolerance,
// because the emissive triangles ARE the scene triangles and a half-resolution
// rasterisation of the same surface against a full-resolution depth sample
// lands a hair off in the non-linear 16..64000 range.
#if RENDER_DEPTH_TEXTURE

static const char * const SHADER_EMISSIVE_VS = SHADER_SOURCE(
	attribute vec3 pos;
	attribute vec2 uv;
	attribute vec4 color;

	varying vec4 v_color;
	varying vec2 v_uv;
	uniform mat4 view;
	uniform mat4 projection;

	void main(void) {
		gl_Position = projection * view * vec4(pos, 1.0);
		v_color = color;
		v_uv = uv / vec2(2048.0, 4096.0); // as the game shader
	}
);

static const char * const SHADER_EMISSIVE_FS = SHADER_SOURCE(
	varying vec4 v_color;
	varying vec2 v_uv;
	uniform sampler2D texture;   // the atlas, unit 0
	uniform sampler2D depth;     // the scene depth, unit 1
	uniform vec2 screen_size;    // the bloom buffer's size, for gl_FragCoord
	uniform float z_near;
	uniform float z_far;
	uniform float strength;

	float lin(float d) {
		float z = d * 2.0 - 1.0;
		return (2.0 * z_near * z_far) / (z_far + z_near - z * (z_far - z_near));
	}

	void main(void) {
		vec4 color = texture2D(texture, v_uv) * v_color;
		if (color.a == 0.0) {
			discard;
		}
		float here = lin(gl_FragCoord.z);
		float scene = lin(texture2D(depth, gl_FragCoord.xy / screen_size).r);
		if (here > scene * 1.015 + 8.0) {
			discard;
		}
		gl_FragColor = vec4(color.rgb * 2.0 * strength, 1.0);
	}
);

typedef struct {
	GLuint program;
	GLuint vao;
	struct {
		GLuint view;
		GLuint projection;
		GLuint screen_size;
		GLuint z_near;
		GLuint z_far;
		GLuint strength;
	} uniform;
	struct {
		GLuint pos;
		GLuint uv;
		GLuint color;
	} attribute;
} prg_emissive_t;

prg_emissive_t *shader_emissive_init(void) {
	prg_emissive_t *s = mem_bump(sizeof(prg_emissive_t));
	s->program = create_program(SHADER_EMISSIVE_VS, SHADER_EMISSIVE_FS, "emissive");
	s->uniform.view = glGetUniformLocation(s->program, "view");
	s->uniform.projection = glGetUniformLocation(s->program, "projection");
	s->uniform.screen_size = glGetUniformLocation(s->program, "screen_size");
	s->uniform.z_near = glGetUniformLocation(s->program, "z_near");
	s->uniform.z_far = glGetUniformLocation(s->program, "z_far");
	s->uniform.strength = glGetUniformLocation(s->program, "strength");
	GLuint u_texture = glGetUniformLocation(s->program, "texture");
	GLuint u_depth = glGetUniformLocation(s->program, "depth");
	glUseProgram(s->program);
	glUniform1i(u_texture, 0);
	glUniform1i(u_depth, 1);

	s->attribute.pos = glGetAttribLocation(s->program, "pos");
	s->attribute.uv = glGetAttribLocation(s->program, "uv");
	s->attribute.color = glGetAttribLocation(s->program, "color");

	glGenVertexArrays(1, &s->vao);
	glBindVertexArray(s->vao);
	glEnableVertexAttribArray(s->attribute.pos);
	glEnableVertexAttribArray(s->attribute.uv);
	glEnableVertexAttribArray(s->attribute.color);
	bind_va_f(s->attribute.pos, vertex_t, pos, 0);
	bind_va_f(s->attribute.uv, vertex_t, uv, 0);
	bind_va_color(s->attribute.color, vertex_t, color, 0);
	return s;
}

#endif // RENDER_DEPTH_TEXTURE

#if RENDER_DEPTH_TEXTURE

// SSAO (chain-only "Enhanced" effect, desktop only). View-space position and
// normal are reconstructed from the depth texture (no G-buffer); a rotated
// hemisphere kernel gathers occlusion, which is blurred and multiplied into
// the scene colour. Fragment-only; orchestrated by render_ssao().

// Radius is in WORLD units so the AO footprint stays pinned to world features
// (contact shadows grow naturally as you approach, instead of receding). Bias
// stays a fraction of view depth so it always clears the depth-precision step.
// Contact-scale ambient occlusion. The baked track AO already carries the
// large-scale static occlusion, so the only thing screen space can usefully add
// is the DYNAMIC contact a bake cannot know about - a ship over the track, a
// craft against a wall. Tuned as a tight seam, not broad ambient shading.
#define SSAO_KERNEL_SIZE 32
#define SSAO_RADIUS 140.0        // world-space cap on the sampling radius
#define SSAO_MAX_SCREEN 0.15     // and its cap as a fraction of half-screen height
#define SSAO_BIAS 0.025          // depth-proportional, capped against the radius
#define SSAO_INTENSITY 0.7
#define SSAO_BLUR_PASSES 2   // horizontal then vertical

prg_post_t *prg_ssao;
prg_post_t *prg_ssao_blur;
prg_post_t *prg_ssao_apply;
static GLuint ssao_noise_texture = 0;
// Extra (non-generic) uniform locations for the SSAO program
static GLuint ssao_u_scene_projection, ssao_u_near, ssao_u_far, ssao_u_proj_scale;
static GLuint ssao_u_noise_scale, ssao_u_radius, ssao_u_bias, ssao_u_intensity;
static GLuint ssao_u_max_screen;
static GLuint ssao_apply_u_debug;
static GLuint ssao_blur_u_near, ssao_blur_u_far, ssao_blur_u_direction;

static const char * const SHADER_POST_FS_SSAO = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D depth;
	uniform sampler2D noise;
	uniform vec2 noise_scale;
	uniform vec2 screen_size;   // AO buffer size (for the texel step)
	uniform vec3 kernel[KERNEL_SIZE];
	uniform mat4 scene_projection;
	uniform float z_near;
	uniform float z_far;
	uniform vec2 proj_scale;   // (projection[0][0], projection[1][1])
	uniform float radius;
	uniform float max_screen;
	uniform float bias;
	uniform float intensity;

	vec3 view_pos(vec2 uv) {
		float d = texture2D(depth, uv).r;
		float z = d * 2.0 - 1.0;
		float eye = (2.0 * z_near * z_far) / (z_far + z_near - z * (z_far - z_near));
		vec2 ndc = uv * 2.0 - 1.0;
		return vec3(ndc.x * eye / proj_scale.x, ndc.y * eye / proj_scale.y, -eye);
	}

	void main(void) {
		// The sky writes no depth, so a sky pixel keeps the cleared value and
		// sits at the far plane - there is nothing there to occlude or be
		// occluded. Write "open" and return before the neighbour reconstruction
		// and the kernel loop: correct, and a saving on every sky pixel. (Ship
		// shadows and particles also write no depth and sit here too, which is
		// no worse than before - they were shaded by whatever lay behind them.)
		if (texture2D(depth, v_uv).r >= 0.999999) {
			gl_FragColor = vec4(1.0);
			return;
		}

		vec3 P = view_pos(v_uv);

		// Edge-aware normal from depth: take the closer neighbour on each axis
		// so normals stay smooth on flat faces and don't bleed across silhouettes
		// (cheaper and far less noisy than dFdx/dFdy on low-poly geometry).
		vec2 texel = 1.0 / screen_size;
		vec3 Pr = view_pos(v_uv + vec2(texel.x, 0.0));
		vec3 Pl = view_pos(v_uv - vec2(texel.x, 0.0));
		vec3 Pu = view_pos(v_uv + vec2(0.0, texel.y));
		vec3 Pd = view_pos(v_uv - vec2(0.0, texel.y));
		vec3 dx = (abs(Pr.z - P.z) < abs(Pl.z - P.z)) ? (Pr - P) : (P - Pl);
		vec3 dy = (abs(Pu.z - P.z) < abs(Pd.z - P.z)) ? (Pu - P) : (P - Pd);
		vec3 N = normalize(cross(dx, dy));
		if (N.z < 0.0) { N = -N; }   // face the camera

		vec3 rvec = vec3(texture2D(noise, v_uv * noise_scale).xy * 2.0 - 1.0, 0.0);
		vec3 T = normalize(rvec - N * dot(rvec, N));
		vec3 B = cross(N, T);
		mat3 TBN = mat3(T, B, N);

		// The radius is a world-space size, but its PROJECTED size is clamped.
		// Unclamped, a 160-unit radius covers 512 px at 1440p on geometry 300
		// units away - a third of the screen height - so instead of occlusion
		// it painted broad dark smears across the flat road, which is what made
		// this read as grime. max_screen is that footprint as a fraction of
		// half-screen height, so the sample pattern stays contact-sized at
		// every distance.
		float lin = abs(P.z);
		float r = min(radius, max_screen * lin / proj_scale.y);

		// The bias must stay above the depth-reconstruction noise floor, which
		// grows with distance - hence the depth-proportional term. But it also
		// must never approach the radius, or every sample reads as an occluder
		// at one end and none do at the other. Unclamped it reached the full
		// radius at ~6400 units and silently killed the effect beyond that;
		// dropped to a small constant it fires everywhere and washes the road
		// flat. Capping it against r is what keeps both ends sane.
		// Scaled up on grazing surfaces. A normal reconstructed from depth is
		// worst exactly where the surface runs away from the camera, which on
		// a race track is the road stretching to the horizon - the taps land
		// under the surface and the whole road reads as occluded. N.z is how
		// square-on the surface is, so dividing by it widens the guard just
		// where the reconstruction is least trustworthy.
		float b = min(bias * lin, 0.35 * r) / max(N.z, 0.25);

		float occ = 0.0;
		for (int i = 0; i < KERNEL_SIZE; i++) {
			vec3 samp = P + (TBN * kernel[i]) * r;
			vec4 off = scene_projection * vec4(samp, 1.0);
			off.xyz /= off.w;
			vec2 suv = off.xy * 0.5 + 0.5;
			float sample_z = view_pos(suv).z;
			float range = smoothstep(0.0, 1.0, r / max(abs(P.z - sample_z), 0.0001));
			// Soft occlusion ramp (instead of a binary step) so the AO does not
			// snap at depth-quantization boundaries or polygon-face seams.
			occ += smoothstep(b, 2.0 * b, sample_z - samp.z) * range;
		}
		occ = 1.0 - (occ / KERNEL_SIZE_F) * intensity;
		gl_FragColor = vec4(vec3(occ), 1.0);
	}
);

// Separable bilateral Gaussian, run once horizontally and once vertically.
// This replaced a 25-tap non-separable BOX blur that had no spatial weighting
// at all - every tap in the 5x5 counted equally, which smears an AO term that
// should fall off with distance. Two 9-tap passes are both cheaper and better
// shaped.
static const char * const SHADER_POST_FS_SSAO_BLUR = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;   // AO
	uniform sampler2D depth;     // scene depth (for edge-aware weighting)
	uniform vec2 screen_size;    // AO buffer size
	uniform vec2 direction;      // (1,0) horizontal, (0,1) vertical
	uniform float z_near;
	uniform float z_far;

	float lin(float d) {
		float z = d * 2.0 - 1.0;
		return (2.0 * z_near * z_far) / (z_far + z_near - z * (z_far - z_near));
	}

	void main(void) {
		vec2 texel = direction / screen_size;
		float center = lin(texture2D(depth, v_uv).r);
		float falloff = center * 0.05 + 0.001;

		// A 5-tap Gaussian, written out rather than held in an indexed local
		// array - a dynamically indexed local array on this GLSL 1.10 path
		// spills to scratch memory. Nine taps per pass cost 1.1 ms against a
		// 4.17 ms frame budget for a difference not visible on an AO term this
		// subtle, so the kernel is deliberately short.
		float sum = texture2D(texture, v_uv).r * 0.3877;
		float wsum = 0.3877;

		vec2 o1 = texel;
		vec2 o2 = texel * 2.0;
		float w;

		w = 0.2448 * exp(-abs(lin(texture2D(depth, v_uv + o1).r) - center) / falloff);
		sum += texture2D(texture, v_uv + o1).r * w; wsum += w;
		w = 0.2448 * exp(-abs(lin(texture2D(depth, v_uv - o1).r) - center) / falloff);
		sum += texture2D(texture, v_uv - o1).r * w; wsum += w;

		w = 0.0614 * exp(-abs(lin(texture2D(depth, v_uv + o2).r) - center) / falloff);
		sum += texture2D(texture, v_uv + o2).r * w; wsum += w;
		w = 0.0614 * exp(-abs(lin(texture2D(depth, v_uv - o2).r) - center) / falloff);
		sum += texture2D(texture, v_uv - o2).r * w; wsum += w;

		gl_FragColor = vec4(vec3(sum / max(wsum, 0.0001)), 1.0);
	}
);

static const char * const SHADER_POST_FS_SSAO_APPLY = SHADER_SOURCE(
	varying vec2 v_uv;

	uniform sampler2D texture;   // scene colour
	uniform sampler2D ao;        // blurred occlusion
	uniform float debug_ao;      // 1.0 shows the occlusion term on its own

	void main(void) {
		vec3 c = texture2D(texture, v_uv).rgb;
		float a = texture2D(ao, v_uv).r;
		if (debug_ao > 0.5) {
			gl_FragColor = vec4(vec3(a), 1.0);
			return;
		}
		gl_FragColor = vec4(c * a, 1.0);
	}
);

// The kernel and the 4x4 noise below must not move: every SSAO capture in
// ROADMAP.md was taken with these exact numbers. They used to come from libc
// rand(), which was safe only by accident of ORDER - render_gl_init() runs from
// system_init() before game_init() seeds, so they drew from the un-seeded
// process state. The Metal arm will create objects earlier than this, and
// creating a MetalFX scaler re-seeds rand() outright, so that accident stops
// holding.
//
// This IS macOS rand(), written out: Darwin's rand() is the minimal-standard
// Lehmer generator, s = s * 16807 mod (2^31-1), and an un-seeded process
// starts at s = 1 (measured 2026-09-20 over 2,000,000 draws from two seeds,
// zero mismatches). So the kernel is the kernel that shipped, bit for bit, and
// it no longer depends on anything outside this file.
//
// One continuous stream across BOTH consumers: 128 draws in
// shader_post_ssao_init, then 32 in render_ssao_init_noise. Do not reset it
// between them, and do not insert a draw between them, or the noise changes.
static uint32_t ssao_rand_state = 1;

static float ssao_randf(void) {
	ssao_rand_state = (uint32_t)(((uint64_t)ssao_rand_state * 16807u) % 2147483647u);
	return (float)ssao_rand_state / (float)0x7fffffff;
}

prg_post_t *shader_post_ssao_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));

	// SHADER_SOURCE stringifies its argument, so a C #define never reaches the
	// GLSL - the shader used to carry three bare 32s that had to be kept in
	// step with SSAO_KERNEL_SIZE by hand, and changing the C constant alone
	// made a shader that read 32 entries of a 16-entry uniform array, at
	// runtime, with a green build. The size is now injected as a GLSL #define
	// in front of the source, so there is one number.
	char header[96];
	snprintf(header, sizeof(header), "#define KERNEL_SIZE %d\n#define KERNEL_SIZE_F %d.0\n", SSAO_KERNEL_SIZE, SSAO_KERNEL_SIZE);
	size_t len = strlen(header) + strlen(SHADER_POST_FS_SSAO) + 1;
	char *source = mem_bump((uint32_t)len);
	snprintf(source, len, "%s%s", header, SHADER_POST_FS_SSAO);
	s->program = create_program(SHADER_POST_VS, source, "ssao");
	shader_post_general_init(s);

	ssao_u_scene_projection = glGetUniformLocation(s->program, "scene_projection");
	ssao_u_near = glGetUniformLocation(s->program, "z_near");
	ssao_u_far = glGetUniformLocation(s->program, "z_far");
	ssao_u_proj_scale = glGetUniformLocation(s->program, "proj_scale");
	ssao_u_noise_scale = glGetUniformLocation(s->program, "noise_scale");
	ssao_u_radius = glGetUniformLocation(s->program, "radius");
	ssao_u_max_screen = glGetUniformLocation(s->program, "max_screen");
	ssao_u_bias = glGetUniformLocation(s->program, "bias");
	ssao_u_intensity = glGetUniformLocation(s->program, "intensity");

	GLuint u_depth = glGetUniformLocation(s->program, "depth");
	GLuint u_noise = glGetUniformLocation(s->program, "noise");
	GLuint u_kernel = glGetUniformLocation(s->program, "kernel");

	// Build the hemisphere sample kernel, weighted toward the origin.
	// One random radius per sample, applied to the whole normalised direction.
	// Scaling each component by its own independent random - as this did - is
	// not a radius jitter: it rotates every sample off the direction that was
	// just chosen and bunches the distribution towards the axes.
	float kernel[SSAO_KERNEL_SIZE * 3];
	for (int i = 0; i < SSAO_KERNEL_SIZE; i++) {
		vec3_t v = vec3(ssao_randf() * 2.0 - 1.0, ssao_randf() * 2.0 - 1.0, ssao_randf());
		v = vec3_normalize(v);
		float s2 = (float)i / (float)SSAO_KERNEL_SIZE;
		float scale = 0.1 + 0.9 * (s2 * s2);   // longer samples later in the kernel
		float radius = scale * ssao_randf();
		kernel[i * 3 + 0] = v.x * radius;
		kernel[i * 3 + 1] = v.y * radius;
		kernel[i * 3 + 2] = v.z * radius;
	}

	glUseProgram(s->program);
	glUniform1i(u_depth, 0);
	glUniform1i(u_noise, 1);
	glUniform3fv(u_kernel, SSAO_KERNEL_SIZE, kernel);
	return s;
}

prg_post_t *shader_post_ssao_blur_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_SSAO_BLUR, "ssao_blur");
	shader_post_general_init(s);
	ssao_blur_u_near = glGetUniformLocation(s->program, "z_near");
	ssao_blur_u_far = glGetUniformLocation(s->program, "z_far");
	ssao_blur_u_direction = glGetUniformLocation(s->program, "direction");
	GLuint u_texture = glGetUniformLocation(s->program, "texture");
	GLuint u_depth = glGetUniformLocation(s->program, "depth");
	glUseProgram(s->program);
	glUniform1i(u_texture, 0);
	glUniform1i(u_depth, 1);
	return s;
}

prg_post_t *shader_post_ssao_apply_init(void) {
	prg_post_t *s = mem_bump(sizeof(prg_post_t));
	s->program = create_program(SHADER_POST_VS, SHADER_POST_FS_SSAO_APPLY, "ssao_apply");
	shader_post_general_init(s);
	ssao_apply_u_debug = glGetUniformLocation(s->program, "debug_ao");
	GLuint u_texture = glGetUniformLocation(s->program, "texture");
	GLuint u_ao = glGetUniformLocation(s->program, "ao");
	glUseProgram(s->program);
	glUniform1i(u_texture, 0);
	glUniform1i(u_ao, 1);
	return s;
}

// 4x4 noise texture of random tangent-plane rotations (encoded into RG)
static void render_ssao_init_noise(void) {
	rgba_t noise[16];
	for (int i = 0; i < 16; i++) {
		noise[i] = rgba(
			(uint8_t)(ssao_randf() * 255.0),
			(uint8_t)(ssao_randf() * 255.0),
			128, 255
		);
	}
	glGenTextures(1, &ssao_noise_texture);
	glBindTexture(GL_TEXTURE_2D, ssao_noise_texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, noise);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
}

#endif // RENDER_DEPTH_TEXTURE



// -----------------------------------------------------------------------------

static GLuint vbo;

static tris_t tris_buffer[RENDER_TRIS_BUFFER_CAPACITY];
static uint32_t tris_len = 0;

static vec2i_t screen_size;
static vec2i_t backbuffer_size;

static uint32_t atlas_map[ATLAS_SIZE] = {0};
static GLuint atlas_texture = 0;
static render_blend_mode_t blend_mode = RENDER_BLEND_NORMAL;

static mat4_t projection_mat_2d = mat4_identity();
static mat4_t projection_mat_bb = mat4_identity();
static mat4_t projection_mat_3d = mat4_identity();
static mat4_t sprite_mat = mat4_identity();
static mat4_t view_mat = mat4_identity();


static render_texture_t textures[TEXTURES_MAX];
static uint32_t textures_len = 0;
static bool texture_mipmap_is_dirty = false;

static render_resolution_t render_res;
static GLuint backbuffer = 0;
static GLuint backbuffer_texture = 0;
static GLuint backbuffer_depth_buffer = 0;
#if RENDER_DEPTH_TEXTURE
	static GLuint backbuffer_depth_texture = 0;
#endif

// Second scene-resolution colour buffer. Scene-space post (bloom, later the
// depth tier) composites the 3D scene into this, then the HUD draws on top of
// it. Colour-only: the HUD is 2D and needs no depth.
static GLuint backbuffer2 = 0;
static GLuint backbuffer2_texture = 0;

// The scene buffer the display chain samples at frame end. Reset to the main
// backbuffer each frame; render_gl_scene_post() swaps it to backbuffer2.
static GLuint current_scene_fbo = 0;
static GLuint current_scene_texture = 0;
// 2097's live screens (render_set_live_screens) and whether this frame was a
// race's - only then is there a frame to show.
#define LIVE_SCREENS_MAX 8
static int16_t live_screens[LIVE_SCREENS_MAX];
static int live_screens_len = 0;
static GLuint live_screens_fbo = 0;
static bool gl_seam_crossed = false;

prg_game_t *prg_game;
prg_post_t *prg_post;
prg_post_t *prg_post_effects[NUM_RENDER_POST_EFFCTS] = {};

// Per-pixel lighting on models that carry normals (ships). Lives in the game
// shader rather than the post chain, so unlike the scene-space effects it also
// applies to the 3D models drawn behind the menus.
static bool ship_lighting = false;
static int ship_light_debug = 0;
static bool fog_enabled = false;
// See render_gl_set_fog_gate. 1 = open sky, full fog; 0 = enclosed, none.
static float fog_gate = 1.0f;
// The colour buffer as it stood when only the sky had been drawn. Cleared each
// frame so the pass can never sample a texture that was never written - the
// allocation leaves it undefined and render_gl_set_resolution is reachable
// mid-frame.
static bool sky_captured = false;
static GLuint sky_texture = 0;
static bool speed_fx = false;
// Negative means "use the real signal". Pinning it is the only practical way to
// judge this effect: the overspeed spike lasts a fraction of a second, so a
// capture almost always lands on a frame where it is doing nothing.
static float speed_override = -1.0;
prg_post_t *prg_speed;

static bool light_shafts_enabled = false;
static vec2_t shaft_light_uv = {0.5, 0.5};
static float shaft_amount = 0.0;   // 0 when not in a tunnel, faded by race.c
// Negative means "use the real signal". Same reasoning as the speed override:
// the effect only fires inside a tunnel, so a capture that is not in one shows
// nothing and proves nothing.
static float shaft_override = -1.0;
prg_post_t *prg_shaft;
prg_post_t *prg_shaft_add;
static GLuint shaft_fbo = 0;
static GLuint shaft_texture = 0;
static vec2i_t shaft_size;

// Post-process chain state
#define BLOOM_BLUR_ITERATIONS 3
static render_post_effect_t current_post_effect = RENDER_POST_NONE;
static bool post_enhanced = false;
static bool post_bloom = false;
static GLuint post_fbo[2] = {0, 0};
static GLuint post_texture[2] = {0, 0};
static GLuint bloom_fbo[2] = {0, 0};
static GLuint bloom_texture[2] = {0, 0};
static vec2i_t bloom_size;
prg_post_t *prg_bloom_threshold;
prg_post_t *prg_bloom_blur;
prg_post_t *prg_bloom_composite;

// Emissive geometry for the bloom stage - see the shader above. Collected
// during the scene draw in world space (the model matrix is applied at push,
// since it is long gone by the time the post chain runs), consumed once by
// render_bloom(), cleared every frame. The cap is generous: a track has at most
// ~110 pad faces (220 triangles) and a hull 8-12 engine primitives.
#define EMISSIVE_TRIS_MAX 1024
#define EMISSIVE_STRENGTH 1.0f
static bool emissive_enabled = false;
static tris_t emissive_buffer[EMISSIVE_TRIS_MAX];
static uint32_t emissive_len = 0;
static uint32_t emissive_dropped = 0;
static mat4_t current_model_mat;
#if RENDER_DEPTH_TEXTURE
	prg_emissive_t *prg_emissive;
#endif

#if RENDER_DEPTH_TEXTURE
	static bool post_ssao = false;
	static bool post_ssao_debug = false;
	static GLuint ao_fbo[2] = {0, 0};
	static GLuint ao_texture[2] = {0, 0};
	static vec2i_t ao_size;
#endif

// Intra-frame counts
static render_stats_t running_stats = {0};
// Previous frame's total stats (copy of running_stats in render_gl_frame_end())
static render_stats_t end_stats = {0};


static void render_flush(void);


// static void gl_message_callback(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length, const GLchar *message, const void *userParam) {
// 	puts(message);
// }

void render_gl_init(vec2i_t screen_size) {	
	#if defined(__APPLE__) && defined(__MACH__)
		// OSX
		// (nothing to do here)
	#else
		// Windows, Linux
		glewExperimental = GL_TRUE;
		glewInit();
	#endif

	// glEnable(GL_DEBUG_OUTPUT);
	// glDebugMessageCallback(gl_message_callback, NULL);
	// glDebugMessageControl(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, NULL, GL_TRUE);


	// Atlas Texture

	glGenTextures(1, &atlas_texture);
	glBindTexture(GL_TEXTURE_2D, atlas_texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, RENDER_USE_MIPMAPS ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	float anisotropy = 0;
	glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &anisotropy);
	glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, anisotropy);

	uint32_t tw = ATLAS_SIZE * ATLAS_GRID;
	uint32_t th = ATLAS_ROWS * ATLAS_GRID;
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	printf("atlas texture %5d\n", atlas_texture);
	

	// Tris buffer

	glGenBuffers(1, &vbo);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);


	// Post Shaders

	prg_post_effects[RENDER_POST_NONE] = shader_post_default_init();
	prg_post_effects[RENDER_POST_CRT] = shader_post_crt_init();
	prg_post_effects[RENDER_POST_COLOR_GRADE] = shader_post_color_grade_init();
	prg_speed = shader_post_speed_init();
	prg_fog = shader_post_fog_init();
	prg_shaft = shader_post_shaft_init();
	prg_shaft_add = shader_post_shaft_add_init();
	prg_bloom_threshold = shader_post_bloom_threshold_init();
	prg_bloom_blur = shader_post_bloom_blur_init();
	prg_bloom_composite = shader_post_bloom_composite_init();
	#if RENDER_DEPTH_TEXTURE
		prg_emissive = shader_emissive_init();
		prg_ssao = shader_post_ssao_init();
		prg_ssao_blur = shader_post_ssao_blur_init();
		prg_ssao_apply = shader_post_ssao_apply_init();
		render_ssao_init_noise();
	#endif
	render_gl_set_post_effect(RENDER_POST_NONE);

	// Game shader

	prg_game = shader_game_init();
	use_program(prg_game);

	render_gl_set_view(vec3(0, 0, 0), vec3(0, 0, 0));
	render_gl_set_model_mat(&mat4_identity());

	glEnable(GL_CULL_FACE);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);


	// Create white texture

	rgba_t white_pixels[4] = {
		rgba(128,128,128,255), rgba(128,128,128,255),
		rgba(128,128,128,255), rgba(128,128,128,255)
	};
	RENDER_NO_TEXTURE = render_gl_texture_create(2, 2, white_pixels);


	// Backbuffer

	render_res = RENDER_RES_NATIVE;
	render_gl_set_screen_size(screen_size);
}

void render_gl_cleanup(void) {
	// TODO
}


static mat4_t render_setup_2d_projection_mat(vec2i_t size) {
	float near = -1;
	float far = 1;
	float left = 0;
	float right = size.x;
	float bottom = size.y;
	float top = 0;
	float lr = 1 / (left - right);
	float bt = 1 / (bottom - top);
	float nf = 1 / (near - far);
	return mat4(
		-2 * lr,  0,  0,  0,
		0,  -2 * bt,  0,  0,
		0,        0,  2 * nf,    0, 
		(left + right) * lr, (top + bottom) * bt, (far + near) * nf, 1
	);
}

static mat4_t render_setup_3d_projection_mat(vec2i_t size) {
	// wipeout has a horizontal fov of 90deg, but we want the fov to be fixed 
	// for the vertical axis, so that widescreen displays just have a wider 
	// view. For the original 4/3 aspect ratio this equates to a vertical fov
	// of 73.75deg.
	float aspect = (float)size.x / (float)size.y;
	float fov = (73.75 / 180.0) * 3.14159265358 + g_camera_fov_offset;
	float f = 1.0 / tan(fov / 2);
	float nf = 1.0 / (NEAR_PLANE - FAR_PLANE);
	return mat4(
		f / aspect, 0, 0, 0,
		0, f, 0, 0, 
		0, 0, (FAR_PLANE + NEAR_PLANE) * nf, -1, 
		0, 0, 2 * FAR_PLANE * NEAR_PLANE * nf, 0
	);
}

// Screen-resolution ping-pong buffers for the post-process chain. Recreated
// whenever the screen size changes.
static void render_init_post_buffers(void) {
	if (!post_fbo[0]) {
		glGenTextures(2, post_texture);
		glGenFramebuffers(2, post_fbo);
	}
	for (int i = 0; i < 2; i++) {
		glBindTexture(GL_TEXTURE_2D, post_texture[i]);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, screen_size.x, screen_size.y, 0, GL_RGB, GL_UNSIGNED_BYTE, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glBindFramebuffer(GL_FRAMEBUFFER, post_fbo[i]);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, post_texture[i], 0);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void render_gl_set_screen_size(vec2i_t size) {
	screen_size = size;
	projection_mat_bb = render_setup_2d_projection_mat(screen_size);

	render_init_post_buffers();
	render_gl_set_resolution(render_res);
}


void render_gl_set_resolution(render_resolution_t res) {
	render_res = res;

	if (res == RENDER_RES_NATIVE) {
		backbuffer_size = screen_size;
	}
	else {
		float aspect = (float)screen_size.x / (float)screen_size.y;
		if (res == RENDER_RES_240P) {
			backbuffer_size = vec2i(240.0 * aspect, 240);
		}
		else if (res == RENDER_RES_480P) {
			backbuffer_size = vec2i(480.0 * aspect, 480);
		}
		else if (res == RENDER_RES_SSAA_1_5X) {
			backbuffer_size = vec2i(screen_size.x * 3 / 2, screen_size.y * 3 / 2);
		}
		else if (res == RENDER_RES_SSAA_2X) {
			backbuffer_size = vec2i(screen_size.x * 2, screen_size.y * 2);
		}
		else {
			die("Invalid resolution: %d", res);
		}
	}

	if (!backbuffer) {
		glGenTextures(1, &backbuffer_texture);
		glGenFramebuffers(1, &backbuffer);
		glGenRenderbuffers(1, &backbuffer_depth_buffer);
		#if RENDER_DEPTH_TEXTURE
			glGenTextures(1, &backbuffer_depth_texture);
		#endif
	}

	glBindTexture(GL_TEXTURE_2D, backbuffer_texture);
	// The scene buffer is point-sampled when it is being scaled UP (the 240p and
	// 480p retro modes want hard pixels) and filtered when it is being scaled
	// DOWN, which is what turns supersampling into antialiasing. At exactly 2x
	// a screen pixel centre lands on a texel corner, so GL_LINEAR resolves an
	// exact 2x2 box average.
	bool downsampling = (res == RENDER_RES_SSAA_1_5X || res == RENDER_RES_SSAA_2X);
	GLint scene_filter = downsampling ? GL_LINEAR : GL_NEAREST;

	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, backbuffer_size.x, backbuffer_size.y, 0, GL_RGB, GL_UNSIGNED_BYTE, 0);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, scene_filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, scene_filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	glBindFramebuffer(GL_FRAMEBUFFER, backbuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, backbuffer_texture, 0);

	#if RENDER_DEPTH_TEXTURE
		// Sampleable 32-bit float depth texture (desktop) for the depth tier.
		// Float depth gives finer precision than 24-bit fixed point, which
		// reduces SSAO depth-quantization banding.
		glBindTexture(GL_TEXTURE_2D, backbuffer_depth_texture);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, backbuffer_size.x, backbuffer_size.y, 0, GL_DEPTH_COMPONENT, GL_FLOAT, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, backbuffer_depth_texture, 0);

		GLenum fb_status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
		if (fb_status != GL_FRAMEBUFFER_COMPLETE) {
			printf("WARNING: backbuffer FBO incomplete (0x%x) - depth texture format may be unsupported\n", fb_status);
		}
	#else
		glBindRenderbuffer(GL_RENDERBUFFER, backbuffer_depth_buffer);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, backbuffer_depth_buffer);
		glRenderbufferStorage(GL_RENDERBUFFER, RENDER_DEPTH_BUFFER_INTERNAL_FORMAT, backbuffer_size.x, backbuffer_size.y);
	#endif

	// Second scene buffer (colour only) for scene-space post + HUD
	if (!backbuffer2) {
		glGenTextures(1, &backbuffer2_texture);
		glGenFramebuffers(1, &backbuffer2);
	}
	glBindTexture(GL_TEXTURE_2D, backbuffer2_texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, backbuffer_size.x, backbuffer_size.y, 0, GL_RGB, GL_UNSIGNED_BYTE, 0);
	// Either scene buffer can be the one the final blit reads, depending on how
	// many post stages ran, so both need the same filter.
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, scene_filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, scene_filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindFramebuffer(GL_FRAMEBUFFER, backbuffer2);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, backbuffer2_texture, 0);

	// Half-of-scene-resolution ping-pong buffers for the bloom blur
	bloom_size = vec2i(max(backbuffer_size.x / 2, 1), max(backbuffer_size.y / 2, 1));
	if (!bloom_fbo[0]) {
		glGenTextures(2, bloom_texture);
		glGenFramebuffers(2, bloom_fbo);
	}
	for (int i = 0; i < 2; i++) {
		glBindTexture(GL_TEXTURE_2D, bloom_texture[i]);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, bloom_size.x, bloom_size.y, 0, GL_RGB, GL_UNSIGNED_BYTE, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glBindFramebuffer(GL_FRAMEBUFFER, bloom_fbo[i]);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bloom_texture[i], 0);
	}

	// Backdrop for the fog pass. Tracks backbuffer_size so it stays 1:1 with the
	// scene under supersampling, and is point-sampled: the whole self-exclusion
	// trick is that mixing a sky pixel toward the sky at that same pixel is
	// exactly identity, and a filtered or half-res lookup would bleed across
	// silhouettes and trace a halo along every distant skyline.
	if (!sky_texture) {
		glGenTextures(1, &sky_texture);
	}
	glBindTexture(GL_TEXTURE_2D, sky_texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, backbuffer_size.x, backbuffer_size.y, 0, GL_RGB, GL_UNSIGNED_BYTE, 0);
	// Allocate the mip chain the low-passed sky read uses NOW, not on the first
	// race frame. Apple's GL driver draws from the process-wide libc rand() the
	// first time glGenerateMipmap allocates a texture's levels (measured
	// 2026-09-15: re-seeding and calling it moved the next rand() value on the
	// first call only). The game's RNG is that same rand(), so an allocation
	// mid-race silently offset every AI roll after it and a seeded harness run
	// with the blur on no longer matched one with it off. This runs before
	// game_init() seeds the generator, so the draw is harmless here.
	glGenerateMipmap(GL_TEXTURE_2D);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	sky_captured = false;

	// Half-of-scene-resolution buffer for the light-shaft gather
	shaft_size = vec2i(max(backbuffer_size.x / 2, 1), max(backbuffer_size.y / 2, 1));
	if (!shaft_fbo) {
		glGenTextures(1, &shaft_texture);
		glGenFramebuffers(1, &shaft_fbo);
	}
	glBindTexture(GL_TEXTURE_2D, shaft_texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, shaft_size.x, shaft_size.y, 0, GL_RGB, GL_UNSIGNED_BYTE, 0);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glBindFramebuffer(GL_FRAMEBUFFER, shaft_fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, shaft_texture, 0);

	#if RENDER_DEPTH_TEXTURE
		// Half-of-scene-resolution buffers for SSAO compute + blur
		ao_size = vec2i(max(backbuffer_size.x / 2, 1), max(backbuffer_size.y / 2, 1));
		if (!ao_fbo[0]) {
			glGenTextures(2, ao_texture);
			glGenFramebuffers(2, ao_fbo);
		}
		for (int i = 0; i < 2; i++) {
			glBindTexture(GL_TEXTURE_2D, ao_texture[i]);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, ao_size.x, ao_size.y, 0, GL_RGB, GL_UNSIGNED_BYTE, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			glBindFramebuffer(GL_FRAMEBUFFER, ao_fbo[i]);
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ao_texture[i], 0);
		}
	#endif

	projection_mat_2d = render_setup_2d_projection_mat(backbuffer_size);
	projection_mat_3d = render_setup_3d_projection_mat(backbuffer_size);


	// Use nearest texture min filter for 240p and 480p
	glBindTexture(GL_TEXTURE_2D, atlas_texture);
	if (res == RENDER_RES_NATIVE) {
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, RENDER_USE_MIPMAPS ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
	}
	else {
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	}

	// The bloom and AO buffers above each leave their own framebuffer bound.
	// Both this function and render_gl_set_screen_size() are reachable mid-frame
	// (the resolution menu row, and system_resize), so without this the rest of
	// the frame would be drawn into a half-resolution scratch buffer.
	glBindFramebuffer(GL_FRAMEBUFFER, backbuffer);
	glViewport(0, 0, backbuffer_size.x, backbuffer_size.y);
}

void render_gl_set_post_effect(render_post_effect_t post) {
	error_if(post < 0 || post >= NUM_RENDER_POST_EFFCTS, "Invalid post effect %d", post);
	current_post_effect = post;
	prg_post = prg_post_effects[post];
}

void render_gl_set_enhanced(bool enabled) {
	post_enhanced = enabled;
}

void render_gl_set_bloom(bool enabled) {
	post_bloom = enabled;
}

void render_gl_set_emissive(bool enabled) {
	emissive_enabled = enabled;
}

void render_gl_set_ship_lighting(bool enabled) {
	ship_lighting = enabled;
}

void render_gl_set_light_debug(int mode) {
	ship_light_debug = mode;
}

// See render.h. The control for the 2026-08-20 fadeout change.
static bool sky_fade_enabled = true;

// How many texels tall the sky reads when the haze and the distance fade mix
// toward it. The capture is mipmapped and sampled at the level that leaves
// about this many rows across the screen, whatever the resolution, so the
// sky's vertical gradient survives - sky above, horizon, ground below - and
// anything painted into it does not. 0 samples the capture pixel for pixel,
// which is what both effects did until 2026-09-15 and is the A/B control.
#define SKY_BLUR_ROWS_DEFAULT 12.0f
static float sky_blur_rows = SKY_BLUR_ROWS_DEFAULT;

void render_gl_set_sky_blur(float rows) {
	sky_blur_rows = rows;
}

static float sky_blur_lod(void) {
	if (sky_blur_rows <= 0.0f) {
		return 0.0f;
	}
	return max(0.0f, log2f((float)backbuffer_size.y / sky_blur_rows));
}

void render_gl_set_sky_fade(bool enabled) {
	sky_fade_enabled = enabled;
}

void render_gl_set_fog_gate(float open) {
	#if RENDER_DEPTH_TEXTURE
		fog_gate = clamp(open, 0.0f, 1.0f);
	#else
		(void)open;
	#endif
}

void render_gl_set_fog(bool enabled) {
	#if RENDER_DEPTH_TEXTURE
		fog_enabled = enabled;
	#else
		(void)enabled;
	#endif
}

void render_gl_set_speed_fx(bool enabled) {
	speed_fx = enabled;
}

void render_gl_set_speed_override(float amount) {
	speed_override = amount;
}

void render_gl_set_light_shafts(bool enabled) {
	light_shafts_enabled = enabled;
}

void render_gl_set_light_shaft_source(vec2_t screen_uv, float amount) {
	shaft_light_uv = screen_uv;
	shaft_amount = amount;
}

void render_gl_set_shaft_override(float amount) {
	shaft_override = amount;
}


void render_gl_set_ssao(bool enabled) {
	#if RENDER_DEPTH_TEXTURE
		post_ssao = enabled;
	#else
		(void)enabled;
	#endif
}

void render_gl_set_ssao_debug(bool enabled) {
	#if RENDER_DEPTH_TEXTURE
		post_ssao_debug = enabled;
	#else
		(void)enabled;
	#endif
}

// Reads the finished frame back out of the default framebuffer. Must be called
// after render_gl_frame_end() and before the buffer swap. GL hands back rows
// bottom-up, so they are flipped on the way into the PNG.
void render_gl_screenshot(const char *path) {
	int width = screen_size.x;
	int height = screen_size.y;
	if (width <= 0 || height <= 0) {
		return;
	}

	rgba_t *pixels = malloc(sizeof(rgba_t) * width * height);
	rgba_t *flipped = malloc(sizeof(rgba_t) * width * height);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	for (int y = 0; y < height; y++) {
		memcpy(flipped + y * width, pixels + (height - 1 - y) * width, sizeof(rgba_t) * width);
	}
	stbi_write_png(path, width, height, 4, flipped, 0);
	free(flipped);
	free(pixels);
}

vec2i_t render_gl_size(void) {
	return backbuffer_size;
}

void render_gl_frame_prepare(void) {
	gl_seam_crossed = false;
	current_scene_fbo = backbuffer;
	current_scene_texture = backbuffer_texture;
	sky_captured = false;
	if (emissive_dropped) {
		printf("render: emissive buffer full, %u triangles dropped last frame\n", emissive_dropped);
		emissive_dropped = 0;
	}
	emissive_len = 0;

	use_program(prg_game);
	glBindFramebuffer(GL_FRAMEBUFFER, backbuffer);
	glViewport(0, 0, backbuffer_size.x, backbuffer_size.y);

	glBindTexture(GL_TEXTURE_2D, atlas_texture);
	glUniform2f(prg_game->uniform.screen, 0, 0);
	glUniform1f(prg_game->uniform.lighting, ship_lighting ? 1.0 : 0.0);
	glUniform1f(prg_game->uniform.light_debug, (float)ship_light_debug);
	// No backdrop captured yet this frame, so the fade falls back to alpha
	// until render_gl_capture_sky() runs. gl_FragCoord is in the scene buffer.
	glUniform1f(prg_game->uniform.sky_fade, 0.0);
	glUniform2f(prg_game->uniform.screen_size, backbuffer_size.x, backbuffer_size.y);
	glEnable(GL_DEPTH_TEST);
	glDepthMask(true);
	glDisable(GL_POLYGON_OFFSET_FILL);
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glEnable(GL_DEPTH_TEST); 

	running_stats.num_tris = 0;
	running_stats.num_draw_calls = 0;
}

// Push the two-triangle fullscreen quad (in screen-space coordinates) and
// flush. With projection_mat_bb this fills clip space, so it covers any
// viewport regardless of the target buffer's resolution.
static void render_post_draw_quad(void) {
	rgba_t white = rgba(128,128,128,255);
	tris_buffer[tris_len++] = (tris_t){
		.vertices = {
			{.pos = {0, screen_size.y, 0}, .uv = {0, 0}, .color = white},
			{.pos = {screen_size.x, 0, 0}, .uv = {1, 1}, .color = white},
			{.pos = {0, 0, 0}, .uv = {0, 1}, .color = white},
		}
	};
	tris_buffer[tris_len++] = (tris_t){
		.vertices = {
			{.pos = {screen_size.x, screen_size.y, 0}, .uv = {1, 0}, .color = white},
			{.pos = {screen_size.x, 0, 0}, .uv = {1, 1}, .color = white},
			{.pos = {0, screen_size.y, 0}, .uv = {0, 0}, .color = white},
		}
	};
	render_flush();
}

// Run a single full-screen post pass: sample src_texture, draw the screen quad
// into dst_fbo (0 = the default framebuffer / screen).
static void render_post_pass(prg_post_t *prg, GLuint src_texture, GLuint dst_fbo) {
	use_program(prg);

	glBindFramebuffer(GL_FRAMEBUFFER, dst_fbo);
	glViewport(0, 0, screen_size.x, screen_size.y);
	glBindTexture(GL_TEXTURE_2D, src_texture);
	glUniformMatrix4fv(prg->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform1f(prg->uniform.time, system_cycle_time());
	glUniform2f(prg->uniform.screen_size, screen_size.x, screen_size.y);

	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	render_post_draw_quad();
}

// Bloom stage: bright-pass threshold, separable Gaussian blur (half res), then
// additive composite of src + blur into dst_fbo. Behaves like a single chain
// stage (one src in, one dst out); the blur scratch buffers are private.
static void render_bloom(GLuint src_texture, GLuint dst_fbo, vec2i_t dst_size) {
	// 1. Bright-pass threshold: src (full res) -> bloom_texture[0] (half res)
	use_program(prg_bloom_threshold);
	glBindFramebuffer(GL_FRAMEBUFFER, bloom_fbo[0]);
	glViewport(0, 0, bloom_size.x, bloom_size.y);
	glBindTexture(GL_TEXTURE_2D, src_texture);
	glUniformMatrix4fv(prg_bloom_threshold->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform2f(prg_bloom_threshold->uniform.screen_size, bloom_size.x, bloom_size.y);
	render_post_draw_quad();

	// 1b. Emissive geometry over the bright-pass, depth-tested in the shader
	// against the scene's depth texture (the bloom buffer has none). Both
	// sides drawn - the depth test settles what is hidden - and written
	// opaque, so an emissive pixel simply is its own colour in the source.
	#if RENDER_DEPTH_TEXTURE
	if (emissive_len > 0) {
		use_program(prg_emissive);
		glUniformMatrix4fv(prg_emissive->uniform.view, 1, false, view_mat.m);
		glUniformMatrix4fv(prg_emissive->uniform.projection, 1, false, projection_mat_3d.m);
		glUniform2f(prg_emissive->uniform.screen_size, bloom_size.x, bloom_size.y);
		glUniform1f(prg_emissive->uniform.z_near, NEAR_PLANE);
		glUniform1f(prg_emissive->uniform.z_far, FAR_PLANE);
		glUniform1f(prg_emissive->uniform.strength, EMISSIVE_STRENGTH);
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, backbuffer_depth_texture);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, atlas_texture);
		GLboolean culling = glIsEnabled(GL_CULL_FACE);
		glDisable(GL_CULL_FACE);
		glBindBuffer(GL_ARRAY_BUFFER, vbo);
		glBufferData(GL_ARRAY_BUFFER, sizeof(tris_t) * emissive_len, emissive_buffer, GL_DYNAMIC_DRAW);
		glDrawArrays(GL_TRIANGLES, 0, emissive_len * 3);
		running_stats.num_tris += emissive_len;
		running_stats.num_draw_calls++;
		if (culling) {
			glEnable(GL_CULL_FACE);
		}
		emissive_len = 0;
	}
	#endif

	// 2. Separable Gaussian blur, ping-ponging bloom_texture[0] <-> [1]
	use_program(prg_bloom_blur);
	glUniformMatrix4fv(prg_bloom_blur->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform2f(prg_bloom_blur->uniform.screen_size, bloom_size.x, bloom_size.y);
	int src_i = 0;
	for (int i = 0; i < BLOOM_BLUR_ITERATIONS * 2; i++) {
		int dst_i = src_i ^ 1;
		glBindFramebuffer(GL_FRAMEBUFFER, bloom_fbo[dst_i]);
		glViewport(0, 0, bloom_size.x, bloom_size.y);
		glBindTexture(GL_TEXTURE_2D, bloom_texture[src_i]);
		glUniform2f(bloom_blur_u_direction, (i % 2 == 0) ? 1.0 : 0.0, (i % 2 == 0) ? 0.0 : 1.0);
		render_post_draw_quad();
		src_i = dst_i;
	}
	// Blurred result is now in bloom_texture[src_i]

	// 3. Composite: dst = src + blur (src on unit 0, blur on unit 1)
	use_program(prg_bloom_composite);
	glBindFramebuffer(GL_FRAMEBUFFER, dst_fbo);
	glViewport(0, 0, dst_size.x, dst_size.y);
	glUniformMatrix4fv(prg_bloom_composite->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform2f(prg_bloom_composite->uniform.screen_size, dst_size.x, dst_size.y);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, bloom_texture[src_i]);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, src_texture);
	render_post_draw_quad();
}

#if RENDER_DEPTH_TEXTURE
// SSAO stage: compute occlusion from depth (half res), blur it, then multiply
// it into the scene colour. Behaves like a single scene-space stage (one
// colour in, one colour out). depth_tex is the scene's depth attachment.
static void render_ssao(GLuint src_color, GLuint depth_tex, GLuint dst_fbo, vec2i_t dst_size) {
	// 1. Occlusion -> ao_texture[0]
	use_program(prg_ssao);
	glBindFramebuffer(GL_FRAMEBUFFER, ao_fbo[0]);
	glViewport(0, 0, ao_size.x, ao_size.y);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, ssao_noise_texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, depth_tex);
	glUniformMatrix4fv(prg_ssao->uniform.projection, 1, false, projection_mat_bb.m);
	glUniformMatrix4fv(ssao_u_scene_projection, 1, false, projection_mat_3d.m);
	glUniform1f(ssao_u_near, NEAR_PLANE);
	glUniform1f(ssao_u_far, FAR_PLANE);
	glUniform2f(ssao_u_proj_scale, projection_mat_3d.m[0], projection_mat_3d.m[5]);
	glUniform2f(ssao_u_noise_scale, ao_size.x / 4.0, ao_size.y / 4.0);
	glUniform2f(prg_ssao->uniform.screen_size, ao_size.x, ao_size.y);
	glUniform1f(ssao_u_radius, SSAO_RADIUS);
	glUniform1f(ssao_u_max_screen, SSAO_MAX_SCREEN);
	glUniform1f(ssao_u_bias, SSAO_BIAS);
	glUniform1f(ssao_u_intensity, SSAO_INTENSITY);
	render_post_draw_quad();

	// 2. Separable bilateral blur, horizontal then vertical, ping-ponging
	//    ao_texture[0] -> [1] -> [0].
	use_program(prg_ssao_blur);
	glUniformMatrix4fv(prg_ssao_blur->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform2f(prg_ssao_blur->uniform.screen_size, ao_size.x, ao_size.y);
	glUniform1f(ssao_blur_u_near, NEAR_PLANE);
	glUniform1f(ssao_blur_u_far, FAR_PLANE);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, depth_tex);
	for (int i = 0; i < SSAO_BLUR_PASSES; i++) {
		glBindFramebuffer(GL_FRAMEBUFFER, ao_fbo[i ^ 1]);
		glViewport(0, 0, ao_size.x, ao_size.y);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, ao_texture[i]);
		glUniform2f(ssao_blur_u_direction, (i == 0) ? 1.0 : 0.0, (i == 0) ? 0.0 : 1.0);
		render_post_draw_quad();
	}

	// 3. Apply: scene colour * AO -> dst (scene colour on unit 0, AO on unit 1)
	use_program(prg_ssao_apply);
	glBindFramebuffer(GL_FRAMEBUFFER, dst_fbo);
	glViewport(0, 0, dst_size.x, dst_size.y);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, ao_texture[0]);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, src_color);
	glUniformMatrix4fv(prg_ssao_apply->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform1f(ssao_apply_u_debug, post_ssao_debug ? 1.0 : 0.0);
	render_post_draw_quad();
}

#endif

// How far past its normal speed the ship is, 0..1. The boost FOV spring already
// carries exactly this and is already read here for the projection, so there is
// no second signal to keep in step.
static float speed_fx_amount(void) {
	if (!speed_fx) {
		return 0.0;
	}
	float a = (speed_override >= 0.0) ? speed_override : (g_camera_fov_offset / BOOST_FOV_MAX);
	return (a < 0.0) ? 0.0 : ((a > 1.0) ? 1.0 : a);
}

// Snapshot the colour buffer while the sky is the only thing in it. Called from
// the scene between the sky draw and everything else.
// Snapshot the backdrop, after the sky is drawn and before anything occludes
// it. Two consumers now: the distance haze (which mixes each pixel toward the
// sky that was actually behind it) and the far fadeout in the game shader,
// which dissolves distant geometry into it instead of into transparency. The
// second is always on, so this is no longer gated on ATMOSPHERE.
void render_gl_capture_sky(void) {
	#if RENDER_DEPTH_TEXTURE
		// Nobody wants it: no haze, and the fadeout put back on alpha.
		if (!fog_enabled && !sky_fade_enabled) {
			return;
		}

		render_flush();   // the sky may still be sitting in tris_buffer

		glBindTexture(GL_TEXTURE_2D, sky_texture);
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, backbuffer_size.x, backbuffer_size.y);

		// Build the mip chain the low-passed read needs (sky_blur_lod). With the
		// blur off, go back to exactly the old sampling: nearest, level 0.
		if (sky_blur_rows > 0.0f) {
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glGenerateMipmap(GL_TEXTURE_2D);
		}
		else {
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		}

		// Park it on unit 1 for the game shader's fade, and put the atlas back
		// on unit 0 - the game shader draws from the atlas, and leaving the sky
		// bound there would texture the entire rest of the frame from it.
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, sky_texture);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, atlas_texture);

		sky_captured = true;
		use_program(prg_game);
		glUniform1f(prg_game->uniform.sky_fade, sky_fade_enabled ? 1.0 : 0.0);
		glUniform1f(prg_game->uniform.sky_lod, sky_blur_lod());
	#endif
}

#if RENDER_DEPTH_TEXTURE
// Mix the scene toward the captured backdrop by distance.
static void render_fog(GLuint src_color, GLuint depth_tex, GLuint dst_fbo, vec2i_t dst_size) {
	use_program(prg_fog);
	glBindFramebuffer(GL_FRAMEBUFFER, dst_fbo);
	glViewport(0, 0, dst_size.x, dst_size.y);

	glActiveTexture(GL_TEXTURE2);
	glBindTexture(GL_TEXTURE_2D, depth_tex);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, sky_texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, src_color);

	glUniformMatrix4fv(prg_fog->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform1f(fog_u_near, NEAR_PLANE);
	glUniform1f(fog_u_far, FAR_PLANE);
	// Read live: the boost FOV changes the projection, so a cached value would
	// make the haze breathe during a boost.
	glUniform2f(fog_u_proj_scale, projection_mat_3d.m[0], projection_mat_3d.m[5]);
	glUniform2f(fog_u_range, RENDER_FOG_NEAR, RENDER_FOG_FAR);
	glUniform1f(fog_u_strength, RENDER_FOG_MAX * fog_gate);
	glUniform1f(fog_u_sky_lod, sky_blur_lod());
	render_post_draw_quad();
}
#endif

// How strongly the shafts should show this frame. Zero unless the toggle is on
// and race.c has told us the player is inside a tunnel with its mouth in view.
static float shaft_fx_amount(void) {
	if (shaft_override >= 0.0) {
		return shaft_override;
	}
	return light_shafts_enabled ? shaft_amount : 0.0;
}

// Gather the bright pixels along rays from the tunnel mouth at half resolution,
// then add them over the scene.
static void render_light_shafts(GLuint src_color, GLuint dst_fbo, vec2i_t dst_size) {
	use_program(prg_shaft);
	glBindFramebuffer(GL_FRAMEBUFFER, shaft_fbo);
	glViewport(0, 0, shaft_size.x, shaft_size.y);
	glBindTexture(GL_TEXTURE_2D, src_color);
	glUniformMatrix4fv(prg_shaft->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform2f(prg_shaft->uniform.screen_size, shaft_size.x, shaft_size.y);
	glUniform2f(shaft_u_light, shaft_light_uv.x, shaft_light_uv.y);
	glUniform1f(shaft_u_density, 0.85);
	render_post_draw_quad();

	use_program(prg_shaft_add);
	glBindFramebuffer(GL_FRAMEBUFFER, dst_fbo);
	glViewport(0, 0, dst_size.x, dst_size.y);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, shaft_texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, src_color);
	glUniformMatrix4fv(prg_shaft_add->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform1f(shaft_add_u_amount, shaft_fx_amount());
	// Slightly warm, so the shafts read as light rather than as a grey wash.
	glUniform3f(shaft_add_u_tint, 1.0, 0.95, 0.85);
	render_post_draw_quad();
}

static void render_post_pass_speed(GLuint src_texture, GLuint dst_fbo, vec2i_t dst_size) {
	use_program(prg_speed);
	glBindFramebuffer(GL_FRAMEBUFFER, dst_fbo);
	glViewport(0, 0, dst_size.x, dst_size.y);
	glBindTexture(GL_TEXTURE_2D, src_texture);
	glUniformMatrix4fv(prg_speed->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform2f(prg_speed->uniform.screen_size, dst_size.x, dst_size.y);
	glUniform1f(speed_u_amount, speed_fx_amount());
	render_post_draw_quad();
}

// Scene-space post: run effects that should affect the 3D scene only, not the
// HUD. Called by a scene after its 3D pass and before it draws the HUD. Effects
// ping-pong between the two scene buffers; the final result becomes the current
// scene buffer so the HUD draws on top of it. A no-op (and zero cost) when no
// scene-space effect is enabled.
static void render_gl_live_screens(void);

static void render_gl_scene_chain(void) {
	bool ssao_on = false;
	bool fog_on = false;
	#if RENDER_DEPTH_TEXTURE
		ssao_on = post_ssao;
		fog_on = fog_enabled && sky_captured && fog_gate > 0.01;
	#endif

	if (!ssao_on && !fog_on && !post_bloom && speed_fx_amount() <= 0.01 && shaft_fx_amount() <= 0.005) {
		return;
	}

	render_flush();
	glDisable(GL_DEPTH_TEST);

	// Every post shader writes an opaque alpha, so blending is at best a no-op
	// here and at worst frame-to-frame feedback: the stages below do not clear
	// their destination, so a RENDER_BLEND_LIGHTER left live at the seam would
	// accumulate last frame's bloom into this one. Do not rely on the draw
	// order happening to leave RENDER_BLEND_NORMAL set.
	glDisable(GL_BLEND);

	// Two stages now sample the depth texture while the ping-pong can hand them
	// the framebuffer that owns it. Depth writes are off by depth-test being
	// off in principle, but the spec has been ambiguous about that across
	// revisions and the quad is pushed at z = 0, so mask it explicitly.
	glDepthMask(false);

	// Ping-pong the two scene buffers across the enabled stages.
	GLuint cur_fbo = current_scene_fbo, cur_tex = current_scene_texture;
	GLuint oth_fbo = backbuffer2,       oth_tex = backbuffer2_texture;

	#if RENDER_DEPTH_TEXTURE
		if (post_ssao) {
			render_ssao(cur_tex, backbuffer_depth_texture, oth_fbo, backbuffer_size);
			GLuint tf = cur_fbo, tt = cur_tex;
			cur_fbo = oth_fbo; cur_tex = oth_tex; oth_fbo = tf; oth_tex = tt;
		}
	#endif

	#if RENDER_DEPTH_TEXTURE
		// Fog after AO, before everything else. Occlusion is a property of the
		// surface; the atmosphere is the medium in front of it, so shade then
		// haze. Shafts scatter in that same air and belong on top of it, and
		// bloom is a lens effect downstream of both - fogged first, a distant
		// billboard blooms at its hazed intensity instead of throwing a
		// full-strength halo around a washed-out source.
		if (fog_on) {
			render_fog(cur_tex, backbuffer_depth_texture, oth_fbo, backbuffer_size);
			GLuint tf = cur_fbo, tt = cur_tex;
			cur_fbo = oth_fbo; cur_tex = oth_tex; oth_fbo = tf; oth_tex = tt;
		}
	#endif

	// Shafts before bloom, so the rays themselves bloom and the mouth glows.
	if (shaft_fx_amount() > 0.005) {
		render_light_shafts(cur_tex, oth_fbo, backbuffer_size);
		GLuint tf = cur_fbo, tt = cur_tex;
		cur_fbo = oth_fbo; cur_tex = oth_tex; oth_fbo = tf; oth_tex = tt;
	}

	if (post_bloom) {
		render_bloom(cur_tex, oth_fbo, backbuffer_size);
		GLuint tf = cur_fbo, tt = cur_tex;
		cur_fbo = oth_fbo; cur_tex = oth_tex; oth_fbo = tf; oth_tex = tt;
	}

	// Speed last, so the smear drags the finished image - bloom included, which
	// is what makes a boost streak. Skipped entirely below the threshold rather
	// than run with amount 0: at racing pace this is most of the time, and the
	// pass is 24 texture fetches that would otherwise buy nothing.
	if (speed_fx_amount() > 0.01) {
		render_post_pass_speed(cur_tex, oth_fbo, backbuffer_size);
		GLuint tf = cur_fbo, tt = cur_tex;
		cur_fbo = oth_fbo; cur_tex = oth_tex; oth_fbo = tf; oth_tex = tt;
	}

	current_scene_fbo = cur_fbo;
	current_scene_texture = cur_tex;

	// Restore the game-shader drawing state so the scene can carry on drawing
	// the HUD into the (now post-processed) scene buffer.
	glDepthMask(true);
	glEnable(GL_BLEND);
	use_program(prg_game);
	glBindFramebuffer(GL_FRAMEBUFFER, current_scene_fbo);
	glViewport(0, 0, backbuffer_size.x, backbuffer_size.y);
	// The stages above left their own textures on unit 1; the HUD is drawn
	// through the game shader next, which expects the sky there.
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, sky_texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, atlas_texture);
}

void render_gl_scene_post(void) {
	gl_seam_crossed = true;
	render_gl_scene_chain();
	if (live_screens_len == 0) {
		return;
	}
	// 2097's live screens take the race before the HUD goes on, then the
	// drawing state goes back as it was for the HUD.
	render_flush();
	GLboolean depth_on = glIsEnabled(GL_DEPTH_TEST), blend_on = glIsEnabled(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	render_gl_live_screens();
	if (depth_on) { glEnable(GL_DEPTH_TEST); }
	if (blend_on) { glEnable(GL_BLEND); }
	use_program(prg_game);
	glBindFramebuffer(GL_FRAMEBUFFER, current_scene_fbo);
	glViewport(0, 0, backbuffer_size.x, backbuffer_size.y);
}

enum { STAGE_GRADE, STAGE_CRT };

// 2097's live screens (render_set_live_screens): the race before the HUD goes
// on, stretched into each screen texture's place in the atlas through an FBO
// on the atlas, the border filled from the frame's edge by the clamped
// texture, and the mips made again.
static void render_gl_live_screens(void) {
	if (live_screens_len == 0 || !gl_seam_crossed) {
		return;
	}
	if (!live_screens_fbo) {
		glGenFramebuffers(1, &live_screens_fbo);
		glBindFramebuffer(GL_FRAMEBUFFER, live_screens_fbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, atlas_texture, 0);
	}
	prg_post_t *prg = prg_post_effects[RENDER_POST_NONE];
	use_program(prg);
	glBindFramebuffer(GL_FRAMEBUFFER, live_screens_fbo);
	glBindTexture(GL_TEXTURE_2D, current_scene_texture);
	glUniformMatrix4fv(prg->uniform.projection, 1, false, projection_mat_bb.m);
	glUniform2f(prg->uniform.screen_size, screen_size.x, screen_size.y);
	rgba_t white = rgba(128, 128, 128, 255);
	for (int i = 0; i < live_screens_len; i++) {
		if (live_screens[i] < 0 || live_screens[i] >= (int)textures_len) {
			continue;
		}
		render_texture_t *t = &textures[live_screens[i]];
		glViewport(t->offset.x - ATLAS_BORDER, t->offset.y - ATLAS_BORDER, t->size.x + 2 * ATLAS_BORDER, t->size.y + 2 * ATLAS_BORDER);
		float bx = (float)ATLAS_BORDER / (float)t->size.x, by = (float)ATLAS_BORDER / (float)t->size.y;
		// The atlas holds its images top row first and the scene buffer
		// bottom row first, so v runs the other way to the screen quad's.
		float u0 = -bx, u1 = 1.0f + bx, vt = 1.0f + by, vb = -by;
		tris_buffer[tris_len++] = (tris_t){ .vertices = {
			{.pos = {0, screen_size.y, 0}, .uv = {u0, vt}, .color = white},
			{.pos = {screen_size.x, 0, 0}, .uv = {u1, vb}, .color = white},
			{.pos = {0, 0, 0}, .uv = {u0, vb}, .color = white},
		}};
		tris_buffer[tris_len++] = (tris_t){ .vertices = {
			{.pos = {screen_size.x, screen_size.y, 0}, .uv = {u1, vt}, .color = white},
			{.pos = {screen_size.x, 0, 0}, .uv = {u1, vb}, .color = white},
			{.pos = {0, screen_size.y, 0}, .uv = {u0, vt}, .color = white},
		}};
		render_flush();
	}
	glBindTexture(GL_TEXTURE_2D, atlas_texture);
	glGenerateMipmap(GL_TEXTURE_2D);
}

void render_gl_frame_end(void) {
	render_flush();

	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);

	// Display-space chain over the final scene+HUD buffer: enhanced grade
	// first, then the selectable display effect (CRT) last so it simulates the
	// final display. With both off this reduces to the original single copy.
	int stages[2];
	int n = 0;
	if (post_enhanced) {
		stages[n++] = STAGE_GRADE;
	}
	if (current_post_effect != RENDER_POST_NONE) {
		stages[n++] = STAGE_CRT;
	}

	if (n == 0) {
		// No effects: straight copy of the scene buffer to the screen.
		render_post_pass(prg_post_effects[RENDER_POST_NONE], current_scene_texture, 0);
	}
	else {
		GLuint src = current_scene_texture;
		for (int i = 0; i < n; i++) {
			GLuint dst = (i == n - 1) ? 0 : post_fbo[i % 2];
			switch (stages[i]) {
				case STAGE_GRADE:
					render_post_pass(prg_post_effects[RENDER_POST_COLOR_GRADE], src, dst);
					break;
				case STAGE_CRT:
					render_post_pass(prg_post_effects[current_post_effect], src, dst);
					break;
			}
			src = post_texture[i % 2];
		}
	}

	// Blending is left on for the next frame's game geometry, which is what
	// render_gl_init() established.
	glEnable(GL_BLEND);

	// Only here do we have the complete stats
	memcpy(&end_stats, &running_stats, sizeof(render_stats_t));
}

const render_stats_t* render_gl_frame_get_stats(void) {
	return &end_stats;
}

void render_flush(void) {
	if (tris_len == 0) {
		return;
	}

	if (texture_mipmap_is_dirty) {
		glGenerateMipmap(GL_TEXTURE_2D);
		texture_mipmap_is_dirty = false;
	}

	running_stats.num_tris += tris_len;
	running_stats.num_draw_calls++;

	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(tris_t) * tris_len, tris_buffer, GL_DYNAMIC_DRAW);
	glDrawArrays(GL_TRIANGLES, 0, tris_len * 3);
	tris_len = 0;
}


void render_gl_set_view(vec3_t pos, vec3_t angles) {
	projection_mat_3d = render_setup_3d_projection_mat(backbuffer_size);
	render_flush();
	render_gl_set_depth_write(true);
	render_gl_set_depth_test(true);

	view_mat = mat4_identity();
	mat4_set_translation(&view_mat, vec3(0, 0, 0));
	mat4_set_roll_pitch_yaw(&view_mat, vec3(angles.x, -angles.y + M_PI, angles.z + M_PI));
	mat4_translate(&view_mat, vec3_inv(pos));
	mat4_set_yaw_pitch_roll(&sprite_mat, vec3(-angles.x, angles.y - M_PI, 0));

	render_gl_set_model_mat(&mat4_identity());

	render_flush();
	glUniformMatrix4fv(prg_game->uniform.view, 1, false, view_mat.m);
	glUniformMatrix4fv(prg_game->uniform.projection, 1, false, projection_mat_3d.m);
	glUniform3f(prg_game->uniform.camera_pos, pos.x, pos.y, pos.z);
	glUniform2f(prg_game->uniform.fade, RENDER_FADEOUT_NEAR, RENDER_FADEOUT_FAR);
}

void render_gl_set_view_2d(void) {
	render_flush();
	render_gl_set_depth_test(false);
	render_gl_set_depth_write(false);

	render_gl_set_model_mat(&mat4_identity());
	glUniform3f(prg_game->uniform.camera_pos, 0, 0, 0);
	glUniformMatrix4fv(prg_game->uniform.view, 1, false, mat4_identity().m);
	glUniformMatrix4fv(prg_game->uniform.projection, 1, false, projection_mat_2d.m);
}

void render_gl_set_model_mat(mat4_t *m) {
	render_flush();
	current_model_mat = *m;
	glUniformMatrix4fv(prg_game->uniform.model, 1, false, m->m);
}

void render_gl_set_depth_write(bool enabled) {
	render_flush();
	glDepthMask(enabled);
}

void render_gl_set_depth_test(bool enabled) {
	render_flush();
	if (enabled) {
		glEnable(GL_DEPTH_TEST);
	}
	else {
		glDisable(GL_DEPTH_TEST); 
	}
}

void render_gl_set_depth_offset(float offset) {
	render_flush();
	if (offset == 0) {
		glDisable(GL_POLYGON_OFFSET_FILL);
		return;	
	}

	glEnable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(offset, 1.0);
}

void render_gl_set_screen_position(vec2_t pos) {
	render_flush();
	glUniform2f(prg_game->uniform.screen, pos.x, -pos.y);
}

void render_gl_set_blend_mode(render_blend_mode_t new_mode) {
	if (new_mode == blend_mode) {
		return;
	}
	render_flush();

	blend_mode = new_mode;
	if (blend_mode == RENDER_BLEND_NORMAL) {
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
	else if (blend_mode == RENDER_BLEND_LIGHTER) {
		glBlendFunc(GL_SRC_ALPHA, GL_ONE);
	}
}

void render_gl_set_cull_backface(bool enabled) {
	render_flush();
	if (enabled) {
		glEnable(GL_CULL_FACE);
	}
	else {
		glDisable(GL_CULL_FACE);
	}
}




vec3_t render_gl_transform(vec3_t pos) {
	return vec4_perspective_divide(vec3_transform_perspective(vec3_transform(pos, &view_mat), &projection_mat_3d));
}

void render_gl_push_tris(tris_t tris, uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	
	if (tris_len >= RENDER_TRIS_BUFFER_CAPACITY) {
		render_flush();
	}

	render_texture_t *t = &textures[texture_index];

	for (int i = 0; i < 3; i++) {
		tris.vertices[i].uv.x += t->offset.x;
		tris.vertices[i].uv.y += t->offset.y;
	}
	tris_buffer[tris_len++] = tris;
}

void render_gl_push_emissive(tris_t tris, uint16_t texture_index) {
	// Nothing is kept unless the stage that consumes it will run: EMISSIVE and
	// BLOOM both on. Off, this is two tests and a return.
	if (!emissive_enabled || !post_bloom) {
		return;
	}
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	if (emissive_len >= EMISSIVE_TRIS_MAX) {
		emissive_dropped++;
		return;
	}
	render_texture_t *t = &textures[texture_index];
	for (int i = 0; i < 3; i++) {
		tris.vertices[i].pos = vec3_transform(tris.vertices[i].pos, &current_model_mat);
		tris.vertices[i].uv.x += t->offset.x;
		tris.vertices[i].uv.y += t->offset.y;
	}
	emissive_buffer[emissive_len++] = tris;
}

void render_gl_push_sprite(vec3_t pos, vec2i_t size, rgba_t color, uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);

	vec3_t p1 = vec3_add(pos, vec3_transform(vec3(-size.x * 0.5, -size.y * 0.5, 0), &sprite_mat));
	vec3_t p2 = vec3_add(pos, vec3_transform(vec3( size.x * 0.5, -size.y * 0.5, 0), &sprite_mat));
	vec3_t p3 = vec3_add(pos, vec3_transform(vec3(-size.x * 0.5,  size.y * 0.5, 0), &sprite_mat));
	vec3_t p4 = vec3_add(pos, vec3_transform(vec3( size.x * 0.5,  size.y * 0.5, 0), &sprite_mat));

	render_texture_t *t = &textures[texture_index];
	render_gl_push_tris((tris_t){
		.vertices = {
			{
				.pos = p1,
				.uv = {0, 0},
				.color = color
			},
			{
				.pos = p2,
				.uv = {0 + t->size.x ,0},
				.color = color
			},
			{
				.pos = p3,
				.uv = {0, 0 + t->size.y},
				.color = color
			},
		}
	}, texture_index);
	render_gl_push_tris((tris_t){
		.vertices = {
			{
				.pos = p3,
				.uv = {0, 0 + t->size.y},
				.color = color
			},
			{
				.pos = p2,
				.uv = {0 + t->size.x, 0},
				.color = color
			},
			{
				.pos = p4,
				.uv = {0 + t->size.x, 0 + t->size.y},
				.color = color
			},
		}
	}, texture_index);
}

void render_gl_push_2d(vec2i_t pos, vec2i_t size, rgba_t color, uint16_t texture_index) {
	render_gl_push_2d_tile(pos, vec2i(0, 0), render_gl_texture_size(texture_index), size, color, texture_index);
}

void render_gl_push_2d_tile(vec2i_t pos, vec2i_t uv_offset, vec2i_t uv_size, vec2i_t size, rgba_t color, uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	render_gl_push_tris((tris_t){
		.vertices = {
			{
				.pos = {pos.x, pos.y + size.y, 0},
				.uv = {uv_offset.x , uv_offset.y + uv_size.y},
				.color = color
			},
			{
				.pos = {pos.x + size.x, pos.y, 0},
				.uv = {uv_offset.x +  uv_size.x, uv_offset.y},
				.color = color
			},
			{
				.pos = {pos.x, pos.y, 0},
				.uv = {uv_offset.x , uv_offset.y},
				.color = color
			},
		}
	}, texture_index);

	render_gl_push_tris((tris_t){
		.vertices = {
			{
				.pos = {pos.x + size.x, pos.y + size.y, 0},
				.uv = {uv_offset.x + uv_size.x, uv_offset.y + uv_size.y},
				.color = color
			},
			{
				.pos = {pos.x + size.x, pos.y, 0},
				.uv = {uv_offset.x + uv_size.x, uv_offset.y},
				.color = color
			},
			{
				.pos = {pos.x, pos.y + size.y, 0},
				.uv = {uv_offset.x , uv_offset.y + uv_size.y},
				.color = color
			},
		}
	}, texture_index);
}


uint16_t render_gl_texture_create(uint32_t tw, uint32_t th, rgba_t *pixels) {
	error_if(textures_len >= TEXTURES_MAX, "TEXTURES_MAX reached");

	uint32_t bw = tw + ATLAS_BORDER * 2;
	uint32_t bh = th + ATLAS_BORDER * 2;

	// Find a position in the atlas for this texture (with added border)
	uint32_t grid_width = (bw + ATLAS_GRID - 1) / ATLAS_GRID;
	uint32_t grid_height = (bh + ATLAS_GRID - 1) / ATLAS_GRID;
	uint32_t grid_x = 0;
	uint32_t grid_y = ATLAS_ROWS - grid_height + 1;

	for (uint32_t cx = 0; cx < ATLAS_SIZE - grid_width; cx++) {
		if (atlas_map[cx] >= grid_y) {
			continue;
		}

		uint32_t cy = atlas_map[cx];
		bool is_best = true;

		for (uint32_t bx = cx; bx < cx + grid_width; bx++) {
			if (atlas_map[bx] >= grid_y) {
				is_best = false;
				cx = bx;
				break;
			}
			if (atlas_map[bx] > cy) {
				cy = atlas_map[bx];
			}
		}
		if (is_best) {
			grid_y = cy;
			grid_x = cx;
		}
	}

	error_if(grid_y + grid_height > ATLAS_ROWS, "Render atlas ran out of space");

	for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
		atlas_map[cx] = grid_y + grid_height;
	}

	// Add the border pixels for this texture
	rgba_t *pb = mem_temp_alloc(sizeof(rgba_t) * bw * bh);

	if (tw && th) {
		// Top border
		for (int32_t y = 0; y < ATLAS_BORDER; y++) {
			memcpy(pb + bw * y + ATLAS_BORDER, pixels, tw * sizeof(rgba_t));
		}

		// Bottom border
		for (int32_t y = 0; y < ATLAS_BORDER; y++) {
			memcpy(pb + bw * (bh - ATLAS_BORDER + y) + ATLAS_BORDER, pixels + tw * (th-1), tw * sizeof(rgba_t));
		}
		
		// Left border
		for (int32_t y = 0; y < bh; y++) {
			for (int32_t x = 0; x < ATLAS_BORDER; x++) {
				pb[y * bw + x] = pixels[clamp(y-ATLAS_BORDER, 0, th-1) * tw];
			}
		}

		// Right border
		for (int32_t y = 0; y < bh; y++) {
			for (int32_t x = 0; x < ATLAS_BORDER; x++) {
				pb[y * bw + x + bw - ATLAS_BORDER] = pixels[tw - 1 + clamp(y-ATLAS_BORDER, 0, th-1) * tw];
			}
		}

		// Texture
		for (int32_t y = 0; y < th; y++) {
			memcpy(pb + bw * (y + ATLAS_BORDER) + ATLAS_BORDER, pixels + tw * y, tw * sizeof(rgba_t));
		}
	}

	uint32_t x = grid_x * ATLAS_GRID;
	uint32_t y = grid_y * ATLAS_GRID;
	glBindTexture(GL_TEXTURE_2D, atlas_texture);
	glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, bw, bh, GL_RGBA, GL_UNSIGNED_BYTE, pb);
	mem_temp_free(pb);


	texture_mipmap_is_dirty = RENDER_USE_MIPMAPS;
	uint16_t texture_index = textures_len;
	textures_len++;
	textures[texture_index] = (render_texture_t){ {x + ATLAS_BORDER, y + ATLAS_BORDER}, {tw, th} };

	printf("inserted atlas texture (%3dx%3d) at (%3d,%3d)\n", tw, th, grid_x, grid_y);
	return texture_index;
}

void render_gl_texture_mark_cutout(uint16_t texture_index) { (void)texture_index; }
void render_gl_set_grass_detail(float strength) { (void)strength; }
bool render_gl_font_sheet(const char *glyphs, int cols, int cell, float outline, rgba_t *pixels, float *advance) {
	(void)glyphs; (void)cols; (void)cell; (void)outline; (void)pixels; (void)advance;
	return false;
}
void render_gl_texture_mark_smooth(uint16_t texture_index) { (void)texture_index; }
bool render_gl_fun_icons(int style, int count, int cols, int cell, rgba_t *pixels) { (void)style; (void)count; (void)cols; (void)cell; (void)pixels; return false; }
void render_gl_set_sprite_sway(float lean, float stretch, bool hang) { (void)lean; (void)stretch; (void)hang; }

bool render_gl_load_image(const char *path, uint32_t width, uint32_t height, rgba_t *pixels) {
	(void)path; (void)width; (void)height; (void)pixels;
	return false;
}

vec2i_t render_gl_texture_size(uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	return textures[texture_index].size;
}

void render_gl_texture_replace_pixels(int16_t texture_index, rgba_t *pixels) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);

	render_texture_t *t = &textures[texture_index];
	glBindTexture(GL_TEXTURE_2D, atlas_texture);
	glTexSubImage2D(GL_TEXTURE_2D, 0, t->offset.x, t->offset.y, t->size.x, t->size.y, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

uint16_t render_gl_textures_len(void) {
	return textures_len;
}

int render_gl_scene_lines(void) { return 0; }

int render_gl_atlas_free(void) {
	int cells = 0;
	for (int cx = 0; cx < ATLAS_SIZE; cx++) {
		cells += ATLAS_ROWS - (int)min(atlas_map[cx], (uint32_t)ATLAS_ROWS);
	}
	return cells;
}

// Whether the atlas could still take these textures, in this order, after
// what it holds now: the allocator's own search run on a copy of the skyline.
// A count of free cells cannot answer that (render_atlas_free): what is left
// near the end is a band along the top a few rows high, and a 256-texel
// sheet, nine cells square, does not fit in it however many cells it holds.
// `sizes` is n pairs of width and height in texels.
bool render_gl_atlas_fits(const uint16_t *sizes, int n) {
	uint32_t map[ATLAS_SIZE];
	memcpy(map, atlas_map, sizeof(map));
	for (int i = 0; i < n; i++) {
		uint32_t grid_width = (sizes[i * 2] + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_height = (sizes[i * 2 + 1] + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_x = 0;
		uint32_t grid_y = ATLAS_ROWS - grid_height + 1;
		for (uint32_t cx = 0; cx < ATLAS_SIZE - grid_width; cx++) {
			if (map[cx] >= grid_y) {
				continue;
			}
			uint32_t cy = map[cx];
			bool is_best = true;
			for (uint32_t bx = cx; bx < cx + grid_width; bx++) {
				if (map[bx] >= grid_y) {
					is_best = false;
					cx = bx;
					break;
				}
				if (map[bx] > cy) {
					cy = map[bx];
				}
			}
			if (is_best) {
				grid_y = cy;
				grid_x = cx;
			}
		}
		if (grid_y + grid_height > ATLAS_ROWS) {
			return false;
		}
		for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
			map[cx] = grid_y + grid_height;
		}
	}
	return true;
}

void render_gl_textures_reset(uint16_t len) {
	error_if(len > textures_len, "Invalid texture reset len %d >= %d", len, textures_len);
	render_flush();

	textures_len = len;
	clear(atlas_map);

	// Clear completely and recreate the default white texture
	if (len == 0) {
		rgba_t white_pixels[4] = {
			rgba(128,128,128,255), rgba(128,128,128,255),
			rgba(128,128,128,255), rgba(128,128,128,255)
		};
		RENDER_NO_TEXTURE = render_gl_texture_create(2, 2, white_pixels);
		return;
	}

	// Replay all texture grid insertions up to the reset len
	for (int i = 0; i < textures_len; i++) {
		uint32_t grid_x = (textures[i].offset.x - ATLAS_BORDER) / ATLAS_GRID;
		uint32_t grid_y = (textures[i].offset.y - ATLAS_BORDER) / ATLAS_GRID;
		uint32_t grid_width = (textures[i].size.x + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_height = (textures[i].size.y + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
			atlas_map[cx] = grid_y + grid_height;
		}
	}
}

void render_gl_textures_dump(const char *path) {
	int width = ATLAS_SIZE * ATLAS_GRID;
	int height = ATLAS_ROWS * ATLAS_GRID;
	rgba_t *pixels = malloc(sizeof(rgba_t) * width * height);
	// The atlas by name: mid-frame the post chain leaves another texture bound.
	GLint bound = 0;
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
	glBindTexture(GL_TEXTURE_2D, atlas_texture);
	glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	glBindTexture(GL_TEXTURE_2D, (GLuint)bound);
	stbi_write_png(path, width, height, 4, pixels, 0);
	free(pixels);
}


// Reconstruction is Metal-only (PHOTOREAL.md M2). The GL arm answers honestly
// rather than pretending: NATIVE whatever is asked for, so the debug key cycles
// to no effect and DRAW STATS says so, and 1.0 headroom because this context
// never asks for EDR. GPU time is 0 - GL here reports no timer, and the frame
// counter is already the right instrument for it.
void render_gl_set_reconstruction(render_recon_t mode) { (void)mode; }
void render_gl_set_reconstruction_auto(void) { }
render_recon_t render_gl_reconstruction(void) { return RENDER_RECON_NATIVE; }
float render_gl_edr_headroom(void) { return 1.0f; }
float render_gl_gpu_time_ms(void) { return 0.0f; }
void render_gl_debug_remint_scalers(void) {}
void render_gl_set_prev_model_mat(mat4_t *m) { (void)m; }
bool render_gl_motion_anchors(void) { return false; }
void render_gl_set_framegen(bool on) { (void)on; }
bool render_gl_framegen(void) { return false; }
void render_gl_set_reactive(float amount) { (void)amount; }
// REMASTER is a Metal-arm mode (PHOTOREAL.md M3). The GL arm answers honestly
// rather than pretending: it shades straight into an 8-bit display-space
// buffer, as 1995 did, and has nowhere to put a linear one.
void render_gl_set_remaster(bool enabled) { (void)enabled; }
bool render_gl_remaster(void) { return false; }
// The GL arm has no photoreal scene module, so no circuit has a pack as far as
// it is concerned and it always draws the 1995 content.
void render_gl_set_content_pack(bool present) { (void)present; }
bool render_gl_photoreal(void) { return false; }
void render_gl_set_indoor(bool on) { (void)on; }
void render_gl_set_live_screens(const int16_t *t, int count) {
	live_screens_len = 0;
	for (int i = 0; i < count && i < LIVE_SCREENS_MAX; i++) {
		live_screens[live_screens_len++] = t[i];
	}
}
bool render_gl_indoor(void) { return false; }
void render_gl_set_cinematic(bool enabled) { (void)enabled; }
bool render_gl_cinematic(void) { return false; }
float render_gl_draw_distance(void) { return RENDER_FADEOUT_FAR; }
float render_gl_display_emissive(float level, float room) { (void)level; (void)room; return 0.0f; }
float render_gl_display_irradiance(float level) { (void)level; return 0.0f; }
void render_gl_set_exposure_interior(float roofed, float day_ev, float night_ev) { (void)roofed; (void)day_ev; (void)night_ev; }
void render_gl_set_track_class(int cls) { (void)cls; }
void render_gl_set_cartoon_road(const float *deck, const float *kerb_a, const float *kerb_b, float band) { (void)deck; (void)kerb_a; (void)kerb_b; (void)band; }
void render_gl_set_cartoon_arrows(const float *arrows, int count) { (void)arrows; (void)count; }
bool render_gl_ab_off_for(const char *feature) { (void)feature; return false; }
// The GL arm has no ray tracing, so the world geometry has nowhere to go. The
// load-time bakes still cast into the same soup on the CPU, as they always did.
void render_gl_set_world_geometry(const vec3_t *verts, int tri_count) { (void)verts; (void)tri_count; }
int render_gl_register_shadow_model(const vec3_t *verts, int tri_count) { (void)verts; (void)tri_count; return -1; }
void render_gl_set_shadow_model_surfaces(int model, const uint16_t *tex, const rgba_t *col, int tri_count, int owner) { (void)model; (void)tex; (void)col; (void)tri_count; (void)owner; }
void render_gl_set_shadow_instances(const render_shadow_instance_t *instances, int count) { (void)instances; (void)count; }
void render_gl_set_scene_shadow_instances(const render_shadow_instance_t *instances, int count) { (void)instances; (void)count; }
bool render_gl_sun_shadow(void) { return false; }
// No ray tracing, so nothing to prepass FOR. The caller draws the world once.
bool render_gl_depth_prepass_begin(void) { return false; }
void render_gl_depth_prepass_end(void) {}
bool render_gl_director_begin(vec3_t pos, vec3_t angles, float fov) { (void)pos; (void)angles; (void)fov; return false; }
void render_gl_director_end(void) {}
void render_gl_director_configure(int w, int h, bool shadows) { (void)w; (void)h; (void)shadows; }
void render_gl_draw_inset(vec2i_t pos, vec2i_t size) { (void)pos; (void)size; }
void render_gl_set_feed(int texture, bool on, float noise, float glitch) { (void)texture; (void)on; (void)noise; (void)glitch; }
void render_gl_set_feed_wall(int texture2, float r, float g, float b, float k) { (void)texture2; (void)r; (void)g; (void)b; (void)k; }
// No materials on the GL arm: it draws the 1995 textures, as the reference must.
void render_gl_materials_clear(void) {}
int render_gl_materials_add(const char *name, bool is_road, float units_per_repeat) { (void)name; (void)is_road; (void)units_per_repeat; return -1; }
void render_gl_set_texture_material(uint16_t texture_index, int material) { (void)texture_index; (void)material; }
void render_gl_set_texture_emission(uint16_t texture_index, float strength, bool by_day) { (void)texture_index; (void)strength; (void)by_day; }
void render_gl_set_texture_emission_night(uint16_t texture_index, float strength) { (void)texture_index; (void)strength; }
void render_gl_set_road_tile_keep(float keep) { (void)keep; }
void render_gl_set_lamp_surfaces(int wall_material, int floor_material, bool wall_painted) { (void)wall_material; (void)floor_material; (void)wall_painted; }
void render_gl_set_texture_hull(uint16_t texture_index, int hull_class) { (void)texture_index; (void)hull_class; }
void render_gl_set_hull_draw(int owner) { (void)owner; }
void render_gl_set_hull_tints(const float *rgb, int n) { (void)rgb; (void)n; }
void render_gl_set_hull_heat(const float *nozzles, const float *burn, int n) { (void)nozzles; (void)burn; (void)n; }
void render_gl_set_ui_smooth(bool on) { (void)on; }
void render_gl_materials_commit(void) {}
void render_gl_set_exposure_ev100(float ev100) { (void)ev100; }
void render_gl_set_gi_detail(const vec3_t *mins, const vec3_t *maxs, int count) { (void)mins; (void)maxs; (void)count; }
void render_gl_set_reference(bool on) { (void)on; }
int render_gl_reference_samples(void) { return -1; }
void render_gl_gi_probe_check(const vec3_t *points, int count, int spp) { (void)points; (void)count; (void)spp; }
void render_gl_set_effect(float emissive, float lit, float soft) { (void)emissive; (void)lit; (void)soft; }
void render_gl_set_depth_bias(float units) { (void)units; }
void render_gl_set_antialiasing(int mode) { (void)mode; }
void render_gl_set_dynamic_sharpen(bool on) { (void)on; }
void render_gl_set_render_scale(int index) { (void)index; }
void render_gl_set_visuals(int tier) { (void)tier; }
void render_gl_set_dynamic_resolution(int target_fps) { (void)target_fps; }
void render_gl_set_motion_blur(int mode) { (void)mode; }
void render_gl_set_cinematic_look(int lens, int grain, int grade, int paper_white, int blacks, int reflections, int wide) {
	(void)lens; (void)grain; (void)grade; (void)paper_white; (void)blacks; (void)reflections; (void)wide;
}
void render_gl_set_wetness(float wetness) { (void)wetness; }
void render_gl_set_rain(float amount, float speed_mps) { (void)amount; (void)speed_mps; }
void render_gl_set_slope_grass(int cliff_texture, int grass_texture) { (void)cliff_texture; (void)grass_texture; }
void render_gl_set_fields(float strength, float size_m, uint32_t seed, int ground_texture) { (void)strength; (void)size_m; (void)seed; (void)ground_texture; }
void render_gl_set_grade(const float *day, const float *night) { (void)day; (void)night; }
void render_gl_set_cartoon(const float *look, int count) { (void)look; (void)count; }
void render_gl_set_heat_sources(const render_heat_t *sources, int count) { (void)sources; (void)count; }
void render_gl_set_glint_emitters(const render_glint_t *emitters, int count) { (void)emitters; (void)count; }
void render_gl_set_focus(float distance, float strength) { (void)distance; (void)strength; }
void render_gl_set_focus_keepouts(const float *rects, const float *feather, int count) { (void)rects; (void)feather; (void)count; }
void render_gl_set_photo(bool on) { (void)on; }
void render_gl_smoke_half_begin(void) {}
void render_gl_smoke_half_end(void) {}
void render_gl_set_jet_lights(const render_jet_t *jets, int count) { (void)jets; (void)count; }
void render_gl_set_calibration(float black_gamma, float peak) { (void)black_gamma; (void)peak; }
void render_gl_draw_calibration(int mode, float paper_white) { (void)mode; (void)paper_white; }
void render_gl_set_shield_volumes(const render_shield_t *shields, int count, const float *planes, int plane_count) { (void)shields; (void)count; (void)planes; (void)plane_count; }
void render_gl_set_point_lights(const render_point_light_t *lights, int count) { (void)lights; (void)count; }
void render_gl_set_spot_lights(const render_spot_light_t *lights, int count) { (void)lights; (void)count; }
void render_gl_set_terrain(const tris_t *tris, int count, const uint16_t *textures) { (void)tris; (void)count; (void)textures; }
void render_gl_draw_terrain(void) {}
void render_gl_set_world_cards(const tris_t *tris, int count, const uint16_t *textures) { (void)tris; (void)count; (void)textures; }
void render_gl_set_terrain_prepass(bool on) { (void)on; }
void render_gl_set_terrain_snow(bool on) { (void)on; }
void render_gl_set_surface_hue(bool on) { (void)on; }
void render_gl_set_baked_light(float k, float keep) { (void)k; (void)keep; }
bool render_gl_headlamps(void) { return false; }
void render_gl_set_world_surfaces(const uint16_t *textures, const rgba_t *colors, const uint8_t *road, const vec2_t *uv, int tri_count) { (void)textures; (void)colors; (void)road; (void)uv; (void)tri_count; }
void render_gl_mark_world_moving(int first, int count) { (void)first; (void)count; }
void render_gl_set_exposure_meter(const vec3_t *points, int count, float sun_open, float sun_open_here, float dt) { (void)points; (void)count; (void)sun_open; (void)sun_open_here; (void)dt; }
// The analytic sky is a REMASTER feature and REMASTER is Metal-only. The GL arm
// draws the 1995 dome, which is what scene.c falls back to when this is inert.
void render_gl_draw_sky(void) {}
void render_gl_set_haze(float haze) { (void)haze; }
void render_gl_set_dust(float amount, float height_km) { (void)amount; (void)height_km; }
void render_gl_set_material_macro(int material, float macro) { (void)material; (void)macro; }
void render_gl_set_exposure_bias(float day, float night) { (void)day; (void)night; }
void render_gl_set_aerosol(const float *albedo, const float *ground, float g) { (void)albedo; (void)ground; (void)g; }
void render_gl_set_clouds(int kind, float cover, float wind_mps, float wind_deg) { (void)kind; (void)cover; (void)wind_mps; (void)wind_deg; }
void render_gl_set_weather_time(float seconds) { (void)seconds; }
void render_gl_set_heat_shimmer(float strength) { (void)strength; }
void render_gl_set_frost(float amount, float feather) { (void)amount; (void)feather; }
void render_gl_set_water(float chop, float wind_deg) { (void)chop; (void)wind_deg; }
void render_gl_set_hull_detail(float seams, float grime, float coat, const float *dust_rgb) { (void)seams; (void)grime; (void)coat; (void)dust_rgb; }
void render_gl_set_contact_occluders(const vec3_t *quads, int count) { (void)quads; (void)count; }
void render_gl_set_glow_scale(float scale) { (void)scale; }
void render_gl_set_vector_look(int on) { (void)on; }
void render_gl_set_vector_palette(int index) { (void)index; }
void render_gl_set_vector_class(int cls) { (void)cls; }
void render_gl_set_vector_glow_next(int edges) { (void)edges; }
void render_gl_set_vector_music_next(int edges, float level, float hue, int kind) { (void)edges; (void)level; (void)hue; (void)kind; }
void render_gl_set_vector_music_sticky(float level, float hue) { (void)level; (void)hue; }
void render_gl_set_vector_sky_music(float bass, float hats) { (void)bass; (void)hats; }
void render_gl_set_vector_drop(float breakdown, float drop_age) { (void)breakdown; (void)drop_age; }
void render_gl_set_vector_pulses(const float *rows, int count) { (void)rows; (void)count; }
void render_gl_set_vector_phosphor(float on) { (void)on; }
void render_gl_set_contour_clean(bool on) { (void)on; }
void render_gl_set_vector_hud(int hud) { (void)hud; }
void render_gl_set_music_vibe(float pulse, float beat_phase, float energy, float flow) { (void)pulse; (void)beat_phase; (void)energy; (void)flow; }
void render_gl_set_vector_ship_colours(const float *rgb, const float *glow, int count, int player) { (void)rgb; (void)glow; (void)count; (void)player; }
bool render_gl_vector_look(void) { return false; }
const render_vector_palette_t *render_gl_vector_palette(void) {
	static const render_vector_palette_t none = { "NONE", {1,1,1}, {1,1,1}, {1,1,1}, {1,1,1}, {1,1,1}, {1,1,1} };
	return &none;
}
void render_gl_set_night_sky(float stars, float airglow, int moons, float follow) { (void)stars; (void)airglow; (void)moons; (void)follow; }
void render_gl_set_spot_gain(float gain) { (void)gain; }
void render_gl_set_exposure_range(float ev, float night_ev) { (void)ev; (void)night_ev; }
void render_gl_set_planet(float rayleigh, float ozone, float g_blue) { (void)rayleigh; (void)ozone; (void)g_blue; }
void render_gl_set_spaceport(float period_s, float plume_s, float spread_km) { (void)period_s; (void)plume_s; (void)spread_km; }
void render_gl_set_sky_events(uint32_t seed, float launch_at, float pad_x, float pad_z, float heading_deg, float scale, int contrails, float centre_x, float centre_z) {
	(void)seed; (void)launch_at; (void)pad_x; (void)pad_z; (void)heading_deg; (void)scale; (void)contrails; (void)centre_x; (void)centre_z;
}
void render_gl_set_moon_bearing(float deg) { (void)deg; }
void render_gl_set_town_glow(float level, float bearing_deg) { (void)level; (void)bearing_deg; }
void render_gl_set_night_tunnel_offset(float stops) { (void)stops; }
void render_gl_set_tunnel_ev(float ev, float night_ev) { (void)ev; (void)night_ev; }
void render_gl_set_gi_cell(float units) { (void)units; }
void render_gl_race_loaded(void) {}
void render_gl_set_mist(float density, float depth_m, float level_m, float band_m, float band_depth_m) { (void)density; (void)depth_m; (void)level_m; (void)band_m; (void)band_depth_m; }
void render_gl_set_mist_ground(float lowest_road_y) { (void)lowest_road_y; }
void render_gl_set_storm(float flash, float bx, float bz) { (void)flash; (void)bx; (void)bz; }
void render_gl_texture_mark_ui(uint16_t texture_index) { (void)texture_index; }
void render_gl_texture_mark_art(uint16_t texture_index) { (void)texture_index; }
bool render_gl_texture_mark_sign(uint16_t texture_index, int hint) { (void)texture_index; (void)hint; return false; }
void render_gl_set_gi_point_lamps(const vec3_t *pos, const vec3_t *tint, int n, float radius, vec3_t radiance, bool night_only) { (void)pos; (void)tint; (void)n; (void)radius; (void)radiance; (void)night_only; }
void render_gl_set_time_of_day(int preset) { (void)preset; }
void render_gl_set_hdr_compare(bool sdr) { (void)sdr; }
bool render_gl_hdr_compare(void) { return false; }
void render_gl_set_sun_preset(int preset) { (void)preset; }
void render_gl_scrub_time_of_day(float hours) { (void)hours; }
float render_gl_time_of_day(void) { return -1.0f; }
int render_gl_sun_preset(void) { return 0; }
const char *render_gl_sun_preset_name(void) { return "NONE"; }
bool render_gl_sun_direction(float *xyz) { (void)xyz; return false; }


// The GL arm of the render.h interface. Generated from the one list in
// render_api.h, so an entry point added there and not defined here fails to
// compile rather than leaving a NULL to be called mid-frame.
#define RENDER_API_GL_ENTRY(NAME, RET, PARAMS, ARGS)  .NAME = render_gl_##NAME,
#define RENDER_API_GL_ENTRY_V(NAME, PARAMS, ARGS)     .NAME = render_gl_##NAME,
const render_api_t render_api_gl = {
	RENDER_API_LIST(RENDER_API_GL_ENTRY, RENDER_API_GL_ENTRY_V)
};
#undef RENDER_API_GL_ENTRY
#undef RENDER_API_GL_ENTRY_V
