// Writes down every C++ exception where it is thrown: the unwinder may not
// get as far as a catch block, and then the log would show nothing.
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <typeinfo>
#include <ppu-lv2.h>

namespace hpl { void Log(const char* fmt, ...); }

static volatile size_t glLastFailedSize = 0;
// Logging may need memory itself, and throw again when there is none.
static volatile int glLogging = 0;

// Almost nothing comes from the heap. In it, the small blocks that outlive a
// map would break the free memory into pieces that cannot be used again or
// given back: 67 MB held for 30 MB in use, and more after each map.
// Blocks under 2 KB lie in 64 KB pages with others of the same size.
// Blocks up to 128 KB share chunks that go back to the system when empty.
// Bigger ones have pages of their own.
static const size_t kMidBlock = 2048;
static const size_t kBigBlock = 128 * 1024 + 1;
static const uint64_t kPages64K = 0x200;
static const uint32_t kChunkBytes = 512 * 1024;
static const uint32_t kUnits = kChunkBytes / 2048;	// 2 KB each
static const int kMaxChunks = 400;
struct cMidChunk
{
	uint32_t mlAddress;			// 0: not in use
	uint16_t mlFree;
	uint16_t mlMaxRun;			// no hole is bigger than this
	uint8_t mvUsed[kUnits];		// 1: used
	uint8_t mvSize[kUnits];		// where a block starts: its units
};
static cMidChunk gvChunks[kMaxChunks];
static int glChunkEnd = 0, glEmptyChunks = 0;
static uint16_t gvBigPages[65536];		// by address / 64 KB: size of a big block in pages
static uint16_t gvPageChunk[65536];		// by address / 64 KB: chunk + 1
static volatile uint32_t glBigBytes = 0, glChunkBytes = 0;
static volatile int glBigLock = 0;

struct cBigLock
{
	cBigLock()
	{
		for(int i = 0; __sync_lock_test_and_set(&glBigLock, 1); ++i)
			if(i > 200) { usleep(30); i = 0; }
	}
	~cBigLock() { __sync_lock_release(&glBigLock); }
};

static uint32_t SystemAlloc(uint32_t alBytes)
{
	uint32_t lAddress = 0;
	lv2syscall3(348, alBytes, kPages64K, (u64)(size_t)&lAddress); // sys_memory_allocate
	return (int)p1 == 0 ? lAddress : 0;
}

static bool SystemFree(uint32_t alAddress)
{
	lv2syscall1(349, alAddress); // sys_memory_free
	return (int)p1 == 0;
}

static void* TakeUnits(cMidChunk& aChunk, uint32_t alUnits)
{
	uint32_t lBest = kUnits, lBestSize = kUnits + 1, lMax = 0;
	for(uint32_t i = 0; i < kUnits;)
	{
		if(aChunk.mvUsed[i]) { i += aChunk.mvSize[i]; continue; }
		const uint32_t lStart = i;
		while(i < kUnits && aChunk.mvUsed[i] == 0) ++i;
		const uint32_t lSize = i - lStart;
		if(lSize > lMax) lMax = lSize;
		if(lSize >= alUnits && lSize < lBestSize) { lBest = lStart; lBestSize = lSize; }
	}
	aChunk.mlMaxRun = lMax;
	if(lBest == kUnits) return NULL;
	if(aChunk.mlFree == kUnits) --glEmptyChunks;
	memset(aChunk.mvUsed + lBest, 1, alUnits);
	aChunk.mvSize[lBest] = (uint8_t)alUnits;
	aChunk.mlFree -= alUnits;
	glBigBytes += alUnits * 2048;
	return (void*)(uintptr_t)(aChunk.mlAddress + lBest * 2048);
}

