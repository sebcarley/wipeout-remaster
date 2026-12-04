#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "../types.h"
#include "../mem.h"
#include "../render.h"
#include "../utils.h"
#include "../platform.h"

#include "object.h"
#include "track.h"
#include "ship.h"
#include "weapon.h"
#include "droid.h"
#include "camera.h"
#include "object.h"
#include "scene.h"
#include "hud.h"
#include "object.h"


// Every polygon and sprite carries vertex indices read straight from the file
// and dereferenced at draw time, against a vertex table whose length also came
// from the file. Check them once here, so a damaged model dies at load with a
// name rather than drawing out of whatever the hunk holds past its vertices.
static void object_validate(Object *object) {
	Prm poly = {.primitive = object->primitives};
	for (int i = 0; i < object->primitives_len; i++) {
		int16_t type = poly.primitive->type;
		int16_t *coords = poly.f3->coords;
		int corners = 0;
		switch (type) {
		case PRM_TYPE_F3: case PRM_TYPE_FT3: case PRM_TYPE_G3: case PRM_TYPE_GT3:
		case PRM_TYPE_LSF3: case PRM_TYPE_LSFT3: case PRM_TYPE_LSG3: case PRM_TYPE_LSGT3:
			corners = 3;
			break;
		case PRM_TYPE_F4: case PRM_TYPE_FT4: case PRM_TYPE_G4: case PRM_TYPE_GT4:
		case PRM_TYPE_LSF4: case PRM_TYPE_LSFT4: case PRM_TYPE_LSG4: case PRM_TYPE_LSGT4:
			corners = 4;
			break;
		case PRM_TYPE_TSPR: case PRM_TYPE_BSPR:
			error_if(poly.spr->coord < 0 || poly.spr->coord >= object->vertices_len,
				"%s: sprite %d uses vertex %d of %d", object->name, i, poly.spr->coord, object->vertices_len);
			break;
		default:
			break;
		}
		for (int c = 0; c < corners; c++) {
			error_if(coords[c] < 0 || coords[c] >= object->vertices_len,
				"%s: primitive %d uses vertex %d of %d", object->name, i, coords[c], object->vertices_len);
		}
		poly.ptr += object_primitive_size(type);
	}
}

