/*
 * hello-rsx: phase 0 gate for the Amnesia PS3 port.
 *
 * Proves the toolchain, video output, RSX command submission, pad input,
 * the XMB exit callback and UDP network logging all work on RPCS3 and on a
 * real console. The screen cycles red, green, blue, white; each colour
 * must appear as named (this catches byte-order mistakes in the clear
 * colour). Press X to log pad state, START or the PS button menu to quit.
 *
 * Log viewer on the PC:  python3 ps3/tools/udplog.py   (port 18194)
 *
 * Copyright (C) 2026 the Amnesia PS3 port contributors. GPLv3.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <malloc.h>
#include <unistd.h>

#include <rsx/rsx.h>
#include <sysutil/video.h>
#include <sysutil/sysutil.h>
#include <io/pad.h>
#include <net/net.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define CB_SIZE    0x100000
#define HOST_SIZE  (32 * 1024 * 1024)
#define LOG_PORT   18194

static gcmContextData *g_ctx;
static u32 g_width, g_height, g_pitch;
static u32 *g_color[2];
static u32 g_color_offset[2];
static u32 *g_depth;
static u32 g_depth_offset, g_depth_pitch;
static int g_running = 1;
static int g_log_sock = -1;
static struct sockaddr_in g_log_addr;

/* ---------------------------------------------------------------- logging */

static void log_init(void)
{
	int one = 1;
	if (netInitialize() < 0)
		return;
	g_log_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (g_log_sock < 0)
		return;
	setsockopt(g_log_sock, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
	memset(&g_log_addr, 0, sizeof(g_log_addr));
	g_log_addr.sin_family = AF_INET;
	g_log_addr.sin_port = htons(LOG_PORT);
	g_log_addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);
}

static void plog(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	if (n >= (int)sizeof(buf))
		n = sizeof(buf) - 1;
	fputs(buf, stdout); /* TTY in RPCS3 */
	if (g_log_sock >= 0)
		sendto(g_log_sock, buf, n, 0, (struct sockaddr *)&g_log_addr,
		       sizeof(g_log_addr));
}

/* ------------------------------------------------------------- sysutil */

static void sysutil_cb(u64 status, u64 param, void *user)
{
	(void)param; (void)user;
	if (status == SYSUTIL_EXIT_GAME)
		g_running = 0;
}

/* ----------------------------------------------------------------- video */

static void wait_idle(void)
{
	/* Write a label from the RSX and wait for it, so the GPU is drained. */
	static u32 label_value = 1;
	rsxSetWriteBackendLabel(g_ctx, 255, label_value);
	rsxFlushBuffer(g_ctx);
	while (*(vu32 *)gcmGetLabelAddress(255) != label_value)
		usleep(30);
	label_value++;
}

static int video_init(void)
{
	videoState state;
	videoResolution res;
	videoConfiguration vcfg;
	void *host = memalign(1024 * 1024, HOST_SIZE);
	int i;

	if (!host || rsxInit(&g_ctx, CB_SIZE, HOST_SIZE, host) != 0 || !g_ctx)
		return -1;
	if (videoGetState(0, 0, &state) != 0 || state.state != 0)
		return -2;
	if (videoGetResolution(state.displayMode.resolution, &res) != 0)
		return -3;

	g_width = res.width;
	g_height = res.height;
	g_pitch = g_width * 4;

	memset(&vcfg, 0, sizeof(vcfg));
	vcfg.resolution = state.displayMode.resolution;
	vcfg.format = VIDEO_BUFFER_FORMAT_XRGB;
	vcfg.pitch = g_pitch;
	vcfg.aspect = state.displayMode.aspect;
	wait_idle();
	if (videoConfigure(0, &vcfg, NULL, 0) != 0)
		return -4;

	gcmSetFlipMode(GCM_FLIP_VSYNC);
	for (i = 0; i < 2; i++) {
		g_color[i] = (u32 *)rsxMemalign(64, g_pitch * g_height);
		if (!g_color[i])
			return -5;
		rsxAddressToOffset(g_color[i], &g_color_offset[i]);
		gcmSetDisplayBuffer(i, g_color_offset[i], g_pitch, g_width, g_height);
	}
	g_depth_pitch = g_width * 4;
	g_depth = (u32 *)rsxMemalign(64, g_depth_pitch * g_height);
	if (!g_depth)
		return -6;
	rsxAddressToOffset(g_depth, &g_depth_offset);
	gcmResetFlipStatus();
	return 0;
}

