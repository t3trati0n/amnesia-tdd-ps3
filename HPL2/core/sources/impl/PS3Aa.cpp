// Anti-aliasing of the finished picture on the SPUs. The GPU copies picture N
// to main memory at the end of its frame; the SPUs smooth it into video memory
// while the GPU draws frame N + 1, which then shows it. That costs the GPU a
// copy, and the picture one frame of delay.
#include "impl/RSXDevice.h"
#include "impl/RSXResources.h"
#include "system/LowLevelSystem.h"
#include "../../../../ps3/spu/aa_job.h"
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <rsx/rsx.h>
#include <sys/spu.h>

extern "C" const unsigned char ps3_aa_spu_elf[];

namespace hpl {

	static const unsigned int kAaThreads = 4;
	static const unsigned int kAaFirstLabel = 64;
	static const unsigned int kAaHostSize = 5 * 1024 * 1024;
	static const unsigned int kAaNumberAt = kAaHostSize - 384;	// then the stats and the marks

	static int glAaState = 0;	// 1 ready, -1 off
	static unsigned char* gpAaHost = NULL;
	static u32 glAaHostOffset = 0;
	static aa_setup_t gAaSetup __attribute__((aligned(128)));
	static sysSpuImage gAaImage;
	static sys_spu_group_t gAaGroup;
	static sys_spu_thread_t gvAaThreads[kAaThreads];
	static unsigned int glAaSent = 0;
	static cPS3AaShade gAaShade;
	static bool gbAaShade = false;	// for the next picture
	static bool gbAaNoShade = false, gbAaNoGlow = false;	// too slow, see AaCheckTime
	static const int kAaEdges[4] = { 0, 28, 12, 6 };
	static const float kAaShade[4] = { 0, 0.4f, 0.7f, 1.0f };
	static const float kAaGlow[4] = { 0, 1.25f, 2.5f, 4.0f };

	bool PS3AaCreate(iTexture* apOut)
	{
		if(glAaState) return glAaState > 0;
		glAaState = -1;
		// 1000: only the left half, 2000: what the anti-aliasing changed in red.
		const int lThreshold = PS3ConfigNumber("aadebug.cfg", 0);
		cTextureRSX* pOut = static_cast<cTextureRSX*>(apOut);
		const int w = pOut->GetWidth(), h = pOut->GetHeight();
		if(PS3ConfigNumber("nospufx.cfg", 0) != 0 || (w & 127) || (h & 7) ||
			(unsigned int)(w * h * 5 + w * h / 8) > kAaNumberAt ||
			(pOut->GetSurfaceOffset() & cRSXDevice::kHostOffset)) return false;

		gpAaHost = (unsigned char*)memalign(1024 * 1024, kAaHostSize);
		if(gpAaHost == NULL || gcmMapMainMemory(gpAaHost, kAaHostSize, &glAaHostOffset) != 0)
		{
			Warning("PS3: no memory for anti-aliasing\n");
			return false;	// kept: it may be mapped
		}
		memset(gpAaHost + kAaNumberAt, 0, kAaHostSize - kAaNumberAt);
		memset(&gAaSetup, 0, sizeof(gAaSetup));
		gAaSetup.ea_in = (uint32_t)(size_t)gpAaHost;
		gAaSetup.ea_out = (uint32_t)(size_t)pOut->GetSurfaceData();
		gAaSetup.ea_number = gAaSetup.ea_in + kAaNumberAt;
		gAaSetup.ea_stats = gAaSetup.ea_number + 128;
		// The picture, a quarter of that for the depth, and the bright blocks.
		gAaSetup.ea_depth = gAaSetup.ea_in + w * h * 4;
		gAaSetup.pitch_depth = w * 2;
		gAaSetup.ea_glow = gAaSetup.ea_depth + w * h;
		gAaSetup.ea_ready = gAaSetup.ea_stats + 128;
		gAaSetup.width = w;
		gAaSetup.height = h;
		gAaSetup.pitch_in = w * 4;
		gAaSetup.pitch_out = pOut->GetSurfacePitch();
		gAaSetup.threads = kAaThreads;
		gAaSetup.threshold = lThreshold;
		for(unsigned int i = 0; i < kAaThreads; ++i)
		{
			volatile uint32_t* pLabel = (volatile uint32_t*)gcmGetLabelAddress(kAaFirstLabel + i);
			*pLabel = 0;
			gAaSetup.ea_label[i] = (uint32_t)(size_t)pLabel;
		}
		__sync_synchronize();

		sysSpuInitialize(6, 0);	// may be done already
		if(sysSpuImageImport(&gAaImage, ps3_aa_spu_elf, SPU_IMAGE_PROTECT) != 0)
		{
			Warning("PS3: anti-aliasing program not loaded\n");
			return false;
		}
		sysSpuThreadGroupAttribute group = { 4 + 1, "aagr", 0, {0} };
		if(sysSpuThreadGroupCreate(&gAaGroup, kAaThreads, 120, &group) != 0)
		{
			Warning("PS3: no SPUs for anti-aliasing\n");
			return false;
		}
		bool bOk = true;
		for(unsigned int i = 0; i < kAaThreads; ++i)
		{
			sysSpuThreadAttribute attr = { "aath", 4 + 1, SPU_THREAD_ATTR_NONE };
			sysSpuThreadArgument arg = { 0, 0, 0, 0 };
			bOk = bOk && sysSpuThreadInitialize(&gvAaThreads[i], gAaGroup, i, &gAaImage, &attr, &arg) == 0;
		}
		if(bOk == false || sysSpuThreadGroupStart(gAaGroup) != 0)
		{
			sysSpuThreadGroupDestroy(gAaGroup);
			Warning("PS3: anti-aliasing did not start\n");
			return false;
		}
		for(unsigned int i = 0; i < kAaThreads; ++i)
		{
			sysSpuThreadWriteMb(gvAaThreads[i], (u32)(size_t)&gAaSetup);
			sysSpuThreadWriteMb(gvAaThreads[i], i);
		}
		Log("[ps3 aa] %dx%d on %u SPUs\n", w, h, kAaThreads);
		glAaState = 1;
		return true;
	}