Object *objects_load(char *name, texture_list_t tl) {
	uint32_t length = 0;
	uint8_t *bytes = platform_load_asset(name, &length);
	if (!bytes) {
		die("Failed to load file %s\n", name);
	}
	printf("load: %s\n", name);

	Object *objectList = mem_mark();
	Object *prevObject = NULL;
	uint32_t p = 0;

	while (p < length) {
		Object *object = mem_bump(sizeof(Object));
		if (prevObject) {
			prevObject->next = object;
		}
		prevObject = object;

		for (int i = 0; i < 16; i++) {
			object->name[i] = get_i8(bytes, &p, length);
		}
		
		object->mat = mat4_identity();
		object->vertices_len = get_i16(bytes, &p, length); p += 2;
		object->vertices = NULL; get_i32(bytes, &p, length);
		object->normals_len = get_i16(bytes, &p, length); p += 2;
		object->normals = NULL; get_i32(bytes, &p, length);
		object->primitives_len = get_i16(bytes, &p, length); p += 2;
		object->primitives = NULL; get_i32(bytes, &p, length);
		get_i32(bytes, &p, length);
		get_i32(bytes, &p, length);
		get_i32(bytes, &p, length); // Skeleton ref
		object->extent = get_i32(bytes, &p, length);
		object->flags = get_i16(bytes, &p, length); p += 2;
		object->next = NULL; get_i32(bytes, &p, length);

		p += 3 * 3 * 2; // relative rot matrix
		p += 2; // padding

		object->origin.x = get_i32(bytes, &p, length);
		object->origin.y = get_i32(bytes, &p, length);
		object->origin.z = get_i32(bytes, &p, length);

		p += 3 * 3 * 2; // absolute rot matrix
		p += 2; // padding
		p += 3 * 4; // absolute translation matrix
		p += 2; // skeleton update flag
		p += 2; // padding
		p += 4; // skeleton super
		p += 4; // skeleton sub
		p += 4; // skeleton next

		object->radius = 0;
		object->bound = 0;
		object->vertices = mem_bump(object->vertices_len * sizeof(vec3_t));
		for (int i = 0; i < object->vertices_len; i++) {
			object->vertices[i].x = get_i16(bytes, &p, length);
			object->vertices[i].y = get_i16(bytes, &p, length);
			object->vertices[i].z = get_i16(bytes, &p, length);
			p += 2; // padding

			if (fabsf(object->vertices[i].x) > object->radius) {
				object->radius = fabsf(object->vertices[i].x);
			}
			if (fabsf(object->vertices[i].y) > object->radius) {
				object->radius = fabsf(object->vertices[i].y);
			}
			if (fabsf(object->vertices[i].z) > object->radius) {
				object->radius = fabsf(object->vertices[i].z);
			}
			object->bound = max(object->bound, vec3_len(object->vertices[i]));
		}



		object->normals = mem_bump(object->normals_len * sizeof(vec3_t));
		for (int i = 0; i < object->normals_len; i++) {
			object->normals[i].x = get_i16(bytes, &p, length);
			object->normals[i].y = get_i16(bytes, &p, length);
			object->normals[i].z = get_i16(bytes, &p, length);
			p += 2; // padding
		}

		object->primitives = mem_mark();
		for (int i = 0; i < object->primitives_len; i++) {
			Prm prm;
			int16_t prm_type = get_i16(bytes, &p, length);
			int16_t prm_flag = get_i16(bytes, &p, length);

			switch (prm_type) {
			case PRM_TYPE_F3:
				prm.ptr = mem_bump(sizeof(F3));
				prm.f3->coords[0] = get_i16(bytes, &p, length);
				prm.f3->coords[1] = get_i16(bytes, &p, length);
				prm.f3->coords[2] = get_i16(bytes, &p, length);
				prm.f3->pad1 = get_i16(bytes, &p, length);
				prm.f3->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_F4:
				prm.ptr = mem_bump(sizeof(F4));
				prm.f4->coords[0] = get_i16(bytes, &p, length);
				prm.f4->coords[1] = get_i16(bytes, &p, length);
				prm.f4->coords[2] = get_i16(bytes, &p, length);
				prm.f4->coords[3] = get_i16(bytes, &p, length);
				prm.f4->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_FT3:
				prm.ptr = mem_bump(sizeof(FT3));
				prm.ft3->coords[0] = get_i16(bytes, &p, length);
				prm.ft3->coords[1] = get_i16(bytes, &p, length);
				prm.ft3->coords[2] = get_i16(bytes, &p, length);

				prm.ft3->texture = texture_from_list(tl, get_i16(bytes, &p, length));
				prm.ft3->cba = get_i16(bytes, &p, length);
				prm.ft3->tsb = get_i16(bytes, &p, length);
				prm.ft3->u0 = get_i8(bytes, &p, length);
				prm.ft3->v0 = get_i8(bytes, &p, length);
				prm.ft3->u1 = get_i8(bytes, &p, length);
				prm.ft3->v1 = get_i8(bytes, &p, length);
				prm.ft3->u2 = get_i8(bytes, &p, length);
				prm.ft3->v2 = get_i8(bytes, &p, length);

				prm.ft3->pad1 = get_i16(bytes, &p, length);
				prm.ft3->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_FT4:
				prm.ptr = mem_bump(sizeof(FT4));
				prm.ft4->coords[0] = get_i16(bytes, &p, length);
				prm.ft4->coords[1] = get_i16(bytes, &p, length);
				prm.ft4->coords[2] = get_i16(bytes, &p, length);
				prm.ft4->coords[3] = get_i16(bytes, &p, length);

				prm.ft4->texture = texture_from_list(tl, get_i16(bytes, &p, length));
				prm.ft4->cba = get_i16(bytes, &p, length);
				prm.ft4->tsb = get_i16(bytes, &p, length);
				prm.ft4->u0 = get_i8(bytes, &p, length);
				prm.ft4->v0 = get_i8(bytes, &p, length);
				prm.ft4->u1 = get_i8(bytes, &p, length);
				prm.ft4->v1 = get_i8(bytes, &p, length);
				prm.ft4->u2 = get_i8(bytes, &p, length);
				prm.ft4->v2 = get_i8(bytes, &p, length);
				prm.ft4->u3 = get_i8(bytes, &p, length);
				prm.ft4->v3 = get_i8(bytes, &p, length);
				prm.ft4->pad1 = get_i16(bytes, &p, length);
				prm.ft4->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_G3:
				prm.ptr = mem_bump(sizeof(G3));
				prm.g3->coords[0] = get_i16(bytes, &p, length);
				prm.g3->coords[1] = get_i16(bytes, &p, length);
				prm.g3->coords[2] = get_i16(bytes, &p, length);
				prm.g3->pad1 = get_i16(bytes, &p, length);
				prm.g3->color[0] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.g3->color[1] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.g3->color[2] = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_G4:
				prm.ptr = mem_bump(sizeof(G4));
				prm.g4->coords[0] = get_i16(bytes, &p, length);
				prm.g4->coords[1] = get_i16(bytes, &p, length);
				prm.g4->coords[2] = get_i16(bytes, &p, length);
				prm.g4->coords[3] = get_i16(bytes, &p, length);
				prm.g4->color[0] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.g4->color[1] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.g4->color[2] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.g4->color[3] = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_GT3:
				prm.ptr = mem_bump(sizeof(GT3));
				prm.gt3->coords[0] = get_i16(bytes, &p, length);
				prm.gt3->coords[1] = get_i16(bytes, &p, length);
				prm.gt3->coords[2] = get_i16(bytes, &p, length);

				prm.gt3->texture = texture_from_list(tl, get_i16(bytes, &p, length));
				prm.gt3->cba = get_i16(bytes, &p, length);
				prm.gt3->tsb = get_i16(bytes, &p, length);
				prm.gt3->u0 = get_i8(bytes, &p, length);
				prm.gt3->v0 = get_i8(bytes, &p, length);
				prm.gt3->u1 = get_i8(bytes, &p, length);
				prm.gt3->v1 = get_i8(bytes, &p, length);
				prm.gt3->u2 = get_i8(bytes, &p, length);
				prm.gt3->v2 = get_i8(bytes, &p, length);
				prm.gt3->pad1 = get_i16(bytes, &p, length);
				prm.gt3->color[0] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.gt3->color[1] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.gt3->color[2] = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_GT4:
				prm.ptr = mem_bump(sizeof(GT4));
				prm.gt4->coords[0] = get_i16(bytes, &p, length);
				prm.gt4->coords[1] = get_i16(bytes, &p, length);
				prm.gt4->coords[2] = get_i16(bytes, &p, length);
				prm.gt4->coords[3] = get_i16(bytes, &p, length);

				prm.gt4->texture = texture_from_list(tl, get_i16(bytes, &p, length));
				prm.gt4->cba = get_i16(bytes, &p, length);
				prm.gt4->tsb = get_i16(bytes, &p, length);
				prm.gt4->u0 = get_i8(bytes, &p, length);
				prm.gt4->v0 = get_i8(bytes, &p, length);
				prm.gt4->u1 = get_i8(bytes, &p, length);
				prm.gt4->v1 = get_i8(bytes, &p, length);
				prm.gt4->u2 = get_i8(bytes, &p, length);
				prm.gt4->v2 = get_i8(bytes, &p, length);
				prm.gt4->u3 = get_i8(bytes, &p, length);
				prm.gt4->v3 = get_i8(bytes, &p, length);
				prm.gt4->pad1 = get_i16(bytes, &p, length);
				prm.gt4->color[0] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.gt4->color[1] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.gt4->color[2] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.gt4->color[3] = rgba_from_u32(get_u32(bytes, &p, length));
				break;


			case PRM_TYPE_LSF3:
				prm.ptr = mem_bump(sizeof(LSF3));
				prm.lsf3->coords[0] = get_i16(bytes, &p, length);
				prm.lsf3->coords[1] = get_i16(bytes, &p, length);
				prm.lsf3->coords[2] = get_i16(bytes, &p, length);
				prm.lsf3->normal = get_i16(bytes, &p, length);
				prm.lsf3->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_LSF4:
				prm.ptr = mem_bump(sizeof(LSF4));
				prm.lsf4->coords[0] = get_i16(bytes, &p, length);
				prm.lsf4->coords[1] = get_i16(bytes, &p, length);
				prm.lsf4->coords[2] = get_i16(bytes, &p, length);
				prm.lsf4->coords[3] = get_i16(bytes, &p, length);
				prm.lsf4->normal = get_i16(bytes, &p, length);
				prm.lsf4->pad1 = get_i16(bytes, &p, length);
				prm.lsf4->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_LSFT3:
				prm.ptr = mem_bump(sizeof(LSFT3));
				prm.lsft3->coords[0] = get_i16(bytes, &p, length);
				prm.lsft3->coords[1] = get_i16(bytes, &p, length);
				prm.lsft3->coords[2] = get_i16(bytes, &p, length);
				prm.lsft3->normal = get_i16(bytes, &p, length);

				prm.lsft3->texture = texture_from_list(tl, get_i16(bytes, &p, length));
				prm.lsft3->cba = get_i16(bytes, &p, length);
				prm.lsft3->tsb = get_i16(bytes, &p, length);
				prm.lsft3->u0 = get_i8(bytes, &p, length);
				prm.lsft3->v0 = get_i8(bytes, &p, length);
				prm.lsft3->u1 = get_i8(bytes, &p, length);
				prm.lsft3->v1 = get_i8(bytes, &p, length);
				prm.lsft3->u2 = get_i8(bytes, &p, length);
				prm.lsft3->v2 = get_i8(bytes, &p, length);
				prm.lsft3->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_LSFT4:
				prm.ptr = mem_bump(sizeof(LSFT4));
				prm.lsft4->coords[0] = get_i16(bytes, &p, length);
				prm.lsft4->coords[1] = get_i16(bytes, &p, length);
				prm.lsft4->coords[2] = get_i16(bytes, &p, length);
				prm.lsft4->coords[3] = get_i16(bytes, &p, length);
				prm.lsft4->normal = get_i16(bytes, &p, length);

				prm.lsft4->texture = texture_from_list(tl, get_i16(bytes, &p, length));
				prm.lsft4->cba = get_i16(bytes, &p, length);
				prm.lsft4->tsb = get_i16(bytes, &p, length);
				prm.lsft4->u0 = get_i8(bytes, &p, length);
				prm.lsft4->v0 = get_i8(bytes, &p, length);
				prm.lsft4->u1 = get_i8(bytes, &p, length);
				prm.lsft4->v1 = get_i8(bytes, &p, length);
				prm.lsft4->u2 = get_i8(bytes, &p, length);
				prm.lsft4->v2 = get_i8(bytes, &p, length);
				prm.lsft4->u3 = get_i8(bytes, &p, length);
				prm.lsft4->v3 = get_i8(bytes, &p, length);
				prm.lsft4->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_LSG3:
				prm.ptr = mem_bump(sizeof(LSG3));
				prm.lsg3->coords[0] = get_i16(bytes, &p, length);
				prm.lsg3->coords[1] = get_i16(bytes, &p, length);
				prm.lsg3->coords[2] = get_i16(bytes, &p, length);
				prm.lsg3->normals[0] = get_i16(bytes, &p, length);
				prm.lsg3->normals[1] = get_i16(bytes, &p, length);
				prm.lsg3->normals[2] = get_i16(bytes, &p, length);
				prm.lsg3->color[0] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.lsg3->color[1] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.lsg3->color[2] = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_LSG4:
				prm.ptr = mem_bump(sizeof(LSG4));
				prm.lsg4->coords[0] = get_i16(bytes, &p, length);
				prm.lsg4->coords[1] = get_i16(bytes, &p, length);
				prm.lsg4->coords[2] = get_i16(bytes, &p, length);
				prm.lsg4->coords[3] = get_i16(bytes, &p, length);
				prm.lsg4->normals[0] = get_i16(bytes, &p, length);
				prm.lsg4->normals[1] = get_i16(bytes, &p, length);
				prm.lsg4->normals[2] = get_i16(bytes, &p, length);
				prm.lsg4->normals[3] = get_i16(bytes, &p, length);
				prm.lsg4->color[0] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.lsg4->color[1] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.lsg4->color[2] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.lsg4->color[3] = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_LSGT3:
				prm.ptr = mem_bump(sizeof(LSGT3));
				prm.lsgt3->coords[0] = get_i16(bytes, &p, length);
				prm.lsgt3->coords[1] = get_i16(bytes, &p, length);
				prm.lsgt3->coords[2] = get_i16(bytes, &p, length);
				prm.lsgt3->normals[0] = get_i16(bytes, &p, length);
				prm.lsgt3->normals[1] = get_i16(bytes, &p, length);
				prm.lsgt3->normals[2] = get_i16(bytes, &p, length);

				prm.lsgt3->texture = texture_from_list(tl, get_i16(bytes, &p, length));
				prm.lsgt3->cba = get_i16(bytes, &p, length);
				prm.lsgt3->tsb = get_i16(bytes, &p, length);
				prm.lsgt3->u0 = get_i8(bytes, &p, length);
				prm.lsgt3->v0 = get_i8(bytes, &p, length);
				prm.lsgt3->u1 = get_i8(bytes, &p, length);
				prm.lsgt3->v1 = get_i8(bytes, &p, length);
				prm.lsgt3->u2 = get_i8(bytes, &p, length);
				prm.lsgt3->v2 = get_i8(bytes, &p, length);
				prm.lsgt3->color[0] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.lsgt3->color[1] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.lsgt3->color[2] = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_LSGT4:
				prm.ptr = mem_bump(sizeof(LSGT4));
				prm.lsgt4->coords[0] = get_i16(bytes, &p, length);
				prm.lsgt4->coords[1] = get_i16(bytes, &p, length);
				prm.lsgt4->coords[2] = get_i16(bytes, &p, length);
				prm.lsgt4->coords[3] = get_i16(bytes, &p, length);
				prm.lsgt4->normals[0] = get_i16(bytes, &p, length);
				prm.lsgt4->normals[1] = get_i16(bytes, &p, length);
				prm.lsgt4->normals[2] = get_i16(bytes, &p, length);
				prm.lsgt4->normals[3] = get_i16(bytes, &p, length);

				prm.lsgt4->texture = texture_from_list(tl, get_i16(bytes, &p, length));
				prm.lsgt4->cba = get_i16(bytes, &p, length);
				prm.lsgt4->tsb = get_i16(bytes, &p, length);
				prm.lsgt4->u0 = get_i8(bytes, &p, length);
				prm.lsgt4->v0 = get_i8(bytes, &p, length);
				prm.lsgt4->u1 = get_i8(bytes, &p, length);
				prm.lsgt4->v1 = get_i8(bytes, &p, length);
				prm.lsgt4->u2 = get_i8(bytes, &p, length);
				prm.lsgt4->v2 = get_i8(bytes, &p, length);
				prm.lsgt4->pad1 = get_i16(bytes, &p, length);
				prm.lsgt4->color[0] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.lsgt4->color[1] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.lsgt4->color[2] = rgba_from_u32(get_u32(bytes, &p, length));
				prm.lsgt4->color[3] = rgba_from_u32(get_u32(bytes, &p, length));
				break;


			case PRM_TYPE_TSPR:
			case PRM_TYPE_BSPR:
				prm.ptr = mem_bump(sizeof(SPR));
				prm.spr->coord = get_i16(bytes, &p, length);
				prm.spr->width = get_i16(bytes, &p, length);
				prm.spr->height = get_i16(bytes, &p, length);
				prm.spr->texture = texture_from_list(tl, get_i16(bytes, &p, length));
				prm.spr->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_SPLINE:
				prm.ptr = mem_bump(sizeof(Spline));
				prm.spline->control1.x = get_i32(bytes, &p, length);
				prm.spline->control1.y = get_i32(bytes, &p, length);
				prm.spline->control1.z = get_i32(bytes, &p, length);
				p += 4; // padding
				prm.spline->position.x = get_i32(bytes, &p, length);
				prm.spline->position.y = get_i32(bytes, &p, length);
				prm.spline->position.z = get_i32(bytes, &p, length);
				p += 4; // padding
				prm.spline->control2.x = get_i32(bytes, &p, length);
				prm.spline->control2.y = get_i32(bytes, &p, length);
				prm.spline->control2.z = get_i32(bytes, &p, length);
				p += 4; // padding
				prm.spline->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;

			case PRM_TYPE_POINT_LIGHT:
				prm.ptr = mem_bump(sizeof(PointLight));
				prm.pointLight->position.x = get_i32(bytes, &p, length);
				prm.pointLight->position.y = get_i32(bytes, &p, length);
				prm.pointLight->position.z = get_i32(bytes, &p, length);
				p += 4; // padding
				prm.pointLight->color = rgba_from_u32(get_u32(bytes, &p, length));
				prm.pointLight->startFalloff = get_i16(bytes, &p, length);
				prm.pointLight->endFalloff = get_i16(bytes, &p, length);
				break;

			case PRM_TYPE_SPOT_LIGHT:
				prm.ptr = mem_bump(sizeof(SpotLight));
				prm.spotLight->position.x = get_i32(bytes, &p, length);
				prm.spotLight->position.y = get_i32(bytes, &p, length);
				prm.spotLight->position.z = get_i32(bytes, &p, length);
				p += 4; // padding
				prm.spotLight->direction.x = get_i16(bytes, &p, length);
				prm.spotLight->direction.y = get_i16(bytes, &p, length);
				prm.spotLight->direction.z = get_i16(bytes, &p, length);
				p += 2; // padding
				prm.spotLight->color = rgba_from_u32(get_u32(bytes, &p, length));
				prm.spotLight->startFalloff = get_i16(bytes, &p, length);
				prm.spotLight->endFalloff = get_i16(bytes, &p, length);
				prm.spotLight->coneAngle = get_i16(bytes, &p, length);
				prm.spotLight->spreadAngle = get_i16(bytes, &p, length);
				break;

			case PRM_TYPE_INFINITE_LIGHT:
				prm.ptr = mem_bump(sizeof(InfiniteLight));
				prm.infiniteLight->direction.x = get_i16(bytes, &p, length);
				prm.infiniteLight->direction.y = get_i16(bytes, &p, length);
				prm.infiniteLight->direction.z = get_i16(bytes, &p, length);
				p += 2; // padding
				prm.infiniteLight->color = rgba_from_u32(get_u32(bytes, &p, length));
				break;


			default:
				die("bad primitive type %x \n", prm_type);
			} // switch

			prm.f3->type = prm_type;
			prm.f3->flag = prm_flag;
		} // each prim

		object_validate(object);
	} // each object

	mem_temp_free(bytes);
	return objectList;
}




