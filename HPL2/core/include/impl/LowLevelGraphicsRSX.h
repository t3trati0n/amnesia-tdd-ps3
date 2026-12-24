/*
 * Copyright © 2026 the Amnesia PS3 port contributors.
 *
 * This file is part of the PS3 port of Amnesia: The Dark Descent, which is
 * free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version. See LICENSE for details.
 */

// PS3 RSX low-level graphics for HPL2, written against PSL1GHT's librsx/GCM.
//
// It implements the subset of the GL backend's behaviour that the forward
// renderer (cRendererVitaForward) and the GUI use:
//  - render state is sent to the command buffer when it is set, like GL
//  - draws bind vertex streams by the attribute names of the current program
//    (aPosition, aNormal, aColor, aTexCoord0, aTangent)
//  - with no program bound, immediate-mode draws (GUI, quads, lines) use the
//    backend's own GUI programs, which stand in for GL fixed function
//  - coordinates: the viewport flips Y so NDC +Y is the top row, the way the
//    display scans out. Render-target textures are therefore top-origin
//    (eGraphicCaps_RenderTargetTextureYOriginTop), as on Vulkan and Vita.

#ifndef HPL_LOWLEVELGRAPHICS_RSX_H
#define HPL_LOWLEVELGRAPHICS_RSX_H

#include "graphics/LowLevelGraphics.h"
#include "math/MathTypes.h"
#include "impl/RSXResources.h"

#include <vector>

struct _gcmCtxData;

namespace hpl {

	class cRSXDevice;
	class cGpuShaderRSX;

	// One vertex stream bound to an attribute slot.
	struct cRSXVertexStream
	{
		cRSXVertexStream() : mbUsed(false), mlOffset(0), mlStride(0), mlElems(0), mlType(0) {}
		bool mbUsed;
		unsigned int mlOffset;
		unsigned int mlStride;
		unsigned int mlElems;
		unsigned int mlType;	// GCM_VERTEX_DATA_TYPE_*
	};

	class cLowLevelGraphicsRSX : public iLowLevelGraphics
	{
	public:
		cLowLevelGraphicsRSX();
		~cLowLevelGraphicsRSX();

		bool Init(	int alWidth, int alHeight, int alDisplay, int alBpp, int abFullscreen, int alMultisampling,
					eGpuProgramFormat aGpuProgramFormat, const tString& asWindowCaption,
					const cVector2l &avWindowPos);

		eGpuProgramFormat GetGpuProgramFormat() { return mGpuProgramFormat; }
		int GetCaps(eGraphicCaps aType);

		void ShowCursor(bool abX) { (void)abX; }
		void SetWindowGrab(bool abX) { (void)abX; }
		void SetRelativeMouse(bool abX) { (void)abX; }
		void SetWindowCaption(const tString& asName) { (void)asName; }
		bool GetWindowMouseFocus() { return true; }
		bool GetWindowInputFocus() { return true; }
		bool GetWindowIsVisible() { return true; }

		int GetMultisampling() { return 0; }

		cVector2f GetScreenSizeFloat() { return cVector2f((float)mvScreenSize.x, (float)mvScreenSize.y); }
		const cVector2l& GetScreenSizeInt() { return mvScreenSize; }

		bool SetDisplayMode(const cVideoMode& aVideoMode, bool abFullscreen);
		bool GetFullscreenModeActive() { return true; }
		void SetVsyncActive(bool abX, bool abAdaptive = false);
		void SetMultisamplingActive(bool abX) { (void)abX; }
		void SetGammaCorrection(float afX) { mfGamma = afX; }
		float GetGammaCorrection() { return mfGamma; }

		//////////////////////////////
		// Resources
		iFontData* CreateFontData(const tString &asName);
		iGpuProgram* CreateGpuProgram(const tString& asName);
		iGpuShader* CreateGpuShader(const tString& asName, eGpuShaderType aType);
		iTexture* CreateTexture(const tString &asName,eTextureType aType,  eTextureUsage aUsage);
		iVertexBuffer* CreateVertexBuffer(	eVertexBufferType aType,
											eVertexBufferDrawType aDrawType,
											eVertexBufferUsageType aUsageType,
											int alReserveVtxSize=0,int alReserveIdxSize=0);
		iFrameBuffer* CreateFrameBuffer(const tString& asName);
		iDepthStencilBuffer* CreateDepthStencilBuffer(const cVector2l& avSize, int alDepthBits, int alStencilBits);
		iOcclusionQuery* CreateOcclusionQuery();

