/*
 * Copyright © 2026 the Amnesia PS3 port contributors.
 *
 * This file is part of the PS3 port of Amnesia: The Dark Descent, which is
 * free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version. See LICENSE for details.
 */

#include "impl/RSXResources.h"
#include "impl/RSXDevice.h"
#include "impl/RSXShaderCatalog.h"
#include "impl/VitaGxmForwardShaderSources.h"

#include "graphics/Bitmap.h"
#include "system/LowLevelSystem.h"
#include "system/String.h"
#include "math/Math.h"

#include <algorithm>
#include <cstring>
#include <set>
#include <rsx/rsx.h>

namespace hpl {

	namespace
	{
		inline unsigned int AlignUp(unsigned int alX, unsigned int alAlign)
		{
			return (alX + alAlign - 1) & ~(alAlign - 1);
		}

		inline bool IsPow2(int alX) { return alX > 0 && (alX & (alX - 1)) == 0; }

		inline int Log2(int alX) { int l = 0; while((1 << l) < alX) ++l; return l; }

		// RSX swizzled texel order: x and y bits interleaved from the
		// lowest, x first, until the smaller side runs out.
		inline unsigned int SwizzleIndex(int x, int y, int alLog2W, int alLog2H)
		{
			unsigned int lOff = 0, lShift = 0;
			int bx = 0, by = 0, lw = alLog2W, lh = alLog2H;
			while(lw > 0 || lh > 0)
			{
				if(lw > 0) { lOff |= (unsigned int)((x >> bx) & 1) << lShift; ++bx; ++lShift; --lw; }
				if(lh > 0) { lOff |= (unsigned int)((y >> by) & 1) << lShift; ++by; ++lShift; --lh; }
			}
			return lOff;
		}

		inline int BlockDim(int alTexels) { int b = (alTexels + 3) / 4; return b < 1 ? 1 : b; }

		bool IsCompressedFormat(ePixelFormat aFormat)
		{
			return aFormat == ePixelFormat_DXT1 || aFormat == ePixelFormat_DXT2 ||
				aFormat == ePixelFormat_DXT3 || aFormat == ePixelFormat_DXT4 ||
				aFormat == ePixelFormat_DXT5;
		}

		// Bytes per texel of the uncompressed 8-bit formats we can convert.
		int SourceBytesPerPixel(ePixelFormat aFormat)
		{
			switch(aFormat)
			{
			case ePixelFormat_Alpha:			return 1;
			case ePixelFormat_Luminance:		return 1;
			case ePixelFormat_LuminanceAlpha:	return 2;
			case ePixelFormat_RGB:				return 3;
			case ePixelFormat_BGR:				return 3;
			case ePixelFormat_RGBA:				return 4;
			case ePixelFormat_BGRA:				return 4;
			case ePixelFormat_LastEnum:			return 4;	// already A8R8G8B8
			default:							return 0;
			}
		}

		// Converts one row to A8R8G8B8 (bytes A, R, G, B in memory). Alpha
		// and luminance follow GL_MODULATE texture semantics, which is what
		// the GUI expects: an alpha texture keeps the vertex colour.
		void ConvertRowToARGB(unsigned char* apDst, const unsigned char* apSrc, int alCount, ePixelFormat aFormat)
		{
			for(int i = 0; i < alCount; ++i, apDst += 4)
			{
				switch(aFormat)
				{
				case ePixelFormat_Alpha:
					apDst[0] = apSrc[0]; apDst[1] = 255; apDst[2] = 255; apDst[3] = 255; apSrc += 1; break;
				case ePixelFormat_Luminance:
					apDst[0] = 255; apDst[1] = apDst[2] = apDst[3] = apSrc[0]; apSrc += 1; break;
				case ePixelFormat_LuminanceAlpha:
					apDst[0] = apSrc[1]; apDst[1] = apDst[2] = apDst[3] = apSrc[0]; apSrc += 2; break;
				case ePixelFormat_RGB:
					apDst[0] = 255; apDst[1] = apSrc[0]; apDst[2] = apSrc[1]; apDst[3] = apSrc[2]; apSrc += 3; break;
				case ePixelFormat_BGR:
					apDst[0] = 255; apDst[1] = apSrc[2]; apDst[2] = apSrc[1]; apDst[3] = apSrc[0]; apSrc += 3; break;
				case ePixelFormat_RGBA:
					apDst[0] = apSrc[3]; apDst[1] = apSrc[0]; apDst[2] = apSrc[1]; apDst[3] = apSrc[2]; apSrc += 4; break;
				case ePixelFormat_BGRA:
					apDst[0] = apSrc[3]; apDst[1] = apSrc[2]; apDst[2] = apSrc[1]; apDst[3] = apSrc[0]; apSrc += 4; break;
				default:
					memcpy(apDst, apSrc, 4); apSrc += 4; break;
				}
			}
		}

		// 2x2 box filter of a tight A8R8G8B8 image (any of the sides may be 1).
		void DownsampleARGB(const unsigned char* apSrc, int alW, int alH, unsigned char* apDst)
		{
			const int lW = alW > 1 ? alW / 2 : 1;
			const int lH = alH > 1 ? alH / 2 : 1;
			for(int y = 0; y < lH; ++y)
			{
				const int y0 = alH > 1 ? y * 2 : 0;
				const int y1 = alH > 1 ? y0 + 1 : 0;
				for(int x = 0; x < lW; ++x)
				{
					const int x0 = alW > 1 ? x * 2 : 0;
					const int x1 = alW > 1 ? x0 + 1 : 0;
					const unsigned char* p00 = apSrc + (y0 * alW + x0) * 4;
					const unsigned char* p01 = apSrc + (y0 * alW + x1) * 4;
					const unsigned char* p10 = apSrc + (y1 * alW + x0) * 4;
					const unsigned char* p11 = apSrc + (y1 * alW + x1) * 4;
					unsigned char* d = apDst + (y * lW + x) * 4;
					for(int c = 0; c < 4; ++c)
						d[c] = (unsigned char)((p00[c] + p01[c] + p10[c] + p11[c] + 2) >> 2);
				}
			}
		}

		inline uint32_t SwapHalves(float afX)
		{
			uint32_t u;
			memcpy(&u, &afX, 4);
			return (u >> 16) | (u << 16);
		}

		unsigned int FloatsForParamType(unsigned int alType, unsigned int alCount)
		{
			switch(alType)
			{
			case PARAM_BOOL: case PARAM_BOOL1: case PARAM_FLOAT: case PARAM_FLOAT1: return 1;
			case PARAM_BOOL2: case PARAM_FLOAT2: return 2;
			case PARAM_BOOL3: case PARAM_FLOAT3: return 3;
			case PARAM_BOOL4: case PARAM_FLOAT4: return 4;
			case PARAM_FLOAT3x4: return 12;
			case PARAM_FLOAT4x4: return 16;
			case PARAM_FLOAT3x3: return 9;
			case PARAM_FLOAT4x3: return 12;
			default: (void)alCount; return 0;
			}
		}

		const int kFirstDynamicVarId = 1000;
	}

	//////////////////////////////////////////////////////////////////////////
	// TEXTURE
	//////////////////////////////////////////////////////////////////////////

	cTextureRSX::cTextureRSX(const tString& asName, const tWString& asFullPath, eTextureType aType,
							 eTextureUsage aUsage, iLowLevelGraphics* apLowLevelGraphics)
		: iTexture(asName, asFullPath, aType, aUsage, apLowLevelGraphics),
		  mlFrameSize(0), mlGcmFormat(GCM_TEXTURE_FORMAT_A8R8G8B8), mbBlockCompressed(false),
		  mbSwizzled(false), mlBlockBytes(4), mlPitch(0), mlMipLevels(1), mlFaces(1), mlFaceStride(0),
		  mbForceOpaqueAlpha(false), mbAllocForUpload(false), mbSharedMemory(false), mlCurrentFrame(0), mfTimeCount(0), mfTimeDir(1)
	{
	}

	cTextureRSX::~cTextureRSX()
	{
		FreeFrames();
	}

	//-----------------------------------------------------------------------

	// Every texture with memory of its own, for the log.
	static std::set<cTextureRSX*> gsetTextures;