// Flat, one normal per emitted triangle. These hulls are faceted hard-surface
// models, so averaging normals at shared vertices describes no real surface -
// measured on allsh.prm, 15-27% of face corners ended up more than 60 degrees
// from their own face and up to 18% more than 90 degrees, which is what put
// large flat washes across the ships.
//
// Computed per triangle rather than per quad because a few quads per hull are
// folded, one by 146 degrees. Computed at draw time rather than at load so it
// cannot go stale against the exhaust plume, which rewrites its vertices every
// frame, and so there is no second walk over the primitive stream to keep in
// step with the one below.
//
// Degenerate faces return a zero normal, which the shader reads as unlit:
// allsh.prm contains a zero-area triangle and vec3_normalize() has no
// zero-length guard, so this would otherwise be a NaN.
static inline vec3_t object_face_normal(vec3_t a, vec3_t b, vec3_t c) {
	vec3_t n = vec3_cross(vec3_sub(b, a), vec3_sub(c, a));
	float l = vec3_len(n);
	return (l > 0.0001) ? vec3_mulf(n, 1.0 / l) : vec3(0, 0, 0);
}

// A primitive flagged PRM_SHIP_ENGINE - the assets mark 8-12 on every hull,
// and nothing read the flag until 2026-08-19 - is pushed a second time for the
// bloom stage, so the intakes glow (render_push_emissive is a no-op unless
// EMISSIVE and BLOOM are on).
// While object_smooth_normals runs, object_draw RECORDS what it would emit
// instead of pushing it. The smoothing therefore walks exactly the triangles
// the draw emits, in exactly its order and corner order, from the one switch
// that knows all eight primitive layouts - rather than from a second walk that
// would have to be kept in step with this one by hand.
static tris_t *capture_tris = NULL;
static uint16_t *capture_tex = NULL;
static int capture_len = 0;
static int capture_max = 0;

// At draw time, the smoothed normals of the object being drawn - three per
// emitted triangle - and how far through them the draw has got.
static const vec3_t *smooth_src = NULL;
static int smooth_cursor = 0;
static int smooth_len = 0;
static bool smooth_enabled = true;

void object_set_smooth_normals(bool enabled) {
	smooth_enabled = enabled;
}

static bool hide_engines = false;

// FOLIAGE GAIN (content.h, foliage_gain; 15 Nov): how much brighter a lit
// object's sprites are drawn than their painted colour. A lit sprite is lit
// as an upright card, which a high sun barely reaches, and Valparaiso's
// jungle read grey-green where stock's is vivid. 1 is the painting.
static float sprite_gain = 1.0f;
void object_set_sprite_gain(float gain) {
	sprite_gain = gain > 0.0f ? gain : 1.0f;
}

void object_set_hide_engines(bool hide) {
	hide_engines = hide;
}