static void* BigAlloc(size_t alSize)
{
	if(alSize == 0 || alSize > 256 * 1024 * 1024) return NULL;
	if(alSize >= kBigBlock)
	{
		const uint32_t lBytes = (uint32_t)((alSize + 65535) & ~(size_t)65535);
		const uint32_t lAddress = SystemAlloc(lBytes);
		if(lAddress == 0) return NULL;
		gvBigPages[lAddress >> 16] = (uint16_t)(lBytes >> 16);
		__sync_fetch_and_add(&glBigBytes, lBytes);
		__sync_fetch_and_add(&glChunkBytes, lBytes);
		return (void*)(uintptr_t)lAddress;
	}
	const uint32_t lUnits = (uint32_t)((alSize + 2047) / 2048);
	cBigLock lock;
	int lUnused = -1;
	for(int i = 0; i < glChunkEnd; ++i)
	{
		if(gvChunks[i].mlAddress == 0) { if(lUnused < 0) lUnused = i; continue; }
		if(gvChunks[i].mlMaxRun < lUnits) continue;
		if(void* pData = TakeUnits(gvChunks[i], lUnits)) return pData;
	}
	if(lUnused < 0)
	{
		if(glChunkEnd == kMaxChunks) return NULL;
		lUnused = glChunkEnd;
	}
	const uint32_t lAddress = SystemAlloc(kChunkBytes);
	if(lAddress == 0) return NULL;
	if(lUnused == glChunkEnd) ++glChunkEnd;
	cMidChunk& chunk = gvChunks[lUnused];
	memset(&chunk, 0, sizeof(chunk));
	chunk.mlAddress = lAddress;
	chunk.mlFree = kUnits;
	chunk.mlMaxRun = kUnits;
	for(uint32_t i = 0; i < kChunkBytes >> 16; ++i) gvPageChunk[(lAddress >> 16) + i] = lUnused + 1;
	__sync_fetch_and_add(&glChunkBytes, kChunkBytes);
	++glEmptyChunks;
	return TakeUnits(chunk, lUnits);
}

// At the start of each page of small blocks. The blocks follow it.
struct cSmallPage
{
	cSmallPage* mpNext;		// pages of this size with room
	cSmallPage* mpPrev;
	void* mpFree;			// given back
	uint32_t mlFresh;		// where the never used part starts
	uint16_t mlUsed;
	uint8_t mlClass;
	uint8_t mbListed;
};
static const uint32_t kSmallStart = 64;
static const int kSmallClasses = 28;
static const uint16_t gvSmallSize[kSmallClasses] = { 16, 32, 48, 64, 80, 96, 112, 128, 144, 160, 176, 192, 208, 224, 240, 256,
	320, 384, 448, 512, 640, 768, 896, 1024, 1280, 1536, 1792, 2048 };
static cSmallPage* gvSmallPages[kSmallClasses];
static cSmallPage* gpEmptyPages = NULL;
static int glSmallEmpty = 0;
static uint8_t gvPageSmall[65536];		// by address / 64 KB: size class + 1

static int SmallClass(size_t alSize)
{
	if(alSize <= 256) return alSize ? (int)(alSize - 1) / 16 : 0;
	int i = 16;
	while(gvSmallSize[i] < alSize) ++i;
	return i;
}

static void SmallUnlist(cSmallPage* apPage)
{
	if(apPage->mpPrev) apPage->mpPrev->mpNext = apPage->mpNext;
	else gvSmallPages[apPage->mlClass] = apPage->mpNext;
	if(apPage->mpNext) apPage->mpNext->mpPrev = apPage->mpPrev;
	apPage->mbListed = 0;
}

static void SmallList(cSmallPage* apPage)
{
	apPage->mpPrev = NULL;
	apPage->mpNext = gvSmallPages[apPage->mlClass];
	if(apPage->mpNext) apPage->mpNext->mpPrev = apPage;
	gvSmallPages[apPage->mlClass] = apPage;
	apPage->mbListed = 1;
}

static void* SmallAlloc(size_t alSize)
{
	const int lClass = SmallClass(alSize);
	const uint32_t lSize = gvSmallSize[lClass];
	cBigLock lock;
	cSmallPage* pPage = gvSmallPages[lClass];
	if(pPage == NULL)
	{
		if(gpEmptyPages)
		{
			pPage = gpEmptyPages;
			gpEmptyPages = pPage->mpNext;
			--glSmallEmpty;
		}
		else
		{
			pPage = (cSmallPage*)(uintptr_t)SystemAlloc(65536);
			if(pPage == NULL) return NULL;
			__sync_fetch_and_add(&glChunkBytes, 65536);
		}
		pPage->mpFree = NULL;
		pPage->mlFresh = kSmallStart;
		pPage->mlUsed = 0;
		pPage->mlClass = lClass;
		gvPageSmall[(uintptr_t)pPage >> 16] = lClass + 1;
		SmallList(pPage);
	}
	void* pData = pPage->mpFree;
	if(pData) pPage->mpFree = *(void**)pData;
	else
	{
		pData = (char*)pPage + pPage->mlFresh;
		pPage->mlFresh += lSize;
	}
	++pPage->mlUsed;
	if(pPage->mpFree == NULL && pPage->mlFresh + lSize > 65536) SmallUnlist(pPage);
	__sync_fetch_and_add(&glBigBytes, lSize);
	return pData;
}