	void PS3LogTextureMemory()
	{
		unsigned int vCount[4] = { 0, 0, 0, 0 }, vKiB[4] = { 0, 0, 0, 0 };
		std::vector<std::pair<int, cTextureRSX*> > vSizes;
		for(std::set<cTextureRSX*>::iterator it = gsetTextures.begin(); it != gsetTextures.end(); ++it)
		{
			cTextureRSX* pTex = *it;
			const ePixelFormat format = pTex->GetPixelFormat();
			const int lKind = pTex->GetUsage() == eTextureUsage_RenderTarget ? 3 :
				format == ePixelFormat_DXT1 ? 0 : IsCompressedFormat(format) ? 1 : 2;
			++vCount[lKind];
			vKiB[lKind] += pTex->GetMemorySize() / 1024;
			vSizes.push_back(std::make_pair(pTex->GetMemorySize(), pTex));
		}
		std::sort(vSizes.begin(), vSizes.end());
		Log("[ps3 textures] dxt1 %u (%u KiB), dxt3/5 %u (%u KiB), uncompressed %u (%u KiB), targets %u (%u KiB)\n",
			vCount[0], vKiB[0], vCount[1], vKiB[1], vCount[2], vKiB[2], vCount[3], vKiB[3]);
		for(size_t i = 0; i < 12 && i < vSizes.size(); ++i)
		{
			cTextureRSX* pTex = vSizes[vSizes.size() - 1 - i].second;
			Log("[ps3 textures]   %d KiB %s %dx%dx%d format %d\n", vSizes[vSizes.size() - 1 - i].first / 1024,
				pTex->GetName().c_str(), pTex->GetSize().x, pTex->GetSize().y,
				pTex->GetSize().z, (int)pTex->GetPixelFormat());
		}
	}

	void cTextureRSX::FreeFrames()
	{
		gsetTextures.erase(this);
		cRSXDevice* pDevice = cRSXDevice::Get();
		for(size_t i = 0; i < mvFrames.size(); ++i)
			if(mvFrames[i] && pDevice && mbSharedMemory == false) pDevice->FreeLocal(mvFrames[i]);
		mbSharedMemory = false;
		mvFrames.clear();
		mlMemorySize = 0;
	}

	bool cTextureRSX::Allocate(const cVector3l& avSize, ePixelFormat aFormat, int alMipLevels, int alFrames)
	{
		FreeFrames();
		cRSXDevice* pDevice = cRSXDevice::Get();
		if(pDevice == NULL) return false;

		const int w = avSize.x > 0 ? avSize.x : 1;
		const int h = avSize.y > 0 ? avSize.y : 1;
		const int d = (mType == eTextureType_3D && avSize.z > 0) ? avSize.z : 1;
		if(w > 4096 || h > 4096 || d > 512)
		{
			Error("RSX texture '%s': %dx%dx%d is larger than the RSX supports\n", msName.c_str(), w, h, d);
			return false;
		}

		mvSize = cVector3l(w, h, d);
		mPixelFormat = aFormat;
		mbBlockCompressed = IsCompressedFormat(aFormat);
		mbIsCompressed = mbBlockCompressed;
		switch(aFormat)
		{
		case ePixelFormat_DXT1: mlGcmFormat = GCM_TEXTURE_FORMAT_DXT1; mlBlockBytes = 8; break;
		case ePixelFormat_DXT2:
		case ePixelFormat_DXT3: mlGcmFormat = GCM_TEXTURE_FORMAT_DXT23; mlBlockBytes = 16; break;
		case ePixelFormat_DXT4:
		case ePixelFormat_DXT5: mlGcmFormat = GCM_TEXTURE_FORMAT_DXT45; mlBlockBytes = 16; break;
		default:
			if(SourceBytesPerPixel(aFormat) == 0)
			{
				Error("RSX texture '%s': pixel format %d is not supported\n", msName.c_str(), (int)aFormat);
				return false;
			}
			mlGcmFormat = GCM_TEXTURE_FORMAT_A8R8G8B8;
			mlBlockBytes = 4;
			break;
		}

		// DXT data with power-of-two sides is stored tightly packed (the
		// "swizzled" layout, which for block formats is plain block order).
		// Everything else is linear, where every mip level shares the pitch
		// of level 0.
		// The RSX only mipmaps swizzled textures, which need power-of-two
		// sides; linear textures get a single level. Render targets stay
		// linear (they are surfaces too).
		mbSwizzled = IsPow2(w) && IsPow2(h) && mType != eTextureType_Rect && mType != eTextureType_3D &&
					 mUsage != eTextureUsage_RenderTarget && alMipLevels > 1;
		if(mbBlockCompressed) mlPitch = mbSwizzled ? 0 : (unsigned int)BlockDim(w) * mlBlockBytes;
		else mlPitch = AlignUp((unsigned int)w * 4, 64);

		int lMaxLevels = 1;
		for(int s = w > h ? w : h; s > 1; s >>= 1) ++lMaxLevels;
		mlMipLevels = alMipLevels < 1 ? 1 : (alMipLevels > lMaxLevels ? lMaxLevels : alMipLevels);
		if(mType == eTextureType_Rect || mUsage == eTextureUsage_RenderTarget || mbSwizzled == false) mlMipLevels = 1;
		mbUseMipMaps = mlMipLevels > 1;

		mlFaces = mType == eTextureType_CubeMap ? 6 : 1;
		unsigned int lFaceBytes = 0;
		for(int l = 0; l < mlMipLevels; ++l)
		{
			const int lw = GetLevelDim(w, l), lh = GetLevelDim(h, l), ld = GetLevelDim(d, l);
			unsigned int lSize;
			if(mbBlockCompressed)
				lSize = mbSwizzled ? BlockDim(lw) * BlockDim(lh) * mlBlockBytes * ld
								   : mlPitch * BlockDim(lh) * ld;
			else
				lSize = mbSwizzled ? (unsigned int)lw * lh * 4 * ld : mlPitch * lh * ld;
			lFaceBytes += lSize;
		}
		mlFaceStride = AlignUp(lFaceBytes, 128);
		mlFrameSize = mlFaceStride * mlFaces;

		const int lFrames = alFrames < 1 ? 1 : alFrames;
		for(int i = 0; i < lFrames; ++i)
		{
			void* pData = mbAllocForUpload
				? pDevice->AllocLocalForUpload(mlFrameSize, 128)
				: pDevice->AllocLocal(mlFrameSize, 128);
			if(pData == NULL)
			{
				FreeFrames();
				return false;
			}
			mvFrames.push_back(pData);
		}
		mlMemorySize = (int)(mlFrameSize * lFrames);
		gsetTextures.insert(this);
		mlCurrentFrame = 0;
		return true;
	}

#if defined(HPL2_PS3_FRAME_DUMPS)
	static bool gbCheckDrops = false;
	static unsigned int glDropWords = 0, glDropWrong = 0;
#endif

