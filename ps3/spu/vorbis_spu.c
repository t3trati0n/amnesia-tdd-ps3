/* SPU worker: decodes whole Ogg Vorbis files from main memory to 16-bit
   big-endian interleaved PCM in main memory. The PPU sends the effective
   address of each job (see ps3/runtime/ps3_spu_vorbis.c) through the inbound
   mailbox; 0 ends the worker.

   The decoder is stb_vorbis (public domain) in push mode with a fixed arena,
   so every byte of local store is accounted for: libvorbis needed 159 KB of
   code alone and its heap grew into the stack, which hung the SPU on
   hardware. If a file needs more than the arena, the job fails cleanly and
   the PPU decodes that file itself. */
#include <stdint.h>
#include <string.h>
#include <spu_mfcio.h>
#include <sys/spu_thread.h>

#define STB_VORBIS_NO_PULLDATA_API
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_INTEGER_CONVERSION
#include "stb_vorbis.c"

typedef struct {
	uint64_t ea_in;      /* compressed data, readable 32 bytes past in_size */
	uint64_t ea_out;     /* PCM output, 128-aligned, writable 16 bytes past out_cap */
	uint32_t in_size;
	uint32_t out_cap;
	int32_t  status;     /* 0 ok, <0 error */
	uint32_t out_bytes;
	uint32_t done;       /* set to 1 last */
	uint32_t pad[25];
} job_t;                     /* 128 bytes */

static job_t job __attribute__((aligned(128)));
static uint64_t job_ea;
static uint32_t in_pos;

#define TAG 1
#define WINDOW (32 * 1024)   /* compressed bytes visible to the decoder */
#define CHUNK 8192           /* PCM bytes per output DMA */
#define ARENA (96 * 1024)    /* all of stb_vorbis's memory, setup + temp */

static unsigned char window[WINDOW] __attribute__((aligned(128)));
static unsigned char bounce[4096 + 32] __attribute__((aligned(128)));
static unsigned char outbuf[CHUNK] __attribute__((aligned(128)));
static char arena[ARENA] __attribute__((aligned(128)));
static uint32_t win_len;

static void dma_wait(void) { mfc_write_tag_mask(1 << TAG); mfc_read_tag_status_all(); }

static void finish(int32_t status, uint32_t bytes)
{
	job.status = status;
	job.out_bytes = bytes;
	job.done = 1;
	mfc_put(&job, job_ea, sizeof(job), TAG, 0, 0);
	dma_wait();
}

/* Top the window up from main memory (DMA through an aligned bounce buffer,
   since main memory and local store offsets need not match). */
static void refill(void)
{
	while (win_len < WINDOW && in_pos < job.in_size) {
		uint64_t ea = job.ea_in + in_pos;
		uint64_t base = ea & ~15ull;
		uint32_t off = (uint32_t)(ea - base);
		uint32_t take = WINDOW - win_len;
		if (take > 4096 - off) take = 4096 - off;
		if (take > job.in_size - in_pos) take = job.in_size - in_pos;
		uint32_t len = (off + take + 15) & ~15u;
		mfc_get(bounce, base, len, TAG, 0, 0);
		dma_wait();
		memcpy(window + win_len, bounce + off, take);
		win_len += take;
		in_pos += take;
	}
}

static void consume(int n)
{
	if (n <= 0) return;
	memmove(window, window + n, win_len - n);
	win_len -= n;
}

static inline int16_t to_s16(float f)
{
	int v = (int)(f * 32767.0f);
	if (v > 32767) v = 32767;
	if (v < -32768) v = -32768;
	return (int16_t)v;
}

static void run_job(void)
{
	mfc_get(&job, job_ea, sizeof(job), TAG, 0, 0);
	dma_wait();
	in_pos = 0;
	win_len = 0;
	refill();

	stb_vorbis_alloc alloc = { arena, ARENA };
	int used = 0, err = 0;
	stb_vorbis *v = stb_vorbis_open_pushdata(window, (int)win_len, &used, &err, &alloc);
	if (v == NULL) { finish(err == VORBIS_outofmem ? -3 : -1, 0); return; }
	consume(used);

	uint32_t written = 0, fill = 0;
	int32_t status = 0;
	for (;;) {
		refill();
		int channels = 0, samples = 0;
		float **out = NULL;
		int n = stb_vorbis_decode_frame_pushdata(v, window, (int)win_len, &channels, &out, &samples);
		if (n == 0 && samples == 0) {
			if (in_pos >= job.in_size || win_len == WINDOW) break; /* end of data */
			continue;
		}
		consume(n);
		for (int s = 0; s < samples && status == 0; ++s) {
			for (int c = 0; c < channels; ++c) {
				if (written + fill + 2 > job.out_cap) { status = 1; break; }
				int16_t pcm = to_s16(out[c][s]);
				memcpy(outbuf + fill, &pcm, 2);  /* SPU is big-endian */
				fill += 2;
				if (fill == CHUNK) {
					mfc_put(outbuf, job.ea_out + written, CHUNK, TAG, 0, 0);
					dma_wait();
					written += CHUNK;
					fill = 0;
				}
			}
		}
		if (status) break;  /* output full: the sample is complete */
	}
	if (stb_vorbis_get_error(v) == VORBIS_outofmem) status = -3;
	if (status == 1) status = 0;
	if (status == 0 && fill) {
		mfc_put(outbuf, job.ea_out + written, (fill + 15) & ~15u, TAG, 0, 0);
		dma_wait();
		written += fill;
	}
	stb_vorbis_close(v);
	finish(status, status == 0 ? written : 0);
}

int main(uint64_t arg0, uint64_t arg1, uint64_t arg2, uint64_t arg3)
{
	(void)arg0; (void)arg1; (void)arg2; (void)arg3;
	for (;;) {
		uint32_t ea = spu_read_in_mbox();
		if (ea == 0) break;
		job_ea = ea;
		run_job();
	}
	spu_thread_exit(0);
	return 0;
}
