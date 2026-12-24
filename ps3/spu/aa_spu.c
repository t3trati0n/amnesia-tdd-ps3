/* SPU job: anti-aliasing of the finished picture (see aa_core.h). Several of
 * these run side by side, each on its share of the tiles. The GPU copies the
 * picture to main memory, then a line with the picture's number; the result
 * goes to video memory, and a label tells the GPU that it is there. */
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include "aa_job.h"
#include "aa_core.h"
#include "fx_core.h"

#define TAG 5
#define TAG_IN 6
#define TAG_OUT 7

static aa_setup_t setup __attribute__((aligned(128)));
static volatile aa_frame_t frame __attribute__((aligned(128)));
static uint32_t word[4] __attribute__((aligned(128)));

static void dma_wait(void) { mfc_write_tag_mask(1 << TAG); mfc_read_tag_status_all(); }

static void dma_wait_for(int tag) { mfc_write_tag_mask(1 << tag); mfc_read_tag_status_all(); }

static void mark_changes(void)
{
	int x, y;
	for (y = 0; y < AA_TILE_H; ++y) {
		const uint32_t *from = (const uint32_t *)(void *)&aa_in[y + AA_HALO_Y][AA_HALO_X * 4];
		uint32_t *to = (uint32_t *)(void *)aa_out[y];
		for (x = 0; x < AA_TILE_W; ++x) if (from[x] != to[x]) to[x] = 0xffff0000u;
	}
}

/* The bright blocks of this thread's rows, then a mark for the others. */
static void send_bright(uint32_t index, uint32_t seq)
{
	const int w = setup.width, rows = setup.height / 8, pitch = w * 4;
	aa_u8 *in = &aa_in[0][0];
	int r, y;
	for (r = index; r < rows; r += setup.threads) {
		for (y = 0; y < 8; ++y)
			mfc_get(in + y * pitch, setup.ea_in + (r * 8 + y) * setup.pitch_in, pitch, TAG, 0, 0);
		dma_wait();
		fx_bright(in, pitch, w, frame.threshold, (unsigned short *)(void *)aa_out);
		mfc_put(aa_out, setup.ea_glow + r * w, w, TAG, 0, 0);	/* 8 bytes for 8 pixels */
		dma_wait();
	}
	word[0] = seq;
	mfc_putf(word, setup.ea_ready + index * 16, 16, TAG, 0, 0);
	dma_wait();
}

static void wait_bright(uint32_t seq)
{
	static volatile uint32_t ready[32] __attribute__((aligned(128)));
	for (;;) {
		unsigned int i, all = 1;
		mfc_get(ready, setup.ea_ready, 128, TAG, 0, 0);
		dma_wait();
		for (i = 0; i < setup.threads; ++i) if ((int32_t)(ready[i * 4] - seq) < 0) all = 0;
		if (all) return;
		const uint32_t from = spu_read_decrementer();
		while (from - spu_read_decrementer() < 400) {}	/* 5 us */
	}
}

static void tile_shade(int tx, int ty, int w, int h)
{
	const int left = tx / 2 - FX_HALO, top = ty / 2 - FX_HALO;
	const int x0 = left < 0 ? -left : 0, y0 = top < 0 ? -top : 0;
	const int x1 = w / 2 - left < FX_IN_W ? w / 2 - left : FX_IN_W;
	const int y1 = h / 2 - top < FX_IN_H ? h / 2 - top : FX_IN_H;
	int y;
	for (y = y0; y < y1; ++y)
		mfc_get(&fx_depth[y][x0], setup.ea_depth + (top + y) * setup.pitch_depth + (left + x0) * 4,
			(x1 - x0) * 4, TAG, 0, 0);
	dma_wait();
	fx_shade(x0, x1, y0, y1, (const aa_frame_t *)&frame);
}

static int tile_glow(int tx, int ty, int w, int h)
{
	const int left = tx / 8 - 12, top = ty / 8 - 12;
	const int x0 = left < 0 ? -left : 0, x1 = w / 8 - left < FX_GLOW_IN_W ? w / 8 - left : FX_GLOW_IN_W;
	int y;
	memset(fx_glow_in, 0, FX_GLOW_IN_H * FX_GLOW_IN_W * 8);
	for (y = 0; y < FX_GLOW_IN_H; ++y)
		if (top + y >= 0 && top + y < h / 8)
			mfc_get(fx_glow_in[y][x0], setup.ea_glow + (top + y) * w + (left + x0) * 8,
				(x1 - x0) * 8, TAG, 0, 0);
	dma_wait();
	return fx_glow((const aa_frame_t *)&frame);
}

