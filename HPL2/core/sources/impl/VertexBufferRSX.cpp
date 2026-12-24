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

// PS3 RSX vertex buffer. The CPU-side element storage is the API-neutral part
// of iVertexBufferOpenGL. Each element array is uploaded as its own vertex
// stream (static buffers to video memory, dynamic ones to the per-frame ring)
// and bound at draw time by the attribute names of the current program.

#include "impl/VertexBufferRSX.h"
#include "impl/LowLevelGraphicsRSX.h"
#include "impl/RSXDevice.h"

#include "system/LowLevelSystem.h"
#include "graphics/LowLevelGraphics.h"
#include "math/Math.h"

#include <cstring>
#include <set>
#include <malloc.h>
#include <ppu-lv2.h>
#include <rsx/rsx.h>

namespace hpl {

	//-----------------------------------------------------------------------


	//////////////////////////////////////////////////////////////////////////
	// ELEMENT
	//////////////////////////////////////////////////////////////////////////

	//-----------------------------------------------------------------------

	cVtxBufferRSXElementArray::cVtxBufferRSXElementArray(eVertexBufferElementFormat aFormat)
	{
		mlGpuOffset =0;
		mlFreedSize =0;

		mpByteArray = NULL;
		mpIntArray = NULL;
		mpFloatArray = NULL;

		switch(aFormat)
		{
		case eVertexBufferElementFormat_Float:	mpFloatArray = hplNew(tFloatVec, ()); break;
		case eVertexBufferElementFormat_Int:	mpIntArray = hplNew(tIntVec, ());	break;
		case eVertexBufferElementFormat_Byte:	mpByteArray = hplNew(tByteVec, ());	break;
		}
	}
	
	cVtxBufferRSXElementArray::~cVtxBufferRSXElementArray()
	{
		if(mpByteArray)	hplDelete(mpByteArray);
		if(mpIntArray)	hplDelete(mpIntArray);
		if(mpFloatArray)hplDelete(mpFloatArray);
	}

	//-----------------------------------------------------------------------

	void cVtxBufferRSXElementArray::Reserve(size_t alSize)
	{
		switch(mFormat)
		{
		case eVertexBufferElementFormat_Float:	mpFloatArray->reserve(alSize); break;
		case eVertexBufferElementFormat_Int:	mpIntArray->reserve(alSize); break;
		case eVertexBufferElementFormat_Byte:	mpByteArray->reserve(alSize); break;
		}
	}
	void cVtxBufferRSXElementArray::Resize(size_t alSize)
	{
		switch(mFormat)
		{
		case eVertexBufferElementFormat_Float:	mpFloatArray->resize(alSize); break;
		case eVertexBufferElementFormat_Int:	mpIntArray->resize(alSize); break;
		case eVertexBufferElementFormat_Byte:	mpByteArray->resize(alSize); break;
		}
	}
	void cVtxBufferRSXElementArray::PushBack(const void *apData)
	{
		switch(mFormat)
		{
		case eVertexBufferElementFormat_Float:	mpFloatArray->push_back( *((const float*)apData) ); break;
		case eVertexBufferElementFormat_Int:	mpIntArray->push_back( *((const int*)apData) ); break;
		case eVertexBufferElementFormat_Byte:	mpByteArray->push_back( *((const unsigned char*)apData) ); break;
		}
	}

	void* cVtxBufferRSXElementArray::GetArrayPtr()
	{
		switch(mFormat)
		{
		case eVertexBufferElementFormat_Float:	return &(*mpFloatArray)[0];
		case eVertexBufferElementFormat_Int:	return &(*mpIntArray)[0];
		case eVertexBufferElementFormat_Byte:	return &(*mpByteArray)[0];
		}
		return NULL;
	}

	void cVtxBufferRSXElementArray::FreeMainCopy()
	{
		mlFreedSize = Size();
		if(mpByteArray)		tByteVec().swap(*mpByteArray);
		if(mpFloatArray)	tFloatVec().swap(*mpFloatArray);
	}

	void cVtxBufferRSXElementArray::RestoreMainCopy(const void* apData)
	{
		const size_t lSize = mlFreedSize;
		mlFreedSize = 0;
		if(lSize == 0) return;
		Resize(lSize);
		memcpy(GetArrayPtr(), apData, lSize * (mFormat == eVertexBufferElementFormat_Byte ? 1 : 4));
	}

	size_t cVtxBufferRSXElementArray::Size()
	{
		if(mlFreedSize) return mlFreedSize;
		switch(mFormat)
		{
		case eVertexBufferElementFormat_Float:	return mpFloatArray->size();
		case eVertexBufferElementFormat_Int:	return mpIntArray->size();
		case eVertexBufferElementFormat_Byte:	return mpByteArray->size();
		}
		return 0;
	}
	