static void SmallFree(void* apData)
{
	cSmallPage* pPage = (cSmallPage*)((uintptr_t)apData & ~(uintptr_t)65535);
	cBigLock lock;
	*(void**)apData = pPage->mpFree;
	pPage->mpFree = apData;
	--pPage->mlUsed;
	__sync_fetch_and_sub(&glBigBytes, (uint32_t)gvSmallSize[pPage->mlClass]);
	if(pPage->mlUsed)
	{
		if(pPage->mbListed == 0) SmallList(pPage);
		return;
	}
	if(pPage->mbListed) SmallUnlist(pPage);
	gvPageSmall[(uintptr_t)pPage >> 16] = 0;
	if(glSmallEmpty < 16)
	{
		pPage->mpNext = gpEmptyPages;
		gpEmptyPages = pPage;
		++glSmallEmpty;
		return;
	}
	SystemFree((uint32_t)(uintptr_t)pPage);
	__sync_fetch_and_sub(&glChunkBytes, 65536);
}

static bool IsSmall(void* apData)
{
	return ((uintptr_t)apData >> 32) == 0 && gvPageSmall[(uintptr_t)apData >> 16] != 0;
}

// 0 for what is not ours, or not the start of a block.
static size_t BigSize(void* apData)
{
	const uintptr_t lAddress = (uintptr_t)apData;
	if(IsSmall(apData)) return gvSmallSize[gvPageSmall[lAddress >> 16] - 1];
	if(apData == NULL || (lAddress & 2047) || (lAddress >> 32)) return 0;
	const uint32_t lPage = (uint32_t)(lAddress >> 16);
	if(gvPageChunk[lPage])
	{
		const cMidChunk& chunk = gvChunks[gvPageChunk[lPage] - 1];
		return (size_t)chunk.mvSize[((uint32_t)lAddress - chunk.mlAddress) / 2048] * 2048;
	}
	return (lAddress & 65535) ? 0 : (size_t)gvBigPages[lPage] << 16;
}

static bool BigFree(void* apData)
{
	if(IsSmall(apData)) { SmallFree(apData); return true; }
	const size_t lSize = BigSize(apData);
	if(lSize == 0) return false;
	const uint32_t lAddress = (uint32_t)(uintptr_t)apData, lPage = lAddress >> 16;
	if(gvPageChunk[lPage] == 0)
	{
		gvBigPages[lPage] = 0;
		__sync_fetch_and_sub(&glBigBytes, (uint32_t)lSize);
		__sync_fetch_and_sub(&glChunkBytes, (uint32_t)lSize);
		SystemFree(lAddress);
		return true;
	}
	cBigLock lock;
	cMidChunk& chunk = gvChunks[gvPageChunk[lPage] - 1];
	const uint32_t lUnit = (lAddress - chunk.mlAddress) / 2048;
	memset(chunk.mvUsed + lUnit, 0, lSize / 2048);
	chunk.mvSize[lUnit] = 0;
	chunk.mlFree += lSize / 2048;
	chunk.mlMaxRun = chunk.mlFree;
	__sync_fetch_and_sub(&glBigBytes, (uint32_t)lSize);
	// Two empty ones stay, so that the same block coming and going does not
	// ask the system each time.
	if(chunk.mlFree == kUnits && ++glEmptyChunks > 2 && SystemFree(chunk.mlAddress))
	{
		for(uint32_t i = 0; i < kChunkBytes >> 16; ++i) gvPageChunk[(chunk.mlAddress >> 16) + i] = 0;
		chunk.mlAddress = 0;
		__sync_fetch_and_sub(&glChunkBytes, kChunkBytes);
		--glEmptyChunks;
	}
	return true;
}

static bool InChunk(void* apData)
{
	const uintptr_t lAddress = (uintptr_t)apData;
	return (lAddress >> 32) == 0 && gvPageChunk[lAddress >> 16] != 0;
}

namespace hpl { unsigned int PS3BigChunkBytes() { return glChunkBytes; } }

static void LogCallers(const char* apWhat);

namespace hpl { unsigned int PS3BigBlockBytes() { return glBigBytes; } }

