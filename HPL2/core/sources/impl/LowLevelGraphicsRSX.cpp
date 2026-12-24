/*
 * Copyright © 2026 the Amnesia PS3 port contributors.
 *
 * This file is part of the PS3 port of Amnesia: The Dark Descent, which is
 * free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version. See LICENSE for details.
 */

#include <sys/process.h>
#include <cstdlib>
#include "impl/LowLevelGraphicsRSX.h"
#include <sys/stat.h>
#include <stdio.h>

#include "impl/RSXDevice.h"
#include "impl/RSXResources.h"
#include "impl/VertexBufferRSX.h"
#include "impl/SDLFontData.h"

#include "graphics/Bitmap.h"
#include "system/LowLevelSystem.h"
#include "math/Math.h"

#include <cstring>
#include <malloc.h>
#include <unistd.h>

#include <rsx/rsx.h>
#include <set>
#include <sysutil/video.h>
#include <sysutil/sysutil.h>
#include "../../../../ps3/runtime/ps3_spu_lightsel.h"

namespace hpl {

	static char gsRequestedDumpTag[32] = "";
	static int glRequestedDumpCount = 0;
	void PS3RequestFrameDump(const char* asTag)
	{
		snprintf(gsRequestedDumpTag, sizeof(gsRequestedDumpTag), "%s", asTag);
	}


	namespace
	{
		const unsigned int kRsxCommandBufferSize = 0x100000;		// 1 MiB
		const unsigned int kRsxHostMemorySize = 4 * 1024 * 1024;	// RSX-mapped main memory, which is scarcer than video memory
		const unsigned int kRsxTransientRingSize = 24 * 1024 * 1024;	// 3 frames of transient VRAM
		const unsigned int kImmediateStride = 13;					// floats per immediate vertex

		inline unsigned char ToByte(float afX)
		{
			return (unsigned char)(cMath::Clamp(afX, 0.0f, 1.0f) * 255.0f + 0.5f);
		}

		unsigned int ToRsxColor(const cColor& aCol)
		{
			// A8R8G8B8 as a native (big-endian) word.
			return ((unsigned int)ToByte(aCol.a) << 24) | ((unsigned int)ToByte(aCol.r) << 16) |
				   ((unsigned int)ToByte(aCol.g) << 8) | (unsigned int)ToByte(aCol.b);
		}

		unsigned int ToGcmFunc(int alHplFunc)
		{
			// eDepthTestFunc, eAlphaTestFunc and eStencilFunc share one order.
			switch(alHplFunc)
			{
			case eDepthTestFunc_Never:			return GCM_NEVER;
			case eDepthTestFunc_Less:			return GCM_LESS;
			case eDepthTestFunc_LessOrEqual:	return GCM_LEQUAL;
			case eDepthTestFunc_Greater:		return GCM_GREATER;
			case eDepthTestFunc_GreaterOrEqual:	return GCM_GEQUAL;
			case eDepthTestFunc_Equal:			return GCM_EQUAL;
			case eDepthTestFunc_NotEqual:		return GCM_NOTEQUAL;
			default:							return GCM_ALWAYS;
			}
		}

		unsigned int ToGcmStencilOp(eStencilOp aOp)
		{
			switch(aOp)
			{
			case eStencilOp_Keep:			return GCM_KEEP;
			case eStencilOp_Zero:			return GCM_ZERO;
			case eStencilOp_Replace:		return GCM_REPLACE;
			case eStencilOp_Increment:		return GCM_INCR;
			case eStencilOp_Decrement:		return GCM_DECR;
			case eStencilOp_Invert:			return GCM_INVERT;
			case eStencilOp_IncrementWrap:	return GCM_INCR_WRAP;
			case eStencilOp_DecrementWrap:	return GCM_DECR_WRAP;
			default:						return GCM_KEEP;
			}
		}

		unsigned int ToGcmBlend(eBlendFunc aFunc)
		{
			switch(aFunc)
			{
			case eBlendFunc_Zero:				return GCM_ZERO;
			case eBlendFunc_One:				return GCM_ONE;
			case eBlendFunc_SrcColor:			return GCM_SRC_COLOR;
			case eBlendFunc_OneMinusSrcColor:	return GCM_ONE_MINUS_SRC_COLOR;
			case eBlendFunc_DestColor:			return GCM_DST_COLOR;
			case eBlendFunc_OneMinusDestColor:	return GCM_ONE_MINUS_DST_COLOR;
			case eBlendFunc_SrcAlpha:			return GCM_SRC_ALPHA;
			case eBlendFunc_OneMinusSrcAlpha:	return GCM_ONE_MINUS_SRC_ALPHA;
			case eBlendFunc_DestAlpha:			return GCM_DST_ALPHA;
			case eBlendFunc_OneMinusDestAlpha:	return GCM_ONE_MINUS_DST_ALPHA;
			case eBlendFunc_SrcAlphaSaturate:	return GCM_SRC_ALPHA_SATURATE;
			default:							return GCM_ONE;
			}
		}

		unsigned int ToGcmPrimitive(eVertexBufferDrawType aType)
		{
			switch(aType)
			{
			case eVertexBufferDrawType_Tri:			return GCM_TYPE_TRIANGLES;
			case eVertexBufferDrawType_TriStrip:	return GCM_TYPE_TRIANGLE_STRIP;
			case eVertexBufferDrawType_TriFan:		return GCM_TYPE_TRIANGLE_FAN;
			case eVertexBufferDrawType_Quad:		return GCM_TYPE_QUADS;
			case eVertexBufferDrawType_QuadStrip:	return GCM_TYPE_QUAD_STRIP;
			case eVertexBufferDrawType_Line:		return GCM_TYPE_LINES;
			case eVertexBufferDrawType_LineLoop:	return GCM_TYPE_LINE_LOOP;
			case eVertexBufferDrawType_LineStrip:	return GCM_TYPE_LINE_STRIP;
			default:								return GCM_TYPE_TRIANGLES;
			}
		}

		unsigned char ToGcmWrap(eTextureWrap aWrap, bool abRect)
		{
			if(abRect) return GCM_TEXTURE_CLAMP_TO_EDGE;
			switch(aWrap)
			{
			case eTextureWrap_Repeat:			return GCM_TEXTURE_REPEAT;
			case eTextureWrap_ClampToBorder:	return GCM_TEXTURE_BORDER;
			default:							return GCM_TEXTURE_CLAMP_TO_EDGE;
			}
		}

		unsigned char ToGcmAniso(float afDegree)
		{
			if(afDegree >= 16.0f) return GCM_TEXTURE_MAX_ANISO_16;
			if(afDegree >= 8.0f) return GCM_TEXTURE_MAX_ANISO_8;
			if(afDegree >= 4.0f) return GCM_TEXTURE_MAX_ANISO_4;
			if(afDegree >= 2.0f) return GCM_TEXTURE_MAX_ANISO_2;
			return GCM_TEXTURE_MAX_ANISO_1;
		}

		inline void PutVertex(float* apDst, const cVector3f& avPos, const cColor& aCol, const cVector3f& avTex)
		{
			apDst[0] = avPos.x; apDst[1] = avPos.y; apDst[2] = avPos.z;
			apDst[3] = aCol.r; apDst[4] = aCol.g; apDst[5] = aCol.b; apDst[6] = aCol.a;
			apDst[7] = avTex.x; apDst[8] = avTex.y; apDst[9] = avTex.z;
			apDst[10] = 0; apDst[11] = 0; apDst[12] = 1;
		}
	}

	//////////////////////////////////////////////////////////////////////////
	// CONSTRUCTORS
	//////////////////////////////////////////////////////////////////////////

	cLowLevelGraphicsRSX::cLowLevelGraphicsRSX()
		: mGpuProgramFormat(eGpuProgramFormat_CG),
		  mvScreenSize(1280, 720),
		  mfGamma(1.0f),
		  mbVsync(true),
		  mClearColor(0, 0),
		  mfClearDepth(1.0f),
		  mlClearStencil(0),
		  mCurrentColor(1, 1),
		  mpFrameBuffer(NULL),
		  mvTargetSize(1280, 720),
		  mvViewportPos(0, 0),
		  mvViewportSize(1280, 720),
		  mbTargetHasDepth(true),
		  mlTargetColorOffset(0),
		  mlTargetColorPitch(0),
		  mpTargetColorData(NULL),
		  mbDepthWrite(true),
		  mbDepthTest(false),
		  mDepthFunc(eDepthTestFunc_Less),
		  mbCullActive(false),
		  mCullMode(eCullMode_CounterClockwise),
		  mbAlphaTest(false),
		  mAlphaFunc(eAlphaTestFunc_Always),
		  mfAlphaRef(0),
		  mbStencilActive(false),
		  mbStencilTwoSide(false),
		  mlStencilWriteMask(0xff),
		  mlStencilRef(0),
		  mlStencilMask(0xff),
		  mbScissorActive(false),
		  mvScissorPos(0, 0),
		  mvScissorSize(4096, 4096),
		  mbBlendActive(false),
		  mBlendSrcColor(eBlendFunc_One), mBlendDstColor(eBlendFunc_Zero),
		  mBlendSrcAlpha(eBlendFunc_One), mBlendDstAlpha(eBlendFunc_Zero),
		  mbPolygonOffset(false),
		  mfPolygonOffsetBias(0),
		  mfPolygonOffsetSlope(0),
		  mbGuiScissorApplied(false),
		  mlLastAppliedProgramId(0),
		  mlBoundAttribMask(0),
		  mpDefaultAttribs(NULL),
		  mlDefaultAttribsOffset(0),
		  mpWhiteTexture(NULL),
		  mpWhiteCubeTexture(NULL),
		  mpGcmContext(NULL),
		  mpDevice(NULL),
		  mpHostMemory(NULL),
		  mpDepthBuffer(NULL),
		  mlDepthOffset(0),
		  mlColorPitch(0),
		  mlDepthPitch(0),
		  mlCurrentBuffer(0),
		  mbFirstFlip(true),
		  mbHasPresented(false)
	{
		mpColorBuffer[0] = mpColorBuffer[1] = NULL;
		mvColorOffset[0] = mvColorOffset[1] = 0;
		for(int i = 0; i < 4; ++i) mvColorWrite[i] = true;
		for(int i = 0; i < 2; ++i)
		{
			mvStencilFunc[i] = eStencilFunc_Always;
			mvStencilFail[i] = mvStencilZFail[i] = mvStencilZPass[i] = eStencilOp_Keep;
		}
		for(int i = 0; i < kMaxClipPlanes; ++i) mvClipPlaneActive[i] = false;
		for(int i = 0; i < kMaxTextureUnits; ++i) mvTextures[i] = NULL;
		for(int i = 0; i < eGuiProgram_LastEnum; ++i) mvGuiPrograms[i] = NULL;
		for(int i = 0; i < eMatrix_LastEnum; ++i)
			mvMatrixStack[i].push_back(cMatrixf::Identity);
		mvBatchVertices.reserve(kImmediateStride * 4096);
		mvBatchIndices.reserve(8192);
	}

	cLowLevelGraphicsRSX::~cLowLevelGraphicsRSX()
	{
		if(mpDevice) mpDevice->WaitIdle();

		for(int i = 0; i < eGuiProgram_LastEnum; ++i)
			if(mvGuiPrograms[i]) hplDelete(mvGuiPrograms[i]);
		for(size_t i = 0; i < mvGuiShaders.size(); ++i) hplDelete(mvGuiShaders[i]);
		if(mpWhiteTexture) hplDelete(mpWhiteTexture);
		if(mpWhiteCubeTexture) hplDelete(mpWhiteCubeTexture);
		if(mpDefaultAttribs && mpDevice) mpDevice->FreeLocal(mpDefaultAttribs);

		if(mpColorBuffer[0]) rsxFree(mpColorBuffer[0]);
		if(mpColorBuffer[1]) rsxFree(mpColorBuffer[1]);
		if(mpDepthBuffer) rsxFree(mpDepthBuffer);
		if(mpDevice) hplDelete(mpDevice);
		if(mpGcmContext) rsxFinish(mpGcmContext, 1);
		// mpHostMemory stays mapped to the RSX for the life of the process.
	}

	//////////////////////////////////////////////////////////////////////////
	// INIT AND DISPLAY
	//////////////////////////////////////////////////////////////////////////