	//-----------------------------------------------------------------------

	//////////////////////////////////////////////////////////////////////////
	// CONSTRUCTORS
	//////////////////////////////////////////////////////////////////////////

	//-----------------------------------------------------------------------

	cVertexBufferRSX::cVertexBufferRSX(	iLowLevelGraphics* apLowLevelGraphics,
												eVertexBufferType aType,
												eVertexBufferDrawType aDrawType,eVertexBufferUsageType aUsageType,
												int alReserveVtxSize,int alReserveIdxSize) :
	iVertexBuffer(apLowLevelGraphics, aType, aDrawType,aUsageType, alReserveVtxSize, alReserveIdxSize)
	{
		if(alReserveIdxSize>0)
			mvIndexArray.reserve(alReserveIdxSize);

		mbHasShadowDouble = false;

		mpGpuData = NULL;
		mlGpuIndexOffset = 0;
		mlGpuFrame = 0;
		mbGpuDirty = true;
		mbGpuTransient = false;
		mbMainCopyFreed = false;
		mbKeepMainCopy = false;
		mlFreedIndexNum = 0;

		mpLowLevelGraphics = apLowLevelGraphics;

		for(int i=0; i< eVertexBufferElement_LastEnum; ++i)	mvElementArrayIndex[i] =-1;
	}

	//----------------------------------------------------------------------

	static unsigned int glRestoredMeshes = 0;
	static unsigned int glRestoredBytes = 0;

	// Static buffers that are not in video memory yet.
	static std::set<cVertexBufferRSX*> gsetPendingStatic;

	void PS3UploadPendingGeometry()
	{
		cRSXDevice* pDevice = cRSXDevice::Get();
		if(pDevice == NULL) return;
		const unsigned long long lStart = PS3ProfNow();
		const size_t lBefore = pDevice->GetLocalBytesInUse() + pDevice->GetHostBytesInUse();
		int lCount = 0;
		// Room for the geometry, and for what the map makes later: moving
		// meshes, loading pictures, screen targets of other sizes.
		unsigned int lWanted = 12 * 1024 * 1024;
		for(std::set<cVertexBufferRSX*>::iterator it = gsetPendingStatic.begin(); it != gsetPendingStatic.end(); ++it)
			lWanted += (*it)->GetGpuSize() + 128;
		PS3MakeRoomInVideoMemory(lWanted);
		while(gsetPendingStatic.empty() == false)
		{
			cVertexBufferRSX* pBuffer = *gsetPendingStatic.begin();
			gsetPendingStatic.erase(gsetPendingStatic.begin());
			if(pBuffer->UploadToGpu())
			{
				++lCount;
				pBuffer->FreeMainCopy();
			}
		}
		Log("[ps3] uploaded %d meshes (%d KiB) in %u ms, %u left; video memory in use %u KiB, main memory block %u KiB\n", lCount,
			((int)(pDevice->GetLocalBytesInUse() + pDevice->GetHostBytesInUse()) - (int)lBefore) / 1024, (unsigned int)((PS3ProfNow() - lStart) / 1000),
			(unsigned int)gsetPendingStatic.size(), (unsigned int)(pDevice->GetLocalBytesInUse() / 1024),
			(unsigned int)(pDevice->GetHostBytesInUse() / 1024));
		if(glRestoredMeshes) Log("[ps3] read %u meshes (%u KiB) back from video memory since the last map\n", glRestoredMeshes, glRestoredBytes / 1024);
		glRestoredMeshes = glRestoredBytes = 0;
		PS3LogMainMemory("map ready");
		PS3LogTextureMemory();
	}

	unsigned int PS3BigBlockBytes();	// ps3/runtime/ps3_throw.cpp
	unsigned int PS3BigChunkBytes();

	bool PS3MainMemoryLow()
	{
		struct { uint32_t mlTotal, mlFree; } memory = { 0, 0 };
		{
			lv2syscall1(352, (u64)(size_t)&memory); // sys_memory_get_user_memory_size
		}
		if(memory.mlFree >= 64 * 1024 * 1024) return false;	// mallinfo takes longer
		const struct mallinfo heap = mallinfo();
		// Not all of the heap's free pieces can be used again.
		return memory.mlFree + PS3BigChunkBytes() - PS3BigBlockBytes() + (unsigned int)heap.fordblks / 2 < 64 * 1024 * 1024;
	}

	bool PS3OnlyInVideoMemory(iVertexBuffer* apBuffer)
	{
		return static_cast<cVertexBufferRSX*>(apBuffer)->mbMainCopyFreed;
	}

