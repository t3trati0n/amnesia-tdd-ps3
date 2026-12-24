/* SPU job: per-object point-light candidates and scores for the forward
 * renderer (see lightsel_job.h). One long-lived worker; the PPU sends the
 * effective address of an ls_job_t through the inbound mailbox. */
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <math.h>
#include "lightsel_job.h"

#define TAG 3

static ls_job_t job __attribute__((aligned(128)));
static ls_light_t lights[LS_MAX_LIGHTS] __attribute__((aligned(128)));
static ls_object_t objs[LS_CHUNK] __attribute__((aligned(128)));
static ls_result_t res[LS_CHUNK] __attribute__((aligned(128)));

static void dma_wait(void) { mfc_write_tag_mask(1 << TAG); mfc_read_tag_status_all(); }

/* Large transfers in <=16 KB pieces (both sides 128-aligned by the caller). */
static void dma_get(void *ls, uint64_t ea, uint32_t size)
{
	char *p = (char *)ls;
	while (size) {
		uint32_t n = size > 16384 ? 16384 : size;
		mfc_get(p, ea, n, TAG, 0, 0);
		p += n; ea += n; size -= n;
	}
	dma_wait();
}

static void dma_put(void *ls, uint64_t ea, uint32_t size)
{
	char *p = (char *)ls;
	while (size) {
		uint32_t n = size > 16384 ? 16384 : size;
		mfc_put(p, ea, n, TAG, 0, 0);
		p += n; ea += n; size -= n;
	}
	dma_wait();
}

/* VitaForwardEvaluateFalloff (VitaForwardFalloffPolicy.h). */
static float falloff(uint32_t mode, float c)
{
	float start = 14.0f / 255.0f, end = 256.0f / 255.0f, scale = 1.0f;
	if (mode == 1) { start = 193.0f / 255.0f; end = 253.0f / 255.0f; }
	else if (mode == 2) { start = 245.0f / 255.0f; end = 253.0f / 255.0f; scale = 252.0f / 255.0f; }
	float p = (c - start) / (end - start);
	if (p <= 0.0f) return scale;
	if (p >= 1.0f) return 0.0f;
	return scale * (1.0f - p + 0.5f * p * (1.0f - p) * (1.0f - 2.0f * p));
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void select_object(const ls_object_t *o, ls_result_t *r, uint32_t nlights)
{
	uint32_t n = 0;
	r->overflow = 0;
	for (uint32_t i = 0; i < nlights; ++i) {
		const ls_light_t *l = &lights[i];
		const float rad = l->radius;
		if (rad <= 0.0001f) continue;
		const float qx = clampf(l->px, o->minx, o->maxx);
		const float qy = clampf(l->py, o->miny, o->maxy);
		const float qz = clampf(l->pz, o->minz, o->maxz);
		const float dx = l->px - qx, dy = l->py - qy, dz = l->pz - qz;
		const float d2 = dx * dx + dy * dy + dz * dz;
		if (d2 > rad * rad) continue;
		if (n == LS_MAX_CAND) { r->overflow = 1; break; }
		const float ex = l->px - o->cx, ey = l->py - o->cy, ez = l->pz - o->cz;
		const float rc = sqrtf(ex * ex + ey * ey + ez * ez) / rad;
		const float rq = sqrtf(d2) / rad;
		const float att = falloff(l->falloff, rc * rc) * 0.35f +
			falloff(l->falloff, rq * rq) * 0.65f;
		r->light[n] = (uint16_t)l->index;
		r->score[n] = l->intensity * att;
		++n;
	}
	r->count = (uint16_t)n;
}

int main(uint64_t speid, uint64_t argp, uint64_t envp)
{
	(void)speid; (void)argp; (void)envp;
	for (;;) {
		const uint32_t ea = spu_read_in_mbox();
		const uint64_t job_ea = ea;
		dma_get(&job, job_ea, sizeof(job));
		int32_t status = 0;
		const uint32_t nl = job.nlights, no = job.nobjects;
		if (nl > LS_MAX_LIGHTS) status = -1;
		else {
			if (nl) dma_get(lights, job.ea_lights, (nl * sizeof(ls_light_t) + 127) & ~127u);
			for (uint32_t base = 0; base < no; base += LS_CHUNK) {
				const uint32_t cnt = no - base < LS_CHUNK ? no - base : LS_CHUNK;
				/* The PPU pads both arrays to a whole chunk. */
				dma_get(objs, job.ea_objects + (uint64_t)base * sizeof(ls_object_t),
					LS_CHUNK * sizeof(ls_object_t));
				for (uint32_t i = 0; i < cnt; ++i) select_object(&objs[i], &res[i], nl);
				dma_put(res, job.ea_results + (uint64_t)base * sizeof(ls_result_t),
					LS_CHUNK * sizeof(ls_result_t));
			}
		}
		job.status = status;
		__sync_synchronize();
		job.done = 1;
		dma_put(&job, job_ea, sizeof(job));
	}
	return 0;
}