static void set_target(int buf)
{
	gcmSurface sf;
	int i;
	memset(&sf, 0, sizeof(sf));
	sf.colorFormat = GCM_SURFACE_X8R8G8B8;
	sf.colorTarget = GCM_SURFACE_TARGET_0;
	sf.colorLocation[0] = GCM_LOCATION_RSX;
	sf.colorOffset[0] = g_color_offset[buf];
	sf.colorPitch[0] = g_pitch;
	for (i = 1; i < GCM_MAX_MRT_COUNT; i++) {
		sf.colorLocation[i] = GCM_LOCATION_RSX;
		sf.colorOffset[i] = g_color_offset[buf];
		sf.colorPitch[i] = 64;
	}
	sf.depthFormat = GCM_SURFACE_ZETA_Z24S8;
	sf.depthLocation = GCM_LOCATION_RSX;
	sf.depthOffset = g_depth_offset;
	sf.depthPitch = g_depth_pitch;
	sf.type = GCM_SURFACE_TYPE_LINEAR;
	sf.antiAlias = GCM_SURFACE_CENTER_1;
	sf.width = g_width;
	sf.height = g_height;
	sf.x = 0;
	sf.y = 0;
	rsxSetSurface(g_ctx, &sf);
}

static void flip(int buf)
{
	while (gcmGetFlipStatus() != 0)
		usleep(200);
	gcmResetFlipStatus();
	gcmSetFlip(g_ctx, buf);
	rsxFlushBuffer(g_ctx);
	gcmSetWaitFlip(g_ctx);
}

/* ------------------------------------------------------------------ main */

int main(int argc, char **argv)
{
	/* XRGB clear colours: the name logged must match what is on screen. */
	static const struct { u32 rgb; const char *name; } cycle[] = {
		{ 0x00ff0000, "red" }, { 0x0000ff00, "green" },
		{ 0x000000ff, "blue" }, { 0x00ffffff, "white" },
	};
	padInfo pinfo;
	padData pdata;
	int buf = 0, frame = 0, phase = -1, rc, i;
	(void)argc; (void)argv;

	log_init();
	plog("hello-rsx: start\n");
	sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, sysutil_cb, NULL);
	ioPadInit(7);

	rc = video_init();
	if (rc != 0) {
		plog("hello-rsx: video_init failed (%d)\n", rc);
		return 1;
	}
	plog("hello-rsx: video %ux%u\n", (unsigned)g_width, (unsigned)g_height);

	while (g_running) {
		int p = (frame / 60) % 4;
		if (p != phase) {
			phase = p;
			plog("hello-rsx: frame %d, screen should be %s\n", frame, cycle[p].name);
		}

		ioPadGetInfo(&pinfo);
		for (i = 0; i < MAX_PADS; i++) {
			if (!pinfo.status[i])
				continue;
			ioPadGetData(i, &pdata);
			if (pdata.BTN_START)
				g_running = 0;
			if (pdata.BTN_CROSS)
				plog("hello-rsx: pad %d X, sticks L(%d,%d) R(%d,%d)\n", i,
				     pdata.ANA_L_H, pdata.ANA_L_V, pdata.ANA_R_H, pdata.ANA_R_V);
		}

		set_target(buf);
		rsxSetColorMask(g_ctx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G |
		                        GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
		rsxSetClearColor(g_ctx, cycle[p].rgb);
		rsxSetClearDepthStencil(g_ctx, 0xffffff00);
		rsxClearSurface(g_ctx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B |
		                       GCM_CLEAR_A | GCM_CLEAR_S | GCM_CLEAR_Z);
		flip(buf);
		buf ^= 1;
		frame++;
		sysUtilCheckCallback();
	}

	plog("hello-rsx: exit after %d frames\n", frame);
	wait_idle();
	gcmSetWaitFlip(g_ctx);
	rsxFinish(g_ctx, 1);
	ioPadEnd();
	sysUtilUnregisterCallback(SYSUTIL_EVENT_SLOT0);
	return 0;
}