		//////////////////////////////
		// Frame
		void ClearFrameBuffer(tClearFrameBufferFlag aFlags);
		void SetClearColor(const cColor& aCol) { mClearColor = aCol; }
		void SetClearDepth(float afDepth) { mfClearDepth = afDepth; }
		void SetClearStencil(int alVal) { mlClearStencil = alVal; }

		void FlushRendering();
		void WaitAndFinishRendering();
		void SwapBuffers();

		void CopyFrameBufferToTexure(	iTexture* apTex, const cVector2l &avPos,
										const cVector2l &avSize, const cVector2l &avTexOffset=0);
		bool CopyPresentedFrameBufferToTexture(iTexture* apTex, const cVector2l &avPos,
										const cVector2l &avSize, const cVector2l &avTexOffset=0);
		cBitmap* CopyFrameBufferToBitmap(const cVector2l &avScreenPos=0, const cVector2l &avScreenSize=-1);

		void SetCurrentFrameBuffer(iFrameBuffer* apFrameBuffer, const cVector2l &avPos = 0, const cVector2l& avSize = -1);
		iFrameBuffer* GetCurrentFrameBuffer() { return mpFrameBuffer; }
		void SetFrameBufferDrawTargets(int *apTargets, int alNumOfTargets) { (void)apTargets; (void)alNumOfTargets; }

		//////////////////////////////
		// Render state
		void SetColorWriteActive(bool abR,bool abG,bool abB,bool abA);
		void SetDepthWriteActive(bool abX);

		void SetCullActive(bool abX);
		void SetCullMode(eCullMode aMode);

		void SetDepthTestActive(bool abX);
		void SetDepthTestFunc(eDepthTestFunc aFunc);

		void SetAlphaTestActive(bool abX);
		void SetAlphaTestFunc(eAlphaTestFunc aFunc,float afRef);

		void SetStencilActive(bool abX);
		void SetStencilWriteMask(unsigned int alMask);
		void SetStencil(eStencilFunc aFunc,int alRef, unsigned int aMask,
						eStencilOp aFailOp,eStencilOp aZFailOp,eStencilOp aZPassOp);
		void SetStencilTwoSide(eStencilFunc aFrontFunc,eStencilFunc aBackFunc,
								int alRef, unsigned int aMask,
								eStencilOp aFrontFailOp,eStencilOp aFrontZFailOp,eStencilOp aFrontZPassOp,
								eStencilOp aBackFailOp,eStencilOp aBackZFailOp,eStencilOp aBackZPassOp);

		void SetScissorActive(bool abX);
		void SetScissorRect(const cVector2l& avPos, const cVector2l& avSize);

		void SetClipPlane(int alIdx, const cPlanef& aPlane);
		cPlanef GetClipPlane(int alIdx);
		void SetClipPlaneActive(int alIdx, bool abX);

		void SetColor(const cColor &aColor) { mCurrentColor = aColor; }

		void SetBlendActive(bool abX);
		void SetBlendFunc(eBlendFunc aSrcFactor, eBlendFunc aDestFactor);
		void SetBlendFuncSeparate(	eBlendFunc aSrcFactorColor, eBlendFunc aDestFactorColor,
									eBlendFunc aSrcFactorAlpha, eBlendFunc aDestFactorAlpha);

		void SetPolygonOffsetActive(bool abX);
		void SetPolygonOffset(float afBias, float afSlopeScaleBias);

		//////////////////////////////
		// Matrices
		void PushMatrix(eMatrix aMtxType);
		void PopMatrix(eMatrix aMtxType);
		void SetIdentityMatrix(eMatrix aMtxType);
		void SetMatrix(eMatrix aMtxType, const cMatrixf& a_mtxA);
		void SetOrthoProjection(const cVector2f& avSize, float afMin, float afMax);
		void SetOrthoProjection(const cVector3f& avMin, const cVector3f& avMax);

		//////////////////////////////
		// Textures
		void SetTexture(unsigned int alUnit,iTexture* apTex);
		void SetActiveTextureUnit(unsigned int alUnit) { (void)alUnit; }
		void SetTextureEnv(eTextureParam aParam, int alVal) { (void)aParam; (void)alVal; }
		void SetTextureConstantColor(const cColor &aColor) { (void)aColor; }