static void object_push_tris(bool engine, tris_t tris, uint16_t texture) {
	if (capture_tris) {
		if (capture_len < capture_max) {
			capture_tris[capture_len] = tris;
			capture_tex[capture_len] = texture;
		}
		capture_len++;
		return;
	}
	if (smooth_src) {
		if (smooth_cursor < smooth_len) {
			const vec3_t *n = &smooth_src[smooth_cursor * 3];
			tris.vertices[0].normal = n[0];
			tris.vertices[1].normal = n[1];
			tris.vertices[2].normal = n[2];
		}
		smooth_cursor++;
	}
	// The cursor above has advanced either way, so a hidden cone cannot put
	// the triangles after it out of step with their normals.
	if (engine && hide_engines) {
		return;
	}
	render_push_tris(tris, texture);
	// Not under photoreal: there the emissive push is the PADS' glow
	// (render_metal_push_emissive), and an engine cone given it glowed as a
	// flat polygonal cone - the author's QA, 3 Oct.
	if (engine && !render_photoreal()) {
		render_push_emissive(tris, texture);
	}
}

void object_draw(Object *object, mat4_t *mat) {
	// Only models that opted in are lit; everything else leaves the vertex
	// normals zero, which the shader reads as unlit.
	bool lit = object->lit;
	vec3_t nrm = vec3(0, 0, 0);
	vec3_t *vertex = object->vertices;

	Prm poly = {.primitive = object->primitives};
	int primitives_len = object->primitives_len;

	smooth_src = (lit && smooth_enabled && object->smooth_normals) ? object->smooth_normals : NULL;
	smooth_cursor = 0;
	smooth_len = object->smooth_tris;
	// The sprites' grounding (scene_ground_sprites), photoreal only.
	const float *sprite_drop = render_photoreal() ? object->sprite_drop : NULL;
	int sprite_i = 0;

	if (!capture_tris) {
		render_set_model_mat(mat);
	}

	// TODO: check for PRM_SINGLE_SIDED

	for (int i = 0; i < primitives_len; i++) {
		int coord0;
		int coord1;
		int coord2;
		int coord3;
		// Every primitive struct opens with type then flag (objects_load writes
		// it through f3 for all of them), so this reads the same field
		// whichever the type turns out to be.
		bool engine = flags_is(poly.f3->flag, PRM_SHIP_ENGINE);
		switch (poly.primitive->type) {
		case PRM_TYPE_GT3:
			coord0 = poly.gt3->coords[0];
			coord1 = poly.gt3->coords[1];
			coord2 = poly.gt3->coords[2];

			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord1], vertex[coord0]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.uv = {poly.gt3->u2, poly.gt3->v2},
						.color = poly.gt3->color[2]
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.uv = {poly.gt3->u1, poly.gt3->v1},
						.color = poly.gt3->color[1]
					},
					{
						.pos = vertex[coord0],
						.normal = nrm,
						.uv = {poly.gt3->u0, poly.gt3->v0},
						.color = poly.gt3->color[0]
					},
				}
			}, poly.gt3->texture);

			poly.gt3 += 1;
			break;

		case PRM_TYPE_GT4:
			coord0 = poly.gt4->coords[0];
			coord1 = poly.gt4->coords[1];
			coord2 = poly.gt4->coords[2];
			coord3 = poly.gt4->coords[3];

			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord1], vertex[coord0]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.uv = {poly.gt4->u2, poly.gt4->v2},
						.color = poly.gt4->color[2]
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.uv = {poly.gt4->u1, poly.gt4->v1},
						.color = poly.gt4->color[1]
					},
					{
						.pos = vertex[coord0],
						.normal = nrm,
						.uv = {poly.gt4->u0, poly.gt4->v0},
						.color = poly.gt4->color[0]
					},
				}
			}, poly.gt4->texture);
			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord3], vertex[coord1]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.uv = {poly.gt4->u2, poly.gt4->v2},
						.color = poly.gt4->color[2]
					},
					{
						.pos = vertex[coord3],
						.normal = nrm,
						.uv = {poly.gt4->u3, poly.gt4->v3},
						.color = poly.gt4->color[3]
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.uv = {poly.gt4->u1, poly.gt4->v1},
						.color = poly.gt4->color[1]
					},
				}
			}, poly.gt4->texture);

			poly.gt4 += 1;
			break;

		case PRM_TYPE_FT3:
			coord0 = poly.ft3->coords[0];
			coord1 = poly.ft3->coords[1];
			coord2 = poly.ft3->coords[2];

			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord1], vertex[coord0]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.uv = {poly.ft3->u2, poly.ft3->v2},
						.color = poly.ft3->color
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.uv = {poly.ft3->u1, poly.ft3->v1},
						.color = poly.ft3->color
					},
					{
						.pos = vertex[coord0],
						.normal = nrm,
						.uv = {poly.ft3->u0, poly.ft3->v0},
						.color = poly.ft3->color
					},
				}
			}, poly.ft3->texture);

			poly.ft3 += 1;
			break;

		case PRM_TYPE_FT4:
			coord0 = poly.ft4->coords[0];
			coord1 = poly.ft4->coords[1];
			coord2 = poly.ft4->coords[2];
			coord3 = poly.ft4->coords[3];

			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord1], vertex[coord0]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.uv = {poly.ft4->u2, poly.ft4->v2},
						.color = poly.ft4->color
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.uv = {poly.ft4->u1, poly.ft4->v1},
						.color = poly.ft4->color
					},
					{
						.pos = vertex[coord0],
						.normal = nrm,
						.uv = {poly.ft4->u0, poly.ft4->v0},
						.color = poly.ft4->color
					},
				}
			}, poly.ft4->texture);
			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord3], vertex[coord1]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.uv = {poly.ft4->u2, poly.ft4->v2},
						.color = poly.ft4->color
					},
					{
						.pos = vertex[coord3],
						.normal = nrm,
						.uv = {poly.ft4->u3, poly.ft4->v3},
						.color = poly.ft4->color
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.uv = {poly.ft4->u1, poly.ft4->v1},
						.color = poly.ft4->color
					},
				}
			}, poly.ft4->texture);

			poly.ft4 += 1;
			break;

		case PRM_TYPE_G3:
			coord0 = poly.g3->coords[0];
			coord1 = poly.g3->coords[1];
			coord2 = poly.g3->coords[2];

			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord1], vertex[coord0]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.color = poly.g3->color[2]
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.color = poly.g3->color[1]
					},
					{
						.pos = vertex[coord0],
						.normal = nrm,
						.color = poly.g3->color[0]
					},
				}
			}, RENDER_NO_TEXTURE);

			poly.g3 += 1;
			break;

		case PRM_TYPE_G4:
			coord0 = poly.g4->coords[0];
			coord1 = poly.g4->coords[1];
			coord2 = poly.g4->coords[2];
			coord3 = poly.g4->coords[3];

			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord1], vertex[coord0]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.color = poly.g4->color[2]
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.color = poly.g4->color[1]
					},
					{
						.pos = vertex[coord0],
						.normal = nrm,
						.color = poly.g4->color[0]
					},
				}
			}, RENDER_NO_TEXTURE);
			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord3], vertex[coord1]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.color = poly.g4->color[2]
					},
					{
						.pos = vertex[coord3],
						.normal = nrm,
						.color = poly.g4->color[3]
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.color = poly.g4->color[1]
					},
				}
			}, RENDER_NO_TEXTURE);

			poly.g4 += 1;
			break;

		case PRM_TYPE_F3:
			coord0 = poly.f3->coords[0];
			coord1 = poly.f3->coords[1];
			coord2 = poly.f3->coords[2];

			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord1], vertex[coord0]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.color = poly.f3->color
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.color = poly.f3->color
					},
					{
						.pos = vertex[coord0],
						.normal = nrm,
						.color = poly.f3->color
					},
				}
			}, RENDER_NO_TEXTURE);

			poly.f3 += 1;
			break;

		case PRM_TYPE_F4:
			coord0 = poly.f4->coords[0];
			coord1 = poly.f4->coords[1];
			coord2 = poly.f4->coords[2];
			coord3 = poly.f4->coords[3];

			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord1], vertex[coord0]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.color = poly.f4->color
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.color = poly.f4->color
					},
					{
						.pos = vertex[coord0],
						.normal = nrm,
						.color = poly.f4->color
					},
				}
			}, RENDER_NO_TEXTURE);
			if (lit) nrm = object_face_normal(vertex[coord2], vertex[coord3], vertex[coord1]);
			object_push_tris(engine, (tris_t) {
				.vertices = {
					{
						.pos = vertex[coord2],
						.normal = nrm,
						.color = poly.f4->color
					},
					{
						.pos = vertex[coord3],
						.normal = nrm,
						.color = poly.f4->color
					},
					{
						.pos = vertex[coord1],
						.normal = nrm,
						.color = poly.f4->color
					},
				}
			}, RENDER_NO_TEXTURE);

			poly.f4 += 1;
			break;

		case PRM_TYPE_TSPR:
		case PRM_TYPE_BSPR: {
			coord0 = poly.spr->coord;
			float drop = sprite_drop ? sprite_drop[sprite_i] : 0.0f;
			sprite_i++;

			if (capture_tris || drop >= OBJECT_SPRITE_HIDDEN) {
				poly.spr += 1;
				break;
			}
			// A 1995 sprite (the cacti) has no normal, so under photoreal it
			// was drawn unlit at its painted level - fine by day, and at night
			// lit like daytime against a moonlit world (the author, 8 Oct). A lit
			// object's sprites take the scene's light instead (effect lit 2,
			// game_shade's LIT SPRITES).
			if (object->lit) {
				render_set_effect(0, 2, 0);
			}
			// FUN: a lit object's sprites - its trees, bushes, cacti - sway and
			// shake as ships pass (scene.c), about their foot.
			float fun_lean = 0.0f, fun_stretch = 1.0f;
			bool fun_sway = object->lit && scene_fun_sprite_sway(
				vec3(object->origin.x + vertex[coord0].x, object->origin.y + vertex[coord0].y + drop, object->origin.z + vertex[coord0].z),
				(float)poly.spr->height, true, &fun_lean, &fun_stretch);
			if (fun_sway) {
				render_set_sprite_sway(fun_lean, fun_stretch, false);
			}
			render_push_sprite(
				vec3(
					vertex[coord0].x,
					vertex[coord0].y + ((poly.primitive->type == PRM_TYPE_TSPR ? poly.spr->height : -poly.spr->height) >> 1) + drop,
					vertex[coord0].z
				),
				vec2i(poly.spr->width, poly.spr->height),
				(object->lit && sprite_gain != 1.0f)
					? rgba((uint8_t)min(poly.spr->color.r * sprite_gain, 255.0f), (uint8_t)min(poly.spr->color.g * sprite_gain, 255.0f),
						(uint8_t)min(poly.spr->color.b * sprite_gain, 255.0f), poly.spr->color.a)
					: poly.spr->color,
				poly.spr->texture
			);
			if (fun_sway) {
				render_set_sprite_sway(0.0f, 1.0f, false);
			}
			if (object->lit) {
				render_set_effect(0, 0, 0);
			}

			poly.spr += 1;
			break;
		}

		default:
			break;

		}
	}
	smooth_src = NULL;
}

