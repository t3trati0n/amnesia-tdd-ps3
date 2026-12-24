/*
 * Copyright © 2026 the Amnesia PS3 port contributors.
 *
 * This file is part of the PS3 port of Amnesia: The Dark Descent, which is
 * free software: you can redistribute it and/or modify it under the terms of
 * the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version. See LICENSE for details.
 */

// RSX resources for the PS3 backend: textures, render targets, offline
// compiled Cg programs and occlusion queries.
//
// Programs: there is no shader compiler on the console. Shaders are looked up
// in the build-time catalog (RSXShaderCatalog.h), either by the FNV-1a hash of
// the Cg source the forward renderer hands to CreateFromString, or by name for
// the backend's own GUI programs.
//
// Matrix uniforms are uploaded with register i holding column i of the HPL
// (row-major) matrix, matching GL's column-major glUniformMatrix layout that
// the forward shaders were written against.

#ifndef HPL_RSX_RESOURCES_H
#define HPL_RSX_RESOURCES_H

#include "graphics/Texture.h"
#include "graphics/FrameBuffer.h"
#include "graphics/GPUProgram.h"
#include "graphics/GPUShader.h"
#include "graphics/OcclusionQuery.h"

#include <stdint.h>
#include <vector>
#include <map>

struct rsx_vp;
struct rsx_fp;
struct rsx_const;
struct _gcmTexture;
struct _gcmCtxData;

namespace hpl {

	struct cRSXShaderCatalogEntry;

	// Vertex attribute slots shared by the forward and GUI programs.
	enum eRSXAttrib
	{
		eRSXAttrib_Position,
		eRSXAttrib_Normal,
		eRSXAttrib_Color,
		eRSXAttrib_TexCoord0,
		eRSXAttrib_Tangent,
		eRSXAttrib_LastEnum
	};

	//------------------------------------------------------------------

	class cTextureRSX : public iTexture
	{
	public:
		cTextureRSX(const tString& asName, const tWString& asFullPath, eTextureType aType,
					eTextureUsage aUsage, iLowLevelGraphics* apLowLevelGraphics);
		~cTextureRSX();

		bool CreateFromBitmap(cBitmap* pBmp);
		bool CreateAnimFromBitmapVec(std::vector<cBitmap*> *avBitmaps);
		bool CreateCubeFromBitmapVec(std::vector<cBitmap*> *avBitmaps);
		bool CreateFromRawData(const cVector3l &avSize,ePixelFormat aPixelFormat, unsigned char *apData);

		void SetRawData(int alLevel, const cVector3l& avOffset, const cVector3l& avSize,
						ePixelFormat aPixelFormat, void *apData);

		void Update(float afTimeStep);

		void SetFilter(eTextureFilter aFilter) { mFilter = aFilter; }
		void SetAnisotropyDegree(float afX) { mfAnisotropyDegree = afX; }
		void SetWrapS(eTextureWrap aMode) { mWrapS = aMode; }
		void SetWrapT(eTextureWrap aMode) { mWrapT = aMode; }
		void SetWrapR(eTextureWrap aMode) { mWrapR = aMode; }
		void SetWrapSTR(eTextureWrap aMode) { mWrapS = mWrapT = mWrapR = aMode; }
		void SetCompareMode(eTextureCompareMode aMode) { mCompareMode = aMode; }
		void SetCompareFunc(eTextureCompareFunc aFunc) { mCompareFunc = aFunc; }
		void AutoGenerateMipmaps() {}

		bool HasAnimation() { return mvFrames.size() > 1; }
		void NextFrame();
		void PrevFrame();
		float GetT() { return mfTimeCount - (float)(int)mfTimeCount; }
		float GetTimeCount() { return mfTimeCount; }
		void SetTimeCount(float afX) { mfTimeCount = afX; }
		int GetCurrentLowlevelHandle() { return mlCurrentFrame; }