	void PS3MoveToVideoMemory(iVertexBuffer* apBuffer)
	{
		cVertexBufferRSX* pBuffer = static_cast<cVertexBufferRSX*>(apBuffer);
		cRSXDevice* pDevice = cRSXDevice::Get();
		if(pDevice == NULL || pBuffer->mbMainCopyFreed || pBuffer->mUsageType != eVertexBufferUsageType_Static) return;
		if(pBuffer->mbGpuDirty)
		{
			const unsigned int lWanted = pBuffer->GetGpuSize() + 12 * 1024 * 1024;
			if(pDevice->HasLocalRoom(lWanted) == false) PS3MakeRoomInVideoMemory(lWanted);
			if(pBuffer->UploadToGpu() == false) return;
		}
		pBuffer->FreeMainCopy();
	}

	void PS3LogMainMemory(const char* asWhen)
	{
		const struct mallinfo heap = mallinfo();
		struct { uint32_t mlTotal, mlFree; } memory = { 0, 0 };
		{
			lv2syscall1(352, (u64)(size_t)&memory); // sys_memory_get_user_memory_size
		}
		Log("[ps3] main memory, %s: heap uses %u KiB of %u KiB, big blocks %u of %u KiB, system has %u KiB free\n", asWhen,
			(unsigned int)heap.uordblks / 1024, (unsigned int)heap.arena / 1024, PS3BigBlockBytes() / 1024, PS3BigChunkBytes() / 1024, memory.mlFree / 1024);
	}

	cVertexBufferRSX::~cVertexBufferRSX()
	{
		gsetPendingStatic.erase(this);
		if(mpGpuData && cRSXDevice::Get()) cRSXDevice::Get()->FreeLocal(mpGpuData);
		STLDeleteAll(mvElementArrays);	
	}

	//-----------------------------------------------------------------------

	//////////////////////////////////////////////////////////////////////////
	// PUBLIC METHODS
	//////////////////////////////////////////////////////////////////////////

	void cVertexBufferRSX::CreateElementArray(	eVertexBufferElement aType, eVertexBufferElementFormat aFormat,
													int alElementNum, int alProgramVarIndex)
	{
		NeedMainCopy();
		tVertexElementFlag elementFlag = GetVertexElementFlagFromEnum(aType);
		if(elementFlag & mVertexFlags){
			Error("Vertex element of type %d already present in buffer %d!\n",aType,this);
			return;
		}
		mVertexFlags |= elementFlag;

		cVtxBufferRSXElementArray *pElement = hplNew(cVtxBufferRSXElementArray, (aFormat) );
		pElement->mType = aType;
		pElement->mFlag = elementFlag;
		pElement->mFormat = aFormat;
		pElement->mlElementNum = alElementNum;
		pElement->mlProgramVarIndex = alProgramVarIndex;
		 
		if(mlReservedVtxSize > 0) pElement->Reserve(alElementNum * mlReservedVtxSize);

		mvElementArrayIndex[aType] = (char)mvElementArrays.size();

		mvElementArrays.push_back(pElement);
	}
	//-----------------------------------------------------------------------

	void cVertexBufferRSX::AddVertexVec3f(eVertexBufferElement aType,const cVector3f& avVtx)
	{
		NeedMainCopy();
		cVtxBufferRSXElementArray *pElement = GetElementArray(aType);

		pElement->PushBack(&avVtx.x);
		pElement->PushBack(&avVtx.y);
		
		if(pElement->mlElementNum > 2)
			pElement->PushBack(&avVtx.z);
		if(pElement->mlElementNum > 3)
		{
			float lX = 1;
			pElement->PushBack(&lX);
		}
	}

	//-----------------------------------------------------------------------

	void cVertexBufferRSX::AddVertexVec4f(eVertexBufferElement aType,const cVector3f& avVtx, float afW)
	{
		NeedMainCopy();
		cVtxBufferRSXElementArray *pElement = GetElementArray(aType);

		pElement->PushBack(&avVtx.x);
		pElement->PushBack(&avVtx.y);
		pElement->PushBack(&avVtx.z);
		pElement->PushBack(&afW);
	}

	//-----------------------------------------------------------------------

	void cVertexBufferRSX::AddVertexColor(eVertexBufferElement aType,const cColor& aColor)
	{
		NeedMainCopy();
		cVtxBufferRSXElementArray *pElement = GetElementArray(aType);
        
		if(pElement->mFormat == eVertexBufferElementFormat_Float)
		{
			pElement->PushBack(&aColor.r);
			pElement->PushBack(&aColor.g);
			pElement->PushBack(&aColor.b);
			pElement->PushBack(&aColor.a);
		}
	}

