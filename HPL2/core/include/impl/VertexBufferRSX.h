/*
 * Copyright © 2009-2020 Frictional Games
 * 
 * This file is part of Amnesia: The Dark Descent.
 * 
 * Amnesia: The Dark Descent is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version. 

 * Amnesia: The Dark Descent is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with Amnesia: The Dark Descent.  If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef HPL_VERTEXBUFFER_RSX_H
#define HPL_VERTEXBUFFER_RSX_H

#include "graphics/VertexBuffer.h"

#include <stdint.h>

namespace hpl {

	struct cRSXVertexStream;

	class cVtxBufferRSXElementArray
	{
	public:
		cVtxBufferRSXElementArray(eVertexBufferElementFormat aFormat);
		~cVtxBufferRSXElementArray();

		void Reserve(size_t alSize);
		void Resize(size_t alSize);
		void PushBack(const void *apData);
		size_t Size();

		void* GetArrayPtr();

		// The main memory copy can go once the data is in video memory.
		void FreeMainCopy();
		void RestoreMainCopy(const void* apData);

		eVertexBufferElement mType;
		tVertexElementFlag mFlag;

		eVertexBufferElementFormat mFormat;

		int mlElementNum;

		// RSX offset of the uploaded copy.
		unsigned int mlGpuOffset;

		int mlProgramVarIndex;
		
		tByteVec* mpByteArray;
		tIntVec* mpIntArray;
		tFloatVec* mpFloatArray;
		size_t mlFreedSize;				// values, while there is no main memory copy
	};


	//---------------------------------------------------------
	
	class cVertexBufferRSX : public iVertexBuffer
	{
	friend void PS3UploadPendingGeometry();
	friend void PS3MoveToVideoMemory(iVertexBuffer* apBuffer);
	friend bool PS3OnlyInVideoMemory(iVertexBuffer* apBuffer);
	public:
		cVertexBufferRSX(	iLowLevelGraphics* apLowLevelGraphics,
							eVertexBufferType aType,
							eVertexBufferDrawType aDrawType,eVertexBufferUsageType aUsageType,
							int alReserveVtxSize,int alReserveIdxSize);
		~cVertexBufferRSX();

		void CreateElementArray(	eVertexBufferElement aType, eVertexBufferElementFormat aFormat,
									int alElementNum, int alProgramVarIndex=0);

		void AddVertexVec3f(eVertexBufferElement aElement,const cVector3f& avVtx);
		void AddVertexVec4f(eVertexBufferElement aElement,const cVector3f& avVtx, float afW);
		void AddVertexColor(eVertexBufferElement aElement,const cColor& aColor);
		void AddIndex(unsigned int alIndex);

		bool Compile(tVertexCompileFlag aFlags);
		
		void CreateShadowDouble(bool abUpdateData);

		void Transform(const cMatrixf &mtxTransform);

		iVertexBuffer* CreateCopy(	eVertexBufferType aType, eVertexBufferUsageType aUsageType,
									tVertexElementFlag alVtxToCopy);

		cBoundingVolume CreateBoundingVolume();
		
		int GetVertexNum();
		int GetIndexNum();

		int GetElementNum(eVertexBufferElement aElement);
		eVertexBufferElementFormat GetElementFormat(eVertexBufferElement aElement);
		int GetElementProgramVarIndex(eVertexBufferElement aElement);

		float* GetFloatArray(eVertexBufferElement aElement);
		int* GetIntArray(eVertexBufferElement aElement);
		unsigned char* GetByteArray(eVertexBufferElement aElement);

		unsigned int* GetIndices();

		void KeepMainMemoryCopy() { NeedMainCopy(); mbKeepMainCopy = true; }

		void ResizeArray(eVertexBufferElement aElement, int alSize);
		void ResizeIndices(int alSize);
		
		void UpdateData(tVertexElementFlag aTypes, bool abIndices);
		void Draw(eVertexBufferDrawType aDrawType = eVertexBufferDrawType_LastEnum);
		void DrawIndices(unsigned int *apIndices, int alCount,
						eVertexBufferDrawType aDrawType = eVertexBufferDrawType_LastEnum);
		void Bind();
		void UnBind();

	protected:
		void CompileSpecific();
		bool UploadToGpu();
		unsigned int GetGpuSize();
		void FreeMainCopy();
		inline void NeedMainCopy() { if(mbMainCopyFreed) RestoreMainCopy(); }
		void RestoreMainCopy();
		bool PrepareStreams(cRSXVertexStream* apStreams);

		inline cVtxBufferRSXElementArray* GetElementArray(eVertexBufferElement aElement)
		{
			int lIdx = mvElementArrayIndex[aElement];
			if(lIdx <0) return NULL;
			return mvElementArrays[ lIdx ]; 
		}
		
		// -1 marks a missing element. Keep the sentinel valid on targets where
		// plain char is unsigned (notably ARM).
		signed char mvElementArrayIndex[eVertexBufferElement_LastEnum];
		std::vector<cVtxBufferRSXElementArray*> mvElementArrays;
		
		tUIntVec mvIndexArray;

		bool mbHasShadowDouble;

		void* mpGpuData;				// static buffers: their video memory
		unsigned int mlGpuIndexOffset;
		uint32_t mlGpuFrame;			// frame of the last upload
		bool mbGpuDirty;
		bool mbGpuTransient;

		bool mbMainCopyFreed;
		bool mbKeepMainCopy;
		size_t mlFreedIndexNum;
	};

};
#endif // HPL_VERTEXBUFFER_RSX_H