	bool PS3AaRunning() { return glAaState > 0; }
	bool PS3AaGlow() { return glAaState > 0 && gbAaNoGlow == false && gvPS3Effects[ePS3Effect_Bloom] > 0; }
	bool PS3AaShadeWanted() { return glAaState > 0 && gbAaNoShade == false && gvPS3Effects[ePS3Effect_Shading] > 0; }
	bool PS3AaNeeded() { return gvPS3Effects[ePS3Effect_AntiAliasing] > 0 || PS3AaShadeWanted() || PS3AaGlow(); }
	void PS3AaShade(const cPS3AaShade& aShade)
	{
		gAaShade = aShade;
		gbAaShade = true;
	}

	// The SPUs have the time until the GPU is done with the next frame. When
	// they need so long that it would wait, go on with less.
	static void AaCheckTime(unsigned int alTicks)
	{
		static float fMs = 0;
		static int lCount = 0;
		// A choice in the menu starts anew.
		static int vBefore[ePS3Effect_LastEnum] = { -1, -1, -1 };
		if(memcmp(vBefore, gvPS3Effects, sizeof(vBefore)) != 0)
		{
			memcpy(vBefore, gvPS3Effects, sizeof(vBefore));
			Log("[ps3 aa] anti-aliasing %d, shading %d, bloom %d\n", vBefore[0], vBefore[1], vBefore[2]);
			gbAaNoShade = gbAaNoGlow = false;
			lCount = 0;
			fMs = 0;
		}
		const float fNow = alTicks / 79800.0f;
		fMs += ((fNow < 40.0f ? fNow : 40.0f) - fMs) * 0.01f;	// a stall is not a slow program
		if(++lCount < 300 || fMs < 28.0f || gbPS3EffectsChosen) return;
		const bool bShade = PS3AaShadeWanted();
		if(bShade) gbAaNoShade = true;
		else if(PS3AaGlow()) gbAaNoGlow = true;
		else return;
		lCount = 0;
		Log("[ps3 aa] %.1f ms on the SPUs: %s off\n", fMs, bShade ? "corner shading" : "glow");
	}