	//-----------------------------------------------------------------------

	void cVertexBufferRSX::AddIndex(unsigned int alIndex)
	{
		NeedMainCopy();
		mvIndexArray.push_back(alIndex);
	}

	//-----------------------------------------------------------------------

	cBoundingVolume cVertexBufferRSX::CreateBoundingVolume()
	{
		NeedMainCopy();
		cBoundingVolume bv;

        if( (mVertexFlags & eVertexElementFlag_Position) == 0)
		{
			Warning("Could not create bounding volume from buffer %d  because no position element was present!\n",this);
			return bv;
		}

		cVtxBufferRSXElementArray *pElement = GetElementArray(eVertexBufferElement_Position);
		if(pElement->mFormat != eVertexBufferElementFormat_Float)
		{
			Warning("Could not breate bounding volume since postion was not for format float in buffer %d!\n",this);
			return bv;
		}

		bv.AddArrayPoints((float*)pElement->GetArrayPtr(), GetVertexNum());
		bv.CreateFromPoints(pElement->mlElementNum);

		return bv;
	}

	//-----------------------------------------------------------------------

	bool cVertexBufferRSX::Compile(tVertexCompileFlag aFlags)
	{
		NeedMainCopy();
		//////////////////////////////////////////
		//Create tangents
		if(aFlags & eVertexCompileFlag_CreateTangents)
		{
			CreateElementArray(eVertexBufferElement_Texture1Tangent, eVertexBufferElementFormat_Float, 4);

			cVtxBufferRSXElementArray *pPosElement = GetElementArray(eVertexBufferElement_Position);
			cVtxBufferRSXElementArray *pNormalElement = GetElementArray(eVertexBufferElement_Normal);
			cVtxBufferRSXElementArray *pTextureElement = GetElementArray(eVertexBufferElement_Texture0);
			cVtxBufferRSXElementArray *pTangentElement = GetElementArray(eVertexBufferElement_Texture1Tangent);

			pTangentElement->Resize(GetVertexNum()*4);
			
			cMath::CreateTriTangentVectors((float*)pTangentElement->GetArrayPtr(),
											&mvIndexArray[0], GetIndexNum(),

											(float*)pPosElement->GetArrayPtr(),
											pPosElement->mlElementNum,

											(float*)pTextureElement->GetArrayPtr(),
											(float*)pNormalElement->GetArrayPtr(),
											GetVertexNum()
				);
		}

		//////////////////////////////////////////
		//Compile implementation specific
		CompileSpecific();

		return true;
	}

	//-----------------------------------------------------------------------

	void cVertexBufferRSX::CreateShadowDouble(bool abUpdateData)
	{
		NeedMainCopy();
		cVtxBufferRSXElementArray *pPosElement = GetElementArray(eVertexBufferElement_Position);

		//Set to new size.
		int lSize = (int)pPosElement->Size();
		pPosElement->Reserve(lSize*2);

		float *pPosArray = (float*)pPosElement->GetArrayPtr();

		int lCount = lSize /4;
		int lZero =0;
		for(int i=0; i< lCount; i++)
		{
			pPosElement->PushBack(&pPosArray[i*4+0]);
			pPosElement->PushBack(&pPosArray[i*4+1]);
			pPosElement->PushBack(&pPosArray[i*4+2]);
			pPosElement->PushBack(&lZero);
		}

		mbHasShadowDouble = true;

		if(abUpdateData)
		{
			UpdateData(eVertexElementFlag_Position, false);
		}
	}

	//-----------------------------------------------------------------------