// Load-time weld: positions that are bit-identical are one vertex, whether or
// not the PRM gave them one index. Open addressing over the float bits.
static uint32_t object_hash_pos(vec3_t p) {
	uint32_t h = 2166136261u;
	const uint8_t *b = (const uint8_t *)&p;
	for (int i = 0; i < (int)sizeof(vec3_t); i++) {
		h = (h ^ b[i]) * 16777619u;
	}
	return h;
}

int object_capture_triangles(Object *object, tris_t *out, uint16_t *textures, int max) {
	capture_tris = out;
	capture_tex = textures;
	capture_len = 0;
	capture_max = max;
	object_draw(object, NULL);
	capture_tris = NULL;
	capture_tex = NULL;
	error_if(capture_len > max, "object_capture_triangles: %s emitted %d triangles, more than %d", object->name, capture_len, max);
	return capture_len;
}

int object_smooth_normals(Object *object, float crease_degrees, float terrain_crease_degrees,
                          bool (*is_terrain)(uint16_t texture), int *histogram) {
	int max = object->primitives_len * 2;
	if (max <= 0) {
		return 0;
	}
	tris_t *tris = malloc(sizeof(tris_t) * max);
	uint16_t *tex = malloc(sizeof(uint16_t) * max);
	int n = object_capture_triangles(object, tris, tex, max);

	// Flat unit normals, exactly as object_face_normal would give them for the
	// emitted corner order, and each corner's angle as its weight: angle
	// weighting, so a long sliver triangle does not outvote the fan around it.
	vec3_t *fn = malloc(sizeof(vec3_t) * n);
	float *angle = malloc(sizeof(float) * n * 3);
	bool *terrain = malloc(sizeof(bool) * (n > 0 ? n : 1));
	for (int t = 0; t < n; t++) {
		terrain[t] = is_terrain && tex[t] != RENDER_NO_TEXTURE && is_terrain(tex[t]);
		vec3_t *v[3] = { &tris[t].vertices[0].pos, &tris[t].vertices[1].pos, &tris[t].vertices[2].pos };
		fn[t] = object_face_normal(*v[0], *v[1], *v[2]);
		for (int k = 0; k < 3; k++) {
			vec3_t e1 = vec3_sub(*v[(k + 1) % 3], *v[k]);
			vec3_t e2 = vec3_sub(*v[(k + 2) % 3], *v[k]);
			float l = vec3_len(e1) * vec3_len(e2);
			angle[t * 3 + k] = (l > 0.0f) ? acosf(clamp(vec3_dot(e1, e2) / l, -1.0f, 1.0f)) : 0.0f;
		}
	}

	// Weld, then corners per welded vertex, compressed.
	int corners = n * 3;
	int hsize = 1;
	while (hsize < corners * 2) {
		hsize <<= 1;
	}
	int *hash = malloc(sizeof(int) * hsize);
	for (int i = 0; i < hsize; i++) {
		hash[i] = -1;
	}
	int *wid = malloc(sizeof(int) * corners);
	vec3_t *upos = malloc(sizeof(vec3_t) * corners);
	int unique = 0;
	for (int c = 0; c < corners; c++) {
		vec3_t p = tris[c / 3].vertices[c % 3].pos;
		uint32_t h = object_hash_pos(p) & (hsize - 1);
		while (hash[h] != -1 && memcmp(&upos[hash[h]], &p, sizeof(vec3_t)) != 0) {
			h = (h + 1) & (hsize - 1);
		}
		if (hash[h] == -1) {
			hash[h] = unique;
			upos[unique++] = p;
		}
		wid[c] = hash[h];
	}
	int *start = calloc(unique + 1, sizeof(int));
	int *list = malloc(sizeof(int) * corners);
	for (int c = 0; c < corners; c++) {
		start[wid[c] + 1]++;
	}
	for (int u = 0; u < unique; u++) {
		start[u + 1] += start[u];
	}
	int *fill = malloc(sizeof(int) * unique);
	memcpy(fill, start, sizeof(int) * unique);
	for (int c = 0; c < corners; c++) {
		list[fill[wid[c]]++] = c;
	}

	float cos_crease = cosf(crease_degrees * M_PI / 180.0);
	float cos_terrain = cosf(terrain_crease_degrees * M_PI / 180.0);
	float cos_moved = cosf(1.0f * M_PI / 180.0);
	int moved = 0;
	object->smooth_normals = mem_bump(sizeof(vec3_t) * corners);
	object->smooth_tris = n;
	for (int c = 0; c < corners; c++) {
		int t = c / 3;
		vec3_t nt = fn[t];
		if (vec3_dot(nt, nt) == 0.0f) {
			// Degenerate: zero, which the shader reads as unlit, as before.
			object->smooth_normals[c] = nt;
			continue;
		}
		vec3_t sum = vec3(0, 0, 0);
		for (int k = start[wid[c]]; k < start[wid[c] + 1]; k++) {
			int o = list[k];
			vec3_t no = fn[o / 3];
			float d = vec3_dot(no, nt);
			if (histogram && o / 3 != t && vec3_dot(no, no) > 0.0f) {
				int b = (int)(acosf(clamp(d, -1.0f, 1.0f)) * 180.0f / M_PI / 5.0f);
				histogram[min(b, 36)]++;
			}
			if (d >= ((terrain[t] && terrain[o / 3]) ? cos_terrain : cos_crease)) {
				sum = vec3_add(sum, vec3_mulf(no, angle[o]));
			}
		}
		float l = vec3_len(sum);
		vec3_t out = (l > 0.0001f) ? vec3_mulf(sum, 1.0f / l) : nt;
		object->smooth_normals[c] = out;
		moved += vec3_dot(out, nt) < cos_moved;
	}

	free(fill);
	free(list);
	free(start);
	free(upos);
	free(wid);
	free(hash);
	free(terrain);
	free(angle);
	free(fn);
	free(tex);
	free(tris);
	return moved;
}

#undef NRM

