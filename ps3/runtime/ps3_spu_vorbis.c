#include "ps3_spu_vorbis.h"
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/spu.h>
#include <sys/systime.h>

extern const unsigned char ps3_vorbis_spu_elf[];

typedef struct {
	uint64_t ea_in, ea_out;
	uint32_t in_size, out_cap;
	int32_t status;
	uint32_t out_bytes, done;
	uint32_t pad[25];
} job_t;

struct ps3_spu_vorbis_task {
	job_t job;               /* first: 128-aligned */
	unsigned generation;     /* worker it was sent to */
};

/* One long-lived SPU worker takes jobs through its inbound mailbox (4 deep;
   the caller keeps at most 4 jobs in flight). */
static int g_state;          /* 0 untried, 1 ready, -1 unavailable */
static sysSpuImage g_image;
static sys_spu_group_t g_group;
static sys_spu_thread_t g_thread;
static int g_worker;         /* worker running */
static unsigned g_generation;
static unsigned g_restarts;

static int ensure_init(void)
{
	if (g_state) return g_state;
	/* Opt-in: RPCS3 (LLVM SPU recompiler) crashes when this worker starts,
	   so the SPU path only runs where this flag file exists. */
	FILE *flag = fopen("/dev_hdd0/data/Amnesia/spu.cfg", "rb");
	if (!flag) {
		printf("[ps3 spu] off (no /dev_hdd0/data/Amnesia/spu.cfg), decoding sounds on the PPU\n");
		g_state = -1;
		return g_state;
	}
	fclose(flag);
	sysSpuInitialize(6, 0);  /* may already be done; harmless */
	if (sysSpuImageImport(&g_image, ps3_vorbis_spu_elf, SPU_IMAGE_PROTECT) != 0) {
		printf("[ps3 spu] vorbis image import failed, decoding on the PPU\n");
		g_state = -1;
	} else {
		printf("[ps3 spu] vorbis decoder ready\n");
		g_state = 1;
	}
	return g_state;
}

static void stop_worker(int terminate)
{
	u32 cause = 0, status = 0;
	if (!g_worker) return;
	if (terminate) sysSpuThreadGroupTerminate(g_group, 0);
	sysSpuThreadGroupJoin(g_group, &cause, &status);
	sysSpuThreadGroupDestroy(g_group);
	g_worker = 0;
	++g_generation;          /* jobs sent to it are lost */
}

static int ensure_worker(void)
{
	if (g_worker) return 1;
	if (ensure_init() < 0 || g_restarts > 8) return 0;
	sysSpuThreadGroupAttribute gattr = { 7 + 1, "vorbisg", 0, {0} };
	sysSpuThreadAttribute tattr = { "vorbist", 7 + 1, SPU_THREAD_ATTR_NONE };
	sysSpuThreadArgument arg = { 0, 0, 0, 0 };
	if (sysSpuThreadGroupCreate(&g_group, 1, 250, &gattr) != 0) { g_state = -1; return 0; }
	if (sysSpuThreadInitialize(&g_thread, g_group, 0, &g_image, &tattr, &arg) != 0 ||
	    sysSpuThreadGroupStart(g_group) != 0) {
		sysSpuThreadGroupDestroy(g_group);
		g_state = -1;
		return 0;
	}
	++g_restarts;
	g_worker = 1;
	return 1;
}

void *ps3_spu_vorbis_alloc(size_t size)
{
	return memalign(128, (size + 32 + 127) & ~(size_t)127);
}

ps3_spu_vorbis_task *ps3_spu_vorbis_start(const void *in, size_t insize, void *out, size_t cap)
{
	if (insize > 0xffffffffu || cap > 0xffffffffu || !ensure_worker()) return NULL;
	ps3_spu_vorbis_task *t = (ps3_spu_vorbis_task *)memalign(128, sizeof(*t));
	if (!t) return NULL;
	memset(t, 0, sizeof(*t));
	t->job.ea_in = (uint64_t)(uintptr_t)in;
	t->job.ea_out = (uint64_t)(uintptr_t)out;
	t->job.in_size = (uint32_t)insize;
	t->job.out_cap = (uint32_t)cap;
	t->job.status = -99;
	t->generation = g_generation;
	__sync_synchronize();
	if (sysSpuThreadWriteMb(g_thread, (u32)(uintptr_t)&t->job) != 0) {
		free(t);
		return NULL;
	}
	return t;
}

int ps3_spu_vorbis_wait(ps3_spu_vorbis_task *t, size_t *outbytes)
{
	volatile job_t *j = &t->job;
	int waited = 0;
	while (!j->done && t->generation == g_generation) {
		if (waited > 3000) {         /* 3 s: the worker is stuck; stop using SPUs */
			printf("[ps3 spu] vorbis worker timed out; decoding on the PPU from now on\n");
			stop_worker(1);
			g_state = -1;
			break;
		}
		sysUsleep(1000);
		++waited;
	}
	__sync_synchronize();
	int ok = j->done == 1 && j->status == 0;
	if (j->done == 1 && j->status == -100) {
		printf("[ps3 spu] vorbis worker ran out of local store, restarting it\n");
		stop_worker(0);
	}
	if (!ok)
		printf("[ps3 spu] vorbis job failed (status %d)\n", (int)j->status);
	if (outbytes) *outbytes = ok ? j->out_bytes : 0;
	free(t);
	return ok ? 0 : -1;
}