	// The GPU waits for the last picture that was sent.
	void PS3AaWait()
	{
		gcmContextData* pContext = cRSXDevice::Get()->GetContext();
		for(unsigned int i = 0; i < kAaThreads; ++i)
			rsxSetWaitLabel(pContext, kAaFirstLabel + i, glAaSent);
		cRSXDevice::Get()->MarkTexturesDirty();
	}

#if defined(HPL2_PS3_FRAME_DUMPS)
	static void AaWritePicture(const char* apWhat, const unsigned char* apData, unsigned int alPitch)
	{
		char sPath[128];
		snprintf(sPath, sizeof(sPath), "/dev_hdd0/data/Amnesia/shots/aa_%05u_%s.tga", glAaSent, apWhat);
		FILE* pFile = fopen(sPath, "wb");
		if(pFile == NULL) return;
		const unsigned int w = gAaSetup.width, h = gAaSetup.height;
		unsigned char vHeader[18] = { 0, 0, 2 };
		vHeader[12] = w & 255; vHeader[13] = w >> 8; vHeader[14] = h & 255; vHeader[15] = h >> 8;
		vHeader[16] = 24; vHeader[17] = 0x20;
		fwrite(vHeader, 1, 18, pFile);
		static unsigned char vRow[2048 * 3];
		for(unsigned int y = 0; y < h; ++y)
		{
			const unsigned char* pLine = apData + y * alPitch;
			for(unsigned int x = 0; x < w; ++x)
				for(int c = 0; c < 3; ++c) vRow[x * 3 + c] = pLine[x * 4 + 3 - c];
			fwrite(vRow, 1, w * 3, pFile);
		}
		fclose(pFile);
	}

	// Picture build: now and then the same picture before and after.
	static void AaWritePair()
	{
		static const unsigned int lEvery = PS3ConfigNumber("aadump.cfg", 45);
		if(glAaSent == 0 || glAaSent % lEvery) return;
		rsxFlushBuffer(cRSXDevice::Get()->GetContext());
		for(unsigned int i = 0; i < kAaThreads; ++i)
			for(int t = 0; *(volatile uint32_t*)gcmGetLabelAddress(kAaFirstLabel + i) != glAaSent; ++t)
			{
				if(t == 2000) return;
				usleep(100);
			}
		AaWritePicture("before", gpAaHost, gAaSetup.pitch_in);
		AaWritePicture("after", (const unsigned char*)(size_t)gAaSetup.ea_out, gAaSetup.pitch_out);
		// For the PC test: the depth, with its numbers.
		const aa_frame_t* pFrame = (const aa_frame_t*)(gpAaHost + kAaNumberAt);
		if(pFrame->shade <= 0) return;
		char sPath[128];
		snprintf(sPath, sizeof(sPath), "/dev_hdd0/data/Amnesia/shots/aa_%05u_depth.raw", glAaSent);
		FILE* pFile = fopen(sPath, "wb");
		if(pFile == NULL) return;
		fwrite(&pFrame->depth_scale, 4, 6, pFile);
		fwrite((const void*)(size_t)gAaSetup.ea_depth, 1, gAaSetup.width * gAaSetup.height, pFile);
		fclose(pFile);
	}
#endif

