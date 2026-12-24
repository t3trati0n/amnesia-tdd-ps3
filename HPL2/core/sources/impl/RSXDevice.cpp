/*
 * Copyright © 2026 the Amnesia PS3 port contributors.
 *
 * This file is part of the PS3 port of Amnesia: The Dark Descent, which is
 * free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version. See LICENSE for details.
 */

#include "impl/RSXDevice.h"

#include "system/LowLevelSystem.h"

#include <map>
#include <vector>
#include <unistd.h>
#include <rsx/rsx.h>
#include <sys/systime.h>
#include <sys/thread.h>
#include <lv2/process.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdio.h>
#include <string.h>
#include "system/LowLevelSystem.h"

extern "C" {
	extern const char* volatile g_ps3NewtonRing[16];
	extern volatile unsigned int g_ps3NewtonIdx;
}

namespace hpl {

	namespace
	{
		const unsigned int kFrameLabel = 254;
		const unsigned int kIdleLabel = 255;
		const unsigned int kWatchLabel = 253;

		const int kWatchRing = 48;
		char gvWatchText[kWatchRing][200];
		unsigned int gvWatchSeq[kWatchRing];
		unsigned int glWatchSeq = 0;
		bool gbWatchDumped = false;
		volatile const char* gpWatchWaiting = NULL;
		volatile unsigned int glWatchFrames = 0;
		bool gbWatchThread = false;

		unsigned long long NowUs()
		{
			u64 sec = 0, nsec = 0;
			sysGetCurrentTime(&sec, &nsec);
			return (unsigned long long)sec * 1000000ull + nsec / 1000ull;
		}

		std::map<void*, unsigned int> gmapLocalSizes;

		inline unsigned int AlignUp(unsigned int alX, unsigned int alAlign)
		{
			return (alX + alAlign - 1) & ~(alAlign - 1);
		}
	}

	cRSXDevice* cRSXDevice::mpInstance = NULL;

	//-----------------------------------------------------------------------

	cRSXDevice::cRSXDevice(_gcmCtxData* apContext)
		: mpContext(apContext), mlFrame(1), mlIdleValue(1),
		  mpRing(NULL), mlRingOffset(0), mlRingSize(0), mlSegmentSize(0),
		  mlSegmentUsed(0), mlLocalBytes(0), mpHost(NULL), mlHostSize(0), mlHostOffset(0), mlHostBytes(0),
		  mbTextureCacheDirty(true)
	{
		for(unsigned int i = 0; i < kFrameSegments; ++i) mvSegmentFrame[i] = 0;
		mpInstance = this;
	}

	cRSXDevice::~cRSXDevice()
	{
		WaitIdle();
		for(size_t i = 0; i < mvPendingFrees.size(); ++i)
			rsxFree(mvPendingFrees[i].mpPtr);
		mvPendingFrees.clear();
		if(mpRing) rsxFree(mpRing);
		if(mpInstance == this) mpInstance = NULL;
	}

	bool gbRSXWatchDraws = false;

	bool cRSXDevice::Init(unsigned int alRingSize)
	{
		if(FILE* pFlag = fopen("/dev_hdd0/data/Amnesia/rsxwatch.cfg", "rb"))
		{
			fclose(pFlag);
			gbRSXWatchDraws = true;
			Log("[ps3] per-draw GPU watch notes on (rsxwatch.cfg)\n");
		}
		*(volatile uint32_t*)gcmGetLabelAddress(kFrameLabel) = 0;
		*(volatile uint32_t*)gcmGetLabelAddress(kIdleLabel) = 0;
		*(volatile uint32_t*)gcmGetLabelAddress(kWatchLabel) = 0;

		mlSegmentSize = AlignUp(alRingSize / kFrameSegments, 1024);
		mlRingSize = mlSegmentSize * kFrameSegments;
		mpRing = (unsigned char*)rsxMemalign(1024, mlRingSize);
		if(mpRing == NULL)
		{
			Error("RSX: could not allocate the %u KiB transient ring\n", mlRingSize / 1024);
			return false;
		}
		rsxAddressToOffset(mpRing, &mlRingOffset);
		mvSegmentFrame[0] = mlFrame;
		mlSegmentUsed = 0;
		return true;
	}

	//-----------------------------------------------------------------------

	void* cRSXDevice::AllocLocal(unsigned int alSize, unsigned int alAlign, bool abReportFailure)
	{
		if(alSize == 0) alSize = 16;
		if(alAlign < 16) alAlign = 16;
		void* pPtr = rsxMemalign(alAlign, alSize);
		if(pPtr == NULL)
		{
			// Reclaim what the GPU has finished with, then wait for it to
			// finish everything before giving up.
			ReleaseRetired();
			pPtr = rsxMemalign(alAlign, alSize);
			if(pPtr == NULL)
			{
				ReleaseAllFreed();
				pPtr = rsxMemalign(alAlign, alSize);
			}
			if(pPtr == NULL)
			{
				if(abReportFailure) Error("RSX: out of local memory (%u bytes requested, %u KiB in use)\n",
					alSize, (unsigned int)(mlLocalBytes / 1024));
				return NULL;
			}
		}
		gmapLocalSizes[pPtr] = alSize;
		mlLocalBytes += alSize;
		return pPtr;
	}

	bool cRSXDevice::HasLocalRoom(unsigned int alBytes)
	{
		// Asked of the allocator itself, as free memory can lie in small pieces.
		const unsigned int kPiece = 1024 * 1024;
		std::vector<void*> vPieces;
		bool bRoom = true;
		for(unsigned int l = 0; l < alBytes && bRoom; l += kPiece)
		{
			void* pPiece = rsxMemalign(128, kPiece);
			if(pPiece) vPieces.push_back(pPiece);
			else bRoom = false;
		}
		for(size_t i = 0; i < vPieces.size(); ++i) rsxFree(vPieces[i]);
		return bRoom;
	}

	void cRSXDevice::SetHostMemory(void* apData, unsigned int alSize)
	{
		u32 lOffset = 0;
		if(rsxAddressToOffset(apData, &lOffset) != 0) return;
		mpHost = (unsigned char*)apData;
		mlHostSize = alSize - kReadBackSize;
		mlHostOffset = lOffset;
	}

