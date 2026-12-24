/* Shared by the PPU and the SPU light-selection job (ps3/spu/lightsel_spu.c).
 * For each solid object, find the point lights whose selection sphere touches
 * the object's AABB and score them like cRendererVitaForward does:
 *   score = intensity * (0.35 * falloff(center) + 0.65 * falloff(closest)).
 * Spot lights stay on the PPU (frustum tests). */
#ifndef PS3_LIGHTSEL_JOB_H
#define PS3_LIGHTSEL_JOB_H
#include <stdint.h>

#define LS_MAX_LIGHTS 256
#define LS_MAX_CAND 30
#define LS_CHUNK 64

typedef struct {
	float px, py, pz, radius;     /* selection radius */
	float intensity;              /* selection intensity */
	uint32_t falloff;             /* eVitaForwardFalloffMode */
	uint32_t index;               /* caller's light index */
	uint32_t pad;
} ls_light_t;                     /* 32 bytes */

typedef struct {
	float minx, miny, minz, cx;
	float maxx, maxy, maxz, cy;
	float cz, pad[3];
} ls_object_t;                    /* 48 bytes */

typedef struct {
	uint16_t count;               /* candidates written */
	uint16_t overflow;            /* 1: more than LS_MAX_CAND, use the PPU */
	uint16_t light[LS_MAX_CAND];  /* caller's light index, in light order */
	float score[LS_MAX_CAND];
	uint32_t pad[2];
} ls_result_t;                    /* 4 + 60 + 120 + 8 = 192 bytes */

typedef struct {
	uint64_t ea_lights, ea_objects, ea_results;
	uint32_t nlights, nobjects;
	int32_t status;
	uint32_t done;                /* set to 1 last */
	uint32_t pad[22];
} ls_job_t;                       /* 128 bytes */

typedef char ls_light_size[(sizeof(ls_light_t) == 32) ? 1 : -1];
typedef char ls_object_size[(sizeof(ls_object_t) == 48) ? 1 : -1];
typedef char ls_result_size[(sizeof(ls_result_t) % 16 == 0) ? 1 : -1];
typedef char ls_job_size[(sizeof(ls_job_t) == 128) ? 1 : -1];
#endif