	void cVertexBufferRSX::Transform(const cMatrixf &a_mtxTransform)
	{
		NeedMainCopy();
		///////////////
		//Get position
		float *pPosArray = (float*)GetElementArray(eVertexBufferElement_Position)->GetArrayPtr();
		
		///////////////
		//Get normal
		float *pNormalArray = NULL;
		cVtxBufferRSXElementArray *pNormalElement = GetElementArray(eVertexBufferElement_Normal);
		if(pNormalElement) pNormalArray = (float*)pNormalElement->GetArrayPtr();
		
		///////////////
		//Get tangent
		float *pTangentArray = NULL;
		cVtxBufferRSXElementArray *pTangentElement = GetElementArray(eVertexBufferElement_Texture1Tangent);
		if(pTangentElement)	pTangentArray = (float*)pTangentElement->GetArrayPtr();
	
		//////////////////////
		// Get variables
		int lVtxNum = GetVertexNum();

		cMatrixf mtxRot = a_mtxTransform.GetRotation();
		cMatrixf mtxNormalRot = cMath::MatrixInverse(mtxRot).GetTranspose();

		int lVtxStride = GetElementArray(eVertexBufferElement_Position)->mlElementNum;
		int lShadowDoubleOffset = GetVertexNum()*4;

		//////////////////////
		// Iterate and transform data
		for(int i=0; i<lVtxNum; i++)
		{
			//////////////////
			// Position
			if(pPosArray)
			{
				float* pPos = &pPosArray[i*lVtxStride];
				
				cVector3f vPos = cMath::MatrixMul(a_mtxTransform, cVector3f(pPos[0],pPos[1],pPos[2]));
				pPos[0] = vPos.x; pPos[1] = vPos.y; pPos[2] = vPos.z;

				if(mbHasShadowDouble){
					float* pExtraPos = &pPosArray[i*lVtxStride + lShadowDoubleOffset];
					pExtraPos[0] = vPos.x; pExtraPos[1] = vPos.y; pExtraPos[2] = vPos.z;
				}
			}
		
			//////////////////
			// Normals
			if(pNormalArray)
			{
				float* pNorm = &pNormalArray[i*3];

				cVector3f vNorm = cMath::MatrixMul3x3(mtxNormalRot, cVector3f(pNorm[0],pNorm[1],pNorm[2]));
				vNorm.Normalize();
				pNorm[0] = vNorm.x; pNorm[1] = vNorm.y; pNorm[2] = vNorm.z;
			}

			//////////////////
			// Tangents
			if(pTangentArray)
			{
				float* pTan = &pTangentArray[i*4];

				cVector3f vTan = cMath::MatrixMul3x3(mtxRot, cVector3f(pTan[0],pTan[1],pTan[2]));
				vTan.Normalize();
				pTan[0] = vTan.x; pTan[1] = vTan.y; pTan[2] = vTan.z;
			}
		}

		////////////////////////////
		//Update the data
		tVertexElementFlag vtxFlag = eVertexElementFlag_Position;
		if(pNormalArray) vtxFlag |= eVertexElementFlag_Normal;
		if(pTangentArray) vtxFlag |= eVertexElementFlag_Texture1;
		
		UpdateData(vtxFlag ,false);
	}

	//-----------------------------------------------------------------------

	int cVertexBufferRSX::GetElementNum(eVertexBufferElement aElement)
	{
		cVtxBufferRSXElementArray *pElement = GetElementArray(aElement);
		if(pElement==NULL) return 0;	

		return pElement->mlElementNum;
	}

	//-----------------------------------------------------------------------

	eVertexBufferElementFormat cVertexBufferRSX::GetElementFormat(eVertexBufferElement aElement)
	{
		cVtxBufferRSXElementArray *pElement = GetElementArray(aElement);
		if(pElement==NULL) return eVertexBufferElementFormat_LastEnum;	

		return pElement->mFormat;
	}

	//-----------------------------------------------------------------------

	int cVertexBufferRSX::GetElementProgramVarIndex(eVertexBufferElement aElement)
	{
		cVtxBufferRSXElementArray *pElement = GetElementArray(aElement);
		if(pElement==NULL) return 0;	

		return pElement->mlProgramVarIndex;
	}

	//-----------------------------------------------------------------------

	float* cVertexBufferRSX::GetFloatArray(eVertexBufferElement aElement)
	{
		NeedMainCopy();
		cVtxBufferRSXElementArray *pElement = GetElementArray(aElement);
        if(pElement==NULL) return NULL;	
		
		return (float*)pElement->GetArrayPtr();
	}
	
	int* cVertexBufferRSX::GetIntArray(eVertexBufferElement aElement)
	{
		NeedMainCopy();
		cVtxBufferRSXElementArray *pElement = GetElementArray(aElement);
		if(pElement==NULL) return NULL;	

		return (int*)pElement->GetArrayPtr();
	}
	
	unsigned char* cVertexBufferRSX::GetByteArray(eVertexBufferElement aElement)
	{
		NeedMainCopy();
		cVtxBufferRSXElementArray *pElement = GetElementArray(aElement);
		if(pElement==NULL) return NULL;	

		return (unsigned char*)pElement->GetArrayPtr();
	}

	//-----------------------------------------------------------------------

	unsigned int* cVertexBufferRSX::GetIndices()
	{
		NeedMainCopy();
		return &mvIndexArray[0];
	}

	//-----------------------------------------------------------------------

	void cVertexBufferRSX::ResizeArray(eVertexBufferElement aElement, int alSize)
	{
		NeedMainCopy();
		cVtxBufferRSXElementArray *pElement = GetElementArray(aElement);
		if(pElement==NULL) return;

		pElement->Resize(alSize);
	}

	//-----------------------------------------------------------------------

	void cVertexBufferRSX::ResizeIndices(int alSize)
	{
		NeedMainCopy();
		mvIndexArray.resize(alSize);
	}