	static bool gbReadBackOneLine = false;

#if defined(HPL2_PS3_FRAME_DUMPS)
	// Test builds with a gputest.cfg: every kind of copy, one after the other.
	void PS3GpuCopyTest(cRSXDevice* apDevice)
	{
		const unsigned int kSize = 1024 * 1024;
		uint32_t* pFrom = (uint32_t*)apDevice->AllocLocalForUpload(kSize, 128);
		uint32_t* pTo = (uint32_t*)apDevice->AllocLocalForUpload(kSize, 128);
		if(pFrom == NULL || pTo == NULL) { Log("[ps3 gputest] no memory\n"); return; }
		static const unsigned int vSizes[] = { 2048, 4100, 16384, 32764, 32768, 49152, 65532, 65536, 131072, 262144, 524288, 1048576 };
		uint32_t lSeed = 1;
		for(int lWay = 0; lWay < PS3ConfigNumber("gputest.cfg", 0); ++lWay)
			for(size_t s = 0; s < sizeof(vSizes) / sizeof(vSizes[0]); ++s)
			{
				const unsigned int lSize = vSizes[s], lWords = lSize / 4;
				const char* sWay = lWay == 0 ? "to main memory, rows" : lWay == 1 ? "copy in video memory, rows" : "to main memory, one line";
				Log("[ps3 gputest] %s, %u bytes...\n", sWay, lSize);
				++lSeed;
				for(unsigned int i = 0; i < lWords; ++i) pFrom[i] = i * 2654435761u + lSeed;
				__sync_synchronize();
				const unsigned long long lStart = PS3ProfNow();
				const uint32_t* pGot = NULL;
				if(lWay == 1)
				{
					const unsigned int lRows = lSize / 4096, lRest = lSize % 4096;
					const unsigned int lSrc = apDevice->GetOffset(pFrom), lDst = apDevice->GetOffset(pTo);
					gcmContextData* pContext = apDevice->GetContext();
					rsxSetTransferDataMode(pContext, GCM_TRANSFER_LOCAL_TO_LOCAL);
					if(lRows)
					{
						rsxSetTransferDataFormat(pContext, 4096, 4096, 4096, lRows, 1, 1);
						rsxSetTransferDataOffset(pContext, lDst, lSrc);
					}
					if(lRest)
					{
						rsxSetTransferDataFormat(pContext, 4096, 4096, lRest, 1, 1, 1);
						rsxSetTransferDataOffset(pContext, lDst + lRows * 4096, lSrc + lRows * 4096);
					}
					apDevice->WaitIdle();
					pGot = pTo;
				}
				else
				{
					gbReadBackOneLine = lWay == 2;
					pGot = (const uint32_t*)apDevice->ReadBack(pFrom, lSize);
					gbReadBackOneLine = false;
				}
				const unsigned int lUs = (unsigned int)(PS3ProfNow() - lStart);
				unsigned int lBad = 0;
				for(unsigned int i = 0; pGot && i < lWords; ++i) if(pGot[i] != i * 2654435761u + lSeed) ++lBad;
				Log("[ps3 gputest] %s, %u bytes: %s, %u wrong words, %u us\n", sWay, lSize, pGot ? "done" : "NO DATA", lBad, lUs);
			}
		Log("[ps3 gputest] all done\n");
		apDevice->FreeLocal(pFrom);
		apDevice->FreeLocal(pTo);
	}
#endif

	const void* cRSXDevice::ReadBack(const void* apLocal, unsigned int alSize)
	{
		if(mpHost == NULL || alSize < 2048 || alSize > kReadBackSize || (alSize & 3)) return NULL;
		const unsigned int lOffset = GetOffset(apLocal);
		if(lOffset & kHostOffset) return NULL;
		unsigned char* pDest = mpHost + mlHostSize;
		const volatile uint32_t* pFrom = (const volatile uint32_t*)apLocal;
		volatile uint32_t* pTo = (volatile uint32_t*)pDest;
		const unsigned int lLast = alSize / 4 - 1;
		const uint32_t lWantFirst = pFrom[0], lWantLast = pFrom[lLast];
		pTo[0] = ~lWantFirst;
		pTo[lLast] = ~lWantLast;
		__sync_synchronize();
		// rsxSetTransferData does the same, but never returns.
		rsxSetTransferDataMode(mpContext, GCM_TRANSFER_LOCAL_TO_MAIN);
		// In rows: a real RSX stops on one line that is too long (RPCS3 does not).
		const unsigned int lRow = 4096, lRows = alSize / lRow, lRest = alSize % lRow;
		if(gbReadBackOneLine)
		{
			rsxSetTransferDataFormat(mpContext, alSize, alSize, alSize, 1, 1, 1);
			rsxSetTransferDataOffset(mpContext, mlHostOffset + mlHostSize, lOffset);
		}
		else
		{
			if(lRows)
			{
				rsxSetTransferDataFormat(mpContext, lRow, lRow, lRow, lRows, 1, 1);
				rsxSetTransferDataOffset(mpContext, mlHostOffset + mlHostSize, lOffset);
			}
			if(lRest)
			{
				rsxSetTransferDataFormat(mpContext, lRow, lRow, lRest, 1, 1, 1);
				rsxSetTransferDataOffset(mpContext, mlHostOffset + mlHostSize + lRows * lRow, lOffset + lRows * lRow);
			}
		}
		WaitIdle();
		// The label may come before the last of the data.
		for(int i = 0; pTo[0] != lWantFirst || pTo[lLast] != lWantLast; ++i)
		{
			if(i == 100) return NULL;
			usleep(100);
		}
		return pDest;
	}

	void* cRSXDevice::AllocHost(unsigned int alSize)
	{
		alSize = AlignUp(alSize ? alSize : 16, 128);
		if(mpHost == NULL || mlHostBytes + alSize > mlHostSize) return NULL;
		// First gap that is large enough.
		unsigned int lStart = 0;
		std::map<unsigned int, unsigned int>::iterator it = mmapHostBlocks.begin();
		for(; it != mmapHostBlocks.end() && it->first - lStart < alSize; ++it)
			lStart = it->first + it->second;
		if(lStart + alSize > mlHostSize) return NULL;
		mmapHostBlocks[lStart] = alSize;
		mlHostBytes += alSize;
		return mpHost + lStart;
	}

	void* cRSXDevice::AllocGeometry(unsigned int alSize)
	{
		void* pData = NULL;
		pData = AllocLocal(alSize, 128, false);
		if(pData == NULL) pData = AllocHost(alSize);
		if(pData == NULL) Error("RSX: no memory for %u bytes of geometry\n", alSize);
		return pData;
	}

	namespace
	{
		struct cSurfaceRange { unsigned int mlStart, mlEnd; };
		std::vector<cSurfaceRange> gvSurfaceRanges;
		std::vector<void*> gvQuarantined;
		unsigned int glQuarantinedBytes = 0;
	}