		//////////////////////////////
		// Immediate drawing
		void DrawTriangle(tVertexVec& avVtx);
		void DrawQuad(const cVector3f &avPos,const cVector2f &avSize, const cColor& aColor=cColor(1,1));
		void DrawQuad(const cVector3f &avPos,const cVector2f &avSize,
					  const cVector2f &avMinTexCoord,const cVector2f &avMaxTexCoord,
					  const cColor& aColor=cColor(1,1));
		void DrawQuad(const cVector3f &avPos,const cVector2f &avSize,
					  const cVector2f &avMinTexCoord0,const cVector2f &avMaxTexCoord0,
					  const cVector2f &avMinTexCoord1,const cVector2f &avMaxTexCoord1,
					  const cColor& aColor=cColor(1,1));
		void DrawQuad(const tVertexVec &avVtx);
		void DrawQuad(const tVertexVec &avVtx, const cColor aCol);
		void DrawQuad(const tVertexVec &avVtx,const float afZ);
		void DrawQuad(const tVertexVec &avVtx,const float afZ,const cColor &aCol);
		void DrawQuadMultiTex(const tVertexVec &avVtx,const tVector3fVec &avExtraUvs);

		void DrawLine(const cVector3f& avBegin, const cVector3f& avEnd, cColor aCol);
		void DrawLine(const cVector3f& avBegin, const cColor& aBeginCol, const cVector3f& avEnd, const cColor& aEndCol);
		void DrawBoxMinMax(const cVector3f& avMin, const cVector3f& avMax, cColor aCol);
		void DrawSphere(const cVector3f& avPos, float afRadius, cColor aCol);
		void DrawSphere(const cVector3f& avPos, float afRadius, cColor aColX, cColor aColY, cColor aColZ);
		void DrawLineQuad(const cRect2f& aRect, float afZ, cColor aCol);
		void DrawLineQuad(const cVector3f &avPos,const cVector2f &avSize, cColor aCol);

		void AddVertexToBatch(const cVertex *apVtx);
		void AddVertexToBatch(const cVertex *apVtx, const cVector3f* avTransform);
		void AddVertexToBatch(const cVertex *apVtx, const cMatrixf* aMtx);
		void AddVertexToBatch_Size2D(const cVertex *apVtx, const cVector3f* avTransform,
									const cColor* apCol,const float& mfW, const float& mfH);
		void AddVertexToBatch_Raw(	const cVector3f& avPos, const cColor &aColor,
									const cVector3f& avTex);
		void AddIndexToBatch(int alIndex);
		void AddTexCoordToBatch(unsigned int alUnit,const cVector3f *apCoord);
		void SetBatchTextureUnitActive(unsigned int alUnit,bool abActive) { (void)alUnit; (void)abActive; }
		void FlushTriBatch(tVtxBatchFlag aTypeFlags, bool abAutoClear=true);
		void FlushQuadBatch(tVtxBatchFlag aTypeFlags, bool abAutoClear=true);
		void ClearBatch();

		//////////////////////////////
		// Backend use (vertex buffers)
		void DrawStreams(const cRSXVertexStream* apStreams, unsigned int alIndexOffset,
						 unsigned int alIndexCount, bool abIndices32, eVertexBufferDrawType aDrawType);

	private:
		bool InitDisplay();
		bool InitBackendResources();
		void SetDisplayTarget(int alBuffer);
		void DumpFrameIfDue();
		int mlDebugDrawCount = 0;
		int mvLastScissor[4] = {0, 0, 4096, 4096};
		void LogDrawState(cGpuProgramRSX* apProgram, const float* apFirstVertex, unsigned int alCount);
		int mlDebugFbBindCount = 0;
		void NoteDumpTarget(const void* apData, unsigned int alPitch, int alW, int alH);
		void BindSurface(unsigned int alColorOffset, unsigned int alColorPitch, unsigned int alColorFormat,
						 unsigned int alDepthOffset, unsigned int alDepthPitch, bool abHasDepth,
						 int alWidth, int alHeight);
		void ApplyViewport();
		void ApplyScissor(bool abUseClipPlanes);
		void ApplyDepthState();
		void ApplyStencilState();
		void ApplyBlendState();
		void ApplyColorMask();
		void ApplyAllState();
		bool GetGuiClipRect(cVector2l& avPos, cVector2l& avSize) const;

		cGpuProgramRSX* SelectProgram(bool abImmediate);
		bool PrepareDraw(cGpuProgramRSX* apProgram, bool abImmediate);
		void BindTextures(cGpuProgramRSX* apProgram);
		void BindStreams(cGpuProgramRSX* apProgram, const cRSXVertexStream* apStreams);
		void CopySurfaceToTexture(unsigned int alSrcOffset, unsigned int alSrcPitch, const cVector2l& avSrcSize,
								  iTexture* apTex, const cVector2l &avPos, const cVector2l &avSize,
								  const cVector2l &avTexOffset);