	bool cTextureRSX::DropTopLevel()
	{
		cRSXDevice* pDevice = cRSXDevice::Get();
		if(pDevice == NULL || mbSwizzled == false || mlMipLevels < 2 || mlFaces != 1 || mvFrames.size() != 1 ||
		   mbSharedMemory || mbDepth || mvSize.z != 1) return false;
		const unsigned int lSkip = GetLevelOffset(0, 1);
		const unsigned int lBytes = GetLevelOffset(0, mlMipLevels) - lSkip;
		const unsigned int lNewSize = AlignUp(lBytes, 128);
		void* pNew = pDevice->AllocLocalForUpload(lNewSize, 128);
		if(pNew == NULL) return false;
		// Copied by the graphics chip: the main processor reads video memory
		// very slowly.
		const unsigned int lFrom = pDevice->GetOffset(mvFrames[0]), lTo = pDevice->GetOffset(pNew);
		const unsigned int lHost = cRSXDevice::kHostOffset;
		// Either one can be in main memory when video memory is full.
		const u8 lMode = (lFrom & lHost) ? ((lTo & lHost) ? GCM_TRANSFER_MAIN_TO_MAIN : GCM_TRANSFER_MAIN_TO_LOCAL) :
			(lTo & lHost) ? GCM_TRANSFER_LOCAL_TO_MAIN : GCM_TRANSFER_LOCAL_TO_LOCAL;
		const unsigned int lSrc = (lFrom & ~lHost) + lSkip, lDst = lTo & ~lHost;
		const unsigned int lRow = 4096, lRows = lNewSize / lRow, lRest = lNewSize % lRow;
		// Not rsxSetTransferImage: a real RSX fills in the alpha byte of every
		// pixel, which spoils compressed textures (RPCS3 copies it).
		gcmContextData* pContext = pDevice->GetContext();
		rsxSetWaitForIdle(pContext);
		rsxSetTransferDataMode(pContext, lMode);
		if(lRows)
		{
			rsxSetTransferDataFormat(pContext, lRow, lRow, lRow, lRows, 1, 1);
			rsxSetTransferDataOffset(pContext, lDst, lSrc);
		}
		if(lRest)
		{
			rsxSetTransferDataFormat(pContext, lRow, lRow, lRest, 1, 1, 1);
			rsxSetTransferDataOffset(pContext, lDst + lRows * lRow, lSrc + lRows * lRow);
		}
#if defined(HPL2_PS3_FRAME_DUMPS)
		if(gbCheckDrops)
		{
			pDevice->WaitIdle();
			const volatile uint32_t* pA = (const volatile uint32_t*)((const unsigned char*)mvFrames[0] + lSkip);
			const volatile uint32_t* pB = (const volatile uint32_t*)pNew;
			for(unsigned int i = 0; i < lBytes / 4; ++i) if(pA[i] != pB[i]) ++glDropWrong;
			glDropWords += lBytes / 4;
		}
#endif
		pDevice->FreeLocal(mvFrames[0]);
		mvFrames[0] = pNew;
		mvSize = cVector3l(GetLevelDim(mvSize.x, 1), GetLevelDim(mvSize.y, 1), 1);
		--mlMipLevels;
		mbUseMipMaps = mlMipLevels > 1;
		mlFaceStride = mlFrameSize = lNewSize;
		mlMemorySize = (int)lNewSize;
		return true;
	}

#if defined(HPL2_PS3_FRAME_DUMPS)
	// Picture build: shrinks the biggest textures as if memory was short, and
	// compares every word with the original.
	void PS3DropTest(int alCount)
	{
		std::vector<std::pair<int, cTextureRSX*> > vBig;
		for(std::set<cTextureRSX*>::iterator it = gsetTextures.begin(); it != gsetTextures.end(); ++it)
			if((*it)->CanDropTopLevel()) vBig.push_back(std::make_pair((*it)->GetMemorySize(), *it));
		std::sort(vBig.begin(), vBig.end());
		cRSXDevice* pDevice = cRSXDevice::Get();
		pDevice->WaitIdle();
		gbCheckDrops = true;
		glDropWords = glDropWrong = 0;
		int lDone = 0;
		for(; lDone < alCount && vBig.empty() == false; vBig.pop_back())
			if(vBig.back().second->DropTopLevel()) ++lDone;
		gbCheckDrops = false;
		pDevice->ReleaseAllFreed();
		pDevice->MarkTexturesDirty();
		Log("[ps3 droptest] %d textures at half size, %u of %u words wrong\n", lDone, glDropWrong, glDropWords);
	}
#else
	void PS3DropTest(int) {}
#endif

	void PS3MakeRoomInVideoMemory(unsigned int alBytes)
	{
		cRSXDevice* pDevice = cRSXDevice::Get();
		if(pDevice == NULL) return;
		pDevice->ReleaseAllFreed();
		int lDropped = 0;
		unsigned int lSaved = 0;
		while(pDevice->HasLocalRoom(alBytes) == false && lDropped < 200)
		{
			// The biggest one loses the least that can be seen.
			std::vector<std::pair<int, cTextureRSX*> > vBig;
			for(std::set<cTextureRSX*>::iterator it = gsetTextures.begin(); it != gsetTextures.end(); ++it)
				if((*it)->CanDropTopLevel()) vBig.push_back(std::make_pair((*it)->GetMemorySize(), *it));
			if(vBig.empty()) break;
			std::sort(vBig.begin(), vBig.end());
			bool bAny = false;
			for(int i = 0; i < 4 && vBig.empty() == false;)
			{
				cTextureRSX* pTex = vBig.back().second;
				const int lBefore = vBig.back().first;
				vBig.pop_back();
				if(pTex->DropTopLevel() == false) continue;
				bAny = true;
				++i; ++lDropped;
				lSaved += lBefore - pTex->GetMemorySize();
			}
			pDevice->ReleaseAllFreed();	// waits for the copies
			if(bAny == false) break;
		}
		pDevice->MarkTexturesDirty();
		if(lDropped) Log("[ps3] video memory was short of %u KiB: %d big textures at half size, %u KiB saved\n",
			alBytes / 1024, lDropped, lSaved / 1024);
	}

	bool cTextureRSX::ShareMemory(cTextureRSX* apOwner, int alWidth, int alHeight)
	{
		if(apOwner == NULL || apOwner->CanBeRenderTarget() == false) return false;
		FreeFrames();
		mvSize = cVector3l(alWidth, alHeight, 1);
		mPixelFormat = ePixelFormat_RGBA;
		mbBlockCompressed = mbIsCompressed = mbSwizzled = mbUseMipMaps = false;
		mlGcmFormat = GCM_TEXTURE_FORMAT_A8R8G8B8;
		mlBlockBytes = 4;
		mlPitch = AlignUp((unsigned int)alWidth * 4, 64);
		mlMipLevels = 1;
		mlFaces = 1;
		mlFaceStride = mlFrameSize = AlignUp(mlPitch * alHeight, 128);
		if(mlFrameSize > apOwner->mlFrameSize) return false;
		mvFrames.push_back(apOwner->mvFrames[0]);
		mbSharedMemory = true;
		mlCurrentFrame = 0;
		return true;
	}

	bool PS3ShareTexture(iTexture* apTexture, iTexture* apOwner, int alWidth, int alHeight)
	{
		return static_cast<cTextureRSX*>(apTexture)->ShareMemory(static_cast<cTextureRSX*>(apOwner), alWidth, alHeight);
	}

	bool cTextureRSX::ShareDepth(cDepthStencilBufferRSX* apDepth, bool abCompare)
	{
		if(apDepth == NULL || apDepth->IsReady() == false) return false;
		FreeFrames();
		mvSize = cVector3l(apDepth->GetSize().x, apDepth->GetSize().y, 1);
		mPixelFormat = ePixelFormat_RGBA;
		mbBlockCompressed = mbIsCompressed = mbSwizzled = mbUseMipMaps = false;
		mlGcmFormat = abCompare ? GCM_TEXTURE_FORMAT_DEPTH24_D8 : GCM_TEXTURE_FORMAT_A8R8G8B8;
		mlBlockBytes = 4;
		mlPitch = apDepth->GetPitch();
		mlMipLevels = 1;
		mlFaces = 1;
		mlFaceStride = mlFrameSize = mlPitch * mvSize.y;
		mvFrames.push_back(apDepth->GetData());
		mbSharedMemory = true;
		mbDepth = abCompare;
		mlCurrentFrame = 0;
		return true;
	}

	bool PS3ShareDepth(iTexture* apTexture, iDepthStencilBuffer* apDepth, bool abCompare)
	{
		return static_cast<cTextureRSX*>(apTexture)->ShareDepth(static_cast<cDepthStencilBufferRSX*>(apDepth), abCompare);
	}

	iDepthStencilBuffer* gpPS3DepthOwner = NULL;

	unsigned int cTextureRSX::GetLevelOffset(int alFace, int alLevel) const
	{
		unsigned int lOffset = mlFaceStride * alFace;
		for(int l = 0; l < alLevel; ++l)
		{
			const int lw = GetLevelDim(mvSize.x, l), lh = GetLevelDim(mvSize.y, l), ld = GetLevelDim(mvSize.z, l);
			if(mbBlockCompressed)
				lOffset += mbSwizzled ? BlockDim(lw) * BlockDim(lh) * mlBlockBytes * ld
									  : mlPitch * BlockDim(lh) * ld;
			else
				lOffset += mbSwizzled ? (unsigned int)lw * lh * 4 * ld : mlPitch * lh * ld;
		}
		return lOffset;
	}

	bool cTextureRSX::UploadLevel(int alFrame, int alFace, int alLevel, const unsigned char* apData,
								  ePixelFormat aSrcFormat, int alSrcW, int alSrcH, int alSrcD)
	{
		if(apData == NULL || alFrame >= (int)mvFrames.size() || alLevel >= mlMipLevels) return false;
		unsigned char* pDst = (unsigned char*)mvFrames[alFrame] + GetLevelOffset(alFace, alLevel);
		const int lw = GetLevelDim(mvSize.x, alLevel), lh = GetLevelDim(mvSize.y, alLevel);
		const int ld = GetLevelDim(mvSize.z, alLevel);
		if(alSrcW != lw || alSrcH != lh || alSrcD != ld) return false;

		if(mbBlockCompressed)
		{
			if(IsCompressedFormat(aSrcFormat) == false) return false;
			const unsigned int lRowBytes = BlockDim(lw) * mlBlockBytes;
			const unsigned int lDstPitch = mbSwizzled ? lRowBytes : mlPitch;
			const int lRows = BlockDim(lh) * ld;
			if(lDstPitch == lRowBytes)
				memcpy(pDst, apData, lRowBytes * lRows);
			else
				for(int r = 0; r < lRows; ++r)
					memcpy(pDst + r * lDstPitch, apData + r * lRowBytes, lRowBytes);
		}
		else
		{
			const int lBpp = SourceBytesPerPixel(aSrcFormat);
			if(lBpp == 0) return false;
			std::vector<unsigned char> vRow(lw * 4);
			const int lLog2W = Log2(lw), lLog2H = Log2(lh);
			for(int r = 0; r < lh * ld; ++r)
			{
				ConvertRowToARGB(&vRow[0], apData + (size_t)r * lw * lBpp, lw, aSrcFormat);
				if(mbSwizzled)
				{
					const uint32_t* pSrcRow = (const uint32_t*)&vRow[0];
					uint32_t* pDstWords = (uint32_t*)pDst;
					for(int x = 0; x < lw; ++x) pDstWords[SwizzleIndex(x, r, lLog2W, lLog2H)] = pSrcRow[x];
				}
				else
					memcpy(pDst + r * mlPitch, &vRow[0], lw * 4);
			}
		}
		cRSXDevice::Get()->MarkTexturesDirty();
		return true;
	}