	void cRSXDevice::NoteSurfaceRange(unsigned int alOffset, unsigned int alSize)
	{
		if(alSize == 0) return;
		const unsigned int lEnd = alOffset + alSize;
		for(size_t i = 0; i < gvSurfaceRanges.size(); ++i)
		{
			cSurfaceRange& r = gvSurfaceRanges[i];
			if(alOffset >= r.mlStart && lEnd <= r.mlEnd) return;
			if(alOffset <= r.mlEnd && lEnd >= r.mlStart)
			{
				if(alOffset < r.mlStart) r.mlStart = alOffset;
				if(lEnd > r.mlEnd) r.mlEnd = lEnd;
				return;
			}
		}
		cSurfaceRange r = { alOffset, lEnd };
		gvSurfaceRanges.push_back(r);
	}

	void* cRSXDevice::AllocLocalForUpload(unsigned int alSize, unsigned int alAlign)
	{
		for(int lTry = 0; lTry < 32; ++lTry)
		{
			void* pPtr = AllocLocal(alSize, alAlign, false);
			if(pPtr == NULL) return AllocHostForTexture(alSize);
			const unsigned int lStart = GetOffset(pPtr);
			const unsigned int lEnd = lStart + alSize;
			bool bOverlaps = false;
			for(size_t i = 0; i < gvSurfaceRanges.size() && !bOverlaps; ++i)
				bOverlaps = lStart < gvSurfaceRanges[i].mlEnd && lEnd > gvSurfaceRanges[i].mlStart;
			if(!bOverlaps || glQuarantinedBytes + alSize > 48u * 1024u * 1024u)
				return pPtr;
			// Keep this block out of circulation for good: it is only ever
			// returned to the allocator for render targets via the normal path
			// once the session ends.
			gvQuarantined.push_back(pPtr);
			glQuarantinedBytes += alSize;
			Log("[ps3 surf] kept %u KiB of former render-target memory away from a texture (%u KiB held)\n",
				alSize / 1024, glQuarantinedBytes / 1024);
		}
		void* pLast = AllocLocal(alSize, alAlign, false);
		return pLast ? pLast : AllocHostForTexture(alSize);
	}

	void cRSXDevice::FreeLocal(void* apPtr)
	{
		if(apPtr == NULL) return;
		cPendingFree pending;
		pending.mpPtr = apPtr;
		pending.mlFrame = mlFrame;
		mvPendingFrees.push_back(pending);
	}

	unsigned int cRSXDevice::GetOffset(const void* apPtr) const
	{
		const unsigned char* pByte = (const unsigned char*)apPtr;
		if(mpHost && pByte >= mpHost && pByte < mpHost + mlHostSize)
			return (mlHostOffset + (unsigned int)(pByte - mpHost)) | kHostOffset;
		unsigned int lOffset = 0;
		rsxAddressToOffset(const_cast<void*>(apPtr), &lOffset);
		return lOffset;
	}

	//-----------------------------------------------------------------------

	void* cRSXDevice::AllocTransient(unsigned int alSize, unsigned int alAlign, unsigned int* apOffset)
	{
		if(alAlign < 16) alAlign = 16;
		unsigned int lStart = AlignUp(mlSegmentUsed, alAlign);
		if(alSize > mlSegmentSize)
		{
			Error("RSX: transient allocation of %u bytes exceeds the ring segment\n", alSize);
			return NULL;
		}
		if(lStart + alSize > mlSegmentSize)
		{
			// The frame wrote more than a segment. Wait for the GPU to drain,
			// after which the whole ring is free, and restart this segment.
			Warning("RSX: transient ring segment full (%u KiB); stalling for the GPU\n",
				mlSegmentSize / 1024);
			WaitIdle();
			lStart = 0;
		}
		const unsigned int lSegment = mlFrame % kFrameSegments;
		const unsigned int lPos = lSegment * mlSegmentSize + lStart;
		mlSegmentUsed = lStart + alSize;
		if(apOffset) *apOffset = mlRingOffset + lPos;
		return mpRing + lPos;
	}

	//-----------------------------------------------------------------------

	void RSXWatchNote(const char* apFmt, ...)
	{
		++glWatchSeq;
		const int i = (int)(glWatchSeq % kWatchRing);
		gvWatchSeq[i] = glWatchSeq;
		va_list ap; va_start(ap, apFmt);
		vsnprintf(gvWatchText[i], sizeof(gvWatchText[i]), apFmt, ap);
		va_end(ap);
	}

	void RSXWatchLabel(void* apContext)
	{
		rsxSetWriteBackendLabel((gcmContextData*)apContext, kWatchLabel, glWatchSeq);
	}

	static const int kScopeDepth = 16;
	static const char* volatile gvScopeStack[kScopeDepth];
	static volatile int glScopeDepth = 0;
	static const char* volatile gpLastMark = "";
	// Each thread has its own thread-local storage, which r13 points to, so
	// comparing r13 tells threads apart without a system call.
	static inline size_t ThreadTag() { size_t r; __asm__ volatile("mr %0,13" : "=r"(r)); return r; }
	static size_t glMainThread = 0;
	static volatile bool gbMainThreadKnown = false;

	cPS3DrawStats gPS3DrawStats;
	bool PS3FastDraw()
	{
		static int lOn = -1;
		if(lOn < 0)
		{
			FILE* pFile = fopen("/dev_hdd0/data/Amnesia/nofastdraw.cfg", "r");
			lOn = pFile == NULL ? 1 : 0;
			if(pFile) fclose(pFile);
			Log("[ps3] skipping of repeated draw setup: %s\n", lOn ? "on" : "off (nofastdraw.cfg)");
		}
		return lOn != 0;
	}

	static bool OnMainThread()
	{
		if(!gbMainThreadKnown) return false;
		return ThreadTag() == glMainThread;
	}
	void PS3ScopePush(const char* apName)
	{
		if(!OnMainThread()) return;
		if(glScopeDepth < kScopeDepth) gvScopeStack[glScopeDepth] = apName;
		++glScopeDepth;
	}
	void PS3ScopePop()
	{
		if(!OnMainThread()) return;
		if(glScopeDepth > 0) --glScopeDepth;
	}
	void PS3Mark(const char* apWhere) { if(OnMainThread()) gpLastMark = apWhere; }

	int PS3ConfigNumber(const char* asFile, int alDefault)
	{
		const std::string sPath = std::string("/dev_hdd0/data/Amnesia/") + asFile;
		FILE* pFile = fopen(sPath.c_str(), "r");
		int lValue = alDefault;
		if(pFile)
		{
			if(fscanf(pFile, "%d", &lValue) != 1) lValue = alDefault;
			fclose(pFile);
		}
		Log("[ps3] %s: %d%s\n", asFile, lValue, pFile ? "" : " (default)");
		return lValue;
	}

