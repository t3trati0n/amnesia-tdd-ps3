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

#include "impl/BitmapLoaderDevilDDS.h"

#include "graphics/Bitmap.h"
#include "system/LowLevelSystem.h"
#include "system/String.h"
#include "graphics/LowLevelGraphics.h"

#include <limits>
#include <new>
#ifdef HPL2_PS3
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace hpl {

	namespace {

		bool SelectDevilSubImage(unsigned int alImageId, bool abCubeMap, int alImage, int alMipMap)
		{
			ilBindImage(alImageId);

			// DDS cubemap sides live in DevIL's face chain, not its image chain.
			// Rebinding for every selection is required because the Active calls walk
			// from the currently selected sub-image.
			if(abCubeMap)
			{
				if(ilActiveFace((ILuint)alImage) == IL_FALSE) return false;
			}
			else
			{
				if(ilActiveImage((ILuint)alImage) == IL_FALSE) return false;
			}

			return ilActiveMipmap((ILuint)alMipMap) != IL_FALSE;
		}

#ifdef HPL2_PS3
		unsigned int ReadLE32(const unsigned char* apData)
		{
			return apData[0] | (apData[1] << 8) | (apData[2] << 16) | ((unsigned int)apData[3] << 24);
		}

		bool ReadAll(int alFile, void* apData, size_t alSize)
		{
			char* pDst = (char*)apData;
			while(alSize > 0)
			{
				const ssize_t lRead = read(alFile, pDst, alSize);
				if(lRead <= 0) return false;
				pDst += lRead;
				alSize -= lRead;
			}
			return true;
		}

		// Plain DXT textures, nearly all of them, are read as they are. DevIL
		// also unpacks them, which takes time and up to 22 MB in one piece.
		// Returns NULL for anything else, which DevIL then handles.
		cBitmap* LoadPlainDxt(const tWString& asFile)
		{
			const int lFile = open(cString::To8Char(asFile).c_str(), O_RDONLY);
			if(lFile < 0) return NULL;
			cBitmap* pBitmap = NULL;
			unsigned char vHead[128];
			struct stat info;
			bool bOk = fstat(lFile, &info) == 0 && ReadAll(lFile, vHead, sizeof(vHead)) &&
				ReadLE32(vHead) == 0x20534444 && ReadLE32(vHead + 4) == 124 &&
				(ReadLE32(vHead + 80) & 4) != 0 &&				// has a four letter format
				(ReadLE32(vHead + 112) & 0x200200) == 0;		// no cube map or volume
			ePixelFormat format = ePixelFormat_Unknown;
			unsigned int lBlock = 16;
			int lW = 0, lH = 0, lMips = 1;
			if(bOk)
			{
				switch(ReadLE32(vHead + 84))
				{
				case 0x31545844: format = ePixelFormat_DXT1; lBlock = 8; break;
				case 0x33545844: format = ePixelFormat_DXT3; break;
				case 0x35545844: format = ePixelFormat_DXT5; break;
				default: bOk = false;
				}
				lH = (int)ReadLE32(vHead + 12);
				lW = (int)ReadLE32(vHead + 16);
				lMips = (int)ReadLE32(vHead + 28);
				if(lMips < 1) lMips = 1;
				bOk = bOk && lW > 0 && lH > 0 && lW <= 4096 && lH <= 4096 && lMips <= 13;
			}
			if(bOk)
			{
				long long lTotal = sizeof(vHead);
				for(int i = 0; i < lMips; ++i)
				{
					const int w = (lW >> i) > 0 ? lW >> i : 1, h = (lH >> i) > 0 ? lH >> i : 1;
					lTotal += (long long)((w + 3) / 4) * ((h + 3) / 4) * lBlock;
				}
				bOk = (long long)info.st_size >= lTotal;
			}
			if(bOk)
			{
				// Without room for the biggest level, start with the next one.
				cBitmapData first;
				while(true)
				{
					const unsigned int lSize = ((lW + 3) / 4) * ((lH + 3) / 4) * lBlock;
					if(first.PS3Allocate((int)lSize)) break;
					if(lMips < 4 || lseek(lFile, lSize, SEEK_CUR) < 0) { bOk = false; break; }
					Log("No memory for all of '%s', using half its size\n", cString::To8Char(asFile).c_str());
					lW = lW > 1 ? lW / 2 : 1;
					lH = lH > 1 ? lH / 2 : 1;
					--lMips;
				}
				if(bOk)
				try
				{
					pBitmap = hplNew(cBitmap, ());
					if(lMips > 1) pBitmap->SetUpData(1, lMips);
					pBitmap->SetSize(cVector3l(lW, lH, 1));
					pBitmap->SetBytesPerPixel(4);
					pBitmap->SetIsCompressed(true);
					pBitmap->SetPixelFormat(format);
					for(int i = 0; i < lMips && bOk; ++i)
					{
						const int w = (lW >> i) > 0 ? lW >> i : 1, h = (lH >> i) > 0 ? lH >> i : 1;
						const unsigned int lSize = ((w + 3) / 4) * ((h + 3) / 4) * lBlock;
						cBitmapData* pImage = pBitmap->GetData(0, i);
						if(i == 0)
						{
							std::swap(pImage->mpData, first.mpData);
							std::swap(pImage->mlSize, first.mlSize);
						}
						else if(pImage->PS3Allocate((int)lSize) == false) { bOk = false; break; }
						bOk = ReadAll(lFile, pImage->mpData, lSize);
					}
				}
				catch(const std::bad_alloc&) { bOk = false; }
				if(bOk == false && pBitmap) { hplDelete(pBitmap); pBitmap = NULL; }
			}
			close(lFile);
			return pBitmap;
		}
#endif

	}

	//////////////////////////////////////////////////////////////////////////
	// CONSTRUCTORS
	//////////////////////////////////////////////////////////////////////////

	//-----------------------------------------------------------------------

	cBitmapLoaderDevilDDS::cBitmapLoaderDevilDDS() : iBitmapLoaderDevil()
	{
		AddSupportedExtension("dds");
	}
	
	cBitmapLoaderDevilDDS::~cBitmapLoaderDevilDDS()
	{
		
	}

	//-----------------------------------------------------------------------

	//////////////////////////////////////////////////////////////////////////
	// PUBLIC METHODS
	//////////////////////////////////////////////////////////////////////////

	//-----------------------------------------------------------------------
	
	cBitmap* cBitmapLoaderDevilDDS::LoadBitmap(const tWString& asFile, tBitmapLoadFlag aFlags)
	{
#ifdef HPL2_PS3
		if((aFlags & eBitmapLoadFlag_ForceNoCompression) == 0)
		{
			cBitmap* pPlain = LoadPlainDxt(asFile);
			if(pPlain) return pPlain;
		}
#endif
		Initialize();

		//create image id
		unsigned int lImageId;
		ilGenImages(1,&lImageId);
		cBitmap *pBitmap = NULL;

		try
		{

			//Bind image
			ilBindImage(lImageId);

			//Make sure compressed data is kept
			ilSetInteger(IL_KEEP_DXTC_DATA, IL_TRUE);

			//Try and load the file.
			if(LoadDevilImageW(asFile)==false)
			{
				ilDeleteImages(1,&lImageId);
				return NULL;
			}

			////////////////////////////////////////
			//Get main image properties
			const int lNumOfExtraImages = ilGetInteger(IL_NUM_IMAGES);
			const int lNumOfExtraMipMaps = ilGetInteger(IL_NUM_MIPMAPS);
			int lCubeFlags = ilGetInteger(IL_IMAGE_CUBEFLAGS);
			const bool bIsCubeMap = lCubeFlags != 0;
			if(lNumOfExtraImages < 0 || lNumOfExtraMipMaps < 0 ||
				lNumOfExtraImages == std::numeric_limits<int>::max() ||
				lNumOfExtraMipMaps == std::numeric_limits<int>::max())
			{
				Error("Could not load DDS '%s': invalid image or mipmap count.\n",
					cString::To8Char(asFile).c_str());
				ilDeleteImages(1,&lImageId);
				return NULL;
			}

			int lNumOfImages = lNumOfExtraImages + 1; // DevIL excludes the base image.
			const int lNumOfMipMaps = lNumOfExtraMipMaps + 1; // The base level is mipmap zero.

			if(bIsCubeMap)
			{
				// Like images and mipmaps, IL_NUM_FACES excludes the base face.
				const int lNumOfExtraFaces = ilGetInteger(IL_NUM_FACES);
				if(lNumOfExtraFaces < 0 || lNumOfExtraFaces == std::numeric_limits<int>::max())
				{
					Error("Could not load DDS '%s': invalid cubemap face count.\n",
						cString::To8Char(asFile).c_str());
					ilDeleteImages(1,&lImageId);
					return NULL;
				}

				lNumOfImages = lNumOfExtraFaces + 1;
				if(lNumOfImages != 6)
				{
					Error("Could not load DDS '%s': cubemap has %d faces instead of 6.\n",
						cString::To8Char(asFile).c_str(), lNumOfImages);
					ilDeleteImages(1,&lImageId);
					return NULL;
				}
			}

			if(lNumOfImages <= 0 || lNumOfMipMaps <= 0)
			{
				Error("Could not load DDS '%s': invalid image or mipmap count.\n",
					cString::To8Char(asFile).c_str());
				ilDeleteImages(1,&lImageId);
				return NULL;
			}
			if(lNumOfImages > std::numeric_limits<int>::max() / lNumOfMipMaps)
			{
				Error("Could not load DDS '%s': image and mipmap count overflow.\n",
					cString::To8Char(asFile).c_str());
				ilDeleteImages(1,&lImageId);
				return NULL;
			}

			pBitmap = hplNew(cBitmap, () );

			//No need to setup if only one image and mipmap, data is already setup for that.
			if(lNumOfImages > 1 || lNumOfMipMaps > 1)
			{
				pBitmap->SetUpData(lNumOfImages, lNumOfMipMaps);
			}

			//Fet the size of image,
			cVector3l vSize;
			vSize.x = ilGetInteger(IL_IMAGE_WIDTH);
			vSize.y = ilGetInteger(IL_IMAGE_HEIGHT);
			vSize.z = ilGetInteger(IL_IMAGE_DEPTH);
			if(vSize.x <= 0 || vSize.y <= 0 || vSize.z <= 0)
			{
				Error("Could not load DDS '%s': invalid image dimensions %dx%dx%d.\n",
					cString::To8Char(asFile).c_str(), vSize.x, vSize.y, vSize.z);
				hplDelete(pBitmap);
				ilDeleteImages(1,&lImageId);
				return NULL;
			}
			pBitmap->SetSize(vSize);

			//Det properties on the pixel data
			int lBytesPerPixel = ilGetInteger(IL_IMAGE_BYTES_PER_PIXEL);
			ePixelFormat pixelFormat = DevilPixelFormatToHPL(ilGetInteger(IL_IMAGE_FORMAT));

			//Get the compression format used (if any)
			int lDXTFormat = ilGetInteger( IL_DXTC_DATA_FORMAT );

			/*Log("Image: %s\n",cString::To8Char(asFile).c_str());
			Log(" Number of mipmaps: %d\n",lNumOfMipMaps);
			Log(" Number of image: %d\n",lNumOfImages);
			Log(" Compression: %d\n",lDXTFormat != IL_DXT_NO_COMP);*/

			//////////////////////////////////////////////////
			// Load compressed image
			if(	lDXTFormat != IL_DXT_NO_COMP && //mpLowLevelGraphics->GetCaps(eGraphicCaps_TextureCompression_DXTC) &&
				(aFlags & eBitmapLoadFlag_ForceNoCompression)==0 )
			{
				ePixelFormat compressedPixelFormat = GetPixelFormatFromILDXT(lDXTFormat);
				if(compressedPixelFormat == ePixelFormat_Unknown)
				{
					Error("Could not load DDS '%s': unsupported DXTC format %d.\n",
						cString::To8Char(asFile).c_str(), lDXTFormat);
					hplDelete(pBitmap);
					ilDeleteImages(1,&lImageId);
					return NULL;
				}

				pBitmap->SetBytesPerPixel(lBytesPerPixel);
				pBitmap->SetIsCompressed(true);
				pBitmap->SetPixelFormat(compressedPixelFormat);

				for(int image=0; image< lNumOfImages; ++image)
				for(int mip=0; mip< lNumOfMipMaps; ++mip)
				{
					if(SelectDevilSubImage(lImageId, bIsCubeMap, image, mip) == false)
					{
						Error("Could not load DDS '%s': could not select image %d, mipmap %d.\n",
							cString::To8Char(asFile).c_str(), image, mip);
						hplDelete(pBitmap);
						ilDeleteImages(1,&lImageId);
						return NULL;
					}

					cBitmapData *pImage = pBitmap->GetData(image,mip);

					const ILuint lSize = ilGetDXTCData(NULL, 0, lDXTFormat);
					if(lSize == 0 || lSize > (ILuint)std::numeric_limits<int>::max())
					{
						Error("Could not load DDS '%s': invalid DXTC data size for image %d, mipmap %d.\n",
							cString::To8Char(asFile).c_str(), image, mip);
						hplDelete(pBitmap);
						ilDeleteImages(1,&lImageId);
						return NULL;
					}

					unsigned char *pData = hplNewArray(unsigned char,lSize);
					const ILuint lCopiedSize = ilGetDXTCData(pData, lSize, lDXTFormat);
					if(lCopiedSize != lSize)
					{
						hplDeleteArray(pData);
						Error("Could not load DDS: DXTC data for image %d, mipmap %d was short (%u of %u bytes).\n",
							image, mip, (unsigned int)lCopiedSize,
							(unsigned int)lSize);
						hplDelete(pBitmap);
						ilDeleteImages(1,&lImageId);
						return NULL;
					}

					pImage->mlSize = (int)lSize;
					pImage->mpData = pData;

					//int format = ilGetInteger( IL_DXTC_DATA_FORMAT );
					//Log("  %d bounds: %dx%d size: %d\n",mip,ilGetInteger(IL_IMAGE_WIDTH),ilGetInteger(IL_IMAGE_HEIGHT),lSize);

				}
			}
			//////////////////////////////////////////////////
			// Load uncompressed image
			else
			{
				pBitmap->SetBytesPerPixel(lBytesPerPixel);
				pBitmap->SetIsCompressed(false);
				pBitmap->SetPixelFormat(pixelFormat);

				for(int image=0; image< lNumOfImages; ++image)
				for(int mip=0; mip< lNumOfMipMaps; ++mip)
				{
					if(SelectDevilSubImage(lImageId, bIsCubeMap, image, mip) == false)
					{
						Error("Could not load DDS '%s': could not select image %d, mipmap %d.\n",
							cString::To8Char(asFile).c_str(), image, mip);
						hplDelete(pBitmap);
						ilDeleteImages(1,&lImageId);
						return NULL;
					}

					cBitmapData *pImage = pBitmap->GetData(image,mip);
					int lSize = ilGetInteger(IL_IMAGE_SIZE_OF_DATA);
					const unsigned char *pData = ilGetData();
					if(lSize <= 0 || pData == NULL)
					{
						Error("Could not load DDS '%s': invalid pixel data for image %d, mipmap %d.\n",
							cString::To8Char(asFile).c_str(), image, mip);
						hplDelete(pBitmap);
						ilDeleteImages(1,&lImageId);
						return NULL;
					}
					pImage->SetData(pData, lSize);
				}
			}


			ilDeleteImages(1,&lImageId);

			return pBitmap;
		}
		catch(const std::bad_alloc&)
		{
			if(pBitmap != NULL) hplDelete(pBitmap);
			ilDeleteImages(1,&lImageId);
			Error("Could not load DDS: out of memory while preparing texture data.\n");
			return NULL;
		}
	}

	//-----------------------------------------------------------------------


	//////////////////////////////////////////////////////////////////////////
	// PRIVATE METHODS
	//////////////////////////////////////////////////////////////////////////

	//-----------------------------------------------------------------------

	ePixelFormat cBitmapLoaderDevilDDS::GetPixelFormatFromILDXT(int alDxtFormat)
	{
		switch(alDxtFormat)
		{
		case IL_DXT1:
		case IL_DXT1A:	return ePixelFormat_DXT1;
		case IL_DXT3:	return ePixelFormat_DXT3;
		case IL_DXT5:	return ePixelFormat_DXT5;
		}

		return ePixelFormat_Unknown;
	}

	//-----------------------------------------------------------------------
}