	bool cTextureRSX::UploadBitmap(cBitmap* apBmp, int alFrame, int alFace)
	{
		const ePixelFormat srcFormat = apBmp->GetPixelFormat();
		const int lImage = (mType == eTextureType_CubeMap && apBmp->GetNumOfImages() == 6) ? alFace : 0;
		const int lSrcMips = apBmp->GetNumOfMipMaps() > 0 ? apBmp->GetNumOfMipMaps() : 1;
		const cVector3l& vBmpSize = apBmp->GetSize();
		const int lBmpDepth = vBmpSize.z > 0 ? vBmpSize.z : 1;

		// Source mips that were skipped for the texture-quality setting.
		int lSkip = 0;
		while(GetLevelDim(vBmpSize.x, lSkip) > mvSize.x || GetLevelDim(vBmpSize.y, lSkip) > mvSize.y) ++lSkip;

		const int lAvailable = lSrcMips - lSkip;
		for(int l = 0; l < mlMipLevels && l < lAvailable; ++l)
		{
			cBitmapData* pData = apBmp->GetData(lImage, l + lSkip);
			if(pData == NULL || pData->mpData == NULL) return false;
			if(UploadLevel(alFrame, alFace, l, pData->mpData, srcFormat,
						   GetLevelDim(vBmpSize.x, l + lSkip), GetLevelDim(vBmpSize.y, l + lSkip),
						   mType == eTextureType_3D ? GetLevelDim(lBmpDepth, l + lSkip) : 1) == false)
				return false;
		}

		// Uncompressed textures that should be mipmapped but came with one
		// level get a box-filtered chain, like gluBuild2DMipmaps.
		if(lAvailable < mlMipLevels)
		{
			if(mbBlockCompressed || lAvailable != 1 || mType == eTextureType_3D)
			{
				mlMipLevels = lAvailable;
				return true;
			}
			cBitmapData* pData = apBmp->GetData(lImage, lSkip);
			int w = mvSize.x, h = mvSize.y;
			std::vector<unsigned char> vLevel(w * h * 4), vNext;
			const int lBpp = SourceBytesPerPixel(srcFormat);
			for(int r = 0; r < h; ++r)
				ConvertRowToARGB(&vLevel[r * w * 4], pData->mpData + (size_t)r * w * lBpp, w, srcFormat);
			for(int l = 1; l < mlMipLevels; ++l)
			{
				const int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
				vNext.resize(nw * nh * 4);
				DownsampleARGB(&vLevel[0], w, h, &vNext[0]);
				UploadLevel(alFrame, alFace, l, &vNext[0], ePixelFormat_LastEnum, nw, nh, 1);
				vLevel.swap(vNext);
				w = nw; h = nh;
			}
		}
		return true;
	}

	//-----------------------------------------------------------------------

	namespace
	{
		// Size after the engine's texture-quality downscale, which on RSX
		// only drops mip levels that the bitmap already has.
		cVector3l DownscaledSize(cBitmap* apBmp, unsigned int alLevels, const cVector3l& avMinSize, int* apSkipped)
		{
			cVector3l vSize = apBmp->GetSize();
			int lSkipped = 0;
			const int lMips = apBmp->GetNumOfMipMaps();
			for(unsigned int i = 0; i < alLevels && lSkipped + 1 < lMips; ++i)
			{
				if(vSize.x / 2 < avMinSize.x || vSize.y / 2 < avMinSize.y) break;
				vSize.x /= 2; vSize.y /= 2;
				if(vSize.z > 1) vSize.z /= 2;
				++lSkipped;
			}
			if(apSkipped) *apSkipped = lSkipped;
			return vSize;
		}

		int WantedMipLevels(cBitmap* apBmp, bool abUseMipMaps, int alSkipped)
		{
			const int lMips = apBmp->GetNumOfMipMaps() > 0 ? apBmp->GetNumOfMipMaps() : 1;
			if(lMips > 1) return lMips - alSkipped;
			return abUseMipMaps ? 32 : 1;
		}
	}

	bool cTextureRSX::AllocateForBitmap(cVector3l avSize, cBitmap* apBmp, int alSkipped, int alFrames)
	{
		mbAllocForUpload = true;
		const bool bMipMaps = mbUseMipMaps;	// Allocate changes it
		bool bMadeRoom = false;
		for(;;)
		{
			if(Allocate(avSize, apBmp->GetPixelFormat(), WantedMipLevels(apBmp, bMipMaps, alSkipped), alFrames)) return true;
			// Rather the biggest ones at half size than this one tiny.
			if(bMadeRoom == false)
			{
				bMadeRoom = true;
				PS3MakeRoomInVideoMemory(8 * 1024 * 1024);
				continue;
			}
			if(alSkipped + 1 >= apBmp->GetNumOfMipMaps() || avSize.x < 128 || avSize.y < 128)
			{
				Error("RSX texture '%s': no memory\n", msName.c_str());
				return false;
			}
			avSize.x /= 2; avSize.y /= 2;
			if(avSize.z > 1) avSize.z /= 2;
			++alSkipped;
			Log("[ps3] memory is short: '%s' at %dx%d\n", msName.c_str(), avSize.x, avSize.y);
		}
	}

	bool cTextureRSX::CreateFromBitmap(cBitmap* pBmp)
	{
		if(pBmp == NULL) return false;
		if(mType == eTextureType_CubeMap && pBmp->GetNumOfImages() < 6)
		{
			Error("RSX texture '%s': a cube map needs six images\n", msName.c_str());
			return false;
		}
		int lSkipped = 0;
		const cVector3l vSize = DownscaledSize(pBmp, mlSizeDownScaleLevel, mvMinDownScaleSize, &lSkipped);
		if(AllocateForBitmap(vSize, pBmp, lSkipped, 1) == false)
			return false;
		for(int f = 0; f < mlFaces; ++f)
			if(UploadBitmap(pBmp, 0, f) == false)
			{
				Error("RSX texture '%s': upload failed\n", msName.c_str());
				return false;
			}
		return true;
	}

	bool cTextureRSX::CreateAnimFromBitmapVec(std::vector<cBitmap*> *avBitmaps)
	{
		if(avBitmaps == NULL || avBitmaps->empty() || (*avBitmaps)[0] == NULL) return false;
		cBitmap* pFirst = (*avBitmaps)[0];
		int lSkipped = 0;
		const cVector3l vSize = DownscaledSize(pFirst, mlSizeDownScaleLevel, mvMinDownScaleSize, &lSkipped);
		if(AllocateForBitmap(vSize, pFirst, lSkipped, (int)avBitmaps->size()) == false)
			return false;
		for(size_t i = 0; i < avBitmaps->size(); ++i)
		{
			cBitmap* pBmp = (*avBitmaps)[i];
			if(pBmp == NULL || pBmp->GetPixelFormat() != pFirst->GetPixelFormat() ||
			   pBmp->GetSize() != pFirst->GetSize() || UploadBitmap(pBmp, (int)i, 0) == false)
			{
				Error("RSX texture '%s': animation frame %d does not match the first\n", msName.c_str(), (int)i);
				return false;
			}
		}
		return true;
	}

	bool cTextureRSX::CreateCubeFromBitmapVec(std::vector<cBitmap*> *avBitmaps)
	{
		if(avBitmaps == NULL || avBitmaps->size() < 6) return false;
		for(int i = 0; i < 6; ++i) if((*avBitmaps)[i] == NULL) return false;
		cBitmap* pFirst = (*avBitmaps)[0];
		int lSkipped = 0;
		const cVector3l vSize = DownscaledSize(pFirst, mlSizeDownScaleLevel, mvMinDownScaleSize, &lSkipped);
		if(AllocateForBitmap(vSize, pFirst, lSkipped, 1) == false)
			return false;
		for(int f = 0; f < 6; ++f)
		{
			cBitmap* pBmp = (*avBitmaps)[f];
			if(pBmp->GetPixelFormat() != pFirst->GetPixelFormat() || pBmp->GetSize() != pFirst->GetSize() ||
			   UploadBitmap(pBmp, 0, f) == false)
			{
				Error("RSX texture '%s': cube face %d does not match the first\n", msName.c_str(), f);
				return false;
			}
		}
		return true;
	}