	void PS3SceneSize(int& alWidth, int& alHeight)
	{
		static const int lLines = PS3ConfigNumber("scene.cfg", 720);
		if(lLines == 480) { alWidth = 848; alHeight = 480; }
		else if(lLines == 576) { alWidth = 1024; alHeight = 576; }
		else if(lLines == 720) { alWidth = 1280; alHeight = 720; }
	}

	int gvPS3Effects[ePS3Effect_LastEnum] = { 2, 2, 2 };
	bool gbPS3EffectsChosen = false;
	void PS3SetEffect(int alEffect, int alLevel)
	{
		gvPS3Effects[alEffect] = alLevel < 0 ? 0 : alLevel > 3 ? 3 : alLevel;
	}
	bool PS3DynamicScene() { static const int lLines = PS3ConfigNumber("scene.cfg", 720); return lLines == 0; }

	static int gvSceneLines[8];
	void PS3ProfSceneLines(int alLines) { ++gvSceneLines[alLines <= 480 ? 0 : alLines <= 576 ? 1 : alLines <= 648 ? 2 : 3]; }

	static float gfLastGpuMs = 0;
	float PS3LastGpuFrameMs() { return gfLastGpuMs; }

	static const unsigned int kTimeSlots = 16;	// report slots 0-15: begin/end per frame
	static const unsigned int kCountFirst = 32;
	static const unsigned int kCountMax = 1000;
	static unsigned int glTimeFrame = 0;
	struct cCountDraw { const char* mpName; int mlInsn; };
	static std::vector<cCountDraw> gvCountDraws;
	bool gbPS3GpuCounting = false;
	static gcmContextData* gpCountContext = NULL;

	void PS3GpuFrameBegin(_gcmCtxData* apContext)
	{
		gpCountContext = (gcmContextData*)apContext;
		// The slot pair about to be reused is from 8 frames ago, so finished.
		const unsigned int lSlot = (glTimeFrame % (kTimeSlots / 2)) * 2;
		if(glTimeFrame >= kTimeSlots / 2)
		{
			const unsigned long long lStart = gcmGetTimeStamp(lSlot), lEnd = gcmGetTimeStamp(lSlot + 1);
			if(lEnd > lStart && lEnd - lStart < 1000000000ull) PS3ProfAdd("GPU frame", (lEnd - lStart) / 1000);
		}
		// The game waits for the flip of the frame before last, so the third
		// last is finished.
		if(glTimeFrame >= kTimeSlots / 2)
		{
			static const float fFake = PS3ConfigNumber("fakegpu.cfg", 0); // test: ms at 576 lines
			const unsigned int lOld = ((glTimeFrame - 3) % (kTimeSlots / 2)) * 2;
			const unsigned long long lStart = gcmGetTimeStamp(lOld), lEnd = gcmGetTimeStamp(lOld + 1);
			gfLastGpuMs = lEnd > lStart && lEnd - lStart < 1000000000ull ? (lEnd - lStart) / 1000000.0f : 0;
			if(fFake > 0) gfLastGpuMs = fFake;
		}
		rsxSetTimeStamp(gpCountContext, lSlot);
	}
	void PS3GpuFrameEnd(_gcmCtxData* apContext)
	{
		gbPS3GpuCounting = false;
		if(gpCountContext == NULL) return;
		rsxSetTimeStamp((gcmContextData*)apContext, (glTimeFrame % (kTimeSlots / 2)) * 2 + 1);
		++glTimeFrame;
	}

	static void CountMethod(unsigned int alMethod, unsigned int alValue)
	{
		// The library has no call for these two.
		if(gpCountContext->current + 2 > gpCountContext->end) return;
		gpCountContext->current[0] = (1 << 18) | alMethod;
		gpCountContext->current[1] = alValue;
		gpCountContext->current += 2;
	}
	void PS3GpuCountBegin()
	{
		if(gpCountContext == NULL) return;
		gvCountDraws.clear();
		gbPS3GpuCounting = true;
		rsxFlushBuffer(gpCountContext);
		CountMethod(0x17cc, 1);	// count pixels that pass the depth test
		CountMethod(0x17c8, 1);	// from zero
	}
	// After the census slots; the last mark of a set is written twice, the
	// second time to a slot whose time says that the set is complete.
	static const unsigned int kMarkFirst = kCountFirst + kCountMax + 8;
	static unsigned long long gvMarkTime[4];
	void PS3PixelMark(unsigned int alSet, unsigned int alMark, bool abLast)
	{
		if(gpCountContext == NULL) return;
		const unsigned int lSlot = kMarkFirst + alSet * (kPS3PixelMarks + 1);
		if(alMark == 0)
		{
			gvMarkTime[alSet] = gcmGetTimeStamp(lSlot + kPS3PixelMarks);
			rsxFlushBuffer(gpCountContext);
			CountMethod(0x17cc, 1);	// count pixels that pass the depth test
		}
		rsxSetReport(gpCountContext, GCM_ZPASS_PIXEL_CNT, lSlot + alMark);
		if(abLast) rsxSetReport(gpCountContext, GCM_ZPASS_PIXEL_CNT, lSlot + kPS3PixelMarks);
	}
	bool PS3PixelMarksReady(unsigned int alSet)
	{
		return gcmGetTimeStamp(kMarkFirst + alSet * (kPS3PixelMarks + 1) + kPS3PixelMarks) != gvMarkTime[alSet];
	}
	unsigned int PS3PixelMarkValue(unsigned int alSet, unsigned int alMark)
	{
		return gcmGetReport(GCM_ZPASS_PIXEL_CNT, kMarkFirst + alSet * (kPS3PixelMarks + 1) + alMark);
	}