	bool cLowLevelGraphicsRSX::Init(int alWidth, int alHeight, int alDisplay, int alBpp, int abFullscreen,
									int alMultisampling, eGpuProgramFormat aGpuProgramFormat,
									const tString& asWindowCaption, const cVector2l &avWindowPos)
	{
		(void)alDisplay; (void)alBpp; (void)abFullscreen;
		(void)alMultisampling; (void)asWindowCaption; (void)avWindowPos;
		// Programs are Cg compiled offline for the RSX, whatever the config asks.
		(void)aGpuProgramFormat;
		mGpuProgramFormat = eGpuProgramFormat_CG;

		Log(" RSX: init display\n");
		if(InitDisplay() == false)
		{
			Error("RSX: display initialisation failed\n");
			return false;
		}
		Log(" RSX: display up, init device\n");
		mpDevice = hplNew(cRSXDevice, (mpGcmContext));
		// The command buffer is at the start of the mapped block.
		mpDevice->SetHostMemory((unsigned char*)mpHostMemory + 2 * 1024 * 1024, kRsxHostMemorySize - 2 * 1024 * 1024);
		if(mpDevice->Init(kRsxTransientRingSize) == false || InitBackendResources() == false)
		{
			Error("RSX: backend initialisation failed\n");
			return false;
		}

		Log(" RSX: apply state\n");
		ApplyAllState();
		Log(" RSX: bind display target\n");
		SetCurrentFrameBuffer(NULL);

		Log(" RSX: display %dx%d (requested %dx%d), %u KiB of video memory in use after setup\n",
			mvScreenSize.x, mvScreenSize.y, alWidth, alHeight,
			(unsigned int)(mpDevice->GetLocalBytesInUse() / 1024));
		return true;
	}

	// On quit, let the RSX go idle and leave at once: tearing the rest down
	// with the GPU busy can power the console off instead of returning to
	// the XMB.
	static gcmContextData* gpExitContext = NULL;
	void (*gpPS3BeforeExit)() = NULL;
	void PS3AaShutdown();
	extern int glPS3FlipError;
	extern unsigned int glPS3FlipErrors;
	static void RSXAtExit()
	{
		if(gpPS3BeforeExit) gpPS3BeforeExit();
		ps3_lightsel_shutdown();
		if(gpExitContext) rsxFinish(gpExitContext, 1);
		PS3AaShutdown();	// the GPU may have waited for it
		sysProcessExit(0);
	}

	// Quit Game from the XMB (PS button): leave the same quick way. Without a
	// handler the system waits on the game and can end up restarting.
	static void RSXSysutilCallback(u64 status, u64 param, void *usrdata)
	{
		(void)param; (void)usrdata;
		if(status == SYSUTIL_EXIT_GAME)
		{
			Log("[ps3 quit] quit from the XMB\n");
			RSXAtExit();
		}
	}

	// Counted by the system's interrupt thread.
	static volatile unsigned int glVBlanks = 0;
	static volatile unsigned int glFlips = 0;
	static volatile unsigned int glFlipVBlank = 0;	// glVBlanks at the last flip
	static void OnVBlank(const u32 alHead) { (void)alHead; ++glVBlanks; }
	static void OnFlip(const u32 alHead) { (void)alHead; glFlipVBlank = glVBlanks; ++glFlips; }

	static bool gbCountRefreshes = false;	// the display runs at 60 Hz
	static bool gbFrameLock = false;
	static int glShownRefreshes = 0;

	int PS3TakeShownRefreshes()
	{
		const int lShown = glShownRefreshes;
		glShownRefreshes = 0;
		return lShown;
	}

	void PS3SetFrameLock(bool abX) { gbFrameLock = abX; }
	bool PS3FrameLocked() { return gbFrameLock; }

	// After the wait for the previous flip.
	static void CountRefreshes()
	{
		static unsigned int lLastFlips = 0, lLastVBlank = 0;
		// The flip status can change just before the handler runs.
		for(int i = 0; i < 40 && glFlips == lLastFlips; ++i) usleep(50);
		if(glFlips == lLastFlips) return;
		const unsigned int lShown = glFlipVBlank - lLastVBlank;
		const bool bFirst = lLastFlips == 0;
		lLastFlips = glFlips;
		lLastVBlank = glFlipVBlank;
		if(!bFirst && lShown > 0)
		{
			glShownRefreshes = (int)lShown;
			PS3ProfShownFor(lShown);
		}
		if(!gbFrameLock) return;
		// A flip queued after the next refresh shows at the second one. RPCS3
		// flips without waiting for a refresh, and the order of the two
		// handlers is not documented; if frames still come at every refresh,
		// wait for one more.
		static int lTooFast = 0;
		static unsigned int lWaitFor = 1;
		lTooFast = lShown == 1 ? lTooFast + 1 : 0;
		if(lTooFast == 4 && lWaitFor == 1)
		{
			lWaitFor = 2;
			Log("[ps3] frame lock: waiting for 2 refreshes\n");
		}
		for(int i = 0; i < 400 && glVBlanks - lLastVBlank < lWaitFor; ++i) usleep(100);
	}

	bool cLowLevelGraphicsRSX::InitDisplay()
	{
		mpHostMemory = memalign(1024 * 1024, kRsxHostMemorySize);
		if(mpHostMemory == NULL) return false;
		if(rsxInit(&mpGcmContext, kRsxCommandBufferSize, kRsxHostMemorySize, mpHostMemory) != 0 ||
			mpGcmContext == NULL)
			return false;

		gpExitContext = mpGcmContext;
		atexit(RSXAtExit);
		sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, RSXSysutilCallback, NULL);
		videoState state;
		if(videoGetState(0, 0, &state) != 0 || state.state != 0) return false;
		videoResolution res;
		if(videoGetResolution(state.displayMode.resolution, &res) != 0) return false;
		mvScreenSize = cVector2l(res.width, res.height);
		mlColorPitch = res.width * 4;
		mlDepthPitch = res.width * 4;

		videoConfiguration vcfg;
		memset(&vcfg, 0, sizeof(vcfg));
		vcfg.resolution = state.displayMode.resolution;
		vcfg.format = VIDEO_BUFFER_FORMAT_XRGB;
		vcfg.pitch = mlColorPitch;
		vcfg.aspect = state.displayMode.aspect;

		// The display must be idle while it is reconfigured.
		{
			const unsigned int kInitLabel = 255;
			*(volatile unsigned int*)gcmGetLabelAddress(kInitLabel) = 0;
			rsxSetWriteBackendLabel(mpGcmContext, kInitLabel, 1);
			rsxFlushBuffer(mpGcmContext);
			while(*(volatile unsigned int*)gcmGetLabelAddress(kInitLabel) != 1) usleep(30);
		}
		if(videoConfigure(0, &vcfg, NULL, 0) != 0) return false;
		gcmSetFlipMode(mbVsync ? GCM_FLIP_VSYNC : GCM_FLIP_HSYNC);

		for(int i = 0; i < 2; ++i)
		{
			mpColorBuffer[i] = (unsigned int*)rsxMemalign(64, mlColorPitch * res.height);
			if(mpColorBuffer[i] == NULL) return false;
			memset(mpColorBuffer[i], 0, mlColorPitch * res.height);
			rsxAddressToOffset(mpColorBuffer[i], &mvColorOffset[i]);
			gcmSetDisplayBuffer(i, mvColorOffset[i], mlColorPitch, res.width, res.height);
		}
		Log(" RSX: display buffers set, depth buffer\n");
		mpDepthBuffer = (unsigned int*)rsxMemalign(4096, mlDepthPitch * res.height);
		if(mpDepthBuffer == NULL) return false;
		rsxAddressToOffset(mpDepthBuffer, &mlDepthOffset);

