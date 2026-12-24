/*
 * Copyright © 2026 HPL2-handyman contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef HPL_RSX_SHADER_CATALOG_H
#define HPL_RSX_SHADER_CATALOG_H

#include <stddef.h>
#include <stdint.h>

namespace hpl
{
	// One offline-compiled RSX program (cgcomp output: an rsxVertexProgram or
	// rsxFragmentProgram image). The table is generated at build time by
	// ps3/tools/gen_rsx_shaders.sh; PS3 has no on-device shader compiler.
	struct cRSXShaderCatalogEntry
	{
		const char* mpName;
		bool mbFragment;
		uint64_t mlSourceHash;   // FNV-1a 64 of the Cg source, 0 for named programs
		const unsigned char* mpData;
		size_t mlSize;
	};

	extern const cRSXShaderCatalogEntry gvRSXShaderCatalog[];
	extern const unsigned int glRSXShaderCatalogCount;

	inline const cRSXShaderCatalogEntry* RSXFindShaderBySourceHash(uint64_t alHash, bool abFragment)
	{
		for(unsigned int i = 0; i < glRSXShaderCatalogCount; ++i)
			if(gvRSXShaderCatalog[i].mlSourceHash == alHash &&
				gvRSXShaderCatalog[i].mbFragment == abFragment)
				return &gvRSXShaderCatalog[i];
		return NULL;
	}

	inline const cRSXShaderCatalogEntry* RSXFindShaderByName(const char* apName)
	{
		for(unsigned int i = 0; i < glRSXShaderCatalogCount; ++i)
		{
			const char* a = gvRSXShaderCatalog[i].mpName;
			const char* b = apName;
			while(*a && *a == *b) { ++a; ++b; }
			if(*a == 0 && *b == 0) return &gvRSXShaderCatalog[i];
		}
		return NULL;
	}
}

#endif