// Every primitive is a struct laid down by mem_bump() with no padding between
// them, so the stream is walked by struct size - the same stride object_draw()
// uses through the Prm union, but covering every type the loader accepts. A
// type this table does not know would put every later stride off, so it dies
// rather than silently reading garbage as geometry.
int object_primitive_size(int16_t type) {
	switch (type) {
	case PRM_TYPE_F3:    return sizeof(F3);
	case PRM_TYPE_FT3:   return sizeof(FT3);
	case PRM_TYPE_F4:    return sizeof(F4);
	case PRM_TYPE_FT4:   return sizeof(FT4);
	case PRM_TYPE_G3:    return sizeof(G3);
	case PRM_TYPE_GT3:   return sizeof(GT3);
	case PRM_TYPE_G4:    return sizeof(G4);
	case PRM_TYPE_GT4:   return sizeof(GT4);
	case PRM_TYPE_LSF3:  return sizeof(LSF3);
	case PRM_TYPE_LSFT3: return sizeof(LSFT3);
	case PRM_TYPE_LSF4:  return sizeof(LSF4);
	case PRM_TYPE_LSFT4: return sizeof(LSFT4);
	case PRM_TYPE_LSG3:  return sizeof(LSG3);
	case PRM_TYPE_LSGT3: return sizeof(LSGT3);
	case PRM_TYPE_LSG4:  return sizeof(LSG4);
	case PRM_TYPE_LSGT4: return sizeof(LSGT4);
	case PRM_TYPE_TSPR:
	case PRM_TYPE_BSPR:  return sizeof(SPR);
	case PRM_TYPE_SPLINE: return sizeof(Spline);
	case PRM_TYPE_POINT_LIGHT: return sizeof(PointLight);
	case PRM_TYPE_SPOT_LIGHT: return sizeof(SpotLight);
	case PRM_TYPE_INFINITE_LIGHT: return sizeof(InfiniteLight);
	default:
		die("object_collect_triangles: unknown primitive type %d", type);
	}
	return 0;
}

// Triangles per global texture id, added into counts[]. Only the textured
// primitive types carry a texture, and its offset differs by type, so each is
// read through its own view of the union. Used by the content-pack work to say
// which 1995 textures a scene object actually paints with - the object's NAME
// is not enough, because a canyon billboard is rock on five faces and a poster
// on the sixth.
void object_texture_histogram(Object *object, int *counts, int max_id) {
	Prm poly = {.primitive = object->primitives};
	for (int i = 0; i < object->primitives_len; i++) {
		int16_t type = poly.primitive->type;
		int tex = -1, tris = 0;
		switch (type) {
		case PRM_TYPE_FT3:   tex = poly.ft3->texture;   tris = 1; break;
		case PRM_TYPE_GT3:   tex = poly.gt3->texture;   tris = 1; break;
		case PRM_TYPE_LSFT3: tex = poly.lsft3->texture; tris = 1; break;
		case PRM_TYPE_LSGT3: tex = poly.lsgt3->texture; tris = 1; break;
		case PRM_TYPE_FT4:   tex = poly.ft4->texture;   tris = 2; break;
		case PRM_TYPE_GT4:   tex = poly.gt4->texture;   tris = 2; break;
		case PRM_TYPE_LSFT4: tex = poly.lsft4->texture; tris = 2; break;
		case PRM_TYPE_LSGT4: tex = poly.lsgt4->texture; tris = 2; break;
		default: break;
		}
		if (tex >= 0 && tex < max_id) {
			counts[tex] += tris;
		}
		poly.ptr += object_primitive_size(type);
	}
}

// Every textured primitive (and sprite) whose texture is one of the n from
// `from` takes map[texture - from] instead: a model loaded against a whole
// texture archive, pointed at the few of its textures that were kept
// (ship.c, THE THREE-GAME MIX).
void object_remap_textures(Object *object, int from, int n, const uint16_t *map) {
	Prm poly = {.primitive = object->primitives};
	for (int i = 0; i < object->primitives_len; i++) {
		int16_t type = poly.primitive->type;
		int16_t *tex = NULL;
		switch (type) {
		case PRM_TYPE_FT3:   tex = (int16_t *)&poly.ft3->texture;   break;
		case PRM_TYPE_GT3:   tex = (int16_t *)&poly.gt3->texture;   break;
		case PRM_TYPE_LSFT3: tex = (int16_t *)&poly.lsft3->texture; break;
		case PRM_TYPE_LSGT3: tex = (int16_t *)&poly.lsgt3->texture; break;
		case PRM_TYPE_FT4:   tex = (int16_t *)&poly.ft4->texture;   break;
		case PRM_TYPE_GT4:   tex = (int16_t *)&poly.gt4->texture;   break;
		case PRM_TYPE_LSFT4: tex = (int16_t *)&poly.lsft4->texture; break;
		case PRM_TYPE_LSGT4: tex = (int16_t *)&poly.lsgt4->texture; break;
		case PRM_TYPE_TSPR: case PRM_TYPE_BSPR: tex = (int16_t *)&poly.spr->texture; break;
		default: break;
		}
		if (tex && *tex >= from && *tex < from + n) {
			*tex = (int16_t)map[*tex - from];
		}
		poly.ptr += object_primitive_size(type);
	}
}

// The same for SPRITES, which emit no triangle and so are absent from the
// histogram above - on Altima that is every tree, bush and lamp globe.
void object_sprite_histogram(Object *object, int *counts, int max_id) {
	Prm poly = {.primitive = object->primitives};
	for (int i = 0; i < object->primitives_len; i++) {
		int16_t type = poly.primitive->type;
		if ((type == PRM_TYPE_TSPR || type == PRM_TYPE_BSPR) && poly.spr->texture >= 0 && poly.spr->texture < max_id) {
			counts[poly.spr->texture]++;
		}
		poly.ptr += object_primitive_size(type);
	}
}

static int object_collect(Object *object, vec3_t *out, int max, int16_t skip_flag) {
	vec3_t *vertex = object->vertices;
	Prm poly = {.primitive = object->primitives};
	int count = 0;

	for (int i = 0; i < object->primitives_len; i++) {
		int16_t type = poly.primitive->type;
		// Every polygon type puts its coords[] straight after type and flag,
		// so the corner indices sit at the same offset for all of them.
		int16_t *coords = poly.f3->coords;
		int corners = 0;
		if (skip_flag && (poly.f3->flag & skip_flag)) {
			poly.ptr += object_primitive_size(type);
			continue;
		}
		switch (type) {
		case PRM_TYPE_F3: case PRM_TYPE_FT3: case PRM_TYPE_G3: case PRM_TYPE_GT3:
		case PRM_TYPE_LSF3: case PRM_TYPE_LSFT3: case PRM_TYPE_LSG3: case PRM_TYPE_LSGT3:
			corners = 3;
			break;
		case PRM_TYPE_F4: case PRM_TYPE_FT4: case PRM_TYPE_G4: case PRM_TYPE_GT4:
		case PRM_TYPE_LSF4: case PRM_TYPE_LSFT4: case PRM_TYPE_LSG4: case PRM_TYPE_LSGT4:
			corners = 4;
			break;
		default:
			break;
		}

		if (corners == 3) {
			if (out && count < max) {
				out[count * 3 + 0] = vertex[coords[2]];
				out[count * 3 + 1] = vertex[coords[1]];
				out[count * 3 + 2] = vertex[coords[0]];
			}
			count++;
		}
		else if (corners == 4) {
			// Same diagonal as object_draw(): (2,1,0) and (2,3,1).
			if (out && count < max) {
				out[count * 3 + 0] = vertex[coords[2]];
				out[count * 3 + 1] = vertex[coords[1]];
				out[count * 3 + 2] = vertex[coords[0]];
			}
			count++;
			if (out && count < max) {
				out[count * 3 + 0] = vertex[coords[2]];
				out[count * 3 + 1] = vertex[coords[3]];
				out[count * 3 + 2] = vertex[coords[1]];
			}
			count++;
		}

		poly.ptr += object_primitive_size(type);
	}
	return count;
}

int object_collect_triangles(Object *object, vec3_t *out, int max) {
	return object_collect(object, out, max, 0);
}

int object_collect_hull_triangles(Object *object, vec3_t *out, int max) {
	return object_collect(object, out, max, PRM_SHIP_ENGINE);
}