		gbCountRefreshes = res.height != 576; // 576p and 576i run at 50 Hz
		gcmSetVBlankHandler(OnVBlank);
		gcmSetFlipHandler(OnFlip);
		gcmResetFlipStatus();
		mlCurrentBuffer = 0;
		return true;
	}

	bool cLowLevelGraphicsRSX::InitBackendResources()
	{
		/////////////////////////////
		// Programs standing in for GL fixed function
		cGpuShaderRSX* pVertex = hplNew(cGpuShaderRSX, ("rsx_gui_v", eGpuShaderType_Vertex, eGpuProgramFormat_CG));
		mvGuiShaders.push_back(pVertex);
		if(pVertex->CreateFromCatalogName("gui_v") == false)
		{
			Error("RSX: the GUI vertex program is missing from the shader catalog\n");
			return false;
		}
		static const char* vFragmentNames[eGuiProgram_LastEnum] = {
			"gui_color_f", "gui_tex_f", "gui_rect_f", "gui_cube_f", "gui_texopaque_f" };
		for(int i = 0; i < eGuiProgram_LastEnum; ++i)
		{
			cGpuShaderRSX* pFragment = hplNew(cGpuShaderRSX, (vFragmentNames[i], eGpuShaderType_Fragment,
															   eGpuProgramFormat_CG));
			mvGuiShaders.push_back(pFragment);
			if(pFragment->CreateFromCatalogName(vFragmentNames[i]) == false)
			{
				Error("RSX: GUI program '%s' is missing from the shader catalog\n", vFragmentNames[i]);
				return false;
			}
			mvGuiPrograms[i] = hplNew(cGpuProgramRSX, (vFragmentNames[i], eGpuProgramFormat_CG));
			mvGuiPrograms[i]->SetAutoDestroyShaders(false);
			mvGuiPrograms[i]->SetShader(eGpuShaderType_Vertex, pVertex);
			mvGuiPrograms[i]->SetShader(eGpuShaderType_Fragment, pFragment);
			Log(" RSX: link %s\n", vFragmentNames[i]);
			if(mvGuiPrograms[i]->Link() == false) return false;
			mvGuiPrograms[i]->SetIsGuiProgram(true);
		}

		/////////////////////////////
		// Constant attribute values (stride 0 streams)
		static const float vDefaults[eRSXAttrib_LastEnum][4] = {
			{ 0, 0, 0, 1 },		// position
			{ 0, 0, 1, 0 },		// normal
			{ 1, 1, 1, 1 },		// colour
			{ 0, 0, 0, 0 },		// texcoord 0
			{ 1, 0, 0, 1 },		// tangent
		};
		Log(" RSX: default attributes\n");
		mpDefaultAttribs = mpDevice->AllocLocal(sizeof(vDefaults), 128);
		if(mpDefaultAttribs == NULL) return false;
		memcpy(mpDefaultAttribs, vDefaults, sizeof(vDefaults));
		mlDefaultAttribsOffset = mpDevice->GetOffset(mpDefaultAttribs);

		/////////////////////////////
		// Textures bound to samplers that the engine left empty
		Log(" RSX: white textures\n");
		unsigned char vWhite[6 * 4];
		memset(vWhite, 255, sizeof(vWhite));
		mpWhiteTexture = hplNew(cTextureRSX, ("rsx_white", _W(""), eTextureType_2D, eTextureUsage_Normal, this));
		mpWhiteCubeTexture = hplNew(cTextureRSX, ("rsx_white_cube", _W(""), eTextureType_CubeMap,
												  eTextureUsage_Normal, this));
		if(mpWhiteTexture->CreateFromRawData(cVector3l(1, 1, 1), ePixelFormat_RGBA, vWhite) == false ||
		   mpWhiteCubeTexture->CreateFromRawData(cVector3l(1, 1, 1), ePixelFormat_RGBA, vWhite) == false)
			return false;
		return true;
	}

	//-----------------------------------------------------------------------

	void cLowLevelGraphicsRSX::BindSurface(unsigned int alColorOffset, unsigned int alColorPitch,
										   unsigned int alColorFormat, unsigned int alDepthOffset,
										   unsigned int alDepthPitch, bool abHasDepth, int alWidth, int alHeight)
	{
		gcmSurface sf;
		memset(&sf, 0, sizeof(sf));
		sf.colorFormat = alColorFormat;
		sf.colorTarget = GCM_SURFACE_TARGET_0;
		sf.colorLocation[0] = GCM_LOCATION_RSX;
		sf.colorOffset[0] = alColorOffset;
		sf.colorPitch[0] = alColorPitch;
		for(int i = 1; i < GCM_MAX_MRT_COUNT; ++i)
		{
			sf.colorLocation[i] = GCM_LOCATION_RSX;
			sf.colorOffset[i] = alColorOffset;
			sf.colorPitch[i] = 64;
		}
		sf.depthFormat = GCM_SURFACE_ZETA_Z24S8;
		sf.depthLocation = GCM_LOCATION_RSX;
		sf.depthOffset = alDepthOffset;
		sf.depthPitch = alDepthPitch;
		sf.type = GCM_SURFACE_TYPE_LINEAR;
		sf.antiAlias = GCM_SURFACE_CENTER_1;
		sf.width = (u16)alWidth;
		sf.height = (u16)alHeight;
		sf.x = 0;
		sf.y = 0;
		rsxSetSurface(mpGcmContext, &sf);
		{
			// Debug: log each distinct surface layout once.
			static std::set<unsigned long long> setSeen;
			const unsigned long long lKey = ((unsigned long long)alColorOffset << 32) ^
				((unsigned long long)alDepthOffset << 8) ^ (unsigned long long)(alWidth * 7919 + alHeight);
			if(setSeen.size() < 64 && setSeen.insert(lKey).second)
				Log("[ps3 rt] color %x p%u (%x..%x) depth %x p%u (%x..%x) %dx%d fmt %x z%d\n",
					alColorOffset, alColorPitch, alColorOffset, alColorOffset + alColorPitch * alHeight,
					alDepthOffset, alDepthPitch, alDepthOffset, alDepthOffset + alDepthPitch * alHeight,
					alWidth, alHeight, alColorFormat, (int)abHasDepth);
		}

		mbTargetHasDepth = abHasDepth;
		mlWatchDepthOffset = alDepthOffset;
		mlWatchDepthPitch = alDepthPitch;
		mlTargetColorOffset = alColorOffset;
		mlTargetColorPitch = alColorPitch;
		mvTargetSize = cVector2l(alWidth, alHeight);
		mpDevice->NoteSurfaceRange(alColorOffset, alColorPitch * (unsigned int)alHeight);
		if(abHasDepth)
			mpDevice->NoteSurfaceRange(alDepthOffset, alDepthPitch * (unsigned int)alHeight);
		// What was drawn into the previous target may be sampled next.
		mpDevice->MarkTexturesDirty();
	}

	void cLowLevelGraphicsRSX::SetDisplayTarget(int alBuffer)
	{
		BindSurface(mvColorOffset[alBuffer], mlColorPitch, GCM_SURFACE_X8R8G8B8,
					mlDepthOffset, mlDepthPitch, true, mvScreenSize.x, mvScreenSize.y);
		mpTargetColorData = mpColorBuffer[alBuffer];
	}

	bool cLowLevelGraphicsRSX::SetDisplayMode(const cVideoMode& aVideoMode, bool abFullscreen)
	{
		// The output mode is chosen in the XMB; the engine keeps the size we
		// report.
		(void)aVideoMode; (void)abFullscreen;
		return true;
	}

	void cLowLevelGraphicsRSX::SetVsyncActive(bool abX, bool abAdaptive)
	{
		(void)abAdaptive;
		mbVsync = abX;
		if(mpGcmContext) gcmSetFlipMode(mbVsync ? GCM_FLIP_VSYNC : GCM_FLIP_HSYNC);
	}

	int cLowLevelGraphicsRSX::GetCaps(eGraphicCaps aType)
	{
		// What this backend implements on the RSX (NV47-class) through GCM.
		switch(aType)
		{
		case eGraphicCaps_TextureTargetRectangle:	return 1;
		case eGraphicCaps_VertexBufferObject:		return 1;
		case eGraphicCaps_TwoSideStencil:			return 1;
		case eGraphicCaps_MaxTextureImageUnits:		return kMaxTextureUnits;
		case eGraphicCaps_MaxTextureCoordUnits:		return 1;
		case eGraphicCaps_MaxUserClipPlanes:		return 4;
		case eGraphicCaps_AnisotropicFiltering:		return 1;
		case eGraphicCaps_MaxAnisotropicFiltering:	return 16;
		case eGraphicCaps_Multisampling:			return 0;
		case eGraphicCaps_TextureCompression:		return 1;
		case eGraphicCaps_TextureCompression_DXTC:	return 1;
		case eGraphicCaps_AutoGenerateMipMaps:		return 0;
		case eGraphicCaps_RenderToTexture:			return 1;
		case eGraphicCaps_MaxDrawBuffers:			return 1;
		case eGraphicCaps_PackedDepthStencil:		return 1;
		case eGraphicCaps_TextureFloat:				return 0;
		case eGraphicCaps_PolygonOffset:			return 1;
		case eGraphicCaps_ShaderModel_2:			return 1;
		case eGraphicCaps_ShaderModel_3:			return 1;
		case eGraphicCaps_ShaderModel_4:			return 0;
		case eGraphicCaps_OGL_ATIFragmentShader:	return 0;
		case eGraphicCaps_MaxColorRenderTargets:	return 1;
		case eGraphicCaps_RenderTargetTextureYOriginTop: return 1;
		case eGraphicCaps_NonBlockingOcclusionQueries: return 0;
		default: return 0;
		}
	}

	//////////////////////////////////////////////////////////////////////////
	// RESOURCES
	//////////////////////////////////////////////////////////////////////////

	iFontData* cLowLevelGraphicsRSX::CreateFontData(const tString &asName)
	{
		return hplNew(cSDLFontData, (asName, this));
	}

	iGpuProgram* cLowLevelGraphicsRSX::CreateGpuProgram(const tString& asName)
	{
		return hplNew(cGpuProgramRSX, (asName, mGpuProgramFormat));
	}

	iGpuShader* cLowLevelGraphicsRSX::CreateGpuShader(const tString& asName, eGpuShaderType aType)
	{
		return hplNew(cGpuShaderRSX, (asName, aType, mGpuProgramFormat));
	}

	iTexture* cLowLevelGraphicsRSX::CreateTexture(const tString &asName, eTextureType aType, eTextureUsage aUsage)
	{
		// There are no 1D textures on this backend; a 1D lookup is a
		// height-one 2D texture, sampled the same way by tex1D/tex2D.
		if(aType == eTextureType_1D) aType = eTextureType_2D;
		return hplNew(cTextureRSX, (asName, _W(""), aType, aUsage, this));
	}

	iVertexBuffer* cLowLevelGraphicsRSX::CreateVertexBuffer(eVertexBufferType aType,
															eVertexBufferDrawType aDrawType,
															eVertexBufferUsageType aUsageType,
															int alReserveVtxSize, int alReserveIdxSize)
	{
		return hplNew(cVertexBufferRSX, (this, aType, aDrawType, aUsageType, alReserveVtxSize, alReserveIdxSize));
	}

	iFrameBuffer* cLowLevelGraphicsRSX::CreateFrameBuffer(const tString& asName)
	{
		return hplNew(cFrameBufferRSX, (asName, this));
	}

	iDepthStencilBuffer* cLowLevelGraphicsRSX::CreateDepthStencilBuffer(const cVector2l& avSize, int alDepthBits,
																		int alStencilBits)
	{
		cDepthStencilBufferRSX* pBuffer = hplNew(cDepthStencilBufferRSX, (avSize, alDepthBits, alStencilBits));
		if(pBuffer->IsReady() == false)
		{
			hplDelete(pBuffer);
			return NULL;
		}
		return pBuffer;
	}

	iOcclusionQuery* cLowLevelGraphicsRSX::CreateOcclusionQuery()
	{
		return hplNew(cOcclusionQueryRSX, ());
	}

	//////////////////////////////////////////////////////////////////////////
	// FRAME
	//////////////////////////////////////////////////////////////////////////

	void cLowLevelGraphicsRSX::ClearFrameBuffer(tClearFrameBufferFlag aFlags)
	{
		if(mpGcmContext == NULL) return;
		// Like glClear: honours the write masks and the scissor rectangle.
		ApplyScissor(false);
		unsigned int lMask = 0;
		if(aFlags & eClearFrameBufferFlag_Color)
		{
			rsxSetClearColor(mpGcmContext, ToRsxColor(mClearColor));
			if(mvColorWrite[0]) lMask |= GCM_CLEAR_R;
			if(mvColorWrite[1]) lMask |= GCM_CLEAR_G;
			if(mvColorWrite[2]) lMask |= GCM_CLEAR_B;
			if(mvColorWrite[3]) lMask |= GCM_CLEAR_A;
		}
		if(mbTargetHasDepth && (aFlags & (eClearFrameBufferFlag_Depth | eClearFrameBufferFlag_Stencil)))
		{
			const unsigned int lDepth =
				(unsigned int)(cMath::Clamp(mfClearDepth, 0.0f, 1.0f) * 16777215.0f);
			rsxSetClearDepthStencil(mpGcmContext, (lDepth << 8) | (mlClearStencil & 0xff));
			if((aFlags & eClearFrameBufferFlag_Depth) && mbDepthWrite) lMask |= GCM_CLEAR_Z;
			if((aFlags & eClearFrameBufferFlag_Stencil) && mlStencilWriteMask) lMask |= GCM_CLEAR_S;
		}
		if(lMask)
		{
			rsxClearSurface(mpGcmContext, lMask);
			RSXWatchNote("clear mask %x surf %x/p%u %dx%d z %x/p%u", lMask, mlTargetColorOffset, mlTargetColorPitch,
				mvTargetSize.x, mvTargetSize.y, mlWatchDepthOffset, mlWatchDepthPitch);
			RSXWatchLabel(mpGcmContext);
		}
	}

	void cLowLevelGraphicsRSX::FlushRendering()
	{
		if(mpGcmContext) rsxFlushBuffer(mpGcmContext);
	}

	void cLowLevelGraphicsRSX::WaitAndFinishRendering()
	{
		if(mpDevice) mpDevice->WaitIdle();
	}

	void cLowLevelGraphicsRSX::SwapBuffers()
	{
		if(mpGcmContext == NULL) return;
		sysUtilCheckCallback();

#if defined(HPL2_PS3_FRAME_DUMPS)
		DumpFrameIfDue();
#endif

		// Before the waits, so that they do not count as GPU time.
		PS3GpuFrameEnd(mpGcmContext);
		rsxFlushBuffer(mpGcmContext);

		// Wait for the previous flip, queue this one, and make the RSX wait
		// for it before touching the next buffer.
		if(mbFirstFlip == false)
		{
			unsigned long long lStart = 0;
			while(gcmGetFlipStatus() != 0)
			{
				RSXWatchCheck(lStart, "flip");
				usleep(200);
			}
			RSXWatchWaitDone();
			if(mbVsync && gbCountRefreshes) CountRefreshes();
		}
		mbFirstFlip = false;
		gcmResetFlipStatus();
		// The queue of flips can be full for a moment. A flip that is lost would
		// be waited for forever.
		for(int i = 0; i < 100; ++i)
		{
			const int lError = gcmSetFlip(mpGcmContext, mlCurrentBuffer);
			if(lError == 0) break;
			glPS3FlipError = lError;
			++glPS3FlipErrors;
			if(glPS3FlipErrors <= 5) Log("[ps3] a flip was refused: %x\n", lError);
			rsxFlushBuffer(mpGcmContext);
			usleep(500);
		}
		rsxFlushBuffer(mpGcmContext);
		gcmSetWaitFlip(mpGcmContext);
		PS3GpuFrameBegin(mpGcmContext);
		mbHasPresented = true;
		ForgetTextureUnits();
		RSXWatchFrame();

		mpDevice->EndFrame();

		mlCurrentBuffer ^= 1;
		if(mpFrameBuffer == NULL)
		{
			SetDisplayTarget(mlCurrentBuffer);
			ApplyViewport();
		}
	}

	//-----------------------------------------------------------------------

	namespace {
		struct cDumpTarget { const void* mpData; unsigned int mlPitch; int mlW, mlH; };
		cDumpTarget gvDumpTargets[6];
		int glDumpTargets = 0;
		int glDumpFramesLeft = 0;
		bool gbDumpThisFrame = false;
		int glDrawLogLeft = 0;
		int glDrawLogIndex = 0;
		int glShaderDebugMode = 0;

		void WriteTga(const char* apPath, const void* apData, unsigned int alPitch, int alW, int alH, int alStep)
		{
			FILE* pFile = fopen(apPath, "wb");
			if(pFile == NULL) return;
			const int w = alW / alStep, h = alH / alStep;
			unsigned char vHeader[18];
			memset(vHeader, 0, sizeof(vHeader));
			vHeader[2] = 2;
			vHeader[12] = w & 255; vHeader[13] = w >> 8;
			vHeader[14] = h & 255; vHeader[15] = h >> 8;
			vHeader[16] = 24;
			vHeader[17] = 0x20;	// top-left origin
			fwrite(vHeader, 1, sizeof(vHeader), pFile);
			std::vector<unsigned char> vRow(w * 3);
			for(int y = 0; y < h; ++y)
			{
				const unsigned int* pLine = (const unsigned int*)((const unsigned char*)apData + (y * alStep) * alPitch);
				for(int x = 0; x < w; ++x)
				{
					const unsigned int c = pLine[x * alStep];	// [A|X]8R8G8B8 word
					vRow[x * 3 + 0] = c & 255;
					vRow[x * 3 + 1] = (c >> 8) & 255;
					vRow[x * 3 + 2] = (c >> 16) & 255;
				}
				fwrite(&vRow[0], 1, vRow.size(), pFile);
			}
			fclose(pFile);
		}
	}

	void cLowLevelGraphicsRSX::NoteDumpTarget(const void* apData, unsigned int alPitch, int alW, int alH)
	{
		if(gbDumpThisFrame == false || apData == NULL) return;
		for(int i = 0; i < glDumpTargets; ++i) if(gvDumpTargets[i].mpData == apData) return;
		if(glDumpTargets >= 6) return;
		Log(" RSX: dump target %d: %dx%d pitch %u\n", glDumpTargets, alW, alH, alPitch);
		cDumpTarget t = { apData, alPitch, alW, alH };
		gvDumpTargets[glDumpTargets++] = t;
	}

	void cLowLevelGraphicsRSX::LogDrawState(cGpuProgramRSX* apProgram, const float* apFirstVertex,
											 unsigned int alCount)
	{
		if(glDrawLogLeft <= 0) return;
		--glDrawLogLeft;
		cTextureRSX* pTex = static_cast<cTextureRSX*>(mvTextures[0]);
		float vClip[4] = { 0, 0, 0, 0 };
		if(apFirstVertex)
		{
			const cMatrixf m = GetModelViewProjection();
			for(int r = 0; r < 4; ++r)
				vClip[r] = m.m[r][0] * apFirstVertex[0] + m.m[r][1] * apFirstVertex[1] +
						   m.m[r][2] * apFirstVertex[2] + m.m[r][3];
		}
		Log(" [draw %d] %s n=%u fb=%s vp=%d,%d %dx%d sc=%d,%d %dx%d dt=%d dw=%d df=%d bl=%d %d/%d cm=%d%d%d%d "
			"cull=%d at=%d st=%d t0=%s%dx%d col=%.2f,%.2f,%.2f,%.2f v0=(%.1f,%.1f,%.1f) clip=(%.2f,%.2f,%.2f,%.2f)\n",
			glDrawLogIndex++, apProgram ? apProgram->GetName().c_str() : "?", alCount,
			mpFrameBuffer ? "rt" : "disp", mvViewportPos.x, mvViewportPos.y, mvViewportSize.x, mvViewportSize.y,
			mvLastScissor[0], mvLastScissor[1], mvLastScissor[2], mvLastScissor[3],
			(int)mbDepthTest, (int)mbDepthWrite, (int)mDepthFunc, (int)mbBlendActive,
			(int)mBlendSrcColor, (int)mBlendDstColor,
			(int)mvColorWrite[0], (int)mvColorWrite[1], (int)mvColorWrite[2], (int)mvColorWrite[3],
			(int)mbCullActive, (int)mbAlphaTest, (int)mbStencilActive,
			pTex ? (pTex->IsReady() ? "" : "!") : "-", pTex ? pTex->GetWidth() : 0, pTex ? pTex->GetHeight() : 0,
			mCurrentColor.r, mCurrentColor.g, mCurrentColor.b, mCurrentColor.a,
			apFirstVertex ? apFirstVertex[0] : 0.f, apFirstVertex ? apFirstVertex[1] : 0.f,
			apFirstVertex ? apFirstVertex[2] : 0.f, vClip[0], vClip[1], vClip[2], vClip[3]);
	}

	void cLowLevelGraphicsRSX::DumpFrameIfDue()
	{
		if(glDrawLogLeft > 0 && glDrawLogIndex > 0) glDrawLogLeft = 0;	// one frame only
		// Render targets used during a dumped frame are saved as well, at full
		// size. (RPCS3 needs "Write Color Buffers" on for any of this to show
		// what the GPU drew.)
		if(gbDumpThisFrame)
		{
			// Targets are collected over three frames (the 3D scene may only
			// render every other frame at the 30 FPS cap).
			if(--glDumpFramesLeft > 0 && glDumpTargets < 6) goto skip_rt;
			gbDumpThisFrame = false;
			mpDevice->WaitIdle();
			static int lTargetFrame = 0;
			++lTargetFrame;
			for(int i = 0; i < glDumpTargets; ++i)
			{
				char sPath[128];
				snprintf(sPath, sizeof(sPath), "/dev_hdd0/data/Amnesia/shots/rt_%02d_%d_%dx%d.tga",
						 lTargetFrame, i, gvDumpTargets[i].mlW, gvDumpTargets[i].mlH);
				WriteTga(sPath, gvDumpTargets[i].mpData, gvDumpTargets[i].mlPitch,
						 gvDumpTargets[i].mlW, gvDumpTargets[i].mlH, 1);
			}
			glDumpTargets = 0;
		}
	skip_rt:
		// Debug aid: a few frames are saved as half-size TGAs to
		// /dev_hdd0/data/Amnesia/shots/, so rendering can be checked without a
		// screenshot. Only when that folder exists.
		static int lFrame = 0;
		static int lEnabled = -1;
		++lFrame;
		if(lEnabled < 0)
		{
			struct stat st;
			lEnabled = stat("/dev_hdd0/data/Amnesia/shots", &st) == 0 ? 1 : 0;
		}
		if(lEnabled == 0) return;

		if(gsRequestedDumpTag[0] != 0 && glRequestedDumpCount < 400)
		{
			mpDevice->WaitIdle();
			char sTagPath[128];
			snprintf(sTagPath, sizeof(sTagPath), "/dev_hdd0/data/Amnesia/shots/frame_%s_%d.tga",
					 gsRequestedDumpTag, glRequestedDumpCount++);
			WriteTga(sTagPath, mpColorBuffer[mlCurrentBuffer], mlColorPitch, mvScreenSize.x,
					 mvScreenSize.y, 2);
			gsRequestedDumpTag[0] = 0;
		}

		// Forward-shader debug views (when the shader set was built with
		// them): a burst of frames that shows each view for two frames and
		// saves the second, as frame_NNNNN_vM.tga, all of the same moment.
		{
			static const int vBurstStarts[] = { 1810, 2710, 4810 };
			glShaderDebugMode = 0;
			for(int b = 0; b < 3; ++b)
			{
				const int k = lFrame - vBurstStarts[b];
				if(k < 0 || k > 32) continue;
				if(k >= 2 && (k % 2) == 0)
				{
					mpDevice->WaitIdle();
					char sPath[128];
					snprintf(sPath, sizeof(sPath), "/dev_hdd0/data/Amnesia/shots/frame_%05d_v%d.tga",
							 vBurstStarts[b], (k - 2) / 2);
					WriteTga(sPath, mpColorBuffer[mlCurrentBuffer], mlColorPitch, mvScreenSize.x,
							 mvScreenSize.y, 2);
				}
				if(k < 32) glShaderDebugMode = k / 2;
			}
		}
		if(!(lFrame == 60 || lFrame == 300 || (lFrame % 600) == 0)) return;
		if(lFrame > 12000) return;

		mpDevice->WaitIdle();
		Log(" RSX: frame %d (debug view %d): %d draws, %d framebuffer binds since the last dump\n",
			lFrame, glShaderDebugMode, mlDebugDrawCount, mlDebugFbBindCount);
		mlDebugDrawCount = 0; mlDebugFbBindCount = 0;
		char sPath[128];
		snprintf(sPath, sizeof(sPath), "/dev_hdd0/data/Amnesia/shots/frame_%05d.tga", lFrame);
		WriteTga(sPath, mpColorBuffer[mlCurrentBuffer], mlColorPitch, mvScreenSize.x, mvScreenSize.y, 2);
		// Also save the render targets of the next frame.
		gbDumpThisFrame = true;
		glDumpFramesLeft = 3;
		if(lFrame == 1200 || lFrame == 2400) { glDrawLogLeft = 160; glDrawLogIndex = 0; }
		glDumpTargets = 0;
		Log(" RSX: saved %s\n", sPath);
	}

	void cLowLevelGraphicsRSX::CopySurfaceToTexture(unsigned int alSrcOffset, unsigned int alSrcPitch,
													const cVector2l& avSrcSize, iTexture* apTex,
													const cVector2l &avPos, const cVector2l &avSize,
													const cVector2l &avTexOffset)
	{
		cTextureRSX* pTex = static_cast<cTextureRSX*>(apTex);
		if(pTex == NULL || pTex->CanBeRenderTarget() == false) return;

		cVector2l vPos = avPos, vSize = avSize, vDst = avTexOffset;
		if(vSize.x <= 0) vSize.x = avSrcSize.x;
		if(vSize.y <= 0) vSize.y = avSrcSize.y;
		if(vPos.x < 0) { vSize.x += vPos.x; vDst.x -= vPos.x; vPos.x = 0; }
		if(vPos.y < 0) { vSize.y += vPos.y; vDst.y -= vPos.y; vPos.y = 0; }
		if(vPos.x + vSize.x > avSrcSize.x) vSize.x = avSrcSize.x - vPos.x;
		if(vPos.y + vSize.y > avSrcSize.y) vSize.y = avSrcSize.y - vPos.y;
		if(vDst.x + vSize.x > pTex->GetWidth()) vSize.x = pTex->GetWidth() - vDst.x;
		if(vDst.y + vSize.y > pTex->GetHeight()) vSize.y = pTex->GetHeight() - vDst.y;
		if(vSize.x <= 0 || vSize.y <= 0 || vDst.x < 0 || vDst.y < 0) return;

		// Both surfaces are top-origin, so no flip (the GL backend flips
		// both sides of glCopyTexSubImage2D, which cancels out).
		rsxSetTransferImage(mpGcmContext, GCM_TRANSFER_LOCAL_TO_LOCAL,
							pTex->GetSurfaceOffset(), pTex->GetSurfacePitch(), vDst.x, vDst.y,
							alSrcOffset, alSrcPitch, vPos.x, vPos.y, vSize.x, vSize.y, 4);
		{
			static int lBlitLogs = 0;
			if(lBlitLogs < 32)
			{
				++lBlitLogs;
				Log("[ps3 blit] %x p%u -> '%s' %x p%u (%x..%x) %dx%d\n", alSrcOffset, alSrcPitch,
					pTex->GetName().c_str(), pTex->GetSurfaceOffset(), pTex->GetSurfacePitch(),
					pTex->GetSurfaceOffset(), pTex->GetSurfaceOffset() + pTex->GetSurfacePitch() * pTex->GetHeight(),
					vSize.x, vSize.y);
			}
		}
		mpDevice->NoteSurfaceRange(pTex->GetSurfaceOffset(),
			pTex->GetSurfacePitch() * (unsigned int)pTex->GetHeight());
		RSXWatchNote("blit %x/p%u (%d,%d) -> %x/p%u (%d,%d) %dx%d", alSrcOffset, alSrcPitch, vPos.x, vPos.y,
			pTex->GetSurfaceOffset(), pTex->GetSurfacePitch(), vDst.x, vDst.y, vSize.x, vSize.y);
		RSXWatchLabel(mpGcmContext);
		mpDevice->MarkTexturesDirty();
	}

	void cLowLevelGraphicsRSX::CopyFrameBufferToTexure(iTexture* apTex, const cVector2l &avPos,
													   const cVector2l &avSize, const cVector2l &avTexOffset)
	{
		if(apTex == NULL) return;
		cVector2l vSize = avSize;
		if(vSize.x <= 0) vSize.x = mvViewportSize.x;
		if(vSize.y <= 0) vSize.y = mvViewportSize.y;
		if(mpFrameBuffer == NULL) static_cast<cTextureRSX*>(apTex)->SetForceOpaqueAlpha(true);
		CopySurfaceToTexture(mlTargetColorOffset, mlTargetColorPitch, mvTargetSize, apTex,
							 mvViewportPos + avPos, vSize, avTexOffset);
	}

	bool cLowLevelGraphicsRSX::CopyPresentedFrameBufferToTexture(iTexture* apTex, const cVector2l &avPos,
																 const cVector2l &avSize,
																 const cVector2l &avTexOffset)
	{
		if(apTex == NULL || mbHasPresented == false) return false;
		static_cast<cTextureRSX*>(apTex)->SetForceOpaqueAlpha(true);
		CopySurfaceToTexture(mvColorOffset[mlCurrentBuffer ^ 1], mlColorPitch, mvScreenSize, apTex,
							 avPos, avSize, avTexOffset);
		return true;
	}

	cBitmap* cLowLevelGraphicsRSX::CopyFrameBufferToBitmap(const cVector2l &avScreenPos,
														   const cVector2l &avScreenSize)
	{
		cVector2l vSize = avScreenSize;
		if(vSize.x <= 0) vSize.x = mvViewportSize.x;
		if(vSize.y <= 0) vSize.y = mvViewportSize.y;
		cVector2l vPos = mvViewportPos + avScreenPos;

		cBitmap* pBmp = hplNew(cBitmap, ());
		pBmp->CreateData(cVector3l(vSize.x, vSize.y, 1), ePixelFormat_RGB, 0, 0);
		unsigned char* pDst = pBmp->GetData(0, 0)->mpData;
		memset(pDst, 0, (size_t)vSize.x * vSize.y * 3);

		// Read the finished pixels back from video memory.
		mpDevice->WaitIdle();
		const unsigned char* pSrc = (const unsigned char*)mpTargetColorData;
		if(pSrc == NULL) return pBmp;
		for(int y = 0; y < vSize.y; ++y)
		{
			const int sy = vPos.y + y;
			if(sy < 0 || sy >= mvTargetSize.y) continue;
			for(int x = 0; x < vSize.x; ++x)
			{
				const int sx = vPos.x + x;
				if(sx < 0 || sx >= mvTargetSize.x) continue;
				const unsigned char* p = pSrc + (size_t)sy * mlTargetColorPitch + sx * 4;
				unsigned char* d = pDst + ((size_t)y * vSize.x + x) * 3;
				d[0] = p[1]; d[1] = p[2]; d[2] = p[3];
			}
		}
		return pBmp;
	}

	//-----------------------------------------------------------------------

	void cLowLevelGraphicsRSX::SetCurrentFrameBuffer(iFrameBuffer* apFrameBuffer, const cVector2l &avPos,
													 const cVector2l& avSize)
	{
		cFrameBufferRSX* pFrameBuffer = static_cast<cFrameBufferRSX*>(apFrameBuffer);
		if(pFrameBuffer && pFrameBuffer->IsValid() == false && pFrameBuffer->CompileAndValidate() == false)
		{
			Warning("RSX: framebuffer '%s' is not usable; drawing to the display instead\n",
					pFrameBuffer->GetName().c_str());
			pFrameBuffer = NULL;
		}
		mpFrameBuffer = pFrameBuffer;
		++mlDebugFbBindCount;

		if(pFrameBuffer)
		{
			cTextureRSX* pColor = pFrameBuffer->GetColorTexture(0);
			cDepthStencilBufferRSX* pDepth = pFrameBuffer->GetDepthStencil();
			const cVector2l vSize = pFrameBuffer->GetSize();
			// A target without depth still needs a zeta surface; it borrows
			// the display's, and depth and stencil stay off while bound.
			const bool bDepthFits = vSize.x <= mvScreenSize.x && vSize.y <= mvScreenSize.y;
			BindSurface(pColor->GetSurfaceOffset(), pColor->GetSurfacePitch(), GCM_SURFACE_A8R8G8B8,
						pDepth ? pDepth->GetOffset() : mlDepthOffset,
						pDepth ? pDepth->GetPitch() : (bDepthFits ? mlDepthPitch : 64),
						pDepth != NULL, vSize.x, vSize.y);
			mpTargetColorData = pColor->GetSurfaceData();
			NoteDumpTarget(mpTargetColorData, pColor->GetSurfacePitch(), vSize.x, vSize.y);
		}
		else
		{
			SetDisplayTarget(mlCurrentBuffer);
		}

		mvViewportPos = avPos;
		mvViewportSize = (avSize.x < 0 || avSize.y < 0) ? mvTargetSize : avSize;
		ApplyViewport();
		ApplyDepthState();
		ApplyStencilState();
	}

	void cLowLevelGraphicsRSX::ApplyViewport()
	{
		const float x = (float)mvViewportPos.x, y = (float)mvViewportPos.y;
		const float w = (float)mvViewportSize.x, h = (float)mvViewportSize.y;
		// NDC +Y maps to the top row of the viewport, and Z from [-1,1] to
		// [0,1], as glViewport/glDepthRange(0,1) do.
		const float vScale[4] = { w * 0.5f, -h * 0.5f, 0.5f, 0.0f };
		const float vOffset[4] = { x + w * 0.5f, y + h * 0.5f, 0.5f, 0.0f };
		rsxSetViewport(mpGcmContext, (u16)mvViewportPos.x, (u16)mvViewportPos.y,
					   (u16)mvViewportSize.x, (u16)mvViewportSize.y, 0.0f, 1.0f, vScale, vOffset);
	}

	//////////////////////////////////////////////////////////////////////////
	// RENDER STATE
	//////////////////////////////////////////////////////////////////////////

	void cLowLevelGraphicsRSX::ApplyAllState()
	{
		ApplyColorMask();
		ApplyDepthState();
		ApplyStencilState();
		ApplyBlendState();
		rsxSetCullFaceEnable(mpGcmContext, mbCullActive ? GCM_TRUE : GCM_FALSE);
		rsxSetCullFace(mpGcmContext, GCM_CULL_BACK);
		SetCullMode(mCullMode);
		rsxSetAlphaTestEnable(mpGcmContext, mbAlphaTest ? GCM_TRUE : GCM_FALSE);
		rsxSetAlphaFunc(mpGcmContext, ToGcmFunc(mAlphaFunc), ToByte(mfAlphaRef));
		rsxSetPolygonOffsetFillEnable(mpGcmContext, mbPolygonOffset ? GCM_TRUE : GCM_FALSE);
		rsxSetPolygonOffset(mpGcmContext, mfPolygonOffsetSlope, mfPolygonOffsetBias);
		rsxSetShadeModel(mpGcmContext, GCM_SHADE_MODEL_SMOOTH);
		rsxSetUserClipPlaneControl(mpGcmContext, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
								   GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
								   GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE);
		ApplyScissor(false);
	}

	void cLowLevelGraphicsRSX::ApplyColorMask()
	{
		unsigned int lMask = 0;
		if(mvColorWrite[0]) lMask |= GCM_COLOR_MASK_R;
		if(mvColorWrite[1]) lMask |= GCM_COLOR_MASK_G;
		if(mvColorWrite[2]) lMask |= GCM_COLOR_MASK_B;
		if(mvColorWrite[3]) lMask |= GCM_COLOR_MASK_A;
		rsxSetColorMask(mpGcmContext, lMask);
	}

	void cLowLevelGraphicsRSX::ApplyDepthState()
	{
		// As in GL, a disabled depth test also stops depth writes.
		const bool bTest = mbDepthTest && mbTargetHasDepth;
		rsxSetDepthTestEnable(mpGcmContext, bTest ? GCM_TRUE : GCM_FALSE);
		rsxSetDepthFunc(mpGcmContext, ToGcmFunc(mDepthFunc));
		rsxSetDepthWriteEnable(mpGcmContext, (bTest && mbDepthWrite) ? GCM_TRUE : GCM_FALSE);
	}

	void cLowLevelGraphicsRSX::ApplyStencilState()
	{
		const bool bActive = mbStencilActive && mbTargetHasDepth;
		rsxSetStencilTestEnable(mpGcmContext, bActive ? GCM_TRUE : GCM_FALSE);
		rsxSetStencilMask(mpGcmContext, mlStencilWriteMask);
		rsxSetStencilFunc(mpGcmContext, ToGcmFunc(mvStencilFunc[0]), mlStencilRef, mlStencilMask);
		rsxSetStencilOp(mpGcmContext, ToGcmStencilOp(mvStencilFail[0]), ToGcmStencilOp(mvStencilZFail[0]),
						ToGcmStencilOp(mvStencilZPass[0]));
		rsxSetTwoSidedStencilTestEnable(mpGcmContext, (bActive && mbStencilTwoSide) ? GCM_TRUE : GCM_FALSE);
		if(mbStencilTwoSide)
		{
			rsxSetBackStencilMask(mpGcmContext, mlStencilWriteMask);
			rsxSetBackStencilFunc(mpGcmContext, ToGcmFunc(mvStencilFunc[1]), mlStencilRef, mlStencilMask);
			rsxSetBackStencilOp(mpGcmContext, ToGcmStencilOp(mvStencilFail[1]),
								ToGcmStencilOp(mvStencilZFail[1]), ToGcmStencilOp(mvStencilZPass[1]));
		}
	}

	void cLowLevelGraphicsRSX::ApplyBlendState()
	{
		rsxSetBlendEnable(mpGcmContext, mbBlendActive ? GCM_TRUE : GCM_FALSE);
		rsxSetBlendFunc(mpGcmContext, ToGcmBlend(mBlendSrcColor), ToGcmBlend(mBlendDstColor),
						ToGcmBlend(mBlendSrcAlpha), ToGcmBlend(mBlendDstAlpha));
		rsxSetBlendEquation(mpGcmContext, GCM_FUNC_ADD, GCM_FUNC_ADD);
	}

	void cLowLevelGraphicsRSX::SetColorWriteActive(bool abR, bool abG, bool abB, bool abA)
	{
		mvColorWrite[0] = abR; mvColorWrite[1] = abG; mvColorWrite[2] = abB; mvColorWrite[3] = abA;
		ApplyColorMask();
	}

	void cLowLevelGraphicsRSX::SetDepthWriteActive(bool abX)
	{
		mbDepthWrite = abX;
		ApplyDepthState();
	}

	void cLowLevelGraphicsRSX::SetDepthTestActive(bool abX)
	{
		mbDepthTest = abX;
		ApplyDepthState();
	}

	void cLowLevelGraphicsRSX::SetDepthTestFunc(eDepthTestFunc aFunc)
	{
		mDepthFunc = aFunc;
		rsxSetDepthFunc(mpGcmContext, ToGcmFunc(aFunc));
	}

	void cLowLevelGraphicsRSX::SetCullActive(bool abX)
	{
		mbCullActive = abX;
		rsxSetCullFaceEnable(mpGcmContext, abX ? GCM_TRUE : GCM_FALSE);
	}

	void cLowLevelGraphicsRSX::SetCullMode(eCullMode aMode)
	{
		mCullMode = aMode;
		// Same as the GL backend: Clockwise -> front face CCW, else CW. The
		// RSX judges winding like GL does (before our Y-flipping viewport);
		// the reversed mapping culled every GUI quad and most of the 3D scene.
		rsxSetFrontFace(mpGcmContext, aMode == eCullMode_Clockwise ? GCM_FRONTFACE_CCW : GCM_FRONTFACE_CW);
	}

	void cLowLevelGraphicsRSX::SetAlphaTestActive(bool abX)
	{
		mbAlphaTest = abX;
		rsxSetAlphaTestEnable(mpGcmContext, abX ? GCM_TRUE : GCM_FALSE);
	}

	void cLowLevelGraphicsRSX::SetAlphaTestFunc(eAlphaTestFunc aFunc, float afRef)
	{
		mAlphaFunc = aFunc;
		mfAlphaRef = afRef;
		rsxSetAlphaFunc(mpGcmContext, ToGcmFunc(aFunc), ToByte(afRef));
	}

	void cLowLevelGraphicsRSX::SetStencilActive(bool abX)
	{
		mbStencilActive = abX;
		ApplyStencilState();
	}

	void cLowLevelGraphicsRSX::SetStencilWriteMask(unsigned int alMask)
	{
		mlStencilWriteMask = alMask & 0xff;
		rsxSetStencilMask(mpGcmContext, mlStencilWriteMask);
		if(mbStencilTwoSide) rsxSetBackStencilMask(mpGcmContext, mlStencilWriteMask);
	}

	void cLowLevelGraphicsRSX::SetStencil(eStencilFunc aFunc, int alRef, unsigned int aMask,
										  eStencilOp aFailOp, eStencilOp aZFailOp, eStencilOp aZPassOp)
	{
		mbStencilTwoSide = false;
		mvStencilFunc[0] = mvStencilFunc[1] = aFunc;
		mlStencilRef = alRef;
		mlStencilMask = aMask;
		mvStencilFail[0] = mvStencilFail[1] = aFailOp;
		mvStencilZFail[0] = mvStencilZFail[1] = aZFailOp;
		mvStencilZPass[0] = mvStencilZPass[1] = aZPassOp;
		ApplyStencilState();
	}

	void cLowLevelGraphicsRSX::SetStencilTwoSide(eStencilFunc aFrontFunc, eStencilFunc aBackFunc,
												 int alRef, unsigned int aMask,
												 eStencilOp aFrontFailOp, eStencilOp aFrontZFailOp,
												 eStencilOp aFrontZPassOp,
												 eStencilOp aBackFailOp, eStencilOp aBackZFailOp,
												 eStencilOp aBackZPassOp)
	{
		mbStencilTwoSide = true;
		mvStencilFunc[0] = aFrontFunc;
		mvStencilFunc[1] = aBackFunc;
		mlStencilRef = alRef;
		mlStencilMask = aMask;
		mvStencilFail[0] = aFrontFailOp; mvStencilZFail[0] = aFrontZFailOp; mvStencilZPass[0] = aFrontZPassOp;
		mvStencilFail[1] = aBackFailOp; mvStencilZFail[1] = aBackZFailOp; mvStencilZPass[1] = aBackZPassOp;
		ApplyStencilState();
	}

	void cLowLevelGraphicsRSX::SetScissorActive(bool abX)
	{
		mbScissorActive = abX;
		ApplyScissor(false);
	}

	void cLowLevelGraphicsRSX::SetScissorRect(const cVector2l& avPos, const cVector2l& avSize)
	{
		// HPL scissor rectangles are top-left based, like the RSX window.
		mvScissorPos = avPos;
		mvScissorSize = avSize;
		if(mbScissorActive) ApplyScissor(false);
	}

	bool cLowLevelGraphicsRSX::GetGuiClipRect(cVector2l& avPos, cVector2l& avSize) const
	{
		// The GUI clips with four axis-aligned user planes (cGuiSet::
		// SetClipArea): 0 bottom, 1 top, 2 left, 3 right. The RSX only has
		// user clip planes as vertex program outputs, so turn them into a
		// window-space scissor rectangle instead.
		for(int i = 0; i < 4; ++i) if(mvClipPlaneActive[i] == false) return false;
		const cPlanef& bottom = mvClipPlanes[0];
		const cPlanef& top = mvClipPlanes[1];
		const cPlanef& left = mvClipPlanes[2];
		const cPlanef& right = mvClipPlanes[3];
		if(cMath::Abs(left.a) < 1e-5f || cMath::Abs(right.a) < 1e-5f ||
		   cMath::Abs(top.b) < 1e-5f || cMath::Abs(bottom.b) < 1e-5f)
			return false;

		const float fLeft = -left.d / left.a, fRight = -right.d / right.a;
		const float fTop = -top.d / top.b, fBottom = -bottom.d / bottom.b;

		const cMatrixf mtxMvp = GetModelViewProjection();
		float vMin[2] = { 1e30f, 1e30f }, vMax[2] = { -1e30f, -1e30f };
		const float vX[2] = { fLeft, fRight }, vY[2] = { fTop, fBottom };
		for(int i = 0; i < 2; ++i)
			for(int j = 0; j < 2; ++j)
			{
				const cVector3f vClip = cMath::MatrixMul(mtxMvp, cVector3f(vX[i], vY[j], 0));
				const float fWx = mvViewportPos.x + (vClip.x + 1.0f) * 0.5f * mvViewportSize.x;
				const float fWy = mvViewportPos.y + (1.0f - vClip.y) * 0.5f * mvViewportSize.y;
				if(fWx < vMin[0]) vMin[0] = fWx;
				if(fWx > vMax[0]) vMax[0] = fWx;
				if(fWy < vMin[1]) vMin[1] = fWy;
				if(fWy > vMax[1]) vMax[1] = fWy;
			}
		avPos = cVector2l((int)(vMin[0] + 0.5f), (int)(vMin[1] + 0.5f));
		avSize = cVector2l((int)(vMax[0] + 0.5f) - avPos.x, (int)(vMax[1] + 0.5f) - avPos.y);
		return true;
	}

	void cLowLevelGraphicsRSX::ApplyScissor(bool abUseClipPlanes)
	{
		int x0 = 0, y0 = 0, x1 = 4096, y1 = 4096;
		if(mbScissorActive)
		{
			x0 = mvScissorPos.x; y0 = mvScissorPos.y;
			x1 = x0 + mvScissorSize.x; y1 = y0 + mvScissorSize.y;
		}
		cVector2l vClipPos, vClipSize;
		const bool bClip = abUseClipPlanes && GetGuiClipRect(vClipPos, vClipSize);
		if(bClip)
		{
			x0 = cMath::Max(x0, vClipPos.x); y0 = cMath::Max(y0, vClipPos.y);
			x1 = cMath::Min(x1, vClipPos.x + vClipSize.x); y1 = cMath::Min(y1, vClipPos.y + vClipSize.y);
		}
		if(abUseClipPlanes && bClip == false && mbGuiScissorApplied == false) return;
		mbGuiScissorApplied = bClip;

		x0 = cMath::Clamp(x0, 0, 4095); y0 = cMath::Clamp(y0, 0, 4095);
		x1 = cMath::Clamp(x1, x0, 4096); y1 = cMath::Clamp(y1, y0, 4096);
		mvLastScissor[0] = x0; mvLastScissor[1] = y0; mvLastScissor[2] = x1 - x0; mvLastScissor[3] = y1 - y0;
		rsxSetScissor(mpGcmContext, (u16)x0, (u16)y0, (u16)(x1 - x0), (u16)(y1 - y0));
	}

	void cLowLevelGraphicsRSX::SetClipPlane(int alIdx, const cPlanef& aPlane)
	{
		if(alIdx >= 0 && alIdx < kMaxClipPlanes) mvClipPlanes[alIdx] = aPlane;
	}

	cPlanef cLowLevelGraphicsRSX::GetClipPlane(int alIdx)
	{
		if(alIdx >= 0 && alIdx < kMaxClipPlanes) return mvClipPlanes[alIdx];
		return cPlanef();
	}

	void cLowLevelGraphicsRSX::SetClipPlaneActive(int alIdx, bool abX)
	{
		if(alIdx >= 0 && alIdx < kMaxClipPlanes) mvClipPlaneActive[alIdx] = abX;
	}

	void cLowLevelGraphicsRSX::SetBlendActive(bool abX)
	{
		mbBlendActive = abX;
		rsxSetBlendEnable(mpGcmContext, abX ? GCM_TRUE : GCM_FALSE);
	}

	void cLowLevelGraphicsRSX::SetBlendFunc(eBlendFunc aSrcFactor, eBlendFunc aDestFactor)
	{
		SetBlendFuncSeparate(aSrcFactor, aDestFactor, aSrcFactor, aDestFactor);
	}

	void cLowLevelGraphicsRSX::SetBlendFuncSeparate(eBlendFunc aSrcFactorColor, eBlendFunc aDestFactorColor,
													eBlendFunc aSrcFactorAlpha, eBlendFunc aDestFactorAlpha)
	{
		mBlendSrcColor = aSrcFactorColor;
		mBlendDstColor = aDestFactorColor;
		mBlendSrcAlpha = aSrcFactorAlpha;
		mBlendDstAlpha = aDestFactorAlpha;
		rsxSetBlendFunc(mpGcmContext, ToGcmBlend(mBlendSrcColor), ToGcmBlend(mBlendDstColor),
						ToGcmBlend(mBlendSrcAlpha), ToGcmBlend(mBlendDstAlpha));
	}

	void cLowLevelGraphicsRSX::SetPolygonOffsetActive(bool abX)
	{
		mbPolygonOffset = abX;
		rsxSetPolygonOffsetFillEnable(mpGcmContext, abX ? GCM_TRUE : GCM_FALSE);
	}

	void cLowLevelGraphicsRSX::SetPolygonOffset(float afBias, float afSlopeScaleBias)
	{
		// Same as glPolygonOffset(slope, bias) in the GL backend.
		mfPolygonOffsetBias = afBias;
		mfPolygonOffsetSlope = afSlopeScaleBias;
		rsxSetPolygonOffset(mpGcmContext, afSlopeScaleBias, afBias);
	}

	//////////////////////////////////////////////////////////////////////////
	// MATRICES
	//////////////////////////////////////////////////////////////////////////

	void cLowLevelGraphicsRSX::PushMatrix(eMatrix aMtxType)
	{
		mvMatrixStack[aMtxType].push_back(mvMatrixStack[aMtxType].back());
	}

	void cLowLevelGraphicsRSX::PopMatrix(eMatrix aMtxType)
	{
		if(mvMatrixStack[aMtxType].size() > 1) mvMatrixStack[aMtxType].pop_back();
	}

	void cLowLevelGraphicsRSX::SetIdentityMatrix(eMatrix aMtxType)
	{
		mvMatrixStack[aMtxType].back() = cMatrixf::Identity;
	}

	void cLowLevelGraphicsRSX::SetMatrix(eMatrix aMtxType, const cMatrixf& a_mtxA)
	{
		mvMatrixStack[aMtxType].back() = a_mtxA;
	}

	void cLowLevelGraphicsRSX::SetOrthoProjection(const cVector2f& avSize, float afMin, float afMax)
	{
		SetOrthoProjection(cVector3f(0, 0, afMin), cVector3f(avSize.x, avSize.y, afMax));
	}

	void cLowLevelGraphicsRSX::SetOrthoProjection(const cVector3f& avMin, const cVector3f& avMax)
	{
		// Same convention as glOrtho(min.x, max.x, max.y, min.y, min.z, max.z),
		// which is what the GL backend sets up for 2D drawing.
		const float l = avMin.x, r = avMax.x, t = avMin.y, b = avMax.y;
		const float n = avMin.z, f = avMax.z;
		mvMatrixStack[eMatrix_Projection].back() = cMatrixf(
			2.0f / (r - l), 0, 0, -(r + l) / (r - l),
			0, 2.0f / (t - b), 0, -(t + b) / (t - b),
			0, 0, -2.0f / (f - n), -(f + n) / (f - n),
			0, 0, 0, 1);
	}

	cMatrixf cLowLevelGraphicsRSX::GetModelViewProjection() const
	{
		return cMath::MatrixMul(mvMatrixStack[eMatrix_Projection].back(), mvMatrixStack[eMatrix_ModelView].back());
	}

	//////////////////////////////////////////////////////////////////////////
	// TEXTURES
	//////////////////////////////////////////////////////////////////////////

	void cLowLevelGraphicsRSX::SetTexture(unsigned int alUnit, iTexture* apTex)
	{
		if(alUnit < kMaxTextureUnits) mvTextures[alUnit] = apTex;
	}

	void cLowLevelGraphicsRSX::ForgetTextureUnits()
	{
		for(int i = 0; i < kMaxTextureUnits; ++i) mvTextureUnits[i].mbValid = false;
	}

	static char gsWatchTex[160];

	void cLowLevelGraphicsRSX::BindTextures(cGpuProgramRSX* apProgram)
	{
		gsWatchTex[0] = 0;
		int lTexLen = 0;
		for(unsigned int i = 0; i < apProgram->GetSamplerCount(); ++i)
		{
			const int lUnit = apProgram->GetSamplerUnit(i);
			const bool bCube = apProgram->GetSamplerIsCube(i);
			cTextureRSX* pTex = static_cast<cTextureRSX*>(mvTextures[apProgram->GetSamplerSourceUnit(i)]);
			if(pTex == NULL || pTex->IsReady() == false ||
			   (pTex->GetType() == eTextureType_CubeMap) != bCube)
				pTex = bCube ? mpWhiteCubeTexture : mpWhiteTexture;

			gcmTexture tex;
			// GUI programs handle opaque screen copies in the shader (see
			// gui_texopaque_f), so they never get the alpha remap.
			if(pTex->GetGcmTexture(&tex, apProgram->IsGuiProgram()) == false) continue;
			const bool bRect = pTex->GetType() == eTextureType_Rect;
			const int lMips = pTex->GetMipLevels();

			unsigned char lMin = GCM_TEXTURE_LINEAR, lMag = GCM_TEXTURE_LINEAR;
			switch(pTex->GetFilter())
			{
			case eTextureFilter_Nearest:
				lMin = lMips > 1 ? GCM_TEXTURE_NEAREST_MIPMAP_NEAREST : GCM_TEXTURE_NEAREST;
				lMag = GCM_TEXTURE_NEAREST;
				break;
			case eTextureFilter_Trilinear:
				lMin = lMips > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_LINEAR : GCM_TEXTURE_LINEAR;
				break;
			default:
				lMin = lMips > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_NEAREST : GCM_TEXTURE_LINEAR;
				break;
			}

			if(gbRSXWatchDraws && lTexLen < (int)sizeof(gsWatchTex) - 40)
				lTexLen += snprintf(gsWatchTex + lTexLen, sizeof(gsWatchTex) - lTexLen, " t%d=%x/f%x/%dx%d/p%u/m%d%s",
					lUnit, (unsigned)tex.offset, (unsigned)tex.format, tex.width, tex.height, (unsigned)tex.pitch,
					(int)tex.mipmap, tex.cubemap ? "/cube" : "");
			if(PS3FastDraw())
			{
				uint32_t vData[16];
				static_assert(sizeof(gcmTexture) <= 13 * 4, "texture unit state too small");
				memset(vData, 0, sizeof(vData));
				memcpy(vData, &tex, sizeof(tex));
				vData[13] = ((uint32_t)lMips << 16) | ((uint32_t)lMin << 8) | lMag;
				vData[14] = ToGcmAniso(pTex->GetAnisotropy());
				vData[15] = ((uint32_t)ToGcmWrap(pTex->GetWrapS(), bRect) << 16) |
					((uint32_t)ToGcmWrap(pTex->GetWrapT(), bRect) << 8) | ToGcmWrap(pTex->GetWrapR(), bRect);
				cTextureUnitState& state = mvTextureUnits[lUnit];
				if(state.mbValid && memcmp(state.mvData, vData, sizeof(vData)) == 0) continue;
				state.mbValid = true;
				memcpy(state.mvData, vData, sizeof(vData));
			}
			++gPS3DrawStats.mlTextures;
			rsxLoadTexture(mpGcmContext, (u8)lUnit, &tex);
			rsxTextureControl(mpGcmContext, (u8)lUnit, GCM_TRUE, 0, (u16)((lMips - 1) << 8),
							  ToGcmAniso(pTex->GetAnisotropy()));
			rsxTextureFilter(mpGcmContext, (u8)lUnit, 0, lMin, lMag, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
			rsxTextureWrapMode(mpGcmContext, (u8)lUnit, ToGcmWrap(pTex->GetWrapS(), bRect),
							   ToGcmWrap(pTex->GetWrapT(), bRect), ToGcmWrap(pTex->GetWrapR(), bRect),
							   GCM_TEXTURE_UNSIGNED_REMAP_NORMAL,
							   // Compares the texel with the coordinate: 1 where nothing is nearer.
							   pTex->IsDepth() ? GCM_TEXTURE_ZFUNC_GEQUAL : GCM_TEXTURE_ZFUNC_LESS, 0);
		}
	}

	//////////////////////////////////////////////////////////////////////////
	// DRAWING
	//////////////////////////////////////////////////////////////////////////

	void cLowLevelGraphicsRSX::WatchDraw(cGpuProgramRSX* apProgram, const char* apKind, unsigned int alCount, unsigned int alPrim)
	{
		if(!gbRSXWatchDraws) return;
		RSXWatchNote("%s %s prim %u n %u surf %x/p%u %dx%d z %x/p%u%s%s", apKind,
			apProgram ? apProgram->GetName().c_str() : "?", alPrim, alCount, mlTargetColorOffset, mlTargetColorPitch,
			mvTargetSize.x, mvTargetSize.y, mlWatchDepthOffset, mlWatchDepthPitch, mbTargetHasDepth ? "" : " (no z)", gsWatchTex);
		RSXWatchLabel(mpGcmContext);
	}

	cGpuProgramRSX* cLowLevelGraphicsRSX::SelectProgram(bool abImmediate)
	{
		(void)abImmediate;
		cGpuProgramRSX* pProgram = cGpuProgramRSX::GetCurrent();
		if(pProgram && pProgram->IsLinked()) return pProgram;

		// No program: GL fixed function, texture unit 0 modulated by the
		// vertex colour when a texture is bound.
		eGuiProgram program = eGuiProgram_Color;
		cTextureRSX* pTex = static_cast<cTextureRSX*>(mvTextures[0]);
		if(pTex && pTex->IsReady())
		{
			if(pTex->GetType() == eTextureType_CubeMap) program = eGuiProgram_Cube;
			else if(pTex->GetType() == eTextureType_Rect) program = eGuiProgram_Rect;
			else program = pTex->GetForceOpaqueAlpha() ? eGuiProgram_TexOpaque : eGuiProgram_Tex;
		}
		pProgram = mvGuiPrograms[program];
		pProgram->SetUniformMatrixByName("uWvp", GetModelViewProjection());
		return pProgram;
	}

	bool cLowLevelGraphicsRSX::PrepareDraw(cGpuProgramRSX* apProgram, bool abImmediate)
	{
		++mlDebugDrawCount;
		++gPS3DrawStats.mlDraws;
		(void)abImmediate;
		if(apProgram->UsesBuiltInMatrices())
		{
			const cMatrixf& mtxModelView = mvMatrixStack[eMatrix_ModelView].back();
			const cMatrixf& mtxProjection = mvMatrixStack[eMatrix_Projection].back();
			// Map geometry is in world space, so most draws share one matrix.
			if(mlMatrixSerial == 0 || PS3FastDraw() == false ||
			   memcmp(&mtxLastModelView, &mtxModelView, sizeof(cMatrixf)) != 0 ||
			   memcmp(&mtxLastProjection, &mtxProjection, sizeof(cMatrixf)) != 0)
			{
				mtxLastModelView = mtxModelView;
				mtxLastProjection = mtxProjection;
				mtxLastMvp = cMath::MatrixMul(mtxProjection, mtxModelView);
				// Inverse transpose of the model-view's upper 3x3.
				mtxLastNormal = cMath::MatrixInverse(mtxModelView).GetTranspose();
				if(++mlMatrixSerial == 0) mlMatrixSerial = 1;
			}
			apProgram->SetBuiltInMatrices(mtxLastMvp, mtxLastModelView, mtxLastNormal, mlMatrixSerial);
		}

		apProgram->SetDebugMode((float)glShaderDebugMode);
		const bool bChanged = apProgram->GetLinkId() != mlLastAppliedProgramId;
		if(apProgram->Apply(mpGcmContext, bChanged) == false) return false;
		mlLastAppliedProgramId = apProgram->GetLinkId();

		if(mpDevice->TakeTextureCacheDirty())
			rsxInvalidateTextureCache(mpGcmContext, GCM_INVALIDATE_TEXTURE);
		BindTextures(apProgram);
		ApplyScissor(true);
		return true;
	}

	void cLowLevelGraphicsRSX::BindStreams(cGpuProgramRSX* apProgram, const cRSXVertexStream* apStreams)
	{
		uint32_t lUsedMask = 0;
		for(int lSlot = 0; lSlot < eRSXAttrib_LastEnum; ++lSlot)
		{
			const int lIndex = apProgram->GetAttribIndex(lSlot);
			if(lIndex < 0 || lIndex > 15) continue;
			const cRSXVertexStream& stream = apStreams[lSlot];
			if(stream.mbUsed)
				rsxBindVertexArrayAttrib(mpGcmContext, (u8)lIndex, 0, stream.mlOffset & ~cRSXDevice::kHostOffset, (u8)stream.mlStride,
										 (u8)stream.mlElems, (u8)stream.mlType,
										 (stream.mlOffset & cRSXDevice::kHostOffset) ? GCM_LOCATION_CELL : GCM_LOCATION_RSX);
			else
				rsxBindVertexArrayAttrib(mpGcmContext, (u8)lIndex, 0, mlDefaultAttribsOffset + lSlot * 16, 0,
										 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
			lUsedMask |= 1u << lIndex;
		}
		// Disable what an earlier draw left bound.
		const uint32_t lStale = mlBoundAttribMask & ~lUsedMask;
		for(int i = 0; i < 16; ++i)
			if(lStale & (1u << i))
				rsxBindVertexArrayAttrib(mpGcmContext, (u8)i, 0, 0, 0, 0, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
		mlBoundAttribMask = lUsedMask;
	}

	// Notes draws that took long, and if the command buffer went on to its next part.
	struct cCommandWait
	{
		cCommandWait(gcmContextData* apContext) : mpContext(apContext), mpBegin(apContext->begin), mlStart(PS3ProfTicks()) {}
		~cCommandWait()
		{
			static unsigned int lParts = 0, lFrom = 0;
			const bool bNext = mpContext->begin != mpBegin;
			const unsigned long long lTicks = PS3ProfTicks() - mlStart;
			if(bNext) ++lParts;
			if(lTicks > 79800 * 2)	// 2 ms
				PS3ProfAddTicks(bNext ? "        draw: command buffer full" : "        draw: other wait", lTicks);
			const unsigned int lFrame = cRSXDevice::Get()->GetFrame();
			if(lFrame - lFrom < 600) return;
			if(lFrom) Log("[ps3 prof] command buffer: %u parts in %u frames, part of %u KiB\n", lParts, lFrame - lFrom,
				(unsigned int)((char*)mpContext->end - (char*)mpContext->begin) / 1024);
			lFrom = lFrame; lParts = 0;
		}
		gcmContextData* mpContext;
		u32* mpBegin;
		unsigned long long mlStart;
	};

	void cLowLevelGraphicsRSX::DrawStreams(const cRSXVertexStream* apStreams, unsigned int alIndexOffset,
										   unsigned int alIndexCount, bool abIndices32,
										   eVertexBufferDrawType aDrawType)
	{
		if(alIndexCount == 0) return;
		cCommandWait wait(mpGcmContext);
		cGpuProgramRSX* pProgram = SelectProgram(false);
		if(pProgram == NULL || PrepareDraw(pProgram, false) == false) return;
		if(glDrawLogLeft > 0) LogDrawState(pProgram, NULL, alIndexCount);
		BindStreams(pProgram, apStreams);
		rsxDrawIndexArray(mpGcmContext, (u8)ToGcmPrimitive(aDrawType), alIndexOffset & ~cRSXDevice::kHostOffset, alIndexCount,
						  abIndices32 ? GCM_INDEX_TYPE_32B : GCM_INDEX_TYPE_16B,
						  (alIndexOffset & cRSXDevice::kHostOffset) ? GCM_LOCATION_CELL : GCM_LOCATION_RSX);
		if(gbPS3GpuCounting) PS3GpuCountDraw(pProgram->GetFragmentName(), pProgram->GetFragmentInstructions());
		WatchDraw(pProgram, abIndices32 ? "draw idx32" : "draw idx16", alIndexCount, ToGcmPrimitive(aDrawType));
	}

	void cLowLevelGraphicsRSX::DrawImmediate(const float* apVertices, unsigned int alVertexCount,
											 const unsigned int* apIndices, unsigned int alIndexCount,
											 eVertexBufferDrawType aDrawType, bool abColor, bool abTexCoord)
	{
		if(alVertexCount == 0 || mpDevice == NULL) return;
		cGpuProgramRSX* pProgram = SelectProgram(true);
		if(pProgram == NULL || PrepareDraw(pProgram, true) == false) return;
		if(glDrawLogLeft > 0) LogDrawState(pProgram, apVertices, alVertexCount);

		const unsigned int lBytes = alVertexCount * kImmediateStride * 4;
		unsigned int lOffset = 0;
		void* pData = mpDevice->AllocTransient(lBytes + 16, 16, &lOffset);
		if(pData == NULL) return;
		memcpy(pData, apVertices, lBytes);
		// The current colour (glColor) when the colour array is off.
		float* pColor = (float*)((unsigned char*)pData + lBytes);
		pColor[0] = mCurrentColor.r; pColor[1] = mCurrentColor.g; pColor[2] = mCurrentColor.b; pColor[3] = mCurrentColor.a;

		cRSXVertexStream vStreams[eRSXAttrib_LastEnum];
		const unsigned int lStride = kImmediateStride * 4;
		vStreams[eRSXAttrib_Position].mbUsed = true;
		vStreams[eRSXAttrib_Position].mlOffset = lOffset;
		vStreams[eRSXAttrib_Position].mlStride = lStride;
		vStreams[eRSXAttrib_Position].mlElems = 3;
		vStreams[eRSXAttrib_Position].mlType = GCM_VERTEX_DATA_TYPE_F32;
		vStreams[eRSXAttrib_Color].mbUsed = true;
		vStreams[eRSXAttrib_Color].mlOffset = abColor ? lOffset + 12 : lOffset + lBytes;
		vStreams[eRSXAttrib_Color].mlStride = abColor ? lStride : 0;
		vStreams[eRSXAttrib_Color].mlElems = 4;
		vStreams[eRSXAttrib_Color].mlType = GCM_VERTEX_DATA_TYPE_F32;
		if(abTexCoord)
		{
			vStreams[eRSXAttrib_TexCoord0].mbUsed = true;
			vStreams[eRSXAttrib_TexCoord0].mlOffset = lOffset + 28;
			vStreams[eRSXAttrib_TexCoord0].mlStride = lStride;
			vStreams[eRSXAttrib_TexCoord0].mlElems = 3;
			vStreams[eRSXAttrib_TexCoord0].mlType = GCM_VERTEX_DATA_TYPE_F32;
		}
		vStreams[eRSXAttrib_Normal].mbUsed = true;
		vStreams[eRSXAttrib_Normal].mlOffset = lOffset + 40;
		vStreams[eRSXAttrib_Normal].mlStride = lStride;
		vStreams[eRSXAttrib_Normal].mlElems = 3;
		vStreams[eRSXAttrib_Normal].mlType = GCM_VERTEX_DATA_TYPE_F32;
		BindStreams(pProgram, vStreams);

		const unsigned int lPrim = ToGcmPrimitive(aDrawType);
		if(apIndices && alIndexCount)
		{
			unsigned int lIndexOffset = 0;
			void* pIndices = mpDevice->AllocTransient(alIndexCount * 4, 16, &lIndexOffset);
			if(pIndices == NULL) return;
			memcpy(pIndices, apIndices, alIndexCount * 4);
			rsxDrawIndexArray(mpGcmContext, (u8)lPrim, lIndexOffset, alIndexCount, GCM_INDEX_TYPE_32B,
							  GCM_LOCATION_RSX);
			if(gbPS3GpuCounting) PS3GpuCountDraw(pProgram->GetFragmentName(), pProgram->GetFragmentInstructions());
			WatchDraw(pProgram, "imm idx32", alIndexCount, lPrim);
		}
		else
		{
			rsxDrawVertexArray(mpGcmContext, lPrim, 0, alVertexCount);
			if(gbPS3GpuCounting) PS3GpuCountDraw(pProgram->GetFragmentName(), pProgram->GetFragmentInstructions());
			WatchDraw(pProgram, "imm", alVertexCount, lPrim);
		}
	}

	//-----------------------------------------------------------------------

	void cLowLevelGraphicsRSX::DrawTriangle(tVertexVec& avVtx)
	{
		if(avVtx.size() < 3) return;
		float v[3 * kImmediateStride];
		for(int i = 0; i < 3; ++i) PutVertex(&v[i * kImmediateStride], avVtx[i].pos, avVtx[i].col, avVtx[i].tex);
		DrawImmediate(v, 3, NULL, 0, eVertexBufferDrawType_Tri);
	}

	void cLowLevelGraphicsRSX::DrawQuad(const cVector3f &avPos, const cVector2f &avSize, const cColor& aColor)
	{
		DrawQuad(avPos, avSize, cVector2f(0, 0), cVector2f(1, 1), aColor);
	}

	void cLowLevelGraphicsRSX::DrawQuad(const cVector3f &avPos, const cVector2f &avSize,
										const cVector2f &avMinTexCoord, const cVector2f &avMaxTexCoord,
										const cColor& aColor)
	{
		float v[4 * kImmediateStride];
		PutVertex(&v[0 * kImmediateStride], avPos, aColor, cVector3f(avMinTexCoord.x, avMinTexCoord.y, 0));
		PutVertex(&v[1 * kImmediateStride], cVector3f(avPos.x + avSize.x, avPos.y, avPos.z), aColor,
				  cVector3f(avMaxTexCoord.x, avMinTexCoord.y, 0));
		PutVertex(&v[2 * kImmediateStride], cVector3f(avPos.x + avSize.x, avPos.y + avSize.y, avPos.z), aColor,
				  cVector3f(avMaxTexCoord.x, avMaxTexCoord.y, 0));
		PutVertex(&v[3 * kImmediateStride], cVector3f(avPos.x, avPos.y + avSize.y, avPos.z), aColor,
				  cVector3f(avMinTexCoord.x, avMaxTexCoord.y, 0));
		DrawImmediate(v, 4, NULL, 0, eVertexBufferDrawType_Quad);
	}

	void cLowLevelGraphicsRSX::DrawQuad(const cVector3f &avPos, const cVector2f &avSize,
										const cVector2f &avMinTexCoord0, const cVector2f &avMaxTexCoord0,
										const cVector2f &avMinTexCoord1, const cVector2f &avMaxTexCoord1,
										const cColor& aColor)
	{
		// Programs here read one texture coordinate set.
		(void)avMinTexCoord1; (void)avMaxTexCoord1;
		DrawQuad(avPos, avSize, avMinTexCoord0, avMaxTexCoord0, aColor);
	}

	void cLowLevelGraphicsRSX::DrawQuad(const tVertexVec &avVtx)
	{
		if(avVtx.size() < 4) return;
		float v[4 * kImmediateStride];
		for(int i = 0; i < 4; ++i) PutVertex(&v[i * kImmediateStride], avVtx[i].pos, avVtx[i].col, avVtx[i].tex);
		DrawImmediate(v, 4, NULL, 0, eVertexBufferDrawType_Quad);
	}

	void cLowLevelGraphicsRSX::DrawQuad(const tVertexVec &avVtx, const cColor aCol)
	{
		if(avVtx.size() < 4) return;
		float v[4 * kImmediateStride];
		for(int i = 0; i < 4; ++i) PutVertex(&v[i * kImmediateStride], avVtx[i].pos, aCol, avVtx[i].tex);
		DrawImmediate(v, 4, NULL, 0, eVertexBufferDrawType_Quad);
	}

	void cLowLevelGraphicsRSX::DrawQuad(const tVertexVec &avVtx, const float afZ)
	{
		if(avVtx.size() < 4) return;
		float v[4 * kImmediateStride];
		for(int i = 0; i < 4; ++i)
			PutVertex(&v[i * kImmediateStride], avVtx[i].pos, avVtx[i].col,
					  cVector3f(avVtx[i].tex.x, avVtx[i].tex.y, afZ));
		DrawImmediate(v, 4, NULL, 0, eVertexBufferDrawType_Quad);
	}

	void cLowLevelGraphicsRSX::DrawQuad(const tVertexVec &avVtx, const float afZ, const cColor &aCol)
	{
		if(avVtx.size() < 4) return;
		float v[4 * kImmediateStride];
		for(int i = 0; i < 4; ++i)
			PutVertex(&v[i * kImmediateStride], avVtx[i].pos, aCol, cVector3f(avVtx[i].tex.x, avVtx[i].tex.y, afZ));
		DrawImmediate(v, 4, NULL, 0, eVertexBufferDrawType_Quad);
	}

	void cLowLevelGraphicsRSX::DrawQuadMultiTex(const tVertexVec &avVtx, const tVector3fVec &avExtraUvs)
	{
		(void)avExtraUvs;
		DrawQuad(avVtx);
	}

	void cLowLevelGraphicsRSX::DrawLine(const cVector3f& avBegin, const cVector3f& avEnd, cColor aCol)
	{
		DrawLine(avBegin, aCol, avEnd, aCol);
	}

	void cLowLevelGraphicsRSX::DrawLine(const cVector3f& avBegin, const cColor& aBeginCol,
										const cVector3f& avEnd, const cColor& aEndCol)
	{
		float v[2 * kImmediateStride];
		PutVertex(&v[0], avBegin, aBeginCol, cVector3f(0));
		PutVertex(&v[kImmediateStride], avEnd, aEndCol, cVector3f(0));
		DrawImmediate(v, 2, NULL, 0, eVertexBufferDrawType_Line, true, false);
	}

	void cLowLevelGraphicsRSX::DrawBoxMinMax(const cVector3f& avMin, const cVector3f& avMax, cColor aCol)
	{
		const cVector3f c[8] = {
			cVector3f(avMin.x, avMin.y, avMin.z), cVector3f(avMax.x, avMin.y, avMin.z),
			cVector3f(avMax.x, avMax.y, avMin.z), cVector3f(avMin.x, avMax.y, avMin.z),
			cVector3f(avMin.x, avMin.y, avMax.z), cVector3f(avMax.x, avMin.y, avMax.z),
			cVector3f(avMax.x, avMax.y, avMax.z), cVector3f(avMin.x, avMax.y, avMax.z) };
		static const int e[24] = { 0,1, 1,2, 2,3, 3,0, 4,5, 5,6, 6,7, 7,4, 0,4, 1,5, 2,6, 3,7 };
		float v[24 * kImmediateStride];
		for(int i = 0; i < 24; ++i) PutVertex(&v[i * kImmediateStride], c[e[i]], aCol, cVector3f(0));
		DrawImmediate(v, 24, NULL, 0, eVertexBufferDrawType_Line, true, false);
	}

	void cLowLevelGraphicsRSX::DrawSphere(const cVector3f& avPos, float afRadius, cColor aCol)
	{
		DrawSphere(avPos, afRadius, aCol, aCol, aCol);
	}

	void cLowLevelGraphicsRSX::DrawSphere(const cVector3f& avPos, float afRadius, cColor aColX, cColor aColY,
										  cColor aColZ)
	{
		// Three great circles, like the GL backend.
		const int kSegments = 32;
		float v[3 * kSegments * 2 * kImmediateStride];
		int n = 0;
		for(int axis = 0; axis < 3; ++axis)
		{
			const cColor& col = axis == 0 ? aColX : (axis == 1 ? aColY : aColZ);
			for(int i = 0; i < kSegments; ++i)
			{
				for(int k = 0; k < 2; ++k)
				{
					const float a = (float)(i + k) / (float)kSegments * k2Pif;
					const float s = sinf(a) * afRadius, c = cosf(a) * afRadius;
					cVector3f p = avPos;
					if(axis == 0) { p.y += s; p.z += c; }
					else if(axis == 1) { p.x += s; p.z += c; }
					else { p.x += s; p.y += c; }
					PutVertex(&v[n++ * kImmediateStride], p, col, cVector3f(0));
				}
			}
		}
		DrawImmediate(v, n, NULL, 0, eVertexBufferDrawType_Line, true, false);
	}

	void cLowLevelGraphicsRSX::DrawLineQuad(const cRect2f& aRect, float afZ, cColor aCol)
	{
		DrawLineQuad(cVector3f(aRect.x, aRect.y, afZ), cVector2f(aRect.w, aRect.h), aCol);
	}

	void cLowLevelGraphicsRSX::DrawLineQuad(const cVector3f &avPos, const cVector2f &avSize, cColor aCol)
	{
		float v[4 * kImmediateStride];
		PutVertex(&v[0 * kImmediateStride], avPos, aCol, cVector3f(0));
		PutVertex(&v[1 * kImmediateStride], cVector3f(avPos.x + avSize.x, avPos.y, avPos.z), aCol, cVector3f(0));
		PutVertex(&v[2 * kImmediateStride], cVector3f(avPos.x + avSize.x, avPos.y + avSize.y, avPos.z), aCol,
				  cVector3f(0));
		PutVertex(&v[3 * kImmediateStride], cVector3f(avPos.x, avPos.y + avSize.y, avPos.z), aCol, cVector3f(0));
		DrawImmediate(v, 4, NULL, 0, eVertexBufferDrawType_LineLoop, true, false);
	}

	//////////////////////////////////////////////////////////////////////////
	// BATCH (same layout and semantics as the GL backend)
	//////////////////////////////////////////////////////////////////////////

	void cLowLevelGraphicsRSX::AddVertexToBatch(const cVertex *apVtx)
	{
		const size_t n = mvBatchVertices.size();
		mvBatchVertices.resize(n + kImmediateStride);
		float* p = &mvBatchVertices[n];
		p[0] = apVtx->pos.x; p[1] = apVtx->pos.y; p[2] = apVtx->pos.z;
		p[3] = apVtx->col.r; p[4] = apVtx->col.g; p[5] = apVtx->col.b; p[6] = apVtx->col.a;
		p[7] = apVtx->tex.x; p[8] = apVtx->tex.y; p[9] = apVtx->tex.z;
		p[10] = apVtx->norm.x; p[11] = apVtx->norm.y; p[12] = apVtx->norm.z;
	}

	void cLowLevelGraphicsRSX::AddVertexToBatch(const cVertex *apVtx, const cVector3f* avTransform)
	{
		const size_t n = mvBatchVertices.size();
		mvBatchVertices.resize(n + kImmediateStride);
		float* p = &mvBatchVertices[n];
		p[0] = apVtx->pos.x + avTransform->x; p[1] = apVtx->pos.y + avTransform->y; p[2] = apVtx->pos.z + avTransform->z;
		p[3] = apVtx->col.r; p[4] = apVtx->col.g; p[5] = apVtx->col.b; p[6] = apVtx->col.a;
		p[7] = apVtx->tex.x; p[8] = apVtx->tex.y; p[9] = apVtx->tex.z;
		p[10] = apVtx->norm.x; p[11] = apVtx->norm.y; p[12] = apVtx->norm.z;
	}

	void cLowLevelGraphicsRSX::AddVertexToBatch(const cVertex *apVtx, const cMatrixf* aMtx)
	{
		// Unimplemented in the GL backend as well.
		(void)apVtx; (void)aMtx;
	}

	void cLowLevelGraphicsRSX::AddVertexToBatch_Size2D(const cVertex *apVtx, const cVector3f* avTransform,
													   const cColor* apCol, const float& mfW, const float& mfH)
	{
		const size_t n = mvBatchVertices.size();
		mvBatchVertices.resize(n + kImmediateStride);
		float* p = &mvBatchVertices[n];
		p[0] = avTransform->x + mfW; p[1] = avTransform->y + mfH; p[2] = avTransform->z;
		p[3] = apCol->r; p[4] = apCol->g; p[5] = apCol->b; p[6] = apCol->a;
		p[7] = apVtx->tex.x; p[8] = apVtx->tex.y; p[9] = apVtx->tex.z;
		p[10] = 0; p[11] = 0; p[12] = 1;
	}

	void cLowLevelGraphicsRSX::AddVertexToBatch_Raw(const cVector3f& avPos, const cColor &aColor,
													const cVector3f& avTex)
	{
		const size_t n = mvBatchVertices.size();
		mvBatchVertices.resize(n + kImmediateStride);
		PutVertex(&mvBatchVertices[n], avPos, aColor, avTex);
	}

	void cLowLevelGraphicsRSX::AddIndexToBatch(int alIndex)
	{
		mvBatchIndices.push_back((unsigned int)alIndex);
	}

	void cLowLevelGraphicsRSX::AddTexCoordToBatch(unsigned int alUnit, const cVector3f *apCoord)
	{
		// Extra texture coordinate sets feed only the desktop deferred
		// renderer's post effects.
		(void)alUnit; (void)apCoord;
	}

	void cLowLevelGraphicsRSX::FlushTriBatch(tVtxBatchFlag aTypeFlags, bool abAutoClear)
	{
		if(mvBatchVertices.empty() == false && mvBatchIndices.empty() == false)
			DrawImmediate(&mvBatchVertices[0], (unsigned int)(mvBatchVertices.size() / kImmediateStride),
						  &mvBatchIndices[0], (unsigned int)mvBatchIndices.size(), eVertexBufferDrawType_Tri,
						  (aTypeFlags & eVtxBatchFlag_Color0) != 0, (aTypeFlags & eVtxBatchFlag_Texture0) != 0);
		if(abAutoClear) ClearBatch();
	}

	void cLowLevelGraphicsRSX::FlushQuadBatch(tVtxBatchFlag aTypeFlags, bool abAutoClear)
	{
		if(mvBatchVertices.empty() == false && mvBatchIndices.empty() == false)
			DrawImmediate(&mvBatchVertices[0], (unsigned int)(mvBatchVertices.size() / kImmediateStride),
						  &mvBatchIndices[0], (unsigned int)mvBatchIndices.size(), eVertexBufferDrawType_Quad,
						  (aTypeFlags & eVtxBatchFlag_Color0) != 0, (aTypeFlags & eVtxBatchFlag_Texture0) != 0);
		if(abAutoClear) ClearBatch();
	}

	void cLowLevelGraphicsRSX::ClearBatch()
	{
		mvBatchVertices.clear();
		mvBatchIndices.clear();
	}

	//-----------------------------------------------------------------------
};
