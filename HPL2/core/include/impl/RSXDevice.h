/*
 * Copyright © 2026 the Amnesia PS3 port contributors.
 *
 * This file is part of the PS3 port of Amnesia: The Dark Descent, which is
 * free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version. See LICENSE for details.
 */

// Shared RSX device services for the PS3 backend: the GCM context, local
// (VRAM) allocations that are freed only once the GPU is done with them, and
// a per-frame transient ring for data written every frame (immediate-mode
// vertices, patched fragment programs, dynamic vertex buffers).
//
// Frame fencing: every SwapBuffers writes the frame number to a backend
// label. The ring is split in kFrameSegments parts and a part is only reused
// after the frame that last wrote it has been retired by the GPU.

#ifndef HPL_RSX_DEVICE_H
#define HPL_RSX_DEVICE_H

#include <string>
#include <stddef.h>
#include <stdint.h>
#include <vector>
#include <map>

struct _gcmCtxData;

namespace hpl {

	class iTexture;
	class iDepthStencilBuffer;

	// GPU hang watchdog (real-hardware debugging). Each GPU operation is noted
	// with a description and followed by a backend label carrying its sequence
	// number; a wait that stalls for seconds logs the last completed operation
	// and the ones queued after it.
	void RSXWatchNote(const char* apFmt, ...) __attribute__((format(printf, 1, 2)));
	void RSXWatchLabel(void* apContext);
	// Per-draw watch notes cost a formatted string per texture and per draw on
	// the PPU plus a backend label per draw on the RSX (which waits for the
	// draw to finish). Off unless /dev_hdd0/data/Amnesia/rsxwatch.cfg exists.
	extern bool gbRSXWatchDraws;
	void RSXWatchCheck(unsigned long long& alStartUs, const char* apWhere);
	void RSXWatchFrame();

	// PS3 CPU profiler: named buckets of microseconds, logged as per-frame
	// averages every 600 frames ("[ps3 prof]" lines in hpl.log).
	unsigned long long PS3ProfNow();
	void PS3ProfAdd(const char* apName, unsigned long long alMicroSec);
	void PS3ProfFrame();
	/** Logs what loading files took by kind of file since the last call. */
	void PS3LogLoadTimes();
	// Breadcrumbs for the hang watchdog: the main thread's open profiler
	// scopes and the last mark it passed.
	void PS3ScopePush(const char* apName);
	void PS3ScopePop();
	void PS3Mark(const char* apWhere);
	// Unattended test runs: /dev_hdd0/data/Amnesia/autotest.cfg holds
	// "<seconds> <direct>". The game quits after <seconds> of running, and
	// with direct=1 skips the menus and starts a new game.
	int PS3AutotestSeconds();
	// Automatic runs leave the player's saves and settings alone, unless
	// testsaves.cfg says 1.
	bool PS3TestNoSaves();
	// Where a long step is, for the log when no frame comes.
	void PS3Progress(const char* apWhat, int alStep);
	bool PS3AutotestDirect();
	// Optional map file and start position for a direct start ("" = default).
	const char* PS3AutotestMap();
	const char* PS3AutotestStartPos();
	// Optional map change during a direct start: after this many seconds on
	// the first map, change to PS3AutotestNextMap() (0 = never).
	// Frame-dump builds: save the next presented frame as frame_<tag>_N.tga.
	void PS3RequestFrameDump(const char* asTag);
	int PS3AutotestChangeAfter();
	const char* PS3AutotestNextMap();
	const char* PS3AutotestNextPos();

	// A scope runs several times per draw, so it reads the CPU's timebase
	// register instead of making a system call for the time.
	inline unsigned long long PS3ProfTicks()
	{
		unsigned long long lTicks;
		// Cell erratum: a read just as the low word wraps returns it as zero.
		do { __asm__ volatile("mftb %0" : "=r"(lTicks)); } while((lTicks & 0xffffffffull) == 0);
		return lTicks;
	}
	void PS3ProfAddTicks(const char* apName, unsigned long long alTicks);

	/** Names what a slow piece of work was about, for the log of slow frames. */
	void PS3SpikeNote(const char* apWhat, const char* apName, unsigned long long alTicks);
	struct cPS3SpikeNote
	{
		const char* mpWhat; const char* mpName; unsigned long long mlStart;
		cPS3SpikeNote(const char* apWhat, const std::string& asName) : mpWhat(apWhat), mpName(asName.c_str()), mlStart(PS3ProfTicks()) {}
		~cPS3SpikeNote() { PS3SpikeNote(mpWhat, mpName, PS3ProfTicks() - mlStart); }
	};

	struct cPS3ProfScope
	{
		const char* mpName; unsigned long long mlStart;
		cPS3ProfScope(const char* apName) : mpName(apName), mlStart(PS3ProfTicks()) { PS3ScopePush(apName); }
		~cPS3ProfScope() { PS3ScopePop(); PS3ProfAddTicks(mpName, PS3ProfTicks() - mlStart); }
	};