		// Immediate geometry: 13 floats per vertex (pos3, col4, tex3, norm3),
		// the GL backend's batch layout.
		void DrawImmediate(const float* apVertices, unsigned int alVertexCount,
						   const unsigned int* apIndices, unsigned int alIndexCount,
						   eVertexBufferDrawType aDrawType, bool abColor = true, bool abTexCoord = true);

		cMatrixf GetModelViewProjection() const;

		eGpuProgramFormat mGpuProgramFormat;
		cVector2l mvScreenSize;
		float mfGamma;
		bool mbVsync;

		cColor mClearColor;
		float mfClearDepth;
		int mlClearStencil;
		cColor mCurrentColor;

		// Current target
		iFrameBuffer* mpFrameBuffer;
		cVector2l mvTargetSize;
		cVector2l mvViewportPos;
		cVector2l mvViewportSize;
		bool mbTargetHasDepth;
		unsigned int mlTargetColorOffset;
		unsigned int mlTargetColorPitch;
		void* mpTargetColorData;

		// Render state
		bool mvColorWrite[4];
		bool mbDepthWrite;
		bool mbDepthTest;
		eDepthTestFunc mDepthFunc;
		bool mbCullActive;
		eCullMode mCullMode;
		bool mbAlphaTest;
		eAlphaTestFunc mAlphaFunc;
		float mfAlphaRef;
		bool mbStencilActive;
		bool mbStencilTwoSide;
		unsigned int mlStencilWriteMask;
		eStencilFunc mvStencilFunc[2];
		int mlStencilRef;
		unsigned int mlStencilMask;
		eStencilOp mvStencilFail[2];
		eStencilOp mvStencilZFail[2];
		eStencilOp mvStencilZPass[2];
		bool mbScissorActive;
		cVector2l mvScissorPos;
		cVector2l mvScissorSize;
		bool mbBlendActive;
		eBlendFunc mBlendSrcColor, mBlendDstColor, mBlendSrcAlpha, mBlendDstAlpha;
		bool mbPolygonOffset;
		float mfPolygonOffsetBias;
		float mfPolygonOffsetSlope;
		cPlanef mvClipPlanes[kMaxClipPlanes];
		bool mvClipPlaneActive[kMaxClipPlanes];
		bool mbGuiScissorApplied;

		iTexture* mvTextures[kMaxTextureUnits];

		std::vector<cMatrixf> mvMatrixStack[eMatrix_LastEnum];

		// Immediate batch
		std::vector<float> mvBatchVertices;
		std::vector<unsigned int> mvBatchIndices;

		// Backend programs standing in for fixed function
		enum eGuiProgram { eGuiProgram_Color, eGuiProgram_Tex, eGuiProgram_Rect, eGuiProgram_Cube, eGuiProgram_TexOpaque, eGuiProgram_LastEnum };
		cGpuProgramRSX* mvGuiPrograms[eGuiProgram_LastEnum];
		unsigned int mlWatchDepthOffset = 0, mlWatchDepthPitch = 0;
		void WatchDraw(cGpuProgramRSX* apProgram, const char* apKind, unsigned int alCount, unsigned int alPrim);
		std::vector<cGpuShaderRSX*> mvGuiShaders;
		uint32_t mlLastAppliedProgramId;

		// Matrices of the last draw and what was derived from them.
		cMatrixf mtxLastModelView, mtxLastProjection, mtxLastMvp, mtxLastNormal;
		uint32_t mlMatrixSerial = 0;
		// What each texture unit was last set to, so repeats can be skipped.
		void ForgetTextureUnits();
		struct cTextureUnitState
		{
			bool mbValid;
			uint32_t mvData[16];
		};
		cTextureUnitState mvTextureUnits[kMaxTextureUnits] = {};
		uint32_t mlBoundAttribMask;

		// Default values for attributes a program reads but a draw lacks.
		void* mpDefaultAttribs;
		unsigned int mlDefaultAttribsOffset;
		cTextureRSX* mpWhiteTexture;
		cTextureRSX* mpWhiteCubeTexture;

		// GCM state
		_gcmCtxData* mpGcmContext;
		cRSXDevice* mpDevice;
		void* mpHostMemory;
		unsigned int* mpColorBuffer[2];
		unsigned int mvColorOffset[2];
		unsigned int* mpDepthBuffer;
		unsigned int mlDepthOffset;
		unsigned int mlColorPitch;
		unsigned int mlDepthPitch;
		int mlCurrentBuffer;
		bool mbFirstFlip;
		bool mbHasPresented;
	};

};
#endif // HPL_LOWLEVELGRAPHICS_RSX_H