	void PS3GpuCountDraw(const char* asProgram, int alInstructions)
	{
		if(gpCountContext == NULL || gvCountDraws.size() >= kCountMax) return;
		rsxSetReport(gpCountContext, GCM_ZPASS_PIXEL_CNT, kCountFirst + gvCountDraws.size());
		cCountDraw draw = { asProgram, alInstructions };
		gvCountDraws.push_back(draw);
	}
	void PS3GpuCountLog()
	{
		// Pixels and shader work of every draw of the counted frame, by
		// fragment program, heaviest first.
		if(gvCountDraws.empty()) return;
		struct cTotal { const char* mpName; int mlInsn, mlDraws; unsigned long long mlPixels; };
		std::vector<cTotal> vTotals;
		unsigned int lLast = 0;
		double fPixels = 0, fWork = 0;
		for(size_t i = 0; i < gvCountDraws.size(); ++i)
		{
			const unsigned int lNow = gcmGetReport(GCM_ZPASS_PIXEL_CNT, kCountFirst + i);
			const unsigned int lDraw = lNow - lLast;
			lLast = lNow;
			size_t t = 0;
			while(t < vTotals.size() && strcmp(vTotals[t].mpName, gvCountDraws[i].mpName)) ++t;
			if(t == vTotals.size())
			{
				cTotal total = { gvCountDraws[i].mpName, gvCountDraws[i].mlInsn, 0, 0 };
				vTotals.push_back(total);
			}
			vTotals[t].mlDraws++;
			vTotals[t].mlPixels += lDraw;
			fPixels += lDraw;
			fWork += (double)lDraw * gvCountDraws[i].mlInsn;
		}
		Log("[ps3 census] previous census: GPU shaded %.0fk pixels, %.1fM shader instructions in %d draws\n",
			fPixels / 1000.0, fWork / 1000000.0, (int)gvCountDraws.size());
		for(int n = 0; n < 12 && vTotals.empty() == false; ++n)
		{
			size_t lBest = 0;
			for(size_t t = 1; t < vTotals.size(); ++t)
				if(vTotals[t].mlPixels * vTotals[t].mlInsn > vTotals[lBest].mlPixels * vTotals[lBest].mlInsn) lBest = t;
			const cTotal& best = vTotals[lBest];
			Log("[ps3 census]   gpu %-12s %4d draws %7.1fk pixels x %3d = %6.1fM\n", best.mpName, best.mlDraws,
				best.mlPixels / 1000.0, best.mlInsn, best.mlPixels * best.mlInsn / 1000000.0);
			vTotals.erase(vTotals.begin() + lBest);
		}
		gvCountDraws.clear();
	}

	static void LogNewtonTrail()
	{
		const unsigned int lIdx = g_ps3NewtonIdx;
		if(lIdx == 0) return;
		char sTrail[1024]; sTrail[0] = 0;
		for(int i = 1; i <= 16 && (unsigned int)i <= lIdx; ++i)
		{
			const char* pName = g_ps3NewtonRing[(lIdx - i) & 15];
			if(i > 1) strncat(sTrail, " < ", sizeof(sTrail) - strlen(sTrail) - 1);
			strncat(sTrail, pName ? pName : "?", sizeof(sTrail) - strlen(sTrail) - 1);
		}
		Log("[ps3 hang] newton calls %u, latest first: %s\n", lIdx, sTrail);
	}

	static const char* volatile gpProgress = "";
	static volatile int glProgress = 0;
	void PS3Progress(const char* apWhat, int alStep) { gpProgress = apWhat; glProgress = alStep; }

	static void LogBreadcrumbs(int alSeconds)
	{
		Log("[ps3 hang] progress: %s %d\n", gpProgress, glProgress);
		char sStack[512]; sStack[0] = 0;
		const int lDepth = glScopeDepth;
		for(int i = 0; i < lDepth && i < kScopeDepth; ++i)
		{
			if(i) strncat(sStack, " > ", sizeof(sStack) - strlen(sStack) - 1);
			strncat(sStack, gvScopeStack[i] ? gvScopeStack[i] : "?", sizeof(sStack) - strlen(sStack) - 1);
		}
		Log("[ps3 hang] after %d s: main thread inside [%s], last mark '%s'\n", alSeconds,
			lDepth ? sStack : "no scope", gpLastMark ? gpLastMark : "");
		LogNewtonTrail();
	}

	static int glAutotestSeconds = -1;
	static bool gbAutotestDirect = false;
	static char gsAutotestMap[128] = "";
	static char gsAutotestPos[128] = "";
	static int glAutotestChangeAfter = 0;
	static char gsAutotestNextMap[128] = "";
	static char gsAutotestNextPos[128] = "";
	static void ReadAutotest()
	{
		if(glAutotestSeconds >= 0) return;
		glAutotestSeconds = 0;
		FILE* pFile = fopen("/dev_hdd0/data/Amnesia/autotest.cfg", "r");
		if(pFile == NULL) return;
		int lSeconds = 0, lDirect = 0;
		char sToken[64]; sToken[0] = 0;
		if(fscanf(pFile, "%d %d %63s %127s %127s %d %127s %127s", &lSeconds, &lDirect, sToken,
				  gsAutotestMap, gsAutotestPos, &glAutotestChangeAfter, gsAutotestNextMap, gsAutotestNextPos) >= 1)
		{
			glAutotestSeconds = lSeconds > 0 ? lSeconds : 0;
			gbAutotestDirect = lDirect != 0;
		}
		fclose(pFile);
		Log("[ps3 autotest] run %s: quit after %d s, direct start %d\n", sToken, glAutotestSeconds, (int)gbAutotestDirect);
	}
	// tour.cfg: seconds per place, most places per map, then map files. Visits
	// every map and turns around at its start positions.
	static std::vector<std::string> gvTourMaps;
	static float gfTourSeconds = 0;
	static int glTourPlaces = 0;
	static void ReadTour()
	{
		static bool bRead = false;
		if(bRead) return;
		bRead = true;
		FILE* pFile = fopen("/dev_hdd0/data/Amnesia/tour.cfg", "r");
		if(pFile == NULL) return;
		char sMap[128];
		if(fscanf(pFile, "%f %d", &gfTourSeconds, &glTourPlaces) == 2)
			while(fscanf(pFile, "%127s", sMap) == 1) gvTourMaps.push_back(sMap);
		fclose(pFile);
	}
	const char* PS3TourMap(int alIdx)
	{
		ReadTour();
		return alIdx < (int)gvTourMaps.size() ? gvTourMaps[alIdx].c_str() : "";
	}
	float PS3TourSeconds() { ReadTour(); return gfTourSeconds; }
	int PS3TourPlaces() { ReadTour(); return glTourPlaces; }

	int PS3AutotestSeconds() { ReadAutotest(); return glAutotestSeconds; }
	bool PS3TestNoSaves()
	{
		static const bool bNone = PS3AutotestSeconds() > 0 && PS3ConfigNumber("testsaves.cfg", 0) == 0;
		return bNone;
	}
	bool PS3AutotestDirect() { ReadAutotest(); return gbAutotestDirect; }
	const char* PS3AutotestMap() { ReadAutotest(); return gbAutotestDirect ? gsAutotestMap : ""; }
	const char* PS3AutotestStartPos() { ReadAutotest(); return gbAutotestDirect ? gsAutotestPos : ""; }
	int PS3AutotestChangeAfter() { ReadAutotest(); return gbAutotestDirect && gsAutotestNextMap[0] ? glAutotestChangeAfter : 0; }
	const char* PS3AutotestNextMap() { ReadAutotest(); return gsAutotestNextMap; }
	const char* PS3AutotestNextPos() { ReadAutotest(); return gsAutotestNextPos; }

