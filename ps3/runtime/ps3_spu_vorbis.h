/* Decode Ogg Vorbis files on an SPU in the background (see ps3/spu/vorbis_spu.c). */
#ifndef PS3_SPU_VORBIS_H
#define PS3_SPU_VORBIS_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ps3_spu_vorbis_task ps3_spu_vorbis_task;

/* Allocations the SPU may DMA: 128-aligned with 32 bytes of slack. */
void *ps3_spu_vorbis_alloc(size_t size);

/* Start decoding `in` (insize bytes, from ps3_spu_vorbis_alloc) into `out`
   (cap bytes, from ps3_spu_vorbis_alloc). Both stay owned by the caller and
   must live until ps3_spu_vorbis_wait. NULL if no SPU job could start. */
ps3_spu_vorbis_task *ps3_spu_vorbis_start(const void *in, size_t insize, void *out, size_t cap);

/* Block until the job ends. Returns 0 and the decoded byte count on success. */
int ps3_spu_vorbis_wait(ps3_spu_vorbis_task *task, size_t *outbytes);
#ifdef __cplusplus
}
#endif
#endif