	//-----------------------------------------------------------------------

	iVertexBuffer* cVertexBufferRSX::CreateCopy(	eVertexBufferType aType, eVertexBufferUsageType aUsageType,
													tVertexElementFlag alVtxToCopy)
	{
		NeedMainCopy();
		if(alVtxToCopy == eFlagBit_All) alVtxToCopy = mVertexFlags;

		cVertexBufferRSX *pVtxBuff = hplNew( cVertexBufferRSX, (mpLowLevelGraphics, aType, mDrawType,aUsageType,GetIndexNum(),GetVertexNum()) );

		//Copy the vertices to the new buffer.
		for(size_t i=0; i<mvElementArrays.size(); ++i)
		{
			cVtxBufferRSXElementArray *pSrcElement = mvElementArrays[i];
			if( (pSrcElement->mFlag & alVtxToCopy) == 0) continue;
			
			pVtxBuff->CreateElementArray(pSrcElement->mType,pSrcElement->mFormat,pSrcElement->mlElementNum,pSrcElement->mlProgramVarIndex);
			cVtxBufferRSXElementArray *pDestElement = pVtxBuff->GetElementArray(pSrcElement->mType);

			pDestElement->Resize(pSrcElement->Size());

			memcpy(	pDestElement->GetArrayPtr(), pSrcElement->GetArrayPtr(), 
					pSrcElement->Size() * GetVertexFormatByteSize(pSrcElement->mFormat));
		}

        /*for(int i=0; i < klNumOfVertexFlags; i++)
		{
			if( (kvVertexFlags[i] & mVertexFlags) && (kvVertexFlags[i] & alVtxToCopy))
			{
				int lElements = kvVertexElements[i];
				if(mbTangents && kvVertexFlags[i] == eVertexElementFlag_Texture1)
					lElements=4;

				pVtxBuff->ResizeArray(kvVertexFlags[i], (int)mvVertexArray[i].size());

				memcpy(pVtxBuff->GetArray(kvVertexFlags[i]),
						&mvVertexArray[i][0], mvVertexArray[i].size() * sizeof(float));
			}
		}*/

		//Copy indices to the new buffer
        pVtxBuff->ResizeIndices(GetIndexNum());
		memcpy(pVtxBuff->GetIndices(), GetIndices(), GetIndexNum() * sizeof(unsigned int) );

		pVtxBuff->mbTangents = mbTangents;
		pVtxBuff->mbHasShadowDouble = mbHasShadowDouble;

		pVtxBuff->Compile(0);

		return pVtxBuff;
	}

	//-----------------------------------------------------------------------

	int cVertexBufferRSX::GetVertexNum()
	{
		cVtxBufferRSXElementArray *pPosElement = GetElementArray(eVertexBufferElement_Position);
		int lSize = (int)pPosElement->Size() / pPosElement->mlElementNum;

		//If there is a shadow double, just return the length of the first half.
		if(mbHasShadowDouble)	return lSize / 2;
		else					return lSize;
	}
	
	//-----------------------------------------------------------------------

	int cVertexBufferRSX::GetIndexNum()
	{
		return (int)(mbMainCopyFreed ? mlFreedIndexNum : mvIndexArray.size());
	}

	//-----------------------------------------------------------------------

	/////////////////////////////////////////////////////////////////////////
	// PRIVATE METHODS
	/////////////////////////////////////////////////////////////////////////

	//-----------------------------------------------------------------------

	
	//-----------------------------------------------------------------------


	//////////////////////////////////////////////////////////////////////////
	// RSX SPECIFIC
	//////////////////////////////////////////////////////////////////////////

	//-----------------------------------------------------------------------

	namespace
	{
		inline unsigned int AlignUp16(unsigned int alX) { return (alX + 15) & ~15u; }

		int AttribSlotForElement(eVertexBufferElement aElement)
		{
			switch(aElement)
			{
			case eVertexBufferElement_Position:			return eRSXAttrib_Position;
			case eVertexBufferElement_Normal:			return eRSXAttrib_Normal;
			case eVertexBufferElement_Color0:			return eRSXAttrib_Color;
			case eVertexBufferElement_Texture0:			return eRSXAttrib_TexCoord0;
			case eVertexBufferElement_Texture1Tangent:	return eRSXAttrib_Tangent;
			default:									return -1;
			}
		}

		eVertexBufferDrawType ResolveDrawType(eVertexBufferDrawType aRequested, eVertexBufferDrawType aDefault)
		{
			return aRequested == eVertexBufferDrawType_LastEnum ? aDefault : aRequested;
		}
	}