int main(void)
{
	const uint32_t ea_setup = spu_read_in_mbox();
	const uint32_t index = spu_read_in_mbox();
	mfc_get(&setup, ea_setup, sizeof(setup), TAG, 0, 0);
	dma_wait();
	aa_init();
	fx_init();
	spu_write_decrementer(0xffffffffu);
	const int w = setup.width, h = setup.height;
	for (;;) {
		const uint32_t seq = spu_read_in_mbox();
		/* The number comes after the picture. */
		for (;;) {
			mfc_get(&frame, setup.ea_number, 128, TAG, 0, 0);
			dma_wait();
			if ((int32_t)(frame.number - seq) >= 0) break;
			const uint32_t from = spu_read_decrementer();
			while (from - spu_read_decrementer() < 1600) {}	/* 20 us */
		}
		const uint32_t start = spu_read_decrementer();
		int tile = 0, tx, ty, y;
		const int shade = frame.shade > 0, glow = frame.glow > 0;
		word[2] = word[3] = 0;
		if (glow) {
			send_bright(index, seq);
			wait_bright(seq);
			word[3] = start - spu_read_decrementer();
		}
		for (ty = 0; ty < h; ty += AA_TILE_H)
			for (tx = 0; tx < w; tx += AA_TILE_W, ++tile) {
				if (tile % setup.threads != index) continue;
				const int x0 = tx ? 0 : AA_HALO_X;
				const int x1 = tx + AA_TILE_W < w ? AA_IN_W : AA_HALO_X + AA_TILE_W;
				const int y0 = ty ? 0 : AA_HALO_Y;
				const int y1 = h - ty + AA_HALO_Y < AA_IN_H ? h - ty + AA_HALO_Y : AA_IN_H;
				/* The picture comes in, and the last tile goes out, while the
				 * effects are worked out. */
				const int t = frame.edges;
				const int mode = setup.threshold / 1000;
				const int smooth = t != 0 && !(mode == 1 && tx >= w / 2);
				static mfc_list_element_t rows[AA_IN_H] __attribute__((aligned(16)));
				const uint32_t ea = setup.ea_in + (ty - AA_HALO_Y) * setup.pitch_in + (tx - AA_HALO_X) * 4;
				if (smooth && x0 == 0 && x1 == AA_IN_W) {
					for (y = y0; y < y1; ++y) {
						rows[y].notify = 0;
						rows[y].size = AA_IN_W * 4;
						rows[y].eal = ea + y * setup.pitch_in;
					}
					mfc_getl(aa_in[y0], 0, &rows[y0], (y1 - y0) * sizeof(rows[0]), TAG_IN, 0, 0);
				} else if (smooth) {
					for (y = y0; y < y1; ++y)
						mfc_get(&aa_in[y][x0 * 4], ea + y * setup.pitch_in + x0 * 4, (x1 - x0) * 4, TAG_IN, 0, 0);
				} else {
					for (y = AA_HALO_Y; y < AA_HALO_Y + AA_TILE_H && y < y1; ++y)
						mfc_get(&aa_in[y][AA_HALO_X * 4], ea + y * setup.pitch_in + AA_HALO_X * 4, AA_TILE_W * 4, TAG_IN, 0, 0);
				}
				uint32_t t0 = spu_read_decrementer();
				if (shade) tile_shade(tx, ty, w, h);
				uint32_t t1 = spu_read_decrementer();
				const int lit = glow && tile_glow(tx, ty, w, h);
				word[2] += t0 - t1;
				word[3] += t1 - spu_read_decrementer();
				dma_wait_for(TAG_IN);
				dma_wait_for(TAG_OUT);
				/* 1000 more: only the left half, to compare.
				 * 2000 more: what changed is shown in red. */
				if (smooth) aa_tile(x0, x1, y0, y1, t);
				else for (y = 0; y < AA_TILE_H; ++y)
					memcpy(aa_out[y], &aa_in[y + AA_HALO_Y][AA_HALO_X * 4], AA_TILE_W * 4);
				if (mode == 2) mark_changes();
				if ((shade || glow) && !(mode == 1 && tx >= w / 2)) {
					t0 = spu_read_decrementer();
					fx_mix(shade, lit);
					word[3] += t0 - spu_read_decrementer();
				}
				for (y = 0; y < AA_TILE_H && ty + y < h; ++y)
					mfc_put(aa_out[y], setup.ea_out + (ty + y) * setup.pitch_out + tx * 4,
						AA_TILE_W * 4, TAG_OUT, 0, 0);
			}
		dma_wait_for(TAG_OUT);
		word[0] = seq;
		word[1] = start - spu_read_decrementer();
		mfc_put(word, setup.ea_stats + index * 16, 16, TAG, 0, 0);
		mfc_putf(word, setup.ea_label[index], 4, TAG, 0, 0);
		dma_wait();
	}
	return 0;
}