		////////////////////////////
		// Backend use
		bool IsReady() const { return !mvFrames.empty() && mvFrames[0] != NULL; }
		int GetMipLevels() const { return mlMipLevels; }
		// Copies of an X8R8G8B8 display read alpha as 1, like a GL RGB
		// framebuffer copied with glCopyTexSubImage.
		void SetForceOpaqueAlpha(bool abX) { mbForceOpaqueAlpha = abX; }
		bool GetForceOpaqueAlpha() const { return mbForceOpaqueAlpha; }
		float GetAnisotropy() const { return mfAnisotropyDegree; }
		// Fills the GCM descriptor for the current animation frame.
		// abIgnoreForceOpaque: leave alpha unremapped (GUI programs do it in the shader).
		bool GetGcmTexture(_gcmTexture* apTex, bool abIgnoreForceOpaque = false) const;
		// Render-target view of mip 0, face 0.
		bool CanBeRenderTarget() const;
		unsigned int GetSurfaceOffset() const;
		unsigned int GetSurfacePitch() const { return mlPitch; }
		// Gives up the most detailed level to save video memory.
		bool CanDropTopLevel() const { return mbSwizzled && mlMipLevels > 1 && mlFaces == 1 && mvFrames.size() == 1 &&
			mbSharedMemory == false && mbDepth == false && mvSize.z == 1 && (mvSize.x >= 1024 || mvSize.y >= 1024); }
		bool DropTopLevel();
		// Uses the start of a larger render target's memory.
		bool ShareMemory(cTextureRSX* apOwner, int alWidth, int alHeight);
		// Reads a depth buffer: lookups compare with it, or give its bytes (the
		// highest in alpha, then red and green).
		bool ShareDepth(class cDepthStencilBufferRSX* apDepth, bool abCompare);
		bool IsDepth() const { return mbDepth; }
		void* GetSurfaceData() const { return IsReady() ? mvFrames[0] : NULL; }

	private:
		// Allocate for a bitmap, with fewer mip levels if memory is short.
		bool AllocateForBitmap(cVector3l avSize, cBitmap* apBmp, int alSkipped, int alFrames);
		bool Allocate(const cVector3l& avSize, ePixelFormat aFormat, int alMipLevels, int alFrames);
		void FreeFrames();
		bool UploadBitmap(cBitmap* apBmp, int alFrame, int alFace);
		bool UploadLevel(int alFrame, int alFace, int alLevel, const unsigned char* apData,
						 ePixelFormat aSrcFormat, int alSrcW, int alSrcH, int alSrcD);
		unsigned int GetLevelOffset(int alFace, int alLevel) const;
		int GetLevelDim(int alBase, int alLevel) const { int d = alBase >> alLevel; return d < 1 ? 1 : d; }

		std::vector<void*> mvFrames;
		unsigned int mlFrameSize;
		unsigned char mlGcmFormat;
		bool mbBlockCompressed;
		bool mbSwizzled;
		unsigned int mlBlockBytes;	// bytes per 4x4 block, or per texel
		unsigned int mlPitch;		// linear layouts: bytes per (block) row of every level
		int mlMipLevels;
		int mlFaces;
		unsigned int mlFaceStride;

		bool mbForceOpaqueAlpha;
		bool mbAllocForUpload;
		bool mbSharedMemory;
		bool mbDepth = false;

		int mlCurrentFrame;
		float mfTimeCount;
		float mfTimeDir;
	};

	//------------------------------------------------------------------

	class cDepthStencilBufferRSX : public iDepthStencilBuffer
	{
	public:
		cDepthStencilBufferRSX(const cVector2l& avSize, int alDepthBits, int alStencilBits);
		~cDepthStencilBufferRSX();

		bool IsReady() const { return mpData != NULL; }
		unsigned int GetOffset() const { return mlOffset; }
		unsigned int GetPitch() const { return mlPitch; }
		void* GetData() const { return mpData; }