	void PS3TourDone();
	static void QuitToXmb(const char* apWhy)
	{
		static volatile bool bQuitting = false;
		if(bQuitting) for(;;) sysSleep(10);
		bQuitting = true;
#if defined(HPL2_PS3_FRAME_DUMPS)
		// Test builds: with a waitnext.cfg, stay for that many seconds until
		// go.txt names the program to start next.
		const int lWait = PS3AutotestSeconds() > 0 ? PS3ConfigNumber("waitnext.cfg", 0) : 0;
		if(lWait > 0) Log("[ps3 quit] %s; waiting for the next test\n", apWhy);
		for(int i = 0; i < lWait; i += 2)
		{
			const char* sGo = "/dev_hdd0/data/Amnesia/go.txt";
			FILE* pFile = fopen(sGo, "r");
			static char sNext[256];
			const bool bGo = pFile && fscanf(pFile, "%255s", sNext) == 1;
			if(pFile) fclose(pFile);
			if(bGo)
			{
				remove(sGo);
				Log("[ps3 quit] starting %s\n", sNext);
				sysSleep(1);
				sysProcessExitSpawn2(sNext, NULL, NULL, NULL, 0, 1001, 0x70);
			}
			sysSleep(2);
		}
#endif
		Log("[ps3 quit] %s; exiting to the XMB\n", apWhy);
		sysSleep(1);
		sysProcessExit(0);
	}

	void PS3TourDone() { QuitToXmb("tour is done"); }

	static void WatchThread(void*)
	{
		if(ThreadTag() == glMainThread) Log("[ps3] WARNING: threads share r13, breadcrumbs are unreliable\n");
		const int lAutotest = PS3AutotestSeconds();
		int lTicks = 0;
		unsigned int lLastFrames = glWatchFrames;
		int lStill = 0;
		for(;;)
		{
			sysSleep(2);
			++lTicks;
			if(lAutotest > 0 && lTicks * 2 >= lAutotest) QuitToXmb("autotest time is up");
			if(glWatchFrames != lLastFrames) { lLastFrames = glWatchFrames; lStill = 0; continue; }
			if(++lStill == 5 && lLastFrames > 0)
			{
				const char* pWhere = (const char*)gpWatchWaiting;
				Log("[ps3 hang] no frame for 10 s after frame %u; main thread is %s%s\n", lLastFrames,
					pWhere ? "waiting for the GPU in " : "not waiting for the GPU (CPU-side hang)", pWhere ? pWhere : "");
				const unsigned int lDone = *(volatile uint32_t*)gcmGetLabelAddress(kWatchLabel);
				Log("[ps3 hang] GPU finished op %u of %u queued\n", lDone, glWatchSeq);
			}
			if(lLastFrames > 0 && (lStill == 5 || lStill == 8 || (lStill % 10) == 0))
				LogBreadcrumbs(lStill * 2);
			if(lLastFrames > 0 && lStill >= 45) QuitToXmb("no frame for 90 s");
		}
	}

	void RSXWatchWaitDone() { gpWatchWaiting = NULL; }

	namespace
	{
		// Times are in timebase ticks.
		struct cProfBucket { const char* mpName; unsigned long long mlUs; unsigned long long mlMax; unsigned long long mlFrameUs; };
		cProfBucket gvProf[64];
		int glProfBuckets = 0;
		unsigned int glProfFrames = 0;
		unsigned long long glProfFrameStart = 0, glProfFrameTotal = 0, glProfFrameMax = 0;
	}

	extern "C" volatile unsigned long long ps3al_mix_us;

	unsigned long long PS3ProfNow() { return NowUs(); }

	static double TicksPerMs()
	{
		static double fTicks = 0;
		if(fTicks == 0) fTicks = (double)sysGetTimebaseFrequency() / 1000.0;
		return fTicks;
	}

	void PS3ProfAdd(const char* apName, unsigned long long alMicroSec)
	{
		PS3ProfAddTicks(apName, (unsigned long long)(alMicroSec * TicksPerMs() / 1000.0));
	}

	void PS3ProfAddTicks(const char* apName, unsigned long long alMicroSec)
	{
		// Names are literals, so the pointer nearly always finds the bucket.
		struct cAlias { const char* mpName; int mlBucket; };
		static cAlias vAliases[256];
		cAlias& alias = vAliases[((size_t)apName ^ ((size_t)apName >> 8)) & 255];
		const cAlias found = alias;
		if(found.mpName == apName) { gvProf[found.mlBucket].mlFrameUs += alMicroSec; return; }

		int i = 0;
		for(; i < glProfBuckets; ++i) if(strcmp(gvProf[i].mpName, apName) == 0) break;
		if(i == glProfBuckets)
		{
			if(glProfBuckets == 64) return;
			gvProf[i].mpName = strdup(apName); gvProf[i].mlUs = 0; gvProf[i].mlMax = 0; gvProf[i].mlFrameUs = 0;
			++glProfBuckets;
		}
		alias.mpName = NULL; alias.mlBucket = i; alias.mpName = apName;
		gvProf[i].mlFrameUs += alMicroSec;
	}

	// Slow frames are noted in memory and logged with the next report: writing
	// the log is itself slow on the HDD.
	static std::string gsSpikes, gsSpikeNotes;
	static int glSpikes = 0;

	void PS3SpikeNote(const char* apWhat, const char* apName, unsigned long long alTicks)
	{
		const double fMs = alTicks / TicksPerMs();
		if(fMs < 4 || gsSpikeNotes.size() > 300) return;
		char sText[160];
		snprintf(sText, sizeof(sText), " [%s%.100s %.0f]", apWhat, apName, fMs);
		gsSpikeNotes += sText;
	}

	static unsigned int gvShownFor[5]; // frames by how many refreshes they stayed on screen

	void PS3ProfShownFor(unsigned int alRefreshes)
	{
		++gvShownFor[alRefreshes < 4 ? alRefreshes : 4];
	}