// What each of object_collect_hull_triangles' triangles is drawn with, in the
// same order: its texture (0xffff for a flat-coloured polygon) and its colour
// (the mean of its corners'), for the reflection trace (17 Oct). A
// light-sourced primitive the draw drops is grey.
int object_collect_hull_surfaces(Object *object, uint16_t *tex, rgba_t *col, int max) {
	Prm poly = {.primitive = object->primitives};
	int count = 0;
	for (int i = 0; i < object->primitives_len; i++) {
		int16_t type = poly.primitive->type;
		if (poly.f3->flag & PRM_SHIP_ENGINE) {
			poly.ptr += object_primitive_size(type);
			continue;
		}
		int tris = 0;
		uint16_t t = 0xffff;
		rgba_t c = rgba(128, 128, 128, 255);
		switch (type) {
		case PRM_TYPE_F3:  tris = 1; c = poly.f3->color; break;
		case PRM_TYPE_F4:  tris = 2; c = poly.f4->color; break;
		case PRM_TYPE_FT3: tris = 1; t = poly.ft3->texture; c = poly.ft3->color; break;
		case PRM_TYPE_FT4: tris = 2; t = poly.ft4->texture; c = poly.ft4->color; break;
		case PRM_TYPE_G3:
			tris = 1;
			c = rgba((poly.g3->color[0].r + poly.g3->color[1].r + poly.g3->color[2].r) / 3,
			         (poly.g3->color[0].g + poly.g3->color[1].g + poly.g3->color[2].g) / 3,
			         (poly.g3->color[0].b + poly.g3->color[1].b + poly.g3->color[2].b) / 3, 255);
			break;
		case PRM_TYPE_G4:
			tris = 2;
			c = rgba((poly.g4->color[0].r + poly.g4->color[1].r + poly.g4->color[2].r + poly.g4->color[3].r) / 4,
			         (poly.g4->color[0].g + poly.g4->color[1].g + poly.g4->color[2].g + poly.g4->color[3].g) / 4,
			         (poly.g4->color[0].b + poly.g4->color[1].b + poly.g4->color[2].b + poly.g4->color[3].b) / 4, 255);
			break;
		case PRM_TYPE_GT3:
			tris = 1;
			t = poly.gt3->texture;
			c = rgba((poly.gt3->color[0].r + poly.gt3->color[1].r + poly.gt3->color[2].r) / 3,
			         (poly.gt3->color[0].g + poly.gt3->color[1].g + poly.gt3->color[2].g) / 3,
			         (poly.gt3->color[0].b + poly.gt3->color[1].b + poly.gt3->color[2].b) / 3, 255);
			break;
		case PRM_TYPE_GT4:
			tris = 2;
			t = poly.gt4->texture;
			c = rgba((poly.gt4->color[0].r + poly.gt4->color[1].r + poly.gt4->color[2].r + poly.gt4->color[3].r) / 4,
			         (poly.gt4->color[0].g + poly.gt4->color[1].g + poly.gt4->color[2].g + poly.gt4->color[3].g) / 4,
			         (poly.gt4->color[0].b + poly.gt4->color[1].b + poly.gt4->color[2].b + poly.gt4->color[3].b) / 4, 255);
			break;
		case PRM_TYPE_LSF3: case PRM_TYPE_LSFT3: case PRM_TYPE_LSG3: case PRM_TYPE_LSGT3:
			tris = 1;
			break;
		case PRM_TYPE_LSF4: case PRM_TYPE_LSFT4: case PRM_TYPE_LSG4: case PRM_TYPE_LSGT4:
			tris = 2;
			break;
		default:
			break;
		}
		for (int k = 0; k < tris; k++) {
			if (count < max) {
				if (tex) {
					tex[count] = t;
				}
				if (col) {
					col[count] = c;
				}
			}
			count++;
		}
		poly.ptr += object_primitive_size(type);
	}
	return count;
}


// -----------------------------------------------------------------------------
// WIP3OUT MODELS (1 Nov 2026). WipEout 3's models are the WipEout 1 PRM family
// packed small, MEASURED off the author's Special Edition disc (test/extract3.py, the
// scratch parsers behind it) and verified by walking every object of every
// circuit's scene to its end:
//
//   name[16]; u8 count; u8 0; u16 BE primitives; i32 BE extent;
//   16 bytes (two pointers, two zeros);
//   SCENE: i32 BE origin[3]                                 (52 bytes in all)
//   MODEL: 3x3 BE matrix + pad; origin; matrix + pad; translation; 16 bytes
//                                                           (120 bytes)
//   TAGGED: "OBJC" before each MODEL header                 (124)
//   vertices: count + 1 of them (the byte is the LAST INDEX), in 12-byte
//     PAIRS: x0 y0 z0 z1 x1 y1 (i16 BE), the last pair's second half padding
//     when the count is odd;
//   primitives, each a u8 type and a u8 flag, then:
//     F3   : pad2, 3 u8 coords + pad, rgb + code             (12)
//     F4   : pad2, 4 coords, rgb + code                      (12)
//     FT3  : u16 BE texture, pad4, 3 uv pairs, pad2, 3 coords + pad, rgb (24)
//     FT4  : texture, pad4, 4 uv pairs, 4 coords, rgb        (24)
//     G3   : pad2, 3 coords + pad, 3 x rgb                   (20)
//     G4   : pad2, 4 coords, 4 x rgb                         (24)
//     GT3  : pad2, 3 uv pairs, texture, 3 coords + pad, 3 x rgb (28)
//     GT4  : texture, pad4, 4 uv pairs, 4 coords, 4 x rgb    (36)
//   then any number of "ANIM" blocks (a BE length, then that many bytes -
//   a little-endian script of moves, rotations and texture frames), kept on
//   the object for scene.c to step (scene_wo3_anims_load).
//
// Everything in a model is BIG-endian, as WipEout 1's are, while the track
// tables beside it are little-endian (track.c). No normals, no sprites, no
// lights in any scene of the 22 archives. A texture index past the list is
// drawn with the list's first texture rather than aborting - the things file
// shares the scene's list, which was inferred, not read.

static uint16_t wo3_texture(texture_list_t tl, uint16_t index, const char *name) {
	if (index >= tl.len) {
		static int warned = 0;
		if (warned++ < 8) {
			printf("wip3out: %.16s uses texture %d of %d\n", name, index, tl.len);
		}
		return tl.start;
	}
	return tl.start + index;
}

static rgba_t wo3_rgb(uint8_t *bytes, uint32_t *p, uint32_t len) {
	uint8_t r = get_u8(bytes, p, len);
	uint8_t g = get_u8(bytes, p, len);
	uint8_t b = get_u8(bytes, p, len);
	*p += 1; // the GPU code byte
	return rgba(r, g, b, 255);
}