	private:
		void* mpData;
		unsigned int mlOffset;
		unsigned int mlPitch;
		bool mbShared;
	};

	//------------------------------------------------------------------

	class cFrameBufferRSX : public iFrameBuffer
	{
	public:
		cFrameBufferRSX(const tString& asName, iLowLevelGraphics* apLowLevelGraphics)
			: iFrameBuffer(asName, apLowLevelGraphics), mbValid(false) {}

		void SetTexture2D(int alColorIdx, iTexture *apTexture, int alMipmapLevel=0);
		void SetTexture3D(int alColorIdx, iTexture *apTexture, int alZ, int alMipmapLevel=0);
		void SetTextureCubeMap(int alColorIdx, iTexture *apTexture, int alFace, int alMipmapLevel=0);

		void SetDepthTexture2D(iTexture *apTexture, int alMipmapLevel=0);
		void SetDepthTextureCubeMap(iTexture *apTexture, int alFace, int alMipmapLevel=0);

		void SetDepthStencilBuffer(iDepthStencilBuffer* apBuffer);

		bool CompileAndValidate();
		void PostBindUpdate() {}

		bool IsValid() const { return mbValid; }
		cTextureRSX* GetColorTexture(int alIdx) const;
		cDepthStencilBufferRSX* GetDepthStencil() const;

	private:
		bool mbValid;
	};

	//------------------------------------------------------------------

	class cGpuShaderRSX : public iGpuShader
	{
	public:
		cGpuShaderRSX(const tString& asName, eGpuShaderType aType, eGpuProgramFormat aFormat)
			: iGpuShader(asName, _W(""), aType, aFormat), mpEntry(NULL) {}

		bool Reload() { return false; }
		void Unload() {}
		void Destroy() {}

		bool SamplerNeedsTextureUnitSetup() { return false; }

		bool CreateFromFile(const tWString& asFile, const tString& asEntry="main", bool abPrintInfoIfFail=true);
		bool CreateFromString(const char *apStringData, const tString& asEntry="main", bool abPrintInfoIfFail=true);

		// Backend use: binds a catalog program by name.
		bool CreateFromCatalogName(const char* apName);
		const unsigned char* GetImage() const;
		const char* GetCatalogName() const;
		bool IsValid() const { return mpEntry != NULL; }

	private:
		const cRSXShaderCatalogEntry* mpEntry;
	};

	//------------------------------------------------------------------

	class cGpuProgramRSX : public iGpuProgram
	{
	public:
		cGpuProgramRSX(const tString& asName, eGpuProgramFormat aFormat);
		~cGpuProgramRSX();

		bool Link();
		void Bind();
		void UnBind();

		bool CanAccessAPIMatrix() { return false; }

		bool SetSamplerToUnit(const tString& asSamplerName, int alUnit);

		int GetVariableId(const tString& asName);
		bool GetVariableAsId(const tString& asName, int alId);

		bool SetInt(int alVarId, int alX);
		bool SetFloat(int alVarId, float afX);
		bool SetVec2f(int alVarId, float afX,float afY);
		bool SetVec3f(int alVarId, float afX,float afY,float afZ);
		bool SetVec4f(int alVarId, float afX,float afY,float afZ, float afW);
		bool SetMatrixf(int alVarId, const cMatrixf& mMtx);
		bool SetMatrixf(int alVarId, eGpuShaderMatrix mType, eGpuShaderMatrixOp mOp);

		////////////////////////////
		// Backend use
		static cGpuProgramRSX* GetCurrent() { return mpCurrent; }

		bool IsLinked() const { return mbLinked; }
		const char* GetFragmentName() const;
		int GetFragmentInstructions() const;
		bool IsGuiProgram() const { return mbGuiProgram; }
		void SetIsGuiProgram(bool abX) { mbGuiProgram = abX; }
		// Unique per successful Link, so a new program at a recycled address
		// is still seen as a switch.
		uint32_t GetLinkId() const { return mlLinkId; }