	void cVertexBufferRSX::CompileSpecific()
	{
		mbGpuDirty = true;
		if(mUsageType == eVertexBufferUsageType_Static) gsetPendingStatic.insert(this);
	}

	void cVertexBufferRSX::UpdateData(tVertexElementFlag aTypes, bool abIndices)
	{
		(void)aTypes; (void)abIndices;
		NeedMainCopy();
		mbGpuDirty = true;
	}

	//-----------------------------------------------------------------------

	void cVertexBufferRSX::FreeMainCopy()
	{
		if(mbMainCopyFreed || mbKeepMainCopy || mbGpuDirty || mpGpuData == NULL) return;
		for(size_t i = 0; i < mvElementArrays.size(); ++i)
		{
			// Uploaded as float: not the same data any more.
			if(mvElementArrays[i]->mFormat == eVertexBufferElementFormat_Int) return;
		}
		for(size_t i = 0; i < mvElementArrays.size(); ++i) mvElementArrays[i]->FreeMainCopy();
		mlFreedIndexNum = mvIndexArray.size();
		tUIntVec().swap(mvIndexArray);
		mbMainCopyFreed = true;
	}

	// Reads the data back. The CPU reads video memory at about 15 MB/s, so
	// whatever needs a mesh often should call KeepMainMemoryCopy().
	void cVertexBufferRSX::RestoreMainCopy()
	{
		mbMainCopyFreed = false;
		const unsigned char* pData = (const unsigned char*)mpGpuData;
		unsigned int lPos = mlFreedIndexNum * 4;
		for(size_t i = 0; i < mvElementArrays.size(); ++i)
			lPos += AlignUp16((unsigned int)mvElementArrays[i]->Size() * (mvElementArrays[i]->mFormat == eVertexBufferElementFormat_Byte ? 1 : 4));
		const void* pCopy = cRSXDevice::Get() ? cRSXDevice::Get()->ReadBack(pData, lPos) : NULL;
		if(pCopy) pData = (const unsigned char*)pCopy;
		lPos = 0;
		for(size_t i = 0; i < mvElementArrays.size(); ++i)
		{
			cVtxBufferRSXElementArray* pElement = mvElementArrays[i];
			const unsigned int lBytes = (unsigned int)pElement->Size() * (pElement->mFormat == eVertexBufferElementFormat_Byte ? 1 : 4);
			pElement->RestoreMainCopy(pData + lPos);
			lPos += AlignUp16(lBytes);
		}
		mvIndexArray.resize(mlFreedIndexNum);
		if(mlFreedIndexNum) memcpy(&mvIndexArray[0], pData + lPos, mlFreedIndexNum * 4);
		++glRestoredMeshes;
		glRestoredBytes += lPos + (unsigned int)mlFreedIndexNum * 4;
	}

	unsigned int cVertexBufferRSX::GetGpuSize()
	{
		unsigned int lBytes = AlignUp16((unsigned int)mvIndexArray.size() * 4);
		for(size_t i = 0; i < mvElementArrays.size(); ++i)
			lBytes += AlignUp16((unsigned int)mvElementArrays[i]->Size() *
				(mvElementArrays[i]->mFormat == eVertexBufferElementFormat_Byte ? 1 : 4));
		return lBytes;
	}