extern "C"
{
	void __real___cxa_throw(void* apObject, std::type_info* apType, void (*apDestroy)(void*)) __attribute__((noreturn));
	void __wrap___cxa_throw(void* apObject, std::type_info* apType, void (*apDestroy)(void*)) __attribute__((noreturn));
	void* __real_malloc(size_t alSize);

	void __real_free(void* apData);
	void* __real_calloc(size_t alNum, size_t alSize);
	void* __real_realloc(void* apData, size_t alSize);
	void* __real_memalign(size_t alAlign, size_t alSize);

	void* __wrap_malloc(size_t alSize)
	{
		void* pData = alSize >= kMidBlock ? BigAlloc(alSize) : SmallAlloc(alSize);
		if(pData == NULL) pData = __real_malloc(alSize);
		if(pData == NULL && alSize) pData = BigAlloc(alSize);
		if(pData == NULL && alSize) glLastFailedSize = alSize;
		return pData;
	}

	void __wrap_free(void* apData)
	{
		if(BigFree(apData)) return;
		// Freed twice, or not where it starts: the heap must not get it.
		if(InChunk(apData))
		{
			LogCallers("bad free of a big block");
			glLogging = 0;
			return;
		}
		__real_free(apData);
	}

	// fclose and other parts of the C library free this way, even what they
	// got from malloc.
	void __real__free_r(struct _reent* apReent, void* apData);
	void __wrap__free_r(struct _reent* apReent, void* apData)
	{
		if(BigFree(apData) == false) __real__free_r(apReent, apData);
	}

	void* __wrap_calloc(size_t alNum, size_t alSize)
	{
		if(alSize && alNum > (size_t)-1 / alSize) return NULL;
		const size_t lBytes = alNum * alSize;
		void* pData = __wrap_malloc(lBytes);
		return pData ? memset(pData, 0, lBytes) : NULL;
	}

	void* __wrap_realloc(void* apData, size_t alSize)
	{
		const size_t lOld = BigSize(apData);
		if(lOld == 0)
		{
			if(apData == NULL) return __wrap_malloc(alSize);
			const size_t lHeap = (((const size_t*)apData)[-1] & ~(size_t)7) - 8;
			if(alSize <= lHeap) return apData;
			void* pNew = __wrap_malloc(alSize);
			if(pNew == NULL) return NULL;
			memcpy(pNew, apData, lHeap);
			__real_free(apData);
			return pNew;
		}
		if(alSize == 0) { BigFree(apData); return NULL; }
		if(alSize <= lOld && alSize > lOld / 2) return apData;
		void* pNew = __wrap_malloc(alSize);
		if(pNew == NULL) return NULL;
		memcpy(pNew, apData, alSize < lOld ? alSize : lOld);
		BigFree(apData);
		return pNew;
	}

	void* __wrap_memalign(size_t alAlign, size_t alSize)
	{
		void* pData = (alSize >= kMidBlock && alAlign <= 2048) || (alSize >= kBigBlock && alAlign <= 65536) ? BigAlloc(alSize) : NULL;
		return pData ? pData : __real_memalign(alAlign, alSize);
	}

	void __wrap___cxa_throw(void* apObject, std::type_info* apType, void (*apDestroy)(void*))
	{
		if(glLogging)
		{
			__real___cxa_throw(apObject, apType, apDestroy);
		}
		glLogging = 1;
		const struct mallinfo heap = mallinfo();
		struct { uint32_t mlTotal, mlFree; } memory = { 0, 0 };
		{
			lv2syscall1(352, (u64)(size_t)&memory);
		}
		hpl::Log("[ps3 throw] %s from %p; last failed allocation %u bytes; heap uses %u KiB of %u KiB, system has %u KiB free\n",
			apType->name(), __builtin_return_address(0), (unsigned int)glLastFailedSize,
			(unsigned int)heap.uordblks / 1024, (unsigned int)heap.arena / 1024, memory.mlFree / 1024);
		glLogging = 0;
		__real___cxa_throw(apObject, apType, apDestroy);
	}
}

// std::terminate and abort end the program without a word in the log, and
// the other threads then crash on the heap that the exit has already freed.
static void LogCallers(const char* apWhat)
{
	if(glLogging) return;
	glLogging = 1;
	uintptr_t vCallers[12] = { 0 };
	const uintptr_t* pFrame = (const uintptr_t*)__builtin_frame_address(0);
	for(int i = 0; i < 12 && pFrame; ++i)
	{
		pFrame = (const uintptr_t*)pFrame[0];
		if(pFrame) vCallers[i] = pFrame[2];
	}
	hpl::Log("[ps3 abort] %s, called from %x %x %x %x %x %x %x %x %x %x %x %x\n", apWhat,
		(unsigned int)vCallers[0], (unsigned int)vCallers[1], (unsigned int)vCallers[2], (unsigned int)vCallers[3],
		(unsigned int)vCallers[4], (unsigned int)vCallers[5], (unsigned int)vCallers[6], (unsigned int)vCallers[7],
		(unsigned int)vCallers[8], (unsigned int)vCallers[9], (unsigned int)vCallers[10], (unsigned int)vCallers[11]);
}
extern "C"
{
	void __real_abort() __attribute__((noreturn));
	void __wrap_abort() __attribute__((noreturn));
	void __wrap_abort() { LogCallers("abort"); __real_abort(); }
	void __real__ZSt9terminatev() __attribute__((noreturn));
	void __wrap__ZSt9terminatev() __attribute__((noreturn));
	void __wrap__ZSt9terminatev() { LogCallers("std::terminate"); __real__ZSt9terminatev(); }
}