	bool PS3AaSend(iTexture* apPicture)
	{
		cRSXDevice* pDevice = cRSXDevice::Get();
		cTextureRSX* pFrom = static_cast<cTextureRSX*>(apPicture);
		if(glAaState <= 0) return false;
		if(pFrom->GetWidth() != (int)gAaSetup.width || pFrom->GetHeight() != (int)gAaSetup.height)
		{
			static unsigned int lRefused = 0;
			if((lRefused++ & 255) == 0) Log("[ps3 aa] refused a picture of %dx%d (%u so far)\n",
				pFrom->GetWidth(), pFrom->GetHeight(), lRefused);
			return false;
		}
#if defined(HPL2_PS3_FRAME_DUMPS)
		AaWritePair();
#endif
		unsigned int lNumberOffset = 0;
		aa_frame_t* pNumber = (aa_frame_t*)pDevice->AllocTransient(128, 128, &lNumberOffset);
		if(pNumber == NULL) return false;
		++glAaSent;
		aa_frame_t frame;
		memset(&frame, 0, sizeof(frame));
		frame.number = glAaSent;
		static const int lThreshold = PS3ConfigNumber("bloomfrom.cfg", 120);
		frame.threshold = lThreshold;
		frame.edges = kAaEdges[gvPS3Effects[ePS3Effect_AntiAliasing]];
		frame.glow = PS3AaGlow() ? kAaGlow[gvPS3Effects[ePS3Effect_Bloom]] : 0;
		cTextureRSX* pDepth = gbAaShade ? static_cast<cTextureRSX*>(gAaShade.mpDepth) : NULL;
		gbAaShade = false;
		if(pDepth && pDepth->GetWidth() * 2 == (int)gAaSetup.width && pDepth->GetHeight() * 2 == (int)gAaSetup.height)
		{
			frame.shade = kAaShade[gvPS3Effects[ePS3Effect_Shading]] * gAaShade.mfStrength;
			frame.depth_scale = gAaShade.mfDepthScale;
			frame.depth_bias = gAaShade.mfDepthBias;
			frame.focal = gAaShade.mfFocal;
			frame.radius = gAaShade.mfRadius;
			frame.fade_scale = gAaShade.mfFadeScale;
			frame.fade_bias = gAaShade.mfFadeBias;
		}
		memcpy(pNumber, &frame, sizeof(frame));
		__sync_synchronize();

		gcmContextData* pContext = pDevice->GetContext();
		// The old picture must be on the display, and the new one complete.
		rsxSetWaitForIdle(pContext);
		rsxSetTransferDataMode(pContext, GCM_TRANSFER_LOCAL_TO_MAIN);
		rsxSetTransferDataFormat(pContext, pFrom->GetSurfacePitch(), gAaSetup.pitch_in, gAaSetup.width * 4, gAaSetup.height, 1, 1);
		rsxSetTransferDataOffset(pContext, glAaHostOffset, pFrom->GetSurfaceOffset());
		if(frame.shade > 0)
		{
			rsxSetTransferDataFormat(pContext, pDepth->GetSurfacePitch(), gAaSetup.pitch_depth, gAaSetup.width * 2, gAaSetup.height / 2, 1, 1);
			rsxSetTransferDataOffset(pContext, glAaHostOffset + (gAaSetup.ea_depth - gAaSetup.ea_in), pDepth->GetSurfaceOffset());
		}
		rsxSetTransferDataFormat(pContext, 128, 128, 128, 1, 1, 1);
		rsxSetTransferDataOffset(pContext, glAaHostOffset + kAaNumberAt, lNumberOffset);
		for(unsigned int i = 0; i < kAaThreads; ++i) sysSpuThreadWriteMb(gvAaThreads[i], glAaSent);

		const volatile uint32_t* pStats = (const volatile uint32_t*)(gpAaHost + kAaNumberAt + 128);
		unsigned int lWorst = 0;
		for(unsigned int i = 0; i < kAaThreads; ++i) if(pStats[i * 4 + 1] > lWorst) lWorst = pStats[i * 4 + 1];
		PS3ProfAddTicks("aa on the SPUs", lWorst);
		AaCheckTime(lWorst);
		if(frame.shade > 0) PS3ProfAddTicks("aa: corner shading", pStats[2]);
		if(frame.glow > 0) PS3ProfAddTicks("aa: glow and mixing", pStats[3]);
		return true;
	}

	// Called while the PPU waits for the GPU for long: when the picture came
	// but an SPU did not answer, go on without.
	void PS3AaUnstick()
	{
		if(gpAaHost == NULL || glAaSent == 0) return;
		const uint32_t lCame = *(const volatile uint32_t*)(gpAaHost + kAaNumberAt);
		bool bMissing = false;
		for(unsigned int i = 0; i < kAaThreads; ++i)
			if(*(volatile uint32_t*)gcmGetLabelAddress(kAaFirstLabel + i) != lCame) bMissing = true;
		// The SPUs need a few milliseconds: only a picture that stays open counts.
		static uint32_t lOpen = 0;
		static unsigned long long lSince = 0;
		if(lCame == 0 || bMissing == false) { lOpen = 0; return; }
		if(lOpen != lCame) { lOpen = lCame; lSince = PS3ProfNow(); return; }
		if(PS3ProfNow() - lSince < 200000ull) return;
		if(glAaState > 0) Log("[ps3 aa] the SPUs did not answer picture %u; off from now on\n", lCame);
		glAaState = -1;
		for(unsigned int i = 0; i < kAaThreads; ++i)
			*(volatile uint32_t*)gcmGetLabelAddress(kAaFirstLabel + i) = lCame;
	}

	void PS3AaReport()
	{
		if(gpAaHost == NULL) return;
		Log("[ps3 gpu hang] pictures: sent %u, came %u, answered %u %u %u %u\n", glAaSent,
			*(const volatile uint32_t*)(gpAaHost + kAaNumberAt),
			*(volatile uint32_t*)gcmGetLabelAddress(kAaFirstLabel), *(volatile uint32_t*)gcmGetLabelAddress(kAaFirstLabel + 1),
			*(volatile uint32_t*)gcmGetLabelAddress(kAaFirstLabel + 2), *(volatile uint32_t*)gcmGetLabelAddress(kAaFirstLabel + 3));
	}

	void PS3AaShutdown()
	{
		if(glAaState <= 0) return;
		glAaState = -1;
		u32 lCause = 0, lStatus = 0;
		sysSpuThreadGroupTerminate(gAaGroup, 0);
		sysSpuThreadGroupJoin(gAaGroup, &lCause, &lStatus);
	}
}
