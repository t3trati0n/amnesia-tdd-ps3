/*
 * Copyright © 2026 HPL2-handyman contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef HPL_VITA_GXM_FORWARD_SHADER_SOURCES_H
#define HPL_VITA_GXM_FORWARD_SHADER_SOURCES_H

#include "impl/VitaGxmForwardProgramPolicy.h"

#include <stddef.h>
#include <stdint.h>

namespace hpl
{
	/*
	 * Stable identity of one VitaShaRK compiler input. Captured/translated and
	 * directly authored programs use the same regression guard. Source sizes
	 * exclude the terminating NUL. FNV-1a is an identity check, not a security
	 * primitive.
	 */
	struct cVitaGxmForwardShaderSourceIdentity
	{
		size_t mlSourceSize;
		uint64_t mlFnv1a64;
	};

	/*
	 * Process-lifetime view of a complete, NUL-terminated Cg program. mpSource
	 * is textual compiler input; the catalog never contains compiled GXP data.
	 */
	struct cVitaGxmForwardShaderSourceView
	{
		cVitaGxmForwardShaderSourceView()
			: mpSource(NULL), mlSourceSize(0), mlExpectedFnv1a64(0)
		{
		}

		const char *mpSource;
		size_t mlSourceSize;
		uint64_t mlExpectedFnv1a64;
	};

	/* Return false and clear aView when either enum value is invalid. */
	bool VitaGxmGetForwardShaderSource(
		eVitaGxmForwardProgram aProgram, eVitaGxmForwardStage aStage,
		cVitaGxmForwardShaderSourceView& aView);

	const cVitaGxmForwardShaderSourceIdentity *
		VitaGxmGetForwardShaderSourceIdentity(
			eVitaGxmForwardProgram aProgram, eVitaGxmForwardStage aStage);

	uint64_t VitaGxmForwardShaderSourceFnv1a64(
		const char *apSource, size_t alSourceSize);

#if defined(HPL2_PS3)
	/* PS3: the solid fragment program specialized for exactly alLights
	 * (0..4) direct lights, with or without normal/specular maps. The light
	 * count and map branches are removed statically, since RSX would pay for
	 * every flattened branch. Returns false (empty source) on failure. The
	 * matching vertex program is the ordinary solid vertex program. */
	static const int kPs3SolidVariantLights = 5;
	/** Hand-written solid programs without run-time switches: lights 0-4, maps
	 * (0 none, 1 normal, 2 specular), spot cones (0/1) and aux map use
	 * (0 none, 1 alpha test, 2 illumination, 3 lit decal, which has no maps). Same picture as the
	 * programs below for about a fifth of its instructions. */
	/** The same for the other passes; the variants are described in the
	 * source. Returns false for a variant that does not exist. */
	enum ePs3FastEffect
	{
		ePs3FastEffect_Translucent,	// blend mode 1-5, +8 with fog, +16 soft
		ePs3FastEffect_Composite,	// gamma curve segment 0-4
		ePs3FastEffect_SceneEffects,	// 1 distortion, 2 radial blur, 4 sepia, 8 gamma, 16 bloom, 32 smooth edges
		ePs3FastEffect_ImageTrail,	// 1 distortion
		ePs3FastEffect_Water,		// 1 fog, 2 reflection
		ePs3FastEffect_Occlusion,	// 0 find the corners, 1 darken them, 2 copy the depth
		ePs3FastEffect_Count
	};
	static const int kPs3FastEffectVariants = 64;
	bool VitaGxmGetPs3FastEffectSource(int alEffect, int alVariant,
		const char **appSource, size_t *aplSize);
	bool VitaGxmGetPs3FastSolidSource(int alLights, int alMaps, int alSpot,
		int alKind, const char **appSource, size_t *aplSize);
	bool VitaGxmGetPs3SolidVariantSource(int alLights, bool abMaps,
		const char **appSource, size_t *aplSize);
#endif
}

#endif // HPL_VITA_GXM_FORWARD_SHADER_SOURCES_H