	static void NoteSpike(unsigned long long alFrameUs)
	{
		++glSpikes;
		if(gsSpikes.size() > 6000) return;
		char sText[160];
		snprintf(sText, sizeof(sText), "[ps3 spike] frame %u: %.0f ms:", glProfFrames, alFrameUs / 1000.0);
		gsSpikes += sText;
		bool vUsed[64] = { false };
		for(int k = 0; k < 6; ++k)
		{
			int lBest = -1;
			for(int i = 0; i < glProfBuckets; ++i)
				if(!vUsed[i] && (lBest < 0 || gvProf[i].mlFrameUs > gvProf[lBest].mlFrameUs)) lBest = i;
			if(lBest < 0 || gvProf[lBest].mlFrameUs < 4 * TicksPerMs()) break;
			vUsed[lBest] = true;
			const char* pName = gvProf[lBest].mpName;
			while(*pName == ' ') ++pName;
			snprintf(sText, sizeof(sText), "%s %s %.0f", k ? "," : "", pName, gvProf[lBest].mlFrameUs / TicksPerMs());
			gsSpikes += sText;
		}
		gsSpikes += gsSpikeNotes + "\n";
	}

	void PS3ProfFrame()
	{
		if(!gbMainThreadKnown) { glMainThread = ThreadTag(); gbMainThreadKnown = true; }
		glScopeDepth = 0;
		const unsigned long long lNow = NowUs();
		if(glProfFrameStart)
		{
			const unsigned long long lFrame = lNow - glProfFrameStart;
			glProfFrameTotal += lFrame;
			if(lFrame > glProfFrameMax) glProfFrameMax = lFrame;
			// Work done by the main thread, without the wait for the display.
			unsigned long long lWork = lFrame * TicksPerMs() / 1000;
			for(int i = 0; i < glProfBuckets; ++i)
				if(strcmp(gvProf[i].mpName, "swap (waits for GPU)") == 0)
					lWork = lWork > gvProf[i].mlFrameUs ? lWork - gvProf[i].mlFrameUs : 0;
			PS3ProfAddTicks("CPU work", lWork);
			static const unsigned int lSpikeWork = PS3ConfigNumber("spikework.cfg", 30);
			if((lFrame > 40000 || lWork > lSpikeWork * TicksPerMs()) && lFrame < 3000000) NoteSpike(lFrame);
		}
		glProfFrameStart = lNow;
		gsSpikeNotes.clear();
		{
			// Sound thread time (other PPU thread), read without locking.
			const unsigned long long lMix = ps3al_mix_us;
			ps3al_mix_us = 0;
			PS3ProfAdd("audio mix (sound thread)", lMix);
		}
		for(int i = 0; i < glProfBuckets; ++i)
		{
			gvProf[i].mlUs += gvProf[i].mlFrameUs;
			if(gvProf[i].mlFrameUs > gvProf[i].mlMax) gvProf[i].mlMax = gvProf[i].mlFrameUs;
			gvProf[i].mlFrameUs = 0;
		}
		if(++glProfFrames < 600) return;
		std::string sReport;
		char sLine[256];
		snprintf(sLine, sizeof(sLine), "[ps3 prof] %u frames: avg frame %.2f ms (%.1f fps), worst %.2f ms\n", glProfFrames,
			glProfFrameTotal / 1000.0 / glProfFrames, glProfFrameTotal ? 1e6 * glProfFrames / (double)glProfFrameTotal : 0.0,
			glProfFrameMax / 1000.0);
		sReport += sLine;
		for(int k = 0; k < glProfBuckets; ++k)
		{
			int lBest = -1;
			for(int i = 0; i < glProfBuckets; ++i)
				if(gvProf[i].mlUs != ~0ull && (lBest < 0 || gvProf[i].mlUs > gvProf[lBest].mlUs)) lBest = i;
			if(lBest < 0) break;
			if(gvProf[lBest].mlUs >= 0.01 * TicksPerMs() * glProfFrames) // skip buckets under 0.01 ms per frame
			{
				snprintf(sLine, sizeof(sLine), "[ps3 prof]   %-24s %7.2f ms/frame  (worst %.2f)\n", gvProf[lBest].mpName,
					gvProf[lBest].mlUs / TicksPerMs() / glProfFrames, gvProf[lBest].mlMax / TicksPerMs());
				sReport += sLine;
			}
			gvProf[lBest].mlUs = ~0ull;
		}
		for(int i = 0; i < glProfBuckets; ++i) { gvProf[i].mlUs = 0; gvProf[i].mlMax = 0; }
		snprintf(sLine, sizeof(sLine), "[ps3 prof] frames shown for 1/2/3/4+ refreshes: %u/%u/%u/%u\n",
			gvShownFor[1], gvShownFor[2], gvShownFor[3], gvShownFor[4]);
		sReport += sLine;
		for(int i = 0; i < 5; ++i) gvShownFor[i] = 0;
		snprintf(sLine, sizeof(sLine), "[ps3 prof] frames at 480/576/648/720 lines: %d/%d/%d/%d\n",
			gvSceneLines[0], gvSceneLines[1], gvSceneLines[2], gvSceneLines[3]);
		sReport += sLine;
		for(int i = 0; i < 4; ++i) gvSceneLines[i] = 0;
		snprintf(sLine, sizeof(sLine), "[ps3 prof] frames over 40 ms: %d\n", glSpikes);
		sReport += sLine + gsSpikes;
		// One write each: Log takes up to 4 KB and flushes every time.
		for(size_t i = 0; i < sReport.size();)
		{
			size_t lEnd = i + 4000 >= sReport.size() ? sReport.size() : sReport.rfind('\n', i + 4000) + 1;
			Log("%s", sReport.substr(i, lEnd - i).c_str());
			i = lEnd;
		}
		glSpikes = 0; gsSpikes.clear();
		// The report's own time is not a slow frame.
		glProfFrameStart = NowUs();
		glProfFrames = 0; glProfFrameTotal = 0; glProfFrameMax = 0;
	}

	void RSXWatchFrame()
	{
		++glWatchFrames;
		if(gbWatchThread == false)
		{
			gbWatchThread = true;
			sys_ppu_thread_t id;
			sysThreadCreate(&id, WatchThread, NULL, 200, 0x8000, 0, "hpl watchdog");
		}
	}

	void PS3AaUnstick();
	void PS3AaReport();
	int glPS3FlipError = 0;		// what gcmSetFlip last failed with
	unsigned int glPS3FlipErrors = 0;