	// Skipping of repeated per-draw setup (grouped draws, cached textures and
	// matrices). Off when /dev_hdd0/data/Amnesia/nofastdraw.cfg exists.
	bool PS3FastDraw();
	// A number from a file in /dev_hdd0/data/Amnesia/, or the default.
	/**
	 * With V-sync on, how many refreshes the last shown frame stayed on
	 * screen, once per frame; 0 if unknown. The engine runs that many 60 Hz
	 * game steps, so motion advances evenly with the picture.
	 */
	int PS3TakeShownRefreshes();

	/** With V-sync on, show every frame for at least two refreshes (30 fps). */
	void PS3SetFrameLock(bool abX);

	void PS3ProfShownFor(unsigned int alRefreshes);

	/** GPU time of the newest finished frame, 0 if unknown. */
	float PS3LastGpuFrameMs();
	// From the options menu: 0 off, 1 low, 2 medium, 3 high.
	enum ePS3Effect { ePS3Effect_AntiAliasing, ePS3Effect_Shading, ePS3Effect_Bloom, ePS3Effect_LastEnum };
	extern int gvPS3Effects[ePS3Effect_LastEnum];
	extern bool gbPS3EffectsChosen;	// by the player: keep them even when they are slow
	void PS3SetEffect(int alEffect, int alLevel);
	inline bool PS3BloomEnabled() { return gvPS3Effects[ePS3Effect_Bloom] > 0; }
	/** False when scene.cfg asks for one size. */
	bool PS3DynamicScene();
	bool PS3FrameLocked();
	/** Counts the frames drawn at each scene size, for the log. */
	void PS3ProfSceneLines(int alLines);

	/** Puts the geometry made since the last call in video memory, so that it is
	 *  not done when each object is first drawn. */
	void PS3UploadPendingGeometry();
	/** Logs what the textures take, by format, and the largest ones. */
	void PS3LogTextureMemory();
	// Halves the biggest textures until this much video memory is free.
	void PS3MakeRoomInVideoMemory(unsigned int alBytes);
	void PS3LogMainMemory(const char* asWhen);
	// Little left, counting half of what the heap can reuse.
	bool PS3MainMemoryLow();
	// Static geometry only. It is read back, slowly, if the CPU asks for it.
	void PS3MoveToVideoMemory(class iVertexBuffer* apBuffer);
	bool PS3OnlyInVideoMemory(class iVertexBuffer* apBuffer);
	/** Releases the memory of a destroyed map before the next one loads. */
	void PS3ReleaseFreedMemory();

	/** Makes a render target of this size in the memory of a larger one. Only
	 *  one of the two holds a picture at a time. */
	bool PS3ShareTexture(iTexture* apTexture, iTexture* apOwner, int alWidth, int alHeight);
	// Anti-aliasing on the SPUs (PS3Aa.cpp): the result is written to apOut.
	bool PS3AaCreate(iTexture* apOut);
	bool PS3AaRunning();
	bool PS3AaNeeded();	// one of the effects is on
	bool PS3AaSend(iTexture* apPicture);	// false: not taken
	void PS3AaWait();
	// The same SPUs add a glow (bloom) and corner shading
	// (shading), which needs this frame's depth at half the size.
	bool PS3AaGlow();
	struct cPS3AaShade
	{
		iTexture* mpDepth;
		float mfStrength, mfDepthScale, mfDepthBias, mfFocal, mfRadius, mfFadeScale, mfFadeBias;
	};
	bool PS3AaShadeWanted();
	void PS3AaShade(const cPS3AaShade& aShade);
	/** While set, new depth buffers use the memory of this one. */
	bool PS3ShareDepth(iTexture* apTexture, iDepthStencilBuffer* apDepth, bool abCompare);
	extern iDepthStencilBuffer* gpPS3DepthOwner;

	/** Called before the game leaves for the XMB. */
	extern void (*gpPS3BeforeExit)();

	/** Test run over many maps, from tour.cfg; "" after the last one. */
	const char* PS3TourMap(int alIdx);
	float PS3TourSeconds();
	int PS3TourPlaces();
	void PS3TourDone();

