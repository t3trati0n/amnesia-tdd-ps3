/* PPU side of the SPU light-selection job (ps3/spu/lightsel_spu.c). */
#ifndef PS3_SPU_LIGHTSEL_H
#define PS3_SPU_LIGHTSEL_H
#include "../spu/lightsel_job.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Start a job. lights/objects/results: 128-aligned; objects and results sized
 * for nobjects rounded up to LS_CHUNK. Returns 0 if the SPU path is off. */
int ps3_lightsel_start(const ls_light_t *lights, unsigned nlights,
	const ls_object_t *objects, ls_result_t *results, unsigned nobjects);
/* Wait for the job started last. Returns 1 if its results are valid. */
int ps3_lightsel_wait(void);
/* Stop the worker (on quit). */
void ps3_lightsel_shutdown(void);
#ifdef __cplusplus
}
#endif
#endif
