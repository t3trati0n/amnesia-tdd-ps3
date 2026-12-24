/*
 * Copyright © 2026 HPL2-handyman contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#if defined(HPL2_PS3)

#include "impl/PS3SmallFiles.h"
#include "system/LowLevelSystem.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdint.h>
#include <sys/stat.h>

namespace hpl {

	static const char* gsPackPath = "/dev_hdd0/data/Amnesia/Main/smallfiles.pack";
	static const char* gsPackTempPath = "/dev_hdd0/data/Amnesia/Main/smallfiles.tmp";
	static const uint32_t kMagic = 0x53465031; // SFP1

	// The pack: this header, then for each file an entry, its path and its data.
	struct cPackHeader { uint32_t mlMagic, mlCount; uint64_t mlListHash; uint32_t mlBytes, mlPad; };
	struct cPackEntry { uint32_t mlPathBytes, mlFileBytes, mlDataBytes; };

	struct cSmallFile { const char* mpData; uint32_t mlDataBytes, mlFileBytes; };
	typedef std::map<std::string, cSmallFile> tSmallFileMap;
	static tSmallFileMap gmapFiles;
	static char* gpPack = NULL;

	static bool IsSound(const std::string& asPath)
	{
		const size_t lLen = asPath.size();
		return lLen > 4 && strcasecmp(asPath.c_str() + lLen - 4, ".ogg") == 0;
	}

	static bool ReadPack(uint64_t alHash, uint32_t alCount)
	{
		FILE* pFile = fopen(gsPackPath, "rb");
		if(pFile == NULL) return false;
		setvbuf(pFile, NULL, _IONBF, 0);
		cPackHeader header;
		char* pPack = NULL;
		bool bOk = fread(&header, sizeof(header), 1, pFile) == 1 && header.mlMagic == kMagic &&
			header.mlListHash == alHash && header.mlCount == alCount && header.mlBytes < 16 * 1024 * 1024;
		if(bOk)
		{
			pPack = (char*)malloc(header.mlBytes);
			bOk = pPack && fread(pPack, 1, header.mlBytes, pFile) == header.mlBytes;
		}
		fclose(pFile);

		size_t lPos = 0;
		for(uint32_t i = 0; bOk && i < header.mlCount; ++i)
		{
			cPackEntry entry;
			bOk = lPos + sizeof(entry) <= header.mlBytes;
			if(!bOk) break;
			memcpy(&entry, pPack + lPos, sizeof(entry));
			lPos += sizeof(entry);
			bOk = (uint64_t)lPos + entry.mlPathBytes + entry.mlDataBytes <= header.mlBytes;
			if(!bOk) break;
			cSmallFile file = { entry.mlDataBytes ? pPack + lPos + entry.mlPathBytes : NULL,
				entry.mlDataBytes, entry.mlFileBytes };
			gmapFiles[std::string(pPack + lPos, entry.mlPathBytes)] = file;
			lPos += entry.mlPathBytes + entry.mlDataBytes;
		}
		if(!bOk) { gmapFiles.clear(); free(pPack); return false; }
		gpPack = pPack;
		return true;
	}

	static bool WritePack(const std::vector<std::string>& avPaths, uint64_t alHash)
	{
		std::string sBody;
		for(size_t i = 0; i < avPaths.size(); ++i)
		{
			const std::string& sPath = avPaths[i];
			std::string sData;
			cPackEntry entry = { (uint32_t)sPath.size(), 0, 0 };
			if(IsSound(sPath))
			{
				struct stat info;
				if(stat(sPath.c_str(), &info) == 0) entry.mlFileBytes = (uint32_t)info.st_size;
			}
			else if(FILE* pFile = fopen(sPath.c_str(), "rb"))
			{
				char vBuffer[4096];
				size_t lRead;
				while((lRead = fread(vBuffer, 1, sizeof(vBuffer), pFile)) > 0) sData.append(vBuffer, lRead);
				fclose(pFile);
				entry.mlFileBytes = entry.mlDataBytes = (uint32_t)sData.size();
			}
			sBody.append((const char*)&entry, sizeof(entry));
			sBody += sPath;
			sBody += sData;
		}

		const cPackHeader header = { kMagic, (uint32_t)avPaths.size(), alHash, (uint32_t)sBody.size(), 0 };
		FILE* pFile = fopen(gsPackTempPath, "wb");
		if(pFile == NULL) return false;
		bool bOk = fwrite(&header, sizeof(header), 1, pFile) == 1 &&
			fwrite(sBody.data(), 1, sBody.size(), pFile) == sBody.size();
		bOk = fclose(pFile) == 0 && bOk;
		remove(gsPackPath);
		return bOk && rename(gsPackTempPath, gsPackPath) == 0;
	}

	void PS3SmallFilesLoad(const std::vector<std::string>& avPaths)
	{
		if(gpPack || avPaths.empty()) return; // once; custom stories add their own later
		std::vector<std::string> vPaths = avPaths;
		std::sort(vPaths.begin(), vPaths.end());
		vPaths.erase(std::unique(vPaths.begin(), vPaths.end()), vPaths.end());
		uint64_t lHash = 1469598103934665603ull;
		for(size_t i = 0; i < vPaths.size(); ++i)
			for(size_t c = 0; c <= vPaths[i].size(); ++c)
				lHash = (lHash ^ (unsigned char)vPaths[i].c_str()[c]) * 1099511628211ull;

		if(!ReadPack(lHash, (uint32_t)vPaths.size()))
		{
			Log("Packing %d small files, only needed once\n", (int)vPaths.size());
			if(!WritePack(vPaths, lHash) || !ReadPack(lHash, (uint32_t)vPaths.size()))
			{
				Log("Could not make %s\n", gsPackPath);
				return;
			}
		}
		Log("%d small files in RAM\n", (int)gmapFiles.size());
	}

	const char* PS3SmallFileData(const std::string& asPath, size_t& alSize)
	{
		tSmallFileMap::const_iterator it = gmapFiles.find(asPath);
		if(it == gmapFiles.end() || it->second.mpData == NULL) return NULL;
		alSize = it->second.mlDataBytes;
		return it->second.mpData;
	}

	unsigned long PS3SmallFileSize(const std::string& asPath)
	{
		tSmallFileMap::const_iterator it = gmapFiles.find(asPath);
		if(it != gmapFiles.end()) return it->second.mlFileBytes;
		struct stat info;
		const cSmallFile file = { NULL, 0, stat(asPath.c_str(), &info) == 0 ? (uint32_t)info.st_size : 0 };
		gmapFiles[asPath] = file;
		return file.mlFileBytes;
	}
}

#endif
