#ifndef AA_JOB_H
#define AA_JOB_H
#include <stdint.h>
#define AA_MAX_THREADS 4
/* Same layout on the PPU and the SPU: 128 bytes, addresses below 4 GB. */
typedef struct {
	uint32_t ea_in, ea_out, ea_number, ea_stats;
	uint32_t ea_label[AA_MAX_THREADS];
	uint32_t width, height, pitch_in, pitch_out;
	uint32_t threads, threshold;
	uint32_t ea_depth, pitch_depth;	/* half the size; 24 bits of depth and 8 more */
	uint32_t ea_glow, ea_ready;	/* bright blocks; per thread the picture they are from */
	uint32_t pad[14];
} aa_setup_t;
/* Comes with every picture: 128 bytes. */
typedef struct {
	uint32_t number;
	uint32_t threshold;	/* of the glow, 0-255 */
	float shade, glow;	/* strengths; 0 = off */
	float depth_scale, depth_bias;	/* 1 / metres = depth * scale + bias */
	float focal;	/* pixels (of the half size) for 1 m at 1 m */
	float radius;	/* the same for the reach of the corner shading */
	float fade_scale, fade_bias;	/* with the distance */
	uint32_t edges;	/* threshold of the anti-aliasing; 0 = off */
	uint32_t pad[21];
} aa_frame_t;
#endif