Object *objects_load_wo3(char *name, texture_list_t tl, int layout) {
	uint32_t length = 0;
	uint8_t *bytes = platform_load_asset(name, &length);
	if (!bytes) {
		die("Failed to load file %s\n", name);
	}
	printf("load: %s (wip3out)\n", name);

	Object *objectList = mem_mark();
	Object *prevObject = NULL;
	uint32_t p = 0;

	while (p + 52 <= length) {
		if (layout == WO3_PRM_TAGGED) {
			error_if(memcmp(bytes + p, "OBJC", 4) != 0, "%s: no OBJC tag at %u", name, p);
			p += 4;
		}
		Object *object = mem_bump(sizeof(Object));
		if (prevObject) {
			prevObject->next = object;
		}
		prevObject = object;

		for (int i = 0; i < 16; i++) {
			object->name[i] = get_i8(bytes, &p, length);
		}
		object->mat = mat4_identity();
		int nv = get_u8(bytes, &p, length) + 1;
		p += 1;
		int np = get_u16(bytes, &p, length);
		object->extent = get_i32(bytes, &p, length);
		p += 16;
		if (layout == WO3_PRM_SCENE) {
			object->origin.x = get_i32(bytes, &p, length);
			object->origin.y = get_i32(bytes, &p, length);
			object->origin.z = get_i32(bytes, &p, length);
		}
		else {
			p += 3 * 3 * 2 + 2;
			object->origin.x = get_i32(bytes, &p, length);
			object->origin.y = get_i32(bytes, &p, length);
			object->origin.z = get_i32(bytes, &p, length);
			p += 3 * 3 * 2 + 2;
			p += 3 * 4;
			p += 16;
		}
		object->vertices_len = nv;
		object->normals_len = 0;
		object->normals = NULL;
		object->flags = 0;
		object->next = NULL;
		object->radius = 0;
		object->bound = 0;
		// The vertices come in PAIRS of 12 bytes: x0 y0 z0, then the second
		// vertex's z, x, y - MEASURED on a wall whose odd vertices came out as
		// the rotation of its even ones (two columns, five rows of height),
		// and on the pad cross, whose quads only close read this way. An odd
		// count leaves its last pair's second half as padding.
		object->vertices = mem_bump(nv * sizeof(vec3_t));
		for (int i = 0; i < nv; i += 2) {
			object->vertices[i].x = get_i16(bytes, &p, length);
			object->vertices[i].y = get_i16(bytes, &p, length);
			object->vertices[i].z = get_i16(bytes, &p, length);
			if (i + 1 < nv) {
				object->vertices[i + 1].z = get_i16(bytes, &p, length);
				object->vertices[i + 1].x = get_i16(bytes, &p, length);
				object->vertices[i + 1].y = get_i16(bytes, &p, length);
			}
			else {
				p += 6;
			}
		}
		for (int i = 0; i < nv; i++) {
			object->radius = max(object->radius, fabsf(object->vertices[i].x));
			object->radius = max(object->radius, fabsf(object->vertices[i].y));
			object->radius = max(object->radius, fabsf(object->vertices[i].z));
			object->bound = max(object->bound, vec3_len(object->vertices[i]));
		}

		object->primitives_len = np;
		object->primitives = mem_mark();
		for (int i = 0; i < np; i++) {
			Prm prm;
			int type = get_u8(bytes, &p, length);
			int flag = get_u8(bytes, &p, length);
			uint8_t c[4] = {0};
			switch (type) {
			case PRM_TYPE_F3:
				prm.ptr = mem_bump(sizeof(F3));
				p += 2;
				for (int k = 0; k < 4; k++) c[k] = get_u8(bytes, &p, length);
				prm.f3->coords[0] = c[0]; prm.f3->coords[1] = c[1]; prm.f3->coords[2] = c[2];
				prm.f3->pad1 = 0;
				prm.f3->color = wo3_rgb(bytes, &p, length);
				break;
			case PRM_TYPE_F4:
				prm.ptr = mem_bump(sizeof(F4));
				p += 2;
				for (int k = 0; k < 4; k++) prm.f4->coords[k] = get_u8(bytes, &p, length);
				prm.f4->color = wo3_rgb(bytes, &p, length);
				break;
			case PRM_TYPE_FT3:
				prm.ptr = mem_bump(sizeof(FT3));
				prm.ft3->texture = wo3_texture(tl, get_u16(bytes, &p, length), object->name);
				prm.ft3->cba = 0; prm.ft3->tsb = 0;
				p += 4;
				prm.ft3->u0 = get_u8(bytes, &p, length); prm.ft3->v0 = get_u8(bytes, &p, length);
				prm.ft3->u1 = get_u8(bytes, &p, length); prm.ft3->v1 = get_u8(bytes, &p, length);
				prm.ft3->u2 = get_u8(bytes, &p, length); prm.ft3->v2 = get_u8(bytes, &p, length);
				p += 2;
				for (int k = 0; k < 4; k++) c[k] = get_u8(bytes, &p, length);
				prm.ft3->coords[0] = c[0]; prm.ft3->coords[1] = c[1]; prm.ft3->coords[2] = c[2];
				prm.ft3->pad1 = 0;
				prm.ft3->color = wo3_rgb(bytes, &p, length);
				break;
			case PRM_TYPE_FT4:
				prm.ptr = mem_bump(sizeof(FT4));
				prm.ft4->texture = wo3_texture(tl, get_u16(bytes, &p, length), object->name);
				prm.ft4->cba = 0; prm.ft4->tsb = 0;
				p += 4;
				prm.ft4->u0 = get_u8(bytes, &p, length); prm.ft4->v0 = get_u8(bytes, &p, length);
				prm.ft4->u1 = get_u8(bytes, &p, length); prm.ft4->v1 = get_u8(bytes, &p, length);
				prm.ft4->u2 = get_u8(bytes, &p, length); prm.ft4->v2 = get_u8(bytes, &p, length);
				prm.ft4->u3 = get_u8(bytes, &p, length); prm.ft4->v3 = get_u8(bytes, &p, length);
				for (int k = 0; k < 4; k++) prm.ft4->coords[k] = get_u8(bytes, &p, length);
				prm.ft4->pad1 = 0;
				prm.ft4->color = wo3_rgb(bytes, &p, length);
				break;
			case PRM_TYPE_G3:
				prm.ptr = mem_bump(sizeof(G3));
				p += 2;
				for (int k = 0; k < 4; k++) c[k] = get_u8(bytes, &p, length);
				prm.g3->coords[0] = c[0]; prm.g3->coords[1] = c[1]; prm.g3->coords[2] = c[2];
				prm.g3->pad1 = 0;
				for (int k = 0; k < 3; k++) prm.g3->color[k] = wo3_rgb(bytes, &p, length);
				break;
			case PRM_TYPE_G4:
				prm.ptr = mem_bump(sizeof(G4));
				p += 2;
				for (int k = 0; k < 4; k++) prm.g4->coords[k] = get_u8(bytes, &p, length);
				for (int k = 0; k < 4; k++) prm.g4->color[k] = wo3_rgb(bytes, &p, length);
				break;
			case PRM_TYPE_GT3:
				prm.ptr = mem_bump(sizeof(GT3));
				p += 2;
				prm.gt3->u0 = get_u8(bytes, &p, length); prm.gt3->v0 = get_u8(bytes, &p, length);
				prm.gt3->u1 = get_u8(bytes, &p, length); prm.gt3->v1 = get_u8(bytes, &p, length);
				prm.gt3->u2 = get_u8(bytes, &p, length); prm.gt3->v2 = get_u8(bytes, &p, length);
				prm.gt3->texture = wo3_texture(tl, get_u16(bytes, &p, length), object->name);
				prm.gt3->cba = 0; prm.gt3->tsb = 0;
				for (int k = 0; k < 4; k++) c[k] = get_u8(bytes, &p, length);
				prm.gt3->coords[0] = c[0]; prm.gt3->coords[1] = c[1]; prm.gt3->coords[2] = c[2];
				prm.gt3->pad1 = 0;
				for (int k = 0; k < 3; k++) prm.gt3->color[k] = wo3_rgb(bytes, &p, length);
				break;
			case PRM_TYPE_GT4:
				prm.ptr = mem_bump(sizeof(GT4));
				prm.gt4->texture = wo3_texture(tl, get_u16(bytes, &p, length), object->name);
				prm.gt4->cba = 0; prm.gt4->tsb = 0;
				p += 4;
				prm.gt4->u0 = get_u8(bytes, &p, length); prm.gt4->v0 = get_u8(bytes, &p, length);
				prm.gt4->u1 = get_u8(bytes, &p, length); prm.gt4->v1 = get_u8(bytes, &p, length);
				prm.gt4->u2 = get_u8(bytes, &p, length); prm.gt4->v2 = get_u8(bytes, &p, length);
				prm.gt4->u3 = get_u8(bytes, &p, length); prm.gt4->v3 = get_u8(bytes, &p, length);
				for (int k = 0; k < 4; k++) prm.gt4->coords[k] = get_u8(bytes, &p, length);
				prm.gt4->pad1 = 0;
				for (int k = 0; k < 4; k++) prm.gt4->color[k] = wo3_rgb(bytes, &p, length);
				break;
			default:
				die("%s: %.16s primitive %d of %d has unknown type %d at %u\n", name, object->name, i, np, type, p - 2);
			}
			prm.f3->type = type;
			// WipEout 3's flag byte is 1 on nearly everything; only its
			// single-sided bit is this game's, and the engine bit would send
			// a hull's quads into the exhaust plume's FT3-only path. But the
			// bit is worth keeping (6 Nov): every WipEout 3 hull marks the
			// flat faces of its ONE engine with it - a quad and a triangle
			// making a pentagon at the tail (MEASURED on all eight: 12-24
			// units wide, 13-28 tall), an F4 alone on AG Systems. So it is
			// carried as PRM_ENGINE_FACE, which nothing but
			// ship_init_exhaust_plume reads: where the flame and the trail
			// leave the hull.
			prm.f3->flag = (flag & PRM_SINGLE_SIDED) | ((flag & 0x02) ? PRM_ENGINE_FACE : 0);
			// A coordinate past the vertices would read into the hunk.
			int nc = (type == PRM_TYPE_F3 || type == PRM_TYPE_FT3 || type == PRM_TYPE_G3 || type == PRM_TYPE_GT3) ? 3 : 4;
			int16_t *coords = prm.f3->coords;
			for (int k = 0; k < nc; k++) {
				error_if(coords[k] >= nv, "%s: %.16s primitive %d uses vertex %d of %d", name, object->name, i, coords[k], nv);
			}
		}
		// The scripts are kept whole for the scene to step (scene.c).
		uint32_t anim_from = p;
		while (p + 8 <= length && memcmp(bytes + p, "ANIM", 4) == 0) {
			uint32_t q = p + 4;
			uint32_t block = get_u32(bytes, &q, length);
			p = min(q + block, length);
		}
		if (p > anim_from) {
			object->anim_len = p - anim_from;
			object->anim = mem_bump(object->anim_len);
			memcpy(object->anim, bytes + anim_from, object->anim_len);
		}
	}

	mem_temp_free(bytes);
	return objectList;
}