	bool cTextureRSX::CreateFromRawData(const cVector3l &avSize, ePixelFormat aPixelFormat, unsigned char *apData)
	{
		mbAllocForUpload = apData != NULL;
		if(Allocate(avSize, aPixelFormat, mbUseMipMaps && apData ? 32 : 1, 1) == false) return false;
		if(apData == NULL)
		{
			// Render targets and textures filled later start out black.
			memset(mvFrames[0], 0, mlFrameSize);
			mlMipLevels = 1;
			return true;
		}
		const int lBpp = mbBlockCompressed ? 0 : SourceBytesPerPixel(aPixelFormat);
		for(int f = 0; f < mlFaces; ++f)
		{
			const unsigned char* pFace = apData + (size_t)f * avSize.x * avSize.y * lBpp;
			if(UploadLevel(0, f, 0, pFace, aPixelFormat, mvSize.x, mvSize.y, mvSize.z) == false) return false;
		}
		if(mlMipLevels > 1 && mlFaces == 1 && mType != eTextureType_3D)
		{
			int w = mvSize.x, h = mvSize.y;
			std::vector<unsigned char> vLevel(w * h * 4), vNext;
			for(int r = 0; r < h; ++r)
				ConvertRowToARGB(&vLevel[r * w * 4], apData + (size_t)r * w * lBpp, w, aPixelFormat);
			for(int l = 1; l < mlMipLevels; ++l)
			{
				const int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
				vNext.resize(nw * nh * 4);
				DownsampleARGB(&vLevel[0], w, h, &vNext[0]);
				UploadLevel(0, 0, l, &vNext[0], ePixelFormat_LastEnum, nw, nh, 1);
				vLevel.swap(vNext);
				w = nw; h = nh;
			}
		}
		else
		{
			mlMipLevels = 1;
		}
		return true;
	}

	void cTextureRSX::SetRawData(int alLevel, const cVector3l& avOffset, const cVector3l& avSize,
								 ePixelFormat aPixelFormat, void *apData)
	{
		if(IsReady() == false || apData == NULL || mbBlockCompressed || alLevel >= mlMipLevels) return;
		const int lBpp = SourceBytesPerPixel(aPixelFormat);
		if(lBpp == 0) return;
		const int lw = GetLevelDim(mvSize.x, alLevel), lh = GetLevelDim(mvSize.y, alLevel);
		if(avOffset.x < 0 || avOffset.y < 0 || avOffset.x + avSize.x > lw || avOffset.y + avSize.y > lh) return;

		unsigned char* pBase = (unsigned char*)mvFrames[0] + GetLevelOffset(0, alLevel);
		const unsigned char* pSrc = (const unsigned char*)apData;
		const int lDepth = avSize.z > 0 ? avSize.z : 1;
		std::vector<unsigned char> vRow(avSize.x * 4);
		const int lLog2W = Log2(lw), lLog2H = Log2(lh);
		for(int z = 0; z < lDepth; ++z)
			for(int y = 0; y < avSize.y; ++y)
			{
				if(mbSwizzled)
				{
					ConvertRowToARGB(&vRow[0], pSrc, avSize.x, aPixelFormat);
					const uint32_t* pSrcRow = (const uint32_t*)&vRow[0];
					uint32_t* pDstWords = (uint32_t*)pBase;
					for(int x = 0; x < avSize.x; ++x)
						pDstWords[SwizzleIndex(avOffset.x + x, avOffset.y + y, lLog2W, lLog2H)] = pSrcRow[x];
				}
				else
				{
					unsigned char* pDst = pBase + ((size_t)(avOffset.z + z) * lh + avOffset.y + y) * mlPitch +
										  avOffset.x * 4;
					ConvertRowToARGB(pDst, pSrc, avSize.x, aPixelFormat);
				}
				pSrc += avSize.x * lBpp;
			}
		cRSXDevice::Get()->MarkTexturesDirty();
	}

	//-----------------------------------------------------------------------