	bool cVertexBufferRSX::UploadToGpu()
	{
		NeedMainCopy();
		cRSXDevice* pDevice = cRSXDevice::Get();
		if(pDevice == NULL) return false;

		// Static data gets its own block of video memory; data that changes
		// goes in the per-frame ring, so draws already queued keep theirs.
		unsigned int lBytes = 0;
		for(size_t i = 0; i < mvElementArrays.size(); ++i)
		{
			cVtxBufferRSXElementArray* pElement = mvElementArrays[i];
			const unsigned int lElemBytes = pElement->mFormat == eVertexBufferElementFormat_Byte ? 1 : 4;
			lBytes += AlignUp16((unsigned int)pElement->Size() * lElemBytes);
		}
		const unsigned int lIndexBytes = (unsigned int)mvIndexArray.size() * 4;
		lBytes += AlignUp16(lIndexBytes);
		if(lBytes == 0) return false;

		const bool bTransient = mUsageType != eVertexBufferUsageType_Static;
		unsigned char* pData = NULL;
		unsigned int lBaseOffset = 0;
		if(bTransient)
		{
			pData = (unsigned char*)pDevice->AllocTransient(lBytes, 128, &lBaseOffset);
		}
		else
		{
			pData = (unsigned char*)pDevice->AllocGeometry(lBytes);
			if(pData) lBaseOffset = pDevice->GetOffset(pData);
		}
		if(pData == NULL) return false;

		if(bTransient == false) gsetPendingStatic.erase(this);
		if(mpGpuData) pDevice->FreeLocal(mpGpuData);
		mpGpuData = bTransient ? NULL : pData;

		unsigned int lPos = 0;
		for(size_t i = 0; i < mvElementArrays.size(); ++i)
		{
			cVtxBufferRSXElementArray* pElement = mvElementArrays[i];
			const size_t lCount = pElement->Size();
			pElement->mlGpuOffset = lBaseOffset + lPos;
			if(lCount == 0) continue;
			if(pElement->mFormat == eVertexBufferElementFormat_Byte)
			{
				memcpy(pData + lPos, pElement->GetArrayPtr(), lCount);
				lPos += AlignUp16((unsigned int)lCount);
			}
			else if(pElement->mFormat == eVertexBufferElementFormat_Int)
			{
				// The RSX has no 32-bit integer attributes.
				const int* pSrc = (const int*)pElement->GetArrayPtr();
				float* pDst = (float*)(pData + lPos);
				for(size_t j = 0; j < lCount; ++j) pDst[j] = (float)pSrc[j];
				lPos += AlignUp16((unsigned int)lCount * 4);
			}
			else
			{
				memcpy(pData + lPos, pElement->GetArrayPtr(), lCount * 4);
				lPos += AlignUp16((unsigned int)lCount * 4);
			}
		}
		mlGpuIndexOffset = lBaseOffset + lPos;
		if(lIndexBytes) memcpy(pData + lPos, &mvIndexArray[0], lIndexBytes);

		mbGpuDirty = false;
		mbGpuTransient = bTransient;
		mlGpuFrame = pDevice->GetFrame();
		return true;
	}

	bool cVertexBufferRSX::PrepareStreams(cRSXVertexStream* apStreams)
	{
		cRSXDevice* pDevice = cRSXDevice::Get();
		if(pDevice == NULL) return false;
		if(mbGpuDirty || (mbGpuTransient && mlGpuFrame != pDevice->GetFrame()) ||
		   (mbGpuTransient == false && mpGpuData == NULL))
		{
			if(UploadToGpu() == false) return false;
		}

		for(size_t i = 0; i < mvElementArrays.size(); ++i)
		{
			cVtxBufferRSXElementArray* pElement = mvElementArrays[i];
			const int lSlot = AttribSlotForElement(pElement->mType);
			if(lSlot < 0 || pElement->Size() == 0) continue;
			cRSXVertexStream& stream = apStreams[lSlot];
			const bool bByte = pElement->mFormat == eVertexBufferElementFormat_Byte;
			stream.mbUsed = true;
			stream.mlOffset = pElement->mlGpuOffset;
			stream.mlElems = (unsigned int)pElement->mlElementNum;
			stream.mlStride = stream.mlElems * (bByte ? 1 : 4);
			stream.mlType = bByte ? GCM_VERTEX_DATA_TYPE_U8 : GCM_VERTEX_DATA_TYPE_F32;
		}
		return true;
	}

	void cVertexBufferRSX::Draw(eVertexBufferDrawType aDrawType)
	{
		cRSXVertexStream vStreams[eRSXAttrib_LastEnum];
		if(PrepareStreams(vStreams) == false) return;

		int lCount = mlElementNum;
		if(lCount < 0) lCount = GetIndexNum();
		if(lCount <= 0) return;

		static_cast<cLowLevelGraphicsRSX*>(mpLowLevelGraphics)->DrawStreams(vStreams,
			mlGpuIndexOffset, (unsigned int)lCount, true, ResolveDrawType(aDrawType, mDrawType));
	}

	void cVertexBufferRSX::DrawIndices(unsigned int *apIndices, int alCount, eVertexBufferDrawType aDrawType)
	{
		if(apIndices == NULL || alCount <= 0) return;
		cRSXVertexStream vStreams[eRSXAttrib_LastEnum];
		if(PrepareStreams(vStreams) == false) return;

		unsigned int lIndexOffset = 0;
		void* pIndices = cRSXDevice::Get()->AllocTransient((unsigned int)alCount * 4, 16, &lIndexOffset);
		if(pIndices == NULL) return;
		memcpy(pIndices, apIndices, (size_t)alCount * 4);

		static_cast<cLowLevelGraphicsRSX*>(mpLowLevelGraphics)->DrawStreams(vStreams,
			lIndexOffset, (unsigned int)alCount, true, ResolveDrawType(aDrawType, mDrawType));
	}

	void cVertexBufferRSX::Bind()
	{
		// Streams are bound at draw time, against the program current then.
	}

	void cVertexBufferRSX::UnBind()
	{
	}

	//-----------------------------------------------------------------------
}