	// Where in the command buffer the GPU stands, and what it may wait for.
	static void ReportStuck()
	{
		gcmControlRegister volatile* pControl = gcmGetControlRegister();
		const uint32_t lGet = pControl->get, lPut = pControl->put;
		Log("[ps3 gpu hang] get %x put %x ref %x, flip status %u, flip errors %u (last %x), frame label %u of %u\n", lGet, lPut,
			(unsigned)pControl->ref, (unsigned)gcmGetFlipStatus(), glPS3FlipErrors, glPS3FlipError,
			*(volatile uint32_t*)gcmGetLabelAddress(kFrameLabel), cRSXDevice::Get() ? cRSXDevice::Get()->GetFrame() : 0);
		PS3AaReport();
		for(int lRow = -6; lRow < 4; ++lRow)
		{
			char sLine[160];
			int lLen = 0;
			for(int i = 0; i < 8; ++i)
			{
				const uint32_t lAt = (lGet & ~31u) + lRow * 32 + i * 4;
				uint64_t lAddress = 0;	// the system writes 32 bits, the library may widen them
				if(gcmIoOffsetToAddress(lAt, (void**)&lAddress) != 0) { lLen = 0; break; }
				if((uint32_t)lAddress == 0) lAddress >>= 32;
				if(lAddress == 0) { lLen = 0; break; }
				lLen += snprintf(sLine + lLen, sizeof(sLine) - lLen, " %08x", *(volatile uint32_t*)(size_t)lAddress);
			}
			if(lLen) Log("[ps3 gpu hang] %x:%s\n", (lGet & ~31u) + lRow * 32, sLine);
		}
	}

	void RSXWatchCheck(unsigned long long& alStartUs, const char* apWhere)
	{
		gpWatchWaiting = apWhere;
		const unsigned long long lNow = NowUs();
		if(alStartUs == 0) { alStartUs = lNow; return; }
		if(lNow - alStartUs > 300000ull) PS3AaUnstick();
		if(gbWatchDumped || lNow - alStartUs < 3000000ull) return;
		gbWatchDumped = true;
		const unsigned int lDone = *(volatile uint32_t*)gcmGetLabelAddress(kWatchLabel);
		Log("[ps3 gpu hang] waiting in %s for 3 s: last finished op %u of %u queued\n", apWhere, lDone, glWatchSeq);
		ReportStuck();
		for(unsigned int s = (glWatchSeq > (unsigned)kWatchRing - 1 ? glWatchSeq - (kWatchRing - 1) : 1); s <= glWatchSeq; ++s)
		{
			const int i = (int)(s % kWatchRing);
			if(gvWatchSeq[i] != s) continue;
			Log("[ps3 gpu hang] %s op %u: %s\n", s <= lDone ? "done" : (s == lDone + 1 ? "STUCK" : "queued"), s, gvWatchText[i]);
		}
	}

	uint32_t cRSXDevice::GetRetiredFrame() const
	{
		return *(volatile uint32_t*)gcmGetLabelAddress(kFrameLabel);
	}

	void cRSXDevice::WaitForFrame(uint32_t alFrame)
	{
		if(alFrame == 0) return;
		rsxFlushBuffer(mpContext);
		unsigned long long lStart = 0;
		while(GetRetiredFrame() < alFrame)
		{
			RSXWatchCheck(lStart, "WaitForFrame");
			usleep(30);
		}
		gpWatchWaiting = NULL;
	}

	void cRSXDevice::ReleaseRetired()
	{
		const uint32_t lRetired = GetRetiredFrame();
		size_t lKeep = 0;
		for(size_t i = 0; i < mvPendingFrees.size(); ++i)
		{
			if(mvPendingFrees[i].mlFrame <= lRetired)
			{
				unsigned char* pByte = (unsigned char*)mvPendingFrees[i].mpPtr;
				if(mpHost && pByte >= mpHost && pByte < mpHost + mlHostSize)
				{
					std::map<unsigned int, unsigned int>::iterator host = mmapHostBlocks.find((unsigned int)(pByte - mpHost));
					if(host != mmapHostBlocks.end())
					{
						mlHostBytes -= host->second;
						mmapHostBlocks.erase(host);
					}
					continue;
				}
				std::map<void*, unsigned int>::iterator it = gmapLocalSizes.find(mvPendingFrees[i].mpPtr);
				if(it != gmapLocalSizes.end())
				{
					mlLocalBytes -= it->second;
					gmapLocalSizes.erase(it);
				}
				rsxFree(mvPendingFrees[i].mpPtr);
			}
			else
			{
				mvPendingFrees[lKeep++] = mvPendingFrees[i];
			}
		}
		mvPendingFrees.resize(lKeep);
	}

	void cRSXDevice::ReleaseAllFreed()
	{
		if(mvPendingFrees.empty()) return;
		WaitIdle();
		for(size_t i = 0; i < mvPendingFrees.size(); ++i) mvPendingFrees[i].mlFrame = 0;
		ReleaseRetired();
	}

	void PS3ReleaseFreedMemory()
	{
		cRSXDevice* pDevice = cRSXDevice::Get();
		if(pDevice == NULL) return;
		const size_t lBefore = pDevice->GetLocalBytesInUse();
		pDevice->ReleaseAllFreed();
		Log("[ps3] released %u KiB of video memory, %u KiB still in use\n",
			(unsigned int)((lBefore - pDevice->GetLocalBytesInUse()) / 1024),
			(unsigned int)(pDevice->GetLocalBytesInUse() / 1024));
	}

	void cRSXDevice::EndFrame()
	{
		// Retire this frame once the GPU's back end has passed this point.
		rsxSetWriteBackendLabel(mpContext, kFrameLabel, mlFrame);
		rsxFlushBuffer(mpContext);
		++mlFrame;
#if defined(HPL2_PS3_FRAME_DUMPS)
		if(mlFrame == 60 && PS3AutotestSeconds() > 0 && PS3ConfigNumber("gputest.cfg", 0) != 0) PS3GpuCopyTest(this);
#endif

		// The next segment was last written kFrameSegments frames ago; wait
		// until that frame has been retired before reusing it.
		const unsigned int lSegment = mlFrame % kFrameSegments;
		WaitForFrame(mvSegmentFrame[lSegment]);
		mvSegmentFrame[lSegment] = mlFrame;
		mlSegmentUsed = 0;

		ReleaseRetired();
	}

	void cRSXDevice::WaitIdle()
	{
		if(mpContext == NULL) return;
		rsxSetWriteBackendLabel(mpContext, kIdleLabel, mlIdleValue);
		rsxFlushBuffer(mpContext);
		unsigned long long lStart = 0;
		while(*(volatile uint32_t*)gcmGetLabelAddress(kIdleLabel) != mlIdleValue)
		{
			RSXWatchCheck(lStart, "WaitIdle");
			usleep(30);
		}
		gpWatchWaiting = NULL;
		++mlIdleValue;
		// Everything queued so far has run, which includes every frame label.
		if(GetRetiredFrame() < mlFrame - 1)
			*(volatile uint32_t*)gcmGetLabelAddress(kFrameLabel) = mlFrame - 1;
	}

};