	bool cTextureRSX::GetGcmTexture(_gcmTexture* apTex, bool abIgnoreForceOpaque) const
	{
		if(IsReady() == false) return false;
		int lFrame = mlCurrentFrame;
		if(lFrame < 0 || lFrame >= (int)mvFrames.size()) lFrame = 0;

		gcmTexture& tex = *apTex;
		memset(&tex, 0, sizeof(tex));
		tex.format = mlGcmFormat | (mbSwizzled ? GCM_TEXTURE_FORMAT_SWZ : GCM_TEXTURE_FORMAT_LIN) |
					 (mType == eTextureType_Rect ? GCM_TEXTURE_FORMAT_UNRM : GCM_TEXTURE_FORMAT_NRM);
		tex.mipmap = (u8)mlMipLevels;
		tex.dimension = mType == eTextureType_3D ? GCM_TEXTURE_DIMS_3D : GCM_TEXTURE_DIMS_2D;
		tex.cubemap = mType == eTextureType_CubeMap ? GCM_TRUE : GCM_FALSE;
		tex.remap = (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
					(GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
					(GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
					((mbForceOpaqueAlpha && !abIgnoreForceOpaque ? GCM_TEXTURE_REMAP_TYPE_ONE : GCM_TEXTURE_REMAP_TYPE_REMAP)
						<< GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
					(GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) |
					(GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
					(GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) |
					(GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT);
		tex.width = (u16)mvSize.x;
		tex.height = (u16)mvSize.y;
		tex.depth = (u16)(mType == eTextureType_3D ? mvSize.z : 1);
		const unsigned int lDataOffset = cRSXDevice::Get()->GetOffset(mvFrames[lFrame]);
		tex.location = (lDataOffset & cRSXDevice::kHostOffset) ? GCM_LOCATION_CELL : GCM_LOCATION_RSX;
		tex.pitch = mbSwizzled ? 0 : mlPitch;
		tex.offset = lDataOffset & ~cRSXDevice::kHostOffset;
		return true;
	}

	bool cTextureRSX::CanBeRenderTarget() const
	{
		return IsReady() && (cRSXDevice::Get()->GetOffset(mvFrames[0]) & cRSXDevice::kHostOffset) == 0 &&
			   mbBlockCompressed == false && mbSwizzled == false && mType != eTextureType_3D &&
			   mType != eTextureType_CubeMap;
	}

	unsigned int cTextureRSX::GetSurfaceOffset() const
	{
		return IsReady() ? cRSXDevice::Get()->GetOffset(mvFrames[0]) : 0;
	}

	//-----------------------------------------------------------------------

	void cTextureRSX::Update(float afTimeStep)
	{
		const int lFrames = (int)mvFrames.size();
		if(lFrames <= 1) return;

		const float fMax = (float)lFrames;
		mfTimeCount += afTimeStep * (1.0f / mfFrameTime) * mfTimeDir;
		if(mfTimeDir > 0 && mfTimeCount >= fMax)
		{
			if(mAnimMode == eTextureAnimMode_Loop)
				mfTimeCount = 0;
			else { mfTimeCount = fMax - 1.0f; mfTimeDir = -1.0f; }
		}
		else if(mfTimeDir < 0 && mfTimeCount < 0)
		{
			mfTimeCount = 1.0f;
			mfTimeDir = 1.0f;
		}
		mlCurrentFrame = (int)mfTimeCount;
		if(mlCurrentFrame >= lFrames) mlCurrentFrame = lFrames - 1;
		if(mlCurrentFrame < 0) mlCurrentFrame = 0;
	}

	void cTextureRSX::NextFrame()
	{
		const int lFrames = (int)mvFrames.size();
		mfTimeCount += mfTimeDir;
		if(lFrames > 0) mlCurrentFrame = ((int)mfTimeCount % lFrames + lFrames) % lFrames;
	}

	void cTextureRSX::PrevFrame()
	{
		const int lFrames = (int)mvFrames.size();
		mfTimeCount -= mfTimeDir;
		if(lFrames > 0) mlCurrentFrame = ((int)mfTimeCount % lFrames + lFrames) % lFrames;
	}

	//////////////////////////////////////////////////////////////////////////
	// DEPTH STENCIL BUFFER
	//////////////////////////////////////////////////////////////////////////

	cDepthStencilBufferRSX::cDepthStencilBufferRSX(const cVector2l& avSize, int alDepthBits, int alStencilBits)
		: iDepthStencilBuffer(avSize, alDepthBits, alStencilBits), mpData(NULL), mlOffset(0), mlPitch(0), mbShared(false)
	{
		// Always Z24S8: the RSX's packed depth/stencil format.
		cRSXDevice* pDevice = cRSXDevice::Get();
		if(pDevice == NULL || avSize.x <= 0 || avSize.y <= 0) return;
		mlPitch = AlignUp((unsigned int)avSize.x * 4, 64);
		cDepthStencilBufferRSX* pOwner = static_cast<cDepthStencilBufferRSX*>(gpPS3DepthOwner);
		if(pOwner && pOwner->mpData && mlPitch * avSize.y <= pOwner->mlPitch * pOwner->GetSize().y)
		{
			mpData = pOwner->mpData;
			mbShared = true;
		}
		else
			mpData = pDevice->AllocLocal(mlPitch * avSize.y, 4096);
		if(mpData) mlOffset = pDevice->GetOffset(mpData);
	}

	cDepthStencilBufferRSX::~cDepthStencilBufferRSX()
	{
		if(mpData && mbShared == false && cRSXDevice::Get()) cRSXDevice::Get()->FreeLocal(mpData);
	}

	//////////////////////////////////////////////////////////////////////////
	// FRAME BUFFER
	//////////////////////////////////////////////////////////////////////////

	void cFrameBufferRSX::SetTexture2D(int alColorIdx, iTexture *apTexture, int alMipmapLevel)
	{
		(void)alMipmapLevel;
		if(alColorIdx < 0 || alColorIdx >= kMaxDrawColorBuffers) return;
		mpColorBuffer[alColorIdx] = apTexture;
		if(apTexture && alColorIdx == 0) mvSize = apTexture->GetSizeInt2D();
		mbValid = false;
	}

	void cFrameBufferRSX::SetTexture3D(int alColorIdx, iTexture *apTexture, int alZ, int alMipmapLevel)
	{
		(void)alZ;
		// Slices of 3D textures are not render targets on this backend;
		// CompileAndValidate rejects the attachment.
		SetTexture2D(alColorIdx, apTexture, alMipmapLevel);
	}

	void cFrameBufferRSX::SetTextureCubeMap(int alColorIdx, iTexture *apTexture, int alFace, int alMipmapLevel)
	{
		(void)alFace;
		SetTexture2D(alColorIdx, apTexture, alMipmapLevel);
	}

	void cFrameBufferRSX::SetDepthTexture2D(iTexture *apTexture, int alMipmapLevel)
	{
		(void)alMipmapLevel;
		mpDepthBuffer = apTexture;
		mpStencilBuffer = NULL;
		mbValid = false;
	}

	void cFrameBufferRSX::SetDepthTextureCubeMap(iTexture *apTexture, int alFace, int alMipmapLevel)
	{
		(void)alFace;
		SetDepthTexture2D(apTexture, alMipmapLevel);
	}

	void cFrameBufferRSX::SetDepthStencilBuffer(iDepthStencilBuffer* apBuffer)
	{
		mpDepthBuffer = apBuffer;
		mpStencilBuffer = apBuffer;
		if(apBuffer && mvSize.x < 0) mvSize = apBuffer->GetSize();
		mbValid = false;
	}

	cTextureRSX* cFrameBufferRSX::GetColorTexture(int alIdx) const
	{
		if(mpColorBuffer[alIdx] == NULL ||
		   mpColorBuffer[alIdx]->GetFrameBufferAttachmentType() != eFrameBufferAttachment_Texture)
			return NULL;
		return dynamic_cast<cTextureRSX*>(mpColorBuffer[alIdx]);
	}

	cDepthStencilBufferRSX* cFrameBufferRSX::GetDepthStencil() const
	{
		if(mpDepthBuffer == NULL ||
		   mpDepthBuffer->GetFrameBufferAttachmentType() != eFrameBufferAttachment_RenderBuffer)
			return NULL;
		return dynamic_cast<cDepthStencilBufferRSX*>(mpDepthBuffer);
	}

	bool cFrameBufferRSX::CompileAndValidate()
	{
		mbValid = false;
		cTextureRSX* pColor = GetColorTexture(0);
		if(pColor == NULL || pColor->CanBeRenderTarget() == false)
		{
			Error("RSX framebuffer '%s': colour 0 must be an uncompressed 2D texture\n", msName.c_str());
			return false;
		}
		for(int i = 1; i < kMaxDrawColorBuffers; ++i)
			if(mpColorBuffer[i] != NULL)
				Warning("RSX framebuffer '%s': only colour target 0 is drawn to\n", msName.c_str());
		if(mpDepthBuffer)
		{
			cDepthStencilBufferRSX* pDepth = GetDepthStencil();
			if(pDepth == NULL || pDepth->IsReady() == false)
			{
				Error("RSX framebuffer '%s': depth must be a depth/stencil buffer\n", msName.c_str());
				return false;
			}
			if(pDepth->GetWidth() < pColor->GetWidth() || pDepth->GetHeight() < pColor->GetHeight())
			{
				Error("RSX framebuffer '%s': depth buffer is smaller than the colour target\n", msName.c_str());
				return false;
			}
		}
		mvSize = pColor->GetSizeInt2D();
		mbValid = true;
		return true;
	}

	//////////////////////////////////////////////////////////////////////////
	// GPU SHADER
	//////////////////////////////////////////////////////////////////////////

	bool cGpuShaderRSX::CreateFromFile(const tWString& asFile, const tString& asEntry, bool abPrintInfoIfFail)
	{
		(void)asFile; (void)asEntry;
		// File-based shaders are the desktop deferred renderer's GLSL; the
		// RSX runs only the offline-compiled catalog.
		if(abPrintInfoIfFail)
			Log(" RSX: shader '%s' has no offline RSX build (file shaders are not used on PS3)\n",
				msName.c_str());
		return false;
	}

	bool cGpuShaderRSX::CreateFromString(const char *apStringData, const tString& asEntry, bool abPrintInfoIfFail)
	{
		mpEntry = NULL;
		if(apStringData == NULL || asEntry != "main") return false;
		const uint64_t lHash = VitaGxmForwardShaderSourceFnv1a64(apStringData, strlen(apStringData));
		mpEntry = RSXFindShaderBySourceHash(lHash, GetType() == eGpuShaderType_Fragment);
		if(mpEntry == NULL && abPrintInfoIfFail)
			Error("RSX: shader '%s' (source hash %016llx) is not in the offline catalog; "
				  "rerun ps3/tools/gen_rsx_shaders.sh\n", msName.c_str(), (unsigned long long)lHash);
		return mpEntry != NULL;
	}

	bool cGpuShaderRSX::CreateFromCatalogName(const char* apName)
	{
		mpEntry = RSXFindShaderByName(apName);
		if(mpEntry && mpEntry->mbFragment != (GetType() == eGpuShaderType_Fragment)) mpEntry = NULL;
		return mpEntry != NULL;
	}

	const unsigned char* cGpuShaderRSX::GetImage() const
	{
		return mpEntry ? mpEntry->mpData : NULL;
	}

	const char* cGpuShaderRSX::GetCatalogName() const
	{
		return mpEntry ? mpEntry->mpName : NULL;
	}

	//////////////////////////////////////////////////////////////////////////
	// GPU PROGRAM
	//////////////////////////////////////////////////////////////////////////

	cGpuProgramRSX* cGpuProgramRSX::mpCurrent = NULL;

	const char* cGpuProgramRSX::GetFragmentName() const
	{
		const char* pName = mpShader[eGpuShaderType_Fragment]
			? static_cast<cGpuShaderRSX*>(mpShader[eGpuShaderType_Fragment])->GetCatalogName() : NULL;
		return pName ? pName : msName.c_str();
	}
	int cGpuProgramRSX::GetFragmentInstructions() const { return mpFP ? mpFP->num_insn : 0; }

	cGpuProgramRSX::cGpuProgramRSX(const tString& asName, eGpuProgramFormat aFormat)
		: iGpuProgram(asName, aFormat), mbLinked(false), mlLinkId(0), mpVP(NULL), mpFP(NULL), mpVPUcode(NULL),
		  mlMvpUniform(-1), mlModelViewUniform(-1), mlNormalMatrixUniform(-1),
		  mbFPDirty(true), mlFPFrame(0), mlFPOffset(0), mbVPConstsDirty(true)
	{
		for(int i = 0; i < eRSXAttrib_LastEnum; ++i) mvAttribIndex[i] = -1;
	}

	cGpuProgramRSX::~cGpuProgramRSX()
	{
		if(mpCurrent == this) mpCurrent = NULL;
	}

	void cGpuProgramRSX::ResetLink()
	{
		mbLinked = false;
		mpVP = NULL;
		mpFP = NULL;
		mpVPUcode = NULL;
		mvUniforms.clear();
		mvSamplers.clear();
		mvFPUcode.clear();
		for(int i = 0; i < eRSXAttrib_LastEnum; ++i) mvAttribIndex[i] = -1;
		mlMvpUniform = mlModelViewUniform = mlNormalMatrixUniform = -1;
		mlMatrixSerial = 0;
	}

	bool cGpuProgramRSX::Link()
	{
		ResetLink();
		cGpuShaderRSX* pVS = static_cast<cGpuShaderRSX*>(mpShader[eGpuShaderType_Vertex]);
		cGpuShaderRSX* pFS = static_cast<cGpuShaderRSX*>(mpShader[eGpuShaderType_Fragment]);
		if(pVS == NULL || pFS == NULL || pVS->IsValid() == false || pFS->IsValid() == false)
		{
			Error("RSX program '%s' needs a vertex and a fragment program from the catalog\n", msName.c_str());
			return false;
		}

		mpVP = (rsxVertexProgram*)pVS->GetImage();
		mpFP = (rsxFragmentProgram*)pFS->GetImage();

		u32 lSize = 0;
		rsxVertexProgramGetUCode(mpVP, &mpVPUcode, &lSize);
		void* pFPUcode = NULL;
		rsxFragmentProgramGetUCode(mpFP, &pFPUcode, &lSize);
		mvFPUcode.resize((lSize + 3) / 4);
		memcpy(&mvFPUcode[0], pFPUcode, lSize);

		/////////////////////////
		// Attributes
		static const char* vAttribNames[eRSXAttrib_LastEnum] = {
			"aPosition", "aNormal", "aColor", "aTexCoord0", "aTangent" };
		// Looked up by hand: librsx declares rsxVertexProgramGetAttribIndex
		// without defining it, and its name lookup goes through newlib's
		// locale-dependent strcasecmp.
		{
			rsxProgramAttrib* pVAttribs = rsxVertexProgramGetAttribs(mpVP);
			const int lNumVAttribs = rsxVertexProgramGetNumAttrib(mpVP);
			for(int i = 0; i < eRSXAttrib_LastEnum; ++i)
			{
				mvAttribIndex[i] = -1;
				for(int a = 0; a < lNumVAttribs; ++a)
				{
					if(pVAttribs[a].name_off == 0) continue;
					if(strcmp((const char*)mpVP + pVAttribs[a].name_off, vAttribNames[i]) == 0)
					{
						mvAttribIndex[i] = (int)pVAttribs[a].index;
						break;
					}
				}
			}
		}

		/////////////////////////
		// Uniforms
		for(int stage = 0; stage < 2; ++stage)
		{
			const bool bFragment = stage == 1;
			const unsigned char* pBase = bFragment ? (const unsigned char*)mpFP : (const unsigned char*)mpVP;
			rsxProgramConst* pConsts = bFragment ? rsxFragmentProgramGetConsts(mpFP) : rsxVertexProgramGetConsts(mpVP);
			const int lNum = bFragment ? rsxFragmentProgramGetNumConst(mpFP) : rsxVertexProgramGetNumConst(mpVP);
			for(int i = 0; i < lNum; ++i)
			{
				rsxProgramConst* pConst = &pConsts[i];
				if(pConst->name_off == 0 || pConst->is_internal) continue;
				const unsigned int lFloats = FloatsForParamType(pConst->type, pConst->count);
				if(lFloats == 0) continue;

				cUniform uniform;
				uniform.msName = (const char*)(pBase + pConst->name_off);
				uniform.mbFragment = bFragment;
				uniform.mlType = pConst->type;
				uniform.mlFloats = lFloats;
				uniform.mpConst = pConst;
				memset(uniform.mvValues, 0, sizeof(uniform.mvValues));
				// Matrices start as identity, like a fresh GL uniform would
				// not; it keeps an unset UV matrix harmless.
				if(lFloats == 16)
					uniform.mvValues[0] = uniform.mvValues[5] = uniform.mvValues[10] = uniform.mvValues[15] = 1.0f;
				uniform.mbDirty = true;
				uniform.mlTwin = -1;
				mvUniforms.push_back(uniform);
			}
		}
		for(size_t i = 0; i < mvUniforms.size(); ++i)
			for(size_t j = 0; j < mvUniforms.size(); ++j)
				if(i != j && mvUniforms[i].mbFragment != mvUniforms[j].mbFragment &&
				   mvUniforms[i].msName == mvUniforms[j].msName)
					mvUniforms[i].mlTwin = (int)j;
		for(size_t i = 0; i < mvUniforms.size(); ++i)
			if(mvUniforms[i].mbFragment) PatchFragmentConstant(mvUniforms[i]);

		/////////////////////////
		// Samplers
		rsxProgramAttrib* pAttribs = rsxFragmentProgramGetAttribs(mpFP);
		const int lNumAttribs = rsxFragmentProgramGetNumAttrib(mpFP);
		for(int i = 0; i < lNumAttribs; ++i)
		{
			const unsigned int lType = pAttribs[i].type;
			if(lType < PARAM_SAMPLER1D || lType > PARAM_SAMPLERRECT) continue;
			cSampler sampler;
			sampler.msName = (const char*)((const unsigned char*)mpFP + pAttribs[i].name_off);
			sampler.mlUnit = (int)pAttribs[i].index;
			sampler.mbCube = lType == PARAM_SAMPLERCUBE;
			sampler.mlSourceUnit = sampler.mlUnit;
			{
				std::map<tString, int>::const_iterator it = mmapSamplerRequests.find(sampler.msName);
				if(it != mmapSamplerRequests.end()) sampler.mlSourceUnit = it->second;
			}
			if(sampler.mlUnit < 0 || sampler.mlUnit >= kMaxTextureUnits)
			{
				Error("RSX program '%s': sampler '%s' uses texture unit %d\n", msName.c_str(),
					  sampler.msName.c_str(), sampler.mlUnit);
				ResetLink();
				return false;
			}
			mvSamplers.push_back(sampler);
		}

		mlMvpUniform = FindUniform("gl_ModelViewProjectionMatrix");
		mlModelViewUniform = FindUniform("gl_ModelViewMatrix");
		mlNormalMatrixUniform = FindUniform("gl_NormalMatrix");

		mbFPDirty = true;
		mbVPConstsDirty = true;
		mlFPFrame = 0;
		static uint32_t lNextLinkId = 1;
		mlLinkId = lNextLinkId++;
		mbLinked = true;
		return true;
	}

	void cGpuProgramRSX::Bind()
	{
		if(mbLinked) mpCurrent = this;
	}

	void cGpuProgramRSX::UnBind()
	{
		if(mpCurrent == this) mpCurrent = NULL;
	}

	bool cGpuProgramRSX::SetSamplerToUnit(const tString& asSamplerName, int alUnit)
	{
		// The RSX unit is fixed in the compiled ucode (TEXUNIT, or cgc's own
		// order when the source gives none). Remember which engine unit feeds
		// the sampler instead, and bind across at draw time.
		if(alUnit < 0 || alUnit >= kMaxTextureUnits) return false;
		mmapSamplerRequests[asSamplerName] = alUnit;
		for(size_t i = 0; i < mvSamplers.size(); ++i)
			if(mvSamplers[i].msName == asSamplerName)
			{
				mvSamplers[i].mlSourceUnit = alUnit;
				return true;
			}
		return false;
	}

	//-----------------------------------------------------------------------

	int cGpuProgramRSX::FindUniform(const tString& asName) const
	{
		for(size_t i = 0; i < mvUniforms.size(); ++i)
			if(mvUniforms[i].msName == asName) return (int)i;
		return -1;
	}

	int cGpuProgramRSX::UniformForVar(int alVarId) const
	{
		if(alVarId < 0 || alVarId >= (int)mvVarIdToUniform.size()) return -1;
		return mvVarIdToUniform[alVarId];
	}

	int cGpuProgramRSX::GetVariableId(const tString& asName)
	{
		if(mbLinked == false) return -1;
		const int lUniform = FindUniform(asName);
		if(lUniform < 0) return -1;
		for(size_t i = kFirstDynamicVarId; i < mvVarIdToUniform.size(); ++i)
			if(mvVarIdToUniform[i] == lUniform) return (int)i;
		if(mvVarIdToUniform.size() < (size_t)kFirstDynamicVarId)
			mvVarIdToUniform.resize(kFirstDynamicVarId, -1);
		mvVarIdToUniform.push_back(lUniform);
		return (int)mvVarIdToUniform.size() - 1;
	}

	bool cGpuProgramRSX::GetVariableAsId(const tString& asName, int alId)
	{
		if(mbLinked == false || alId < 0 || alId >= kFirstDynamicVarId) return false;
		const int lUniform = FindUniform(asName);
		if(lUniform < 0) return false;
		if((int)mvVarIdToUniform.size() <= alId) mvVarIdToUniform.resize(alId + 1, -1);
		mvVarIdToUniform[alId] = lUniform;
		return true;
	}

	//-----------------------------------------------------------------------

	void cGpuProgramRSX::PatchFragmentConstant(const cUniform& aUniform)
	{
		// Each fragment constant is embedded in the ucode after every
		// instruction that reads it; the offset table lists those places.
		// Values are stored with the 16-bit halves of each word swapped.
		unsigned int lRows = 1, lStride = aUniform.mlFloats, lComps = aUniform.mlFloats;
		switch(aUniform.mlType)
		{
		case PARAM_FLOAT4x4: lRows = 4; lStride = 4; lComps = 4; break;
		case PARAM_FLOAT3x4: lRows = 3; lStride = 4; lComps = 4; break;
		case PARAM_FLOAT3x3: lRows = 3; lStride = 3; lComps = 3; break;
		case PARAM_FLOAT4x3: lRows = 4; lStride = 3; lComps = 3; break;
		default: break;
		}
		unsigned char* pUcode = (unsigned char*)&mvFPUcode[0];
		for(unsigned int r = 0; r < lRows; ++r)
		{
			const rsxProgramConst* pConst = aUniform.mpConst + r;
			if(pConst->index == 0xffffffff) continue;
			const rsxConstOffsetTable* pTable = rsxFragmentProgramGetConstOffsetTable(mpFP, pConst->index);
			for(u32 i = 0; i < pTable->num; ++i)
			{
				uint32_t* pWords = (uint32_t*)(pUcode + pTable->offset[i]);
				for(unsigned int c = 0; c < lComps; ++c)
					pWords[c] = SwapHalves(aUniform.mvValues[r * lStride + c]);
			}
		}
	}

	bool cGpuProgramRSX::WriteUniform(int alUniform, const float* apValues, unsigned int alCount)
	{
		if(alUniform < 0 || alUniform >= (int)mvUniforms.size()) return false;
		for(int lPass = 0; lPass < 2 && alUniform >= 0; ++lPass)
		{
			cUniform& uniform = mvUniforms[alUniform];
			const unsigned int lCount = alCount < uniform.mlFloats ? alCount : uniform.mlFloats;
			if(memcmp(uniform.mvValues, apValues, lCount * sizeof(float)) != 0)
			{
				memcpy(uniform.mvValues, apValues, lCount * sizeof(float));
				if(uniform.mbFragment)
				{
					PatchFragmentConstant(uniform);
					mbFPDirty = true;
				}
				else
				{
					uniform.mbDirty = true;
					mbVPConstsDirty = true;
				}
			}
			alUniform = uniform.mlTwin;
		}
		return true;
	}

	bool cGpuProgramRSX::WriteMatrix(int alUniform, const cMatrixf& aMtx)
	{
		if(alUniform < 0 || alUniform >= (int)mvUniforms.size()) return false;
		// Register (row of the Cg matrix) i holds column i of the HPL matrix.
		float vValues[16];
		const unsigned int lFloats = mvUniforms[alUniform].mlFloats;
		if(lFloats == 9)
		{
			for(int c = 0; c < 3; ++c)
				for(int r = 0; r < 3; ++r)
					vValues[c * 3 + r] = aMtx.m[r][c];
			return WriteUniform(alUniform, vValues, 9);
		}
		for(int c = 0; c < 4; ++c)
			for(int r = 0; r < 4; ++r)
				vValues[c * 4 + r] = aMtx.m[r][c];
		return WriteUniform(alUniform, vValues, 16);
	}

	bool cGpuProgramRSX::SetInt(int alVarId, int alX)
	{
		const float f = (float)alX;
		return WriteUniform(UniformForVar(alVarId), &f, 1);
	}

	bool cGpuProgramRSX::SetFloat(int alVarId, float afX)
	{
		return WriteUniform(UniformForVar(alVarId), &afX, 1);
	}

	bool cGpuProgramRSX::SetVec2f(int alVarId, float afX, float afY)
	{
		const float v[2] = { afX, afY };
		return WriteUniform(UniformForVar(alVarId), v, 2);
	}

	bool cGpuProgramRSX::SetVec3f(int alVarId, float afX, float afY, float afZ)
	{
		const float v[3] = { afX, afY, afZ };
		return WriteUniform(UniformForVar(alVarId), v, 3);
	}

	bool cGpuProgramRSX::SetVec4f(int alVarId, float afX, float afY, float afZ, float afW)
	{
		const float v[4] = { afX, afY, afZ, afW };
		return WriteUniform(UniformForVar(alVarId), v, 4);
	}

	bool cGpuProgramRSX::SetMatrixf(int alVarId, const cMatrixf& mMtx)
	{
		return WriteMatrix(UniformForVar(alVarId), mMtx);
	}

	bool cGpuProgramRSX::SetMatrixf(int alVarId, eGpuShaderMatrix mType, eGpuShaderMatrixOp mOp)
	{
		(void)alVarId; (void)mType; (void)mOp;
		return false;
	}

	void cGpuProgramRSX::SetDebugMode(float afMode)
	{
		if(mlDebugUniform == -2) mlDebugUniform = FindUniform("uPs3Debug");
		if(mlDebugUniform >= 0) WriteUniform(mlDebugUniform, &afMode, 1);
	}

	bool cGpuProgramRSX::SetUniformMatrixByName(const char* apName, const cMatrixf& aMtx)
	{
		return WriteMatrix(FindUniform(apName), aMtx);
	}

	void cGpuProgramRSX::SetBuiltInMatrices(const cMatrixf& aModelViewProjection, const cMatrixf& aModelView,
											const cMatrixf& aNormal, uint32_t alSerial)
	{
		if(alSerial != 0 && alSerial == mlMatrixSerial) return;
		mlMatrixSerial = alSerial;
		++gPS3DrawStats.mlMatrices;
		if(mlMvpUniform >= 0) WriteMatrix(mlMvpUniform, aModelViewProjection);
		if(mlModelViewUniform >= 0) WriteMatrix(mlModelViewUniform, aModelView);
		if(mlNormalMatrixUniform >= 0) WriteMatrix(mlNormalMatrixUniform, aNormal);
	}

	//-----------------------------------------------------------------------

	bool cGpuProgramRSX::Apply(_gcmCtxData* apContext, bool abProgramChanged)
	{
		if(mbLinked == false) return false;
		cRSXDevice* pDevice = cRSXDevice::Get();

		// The vertex constant file is shared by all programs, so a switch
		// reloads this program's constants as well as its code.
		if(abProgramChanged) ++gPS3DrawStats.mlPrograms;
		if(abProgramChanged)
			rsxLoadVertexProgram(apContext, mpVP, mpVPUcode);
		if(abProgramChanged || mbVPConstsDirty)
		{
			for(size_t i = 0; i < mvUniforms.size(); ++i)
			{
				cUniform& uniform = mvUniforms[i];
				if(uniform.mbFragment || (uniform.mbDirty == false && abProgramChanged == false)) continue;
				rsxSetVertexProgramParameter(apContext, mpVP, uniform.mpConst, uniform.mvValues);
				uniform.mbDirty = false;
			}
			mbVPConstsDirty = false;
		}

		// Fragment programs run from video memory; every change of constants
		// gets a fresh copy, so draws already queued keep theirs.
		bool bLoadFP = abProgramChanged;
		if(mbFPDirty || mlFPFrame != pDevice->GetFrame())
		{
			const unsigned int lBytes = (unsigned int)(mvFPUcode.size() * 4);
			void* pCopy = pDevice->AllocTransient(lBytes, 64, &mlFPOffset);
			if(pCopy == NULL) return false;
			memcpy(pCopy, &mvFPUcode[0], lBytes);
			++gPS3DrawStats.mlUcodeCopies;
			gPS3DrawStats.mlUcodeBytes += lBytes;
			mlFPFrame = pDevice->GetFrame();
			mbFPDirty = false;
			bLoadFP = true;
		}
		if(bLoadFP)
			rsxLoadFragmentProgramLocation(apContext, mpFP, mlFPOffset, GCM_LOCATION_RSX);
		return true;
	}

	//////////////////////////////////////////////////////////////////////////

};
