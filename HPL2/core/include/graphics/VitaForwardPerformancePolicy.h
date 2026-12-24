/*
 * Copyright © 2026 HPL2-handyman contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef HPL_VITA_FORWARD_PERFORMANCE_POLICY_H
#define HPL_VITA_FORWARD_PERFORMANCE_POLICY_H

/*
 * Diagnostics builds may select one fixed internal 3D resolution at compile
 * time. Keep this deliberately narrower than a runtime graphics option: both
 * dimensions describe one validated Vita-aspect render target, while the
 * display and GUI remain at 960x544.
 */
#if defined(HPL2_VITA_FORWARD_SCENE_WIDTH) != \
	defined(HPL2_VITA_FORWARD_SCENE_HEIGHT)
#error HPL2_VITA_FORWARD_SCENE_WIDTH and HPL2_VITA_FORWARD_SCENE_HEIGHT must be defined together
#endif

#if defined(HPL2_PS3) && !defined(HPL2_VITA_FORWARD_SCENE_WIDTH)
/* PS3: the final composite scales the 3D scene to the display (720p or
   1080p, from the XMB setting). scene.cfg can choose another size. */
#define HPL2_VITA_FORWARD_SCENE_WIDTH 1024
#define HPL2_VITA_FORWARD_SCENE_HEIGHT 576
#endif

#if !defined(HPL2_VITA_FORWARD_SCENE_WIDTH)
/* Hardware-tested production baseline: 50% of 960x544 in each axis. */
#define HPL2_VITA_FORWARD_SCENE_WIDTH 480
#define HPL2_VITA_FORWARD_SCENE_HEIGHT 272
#endif

#if HPL2_VITA_FORWARD_SCENE_WIDTH <= 0 || \
	HPL2_VITA_FORWARD_SCENE_HEIGHT <= 0
#error Vita forward scene dimensions must be positive
#endif

#if defined(HPL2_PS3)
/* PS3 scene extents are checked against the 1280x720 display at runtime. */
#elif HPL2_VITA_FORWARD_SCENE_WIDTH > 960 || \
	HPL2_VITA_FORWARD_SCENE_HEIGHT > 544
#error Vita forward scene dimensions must not exceed the 960x544 display
#endif

/*
 * 960:544 reduces to 30:17. Integer diagnostic render targets may round the
 * ideal scaled height by at most half a pixel; this admits controlled A/B
 * extents such as 768x435 without allowing a visibly different aspect ratio.
 */
#if defined(HPL2_PS3)
#elif HPL2_VITA_FORWARD_SCENE_WIDTH * 17 > \
	HPL2_VITA_FORWARD_SCENE_HEIGHT * 30
#if HPL2_VITA_FORWARD_SCENE_WIDTH * 17 - \
	HPL2_VITA_FORWARD_SCENE_HEIGHT * 30 > 15
#error Vita forward scene dimensions must preserve the display aspect within half a pixel
#endif
#else
#if HPL2_VITA_FORWARD_SCENE_HEIGHT * 30 - \
	HPL2_VITA_FORWARD_SCENE_WIDTH * 17 > 15
#error Vita forward scene dimensions must preserve the display aspect within half a pixel
#endif
#endif

namespace hpl
{
	enum
	{
		kVitaForwardSceneWidth = HPL2_VITA_FORWARD_SCENE_WIDTH,
		kVitaForwardSceneHeight = HPL2_VITA_FORWARD_SCENE_HEIGHT,
		kVitaForwardBloomWidth =
			(HPL2_VITA_FORWARD_SCENE_WIDTH + 3) / 4,
		kVitaForwardBloomHeight =
			(HPL2_VITA_FORWARD_SCENE_HEIGHT + 3) / 4
	};

	/*
	 * The OLED/LCD scanout and all GUI rendering remain 960x544. Only the
	 * renderer-owned 3D scene targets are smaller and are bilinearly resolved by
	 * the final gamma/effects composite. Vita has one hardware target, so real
	 * hardware measurements select one fixed policy rather than exposing a set of
	 * independently unsafe switches. Physical-hardware testing selected 480x272
	 * as the production baseline; diagnostic builds may override it only as one
	 * compile-time width/height pair.
	 */
	struct cVitaForwardPerformanceSettings
	{
		cVitaForwardPerformanceSettings()
			: mlSceneWidth(kVitaForwardSceneWidth),
			  mlSceneHeight(kVitaForwardSceneHeight),
			  mlBloomWidth(kVitaForwardBloomWidth),
			  mlBloomHeight(kVitaForwardBloomHeight), mlMaximumLights(1),
			  mlTargetRenderFPS(30), mbNativeBloom(false),
			  mbNormalMaps(false), mbSpecularMaps(false),
			  mbAuthoredCubeReflections(false), mbSpotShadows(false),
			  mbSpotGobos(false)
		{
		}

		int mlSceneWidth;
		int mlSceneHeight;
		int mlBloomWidth;
		int mlBloomHeight;
		int mlMaximumLights;
		int mlTargetRenderFPS;
		bool mbNativeBloom;
		bool mbNormalMaps;
		bool mbSpecularMaps;
		bool mbAuthoredCubeReflections;
		bool mbSpotShadows;
		bool mbSpotGobos;
	};

#if defined(HPL2_PS3)
	/** Applies scene.cfg: 480, 576 or 720 lines. Anything else keeps the size. */
	void PS3SceneSize(int& alWidth, int& alHeight);
#endif

	inline cVitaForwardPerformanceSettings VitaForwardPerformanceSettings()
	{
		cVitaForwardPerformanceSettings settings;
#if defined(HPL2_PS3)
		/* The RSX has far more headroom than the Vita: four lights per
		 * object with normal and specular maps, bloom, and a 60 FPS target. */
		settings.mlMaximumLights = 4; // 2 measured no clear gain on hardware
		settings.mbNormalMaps = true;
		settings.mbSpecularMaps = true;
		settings.mbNativeBloom = true;
		settings.mlTargetRenderFPS = 60;
		PS3SceneSize(settings.mlSceneWidth, settings.mlSceneHeight);
#endif
		return settings;
	}

	/*
	 * Every solid fragment permutation gates its four light evaluations with
	 * uActiveLightCount. With the fixed one-light policy, slots one through three
	 * are therefore inactive for the entire frame and do not need to be cleared
	 * again for every object. Keep the old full-slot upload for any future
	 * multi-light policy so increasing the limit cannot silently inherit stale
	 * uniforms while that path is being tuned.
	 */
	inline int VitaForwardLightUniformWriteSlotCount(
		int alMaximumActiveLights, int alCompiledLightSlots)
	{
		if(alCompiledLightSlots <= 0) return 0;
		return alMaximumActiveLights == 1 ? 1 : alCompiledLightSlots;
	}
}

#endif // HPL_VITA_FORWARD_PERFORMANCE_POLICY_H