	int PS3ConfigNumber(const char* asFile, int alDefault);
	void PS3DropTest(int alCount);	// picture builds only
	// GPU counters. Times come from timestamps around each frame's commands
	// (profiler bucket "GPU frame"). Pixel counts are for the census frames:
	// one count after each draw, read back when the GPU is long done.
	void PS3GpuFrameBegin(_gcmCtxData* apContext);
	void PS3GpuFrameEnd(_gcmCtxData* apContext);
	void PS3GpuCountBegin();
	// Pixels that pass the depth test, for the glow around flames. A set of
	// marks per frame; it can be read once the GPU has finished that frame.
	static const unsigned int kPS3PixelMarks = 97;
	void PS3PixelMark(unsigned int alSet, unsigned int alMark, bool abLast);
	bool PS3PixelMarksReady(unsigned int alSet);
	unsigned int PS3PixelMarkValue(unsigned int alSet, unsigned int alMark);
	extern bool gbPS3GpuCounting;
	void PS3GpuCountDraw(const char* asProgram, int alInstructions);
	void PS3GpuCountLog();
	// What the draws of the current frame had to send, for the census log.
	struct cPS3DrawStats
	{
		unsigned int mlDraws, mlPrograms, mlUcodeCopies, mlUcodeBytes, mlTextures, mlMatrices;
	};
	extern cPS3DrawStats gPS3DrawStats;
	void RSXWatchWaitDone();


	class cRSXDevice
	{
	public:
		static const unsigned int kFrameSegments = 3;

		static cRSXDevice* Get() { return mpInstance; }

		cRSXDevice(_gcmCtxData* apContext);
		~cRSXDevice();

		bool Init(unsigned int alRingSize);

		_gcmCtxData* GetContext() const { return mpContext; }

		// Persistent VRAM. FreeLocal defers the release until the GPU has
		// finished every frame that may still read it.
		void* AllocLocal(unsigned int alSize, unsigned int alAlign, bool abReportFailure = true);
		bool HasLocalRoom(unsigned int alBytes);
		// Main memory that the GPU can read, for when video memory is short.
		// Offsets into it have kHostOffset set.
		static const unsigned int kHostOffset = 0x80000000u;
		void SetHostMemory(void* apData, unsigned int alSize);
		void* AllocHost(unsigned int alSize);
		// For textures: leaves room for the geometry.
		void* AllocHostForTexture(unsigned int alSize)
		{
			return mlHostBytes + alSize > mlHostSize / 2 ? NULL : AllocHost(alSize);
		}
		// Video memory while there is plenty, else main memory.
		void* AllocGeometry(unsigned int alSize);
		size_t GetHostBytesInUse() const { return mlHostBytes; }
		// Copies from video memory with the GPU: the PPU reads it at 15 MB/s.
		// The result holds until the next call. NULL if it cannot be done.
		const void* ReadBack(const void* apLocal, unsigned int alSize);
		void FreeLocal(void* apPtr);	// either kind
		// RPCS3 keeps memory that the GPU rendered or blitted into as a cached
		// "surface" and can keep sampling that stale surface after the memory is
		// freed and refilled by the CPU with a new texture (fonts drawn as white
		// blocks). Remember every range used as a render target, and never hand
		// such memory to a CPU-uploaded texture. Costs a few MB at most.
		void NoteSurfaceRange(unsigned int alOffset, unsigned int alSize);
		void* AllocLocalForUpload(unsigned int alSize, unsigned int alAlign);
		unsigned int GetOffset(const void* apPtr) const;

		// Transient VRAM, valid for the rest of the current frame.
		void* AllocTransient(unsigned int alSize, unsigned int alAlign, unsigned int* apOffset);

		// Called by SwapBuffers after the flip is queued.
		void EndFrame();
		uint32_t GetFrame() const { return mlFrame; }

		// Blocks until the GPU has executed everything queued so far.
		void WaitIdle();
		// Waits for the GPU, then releases everything freed so far. Without
		// this nothing is released while a map loads, since no frame ends.
		void ReleaseAllFreed();

		// Textures written by the CPU need the texture cache flushed before
		// the next draw samples them.
		void MarkTexturesDirty() { mbTextureCacheDirty = true; }
		bool TakeTextureCacheDirty() { bool b = mbTextureCacheDirty; mbTextureCacheDirty = false; return b; }

		size_t GetLocalBytesInUse() const { return mlLocalBytes; }

	private:
		struct cPendingFree
		{
			void* mpPtr;
			uint32_t mlFrame;
		};

		uint32_t GetRetiredFrame() const;
		void ReleaseRetired();
		void WaitForFrame(uint32_t alFrame);

		static cRSXDevice* mpInstance;

		_gcmCtxData* mpContext;
		uint32_t mlFrame;
		uint32_t mlIdleValue;

		unsigned char* mpRing;
		unsigned int mlRingOffset;
		unsigned int mlRingSize;
		unsigned int mlSegmentSize;
		unsigned int mlSegmentUsed;
		uint32_t mvSegmentFrame[kFrameSegments];

		std::vector<cPendingFree> mvPendingFrees;
		size_t mlLocalBytes;
		unsigned char* mpHost;
		unsigned int mlHostSize, mlHostOffset;
		static const unsigned int kReadBackSize = 1024 * 1024;	// behind mpHost
		size_t mlHostBytes;
		std::map<unsigned int, unsigned int> mmapHostBlocks;	// start, size
		bool mbTextureCacheDirty;
	};

};
#endif // HPL_RSX_DEVICE_H
