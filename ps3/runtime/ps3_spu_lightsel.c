#include "ps3_spu_lightsel.h"
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/spu.h>
#include <sys/systime.h>

extern const unsigned char ps3_lightsel_spu_elf[];

/* On, unless /dev_hdd0/data/Amnesia/spulight.cfg starts with 0. */
static int g_state;             /* 0 untried, 1 ready, -1 off */
static sysSpuImage g_image;
static sys_spu_group_t g_group;
static sys_spu_thread_t g_thread;
static ls_job_t g_job __attribute__((aligned(128)));
static int g_pending;

static int ensure_worker(void)
{
	if (g_state) return g_state > 0;
	g_state = -1;
	FILE *flag = fopen("/dev_hdd0/data/Amnesia/spulight.cfg", "rb");
	if (flag) {
		const int first = fgetc(flag);
		fclose(flag);
		if (first == '0') {
			printf("[ps3 spu] light selection on the PPU (spulight.cfg)\n");
			return 0;
		}
	}
	sysSpuInitialize(6, 0);
	if (sysSpuImageImport(&g_image, ps3_lightsel_spu_elf, SPU_IMAGE_PROTECT) != 0) {
		printf("[ps3 spu] light selection image import failed\n");
		return 0;
	}
	sysSpuThreadGroupAttribute gattr = { 8 + 1, "lightselg", 0, {0} };
	sysSpuThreadAttribute tattr = { "lightselt", 9 + 1, SPU_THREAD_ATTR_NONE };
	sysSpuThreadArgument arg = { 0, 0, 0, 0 };
	if (sysSpuThreadGroupCreate(&g_group, 1, 100, &gattr) != 0) {
		printf("[ps3 spu] light selection group create failed\n");
		return 0;
	}
	if (sysSpuThreadInitialize(&g_thread, g_group, 0, &g_image, &tattr, &arg) != 0 ||
	    sysSpuThreadGroupStart(g_group) != 0) {
		sysSpuThreadGroupDestroy(g_group);
		printf("[ps3 spu] light selection worker start failed\n");
		return 0;
	}
	printf("[ps3 spu] light selection on an SPU\n");
	g_state = 1;
	return 1;
}

int ps3_lightsel_start(const ls_light_t *lights, unsigned nlights,
	const ls_object_t *objects, ls_result_t *results, unsigned nobjects)
{
	if (g_pending || nlights > LS_MAX_LIGHTS || !ensure_worker()) return 0;
	memset(&g_job, 0, sizeof(g_job));
	g_job.ea_lights = (uint64_t)(uintptr_t)lights;
	g_job.ea_objects = (uint64_t)(uintptr_t)objects;
	g_job.ea_results = (uint64_t)(uintptr_t)results;
	g_job.nlights = nlights;
	g_job.nobjects = nobjects;
	g_job.status = -99;
	__sync_synchronize();
	if (sysSpuThreadWriteMb(g_thread, (u32)(uintptr_t)&g_job) != 0) return 0;
	g_pending = 1;
	return 1;
}

void ps3_lightsel_shutdown(void)
{
	if (g_state <= 0) return;
	u32 cause = 0, status = 0;
	sysSpuThreadGroupTerminate(g_group, 0);
	sysSpuThreadGroupJoin(g_group, &cause, &status);
	sysSpuThreadGroupDestroy(g_group);
	g_state = -1;
	g_pending = 0;
}

int ps3_lightsel_wait(void)
{
	if (!g_pending) return 0;
	volatile ls_job_t *j = &g_job;
	unsigned long spins = 0;
	while (!j->done) {
		/* Results are needed this frame: spin briefly, then yield. */
		if (++spins > 2000) sysUsleep(20);
		if (spins > 2000 + 100000) {   /* ~2 s: stuck, stop using it */
			printf("[ps3 spu] light selection worker timed out; PPU from now on\n");
			sysSpuThreadGroupTerminate(g_group, 0);
			g_state = -1;
			g_pending = 0;
			return 0;
		}
	}
	__sync_synchronize();
	g_pending = 0;
	return j->status == 0;
}