		// Vertex attribute register for each eRSXAttrib, or -1 when the
		// program has no such input.
		int GetAttribIndex(int alSlot) const { return mvAttribIndex[alSlot]; }

		// Texture units sampled by the fragment program.
		unsigned int GetSamplerCount() const { return (unsigned int)mvSamplers.size(); }
		int GetSamplerUnit(unsigned int alIdx) const { return mvSamplers[alIdx].mlUnit; }
		int GetSamplerSourceUnit(unsigned int alIdx) const { return mvSamplers[alIdx].mlSourceUnit; }
		bool GetSamplerIsCube(unsigned int alIdx) const { return mvSamplers[alIdx].mbCube; }

		// Built-in GL matrices, set from the matrix stacks before each draw.
		bool UsesBuiltInMatrices() const { return mlMvpUniform >= 0 || mlModelViewUniform >= 0 || mlNormalMatrixUniform >= 0; }
		// alSerial names this set of matrices; a program that already has it
		// skips the work.
		void SetBuiltInMatrices(const cMatrixf& aModelViewProjection, const cMatrixf& aModelView,
								const cMatrixf& aNormal, uint32_t alSerial);
		// The backend GUI program's combined matrix.
		bool SetUniformMatrixByName(const char* apName, const cMatrixf& aMtx);
		// Debug aid: a float uniform the PS3 shader generator may add (uPs3Debug).
		void SetDebugMode(float afMode);
		int mlDebugUniform = -2;
		uint32_t mlMatrixSerial = 0;

		// Emits the vertex program and constants (on a switch, or when they
		// changed) and a current copy of the patched fragment program.
		bool Apply(_gcmCtxData* apContext, bool abProgramChanged);

	private:
		bool mbGuiProgram = false;
		struct cUniform
		{
			tString msName;
			bool mbFragment;
			unsigned int mlType;
			unsigned int mlFloats;	// float values stored
			rsx_const* mpConst;		// first table entry
			float mvValues[16];
			bool mbDirty;
			int mlTwin;				// same name in the other stage, or -1
		};
		struct cSampler
		{
			tString msName;
			int mlUnit;			// RSX unit the compiled program samples
			int mlSourceUnit;	// engine unit the texture is bound to
			bool mbCube;
		};

		int FindUniform(const tString& asName) const;
		int UniformForVar(int alVarId) const;
		bool WriteUniform(int alUniform, const float* apValues, unsigned int alCount);
		bool WriteMatrix(int alUniform, const cMatrixf& aMtx);
		void PatchFragmentConstant(const cUniform& aUniform);
		void ResetLink();

		static cGpuProgramRSX* mpCurrent;

		bool mbLinked;
		uint32_t mlLinkId;
		rsx_vp* mpVP;
		rsx_fp* mpFP;
		void* mpVPUcode;

		std::vector<cUniform> mvUniforms;
		std::vector<int> mvVarIdToUniform;
		std::vector<tString> mvVarIdNames;
		std::vector<cSampler> mvSamplers;
		std::map<tString, int> mmapSamplerRequests;
		int mvAttribIndex[eRSXAttrib_LastEnum];

		int mlMvpUniform;
		int mlModelViewUniform;
		int mlNormalMatrixUniform;

		std::vector<uint32_t> mvFPUcode;	// CPU copy, constants patched in place
		bool mbFPDirty;
		uint32_t mlFPFrame;
		unsigned int mlFPOffset;
		bool mbVPConstsDirty;
	};

	//------------------------------------------------------------------

	class cOcclusionQueryRSX : public iOcclusionQuery
	{
	public:
		void Begin() {}
		void End() {}
		bool FetchResults() { return true; }
		// Report everything as visible until RSX report queries exist.
		unsigned int GetSampleCount() { return 1000; }
	};

	//------------------------------------------------------------------

};
#endif // HPL_RSX_RESOURCES_H
