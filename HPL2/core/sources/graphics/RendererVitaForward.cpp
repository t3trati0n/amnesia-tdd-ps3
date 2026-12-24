/*
 * Copyright © 2026 HPL2-handyman contributors
 *
 * This file is part of Amnesia: The Dark Descent.
 *
 * Amnesia: The Dark Descent is free software: you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or (at your
 * option) any later version.
 */

#include "graphics/RendererVitaForward.h"

#include "graphics/GPUProgram.h"
#include "graphics/GPUShader.h"
#include "graphics/FrameBuffer.h"
#include "graphics/Graphics.h"
#include "graphics/LowLevelGraphics.h"
#include "graphics/Material.h"
#include "graphics/MaterialType.h"
#include "graphics/MaterialType_BasicSolid.h"
#include "graphics/MaterialType_BasicTranslucent.h"
#include "graphics/MaterialType_Water.h"
#include "graphics/PostEffect_ImageTrail.h"
#include "graphics/RenderList.h"
#include "graphics/Renderable.h"
#include "graphics/Texture.h"
#include "graphics/VitaForwardDecalPolicy.h"
#include "graphics/VitaForwardShadowPolicy.h"
#include "graphics/VertexBuffer.h"
#include "impl/VitaGxmForwardProgramPolicy.h"

#if defined(HPL2_VITA)
#include "impl/LowLevelGraphicsVitaGxm.h"
#include "impl/TextureVitaGxm.h"
#include "impl/VitaGxmForwardShaderSources.h"
#elif defined(HPL2_FORWARD_RENDERER)
#include "impl/VitaGxmForwardShaderSources.h"
#endif

#include "math/BoundingVolume.h"
#include "math/Frustum.h"
#include "math/Math.h"

#include "scene/BillBoard.h"
#include "scene/Light.h"
#include "scene/LightBox.h"
#include "scene/LightSpot.h"
#include "scene/ParticleEmitter.h"
#include "scene/RenderableContainer.h"
#include "scene/World.h"

#include "system/LowLevelSystem.h"
#include "system/MemoryManager.h"
#include "system/String.h"

#if defined(HPL2_PS3)
#include "impl/RSXDevice.h"
#define PS3_RPROF(name) cPS3ProfScope ps3RProf_##__LINE__(name)
#include "../../../../ps3/runtime/ps3_spu_lightsel.h"
#include <malloc.h>
#else
#define PS3_RPROF(name)
#endif
#include <algorithm>
#include <set>
#include <cmath>

#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
#include <psp2/kernel/threadmgr/thread.h>
#endif

namespace hpl {

	namespace
	{
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		unsigned int VitaForwardElapsedUs(SceUInt64 alStart)
		{
			const SceUInt64 end = sceKernelGetSystemTimeWide();
			const SceUInt64 elapsed = end >= alStart ? end - alStart : 0;
			return elapsed > 0xFFFFFFFFull
				? 0xFFFFFFFFu : static_cast<unsigned int>(elapsed);
		}

		unsigned int VitaForwardLapUs(SceUInt64& alStart)
		{
			const SceUInt64 end = sceKernelGetSystemTimeWide();
			const SceUInt64 elapsed = end >= alStart ? end - alStart : 0;
			alStart = end;
			return elapsed > 0xFFFFFFFFull
				? 0xFFFFFFFFu : static_cast<unsigned int>(elapsed);
		}
#endif

		float MaxLightChannel(const cColor& aColor)
		{
			return cMath::Max(aColor.r, cMath::Max(aColor.g, aColor.b));
		}

		float LightSelectionIntensity(iLight *apLight)
		{
			float fIntensity = MaxLightChannel(apLight->GetDiffuseColor());
			if(apLight->GetFlickerActive())
			{
				fIntensity = cMath::Max(fIntensity,
					MaxLightChannel(apLight->GetFlickerOnColor()));
				fIntensity = cMath::Max(fIntensity,
					MaxLightChannel(apLight->GetFlickerOffColor()));
			}
			return fIntensity;
		}

		float LightPotentialIntensity(iLight *apLight)
		{
			float fIntensity = LightSelectionIntensity(apLight);
			if(!apLight->GetFlickerActive() && apLight->IsFading())
			{
				fIntensity = cMath::Max(fIntensity,
					MaxLightChannel(apLight->GetDestColor()));
			}
			return fIntensity;
		}

		float LightSelectionRadius(iLight *apLight)
		{
			float fRadius = apLight->GetRadius();
			if(apLight->GetFlickerActive())
			{
				fRadius = cMath::Max(fRadius, apLight->GetFlickerOnRadius());
				fRadius = cMath::Max(fRadius, apLight->GetFlickerOffRadius());
			}
			return fRadius;
		}

		float LightPotentialRadius(iLight *apLight)
		{
			float fRadius = LightSelectionRadius(apLight);
			if(!apLight->GetFlickerActive() && apLight->IsFading())
				fRadius = cMath::Max(fRadius, apLight->GetDestRadius());
			return fRadius;
		}

		float LightRadialAttenuation(iLight *apLight, float afRadiusRatio)
		{
			const float fSquaredRadiusRatio = afRadiusRatio * afRadiusRatio;
#if defined(HPL2_VITA) || defined(HPL2_FORWARD_RENDERER)
			return VitaForwardEvaluateFalloff(apLight->GetVitaFalloffMode(),
				fSquaredRadiusRatio);
#else
			(void)apLight;
			return cMath::Max(1.0f - fSquaredRadiusRatio, 0.0f);
#endif
		}

		float LightBoundsAttenuation(iLight *apLight,
			cBoundingVolume *apObjectBounds, float afRadius)
		{
			if(afRadius <= 0.0001f) return 0.0f;

			const cVector3f& vLightPosition = apLight->GetWorldPosition();
			const cVector3f& vObjectMin = apObjectBounds->GetMin();
			const cVector3f& vObjectMax = apObjectBounds->GetMax();
			const cVector3f& vObjectCenter = apObjectBounds->GetWorldCenter();
			const cVector3f vClosestPoint(
				cMath::Clamp(vLightPosition.x, vObjectMin.x, vObjectMax.x),
				cMath::Clamp(vLightPosition.y, vObjectMin.y, vObjectMax.y),
				cMath::Clamp(vLightPosition.z, vObjectMin.z, vObjectMax.z));

			const float fCenterRatio = cMath::Vector3Dist(vLightPosition,
				vObjectCenter) / afRadius;
			const float fClosestRatio = cMath::Vector3Dist(vLightPosition,
				vClosestPoint) / afRadius;
			const float fCenterAttenuation = LightRadialAttenuation(apLight,
				fCenterRatio);
			const float fClosestAttenuation = LightRadialAttenuation(apLight,
				fClosestRatio);
			// A fixed center sample differentiates lights inside a large AABB while
			// the nearest-surface term keeps edge-local torches useful. Neither term
			// depends on camera position or orientation.
			return fCenterAttenuation * 0.35f +
				fClosestAttenuation * 0.65f;
		}

		float LightCenterAttenuation(iLight *apLight,
			cBoundingVolume *apObjectBounds, float afRadius)
		{
			if(afRadius <= 0.0001f) return 0.0f;
			const float fRatio = cMath::Vector3Dist(apLight->GetWorldPosition(),
				apObjectBounds->GetWorldCenter()) / afRadius;
			return LightRadialAttenuation(apLight, fRatio);
		}

		bool PointEnvelopeIntersects(iLight *apLight,
			cBoundingVolume *apObjectBounds, float afRadius)
		{
			if(afRadius <= 0.0001f) return false;
			const cVector3f& vPosition = apLight->GetWorldPosition();
			const cVector3f& vMin = apObjectBounds->GetMin();
			const cVector3f& vMax = apObjectBounds->GetMax();
			const float fX = vPosition.x -
				cMath::Clamp(vPosition.x, vMin.x, vMax.x);
			const float fY = vPosition.y -
				cMath::Clamp(vPosition.y, vMin.y, vMax.y);
			const float fZ = vPosition.z -
				cMath::Clamp(vPosition.z, vMin.z, vMax.z);
			return fX * fX + fY * fY + fZ * fZ <= afRadius * afRadius;
		}

		bool BuildSpotSelectionEnvelopeFrustum(cLightSpot *apLight,
			float afRadius, cFrustum& aEnvelopeFrustum)
		{
			const float fNear = apLight->GetNearClipPlane();
			const float fAspect = apLight->GetAspect();
			if(afRadius <= fNear || fNear <= 0.0001f ||
				fAspect <= 0.0001f)
				return false;

			const float fTop = tan(apLight->GetFOV() * 0.5f) * fNear;
			const float fBottom = -fTop;
			const float fRight = fAspect * fTop;
			const float fLeft = -fRight;
			if(cMath::Abs(fRight - fLeft) <= 0.0001f ||
				cMath::Abs(fTop - fBottom) <= 0.0001f)
				return false;

			const float fA = (2.0f * fNear) / (fRight - fLeft);
			const float fB = (2.0f * fNear) / (fTop - fBottom);
			const float fC = -(2.0f * afRadius * fNear) /
				(afRadius - fNear);
			const float fZ = -(afRadius + fNear) /
				(afRadius - fNear);
			const cMatrixf mtxProjection(
				fA, 0, 0, 0,
				0, fB, 0, 0,
				0, 0, fZ, fC,
				0, 0, -1.0f, 0);
			const cMatrixf mtxView = cMath::MatrixInverse(
				apLight->GetWorldMatrix());
			aEnvelopeFrustum.SetupPerspectiveProj(mtxProjection, mtxView,
				afRadius, fNear, apLight->GetFOV(), fAspect,
				apLight->GetWorldPosition(), false);
			return true;
		}

		bool SpotEnvelopeIntersects(cLightSpot *apLight,
			cBoundingVolume *apObjectBounds, float afRadius)
		{
			cFrustum envelopeFrustum;
			if(!BuildSpotSelectionEnvelopeFrustum(apLight, afRadius,
				envelopeFrustum))
				return false;
			return envelopeFrustum.CollideBoundingVolume(apObjectBounds) !=
				eCollision_Outside;
		}

		bool LightSelectionIntersects(iLight *apLight,
			iRenderable *apObject, cFrustum *apCachedSpotEnvelope,
			bool abCachedSpotEnvelopePrepared,
			float afCachedSpotEnvelopeRadius)
		{
			cBoundingVolume *pBounds = apObject->GetBoundingVolume();
			const float fEnvelopeRadius = LightSelectionRadius(apLight);
			if(apLight->GetLightType() == eLightType_Point)
				return PointEnvelopeIntersects(apLight, pBounds,
					fEnvelopeRadius);
			if(apLight->GetLightType() == eLightType_Spot)
			{
				if(!VitaForwardSpotSelectionNeedsExpandedFrustum(
					fEnvelopeRadius, apLight->GetRadius()))
					return apLight->CheckObjectIntersection(apObject);
				if(abCachedSpotEnvelopePrepared &&
					fEnvelopeRadius == afCachedSpotEnvelopeRadius)
				{
					return apCachedSpotEnvelope != NULL &&
						apCachedSpotEnvelope->CollideBoundingVolume(pBounds) !=
							eCollision_Outside;
				}
				return SpotEnvelopeIntersects(
					static_cast<cLightSpot*>(apLight), pBounds,
					fEnvelopeRadius);
			}
			return false;
		}

#if defined(HPL2_PS3)
		// Name lookups ran three string compares per light candidate per object
		// (hundreds of objects a frame on the PPU). Memoise per light for the
		// frame; BuildFrameLightLists bumps the frame so a recycled pointer
		// never keeps another light's priority.
		unsigned int glPs3PriorityFrame = 1;
		struct cPs3PriorityMemo { iLight *mpLight; unsigned int mlFrame; int mlValue; };
		cPs3PriorityMemo gvPs3PriorityMemo[256];
		int GameplayLightPriorityUncached(iLight *apLight);

		// SPU light selection (ps3/spu/lightsel_spu.c): point-light candidates
		// and scores for every solid object, computed while the PPU renders
		// the shadow map. Spot lights keep their PPU frustum tests.
		ls_light_t *gpLsLights = NULL;
		ls_object_t *gpLsObjects = NULL;
		ls_result_t *gpLsResults = NULL;
		size_t glLsCapacity = 0;
		std::vector<iRenderable*> gvLsObjectPtrs;
		std::vector<cVitaForwardLightBroadPhaseEntry> gvLsLightEntries;
		std::vector<cVitaForwardLightBroadPhaseEntry> gvLsSpotEntries;
		bool gbLsPending = false;
		bool gbLsValid = false;
		size_t glLsCursor = 0;
		// Object pointer -> result index (open addressing, rebuilt each frame).
		std::vector<iRenderable*> gvLsHashKeys;
		std::vector<unsigned int> gvLsHashValues;
		size_t glLsHashMask = 0;
		inline size_t Ps3LsHash(iRenderable *apObject)
		{
			size_t h = reinterpret_cast<size_t>(apObject) >> 4;
			return (h ^ (h >> 11)) * 2654435761u;
		}

		const ls_result_t* Ps3LsFind(iRenderable *apObject)
		{
			if(gbLsPending)
			{
				cPS3ProfScope oProf("      solids: spu light wait");
				gbLsValid = ps3_lightsel_wait() != 0;
				gbLsPending = false;
			}
			if(!gbLsValid || gvLsHashKeys.empty()) return NULL;
			for(size_t h = Ps3LsHash(apObject) & glLsHashMask; ;
				h = (h + 1) & glLsHashMask)
			{
				iRenderable *pKey = gvLsHashKeys[h];
				if(pKey == apObject) return &gpLsResults[gvLsHashValues[h]];
				if(pKey == NULL) return NULL;
			}
		}

		struct cPs3StableOrderLess
		{
			template<class T> bool operator()(const T& a, const T& b) const
			{ return a.mlStableOrder < b.mlStableOrder; }
		};
		int GameplayLightPriority(iLight *apLight)
		{
			if(apLight == NULL) return 0;
			const size_t lSlot = (reinterpret_cast<size_t>(apLight) >> 4) & 255;
			cPs3PriorityMemo& memo = gvPs3PriorityMemo[lSlot];
			if(memo.mpLight == apLight && memo.mlFrame == glPs3PriorityFrame)
				return memo.mlValue;
			memo.mpLight = apLight;
			memo.mlFrame = glPs3PriorityFrame;
			memo.mlValue = GameplayLightPriorityUncached(apLight);
			return memo.mlValue;
		}
		int GameplayLightPriorityUncached(iLight *apLight)
#else
		int GameplayLightPriority(iLight *apLight)
#endif
		{
			if(apLight == NULL) return 0;
			const tString& sName = apLight->GetName();
			// Desktop/Android shade every intersecting deferred light. Vita has four
			// forward slots, so preserve the camera-attached gameplay lights
			// before ranking authored room lights by strength. Otherwise their
			// authored fades stay invisible until they overtake slot four, which
			// presents as a delayed, abrupt lighting update. Dropping the darkness
			// helper also removes the game's intended minimum light in black rooms.
			// The retail visual lantern is PlayerHands_PointLight_1; PlayerLantern is
			// normally a near-zero-radius gameplay helper but can be made visible by
			// custom data. Both must enter immediately rather than waiting for their
			// authored fades to overtake an unrelated room light.
			if(sName == "PlayerLantern") return 3;
			if(sName == "PlayerHands_PointLight_1") return 2;
			if(sName == "PlayerDarknessAmbient") return 1;
			return 0;
		}

		cVitaForwardStaticLightState BuildStaticLightState(iLight *apLight,
			unsigned int alAuthoredOrder)
		{
			cVitaForwardStaticLightState state;
			state.mpStableId = apLight;
			state.mlUniqueId = apLight->GetUniqueID();
			state.mlType = static_cast<int>(apLight->GetLightType());
			state.mlAuthoredOrder = alAuthoredOrder;
			state.mlGameplayPriority = GameplayLightPriority(apLight);
			state.mfSelectionRadius = LightSelectionRadius(apLight);
			state.mfSelectionIntensity = LightSelectionIntensity(apLight);
			state.mfPotentialRadius = LightPotentialRadius(apLight);
			state.mfPotentialIntensity = LightPotentialIntensity(apLight);
			const cVector3f& position = apLight->GetWorldPosition();
			state.mvPosition[0] = position.x;
			state.mvPosition[1] = position.y;
			state.mvPosition[2] = position.z;
			const cMatrixf& worldMatrix = apLight->GetWorldMatrix();
			for(unsigned int i = 0; i < 16; ++i)
				state.mvWorldMatrix[i] = worldMatrix.v[i];
#if defined(HPL2_VITA) || defined(HPL2_FORWARD_RENDERER)
			state.mlFalloffMode = static_cast<int>(apLight->GetVitaFalloffMode());
#endif
			if(apLight->GetLightType() == eLightType_Spot)
			{
				cLightSpot *pSpot = static_cast<cLightSpot*>(apLight);
				state.mlSpotUsesExpandedEnvelope =
					VitaForwardSpotSelectionNeedsExpandedFrustum(
						state.mfSelectionRadius, apLight->GetRadius()) ? 1 : 0;
				state.mfSpotFov = pSpot->GetFOV();
				state.mfSpotAspect = pSpot->GetAspect();
				state.mfSpotNear = pSpot->GetNearClipPlane();
			}
			else if(apLight->GetLightType() == eLightType_Box)
			{
				cLightBox *pBox = static_cast<cLightBox*>(apLight);
				state.mlBoxPriority = pBox->GetBoxLightPrio();
				const cVector3f& size = pBox->GetSize();
				state.mvBoxSize[0] = size.x;
				state.mvBoxSize[1] = size.y;
				state.mvBoxSize[2] = size.z;
			}
			return state;
		}

		cVitaForwardObjectBoundsState BuildObjectBoundsState(
			cBoundingVolume *apBounds)
		{
			cVitaForwardObjectBoundsState state;
			const cVector3f& minimum = apBounds->GetMin();
			const cVector3f& maximum = apBounds->GetMax();
			const cVector3f center = apBounds->GetWorldCenter();
			state.mfMinX = minimum.x;
			state.mfMaxX = maximum.x;
			state.mfMinY = minimum.y;
			state.mfMaxY = maximum.y;
			state.mfMinZ = minimum.z;
			state.mfMaxZ = maximum.z;
			state.mfCenterX = center.x;
			state.mfCenterY = center.y;
			state.mfCenterZ = center.z;
			return state;
		}
	}

	//////////////////////////////////////////////////////////////////////////
	// PROGRAM VARIABLE STRUCTS
	//////////////////////////////////////////////////////////////////////////

	cRendererVitaForward::cForwardProgramVars::cForwardProgramVars()
		: mlHasDiffuse(-1), mlHasNormal(-1), mlHasSpecular(-1),
		  mlAuxMode(-1), mlIlluminationAmount(-1),
		  mlCoverage(-1),
		  mlEmissionOnly(-1), mlUvMatrix(-1), mlBoxAmbient(-1),
		  mlFogEnabled(-1), mlFogStartLength(-1), mlFogColor(-1),
		  mlFogFalloff(-1), mlInverseGamma(-1), mlLightFalloffModes(-1),
		  mlActiveLightCount(-1)
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		  , mlShadowActive(-1), mlShadowLightIndex(-1),
		  mlShadowViewProjection(-1)
#endif
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
		  , mlHasCubeMap(-1), mlHasCubeMapAlpha(-1),
		  mlFresnelBiasPower(-1), mlInverseViewRotation(-1)
#endif
	{
		for(int i = 0; i < kMaxForwardLights; ++i)
		{
			mlLightPositionRadius[i] = -1;
			mlLightColor[i] = -1;
			mlLightDirectionCone[i] = -1;
		}
	}

	cRendererVitaForward::cTransProgramVars::cTransProgramVars()
		: mlHasDiffuse(-1), mlAlpha(-1), mlBlendMode(-1), mlCoverage(-1),
		  mlFogEnabled(-1), mlFogStartLength(-1), mlFogColor(-1),
		  mlFogFalloff(-1), mlInverseGamma(-1)
	{
	}

	cRendererVitaForward::cSkyBoxProgramVars::cSkyBoxProgramVars()
		: mlColor(-1), mlInverseGamma(-1)
	{
	}

	cRendererVitaForward::cBloomThresholdProgramVars::
		cBloomThresholdProgramVars()
		: mlSourceTexel(-1)
	{
	}

	cRendererVitaForward::cBloomBlurProgramVars::cBloomBlurProgramVars()
		: mlTexelStep(-1)
	{
	}

	cRendererVitaForward::cSceneCompositeProgramVars::
		cSceneCompositeProgramVars()
		: mlInverseGamma(-1)
	{
	}

	cRendererVitaForward::cSceneEffectsCompositeProgramVars::
		cSceneEffectsCompositeProgramVars()
		: mlInverseGamma(-1), mlSceneTexel(-1),
		  mlDistortionTimeBlend(-1), mlDistortionAlpha(-1),
		  mlRadialBlur(-1), mlSepiaAmount(-1)
	{
	}

	cRendererVitaForward::cImageTrailAccumProgramVars::
		cImageTrailAccumProgramVars()
		: mlSceneTexel(-1),
		  mlDistortionTimeBlend(-1), mlDistortionAlpha(-1),
		  mlSourceAlpha(-1)
	{
	}

#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
	cRendererVitaForward::cShadowProgramVars::cShadowProgramVars()
		: mlHasAlpha(-1), mlCoverage(-1), mlUvMatrix(-1)
	{
	}
#endif

	cRendererVitaForward::cSelectedLight::cSelectedLight()
		: mpLight(NULL), mlGameplayPriority(0), mfScore(0.0f),
		  mlStableOrder(0)
	{
	}

	//////////////////////////////////////////////////////////////////////////
	// CONSTRUCTION
	//////////////////////////////////////////////////////////////////////////

	cRendererVitaForward::cRendererVitaForward(cGraphics *apGraphics,
		cResources *apResources)
		: iRenderer("VitaForward", apGraphics, apResources, 0),
		  mpForwardProgram(NULL), mpForwardVertexShader(NULL),
		  mpForwardFragmentShader(NULL),
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		  mpForwardFastLightMathProgram(NULL),
		  mpForwardFastLightMathVertexShader(NULL),
		  mpForwardFastLightMathFragmentShader(NULL),
#endif
		  mpForwardSharedDiffuseAlphaProgram(NULL),
		  mpForwardSharedDiffuseAlphaVertexShader(NULL),
		  mpForwardSharedDiffuseAlphaFragmentShader(NULL),
		  mpLitDecalProgram(NULL),
		  mpLitDecalVertexShader(NULL), mpLitDecalFragmentShader(NULL),
		  mpActiveForwardProgram(NULL),
		  mpActiveForwardVars(NULL), mpTransProgram(NULL),
		  mpTransVertexShader(NULL), mpTransFragmentShader(NULL),
		  mpTransAddProgram(NULL), mpTransAddVertexShader(NULL),
		  mpTransAddFragmentShader(NULL),
		  mpSkyBoxProgram(NULL), mpSkyBoxVertexShader(NULL),
		  mpSkyBoxFragmentShader(NULL),
		  mpBloomThresholdProgram(NULL),
		  mpBloomThresholdVertexShader(NULL),
		  mpBloomThresholdFragmentShader(NULL), mpBloomBlurProgram(NULL),
		  mpBloomBlurVertexShader(NULL), mpBloomBlurFragmentShader(NULL),
		  mpSceneCompositeProgram(NULL),
		  mpSceneCompositeVertexShader(NULL),
		  mpSceneCompositeFragmentShader(NULL),
		  mpSceneEffectsCompositeProgram(NULL),
		  mpSceneEffectsCompositeVertexShader(NULL),
		  mpSceneEffectsCompositeFragmentShader(NULL),
		  mpImageTrailAccumProgram(NULL),
		  mpImageTrailAccumVertexShader(NULL),
		  mpImageTrailAccumFragmentShader(NULL),
		  mpInsanityZoomMap(NULL), mpSepiaColorMap(NULL),
		  mfInsanityTime(0.0f),
		  mfInsanityAnimationBlend(0.0f), mfInsanityWaveAlpha(0.0f),
		  mfInsanityZoomAlpha(0.0f), mfRadialBlurSize(0.0f),
		  mfRadialBlurStartDistance(0.0f), mfSepiaAmount(0.0f),
		  mfImageTrailAmount(0.0f), mfImageTrailPendingFrameTime(0.0f),
		  mbImageTrailHistoryNeedsClear(true),
		  mpImageTrailWorld(NULL),
#if defined(HPL2_PS3)
		  mvPs3Shadows(), mpPs3ShadowColor(NULL), mpPs3ShadowWorld(NULL),
		  mlPs3HaloSet(0),
		  mpPs3ShadowProgram(NULL), mpPs3ShadowVertexShader(NULL),
		  mpPs3ShadowFragmentShader(NULL), mlPs3ShadowState(0), mlPs3ShadowDraws(0),
		  mpPs3AaTexture(NULL), mlPs3AaFrame(-10), mbPs3AaGamma(false),
		  mpPs3DepthTexture(NULL), mlPs3DepthFrame(-1),
		  mpPs3AoColor(NULL), mpPs3AoFrameBuffer(NULL), mbPs3AoTried(false),
		  mpPs3BehindWater(NULL), mlPs3BehindWaterFrame(-1),
#endif
		  mpSceneColorTexture(NULL),
		  mpSceneFrameBuffer(NULL), mpSceneDepthBuffer(NULL),
		  mpScenePostQuad(NULL), mbScenePostResourcesReady(false),
		  mbScenePostFrameActive(false), mbLoggedScenePostFailure(false),
		  mbLoggedInternalEffectsResolveFailure(false),
		  mbSkipImageTrailAccumulationThisFrame(false),
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		  mbTranslucentRenderingEnabledForDiagnostics(true),
		  mbDirectLightEvaluationEnabledForDiagnostics(true),
		  mbFastLightMathEnabledForDiagnostics(false),
		  mbSelectiveLodEnabledForDiagnostics(false),
		  mbCompositeGammaEnabledForDiagnostics(true),
		  mbCompositeProbeEnabledForDiagnostics(false),
		  mbLastCompositeActiveForDiagnostics(false),
		  mbLastEffectsCompositeForDiagnostics(false),
		  mbLastInternalEffectsResolveForDiagnostics(false),
		  mlLastCompositePreFenceUsForDiagnostics(0),
		  mlLastCompositeFenceUsForDiagnostics(0),
		  mlLastSuppressedTranslucentObjectCount(0),
		  mlLastDirectLightObjectCount(0),
		  mlLastSuppressedDirectLightObjectCount(0),
		  mlLastFastLightMathObjectCount(0),
		  mlLastSelectiveLodDecalCandidateCount(0),
		  mlLastSelectiveLodDecalFadedCount(0),
		  mlLastSelectiveLodDecalCulledCount(0),
		  mlLastSelectiveLodParticleCandidateCount(0),
		  mlLastSelectiveLodParticleFadedCount(0),
		  mlLastSelectiveLodParticleCulledCount(0),
		  mlLastSelectiveLodPruneFrame(-1000),
#endif
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		  mpForwardShadowProgram(NULL), mpForwardShadowVertexShader(NULL),
		  mpForwardShadowFragmentShader(NULL),
		  mpForwardShadowGoboProgram(NULL),
		  mpForwardShadowGoboVertexShader(NULL),
		  mpForwardShadowGoboFragmentShader(NULL),
		  mpLitDecalShadowProgram(NULL), mpLitDecalShadowVertexShader(NULL),
		  mpLitDecalShadowFragmentShader(NULL),
		  mpLitDecalShadowGoboProgram(NULL),
		  mpLitDecalShadowGoboVertexShader(NULL),
		  mpLitDecalShadowGoboFragmentShader(NULL), mpShadowProgram(NULL),
		  mpShadowVertexShader(NULL), mpShadowFragmentShader(NULL),
		  mpShadowColorTexture(NULL), mpShadowFrameBuffer(NULL),
		  mpShadowDepthBuffer(NULL), mpFrameShadowLight(NULL),
		  mpShadowWorld(NULL), mlLastShadowRenderFrame(-1000),
		  mlShadowTransitionStartFrame(-1),
		  mbShadowResourcesReady(false), mbFrameShadowReady(false),
		  mbShadowRefreshWonPreviousImageTrailFrame(false),
#endif
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
		  mpForwardCubeProgram(NULL), mpForwardCubeVertexShader(NULL),
		  mpForwardCubeFragmentShader(NULL),
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		  mpForwardShadowCubeProgram(NULL),
		  mpForwardShadowCubeVertexShader(NULL),
		  mpForwardShadowCubeFragmentShader(NULL),
#endif
		  mbCubeReflectionReady(false),
#endif
		  mpLightSlotWorld(NULL), mlLastLightSlotPruneFrame(-1000),
		  mlFrameLightUploadGeneration(0), mlStaticLightRevision(0),
		  mbForwardProgramReady(false), mbTransProgramReady(false),
		  mbSkyBoxProgramReady(false),
		  mbLoggedFallback(false), mbLoggedUnsupportedMaterials(false),
		  mbLoggedFirstVisibleScene(false),
		  mlLastRenderListSetupUs(0), mlLastLightListBuildUs(0),
		  mlLastSolidPassUs(0), mlLastSolidMaterialUs(0),
		  mlLastSolidLightSelectionUs(0), mlLastSolidProgramChoiceUs(0),
		  mlLastSolidSetupUs(0), mlLastSolidLightUploadUs(0),
		  mlLastSolidDrawUs(0), mlLastSolidEmissionUs(0),
		  mlLastDecalPassUs(0),
		  mlLastTranslucentPassUs(0), mlLastPostProcessUs(0),
		  mlLastSolidObjectCount(0), mlLastTranslucentObjectCount(0),
		  mlLastVisibleLightCount(0),
		  mPerformanceSettings(VitaForwardPerformanceSettings())
	{
#if defined(HPL2_PS3)
		for(int l = 0; l < 5; ++l)
			for(int m = 0; m < 2; ++m)
			{
				mvPs3SolidProgram[l][m] = NULL;
				mvPs3SolidVertexShader[l][m] = NULL;
				mvPs3SolidFragmentShader[l][m] = NULL;
			}
		mbPs3GammaResolved = false;
		mbPs3BloomReady = false;
#endif
		mpInsanityAmpMap[0] = NULL;
		mpInsanityAmpMap[1] = NULL;
		mpBloomTextures[0] = NULL;
		mpBloomTextures[1] = NULL;
		mpBloomFrameBuffers[0] = NULL;
		mpBloomFrameBuffers[1] = NULL;
		mpImageTrailHistoryTexture = NULL;
		mpImageTrailHistoryFrameBuffer = NULL;
		mpSceneEffectsResolveTexture = NULL;
		mpSceneEffectsResolveFrameBuffer = NULL;
		m_mtxParticleInverseView = cMatrixf::Identity;
		m_mtxParticleIdentity = cMatrixf::Identity;
		mbParticleInverseViewReady = false;
		mpActiveForwardProgram = mpForwardProgram;
		mpActiveForwardVars = &mForwardVars;
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		mShadowCache.mpTempDiffTexture = NULL;
		mShadowCache.mpTexture = NULL;
		mShadowCache.mpBuffer = NULL;
		mShadowCache.mlFrameCount = -1;
		mtxCapturedShadowViewProjection = cMatrixf::Identity;
#endif
		mbSetFrameBufferAtBeginRendering = true;
		// BeginScenePostProcess selects and clears the real first target. Clearing
		// here would draw two full-screen 960x544 clear passes before immediately
		// replacing that display scene with the smaller scene-color target.
		mbClearFrameBufferAtBeginRendering = false;
		mbSetupOcclusionPlaneForFog = false;
	}

	cRendererVitaForward::~cRendererVitaForward()
	{
	}

	//////////////////////////////////////////////////////////////////////////
	// PUBLIC METHODS
	//////////////////////////////////////////////////////////////////////////

	bool cRendererVitaForward::LoadData()
	{
		CreatePrograms();
#if defined(HPL2_VITA)
		/* All runtime-Cg consumers are startup catalog programs. */
		static_cast<cLowLevelGraphicsVitaGxm *>(mpLowLevelGraphics)->
			FinalizeShaderCatalogStartup();
#endif
		mbForwardProgramReady = mpForwardProgram != NULL;
		mbTransProgramReady = mpTransProgram != NULL;
		mbSkyBoxProgramReady = mpSkyBoxProgram != NULL;
		mbScenePostResourcesReady =
			mpSceneCompositeProgram != NULL &&
			(!mPerformanceSettings.mbNativeBloom ||
				(mpBloomThresholdProgram != NULL && mpBloomBlurProgram != NULL)) &&
			CreateScenePostResources();

		if(!mbForwardProgramReady)
		{
			Warning("Vita forward shader unavailable; using visible unlit fallback. "
				"Save hpl.log and the preceding shader diagnostics.\n");
		}
		if(mpLitDecalProgram == NULL)
		{
			Warning("Vita lit-decal shader unavailable; decals will use the "
				"translucent fallback.\n");
		}
		if(!mbTransProgramReady)
		{
			Warning("Vita translucent shader unavailable; using fixed-function "
				"fallback for decals and particles.\n");
		}
		if(!mbSkyBoxProgramReady)
		{
			Warning("Vita skybox shader unavailable; skybox rendering is disabled.\n");
		}
		if(!mbScenePostResourcesReady)
		{
			Warning("Vita scene-color/effects pipeline is unavailable; rendering "
				"directly with per-object gamma. Save hpl.log and the preceding "
				"resource diagnostics.\n");
		}

#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		mbShadowResourcesReady = mPerformanceSettings.mbSpotShadows &&
			mpForwardShadowProgram != NULL &&
			mpShadowProgram != NULL && CreateShadowResources();
		if(mPerformanceSettings.mbSpotShadows && !mbShadowResourcesReady)
		{
			Warning("Vita spotlight shadows are unavailable; continuing with the "
				"unshadowed forward path.\n");
		}
#endif
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
		if(!mbCubeReflectionReady)
		{
			Warning("Vita authored SolidDiffuse cubemap reflections are "
				"unavailable; continuing with ordinary solid materials.\n");
		}
#endif

		Log("Vita forward renderer fixed policy: %dx%d internal 3D -> 960x544, "
			"%d FPS cap, %d direct light(s), bloom=%s, shadows=%s, gobos=%s, normal=%s, "
			"specular=%s, cubemaps=%s. Fused gameplay distortion, persistent "
			"image trails, radial-blur/sepia and final gamma remain active.\n",
			mPerformanceSettings.mlSceneWidth,
			mPerformanceSettings.mlSceneHeight,
			mPerformanceSettings.mlTargetRenderFPS,
			mPerformanceSettings.mlMaximumLights,
			mPerformanceSettings.mbNativeBloom ? "on" : "off",
			mPerformanceSettings.mbSpotShadows ? "on" : "off",
			mPerformanceSettings.mbSpotGobos ? "on" : "off",
			mPerformanceSettings.mbNormalMaps ? "on" : "off",
			mPerformanceSettings.mbSpecularMaps ? "on" : "off",
			mPerformanceSettings.mbAuthoredCubeReflections ? "on" : "off");
		Log("Vita forward lighting: stable strongest local lights, box-light ambient, "
			"texture-free authored light falloff, fixed diffuse/emissive materials, "
			"alpha/emissive "
			"materials and distance fog.\n");
		Log("Vita forward renderer omissions: SSAO, planar world reflections, "
			"material refraction/water distortion, parallax, point/cubemap "
			"light gobos, profile-disabled spot gobos, fog volumes and deferred object outline/flash "
			"highlights.\n");
		if(mpSceneEffectsCompositeProgram == NULL)
			Warning("Vita fused gameplay screen effects are unavailable; gamma "
				"remains active.\n");
		if(mpImageTrailAccumProgram == NULL ||
			mpImageTrailHistoryFrameBuffer == NULL)
			Warning("Vita temporal image trails are unavailable; other fused "
				"screen effects remain active.\n");
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		if(mbShadowResourcesReady)
			Log("Vita bounded forward spotlight shadows: one stable authored "
				"spotlight, "
				"256x256 RG depth, static/dynamic and alpha-tested casters.\n");
		if(mPerformanceSettings.mbSpotGobos &&
			mpForwardShadowGoboProgram != NULL)
			Log("Vita bounded spotlight gobos: static or animated 2D projection "
				"on the strongest selected light, sharing the selected shadow "
				"projection when both are active; reflective solids keep cubemap "
				"visuals and omit the gobo in this slice.\n");
#endif
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
		if(mbCubeReflectionReady)
			Log("Vita authored environment reflections: SolidDiffuse cubemaps, "
				"Fresnel response and optional cubemap-alpha masks.\n");
#endif
		return true;
	}

	void cRendererVitaForward::SetInsanityPostEffect(iTexture *apAmpMap0,
		iTexture *apAmpMap1, iTexture *apZoomMap, float afTime,
		float afAnimationBlend, float afWaveAlpha, float afZoomAlpha)
	{
		mpInsanityAmpMap[0] = apAmpMap0;
		mpInsanityAmpMap[1] = apAmpMap1;
		mpInsanityZoomMap = apZoomMap;
		mfInsanityTime = afTime;
		mfInsanityAnimationBlend = cMath::Clamp(afAnimationBlend, 0.0f, 1.0f);
		const bool bTexturesReady = apAmpMap0 != NULL && apAmpMap1 != NULL &&
			apZoomMap != NULL;
		mfInsanityWaveAlpha = bTexturesReady
			? cMath::Clamp(afWaveAlpha, 0.0f, 1.0f) : 0.0f;
		mfInsanityZoomAlpha = bTexturesReady
			? cMath::Clamp(afZoomAlpha, 0.0f, 1.0f) : 0.0f;
	}

	void cRendererVitaForward::SetRadialBlurPostEffect(float afSize,
		float afStartDistance)
	{
		mfRadialBlurSize = cMath::Clamp(afSize, 0.0f,
			kVitaForwardMaximumRadialBlurSize);
		mfRadialBlurStartDistance = cMath::Clamp(afStartDistance, 0.0f, 2.0f);
	}

	void cRendererVitaForward::SetImageTrailPostEffect(float afAmount)
	{
		mfImageTrailAmount = cMath::Max(afAmount, 0.0f);
	}

	void cRendererVitaForward::ResetImageTrailPostEffect()
	{
		mfImageTrailAmount = 0.0f;
		InvalidateImageTrailHistory();
	}

	void cRendererVitaForward::InvalidateImageTrailHistory()
	{
		mbImageTrailHistoryNeedsClear = true;
		mfImageTrailPendingFrameTime = 0.0f;
	}

	void cRendererVitaForward::InvalidateWorldCaches()
	{
		InvalidateImageTrailHistory();
		mpImageTrailWorld = NULL;
		mvFrameLocalLights.clear();
		mvFrameLightUploadPackets.clear();
		mvFrameLocalLightBroadPhaseStable.clear();
		mvFrameLocalLightBroadPhase.clear();
		mvFrameStaticLocalLightBroadPhaseStable.clear();
		mvFrameStaticLocalLightBroadPhase.clear();
		mvFrameDynamicLocalLightBroadPhaseStable.clear();
		mvFrameDynamicLocalLightBroadPhase.clear();
		mvFrameLocalLightStaticStateIndices.clear();
		mvFrameStaticLightLocalStableOrders.clear();
		mvLightBroadPhaseScratch.clear();
		mvFrameExpandedSpotEnvelopeRefs.clear();
		mvFrameExpandedSpotEnvelopes.clear();
		mvFrameBoxLights.clear();
		mvFrameBoxStaticStateIndices.clear();
		mvDynamicLightSelectionScratch.clear();
		mvStaticLightStateSnapshot.clear();
		mvStaticLightStateScratch.clear();
		mLightSlotCache.clear();
		mpLightSlotWorld = NULL;
		mlLastLightSlotPruneFrame = -1000;
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mSelectiveLodHistory.clear();
		mlLastSelectiveLodPruneFrame = -1000;
#endif
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		mbFrameShadowReady = false;
		mpFrameShadowLight = NULL;
		mpShadowWorld = NULL;
		mShadowCache.mlFrameCount = -1;
		mShadowCache.mCache = cShadowMapLightCache();
		mlLastShadowRenderFrame = -1000;
		mlShadowTransitionStartFrame = -1;
		mbShadowRefreshWonPreviousImageTrailFrame = false;
		mtxCapturedShadowViewProjection = cMatrixf::Identity;
#endif
	}

	void cRendererVitaForward::OnWorldChanged()
	{
		InvalidateWorldCaches();
	}

#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
	void cRendererVitaForward::SetSelectiveLodEnabledForDiagnostics(
		bool abEnabled)
	{
		if(mbSelectiveLodEnabledForDiagnostics == abEnabled) return;
		mbSelectiveLodEnabledForDiagnostics = abEnabled;
		// Enabling an A/B run must never inherit a visibility decision from an
		// earlier run, and disabling it must immediately release opaque identities.
		mSelectiveLodHistory.clear();
		mlLastSelectiveLodPruneFrame = GetRenderFrameCount();
	}

	void cRendererVitaForward::PruneSelectiveLodHistoryForDiagnostics()
	{
		if(!mbSelectiveLodEnabledForDiagnostics)
		{
			if(!mSelectiveLodHistory.empty()) mSelectiveLodHistory.clear();
			return;
		}

		const int lRenderFrame = GetRenderFrameCount();
		if(lRenderFrame < mlLastSelectiveLodPruneFrame)
		{
			mSelectiveLodHistory.clear();
			mlLastSelectiveLodPruneFrame = lRenderFrame;
			return;
		}
		if(lRenderFrame - mlLastSelectiveLodPruneFrame < 120) return;

		tVitaSelectiveLodHistoryMap::iterator it =
			mSelectiveLodHistory.begin();
		while(it != mSelectiveLodHistory.end())
		{
			tVitaSelectiveLodHistoryMap::iterator current = it++;
			// The key is deliberately never dereferenced. Expiration relies only on
			// the copied frame/lifetime state and is therefore safe after destruction.
			if(VitaSelectiveLodHistoryExpired(current->second, lRenderFrame, 120))
				mSelectiveLodHistory.erase(current);
		}
		mlLastSelectiveLodPruneFrame = lRenderFrame;
	}

	cVitaSelectiveLodDecision
	cRendererVitaForward::EvaluateSelectiveLodForDiagnostics(
		iRenderable *apObject, eVitaSelectiveLodKind aKind)
	{
		cVitaSelectiveLodDecision decision;
		if(!mbSelectiveLodEnabledForDiagnostics || apObject == NULL ||
			mpCurrentFrustum == NULL ||
			mpCurrentFrustum->GetProjectionType() != eProjectionType_Perspective)
			return decision;

		// A decal-material submesh can also be a dynamic gameplay entity. The first
		// experiment is intentionally narrower: only static decal presentation and
		// particle emitters are eligible, never ordinary/interactable solid objects.
		if(aKind == eVitaSelectiveLodKind_Decal && !apObject->IsStatic())
			return decision;
		if(aKind == eVitaSelectiveLodKind_Particle &&
			apObject->GetRenderType() != eRenderableType_ParticleEmitter)
			return decision;
		if(aKind != eVitaSelectiveLodKind_Decal &&
			aKind != eVitaSelectiveLodKind_Particle)
			return decision;

		cBoundingVolume *pBounds = apObject->GetBoundingVolume();
		const unsigned int lLifetimeId = apObject->GetVitaRendererLifetimeId();
		const int lRenderFrame = GetRenderFrameCount();
#if defined(HPL2_PS3)
		const int lViewportHeight = mbScenePostFrameActive
			? kVitaForwardSceneHeight : mvRenderTargetSize.y; // whatever the size is now
#else
		const int lViewportHeight = mbScenePostFrameActive
			? mPerformanceSettings.mlSceneHeight : mvRenderTargetSize.y;
#endif
		if(pBounds == NULL || lLifetimeId == 0 || lRenderFrame < 0 ||
			lViewportHeight <= 0)
			return decision;

		cVitaSelectiveLodHistory& history = mSelectiveLodHistory[apObject];
		cVitaSelectiveLodInput input;
		input.mKind = aKind;
		input.mfBoundingRadius = pBounds->GetRadius();
		const cVector3f vViewCenter = cMath::MatrixMul(
			mpCurrentFrustum->GetViewMatrix(), pBounds->GetWorldCenter());
		input.mfPositiveViewDepth = -vViewCenter.z;
		input.mfVerticalFovRadians = mpCurrentFrustum->GetFOV();
		input.mlViewportHeight = lViewportHeight;
		input.mbWasDrawnLastFrame =
			VitaSelectiveLodHistoryWasDrawnLastFrame(history, lLifetimeId,
				lRenderFrame);
		// Classification above admits no gameplay-bearing renderable. Authored
		// particle fades are rejected by the caller before reaching this helper.
		input.mbHasAuthoredDistanceFade = false;
		input.mbHasPhysics = false;
		input.mbIsInteractable = false;
		decision = VitaSelectiveLodEvaluate(input);
		VitaSelectiveLodCommitHistory(history, lLifetimeId, lRenderFrame,
			decision.mbDraw);
		return decision;
	}
#endif

	void cRendererVitaForward::SetSepiaPostEffect(iTexture *apColorMap,
		float afAmount)
	{
		mpSepiaColorMap = apColorMap;
		mfSepiaAmount = apColorMap != NULL
			? cMath::Clamp(afAmount, 0.0f, 1.0f) : 0.0f;
	}

	void cRendererVitaForward::DestroyData()
	{
		DestroyScenePostResources();
		DestroyInlineProgram(mpImageTrailAccumProgram,
			mpImageTrailAccumVertexShader,
			mpImageTrailAccumFragmentShader);
		DestroyInlineProgram(mpSceneEffectsCompositeProgram,
			mpSceneEffectsCompositeVertexShader,
			mpSceneEffectsCompositeFragmentShader);
		DestroyInlineProgram(mpSceneCompositeProgram,
			mpSceneCompositeVertexShader, mpSceneCompositeFragmentShader);
		DestroyInlineProgram(mpBloomBlurProgram, mpBloomBlurVertexShader,
			mpBloomBlurFragmentShader);
		DestroyInlineProgram(mpBloomThresholdProgram,
			mpBloomThresholdVertexShader, mpBloomThresholdFragmentShader);
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		DestroyShadowResources();
		DestroyInlineProgram(mpShadowProgram, mpShadowVertexShader,
			mpShadowFragmentShader);
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
		DestroyInlineProgram(mpForwardShadowCubeProgram,
			mpForwardShadowCubeVertexShader,
			mpForwardShadowCubeFragmentShader);
#endif
		DestroyInlineProgram(mpForwardShadowGoboProgram,
			mpForwardShadowGoboVertexShader,
			mpForwardShadowGoboFragmentShader);
		DestroyInlineProgram(mpLitDecalShadowGoboProgram,
			mpLitDecalShadowGoboVertexShader,
			mpLitDecalShadowGoboFragmentShader);
		DestroyInlineProgram(mpLitDecalShadowProgram,
			mpLitDecalShadowVertexShader, mpLitDecalShadowFragmentShader);
		DestroyInlineProgram(mpForwardShadowProgram,
			mpForwardShadowVertexShader, mpForwardShadowFragmentShader);
#endif
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
		DestroyInlineProgram(mpForwardCubeProgram, mpForwardCubeVertexShader,
			mpForwardCubeFragmentShader);
		mbCubeReflectionReady = false;
#endif
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		DestroyInlineProgram(mpForwardFastLightMathProgram,
			mpForwardFastLightMathVertexShader,
			mpForwardFastLightMathFragmentShader);
#endif
#if defined(HPL2_PS3)
		for(int l = 0; l < 5; ++l)
			for(int m = 0; m < 2; ++m)
				DestroyInlineProgram(mvPs3SolidProgram[l][m],
					mvPs3SolidVertexShader[l][m], mvPs3SolidFragmentShader[l][m]);
		for(int i = 0; i < 5 * 3 * 5 * 5; ++i)
		{
			cPs3FastSolid& fast = (&mvPs3FastSolid[0][0][0][0])[i];
			DestroyInlineProgram(fast.mpProgram, fast.mpVertexShader,
				fast.mpFragmentShader);
			fast = cPs3FastSolid();
		}
		for(int i = 0; i < ePs3FastEffect_Count * kPs3FastEffectVariants; ++i)
		{
			cPs3FastEffect& fast = (&mvPs3FastEffect[0][0])[i];
			DestroyInlineProgram(fast.mpProgram, fast.mpVertexShader,
				fast.mpFragmentShader);
			fast = cPs3FastEffect();
		}
#endif
		DestroyInlineProgram(mpForwardSharedDiffuseAlphaProgram,
			mpForwardSharedDiffuseAlphaVertexShader,
			mpForwardSharedDiffuseAlphaFragmentShader);
		DestroyInlineProgram(mpForwardProgram, mpForwardVertexShader,
			mpForwardFragmentShader);
		DestroyInlineProgram(mpLitDecalProgram, mpLitDecalVertexShader,
			mpLitDecalFragmentShader);
		DestroyInlineProgram(mpTransProgram, mpTransVertexShader,
			mpTransFragmentShader);
		DestroyInlineProgram(mpTransAddProgram, mpTransAddVertexShader,
			mpTransAddFragmentShader);
		DestroyInlineProgram(mpSkyBoxProgram, mpSkyBoxVertexShader,
			mpSkyBoxFragmentShader);
		mbForwardProgramReady = false;
		mbTransProgramReady = false;
		mbSkyBoxProgramReady = false;
		mbScenePostFrameActive = false;
		mvFrameLocalLights.clear();
		mvFrameLightUploadPackets.clear();
		mvFrameLocalLightBroadPhaseStable.clear();
		mvFrameLocalLightBroadPhase.clear();
		mvFrameStaticLocalLightBroadPhaseStable.clear();
		mvFrameStaticLocalLightBroadPhase.clear();
		mvFrameDynamicLocalLightBroadPhaseStable.clear();
		mvFrameDynamicLocalLightBroadPhase.clear();
		mvFrameLocalLightStaticStateIndices.clear();
		mvFrameStaticLightLocalStableOrders.clear();
		mvLightBroadPhaseScratch.clear();
		mvFrameExpandedSpotEnvelopeRefs.clear();
		mvFrameExpandedSpotEnvelopes.clear();
		mvFrameBoxLights.clear();
		mvFrameBoxStaticStateIndices.clear();
		mvLightSelectionScratch.clear();
		mvDynamicLightSelectionScratch.clear();
		mvStaticLightStateSnapshot.clear();
		mvStaticLightStateScratch.clear();
		mLightSlotCache.clear();
		mpLightSlotWorld = NULL;
		mlLastLightSlotPruneFrame = -1000;
		mpActiveForwardProgram = NULL;
		mpActiveForwardVars = NULL;
	}

	//////////////////////////////////////////////////////////////////////////
	// PROGRAM CREATION
	//////////////////////////////////////////////////////////////////////////

	bool cRendererVitaForward::CreatePrograms()
	{
		mpForwardProgram = CreateInlineProgram("VitaForwardSolid",
			&mpForwardVertexShader, &mpForwardFragmentShader);
		if(mpForwardProgram)
		{
			mpForwardProgram->SetSamplerToUnit("uDiffuseMap", 0);
			mpForwardProgram->SetSamplerToUnit("uNormalMap", 1);
			mpForwardProgram->SetSamplerToUnit("uSpecularMap", 2);
			mpForwardProgram->SetSamplerToUnit("uAuxMap", 3);
			ResolveForwardProgramVariables(mpForwardProgram, mForwardVars);
		}
#if defined(HPL2_PS3)
		for(int l = 0; l < kPs3SolidVariantLights; ++l)
			for(int m = 0; m < 2; ++m)
			{
				mvPs3SolidProgram[l][m] = NULL;
				mvPs3SolidVertexShader[l][m] = NULL;
				mvPs3SolidFragmentShader[l][m] = NULL;
				const char *pSource = NULL;
				size_t lSize = 0;
				if(!VitaGxmGetPs3SolidVariantSource(l, m != 0, &pSource, &lSize))
					continue;
				iGpuProgram *pVariant = CreateInlineProgram("VitaForwardSolid",
					&mvPs3SolidVertexShader[l][m],
					&mvPs3SolidFragmentShader[l][m], pSource);
				if(pVariant == NULL) continue;
				pVariant->SetSamplerToUnit("uDiffuseMap", 0);
				pVariant->SetSamplerToUnit("uNormalMap", 1);
				pVariant->SetSamplerToUnit("uSpecularMap", 2);
				pVariant->SetSamplerToUnit("uAuxMap", 3);
				ResolveForwardProgramVariables(pVariant, mvPs3SolidVars[l][m]);
				mvPs3SolidProgram[l][m] = pVariant;
			}
		int lPs3FastCount = 0;
		for(int i = 0; i < 5 * 3 * 5 * 5; ++i)
			if((i % 5 != 3 || (i / 25) % 3 == 0) &&
				GetPs3FastSolid(i / 75, (i / 25) % 3, (i / 5) % 5, i % 5))
				++lPs3FastCount;
		int lPs3EffectCount = 0;
		for(int i = 0; i < ePs3FastEffect_Count * kPs3FastEffectVariants; ++i)
			if(GetPs3FastEffect(i / kPs3FastEffectVariants, i % kPs3FastEffectVariants)) ++lPs3EffectCount;
		Log(" Vita forward: %d short solid programs and %d effect "
			"programs ready\n", lPs3FastCount, lPs3EffectCount);
#endif
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mpForwardFastLightMathProgram = CreateInlineProgram(
			"VitaForwardSolidFastLightMath",
			&mpForwardFastLightMathVertexShader,
			&mpForwardFastLightMathFragmentShader);
		if(mpForwardFastLightMathProgram)
		{
			mpForwardFastLightMathProgram->SetSamplerToUnit("uDiffuseMap", 0);
			mpForwardFastLightMathProgram->SetSamplerToUnit("uAuxMap", 3);
			ResolveForwardProgramVariables(mpForwardFastLightMathProgram,
				mForwardFastLightMathVars);
		}
		else
		{
			Warning("Vita forward diagnostics: fast-light-math shader is "
				"unavailable; LIGHTMATH ON will be rejected.\n");
		}
#endif
		if(VitaGxmForwardSharedDiffuseAlphaEnabled())
		{
			mpForwardSharedDiffuseAlphaProgram = CreateInlineProgram(
				"VitaForwardSolidSharedDiffuseAlpha",
				&mpForwardSharedDiffuseAlphaVertexShader,
				&mpForwardSharedDiffuseAlphaFragmentShader);
		}
		if(mpForwardSharedDiffuseAlphaProgram)
		{
			/* The static specialization exposes only the shared texture once. */
			mpForwardSharedDiffuseAlphaProgram->SetSamplerToUnit(
				"uDiffuseMap", 0);
			ResolveForwardProgramVariables(mpForwardSharedDiffuseAlphaProgram,
				mForwardSharedDiffuseAlphaVars);
		}
		mpLitDecalProgram = CreateInlineProgram("VitaForwardLitDecal",
			&mpLitDecalVertexShader, &mpLitDecalFragmentShader);
		if(mpLitDecalProgram)
		{
			mpLitDecalProgram->SetSamplerToUnit("uDiffuseMap", 0);
			mpLitDecalProgram->SetSamplerToUnit("uNormalMap", 1);
			mpLitDecalProgram->SetSamplerToUnit("uSpecularMap", 2);
			mpLitDecalProgram->SetSamplerToUnit("uAuxMap", 3);
			ResolveForwardProgramVariables(mpLitDecalProgram, mLitDecalVars);
		}

#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		mpForwardShadowProgram = CreateInlineProgram("VitaForwardSolidShadow",
			&mpForwardShadowVertexShader, &mpForwardShadowFragmentShader);
		if(mpForwardShadowProgram)
		{
			mpForwardShadowProgram->SetSamplerToUnit("uDiffuseMap", 0);
			mpForwardShadowProgram->SetSamplerToUnit("uNormalMap", 1);
			mpForwardShadowProgram->SetSamplerToUnit("uSpecularMap", 2);
			mpForwardShadowProgram->SetSamplerToUnit("uAuxMap", 3);
			// Keep every authored material map intact and dedicate unit four to
			// the bounded spotlight shadow map.
			mpForwardShadowProgram->SetSamplerToUnit("uShadowMap",
				kVitaForwardShadowTextureUnit);
			ResolveForwardProgramVariables(mpForwardShadowProgram,
				mForwardShadowVars);
		}
		mpLitDecalShadowProgram = CreateInlineProgram(
			"VitaForwardLitDecalShadow", &mpLitDecalShadowVertexShader,
			&mpLitDecalShadowFragmentShader);
		if(mpLitDecalShadowProgram)
		{
			mpLitDecalShadowProgram->SetSamplerToUnit("uDiffuseMap", 0);
			mpLitDecalShadowProgram->SetSamplerToUnit("uNormalMap", 1);
			mpLitDecalShadowProgram->SetSamplerToUnit("uSpecularMap", 2);
			mpLitDecalShadowProgram->SetSamplerToUnit("uAuxMap", 3);
			mpLitDecalShadowProgram->SetSamplerToUnit("uShadowMap",
				kVitaForwardShadowTextureUnit);
			ResolveForwardProgramVariables(mpLitDecalShadowProgram,
				mLitDecalShadowVars);
		}

		const int lFragmentTextureUnits =
			mpLowLevelGraphics->GetCaps(eGraphicCaps_MaxTextureImageUnits);
		if(mPerformanceSettings.mbSpotGobos &&
			VitaForwardGoboSupported(lFragmentTextureUnits))
		{
			mpForwardShadowGoboProgram = CreateInlineProgram(
				"VitaForwardSolidShadowGobo",
				&mpForwardShadowGoboVertexShader,
				&mpForwardShadowGoboFragmentShader);
			if(mPerformanceSettings.mbSpotGobos &&
				mpForwardShadowGoboProgram)
			{
				mpForwardShadowGoboProgram->SetSamplerToUnit("uDiffuseMap", 0);
				mpForwardShadowGoboProgram->SetSamplerToUnit("uNormalMap", 1);
				mpForwardShadowGoboProgram->SetSamplerToUnit("uSpecularMap", 2);
				mpForwardShadowGoboProgram->SetSamplerToUnit("uAuxMap", 3);
				mpForwardShadowGoboProgram->SetSamplerToUnit("uShadowMap",
					kVitaForwardShadowTextureUnit);
				mpForwardShadowGoboProgram->SetSamplerToUnit("uGoboMap",
					kVitaForwardGoboTextureUnit);
				ResolveForwardProgramVariables(mpForwardShadowGoboProgram,
					mForwardShadowGoboVars);
			}
			else
			{
				Warning("Vita forward: the spotlight-gobo shader is "
					"unavailable; continuing with ordinary spotlight shadows.\n");
			}

			mpLitDecalShadowGoboProgram = CreateInlineProgram(
				"VitaForwardLitDecalShadowGobo",
				&mpLitDecalShadowGoboVertexShader,
				&mpLitDecalShadowGoboFragmentShader);
			if(mpLitDecalShadowGoboProgram)
			{
				mpLitDecalShadowGoboProgram->SetSamplerToUnit("uDiffuseMap", 0);
				mpLitDecalShadowGoboProgram->SetSamplerToUnit("uNormalMap", 1);
				mpLitDecalShadowGoboProgram->SetSamplerToUnit("uSpecularMap", 2);
				mpLitDecalShadowGoboProgram->SetSamplerToUnit("uAuxMap", 3);
				mpLitDecalShadowGoboProgram->SetSamplerToUnit("uShadowMap",
					kVitaForwardShadowTextureUnit);
				mpLitDecalShadowGoboProgram->SetSamplerToUnit("uGoboMap",
					kVitaForwardGoboTextureUnit);
				ResolveForwardProgramVariables(mpLitDecalShadowGoboProgram,
					mLitDecalShadowGoboVars);
			}
			else
			{
				Warning("Vita forward: the lit-decal spotlight-gobo shader is "
					"unavailable; decals will retain lighting without the gobo.\n");
			}
		}
		else if(mPerformanceSettings.mbSpotGobos)
		{
			Warning("Vita forward: spotlight gobos require eight "
				"fragment texture units; this backend reports %d.\n",
				lFragmentTextureUnits);
		}

		mpShadowProgram = CreateInlineProgram("VitaForwardShadowCaster",
			&mpShadowVertexShader, &mpShadowFragmentShader);
		if(mpShadowProgram)
		{
			mpShadowProgram->SetSamplerToUnit("uAlphaMap", 0);
			ResolveShadowProgramVariables();
		}
#endif

#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
		const bool bCubeMapUnitsAvailable = VitaForwardCubeMapSupported(
			mpLowLevelGraphics->GetCaps(eGraphicCaps_MaxTextureImageUnits));
		if(bCubeMapUnitsAvailable)
		{
			mpForwardCubeProgram = CreateInlineProgram("VitaForwardSolidCube",
				&mpForwardCubeVertexShader, &mpForwardCubeFragmentShader);
			if(mpForwardCubeProgram)
			{
				mpForwardCubeProgram->SetSamplerToUnit("uDiffuseMap", 0);
				mpForwardCubeProgram->SetSamplerToUnit("uNormalMap", 1);
				mpForwardCubeProgram->SetSamplerToUnit("uSpecularMap", 2);
				mpForwardCubeProgram->SetSamplerToUnit("uAuxMap", 3);
				mpForwardCubeProgram->SetSamplerToUnit("uCubeMap",
					kVitaForwardCubeMapTextureUnit);
				ResolveForwardProgramVariables(mpForwardCubeProgram,
					mForwardCubeVars);
			}

#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
			mpForwardShadowCubeProgram = CreateInlineProgram(
				"VitaForwardSolidShadowCube",
				&mpForwardShadowCubeVertexShader,
				&mpForwardShadowCubeFragmentShader);
			if(mpForwardShadowCubeProgram)
			{
				mpForwardShadowCubeProgram->SetSamplerToUnit("uDiffuseMap", 0);
				mpForwardShadowCubeProgram->SetSamplerToUnit("uNormalMap", 1);
				mpForwardShadowCubeProgram->SetSamplerToUnit("uSpecularMap", 2);
				mpForwardShadowCubeProgram->SetSamplerToUnit("uAuxMap", 3);
				mpForwardShadowCubeProgram->SetSamplerToUnit("uShadowMap",
					kVitaForwardShadowTextureUnit);
				mpForwardShadowCubeProgram->SetSamplerToUnit("uCubeMap",
					kVitaForwardCubeMapTextureUnit);
				ResolveForwardProgramVariables(mpForwardShadowCubeProgram,
					mForwardShadowCubeVars);
			}
#endif
		}
		else
		{
			Warning("Vita forward: authored cubemap reflections require six "
				"fragment texture units; this backend reports fewer.\n");
		}
		mbCubeReflectionReady = mpForwardCubeProgram != NULL;
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		if(mpForwardShadowProgram != NULL && mbCubeReflectionReady &&
			mpForwardShadowCubeProgram == NULL)
		{
			Warning("Vita forward: the combined shadow/cubemap shader is "
				"unavailable; shadowed reflective solids will use the bounded "
				"shadow variant without environment reflection.\n");
		}
#endif
#endif

		mpTransProgram = CreateInlineProgram("VitaForwardTranslucent",
			&mpTransVertexShader, &mpTransFragmentShader);
		if(mpTransProgram)
		{
			mpTransProgram->SetSamplerToUnit("uDiffuseMap", 0);
			ResolveTransProgramVariables(mpTransProgram, mTransVars);
		}
		if(VitaGxmForwardTranslucentAddEnabled())
		{
			mpTransAddProgram = CreateInlineProgram("VitaForwardTranslucentAdd",
				&mpTransAddVertexShader, &mpTransAddFragmentShader);
		}
		if(mpTransAddProgram)
		{
			mpTransAddProgram->SetSamplerToUnit("uDiffuseMap", 0);
			ResolveTransProgramVariables(mpTransAddProgram, mTransAddVars);
		}

		mpSkyBoxProgram = CreateInlineProgram("VitaForwardSkyBox",
			&mpSkyBoxVertexShader, &mpSkyBoxFragmentShader);
		if(mpSkyBoxProgram)
		{
			mpSkyBoxProgram->SetSamplerToUnit("uSkyBoxMap", 0);
			ResolveSkyBoxProgramVariables();
		}

		if(mPerformanceSettings.mbNativeBloom)
		{
			mpBloomThresholdProgram = CreateInlineProgram(
				"VitaForwardBloomThreshold", &mpBloomThresholdVertexShader,
				&mpBloomThresholdFragmentShader);
			if(mpBloomThresholdProgram)
				mpBloomThresholdProgram->SetSamplerToUnit("uSceneMap", 0);

			mpBloomBlurProgram = CreateInlineProgram("VitaForwardBloomBlur",
				&mpBloomBlurVertexShader, &mpBloomBlurFragmentShader);
			if(mpBloomBlurProgram)
				mpBloomBlurProgram->SetSamplerToUnit("uBlurMap", 0);
		}

		mpSceneCompositeProgram = CreateInlineProgram(
			"VitaForwardSceneComposite", &mpSceneCompositeVertexShader,
			&mpSceneCompositeFragmentShader);
		if(mpSceneCompositeProgram)
		{
			mpSceneCompositeProgram->SetSamplerToUnit("uSceneMap", 0);
		}

		mpSceneEffectsCompositeProgram = CreateInlineProgram(
			"VitaForwardSceneEffectsComposite",
			&mpSceneEffectsCompositeVertexShader,
			&mpSceneEffectsCompositeFragmentShader);
		if(mpSceneEffectsCompositeProgram)
		{
			mpSceneEffectsCompositeProgram->SetSamplerToUnit("uSceneMap", 0);
			mpSceneEffectsCompositeProgram->SetSamplerToUnit("uAmpMap0", 1);
			mpSceneEffectsCompositeProgram->SetSamplerToUnit("uAmpMap1", 2);
			mpSceneEffectsCompositeProgram->SetSamplerToUnit("uZoomMap", 3);
			mpSceneEffectsCompositeProgram->SetSamplerToUnit("uSepiaMap", 4);
		}

		mpImageTrailAccumProgram = CreateInlineProgram(
			"VitaForwardImageTrailAccum",
			&mpImageTrailAccumVertexShader,
			&mpImageTrailAccumFragmentShader);
		if(mpImageTrailAccumProgram)
		{
			mpImageTrailAccumProgram->SetSamplerToUnit("uSceneMap", 0);
			mpImageTrailAccumProgram->SetSamplerToUnit("uAmpMap0", 1);
			mpImageTrailAccumProgram->SetSamplerToUnit("uAmpMap1", 2);
			mpImageTrailAccumProgram->SetSamplerToUnit("uZoomMap", 3);
		}
		ResolvePostProgramVariables();

		return mpForwardProgram != NULL && mpTransProgram != NULL;
	}

	iGpuProgram *cRendererVitaForward::CreateInlineProgram(
		const tString& asName, iGpuShader **appVertexShader,
		iGpuShader **appFragmentShader, const char *apFragmentSourceOverride)
	{
		*appVertexShader = NULL;
		*appFragmentShader = NULL;

#if !defined(HPL2_VITA) && !defined(HPL2_FORWARD_RENDERER)
		(void)asName;
		return NULL;
#else
		const cVitaGxmForwardProgramContract *pContract =
			VitaGxmFindForwardProgramContract(asName.c_str());
		cVitaGxmForwardShaderSourceView vertexSource;
		cVitaGxmForwardShaderSourceView fragmentSource;
		if(pContract == NULL ||
			!VitaGxmGetForwardShaderSource(pContract->mProgram,
				eVitaGxmForwardStage_Vertex, vertexSource) ||
			!VitaGxmGetForwardShaderSource(pContract->mProgram,
				eVitaGxmForwardStage_Fragment, fragmentSource))
		{
			Error("Could not resolve native Cg sources for '%s'.\n",
				asName.c_str());
			return NULL;
		}
		iGpuShader *pVertexShader = mpLowLevelGraphics->CreateGpuShader(
			asName + "Vertex", eGpuShaderType_Vertex);
		if(pVertexShader == NULL ||
			!pVertexShader->CreateFromString(vertexSource.mpSource, "main", true))
		{
			Error("Could not compile inline vertex shader '%s'.\n", asName.c_str());
			if(pVertexShader) hplDelete(pVertexShader);
			return NULL;
		}

		iGpuShader *pFragmentShader = mpLowLevelGraphics->CreateGpuShader(
			asName + "Fragment", eGpuShaderType_Fragment);
		if(pFragmentShader == NULL ||
			!pFragmentShader->CreateFromString(apFragmentSourceOverride
				? apFragmentSourceOverride : fragmentSource.mpSource, "main", true))
		{
			Error("Could not compile inline fragment shader '%s'.\n", asName.c_str());
			if(pFragmentShader) hplDelete(pFragmentShader);
			hplDelete(pVertexShader);
			return NULL;
		}

		iGpuProgram *pProgram = mpGraphics->CreateGpuProgram(asName);
		if(pProgram == NULL)
		{
			Error("Could not allocate inline program '%s'.\n", asName.c_str());
			hplDelete(pFragmentShader);
			hplDelete(pVertexShader);
			return NULL;
		}
		pProgram->SetAutoDestroyShaders(false);
		pProgram->SetShader(eGpuShaderType_Vertex, pVertexShader);
		pProgram->SetShader(eGpuShaderType_Fragment, pFragmentShader);
		if(!pProgram->Link())
		{
			Error("Could not link inline program '%s'.\n", asName.c_str());
			mpGraphics->DestroyGpuProgram(pProgram);
			hplDelete(pFragmentShader);
			hplDelete(pVertexShader);
			return NULL;
		}

		*appVertexShader = pVertexShader;
		*appFragmentShader = pFragmentShader;
		return pProgram;
#endif
	}

	void cRendererVitaForward::DestroyInlineProgram(iGpuProgram *&apProgram,
		iGpuShader *&apVertexShader, iGpuShader *&apFragmentShader)
	{
		// The program destructor detaches shaders, so it must run first.
		if(apProgram)
		{
			mpGraphics->DestroyGpuProgram(apProgram);
			apProgram = NULL;
		}
		if(apFragmentShader)
		{
			hplDelete(apFragmentShader);
			apFragmentShader = NULL;
		}
		if(apVertexShader)
		{
			hplDelete(apVertexShader);
			apVertexShader = NULL;
		}
	}

	void cRendererVitaForward::ResolveForwardProgramVariables(
		iGpuProgram *apProgram, cForwardProgramVars& aVars)
	{
		aVars.mlHasDiffuse = apProgram->GetVariableId("uHasDiffuse");
		aVars.mlHasNormal = apProgram->GetVariableId("uHasNormal");
		aVars.mlHasSpecular = apProgram->GetVariableId("uHasSpecular");
		aVars.mlAuxMode = apProgram->GetVariableId("uAuxMode");
		aVars.mlIlluminationAmount =
			apProgram->GetVariableId("uIlluminationAmount");
		aVars.mlCoverage = apProgram->GetVariableId("uCoverage");
		aVars.mlEmissionOnly = apProgram->GetVariableId("uEmissionOnly");
		aVars.mlUvMatrix = apProgram->GetVariableId("uUvMatrix");
		aVars.mlBoxAmbient = apProgram->GetVariableId("uBoxAmbient");
		aVars.mlFogEnabled = apProgram->GetVariableId("uFogEnabled");
		aVars.mlFogStartLength = apProgram->GetVariableId("uFogStartLength");
		aVars.mlFogColor = apProgram->GetVariableId("uFogColor");
		aVars.mlFogFalloff = apProgram->GetVariableId("uFogFalloff");
		aVars.mlInverseGamma = apProgram->GetVariableId("uInverseGamma");
		aVars.mlLightFalloffModes =
			apProgram->GetVariableId("uLightFalloffModes");
		aVars.mlActiveLightCount =
			apProgram->GetVariableId("uActiveLightCount");
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		aVars.mlShadowActive = apProgram->GetVariableId("uShadowActive");
		aVars.mlShadowLightIndex = apProgram->GetVariableId("uShadowLightIndex");
		aVars.mlShadowViewProjection =
			apProgram->GetVariableId("uShadowViewProjection");
#endif
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
		aVars.mlHasCubeMap = apProgram->GetVariableId("uHasCubeMap");
		aVars.mlHasCubeMapAlpha =
			apProgram->GetVariableId("uHasCubeMapAlpha");
		aVars.mlFresnelBiasPower =
			apProgram->GetVariableId("uFresnelBiasPower");
		aVars.mlInverseViewRotation =
			apProgram->GetVariableId("uInverseViewRotation");
#endif

		for(int i = 0; i < kMaxForwardLights; ++i)
		{
			const tString sIndex = cString::ToString(i);
			aVars.mlLightPositionRadius[i] = apProgram->GetVariableId(
				"uLightPositionRadius" + sIndex);
			aVars.mlLightColor[i] = apProgram->GetVariableId(
				"uLightColor" + sIndex);
			aVars.mlLightDirectionCone[i] = apProgram->GetVariableId(
				"uLightDirectionCone" + sIndex);
		}
	}

#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
	void cRendererVitaForward::ResolveShadowProgramVariables()
	{
		mShadowVars.mlHasAlpha = mpShadowProgram->GetVariableId("uHasAlpha");
		mShadowVars.mlCoverage = mpShadowProgram->GetVariableId("uCoverage");
		mShadowVars.mlUvMatrix = mpShadowProgram->GetVariableId("uUvMatrix");
	}
#endif

	void cRendererVitaForward::ResolveTransProgramVariables(
		iGpuProgram *apProgram, cTransProgramVars& aVars)
	{
		aVars.mlHasDiffuse = apProgram->GetVariableId("uHasDiffuse");
		aVars.mlAlpha = apProgram->GetVariableId("uAlpha");
		aVars.mlBlendMode = apProgram->GetVariableId("uBlendMode");
		aVars.mlCoverage = apProgram->GetVariableId("uCoverage");
		aVars.mlFogEnabled = apProgram->GetVariableId("uFogEnabled");
		aVars.mlFogStartLength = apProgram->GetVariableId("uFogStartLength");
		aVars.mlFogColor = apProgram->GetVariableId("uFogColor");
		aVars.mlFogFalloff = apProgram->GetVariableId("uFogFalloff");
		aVars.mlInverseGamma = apProgram->GetVariableId("uInverseGamma");
	}

	void cRendererVitaForward::ResolveSkyBoxProgramVariables()
	{
		mSkyBoxVars.mlColor = mpSkyBoxProgram->GetVariableId("uSkyBoxColor");
		mSkyBoxVars.mlInverseGamma =
			mpSkyBoxProgram->GetVariableId("uInverseGamma");
	}

	void cRendererVitaForward::ResolvePostProgramVariables()
	{
		if(mpBloomThresholdProgram)
		{
			mBloomThresholdVars.mlSourceTexel =
				mpBloomThresholdProgram->GetVariableId("uSourceTexel");
		}
		if(mpBloomBlurProgram)
		{
			mBloomBlurVars.mlTexelStep =
				mpBloomBlurProgram->GetVariableId("uTexelStep");
		}
		if(mpSceneCompositeProgram)
		{
			mSceneCompositeVars.mlInverseGamma =
				mpSceneCompositeProgram->GetVariableId("uInverseGamma");
		}
		if(mpSceneEffectsCompositeProgram)
		{
			mSceneEffectsCompositeVars.mlInverseGamma =
				mpSceneEffectsCompositeProgram->GetVariableId("uInverseGamma");
			mSceneEffectsCompositeVars.mlSceneTexel =
				mpSceneEffectsCompositeProgram->GetVariableId("uSceneTexel");
			mSceneEffectsCompositeVars.mlDistortionTimeBlend =
				mpSceneEffectsCompositeProgram->GetVariableId(
					"uDistortionTimeBlend");
			mSceneEffectsCompositeVars.mlDistortionAlpha =
				mpSceneEffectsCompositeProgram->GetVariableId("uDistortionAlpha");
			mSceneEffectsCompositeVars.mlRadialBlur =
				mpSceneEffectsCompositeProgram->GetVariableId("uRadialBlur");
			mSceneEffectsCompositeVars.mlSepiaAmount =
				mpSceneEffectsCompositeProgram->GetVariableId("uSepiaAmount");
		}
		if(mpImageTrailAccumProgram)
		{
			mImageTrailAccumVars.mlSceneTexel =
				mpImageTrailAccumProgram->GetVariableId("uSceneTexel");
			mImageTrailAccumVars.mlDistortionTimeBlend =
				mpImageTrailAccumProgram->GetVariableId(
					"uDistortionTimeBlend");
			mImageTrailAccumVars.mlDistortionAlpha =
				mpImageTrailAccumProgram->GetVariableId("uDistortionAlpha");
			mImageTrailAccumVars.mlSourceAlpha =
				mpImageTrailAccumProgram->GetVariableId("uSourceAlpha");
		}
	}

	//////////////////////////////////////////////////////////////////////////
	// RENDER PIPELINE
	//////////////////////////////////////////////////////////////////////////

	bool cRendererVitaForward::CreateScenePostResources()
	{
		DestroyScenePostResources();
		if(mpLowLevelGraphics->GetCaps(eGraphicCaps_MaxTextureImageUnits) <=
			kVitaForwardPostMaximumTextureUnit)
		{
			Error("Vita scene post: fragment texture units zero through four are "
				"required.\n");
			return false;
		}

		mpSceneColorTexture = mpGraphics->CreateTexture(
			"VitaForwardSceneColor", eTextureType_2D,
			eTextureUsage_RenderTarget);
		if(mpSceneColorTexture == NULL)
		{
			Error("Vita scene post: could not create the scene-color texture.\n");
			DestroyScenePostResources();
			return false;
		}
#if defined(HPL2_VITA) && defined(HPL2_VITA_DEBUG_DIAGNOSTICS) && \
	(defined(HPL2_VITA_FORWARD_SCENE_CDRAM_EXPERIMENT) || \
	 defined(HPL2_VITA_FORWARD_SCENE_COLOR_CDRAM_EXPERIMENT))
		cTextureVitaGxm *pVitaSceneColor =
			dynamic_cast<cTextureVitaGxm*>(mpSceneColorTexture);
		if(pVitaSceneColor == NULL ||
			!pVitaSceneColor->RequestDedicatedCdramForDiagnostics())
		{
			Error("Vita scene post: could not request dedicated CDRAM for the "
				"scene-color texture.\n");
			DestroyScenePostResources();
			return false;
		}
#endif
		if(!mpSceneColorTexture->CreateFromRawData(
				cVector3l(mPerformanceSettings.mlSceneWidth,
					mPerformanceSettings.mlSceneHeight, 1),
				ePixelFormat_RGBA, NULL))
		{
			Error("Vita scene post: could not allocate the %dx%d RGBA8 scene "
				"texture.\n", mPerformanceSettings.mlSceneWidth,
				mPerformanceSettings.mlSceneHeight);
			DestroyScenePostResources();
			return false;
		}
#if defined(HPL2_VITA) && defined(HPL2_VITA_DEBUG_DIAGNOSTICS) && \
	(defined(HPL2_VITA_FORWARD_SCENE_CDRAM_EXPERIMENT) || \
	 defined(HPL2_VITA_FORWARD_SCENE_COLOR_CDRAM_EXPERIMENT))
		Log("[vita-gxm-cdram] scene-color requested=%s actual=%s fallback=%u\n",
			VitaGxmMemoryDomainName(eVitaGxmMemoryDomain_DedicatedCdram),
			VitaGxmMemoryDomainName(
				pVitaSceneColor->GetActualMemoryDomainForDiagnostics()),
			pVitaSceneColor->UsedMemoryDomainFallbackForDiagnostics()
				? 1u : 0u);
#endif
		mpSceneColorTexture->SetFilter(eTextureFilter_Bilinear);
		mpSceneColorTexture->SetWrapSTR(eTextureWrap_ClampToEdge);

		const cVector2l vSceneSize(mPerformanceSettings.mlSceneWidth,
			mPerformanceSettings.mlSceneHeight);
#if defined(HPL2_VITA) && defined(HPL2_VITA_DEBUG_DIAGNOSTICS) && \
	(defined(HPL2_VITA_FORWARD_SCENE_CDRAM_EXPERIMENT) || \
	 defined(HPL2_VITA_FORWARD_SCENE_DEPTH_CDRAM_EXPERIMENT))
		mpSceneDepthBuffer =
			mpGraphics->CreateVitaForwardSceneDepthInCdramForDiagnostics(
				vSceneSize);
#else
		mpSceneDepthBuffer = mpGraphics->CreateDepthStencilBuffer(
			vSceneSize, 16, 0, false);
#endif
		mpSceneFrameBuffer = mpGraphics->CreateFrameBuffer(
			"VitaForwardSceneBuffer");
		if(mpSceneDepthBuffer == NULL || mpSceneFrameBuffer == NULL)
		{
			Error("Vita scene post: could not allocate the scene D16/framebuffer.\n");
			DestroyScenePostResources();
			return false;
		}
		mpSceneFrameBuffer->SetTexture2D(0, mpSceneColorTexture);
		mpSceneFrameBuffer->SetDepthStencilBuffer(mpSceneDepthBuffer);
		if(!mpSceneFrameBuffer->CompileAndValidate())
		{
			Error("Vita scene post: the RGBA8+D16 scene framebuffer did not "
				"validate.\n");
			DestroyScenePostResources();
			return false;
		}

		/*
		 * The scene itself is already rendered at this resolution. Keep the
		 * expensive distortion/radial/sepia shader here too, then let the cheap
		 * one-sample composite perform the 960x544 upscale and final gamma. This
		 * cuts effect-fragment coverage by four without changing world projection,
		 * temporal-trail order, or the authored effect math.
		 */
		if(mpSceneEffectsCompositeProgram != NULL)
		{
			mpSceneEffectsResolveTexture = mpGraphics->CreateTexture(
				"VitaForwardSceneEffectsResolve", eTextureType_2D,
				eTextureUsage_RenderTarget);
			if(mpSceneEffectsResolveTexture != NULL &&
				mpSceneEffectsResolveTexture->CreateFromRawData(
					cVector3l(VitaForwardInternalEffectsResolveDimension(
							mPerformanceSettings.mlSceneWidth),
						VitaForwardInternalEffectsResolveDimension(
							mPerformanceSettings.mlSceneHeight), 1),
					ePixelFormat_RGBA, NULL))
			{
				mpSceneEffectsResolveTexture->SetFilter(eTextureFilter_Bilinear);
				mpSceneEffectsResolveTexture->SetWrapSTR(
					eTextureWrap_ClampToEdge);
				mpSceneEffectsResolveFrameBuffer = mpGraphics->CreateFrameBuffer(
					"VitaForwardSceneEffectsResolveBuffer");
				if(mpSceneEffectsResolveFrameBuffer != NULL)
				{
					mpSceneEffectsResolveFrameBuffer->SetTexture2D(0,
						mpSceneEffectsResolveTexture);
					if(!mpSceneEffectsResolveFrameBuffer->CompileAndValidate())
					{
						mpGraphics->DestroyFrameBuffer(
							mpSceneEffectsResolveFrameBuffer);
						mpSceneEffectsResolveFrameBuffer = NULL;
					}
				}
			}
			if(mpSceneEffectsResolveTexture == NULL ||
				mpSceneEffectsResolveFrameBuffer == NULL)
			{
				if(mpSceneEffectsResolveFrameBuffer)
					mpGraphics->DestroyFrameBuffer(
						mpSceneEffectsResolveFrameBuffer);
				if(mpSceneEffectsResolveTexture)
					mpGraphics->DestroyTexture(mpSceneEffectsResolveTexture);
				mpSceneEffectsResolveFrameBuffer = NULL;
				mpSceneEffectsResolveTexture = NULL;
				Warning("Vita scene post: internal effects resolve allocation "
					"failed; effects will use the full-display fallback.\n");
			}
			else
			{
				Log("Vita screen effects resolve: %dx%d linear target before "
					"the final 960x544 gamma/upscale.\n",
					mPerformanceSettings.mlSceneWidth,
					mPerformanceSettings.mlSceneHeight);
			}
		}

		for(int i = 0; mPerformanceSettings.mbNativeBloom && i < 2; ++i)
		{
			const tString sIndex = cString::ToString(i);
			mpBloomTextures[i] = mpGraphics->CreateTexture(
				"VitaForwardBloomColor" + sIndex, eTextureType_2D,
				eTextureUsage_RenderTarget);
			if(mpBloomTextures[i] == NULL ||
				!mpBloomTextures[i]->CreateFromRawData(
					cVector3l(mPerformanceSettings.mlBloomWidth,
						mPerformanceSettings.mlBloomHeight, 1),
					ePixelFormat_RGBA, NULL))
			{
				Error("Vita scene post: could not allocate quarter-resolution "
					"RGBA8 bloom texture %d.\n", i);
				DestroyScenePostResources();
				return false;
			}
			mpBloomTextures[i]->SetFilter(eTextureFilter_Bilinear);
			mpBloomTextures[i]->SetWrapSTR(eTextureWrap_ClampToEdge);
			mpBloomFrameBuffers[i] = mpGraphics->CreateFrameBuffer(
				"VitaForwardBloomBuffer" + sIndex);
			if(mpBloomFrameBuffers[i] == NULL)
			{
				Error("Vita scene post: could not allocate bloom framebuffer %d.\n",
					i);
				DestroyScenePostResources();
				return false;
			}
			mpBloomFrameBuffers[i]->SetTexture2D(0, mpBloomTextures[i]);
			if(!mpBloomFrameBuffers[i]->CompileAndValidate())
			{
				Error("Vita scene post: depthless bloom framebuffer %d did not "
					"validate.\n", i);
				DestroyScenePostResources();
				return false;
			}
		}

		mpImageTrailHistoryTexture = mpGraphics->CreateTexture(
			"VitaForwardImageTrailHistory", eTextureType_2D,
			eTextureUsage_RenderTarget);
		if(mpImageTrailHistoryTexture != NULL &&
			mpImageTrailHistoryTexture->CreateFromRawData(
				cVector3l(VitaForwardImageTrailHistoryDimension(
						mPerformanceSettings.mlSceneWidth),
					VitaForwardImageTrailHistoryDimension(
						mPerformanceSettings.mlSceneHeight), 1),
				ePixelFormat_RGBA, NULL))
		{
			mpImageTrailHistoryTexture->SetFilter(eTextureFilter_Bilinear);
			mpImageTrailHistoryTexture->SetWrapSTR(eTextureWrap_ClampToEdge);
			mpImageTrailHistoryFrameBuffer = mpGraphics->CreateFrameBuffer(
				"VitaForwardImageTrailHistoryBuffer");
			if(mpImageTrailHistoryFrameBuffer != NULL)
			{
				mpImageTrailHistoryFrameBuffer->SetTexture2D(0,
					mpImageTrailHistoryTexture);
				if(!mpImageTrailHistoryFrameBuffer->CompileAndValidate())
				{
					mpGraphics->DestroyFrameBuffer(
						mpImageTrailHistoryFrameBuffer);
					mpImageTrailHistoryFrameBuffer = NULL;
				}
			}
		}
		if(mpImageTrailHistoryTexture == NULL ||
			mpImageTrailHistoryFrameBuffer == NULL)
		{
			if(mpImageTrailHistoryFrameBuffer)
				mpGraphics->DestroyFrameBuffer(
					mpImageTrailHistoryFrameBuffer);
			if(mpImageTrailHistoryTexture)
				mpGraphics->DestroyTexture(mpImageTrailHistoryTexture);
			mpImageTrailHistoryFrameBuffer = NULL;
			mpImageTrailHistoryTexture = NULL;
			Warning("Vita scene post: image-trail history allocation failed; "
				"temporal trails are disabled.\n");
		}
		InvalidateImageTrailHistory();

		mpScenePostQuad = mpLowLevelGraphics->CreateVertexBuffer(
			eVertexBufferType_Hardware, eVertexBufferDrawType_Quad,
			eVertexBufferUsageType_Static);
		if(mpScenePostQuad == NULL)
		{
			Error("Vita scene post: could not allocate the full-screen quad.\n");
			DestroyScenePostResources();
			return false;
		}
		mpScenePostQuad->CreateElementArray(eVertexBufferElement_Position,
			eVertexBufferElementFormat_Float, 4);
		mpScenePostQuad->CreateElementArray(eVertexBufferElement_Texture0,
			eVertexBufferElementFormat_Float, 3);
		for(int i = 0; i < 4; ++i) mpScenePostQuad->AddIndex(i);
		mpScenePostQuad->AddVertexVec3f(eVertexBufferElement_Texture0,
			cVector3f(0.0f, 0.0f, 0.0f));
		mpScenePostQuad->AddVertexVec3f(eVertexBufferElement_Position,
			cVector3f(0.0f, 0.0f, 0.0f));
		mpScenePostQuad->AddVertexVec3f(eVertexBufferElement_Texture0,
			cVector3f(1.0f, 0.0f, 0.0f));
		mpScenePostQuad->AddVertexVec3f(eVertexBufferElement_Position,
			cVector3f(1.0f, 0.0f, 0.0f));
		mpScenePostQuad->AddVertexVec3f(eVertexBufferElement_Texture0,
			cVector3f(1.0f, 1.0f, 0.0f));
		mpScenePostQuad->AddVertexVec3f(eVertexBufferElement_Position,
			cVector3f(1.0f, 1.0f, 0.0f));
		mpScenePostQuad->AddVertexVec3f(eVertexBufferElement_Texture0,
			cVector3f(0.0f, 1.0f, 0.0f));
		mpScenePostQuad->AddVertexVec3f(eVertexBufferElement_Position,
			cVector3f(0.0f, 1.0f, 0.0f));
		if(!mpScenePostQuad->Compile(0))
		{
			Error("Vita scene post: the full-screen quad did not validate.\n");
			DestroyScenePostResources();
			return false;
		}

#if defined(HPL2_PS3)
		CreatePs3SceneSets();
#endif
		return true;
	}

#if defined(HPL2_PS3)
	void cRendererVitaForward::DestroyPs3SceneSet(cPs3SceneSet& aSet)
	{
		if(aSet.mpDepthTexture) mpGraphics->DestroyTexture(aSet.mpDepthTexture);
		if(aSet.mpResolveFrameBuffer) mpGraphics->DestroyFrameBuffer(aSet.mpResolveFrameBuffer);
		if(aSet.mpResolve) mpGraphics->DestroyTexture(aSet.mpResolve);
		if(aSet.mpFrameBuffer) mpGraphics->DestroyFrameBuffer(aSet.mpFrameBuffer);
		if(aSet.mpDepth) mpGraphics->DestoroyDepthStencilBuffer(aSet.mpDepth);
		if(aSet.mpColor) mpGraphics->DestroyTexture(aSet.mpColor);
	}

	// Smallest first. Without room for a size, the others still work.
	void cRendererVitaForward::CreatePs3SceneSets()
	{
		cPs3SceneSet main = { mPerformanceSettings.mlSceneWidth, mPerformanceSettings.mlSceneHeight,
			mpSceneColorTexture, mpSceneDepthBuffer, mpSceneFrameBuffer,
			mpSceneEffectsResolveTexture, mpSceneEffectsResolveFrameBuffer, NULL };
		mvPs3SceneSets.clear();
		mlPs3SceneSet = 0;
		static const int vSizes[][2] = { { 848, 480 }, { 1024, 576 }, { 1152, 648 }, { 1280, 720 } };
		// The largest one owns the memory that the other added sizes use too.
		const cPs3SceneSet* pOwner = NULL;
		cPs3SceneSet owner;
		for(int i = 3; i >= 0; --i)
		{
			if(vSizes[i][0] == main.mlWidth)
			{
				mvPs3SceneSets.insert(mvPs3SceneSets.begin(), main);
				continue;
			}
			if(PS3DynamicScene() == false) continue;
			cPs3SceneSet set = { vSizes[i][0], vSizes[i][1], NULL, NULL, NULL, NULL, NULL };
			const cVector3l vSize(set.mlWidth, set.mlHeight, 1);
			const tString sName = "Ps3Scene" + cString::ToString(set.mlHeight);
			set.mpColor = mpGraphics->CreateTexture(sName, eTextureType_2D, eTextureUsage_RenderTarget);
			set.mpResolve = mpGraphics->CreateTexture(sName + "Resolve", eTextureType_2D, eTextureUsage_RenderTarget);
			bool bOk = set.mpColor && set.mpResolve &&
				(pOwner ? PS3ShareTexture(set.mpColor, owner.mpColor, vSize.x, vSize.y) &&
					PS3ShareTexture(set.mpResolve, owner.mpResolve, vSize.x, vSize.y) :
				set.mpColor->CreateFromRawData(vSize, ePixelFormat_RGBA, NULL) &&
					set.mpResolve->CreateFromRawData(vSize, ePixelFormat_RGBA, NULL));
			if(bOk)
			{
				set.mpColor->SetFilter(eTextureFilter_Bilinear);
				set.mpColor->SetWrapSTR(eTextureWrap_ClampToEdge);
				set.mpResolve->SetFilter(eTextureFilter_Bilinear);
				set.mpResolve->SetWrapSTR(eTextureWrap_ClampToEdge);
				gpPS3DepthOwner = pOwner ? owner.mpDepth : NULL;
				set.mpDepth = mpGraphics->CreateDepthStencilBuffer(cVector2l(set.mlWidth, set.mlHeight), 16, 0, false);
				gpPS3DepthOwner = NULL;
				set.mpFrameBuffer = mpGraphics->CreateFrameBuffer(sName + "Buffer");
				set.mpResolveFrameBuffer = mpGraphics->CreateFrameBuffer(sName + "ResolveBuffer");
				bOk = set.mpDepth && set.mpFrameBuffer && set.mpResolveFrameBuffer;
			}
			if(bOk)
			{
				set.mpFrameBuffer->SetTexture2D(0, set.mpColor);
				set.mpFrameBuffer->SetDepthStencilBuffer(set.mpDepth);
				set.mpResolveFrameBuffer->SetTexture2D(0, set.mpResolve);
				bOk = set.mpFrameBuffer->CompileAndValidate() && set.mpResolveFrameBuffer->CompileAndValidate();
			}
			if(bOk)
			{
				if(pOwner == NULL) { owner = set; pOwner = &owner; }
				mvPs3SceneSets.insert(mvPs3SceneSets.begin(), set);
			}
			else
			{
				Warning("PS3: no scene targets of %dx%d\n", set.mlWidth, set.mlHeight);
				DestroyPs3SceneSet(set);
			}
		}
		for(size_t i = 0; i < mvPs3SceneSets.size(); ++i)
			if(mvPs3SceneSets[i].mlWidth == main.mlWidth) mlPs3SceneSet = (int)i;
		Log("[ps3] %d scene sizes, starting at %dx%d\n", (int)mvPs3SceneSets.size(), main.mlWidth, main.mlHeight);
	}

	void cRendererVitaForward::SelectPs3SceneSet(int alSet)
	{
		const cPs3SceneSet& set = mvPs3SceneSets[alSet];
		mlPs3SceneSet = alSet;
		mPerformanceSettings.mlSceneWidth = set.mlWidth;
		mPerformanceSettings.mlSceneHeight = set.mlHeight;
		mpSceneColorTexture = set.mpColor;
		mpSceneDepthBuffer = set.mpDepth;
		mpSceneFrameBuffer = set.mpFrameBuffer;
		mpSceneEffectsResolveTexture = set.mpResolve;
		mpSceneEffectsResolveFrameBuffer = set.mpResolveFrameBuffer;
	}

	void cRendererVitaForward::UpdatePs3SceneSize()
	{
		if(mvPs3SceneSets.size() < 2) return;
		// The measured frames are a few frames old, so let a new size settle.
		static int lSettle = 0, lRoom = 0, lOver = 0;
		const float fMs = PS3LastGpuFrameMs();
		PS3ProfSceneLines(mPerformanceSettings.mlSceneHeight);
		if(lSettle > 0) { --lSettle; return; }
		if(fMs <= 0) return;

		// The display shows a frame for two refreshes with the 30 fps limit.
		const float fBudget = PS3FrameLocked() ? 33.3f : 16.7f;
		const cPs3SceneSet& now = mvPs3SceneSets[mlPs3SceneSet];
		int lNew = mlPs3SceneSet;
		lOver = fMs > fBudget * 0.86f ? lOver + 1 : 0;
		if(mlPs3SceneSet > 0 && (lOver >= 2 || fMs > fBudget * 0.95f))
			lNew = mlPs3SceneSet - 1;
		else if(mlPs3SceneSet + 1 < (int)mvPs3SceneSets.size())
		{
			const cPs3SceneSet& next = mvPs3SceneSets[mlPs3SceneSet + 1];
			const float fNext = fMs * (float)(next.mlWidth * next.mlHeight) / (float)(now.mlWidth * now.mlHeight);
			lRoom = fNext < fBudget * 0.76f ? lRoom + 1 : 0;
			if(lRoom >= 45) lNew = mlPs3SceneSet + 1;
		}
		if(lNew == mlPs3SceneSet) return;
		SelectPs3SceneSet(lNew);
		lSettle = 6; lRoom = 0; lOver = 0;
	}
#endif

	void cRendererVitaForward::DestroyScenePostResources()
	{
#if defined(HPL2_PS3)
		// The set in use is destroyed below.
		for(size_t i = 0; i < mvPs3SceneSets.size(); ++i)
			if(mvPs3SceneSets[i].mpColor != mpSceneColorTexture) DestroyPs3SceneSet(mvPs3SceneSets[i]);
			else if(mvPs3SceneSets[i].mpDepthTexture) mpGraphics->DestroyTexture(mvPs3SceneSets[i].mpDepthTexture);
		mvPs3SceneSets.clear();
#endif
		mbScenePostFrameActive = false;
		mbScenePostResourcesReady = false;
		InvalidateImageTrailHistory();
		mpImageTrailWorld = NULL;
		if(mpScenePostQuad) hplDelete(mpScenePostQuad);
		mpScenePostQuad = NULL;
		for(int i = 0; i < 2; ++i)
		{
			if(mpBloomFrameBuffers[i])
				mpGraphics->DestroyFrameBuffer(mpBloomFrameBuffers[i]);
			if(mpBloomTextures[i])
				mpGraphics->DestroyTexture(mpBloomTextures[i]);
			mpBloomFrameBuffers[i] = NULL;
			mpBloomTextures[i] = NULL;
		}
		if(mpImageTrailHistoryFrameBuffer)
			mpGraphics->DestroyFrameBuffer(mpImageTrailHistoryFrameBuffer);
		if(mpImageTrailHistoryTexture)
			mpGraphics->DestroyTexture(mpImageTrailHistoryTexture);
		if(mpSceneEffectsResolveFrameBuffer)
			mpGraphics->DestroyFrameBuffer(mpSceneEffectsResolveFrameBuffer);
		if(mpSceneEffectsResolveTexture)
			mpGraphics->DestroyTexture(mpSceneEffectsResolveTexture);
		if(mpSceneFrameBuffer)
			mpGraphics->DestroyFrameBuffer(mpSceneFrameBuffer);
		if(mpSceneDepthBuffer)
			mpGraphics->DestoroyDepthStencilBuffer(mpSceneDepthBuffer);
		if(mpSceneColorTexture)
			mpGraphics->DestroyTexture(mpSceneColorTexture);
#if defined(HPL2_PS3)
		DestroyPs3Shadows();
		if(mpPs3AoFrameBuffer) mpGraphics->DestroyFrameBuffer(mpPs3AoFrameBuffer);
		if(mpPs3AoColor) mpGraphics->DestroyTexture(mpPs3AoColor);
		if(mpPs3BehindWater) mpGraphics->DestroyTexture(mpPs3BehindWater);
		mpPs3BehindWater = NULL;
#endif
		mpSceneFrameBuffer = NULL;
		mpSceneDepthBuffer = NULL;
		mpSceneColorTexture = NULL;
		mpImageTrailHistoryFrameBuffer = NULL;
		mpImageTrailHistoryTexture = NULL;
		mpSceneEffectsResolveFrameBuffer = NULL;
		mpSceneEffectsResolveTexture = NULL;
	}

	bool cRendererVitaForward::SetScenePostFrameBuffer(
		iFrameBuffer *apFrameBuffer, bool abRequestedDisplayTarget)
	{
		SetFrameBuffer(apFrameBuffer, abRequestedDisplayTarget, false);
		return mpLowLevelGraphics->GetCurrentFrameBuffer() == apFrameBuffer;
	}

	bool cRendererVitaForward::BeginScenePostProcess()
	{
		mbScenePostFrameActive = false;
		mbSkipImageTrailAccumulationThisFrame = false;
		if(mpImageTrailWorld != mpCurrentWorld)
		{
			mpImageTrailWorld = mpCurrentWorld;
			InvalidateImageTrailHistory();
		}
		if(!mbScenePostResourcesReady || mpCurrentRenderTarget == NULL ||
			mpCurrentSettings == NULL)
			return false;

#if defined(HPL2_PS3)
		if(mpCurrentRenderTarget->mpFrameBuffer == NULL && mpCurrentSettings->mbIsReflection == false)
			UpdatePs3SceneSize();
#endif
		cVitaForwardPostInputs inputs;
		inputs.mlTargetX = mpCurrentRenderTarget->mvPos.x;
		inputs.mlTargetY = mpCurrentRenderTarget->mvPos.y;
		inputs.mlTargetWidth = mvRenderTargetSize.x;
		inputs.mlTargetHeight = mvRenderTargetSize.y;
		inputs.mlMaximumTextureUnits =
			mpLowLevelGraphics->GetCaps(eGraphicCaps_MaxTextureImageUnits);
		inputs.mbRequestedTargetIsDisplay =
			mpCurrentRenderTarget->mpFrameBuffer == NULL;
		inputs.mbReflectionView = mpCurrentSettings->mbIsReflection;
		inputs.mbStandardPostChainActive = mbSendFrameBufferToPostEffects;
		cVitaForwardPostPlan plan;
		if(!VitaForwardBuildPostPlan(inputs, mPerformanceSettings, plan))
		{
#if defined(HPL2_PS3)
			static int lPlanFailLogs = 0;
			if(lPlanFailLogs < 3)
			{
				++lPlanFailLogs;
				Log(" [ps3] scene post plan refused: target %d,%d %dx%d display=%d "
					"reflection=%d postchain=%d texunits=%d\n",
					inputs.mlTargetX, inputs.mlTargetY, inputs.mlTargetWidth,
					inputs.mlTargetHeight, (int)inputs.mbRequestedTargetIsDisplay,
					(int)inputs.mbReflectionView, (int)inputs.mbStandardPostChainActive,
					inputs.mlMaximumTextureUnits);
			}
#endif
			return false;
		}

		if(!SetScenePostFrameBuffer(mpSceneFrameBuffer, false))
		{
			FailScenePostProcess("scene-color begin", false);
			return false;
		}
		mbScenePostFrameActive = true;
		mpLowLevelGraphics->SetClearColor(mpCurrentSettings->mClearColor);
		mpLowLevelGraphics->SetClearDepth(1.0f);
		ClearFrameBuffer(eClearFrameBufferFlag_Color |
			eClearFrameBufferFlag_Depth, false);
		return true;
	}

#if defined(HPL2_PS3)
	cVector3f cRendererVitaForward::GetPs3DepthScale(float& afBias) const
	{
		// 1 / distance = (2 * depth - 1 + m22) / m23, depth from its bytes.
		const cMatrixf& mtxProjection = mpCurrentFrustum->GetProjectionMatrix();
		const float fDepth = 2.0f / mtxProjection.m[2][3] * 255.0f / 16777215.0f;
		afBias = (mtxProjection.m[2][2] - 1.0f) / mtxProjection.m[2][3];
		return cVector3f(fDepth * 65536.0f, fDepth * 256.0f, fDepth);
	}

	static bool PS3AaCreateFor(cGraphics *apGraphics, iTexture *&apTexture,
		const cVitaForwardPerformanceSettings& aSettings)
	{
		static bool bTried = false;
		if(bTried) return PS3AaRunning();
		bTried = true;
		if(PS3DynamicScene()) return false;
		apTexture = apGraphics->CreateTexture("Ps3Aa", eTextureType_2D, eTextureUsage_RenderTarget);
		if(apTexture == NULL || !apTexture->CreateFromRawData(
			cVector3l(aSettings.mlSceneWidth, aSettings.mlSceneHeight, 1), ePixelFormat_RGBA, NULL)) return false;
		apTexture->SetFilter(eTextureFilter_Bilinear);
		apTexture->SetWrapSTR(eTextureWrap_ClampToEdge);
		return PS3AaCreate(apTexture);
	}

	void cRendererVitaForward::DrawPs3Occlusion()
	{
		static const int lStrength = PS3ConfigNumber("ssao.cfg", 0);	// percent, costs about 6 ms
		const bool bSpu = PS3AaShadeWanted();	// the SPUs do it, this only copies the depth
		if((bSpu == false && (lStrength <= 0 || PS3AaRunning())) || (bSpu && mpCurrentSettings->mbIsReflection) || mbScenePostFrameActive == false ||
			Ps3FastEffectsEnabled() == false || mvPs3SceneSets.empty() ||
			mpCurrentSettings->mbIsReflection) return;
		cPs3SceneSet& set = mvPs3SceneSets[mlPs3SceneSet];
		if(mbPs3AoTried == false)
		{
			mbPs3AoTried = true;
			const cVector3l vSize(640, 360, 1);	// half of the biggest scene
			mpPs3AoColor = mpGraphics->CreateTexture("Ps3Ao", eTextureType_2D, eTextureUsage_RenderTarget);
			mpPs3AoFrameBuffer = mpGraphics->CreateFrameBuffer("Ps3Ao");
			bool bOk = mpPs3AoColor && mpPs3AoFrameBuffer &&
				mpPs3AoColor->CreateFromRawData(vSize, ePixelFormat_RGBA, NULL);
			if(bOk)
			{
				mpPs3AoColor->SetFilter(eTextureFilter_Bilinear);
				mpPs3AoColor->SetWrapSTR(eTextureWrap_ClampToEdge);
				mpPs3AoFrameBuffer->SetTexture2D(0, mpPs3AoColor);
				bOk = mpPs3AoFrameBuffer->CompileAndValidate();
			}
			if(bOk == false)
			{
				Warning("PS3: no memory for ambient occlusion\n");
				if(mpPs3AoFrameBuffer) mpGraphics->DestroyFrameBuffer(mpPs3AoFrameBuffer);
				if(mpPs3AoColor) mpGraphics->DestroyTexture(mpPs3AoColor);
				mpPs3AoFrameBuffer = NULL;
				mpPs3AoColor = NULL;
			}
		}
		if(mpPs3AoFrameBuffer == NULL) return;
		if(set.mpDepthTexture == NULL)
		{
			set.mpDepthTexture = mpGraphics->CreateTexture("Ps3SceneDepth",
				eTextureType_2D, eTextureUsage_RenderTarget);
			if(set.mpDepthTexture == NULL || !PS3ShareDepth(set.mpDepthTexture, set.mpDepth, false))
			{
				mpGraphics->DestroyFrameBuffer(mpPs3AoFrameBuffer);
				mpPs3AoFrameBuffer = NULL;
				return;
			}
			set.mpDepthTexture->SetFilter(eTextureFilter_Nearest);
			set.mpDepthTexture->SetWrapSTR(eTextureWrap_ClampToEdge);
		}
		if(bSpu)
		{
			cPs3FastEffect *pCopy = GetPs3FastEffect(ePs3FastEffect_Occlusion, 2);
			if(pCopy == NULL || set.mlWidth != 1280 || set.mlHeight != 720 ||
				!SetScenePostFrameBuffer(mpPs3AoFrameBuffer, false)) return;
			SetupScenePostDraw(pCopy->mpProgram);
			SetTexture(0, set.mpDepthTexture);
			SetTextureRange(NULL, 1);
			DrawCurrent();
			SetTextureRange(NULL, 0);
			SetScenePostFrameBuffer(mpSceneFrameBuffer, false);

			const cMatrixf& mtxProj = mpCurrentFrustum->GetProjectionMatrix();
			cPS3AaShade shade;
			shade.mpDepth = mpPs3AoColor;
			shade.mfDepthScale = GetPs3DepthScale(shade.mfDepthBias).z / 255.0f;
			shade.mfFocal = 0.25f * 720.0f * mtxProj.m[1][1];
			shade.mfRadius = 0.5f * shade.mfFocal;
			float fEnd = 25.0f;
			if(mpCurrentWorld->GetFogActive())
				fEnd = cMath::Clamp(mpCurrentWorld->GetFogEnd() * 0.7f, 2.0f, fEnd);
			shade.mfFadeScale = -2.0f / fEnd;
			shade.mfFadeBias = 2.0f;
			// The sanity effect bends the picture, but not the depth.
			shade.mfStrength = 1.0f - cMath::Min(
				cMath::Max(mfInsanityWaveAlpha, mfInsanityZoomAlpha) * 3.0f, 1.0f);
			PS3AaShade(shade);
			SetVertexBuffer(NULL);
			SetProgram(NULL);
			SetCullActive(true);
			SetDepthTest(true);
			SetFrustumProjection(mpCurrentFrustum);
			return;
		}
		cPs3FastEffect *pFind = GetPs3FastEffect(ePs3FastEffect_Occlusion, 0);
		cPs3FastEffect *pApply = GetPs3FastEffect(ePs3FastEffect_Occlusion, 1);
		if(pFind == NULL || pApply == NULL) return;

		const cMatrixf mtxProjection = mpCurrentFrustum->GetProjectionMatrix();
		const float fWidth = (float)set.mlWidth, fHeight = (float)set.mlHeight;
		if(!SetScenePostFrameBuffer(mpPs3AoFrameBuffer, false)) return;
		SetupScenePostDraw(pFind->mpProgram);
		pFind->mpProgram->SetVec4f(pFind->mvVars[cPs3FastEffect::eAoTexel],
			1.0f / fWidth, 1.0f / fHeight, fWidth, fHeight);
		float fBias;
		const cVector3f vScale = GetPs3DepthScale(fBias);
		pFind->mpProgram->SetVec4f(pFind->mvVars[cPs3FastEffect::eAoDepth],
			vScale.x, vScale.y, vScale.z, fBias);
		const float fRadius = 0.5f;
		float fEnd = 25.0f;
		if(mpCurrentWorld->GetFogActive())
			fEnd = cMath::Clamp(mpCurrentWorld->GetFogEnd() * 0.7f, 2.0f, fEnd);
		pFind->mpProgram->SetVec4f(pFind->mvVars[cPs3FastEffect::eAoRadius],
			fRadius * 0.5f * fHeight * mtxProjection.m[1][1], 1.0f / fRadius,
			-2.0f / fEnd, 2.0f);
		SetTexture(0, set.mpDepthTexture);
		SetTextureRange(NULL, 1);
		DrawCurrent();

		SetTextureRange(NULL, 0);
		SetScenePostFrameBuffer(mpSceneFrameBuffer, false);
		SetupScenePostDraw(pApply->mpProgram);
		SetBlendMode(eMaterialBlendMode_PremulAlpha);
		pApply->mpProgram->SetVec4f(pApply->mvVars[cPs3FastEffect::eAoTexel],
			1.0f / 640.0f, 1.0f / 360.0f, 640.0f, 360.0f);
		pApply->mpProgram->SetVec4f(pApply->mvVars[cPs3FastEffect::eAoRadius],
			(float)lStrength * 0.01f, 0.0f, 0.0f, 0.0f);
		mpPs3DepthTexture = set.mpDepthTexture;
		mlPs3DepthFrame = GetRenderFrameCount();
		SetTexture(0, mpPs3AoColor);
		SetTextureRange(NULL, 1);
		DrawCurrent();

		SetTextureRange(NULL, 0);
		SetVertexBuffer(NULL);
		SetProgram(NULL);
		SetBlendMode(eMaterialBlendMode_None);
		SetCullActive(true);
		SetDepthTest(true);
		SetFrustumProjection(mpCurrentFrustum);
	}
#endif

	void cRendererVitaForward::SetupScenePostDraw(iGpuProgram *apProgram)
	{
		SetDepthTest(false);
		SetDepthWrite(false);
		SetCullActive(false);
		SetScissorActive(false);
		SetBlendMode(eMaterialBlendMode_None);
		SetAlphaMode(eMaterialAlphaMode_Solid);
		SetChannelMode(eMaterialChannelMode_RGBA);
		SetFlatProjection(cVector2f(1.0f, 1.0f), -1.0f, 1.0f);
		SetProgram(apProgram);
		SetVertexBuffer(mpScenePostQuad);
	}

	void cRendererVitaForward::DrawSceneComposite(iTexture *apSceneTexture,
		bool abRecordDiagnostics)
	{
#if !defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		(void)abRecordDiagnostics;
#endif
		iTexture *pSceneTexture = apSceneTexture != NULL
			? apSceneTexture : mpSceneColorTexture;
#if defined(HPL2_PS3)
		/* This pass covers every display pixel, two million of them at 1080p,
		 * so the curve is picked here instead of in the shader. */
		float fPs3Blend = 0.0f;
		const int lPs3Curve = mbPs3GammaResolved ? 0 : GetPs3GammaCurve(fPs3Blend);
		cPs3FastEffect *pPs3Fast = Ps3FastEffectsEnabled()
			? GetPs3FastEffect(ePs3FastEffect_Composite, lPs3Curve) : NULL;
		SetupScenePostDraw(pPs3Fast ? pPs3Fast->mpProgram : mpSceneCompositeProgram);
		if(pPs3Fast) pPs3Fast->mpProgram->SetFloat(
			pPs3Fast->mvVars[cPs3FastEffect::eBlend], fPs3Blend);
		else
#else
		SetupScenePostDraw(mpSceneCompositeProgram);
#endif
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		const float fInverseGamma = VitaForwardCompositeAbInverseGamma(
			mpLowLevelGraphics->GetGammaCorrection(),
			mbCompositeGammaEnabledForDiagnostics);
		if(abRecordDiagnostics)
		{
			mbLastCompositeActiveForDiagnostics = true;
			mbLastEffectsCompositeForDiagnostics = false;
		}
		mpSceneCompositeProgram->SetFloat(mSceneCompositeVars.mlInverseGamma,
			fInverseGamma);
#else
		mpSceneCompositeProgram->SetFloat(mSceneCompositeVars.mlInverseGamma,
			VitaForwardCompositeInverseGamma(
				mpLowLevelGraphics->GetGammaCorrection()));
#endif
		SetTexture(0, pSceneTexture);
		SetTextureRange(NULL, 1);
		DrawCurrent();
		SetTextureRange(NULL, 0);
		SetVertexBuffer(NULL);
		SetProgram(NULL);
		SetCullActive(true);
		SetDepthTest(true);
		SetDepthWrite(true);
		SetNormalFrustumProjection();
	}

	bool cRendererVitaForward::HasVisibleSceneEffects() const
	{
		return mpSceneEffectsCompositeProgram != NULL &&
			(mfInsanityWaveAlpha > 0.0001f ||
			 mfInsanityZoomAlpha > 0.0001f ||
			 mfRadialBlurSize > 0.0001f || mfSepiaAmount > 0.0001f);
	}

	bool cRendererVitaForward::HasVisibleImageTrail() const
	{
		return mpImageTrailAccumProgram != NULL &&
			mpImageTrailHistoryTexture != NULL &&
			mpImageTrailHistoryFrameBuffer != NULL &&
			mfImageTrailAmount > 0.0001f;
	}

	void cRendererVitaForward::DrawSceneEffectsComposite(
		iTexture *apSceneTexture,
		bool abApplyDistortion,
		bool abApplyFinalGamma)
	{
		iTexture *pSceneTexture = apSceneTexture != NULL
			? apSceneTexture : mpSceneColorTexture;
#if defined(HPL2_PS3)
		float fPs3Blend = 0.0f;
		const int lPs3Curve = GetPs3GammaCurve(fPs3Blend);
		const bool bPs3Distort = abApplyDistortion &&
			(mfInsanityWaveAlpha > 0.0001f || mfInsanityZoomAlpha > 0.0001f);
		static const bool bPs3Edges = PS3ConfigNumber("noedges.cfg", 1) == 0;
		cPs3FastEffect *pPs3Fast = Ps3FastEffectsEnabled() && !abApplyFinalGamma
			? GetPs3FastEffect(ePs3FastEffect_SceneEffects,
				(bPs3Distort ? 1 : 0) | (mfRadialBlurSize > 0.0001f ? 2 : 0) |
				(mfSepiaAmount > 0.0001f ? 4 : 0) |
				(lPs3Curve == 1 ? 8 : 0) | (mbPs3BloomReady ? 16 : 0) |
				(bPs3Edges ? 32 : 0)) : NULL;
		mbPs3GammaResolved = pPs3Fast != NULL && lPs3Curve == 1;
		SetupScenePostDraw(pPs3Fast ? pPs3Fast->mpProgram :
			mpSceneEffectsCompositeProgram);
		if(pPs3Fast)
		{
			iGpuProgram *pProgram = pPs3Fast->mpProgram;
			const int *pVars = pPs3Fast->mvVars;
			const float fWidth = (float)mPerformanceSettings.mlSceneWidth;
			const float fHeight = (float)mPerformanceSettings.mlSceneHeight;
			pProgram->SetVec2f(pVars[cPs3FastEffect::eSceneTexel],
				1.0f / fWidth, 1.0f / fHeight);
			pProgram->SetVec2f(pVars[cPs3FastEffect::eDistortionTimeBlend],
				mfInsanityTime, mfInsanityAnimationBlend);
			pProgram->SetVec2f(pVars[cPs3FastEffect::eDistortionAlpha],
				mfInsanityWaveAlpha, mfInsanityZoomAlpha);
			pProgram->SetVec2f(pVars[cPs3FastEffect::eSceneSize], fWidth, fHeight);
			// step = middle direction * (distance * 2 - start) * size, at 2/3
			pProgram->SetVec2f(pVars[cPs3FastEffect::eRadial],
				mfRadialBlurSize * 4.0f / 3.0f, mfRadialBlurSize *
				mfRadialBlurStartDistance * fWidth * 2.0f / 3.0f);
			pProgram->SetFloat(pVars[cPs3FastEffect::eSepiaAmount], mfSepiaAmount);
			pProgram->SetFloat(pVars[cPs3FastEffect::eBlend], fPs3Blend);
		}
#else
		SetupScenePostDraw(mpSceneEffectsCompositeProgram);
#endif
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		const float fInverseGamma = abApplyFinalGamma
			? VitaForwardCompositeAbInverseGamma(
				mpLowLevelGraphics->GetGammaCorrection(),
				mbCompositeGammaEnabledForDiagnostics)
			: VitaForwardInternalEffectsInverseGamma();
		mbLastCompositeActiveForDiagnostics = true;
		mbLastEffectsCompositeForDiagnostics = true;
		mpSceneEffectsCompositeProgram->SetFloat(
			mSceneEffectsCompositeVars.mlInverseGamma, fInverseGamma);
#else
		mpSceneEffectsCompositeProgram->SetFloat(
			mSceneEffectsCompositeVars.mlInverseGamma,
			abApplyFinalGamma
				? VitaForwardCompositeInverseGamma(
					mpLowLevelGraphics->GetGammaCorrection())
				: VitaForwardInternalEffectsInverseGamma());
#endif
		mpSceneEffectsCompositeProgram->SetVec2f(
			mSceneEffectsCompositeVars.mlSceneTexel,
			1.0f / (float)mPerformanceSettings.mlSceneWidth,
			1.0f / (float)mPerformanceSettings.mlSceneHeight);
		mpSceneEffectsCompositeProgram->SetVec2f(
			mSceneEffectsCompositeVars.mlDistortionTimeBlend,
			mfInsanityTime, mfInsanityAnimationBlend);
		mpSceneEffectsCompositeProgram->SetVec2f(
			mSceneEffectsCompositeVars.mlDistortionAlpha,
			abApplyDistortion ? mfInsanityWaveAlpha : 0.0f,
			abApplyDistortion ? mfInsanityZoomAlpha : 0.0f);
		mpSceneEffectsCompositeProgram->SetVec2f(
			mSceneEffectsCompositeVars.mlRadialBlur,
			mfRadialBlurSize, mfRadialBlurStartDistance);
		mpSceneEffectsCompositeProgram->SetFloat(
			mSceneEffectsCompositeVars.mlSepiaAmount, mfSepiaAmount);
		SetTexture(0, pSceneTexture);
		// GXM fragment samplers must always reference valid storage even when a
		// uniform branch makes the authored distortion maps unnecessary.  Missing
		// game data already forces both distortion alphas to zero in the setter;
		// the resolved scene is therefore a safe, deterministic fallback.
		SetTexture(1, mpInsanityAmpMap[0] != NULL ? mpInsanityAmpMap[0] :
			mpSceneColorTexture);
		SetTexture(2, mpInsanityAmpMap[1] != NULL ? mpInsanityAmpMap[1] :
			mpSceneColorTexture);
		SetTexture(3, mpInsanityZoomMap != NULL ? mpInsanityZoomMap :
			mpSceneColorTexture);
		SetTexture(4, mpSepiaColorMap != NULL ? mpSepiaColorMap :
			mpSceneColorTexture);
#if defined(HPL2_PS3)
		SetTexture(5, mpBloomTextures[0]);
		SetTextureRange(NULL, 6);
#else
		SetTextureRange(NULL, 5);
#endif
		DrawCurrent();
		SetTextureRange(NULL, 0);
		SetVertexBuffer(NULL);
		SetProgram(NULL);
		SetCullActive(true);
		SetDepthTest(true);
		SetDepthWrite(true);
		SetNormalFrustumProjection();
	}

	void cRendererVitaForward::DrawImageTrailAccumulation(float afSourceAlpha)
	{
#if defined(HPL2_PS3)
		cPs3FastEffect *pPs3Fast = Ps3FastEffectsEnabled()
			? GetPs3FastEffect(ePs3FastEffect_ImageTrail,
				mfInsanityWaveAlpha > 0.0001f || mfInsanityZoomAlpha > 0.0001f
					? 1 : 0) : NULL;
		SetupScenePostDraw(pPs3Fast ? pPs3Fast->mpProgram : mpImageTrailAccumProgram);
		if(pPs3Fast)
		{
			iGpuProgram *pProgram = pPs3Fast->mpProgram;
			const int *pVars = pPs3Fast->mvVars;
			pProgram->SetVec2f(pVars[cPs3FastEffect::eSceneTexel],
				1.0f / (float)mPerformanceSettings.mlSceneWidth,
				1.0f / (float)mPerformanceSettings.mlSceneHeight);
			pProgram->SetVec2f(pVars[cPs3FastEffect::eDistortionTimeBlend],
				mfInsanityTime, mfInsanityAnimationBlend);
			pProgram->SetVec2f(pVars[cPs3FastEffect::eDistortionAlpha],
				mfInsanityWaveAlpha, mfInsanityZoomAlpha);
			pProgram->SetFloat(pVars[cPs3FastEffect::eSourceAlpha],
				cMath::Clamp(afSourceAlpha, 0.0f, 1.0f));
		}
#else
		SetupScenePostDraw(mpImageTrailAccumProgram);
#endif
		mpImageTrailAccumProgram->SetVec2f(
			mImageTrailAccumVars.mlSceneTexel,
			1.0f / (float)mPerformanceSettings.mlSceneWidth,
			1.0f / (float)mPerformanceSettings.mlSceneHeight);
		mpImageTrailAccumProgram->SetVec2f(
			mImageTrailAccumVars.mlDistortionTimeBlend,
			mfInsanityTime, mfInsanityAnimationBlend);
		mpImageTrailAccumProgram->SetVec2f(
			mImageTrailAccumVars.mlDistortionAlpha,
			mfInsanityWaveAlpha, mfInsanityZoomAlpha);
		mpImageTrailAccumProgram->SetFloat(
			mImageTrailAccumVars.mlSourceAlpha,
			cMath::Clamp(afSourceAlpha, 0.0f, 1.0f));
		SetTexture(0, mpSceneColorTexture);
		SetTexture(1, mpInsanityAmpMap[0] != NULL ? mpInsanityAmpMap[0] :
			mpSceneColorTexture);
		SetTexture(2, mpInsanityAmpMap[1] != NULL ? mpInsanityAmpMap[1] :
			mpSceneColorTexture);
		SetTexture(3, mpInsanityZoomMap != NULL ? mpInsanityZoomMap :
			mpSceneColorTexture);
		SetTextureRange(NULL, 4);
		SetBlendMode(eMaterialBlendMode_Alpha);
		DrawCurrent();
		SetBlendMode(eMaterialBlendMode_None);
		SetTextureRange(NULL, 0);
		SetVertexBuffer(NULL);
		SetProgram(NULL);
		SetCullActive(true);
		SetDepthTest(true);
		SetDepthWrite(true);
		SetNormalFrustumProjection();
	}

	void cRendererVitaForward::FailScenePostProcess(const char *apStage,
		bool abAttemptVisibleComposite)
	{
		mbScenePostFrameActive = false;
		mbScenePostResourcesReady = false;
		if(!mbLoggedScenePostFailure)
		{
			Warning("Vita scene post failed during %s; disabling it and using "
				"the visible direct-render path on later frames.\n", apStage);
			mbLoggedScenePostFailure = true;
		}
		if(!abAttemptVisibleComposite || mpCurrentRenderTarget == NULL ||
			mpCurrentRenderTarget->mpFrameBuffer != NULL)
			return;
		if(SetScenePostFrameBuffer(NULL, true))
			DrawSceneComposite();
	}

	void cRendererVitaForward::RunScenePostProcess()
	{
		if(!mbScenePostFrameActive) return;
#if defined(HPL2_PS3)
		// The effects pass adds it, and only runs with that gamma curve.
		float fPs3BloomBlend;
		mbPs3BloomReady = PS3BloomEnabled() && PS3AaGlow() == false && mPerformanceSettings.mbNativeBloom &&
			Ps3FastEffectsEnabled() && GetPs3GammaCurve(fPs3BloomBlend) == 1 &&
			mpBloomThresholdProgram != NULL && mpBloomBlurProgram != NULL;
		if(mbPs3BloomReady)
#else
		if(mPerformanceSettings.mbNativeBloom)
#endif
		{
			if(!SetScenePostFrameBuffer(mpBloomFrameBuffers[0], false))
			{
				FailScenePostProcess("bloom downsample", true);
				return;
			}
			SetupScenePostDraw(mpBloomThresholdProgram);
			mpBloomThresholdProgram->SetVec2f(
				mBloomThresholdVars.mlSourceTexel,
				1.0f / (float)mPerformanceSettings.mlSceneWidth,
				1.0f / (float)mPerformanceSettings.mlSceneHeight);
			SetTexture(0, mpSceneColorTexture);
			SetTextureRange(NULL, 1);
			DrawCurrent();

			if(!SetScenePostFrameBuffer(mpBloomFrameBuffers[1], false))
			{
				FailScenePostProcess("horizontal bloom blur", true);
				return;
			}
			SetupScenePostDraw(mpBloomBlurProgram);
			mpBloomBlurProgram->SetVec2f(mBloomBlurVars.mlTexelStep,
				1.0f / (float)mPerformanceSettings.mlBloomWidth, 0.0f);
			SetTexture(0, mpBloomTextures[0]);
			SetTextureRange(NULL, 1);
			DrawCurrent();

			if(!SetScenePostFrameBuffer(mpBloomFrameBuffers[0], false))
			{
				FailScenePostProcess("vertical bloom blur", true);
				return;
			}
			SetupScenePostDraw(mpBloomBlurProgram);
			mpBloomBlurProgram->SetVec2f(mBloomBlurVars.mlTexelStep,
				0.0f, 1.0f / (float)mPerformanceSettings.mlBloomHeight);
			SetTexture(0, mpBloomTextures[1]);
			SetTextureRange(NULL, 1);
			DrawCurrent();
		}

		const bool bImageTrail = mbScenePostFrameActive &&
			HasVisibleImageTrail();
		if(bImageTrail)
			mfImageTrailPendingFrameTime += cMath::Max(mfCurrentFrameTime, 0.0f);
		else
			mfImageTrailPendingFrameTime = 0.0f;
		const bool bAccumulateImageTrail = bImageTrail &&
			!mbSkipImageTrailAccumulationThisFrame;
		if(bAccumulateImageTrail)
		{
			if(!SetScenePostFrameBuffer(mpImageTrailHistoryFrameBuffer, false))
			{
				InvalidateImageTrailHistory();
				FailScenePostProcess("image-trail accumulation", true);
				return;
			}
			const bool bClearHistory = mbImageTrailHistoryNeedsClear;
			if(bClearHistory)
			{
				mpLowLevelGraphics->SetClearColor(cColor(0.0f, 0.0f,
					0.0f, 0.0f));
				ClearFrameBuffer(eClearFrameBufferFlag_Color, false);
			}
			const float fSourceAlpha = bClearHistory ? 1.0f :
				PostEffectImageTrailSourceAlpha(mfImageTrailAmount,
					mfImageTrailPendingFrameTime);
			DrawImageTrailAccumulation(fSourceAlpha);
			mbImageTrailHistoryNeedsClear = false;
			mfImageTrailPendingFrameTime = 0.0f;
		}
		const bool bImageTrailHistoryReady = bImageTrail &&
			!mbImageTrailHistoryNeedsClear;

#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		if(mbCompositeProbeEnabledForDiagnostics)
		{
			const SceUInt64 probeStart = sceKernelGetSystemTimeWide();
			mpLowLevelGraphics->WaitAndFinishRendering();
			mlLastCompositePreFenceUsForDiagnostics =
				VitaForwardElapsedUs(probeStart);
		}
#endif
		// Distortion is already baked into persistent trail history. Radial blur and
		// sepia remain after the recurrence, matching the desktop effect order.
		const bool bHistoryNeedsFinalEffects =
			mpSceneEffectsCompositeProgram != NULL &&
			(mfRadialBlurSize > 0.0001f || mfSepiaAmount > 0.0001f);
#if defined(HPL2_PS3)
		/* The gamma curve is cheaper on the scene buffer than on the display,
		 * which has five times its pixels at 1080p. */
		mbPs3GammaResolved = false;
		float fPs3Blend;
#if defined(HPL2_PS3_FRAME_DUMPS)
		static const bool bPs3OldPath = PS3ConfigNumber("fxold.cfg", 0) != 0;	// with the frozen picture
#else
		const bool bPs3OldPath = false;
#endif
		const bool bNeedsFinalEffects = (bImageTrailHistoryReady
			? bHistoryNeedsFinalEffects : HasVisibleSceneEffects()) ||
			(((Ps3FastEffectsEnabled() && GetPs3GammaCurve(fPs3Blend) == 1) ||
			  // The trail is smaller than the scene, and the SPUs need the full size.
			  (bImageTrailHistoryReady && PS3AaNeeded() && bPs3OldPath == false)) &&
			 mpSceneEffectsResolveTexture != NULL &&
			 mpSceneEffectsResolveFrameBuffer != NULL &&
			 mpSceneEffectsCompositeProgram != NULL);
#else
		const bool bNeedsFinalEffects = bImageTrailHistoryReady
			? bHistoryNeedsFinalEffects : HasVisibleSceneEffects();
#endif
		iTexture *pFinalSceneTexture = bImageTrailHistoryReady
			? mpImageTrailHistoryTexture : mpSceneColorTexture;
		const bool bApplyFinalDistortion = !bImageTrailHistoryReady;
		bool bInternalEffectsResolved = false;
		if(bNeedsFinalEffects && mpSceneEffectsResolveTexture != NULL &&
			mpSceneEffectsResolveFrameBuffer != NULL)
		{
			if(SetScenePostFrameBuffer(mpSceneEffectsResolveFrameBuffer, false))
			{
				DrawSceneEffectsComposite(pFinalSceneTexture,
					bApplyFinalDistortion, false);
				bInternalEffectsResolved = true;
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
				mbLastInternalEffectsResolveForDiagnostics = true;
#endif
			}
			else if(!mbLoggedInternalEffectsResolveFailure)
			{
				Warning("Vita scene post: internal effects target selection "
					"failed; using the full-display fallback.\n");
				mbLoggedInternalEffectsResolveFailure = true;
			}
		}

#if defined(HPL2_PS3)
		iTexture *pPs3AaFrom = NULL;
		if(PS3AaCreateFor(mpGraphics, mpPs3AaTexture, mPerformanceSettings) && PS3AaNeeded() &&
			(bInternalEffectsResolved || bNeedsFinalEffects == false) &&
			mpCurrentSettings->mbIsReflection == false)
			pPs3AaFrom = bInternalEffectsResolved ? mpSceneEffectsResolveTexture : pFinalSceneTexture;
		// Without a picture from the frame before, show this one as it is.
		const bool bPs3AaShow = pPs3AaFrom && mlPs3AaFrame == GetRenderFrameCount() - 1 &&
			mbPs3AaGamma == mbPs3GammaResolved;
		if(bPs3AaShow) PS3AaWait();
#endif
		if(!SetScenePostFrameBuffer(NULL, true))
		{
			FailScenePostProcess("final display composite", false);
			return;
		}
#if defined(HPL2_PS3)
		if(bPs3AaShow) DrawSceneComposite(mpPs3AaTexture, false);
		else
#endif
		if(bInternalEffectsResolved)
		{
			// The effect target remains linear; final gamma is applied exactly once
			// here. Do not overwrite the per-frame effects diagnostic bit.
			DrawSceneComposite(mpSceneEffectsResolveTexture, false);
		}
		else if(bNeedsFinalEffects)
		{
			// Allocation or target selection failure retains the old visible path.
			DrawSceneEffectsComposite(pFinalSceneTexture,
				bApplyFinalDistortion, true);
		}
		else
			DrawSceneComposite(pFinalSceneTexture);
#if defined(HPL2_PS3)
		if(pPs3AaFrom)
		{
			// Only a picture that was taken may be shown in the next frame.
			if(PS3AaSend(pPs3AaFrom) || bPs3OldPath) mlPs3AaFrame = GetRenderFrameCount();
			mbPs3AaGamma = mbPs3GammaResolved;
		}
#endif
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		if(mbCompositeProbeEnabledForDiagnostics)
		{
			const SceUInt64 probeStart = sceKernelGetSystemTimeWide();
			mpLowLevelGraphics->WaitAndFinishRendering();
			mlLastCompositeFenceUsForDiagnostics =
				VitaForwardElapsedUs(probeStart);
		}
#endif
		mbScenePostFrameActive = false;
	}

	float cRendererVitaForward::GetSceneInverseGamma() const
	{
		return VitaForwardSceneInverseGamma(mbScenePostFrameActive,
			mpLowLevelGraphics->GetGammaCorrection());
	}

	void cRendererVitaForward::CopyToFrameBuffer()
	{
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mbLastCompositeActiveForDiagnostics = false;
		mbLastEffectsCompositeForDiagnostics = false;
		mbLastInternalEffectsResolveForDiagnostics = false;
		mlLastCompositePreFenceUsForDiagnostics = 0;
		mlLastCompositeFenceUsForDiagnostics = 0;
		const SceUInt64 start = sceKernelGetSystemTimeWide();
#endif
		{ PS3_RPROF("    rs: post"); RunScenePostProcess(); }
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mlLastPostProcessUs = VitaForwardElapsedUs(start);
#endif
	}

	void cRendererVitaForward::SetupRenderList()
	{
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		const SceUInt64 start = sceKernelGetSystemTimeWide();
#endif
		mpCurrentRenderList->Setup(mfCurrentFrameTime, mpCurrentFrustum);
		CheckForVisibleAndAddToList(
			mpCurrentWorld->GetRenderableContainer(eWorldContainerType_Static),
			eRenderableFlag_VisibleInNonReflection);
		CheckForVisibleAndAddToList(
			mpCurrentWorld->GetRenderableContainer(eWorldContainerType_Dynamic),
			eRenderableFlag_VisibleInNonReflection);

		mpCurrentRenderList->Compile(eRenderListCompileFlag_Diffuse |
			eRenderListCompileFlag_Decal |
			eRenderListCompileFlag_Translucent);
		mlLastSolidObjectCount = static_cast<unsigned int>(
			cMath::Max(mpCurrentRenderList->GetSolidObjectNum(), 0));
		mlLastTranslucentObjectCount = static_cast<unsigned int>(
			cMath::Max(mpCurrentRenderList->GetTransObjectNum(), 0));
		mlLastVisibleLightCount = static_cast<unsigned int>(
			cMath::Max(mpCurrentRenderList->GetLightNum(), 0));
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mlLastRenderListSetupUs = VitaForwardElapsedUs(start);
#endif
	}

	void cRendererVitaForward::RenderObjects()
	{
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mlLastSuppressedTranslucentObjectCount = 0;
		mlLastDirectLightObjectCount = 0;
		mlLastSuppressedDirectLightObjectCount = 0;
		mlLastFastLightMathObjectCount = 0;
		mlLastSelectiveLodDecalCandidateCount = 0;
		mlLastSelectiveLodDecalFadedCount = 0;
		mlLastSelectiveLodDecalCulledCount = 0;
		mlLastSelectiveLodParticleCandidateCount = 0;
		mlLastSelectiveLodParticleFadedCount = 0;
		mlLastSelectiveLodParticleCulledCount = 0;
		PruneSelectiveLodHistoryForDiagnostics();
#endif
		if(!BeginScenePostProcess())
		{
			// Reflection/sub-viewport renders and a failed post resource path still
			// need the base renderer's ordinary clear, which the Vita fast path
			// deliberately defers until the actual first target is known.
			SetFrameBuffer(mpCurrentRenderTarget->mpFrameBuffer, true, true);
			mpLowLevelGraphics->SetClearColor(mpCurrentSettings->mClearColor);
			mpLowLevelGraphics->SetClearDepth(1.0f);
			ClearFrameBuffer(eClearFrameBufferFlag_Color |
				eClearFrameBufferFlag_Depth, false);
		}
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		SceUInt64 phaseStart = sceKernelGetSystemTimeWide();
#endif
		{ PS3_RPROF("    rs: light lists"); BuildFrameLightLists(); }
#if defined(HPL2_PS3)
		{
			PS3_RPROF("    rs: spu light kick");
			if(gbLsPending) { ps3_lightsel_wait(); gbLsPending = false; }
			gbLsValid = false;
			gvLsLightEntries.clear();
			gvLsSpotEntries.clear();
			gvLsObjectPtrs.clear();
			gvLsHashKeys.clear();
			glLsCursor = 0;
			const std::vector<cVitaForwardLightBroadPhaseEntry>& entries =
				mvFrameLocalLightBroadPhaseStable;
			const int lSolids = mpCurrentRenderList->GetSolidObjectNum();
			const size_t lPadded = ((size_t)cMath::Max(lSolids, 0) + LS_CHUNK - 1) /
				LS_CHUNK * LS_CHUNK;
			if(lSolids > 0 && entries.size() <= LS_MAX_LIGHTS)
			{
				if(gpLsLights == NULL)
					gpLsLights = (ls_light_t*)memalign(128, LS_MAX_LIGHTS * sizeof(ls_light_t));
				if(lPadded > glLsCapacity)
				{
					free(gpLsObjects); free(gpLsResults);
					glLsCapacity = lPadded * 2;
					gpLsObjects = (ls_object_t*)memalign(128, glLsCapacity * sizeof(ls_object_t));
					gpLsResults = (ls_result_t*)memalign(128, glLsCapacity * sizeof(ls_result_t));
				}
				unsigned int lLights = 0;
				for(size_t i = 0; i < entries.size(); ++i)
				{
					iLight *pLight = static_cast<iLight*>(entries[i].mpStableId);
					if(pLight->GetLightType() != eLightType_Point)
					{
						gvLsSpotEntries.push_back(entries[i]);
						continue;
					}
					ls_light_t& l = gpLsLights[lLights];
					const cVector3f& vPos = pLight->GetWorldPosition();
					l.px = vPos.x; l.py = vPos.y; l.pz = vPos.z;
					l.radius = LightSelectionRadius(pLight);
					l.intensity = LightSelectionIntensity(pLight);
					l.falloff = (uint32_t)VitaForwardSanitizeFalloffMode(
						pLight->GetVitaFalloffMode());
					l.index = lLights;
					gvLsLightEntries.push_back(entries[i]);
					++lLights;
				}
				gvLsObjectPtrs.resize((size_t)lSolids);
				size_t lHashSize = 64;
				while(lHashSize < (size_t)lSolids * 2) lHashSize <<= 1;
				glLsHashMask = lHashSize - 1;
				gvLsHashKeys.assign(lHashSize, (iRenderable*)NULL);
				gvLsHashValues.resize(lHashSize);
				for(int i = 0; i < lSolids; ++i)
				{
					iRenderable *pObject = mpCurrentRenderList->GetSolidObject(i);
					gvLsObjectPtrs[(size_t)i] = pObject;
					for(size_t h = Ps3LsHash(pObject) & glLsHashMask; ;
						h = (h + 1) & glLsHashMask)
					{
						if(gvLsHashKeys[h] == pObject) break;
						if(gvLsHashKeys[h] == NULL)
						{
							gvLsHashKeys[h] = pObject;
							gvLsHashValues[h] = (unsigned int)i;
							break;
						}
					}
					cBoundingVolume *pBV = pObject->GetBoundingVolume();
					const cVector3f& vMin = pBV->GetMin();
					const cVector3f& vMax = pBV->GetMax();
					const cVector3f& vC = pBV->GetWorldCenter();
					ls_object_t& o = gpLsObjects[i];
					o.minx = vMin.x; o.miny = vMin.y; o.minz = vMin.z;
					o.maxx = vMax.x; o.maxy = vMax.y; o.maxz = vMax.z;
					o.cx = vC.x; o.cy = vC.y; o.cz = vC.z;
				}
				__sync_synchronize();
				gbLsPending = gpLsLights && gpLsObjects && gpLsResults &&
					ps3_lightsel_start(gpLsLights, lLights, gpLsObjects,
						gpLsResults, (unsigned)lSolids) != 0;
			}
		}
#endif
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mlLastLightListBuildUs = VitaForwardElapsedUs(phaseStart);
#endif
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		RenderFrameShadowMap();
#endif
#if defined(HPL2_PS3)
		{ PS3_RPROF("    rs: shadow maps"); RenderPs3Shadows(); }
#endif
		if(!mbLoggedFirstVisibleScene &&
			mpCurrentRenderList->GetSolidObjectNum() > 0)
		{
			Log("Vita forward first visible scene: solids=%d translucent=%d "
				"lights=%d (local=%d box=%d).\n",
				mpCurrentRenderList->GetSolidObjectNum(),
				mpCurrentRenderList->GetTransObjectNum(),
				mpCurrentRenderList->GetLightNum(),
				(int)mvFrameLocalLights.size(),
				(int)mvFrameBoxLights.size());
			mbLoggedFirstVisibleScene = true;
		}
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		phaseStart = sceKernelGetSystemTimeWide();
#endif
		{ PS3_RPROF("    rs: solids"); RenderSolidObjects(); }
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mlLastSolidPassUs = VitaForwardElapsedUs(phaseStart);
#endif

		// Register halo sources for backends that can answer non-blocking queries.
		// The translucent pass uses a depth-tested fallback when Vita cannot.
		{ PS3_RPROF("    rs: occlusion"); AssignAndRenderOcclusionQueryObjects(false, NULL, true); }

#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		phaseStart = sceKernelGetSystemTimeWide();
#endif
		{ PS3_RPROF("    rs: decals"); RenderDecals(); }
#if defined(HPL2_PS3)
		{ PS3_RPROF("    rs: corners"); DrawPs3Occlusion(); }
#endif
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mlLastDecalPassUs = VitaForwardElapsedUs(phaseStart);
#endif
		RunCallback(eRendererMessage_PostGBuffer);
		RenderSkyBox();
		RunCallback(eRendererMessage_PostSolid);
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		phaseStart = sceKernelGetSystemTimeWide();
#endif
		{ PS3_RPROF("    rs: translucent"); RenderTranslucent(); }
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mlLastTranslucentPassUs = VitaForwardElapsedUs(phaseStart);
#endif
		RunCallback(eRendererMessage_PostTranslucent);
	}

	void cRendererVitaForward::RenderSkyBox()
	{
		if(mpCurrentWorld == NULL || !mpCurrentWorld->GetSkyBoxActive() ||
			!mbSkyBoxProgramReady || mpSkyBoxProgram == NULL ||
			mpCurrentWorld->GetSkyBoxTexture() == NULL ||
			mpCurrentWorld->GetSkyBoxVertexBuffer() == NULL)
			return;

		START_RENDER_PASS(VitaSkyBox);

		SetDepthTest(true);
		SetDepthWrite(false);
		SetBlendMode(eMaterialBlendMode_None);
		SetAlphaMode(eMaterialAlphaMode_Solid);
		SetChannelMode(eMaterialChannelMode_RGBA);

		m_mtxSkyBox = cMatrixf::Identity;
		const float fFarClip = mpCurrentFrustum->GetFarPlane();
		const float fSide = std::sqrt((fFarClip * fFarClip) / 3.0f) * 0.95f;
		m_mtxSkyBox.m[0][0] = fSide;
		m_mtxSkyBox.m[1][1] = fSide;
		m_mtxSkyBox.m[2][2] = fSide;
		m_mtxSkyBox.SetTranslation(mpCurrentFrustum->GetOrigin());
		SetMatrix(&m_mtxSkyBox);

		SetProgram(mpSkyBoxProgram);
		mpSkyBoxProgram->SetColor4f(mSkyBoxVars.mlColor,
			mpCurrentWorld->GetSkyBoxColor());
		mpSkyBoxProgram->SetFloat(mSkyBoxVars.mlInverseGamma,
			GetSceneInverseGamma());
		SetTexture(0, mpCurrentWorld->GetSkyBoxTexture());
		SetTextureRange(NULL, 1);
		SetVertexBuffer(mpCurrentWorld->GetSkyBoxVertexBuffer());
		DrawCurrent();

		END_RENDER_PASS();
	}

	//////////////////////////////////////////////////////////////////////////
	// LIGHT SELECTION
	//////////////////////////////////////////////////////////////////////////

	void cRendererVitaForward::BuildFrameLightLists()
	{
#if defined(HPL2_PS3)
		++glPs3PriorityFrame;
#endif
		// This token also distinguishes multiple render views within one engine
		// frame. Zero remains the never-built value after construction.
		++mlFrameLightUploadGeneration;
		if(mlFrameLightUploadGeneration == 0)
			++mlFrameLightUploadGeneration;

		const int lRenderFrame = GetRenderFrameCount();
		if(mpLightSlotWorld != mpCurrentWorld)
		{
			// A map transition destroys both renderables and lights. Never retain
			// opaque selection identities across that lifetime boundary.
			mLightSlotCache.clear();
			mvStaticLightStateSnapshot.clear();
			mpLightSlotWorld = mpCurrentWorld;
			mlLastLightSlotPruneFrame = lRenderFrame;
		}
		else if(lRenderFrame < mlLastLightSlotPruneFrame)
		{
			// Loading a save or resetting renderer state can rewind the frame
			// counter. Avoid retaining cache ages from the previous timeline.
			mLightSlotCache.clear();
			mlLastLightSlotPruneFrame = lRenderFrame;
		}
		else if(lRenderFrame - mlLastLightSlotPruneFrame >= 120)
		{
			// Renderables with transform-stable bounds retain exact static-light
			// influence and optional slot state while they are drawn. Remove entries
			// not touched for two seconds at 60 Hz so hidden or destroyed objects
			// cannot grow this bounded cache forever.
			tLightSlotCache::iterator it = mLightSlotCache.begin();
			while(it != mLightSlotCache.end())
			{
				tLightSlotCache::iterator current = it++;
				if(current->second.mlLastTouchedFrame > lRenderFrame ||
					lRenderFrame - current->second.mlLastTouchedFrame >= 120)
					mLightSlotCache.erase(current);
			}
			mlLastLightSlotPruneFrame = lRenderFrame;
		}

		mvFrameLocalLights.resize(0);
		mvFrameLightUploadPackets.resize(0);
		mvFrameLocalLightBroadPhaseStable.resize(0);
		mvFrameLocalLightBroadPhase.resize(0);
		mvFrameStaticLocalLightBroadPhaseStable.resize(0);
		mvFrameStaticLocalLightBroadPhase.resize(0);
		mvFrameDynamicLocalLightBroadPhaseStable.resize(0);
		mvFrameDynamicLocalLightBroadPhase.resize(0);
		mvFrameLocalLightStaticStateIndices.resize(0);
		mvFrameStaticLightLocalStableOrders.resize(0);
		mvFrameExpandedSpotEnvelopeRefs.resize(0);
		mvFrameExpandedSpotEnvelopes.resize(0);
		mvFrameBoxLights.resize(0);
		mvFrameBoxStaticStateIndices.resize(0);
		mvStaticLightStateScratch.resize(0);
		const int lLightCount = (int)mpCurrentWorld->GetLightList()->size();
		mvFrameLocalLights.reserve(lLightCount);
		mvFrameLightUploadPackets.reserve(lLightCount);
		mvFrameLocalLightBroadPhaseStable.reserve(lLightCount);
		mvFrameLocalLightBroadPhase.reserve(lLightCount);
		mvFrameStaticLocalLightBroadPhaseStable.reserve(lLightCount);
		mvFrameStaticLocalLightBroadPhase.reserve(lLightCount);
		mvFrameDynamicLocalLightBroadPhaseStable.reserve(lLightCount);
		mvFrameDynamicLocalLightBroadPhase.reserve(lLightCount);
		mvFrameLocalLightStaticStateIndices.reserve(lLightCount);
		mvFrameStaticLightLocalStableOrders.reserve(lLightCount);
		mvFrameExpandedSpotEnvelopeRefs.reserve(lLightCount);
		mvFrameExpandedSpotEnvelopes.reserve(lLightCount);
		mvFrameBoxLights.reserve(lLightCount);
		mvFrameBoxStaticStateIndices.reserve(lLightCount);
		mvStaticLightStateScratch.reserve(lLightCount);
		// Capacity is established once per frame, before any renderable enters the
		// per-object selection hot path. Every object's crowded candidate list can
		// therefore reuse this storage without allocating.
		mvLightSelectionScratch.reserve(lLightCount);
		mvDynamicLightSelectionScratch.reserve(lLightCount);
		mvLightBroadPhaseScratch.reserve(lLightCount);

		// Use the world's stable light order rather than the camera-frustum light
		// list. Rotating the camera must not replace a light across an entire
		// combined static mesh merely because its volume left the render list.
		cLightListIterator lightIt = mpCurrentWorld->GetLightIterator();
		unsigned int lAuthoredOrder = 0;
		while(lightIt.HasNext())
		{
			iLight *pLight = lightIt.Next();
			const unsigned int lThisAuthoredOrder = lAuthoredOrder++;
			if(pLight == NULL || !pLight->GetVisibleVar() ||
				LightPotentialIntensity(pLight) <= 0.0001f)
				continue;

			if(pLight->GetLightType() == eLightType_Box)
			{
				mvFrameBoxLights.push_back(static_cast<cLightBox*>(pLight));
				if(pLight->IsStatic())
				{
					mvStaticLightStateScratch.push_back(
						BuildStaticLightState(pLight, lThisAuthoredOrder));
					mvFrameStaticLightLocalStableOrders.push_back(0xFFFFFFFFu);
				}
			}
			else if(pLight->GetLightType() == eLightType_Point ||
				pLight->GetLightType() == eLightType_Spot)
			{
				const float fPotentialRadius = LightPotentialRadius(pLight);
				if(fPotentialRadius <= 0.0001f) continue;
				const unsigned int lStableOrder =
					static_cast<unsigned int>(mvFrameLocalLights.size());
				unsigned int lStaticStateIndex = 0xFFFFFFFFu;
				if(pLight->IsStatic())
				{
					lStaticStateIndex = static_cast<unsigned int>(
						mvStaticLightStateScratch.size());
					mvStaticLightStateScratch.push_back(
						BuildStaticLightState(pLight, lThisAuthoredOrder));
					mvFrameStaticLightLocalStableOrders.push_back(lStableOrder);
				}
				mvFrameLocalLights.push_back(pLight);
				mvFrameLocalLightStaticStateIndices.push_back(
					lStaticStateIndex);
				cVitaForwardFrameLightUploadPacket uploadPacket;
				BuildFrameLightUploadPacket(pLight, lStableOrder, uploadPacket);
				mvFrameLightUploadPackets.push_back(uploadPacket);
				const cVector3f& vPosition = pLight->GetWorldPosition();
				const cVitaForwardLightBroadPhaseEntry broadPhaseEntry =
					VitaForwardMakeLightBroadPhaseEntry(pLight,
						vPosition.x, vPosition.y, vPosition.z,
						fPotentialRadius, lStableOrder);
				mvFrameLocalLightBroadPhaseStable.push_back(broadPhaseEntry);
				if(lStaticStateIndex != 0xFFFFFFFFu)
				{
					mvFrameStaticLocalLightBroadPhaseStable.push_back(
						broadPhaseEntry);
				}
				else
				{
					mvFrameDynamicLocalLightBroadPhaseStable.push_back(
						broadPhaseEntry);
				}

				cFrameExpandedSpotEnvelopeRef envelopeRef;
				if(pLight->GetLightType() == eLightType_Spot)
				{
					const float fSelectionRadius =
						LightSelectionRadius(pLight);
					if(VitaForwardSpotSelectionNeedsExpandedFrustum(
						fSelectionRadius, pLight->GetRadius()))
					{
						envelopeRef.mfSelectionRadius = fSelectionRadius;
						envelopeRef.mbPrepared = true;
						cFrustum envelopeFrustum;
						if(BuildSpotSelectionEnvelopeFrustum(
							static_cast<cLightSpot*>(pLight),
							fSelectionRadius, envelopeFrustum))
						{
							envelopeRef.mlFrustumIndex = static_cast<int>(
								mvFrameExpandedSpotEnvelopes.size());
							mvFrameExpandedSpotEnvelopes.push_back(
								envelopeFrustum);
						}
					}
				}
				mvFrameExpandedSpotEnvelopeRefs.push_back(envelopeRef);
			}
		}

		// Selection visits modest light lists directly in authored order. Build
		// and sort the duplicate Min-X arrays only when their corresponding path
		// will consume them; this leaves candidate membership and order unchanged.
		if(!VitaForwardLightBroadPhaseUsesStableLinearScan(
			static_cast<unsigned int>(
				mvFrameLocalLightBroadPhaseStable.size())))
		{
			mvFrameLocalLightBroadPhase =
				mvFrameLocalLightBroadPhaseStable;
			std::sort(mvFrameLocalLightBroadPhase.begin(),
				mvFrameLocalLightBroadPhase.end(),
				cVitaForwardLightBroadPhaseMinXLess());
		}
		if(!VitaForwardLightBroadPhaseUsesStableLinearScan(
			static_cast<unsigned int>(
				mvFrameStaticLocalLightBroadPhaseStable.size())))
		{
			mvFrameStaticLocalLightBroadPhase =
				mvFrameStaticLocalLightBroadPhaseStable;
			std::sort(mvFrameStaticLocalLightBroadPhase.begin(),
				mvFrameStaticLocalLightBroadPhase.end(),
				cVitaForwardLightBroadPhaseMinXLess());
		}
		if(!VitaForwardLightBroadPhaseUsesStableLinearScan(
			static_cast<unsigned int>(
				mvFrameDynamicLocalLightBroadPhaseStable.size())))
		{
			mvFrameDynamicLocalLightBroadPhase =
				mvFrameDynamicLocalLightBroadPhaseStable;
			std::sort(mvFrameDynamicLocalLightBroadPhase.begin(),
				mvFrameDynamicLocalLightBroadPhase.end(),
				cVitaForwardLightBroadPhaseMinXLess());
		}

		std::stable_sort(mvFrameBoxLights.begin(), mvFrameBoxLights.end(),
			[](const cLightBox *apA, const cLightBox *apB)
			{
				return apA->GetBoxLightPrio() < apB->GetBoxLightPrio();
			});

		// Box lights are sorted after the world walk. Resolve their exact static
		// state indices once so per-object ambient accumulation can merge cached
		// and live intersections in the unchanged sorted order.
		for(size_t i = 0; i < mvFrameBoxLights.size(); ++i)
		{
			cLightBox *pBox = mvFrameBoxLights[i];
			unsigned int lStaticStateIndex = 0xFFFFFFFFu;
			if(pBox->IsStatic())
			{
				for(size_t j = 0; j < mvStaticLightStateScratch.size(); ++j)
				{
					if(mvStaticLightStateScratch[j].mpStableId != pBox) continue;
					lStaticStateIndex = static_cast<unsigned int>(j);
					break;
				}
			}
			mvFrameBoxStaticStateIndices.push_back(lStaticStateIndex);
		}

		const cVitaForwardStaticLightState *pCurrentStates =
			mvStaticLightStateScratch.empty()
				? NULL : &mvStaticLightStateScratch[0];
		const cVitaForwardStaticLightState *pPreviousStates =
			mvStaticLightStateSnapshot.empty()
				? NULL : &mvStaticLightStateSnapshot[0];
		if(!VitaForwardStaticLightStateListsMatch(pCurrentStates,
			mvStaticLightStateScratch.size(), pPreviousStates,
			mvStaticLightStateSnapshot.size()))
		{
			mlStaticLightRevision = VitaForwardNextStaticLightRevision(
				mlStaticLightRevision);
			mvStaticLightStateSnapshot.swap(mvStaticLightStateScratch);
		}

		mpCurrentSettings->mlNumberOfLightsRendered =
			(int)(mvFrameLocalLights.size() + mvFrameBoxLights.size());
	}

	void cRendererVitaForward::BuildFrameLightUploadPacket(iLight *apLight,
		unsigned int alStableOrder,
		cVitaForwardFrameLightUploadPacket& aPacket)
	{
		aPacket.mpStableId = apLight;
		aPacket.mpViewIdentity = mpCurrentFrustum;
		aPacket.mlStableOrder = alStableOrder;
		aPacket.mlGeneration = mlFrameLightUploadGeneration;
		aPacket.mlRenderFrame = GetRenderFrameCount();

		const cMatrixf& mtxView = mpCurrentFrustum->GetViewMatrix();
#if defined(HPL2_VITA) || defined(HPL2_FORWARD_RENDERER)
		eVitaForwardFalloffMode spotFalloffMode =
			eVitaForwardFalloffMode_Core;
		if(apLight->GetLightType() == eLightType_Spot)
			spotFalloffMode = static_cast<cLightSpot*>(apLight)->
				GetVitaSpotFalloffMode();
		aPacket.mfPackedFalloffMode = static_cast<float>(
			VitaForwardPackFalloffModes(apLight->GetVitaFalloffMode(),
				spotFalloffMode));
#endif
		const bool bHandLanternLight =
			apLight->GetName() == "PlayerHands_PointLight_1";
		const cVector3f vViewPosition = cMath::MatrixMul(mtxView,
			apLight->GetWorldPosition());
		aPacket.mfPositionX = vViewPosition.x;
		aPacket.mfPositionY = vViewPosition.y;
		aPacket.mfPositionZ = vViewPosition.z;
		aPacket.mfInverseRadius = 1.0f / cMath::Max(apLight->GetRadius(),
			0.0001f);

		cColor lightColor = apLight->GetDiffuseColor();
		if(bHandLanternLight) lightColor.a = 0.0f;
		aPacket.mfColorR = lightColor.r;
		aPacket.mfColorG = lightColor.g;
		aPacket.mfColorB = lightColor.b;
		aPacket.mfColorA = lightColor.a;

		if(apLight->GetLightType() == eLightType_Spot)
		{
			cLightSpot *pSpotLight = static_cast<cLightSpot*>(apLight);
			const cMatrixf mtxViewLight = cMath::MatrixMul(mtxView,
				apLight->GetWorldMatrix());
			const cVector3f vDirection = cMath::MatrixMul3x3(
				mtxViewLight, cVector3f(0, 0, 1));
			aPacket.mfDirectionX = vDirection.x;
			aPacket.mfDirectionY = vDirection.y;
			aPacket.mfDirectionZ = vDirection.z;
			aPacket.mfCone = pSpotLight->GetCosHalfFOV();
		}
		else
		{
			aPacket.mfDirectionX = 0.0f;
			aPacket.mfDirectionY = 0.0f;
			aPacket.mfDirectionZ = 1.0f;
			aPacket.mfCone = bHandLanternLight ? -2.0f : -1.0f;
		}
	}

	float cRendererVitaForward::CalculateLightScore(iLight *apLight,
		cBoundingVolume *apObjectBounds) const
	{
		const float fRadius = LightSelectionRadius(apLight);
		if(fRadius <= 0.0001f) return 0.0f;

		// Rank an authored flicker by its on/off envelope while the shader still
		// uploads the live colour and radius. This separates which four lights own
		// the finite Vita slots from their intentional animation, so a small
		// flicker cannot evict an unrelated room light every other frame. Ordinary
		// scripted fades keep their live score and therefore enter smoothly rather
		// than displacing a bright light at the first zero-intensity fade frame.
		return LightSelectionIntensity(apLight) *
			LightBoundsAttenuation(apLight, apObjectBounds, fRadius);
	}

	float cRendererVitaForward::CalculateObjectLightLevel(
		iRenderable *apObject) const
	{
		float fLightAmount = 0.0f;
		const cVector3f& vCenter =
			apObject->GetBoundingVolume()->GetWorldCenter();

		// This mirrors BasicTranslucent's AffectedByLightLevel calculation.
		// Deferred decals enter the albedo buffer before these lights are applied;
		// Vita draws decals over an already-lit scene, so additive decals need this
		// narrow CPU approximation to avoid appearing fully self-illuminated.
		for(size_t i = 0; i < mvFrameBoxLights.size(); ++i)
		{
			cLightBox *pLight = mvFrameBoxLights[i];
			if(!pLight->CheckObjectIntersection(apObject)) continue;
			fLightAmount += MaxLightChannel(pLight->GetDiffuseColor());
			if(fLightAmount >= 1.0f) return 1.0f;
		}

		for(size_t i = 0; i < mvFrameLocalLights.size(); ++i)
		{
			iLight *pLight = mvFrameLocalLights[i];
			if(!pLight->CheckObjectIntersection(apObject)) continue;
			const float fRadius = pLight->GetRadius();
			if(fRadius <= 0.0001f) continue;
			const float fAttenuation = cMath::Max(1.0f -
				cMath::Vector3Dist(pLight->GetWorldPosition(), vCenter) /
				fRadius, 0.0f);
			fLightAmount += MaxLightChannel(pLight->GetDiffuseColor()) *
				fAttenuation;
			if(fLightAmount >= 1.0f) return 1.0f;
		}

		return cMath::Clamp(fLightAmount, 0.0f, 1.0f);
	}

	void cRendererVitaForward::PrepareLightCacheEntry(iRenderable *apObject,
		const cVitaForwardObjectBoundsState& aObjectBounds,
		cLightSlotCacheEntry& aCache)
	{
		cVitaForwardRenderableCacheIdentity objectIdentity;
#if defined(HPL2_VITA) || defined(HPL2_FORWARD_RENDERER)
		objectIdentity.mlLifetimeId = apObject->GetVitaRendererLifetimeId();
#endif
		objectIdentity.mlUniqueId = apObject->GetUniqueID();
		objectIdentity.mlRenderType =
			static_cast<int>(apObject->GetRenderType());
		objectIdentity.mpVertexBuffer = apObject->GetVertexBuffer();
		if(!aCache.mbObjectSignatureSet ||
			!VitaForwardRenderableCacheIdentityMatches(
				aCache.mObjectIdentity, objectIdentity))
		{
			// Allocators may reuse a renderable address within the stale-entry
			// window. The per-construction lifetime ID proves that boundary even
			// for transient objects with the same -1 authored ID and shared mesh.
			// Neither retained slots nor static-light identities may cross it.
			aCache.mPolicy.Reset();
			aCache.mvStaticCandidates.clear();
			aCache.mvStaticBoxStateIndices.clear();
			aCache.mObjectIdentity = objectIdentity;
			aCache.mlStaticLightRevision = 0;
			aCache.mbObjectSignatureSet = true;
			aCache.mbObjectBoundsSet = false;
			aCache.mbStaticInfluenceReady = false;
		}
		if(!aCache.mbObjectBoundsSet ||
			!VitaForwardObjectBoundsStateMatches(aCache.mObjectBounds,
				aObjectBounds))
		{
			// Geometry motion invalidates influence without changing the existing
			// light-slot hysteresis policy.
			aCache.mObjectBounds = aObjectBounds;
			aCache.mbObjectBoundsSet = true;
			aCache.mbStaticInfluenceReady = false;
		}
		aCache.mlLastTouchedFrame = GetRenderFrameCount();
	}

	bool cRendererVitaForward::FrameLightEntryIntersectsObject(
		const cVitaForwardLightBroadPhaseEntry& aEntry,
		iRenderable *apObject)
	{
		iLight *pLight = static_cast<iLight*>(aEntry.mpStableId);
		cFrustum *pCachedSpotEnvelope = NULL;
		bool bCachedSpotEnvelopePrepared = false;
		float fCachedSpotEnvelopeRadius = 0.0f;
		if(pLight->GetLightType() == eLightType_Spot &&
			aEntry.mlStableOrder < mvFrameExpandedSpotEnvelopeRefs.size())
		{
			const cFrameExpandedSpotEnvelopeRef& envelopeRef =
				mvFrameExpandedSpotEnvelopeRefs[aEntry.mlStableOrder];
			bCachedSpotEnvelopePrepared = envelopeRef.mbPrepared;
			fCachedSpotEnvelopeRadius = envelopeRef.mfSelectionRadius;
			if(envelopeRef.mlFrustumIndex >= 0 &&
				static_cast<size_t>(envelopeRef.mlFrustumIndex) <
					mvFrameExpandedSpotEnvelopes.size())
			{
				pCachedSpotEnvelope = &mvFrameExpandedSpotEnvelopes[
					static_cast<size_t>(envelopeRef.mlFrustumIndex)];
			}
		}
		return LightSelectionIntersects(pLight, apObject,
			pCachedSpotEnvelope, bCachedSpotEnvelopePrepared,
			fCachedSpotEnvelopeRadius);
	}

	void cRendererVitaForward::CacheStaticLightCandidate(
		const cVitaForwardLightBroadPhaseEntry& aEntry,
		iRenderable *apObject, cBoundingVolume *apObjectBounds,
		cLightSlotCacheEntry& aCache)
	{
		if(!FrameLightEntryIntersectsObject(aEntry, apObject) ||
			aEntry.mlStableOrder >= mvFrameLocalLightStaticStateIndices.size())
			return;
		const unsigned int lStaticStateIndex =
			mvFrameLocalLightStaticStateIndices[aEntry.mlStableOrder];
		if(lStaticStateIndex == 0xFFFFFFFFu) return;
		iLight *pLight = static_cast<iLight*>(aEntry.mpStableId);
		cLightSlotCacheEntry::cCachedStaticCandidate candidate;
		candidate.mlStaticStateIndex = lStaticStateIndex;
		candidate.mlGameplayPriority = GameplayLightPriority(pLight);
		candidate.mfScore = CalculateLightScore(pLight, apObjectBounds);
		aCache.mvStaticCandidates.push_back(candidate);
	}

	void cRendererVitaForward::RebuildStaticLightInfluence(
		iRenderable *apObject, cBoundingVolume *apObjectBounds,
		const cVitaForwardObjectBoundsState& aObjectBoundsState,
		cLightSlotCacheEntry& aCache)
	{
		aCache.mvStaticCandidates.clear();
		aCache.mvStaticBoxStateIndices.clear();
		for(size_t i = 0; i < mvFrameBoxLights.size(); ++i)
		{
			const unsigned int lStaticStateIndex =
				mvFrameBoxStaticStateIndices[i];
			if(lStaticStateIndex == 0xFFFFFFFFu) continue;
			if(mvFrameBoxLights[i]->CheckObjectIntersection(apObject))
				aCache.mvStaticBoxStateIndices.push_back(lStaticStateIndex);
		}

		if(VitaForwardLightBroadPhaseUsesStableLinearScan(
			static_cast<unsigned int>(
				mvFrameStaticLocalLightBroadPhaseStable.size())))
		{
			for(size_t i = 0;
				i < mvFrameStaticLocalLightBroadPhaseStable.size(); ++i)
			{
				const cVitaForwardLightBroadPhaseEntry& entry =
					mvFrameStaticLocalLightBroadPhaseStable[i];
				if(VitaForwardLightBroadPhaseMayIntersectObject(entry,
					aObjectBoundsState.mfMinX, aObjectBoundsState.mfMaxX,
					aObjectBoundsState.mfMinY, aObjectBoundsState.mfMaxY,
					aObjectBoundsState.mfMinZ, aObjectBoundsState.mfMaxZ))
					CacheStaticLightCandidate(entry, apObject, apObjectBounds,
						aCache);
			}
		}
		else
		{
			mvLightBroadPhaseScratch.clear();
			for(size_t i = 0;
				i < mvFrameStaticLocalLightBroadPhase.size(); ++i)
			{
				const cVitaForwardLightBroadPhaseEntry& entry =
					mvFrameStaticLocalLightBroadPhase[i];
				if(VitaForwardLightBroadPhaseStartsAfterObject(entry,
					aObjectBoundsState.mfMaxX))
					break;
				if(VitaForwardLightBroadPhaseMayIntersectObject(entry,
					aObjectBoundsState.mfMinX, aObjectBoundsState.mfMaxX,
					aObjectBoundsState.mfMinY, aObjectBoundsState.mfMaxY,
					aObjectBoundsState.mfMinZ, aObjectBoundsState.mfMaxZ))
					mvLightBroadPhaseScratch.push_back(&entry);
			}
			std::sort(mvLightBroadPhaseScratch.begin(),
				mvLightBroadPhaseScratch.end(),
				cVitaForwardLightBroadPhaseStableOrderLess());
			for(size_t i = 0; i < mvLightBroadPhaseScratch.size(); ++i)
				CacheStaticLightCandidate(*mvLightBroadPhaseScratch[i],
					apObject, apObjectBounds, aCache);
		}
		aCache.mlStaticLightRevision = mlStaticLightRevision;
		aCache.mbStaticInfluenceReady = true;
	}

	void cRendererVitaForward::GatherLiveLightCandidates(
		iRenderable *apObject, cBoundingVolume *apObjectBounds,
		const cVitaForwardObjectBoundsState& aObjectBoundsState,
		bool abDynamicOnly)
	{
		mvDynamicLightSelectionScratch.clear();
		const std::vector<cVitaForwardLightBroadPhaseEntry>& stableEntries =
			abDynamicOnly ? mvFrameDynamicLocalLightBroadPhaseStable
				: mvFrameLocalLightBroadPhaseStable;
#if defined(HPL2_PS3)
		bool pLsMissing = false;
		if(!abDynamicOnly)
		{
			const ls_result_t *pLs = Ps3LsFind(apObject);
			pLsMissing = true;
			if(pLs != NULL && pLs->overflow == 0)
			{
				cPS3ProfScope oProf("        ls: spu merge + spots");
				// Point lights came from the SPU; test the rest here.
				for(size_t i = 0; i < gvLsSpotEntries.size(); ++i)
				{
					const cVitaForwardLightBroadPhaseEntry& entry = gvLsSpotEntries[i];
					iLight *pLight = static_cast<iLight*>(entry.mpStableId);
					if(!VitaForwardLightBroadPhaseMayIntersectObject(entry,
						aObjectBoundsState.mfMinX, aObjectBoundsState.mfMaxX,
						aObjectBoundsState.mfMinY, aObjectBoundsState.mfMaxY,
						aObjectBoundsState.mfMinZ, aObjectBoundsState.mfMaxZ) ||
						!FrameLightEntryIntersectsObject(entry, apObject))
						continue;
					mvDynamicLightSelectionScratch.push_back(
						cLightSlotCandidate(pLight, GameplayLightPriority(pLight),
							CalculateLightScore(pLight, apObjectBounds),
							entry.mlStableOrder));
				}
				for(unsigned int k = 0; k < pLs->count; ++k)
				{
					const cVitaForwardLightBroadPhaseEntry& entry =
						gvLsLightEntries[pLs->light[k]];
					iLight *pLight = static_cast<iLight*>(entry.mpStableId);
					mvDynamicLightSelectionScratch.push_back(
						cLightSlotCandidate(pLight, GameplayLightPriority(pLight),
							pLs->score[k], entry.mlStableOrder));
				}
				std::sort(mvDynamicLightSelectionScratch.begin(),
					mvDynamicLightSelectionScratch.end(), cPs3StableOrderLess());
				return;
			}
		}
		cPS3ProfScope oFallbackProf(pLsMissing ? "        ls: ppu gather (no spu result or over 30)" : "        ls: ppu gather");
#endif
		const std::vector<cVitaForwardLightBroadPhaseEntry>& sortedEntries =
			abDynamicOnly ? mvFrameDynamicLocalLightBroadPhase
				: mvFrameLocalLightBroadPhase;
		if(VitaForwardLightBroadPhaseUsesStableLinearScan(
			static_cast<unsigned int>(stableEntries.size())))
		{
			for(size_t i = 0; i < stableEntries.size(); ++i)
			{
				const cVitaForwardLightBroadPhaseEntry& entry = stableEntries[i];
				if(!VitaForwardLightBroadPhaseMayIntersectObject(entry,
					aObjectBoundsState.mfMinX, aObjectBoundsState.mfMaxX,
					aObjectBoundsState.mfMinY, aObjectBoundsState.mfMaxY,
					aObjectBoundsState.mfMinZ, aObjectBoundsState.mfMaxZ) ||
					!FrameLightEntryIntersectsObject(entry, apObject))
					continue;
				iLight *pLight = static_cast<iLight*>(entry.mpStableId);
				mvDynamicLightSelectionScratch.push_back(
					cLightSlotCandidate(pLight, GameplayLightPriority(pLight),
						CalculateLightScore(pLight, apObjectBounds),
						entry.mlStableOrder));
			}
			return;
		}

		mvLightBroadPhaseScratch.clear();
		for(size_t i = 0; i < sortedEntries.size(); ++i)
		{
			const cVitaForwardLightBroadPhaseEntry& entry = sortedEntries[i];
			if(VitaForwardLightBroadPhaseStartsAfterObject(entry,
				aObjectBoundsState.mfMaxX))
				break;
			if(VitaForwardLightBroadPhaseMayIntersectObject(entry,
				aObjectBoundsState.mfMinX, aObjectBoundsState.mfMaxX,
				aObjectBoundsState.mfMinY, aObjectBoundsState.mfMaxY,
				aObjectBoundsState.mfMinZ, aObjectBoundsState.mfMaxZ))
				mvLightBroadPhaseScratch.push_back(&entry);
		}
		std::sort(mvLightBroadPhaseScratch.begin(),
			mvLightBroadPhaseScratch.end(),
			cVitaForwardLightBroadPhaseStableOrderLess());
		for(size_t i = 0; i < mvLightBroadPhaseScratch.size(); ++i)
		{
			const cVitaForwardLightBroadPhaseEntry& entry =
				*mvLightBroadPhaseScratch[i];
			if(!FrameLightEntryIntersectsObject(entry, apObject)) continue;
			iLight *pLight = static_cast<iLight*>(entry.mpStableId);
			mvDynamicLightSelectionScratch.push_back(cLightSlotCandidate(pLight,
				GameplayLightPriority(pLight),
				CalculateLightScore(pLight, apObjectBounds),
				entry.mlStableOrder));
		}
	}

	int cRendererVitaForward::GetMaximumActiveLights() const
	{
		return cMath::Clamp(mPerformanceSettings.mlMaximumLights, 1,
			static_cast<int>(kMaxForwardLights));
	}

	void cRendererVitaForward::SelectLightsForObject(iRenderable *apObject,
		cSelectedLight *apSelectedLights, int& alSelectedCount,
		cColor& aBoxAmbient)
	{
		alSelectedCount = 0;
		aBoxAmbient = cColor(0.0f, 0.0f, 0.0f, 1.0f);
		cBoundingVolume *pObjectBounds = apObject->GetBoundingVolume();
		const cVitaForwardObjectBoundsState objectBoundsState =
			BuildObjectBoundsState(pObjectBounds);
		cLightSlotCacheEntry *pObjectCache = NULL;

		// Every exact influence predicate and score below is a function of this
		// bounds snapshot plus the revisioned static-light snapshot. Reuse is
		// therefore exact for any renderable whose bounds remain unchanged, not
		// only objects carrying the authored static flag. Moving/deforming objects
		// invalidate in PrepareLightCacheEntry and rebuild on the same selection.
#if defined(HPL2_PS3)
		// Test: the cached static-light path drops lights that the live scan
		// finds (objects lit by a light rendered with none). Scan live on PS3.
		const bool bUseStaticInfluenceCache = false;
#else
		const bool bUseStaticInfluenceCache =
			!mvStaticLightStateSnapshot.empty();
#endif
		if(bUseStaticInfluenceCache)
		{
			pObjectCache = &mLightSlotCache[apObject];
			PrepareLightCacheEntry(apObject, objectBoundsState, *pObjectCache);
			if(!pObjectCache->mbStaticInfluenceReady ||
				pObjectCache->mlStaticLightRevision != mlStaticLightRevision)
				RebuildStaticLightInfluence(apObject, pObjectBounds,
					objectBoundsState, *pObjectCache);
		}

		// Preserve the stable priority order and exact floating accumulation of
		// box ambient. Only the static intersection predicate is reused.
		size_t lCachedBoxIndex = 0;
		for(size_t i = 0; i < mvFrameBoxLights.size(); ++i)
		{
			cLightBox *pBoxLight = mvFrameBoxLights[i];
			bool bIntersects = false;
			const unsigned int lStaticStateIndex =
				mvFrameBoxStaticStateIndices[i];
			if(bUseStaticInfluenceCache && lStaticStateIndex != 0xFFFFFFFFu)
			{
				if(lCachedBoxIndex <
					pObjectCache->mvStaticBoxStateIndices.size() &&
					pObjectCache->mvStaticBoxStateIndices[lCachedBoxIndex] ==
						lStaticStateIndex)
				{
					bIntersects = true;
					++lCachedBoxIndex;
				}
			}
			else
			{
				bIntersects = pBoxLight->CheckObjectIntersection(apObject);
			}
			if(!bIntersects) continue;
			const cColor& color = pBoxLight->GetDiffuseColor();
			if(pBoxLight->GetBlendFunc() == eLightBoxBlendFunc_Replace)
			{
				aBoxAmbient.r = color.r;
				aBoxAmbient.g = color.g;
				aBoxAmbient.b = color.b;
			}
			else
			{
				aBoxAmbient.r += color.r;
				aBoxAmbient.g += color.g;
				aBoxAmbient.b += color.b;
			}
		}

		const unsigned int lSlotLimit = static_cast<unsigned int>(
			GetMaximumActiveLights());
#if defined(HPL2_PS3)
		// Fast path: the SPU found the point lights. With no more lights than
		// slots, every light is used and the omitted-light fill is zero, so
		// the result is the candidates in stable order plus the box ambient.
		if(!bUseStaticInfluenceCache)
		{
			const ls_result_t *pLs = Ps3LsFind(apObject);
			if(pLs != NULL && pLs->overflow == 0 && pLs->count <= lSlotLimit)
			{
				cPS3ProfScope oFastProf("        ls: spu fast path");
				cLightSlotCandidate fast[kMaxForwardLights];
				unsigned int lFast = 0;
				bool bTooMany = false;
				for(size_t i = 0; i < gvLsSpotEntries.size() && !bTooMany; ++i)
				{
					const cVitaForwardLightBroadPhaseEntry& entry = gvLsSpotEntries[i];
					if(!VitaForwardLightBroadPhaseMayIntersectObject(entry,
						objectBoundsState.mfMinX, objectBoundsState.mfMaxX,
						objectBoundsState.mfMinY, objectBoundsState.mfMaxY,
						objectBoundsState.mfMinZ, objectBoundsState.mfMaxZ) ||
						!FrameLightEntryIntersectsObject(entry, apObject))
						continue;
					if(lFast + pLs->count >= lSlotLimit) { bTooMany = true; break; }
					iLight *pLight = static_cast<iLight*>(entry.mpStableId);
					fast[lFast++] = cLightSlotCandidate(pLight,
						GameplayLightPriority(pLight),
						CalculateLightScore(pLight, pObjectBounds),
						entry.mlStableOrder);
				}
				if(!bTooMany)
				{
					for(unsigned int k = 0; k < pLs->count; ++k)
					{
						const cVitaForwardLightBroadPhaseEntry& entry =
							gvLsLightEntries[pLs->light[k]];
						iLight *pLight = static_cast<iLight*>(entry.mpStableId);
						fast[lFast++] = cLightSlotCandidate(pLight,
							GameplayLightPriority(pLight), pLs->score[k],
							entry.mlStableOrder);
					}
					std::sort(fast, fast + lFast, cPs3StableOrderLess());
					if(!mLightSlotCache.empty()) mLightSlotCache.erase(apObject);
					alSelectedCount = static_cast<int>(lFast);
					for(unsigned int i = 0; i < lFast; ++i)
					{
						apSelectedLights[i].mpLight = const_cast<iLight*>(
							static_cast<const iLight*>(fast[i].mpStableId));
						apSelectedLights[i].mlGameplayPriority =
							fast[i].mlGameplayPriority;
						apSelectedLights[i].mfScore = fast[i].mfScore;
						apSelectedLights[i].mlStableOrder =
							static_cast<int>(fast[i].mlStableOrder);
					}
					return;
				}
			}
		}
#endif
		cColor omittedPointAmbient(0.0f, 0.0f, 0.0f, 1.0f);
		cLightSlotCandidate directCandidates[kMaxForwardLights];
		unsigned int lCandidateCount = 0;
		mvLightSelectionScratch.clear();
		GatherLiveLightCandidates(apObject, pObjectBounds,
			objectBoundsState, bUseStaticInfluenceCache);

		const auto emitCandidate = [&](const cLightSlotCandidate& candidate)
		{
			iLight *pLight = const_cast<iLight*>(
				static_cast<const iLight*>(candidate.mpStableId));
			if(pLight->GetLightType() == eLightType_Point &&
				pLight->IsVisible())
			{
				const float fAttenuation = LightCenterAttenuation(pLight,
					pObjectBounds, pLight->GetRadius());
				const cColor& color = pLight->GetDiffuseColor();
				const float fAmbientScale = fAttenuation * 0.25f;
				omittedPointAmbient.r += color.r * fAmbientScale;
				omittedPointAmbient.g += color.g * fAmbientScale;
				omittedPointAmbient.b += color.b * fAmbientScale;
			}
			if(lCandidateCount < lSlotLimit)
			{
				directCandidates[lCandidateCount] = candidate;
			}
			else
			{
				if(mvLightSelectionScratch.empty())
				{
					for(unsigned int j = 0; j < lSlotLimit; ++j)
						mvLightSelectionScratch.push_back(directCandidates[j]);
				}
				mvLightSelectionScratch.push_back(candidate);
			}
			++lCandidateCount;
			// Intersection can cover a distant part of a large combined mesh even
			// when its camera-nearest focus lies outside this light. Keep zero-score
			// candidates available for otherwise-unused slots in stable order.
		};

		size_t lStaticCandidateIndex = 0;
		size_t lLiveCandidateIndex = 0;
		while((bUseStaticInfluenceCache && lStaticCandidateIndex <
			pObjectCache->mvStaticCandidates.size()) ||
			lLiveCandidateIndex < mvDynamicLightSelectionScratch.size())
		{
			cLightSlotCandidate staticCandidate;
			bool bStaticCandidateValid = false;
			const bool bHasStaticCandidate = bUseStaticInfluenceCache &&
				lStaticCandidateIndex <
					pObjectCache->mvStaticCandidates.size();
			if(bHasStaticCandidate)
			{
				const cLightSlotCacheEntry::cCachedStaticCandidate& cached =
					pObjectCache->mvStaticCandidates[lStaticCandidateIndex];
				if(cached.mlStaticStateIndex <
					mvStaticLightStateSnapshot.size() &&
					cached.mlStaticStateIndex <
						mvFrameStaticLightLocalStableOrders.size())
				{
					const unsigned int lStableOrder =
						mvFrameStaticLightLocalStableOrders[
							cached.mlStaticStateIndex];
					if(lStableOrder != 0xFFFFFFFFu)
					{
						staticCandidate = cLightSlotCandidate(
							mvStaticLightStateSnapshot[
								cached.mlStaticStateIndex].mpStableId,
							cached.mlGameplayPriority, cached.mfScore,
							lStableOrder);
						bStaticCandidateValid = true;
					}
				}
			}

			if(bHasStaticCandidate && !bStaticCandidateValid)
			{
				++lStaticCandidateIndex;
				continue;
			}

			const bool bHasLiveCandidate = lLiveCandidateIndex <
				mvDynamicLightSelectionScratch.size();
			const bool bTakeStatic =
				VitaForwardCachedStaticCandidatePrecedesLive(
					bHasStaticCandidate, staticCandidate.mlStableOrder,
					bHasLiveCandidate, bHasLiveCandidate
						? mvDynamicLightSelectionScratch[
							lLiveCandidateIndex].mlStableOrder : 0);
			if(bTakeStatic)
			{
				emitCandidate(staticCandidate);
				++lStaticCandidateIndex;
			}
			else
			{
				emitCandidate(
					mvDynamicLightSelectionScratch[lLiveCandidateIndex]);
				++lLiveCandidateIndex;
			}
		}

#if defined(HPL2_PS3)
		cPS3ProfScope oPolicyProf("        ls: slot policy + ambient");
#endif
		cLightSlotCandidate selected[kMaxForwardLights];
		unsigned int lSelectedCount = lCandidateCount;
		if(lCandidateCount <= lSlotLimit)
		{
			// With no contention every light is emitted. A persistent static
			// influence entry stays alive, while its slot policy is reset exactly
			// as erasing the old slot-only entry did.
			if(pObjectCache != NULL)
				pObjectCache->mPolicy.Reset();
			else
				mLightSlotCache.erase(apObject);
			for(unsigned int i = 0; i < lCandidateCount; ++i)
				selected[i] = directCandidates[i];
		}
		else
		{
			if(pObjectCache == NULL)
			{
				pObjectCache = &mLightSlotCache[apObject];
				PrepareLightCacheEntry(apObject, objectBoundsState,
					*pObjectCache);
			}
			cLightSlotCacheEntry& slotCache = *pObjectCache;
			slotCache.mPolicy.SetSlotLimit(lSlotLimit);
			lSelectedCount = slotCache.mPolicy.Select(
				&mvLightSelectionScratch[0],
				static_cast<unsigned int>(mvLightSelectionScratch.size()),
				selected);
		}
		alSelectedCount = static_cast<int>(lSelectedCount);
		for(unsigned int i = 0; i < lSelectedCount; ++i)
		{
			apSelectedLights[i].mpLight = const_cast<iLight*>(
				static_cast<const iLight*>(selected[i].mpStableId));
			apSelectedLights[i].mlGameplayPriority =
				selected[i].mlGameplayPriority;
			apSelectedLights[i].mfScore = selected[i].mfScore;
			apSelectedLights[i].mlStableOrder =
				static_cast<int>(selected[i].mlStableOrder);
		}

		// Desktop and Android accumulate every intersecting deferred light. A
		// combined Vita static mesh can intersect more than the four direct-light
		// slots, and dropping the remaining low-energy point lights entirely makes
		// authored fill lighting become pure black. Fold only those real, currently
		// active point lights into the per-object ambient term. 0.25 is the mean of
		// max(dot(normal, light), 0) over uniformly oriented surface normals; it
		// preserves average Lambert energy without inventing a global brightness
		// floor. The fill uses only the object-center attenuation: a closest-surface
		// term is useful for direct-light ranking but would spread an edge-local
		// light uniformly across a large combined mesh. Spotlights remain direct-only
		// so their cone cannot bleed across such a mesh.
		for(int i = 0; i < alSelectedCount; ++i)
		{
			iLight *pLight = apSelectedLights[i].mpLight;
			if(pLight->GetLightType() != eLightType_Point ||
				!pLight->IsVisible())
				continue;

			const float fAttenuation = LightCenterAttenuation(pLight,
				pObjectBounds, pLight->GetRadius());
			const cColor& color = pLight->GetDiffuseColor();
			const float fAmbientScale = fAttenuation * 0.25f;
			omittedPointAmbient.r -= color.r * fAmbientScale;
			omittedPointAmbient.g -= color.g * fAmbientScale;
			omittedPointAmbient.b -= color.b * fAmbientScale;
		}
		aBoxAmbient.r += cMath::Max(omittedPointAmbient.r, 0.0f);
		aBoxAmbient.g += cMath::Max(omittedPointAmbient.g, 0.0f);
		aBoxAmbient.b += cMath::Max(omittedPointAmbient.b, 0.0f);
	}


#if defined(HPL2_PS3)
	cRendererVitaForward::cPs3FastSolid *cRendererVitaForward::GetPs3FastSolid(
		int alLights, int alMaps, int alSpot, int alKind)
	{
		if(alLights == 0) alMaps = alSpot = 0;
		cPs3FastSolid& fast = mvPs3FastSolid[alLights][alMaps][alSpot][alKind];
		if(fast.mbTried) return fast.mpProgram ? &fast : NULL;
		fast.mbTried = true;
		const char *pSource = NULL;
		size_t lSize = 0;
		if(!VitaGxmGetPs3FastSolidSource(alLights, alMaps, alSpot, alKind,
			&pSource, &lSize)) return NULL;
		fast.mpProgram = CreateInlineProgram("VitaForwardSolid",
			&fast.mpVertexShader, &fast.mpFragmentShader, pSource);
		if(fast.mpProgram == NULL) return NULL;
		fast.mpProgram->SetSamplerToUnit("uDiffuseMap", 0);
		fast.mpProgram->SetSamplerToUnit("uNormalMap", 1);
		fast.mpProgram->SetSamplerToUnit("uSpecularMap", 2);
		fast.mpProgram->SetSamplerToUnit("uAuxMap", 3);
		if(alKind == 4) fast.mpProgram->SetSamplerToUnit("uAlphaMap", 6);
		if(alSpot == 2 || alSpot == 4) fast.mpProgram->SetSamplerToUnit("uGoboMap", 4);
		if(alSpot >= 3) fast.mpProgram->SetSamplerToUnit("uShadowMap", 5);
		fast.mlSpot = alSpot;
		ResolveForwardProgramVariables(fast.mpProgram, fast.mVars);
		if(alSpot >= 2)
		{
			fast.mlGoboZ = alSpot >= 3 ? fast.mpProgram->GetVariableId("uPs3GoboZ") : -1;
			fast.mlGoboX = fast.mpProgram->GetVariableId("uPs3GoboX");
			fast.mlGoboY = fast.mpProgram->GetVariableId("uPs3GoboY");
			fast.mlGoboW = fast.mpProgram->GetVariableId("uPs3GoboW");
		}
		fast.mlFalloffScale = fast.mpProgram->GetVariableId("uPs3FalloffScale");
		fast.mlFalloffBias = fast.mpProgram->GetVariableId("uPs3FalloffBias");
		fast.mlSpecularAlpha = fast.mpProgram->GetVariableId("uPs3SpecularAlpha");
		fast.mlLantern = fast.mpProgram->GetVariableId("uPs3Lantern");
		return &fast;
	}

	int cRendererVitaForward::GetPs3GammaCurve(float& afBlend) const
	{
		const float fExponent = cMath::Clamp(VitaForwardCompositeInverseGamma(
			mpLowLevelGraphics->GetGammaCorrection()), 0.5f, 4.0f);
		afBlend = 0.0f;
		if(fabsf(fExponent - 1.0f) <= 0.0001f) return 0;
		if(fExponent <= 1.0f) { afBlend = fExponent * 2.0f - 1.0f; return 1; }
		if(fExponent <= 2.0f) { afBlend = fExponent - 1.0f; return 2; }
		if(fExponent <= 3.0f) { afBlend = fExponent - 2.0f; return 3; }
		afBlend = fExponent - 3.0f;
		return 4;
	}

	bool cRendererVitaForward::Ps3FastEffectsEnabled() const
	{
		static const int lNoFast = PS3ConfigNumber("noshaderfast.cfg", 0);
		return lNoFast == 0 || (lNoFast == 2 && (GetRenderFrameCount() & 2));
	}

	cRendererVitaForward::cPs3FastEffect *cRendererVitaForward::GetPs3FastEffect(
		int alEffect, int alVariant)
	{
		cPs3FastEffect& fast = mvPs3FastEffect[alEffect][alVariant];
		if(fast.mbTried) return fast.mpProgram ? &fast : NULL;
		fast.mbTried = true;
		const char *pSource = NULL;
		size_t lSize = 0;
		if(!VitaGxmGetPs3FastEffectSource(alEffect, alVariant, &pSource, &lSize))
			return NULL;
		static const char *vBases[6] = { "VitaForwardTranslucent",
			"VitaForwardSceneComposite", "VitaForwardSceneEffectsComposite",
			"VitaForwardImageTrailAccum", "VitaForwardTranslucent",
			"VitaForwardSceneEffectsComposite" };
		static const char *vNames[cPs3FastEffect::eVarCount] = { "uAlpha",
			"uFogStartLength", "uFogFalloff", "uFogDensity", "uBlend",
			"uSceneTexel", "uDistortionTimeBlend", "uDistortionAlpha",
			"uSceneSize", "uRadial", "uSepiaAmount", "uSourceAlpha", "uWaves",
			"uProjection", "uBehindMax", "uFogColor", "uUp", "uFresnel",
			"uAoTexel", "uAoDepth", "uAoRadius" };
		fast.mpProgram = CreateInlineProgram(vBases[alEffect],
			&fast.mpVertexShader, &fast.mpFragmentShader, pSource);
		if(fast.mpProgram == NULL) return NULL;
		fast.mpProgram->SetSamplerToUnit("uDiffuseMap", 0);
		fast.mpProgram->SetSamplerToUnit("uSceneMap", 0);
		fast.mpProgram->SetSamplerToUnit("uNormalMap", 1);
		fast.mpProgram->SetSamplerToUnit("uDepthMap", 1);
		fast.mpProgram->SetSamplerToUnit("uBehindMap", 2);
		fast.mpProgram->SetSamplerToUnit("uAmpMap0", 1);
		fast.mpProgram->SetSamplerToUnit("uAmpMap1", 2);
		fast.mpProgram->SetSamplerToUnit("uZoomMap", 3);
		fast.mpProgram->SetSamplerToUnit("uSepiaMap", 4);
		fast.mpProgram->SetSamplerToUnit("uBloomMap", 5);
		for(int i = 0; i < cPs3FastEffect::eVarCount; ++i)
			fast.mvVars[i] = fast.mpProgram->GetVariableId(vNames[i]);
		return &fast;
	}

	bool cRendererVitaForward::SetupPs3FastTranslucent(cMaterial *apMaterial,
		bool abFog, float afAlpha, float afCoverage, bool abSoft)
	{
		/* Selects the short program for a blended draw. False: use the general
		 * one (no texture, dithered coverage, or gamma outside the scene
		 * buffer). */
		if(!Ps3FastEffectsEnabled() || afCoverage < 0.999f ||
			apMaterial->GetTexture(eMaterialTexture_Diffuse) == NULL ||
			fabsf(GetSceneInverseGamma() - 1.0f) >= 0.0001f) return false;
		const int lBlend = cMath::Clamp((int)apMaterial->GetBlendMode(), 1, 5);
		cPs3FastEffect *pFast = GetPs3FastEffect(ePs3FastEffect_Translucent,
			lBlend + (abFog ? 8 : 0) + (abSoft ? 16 : 0));
		if(pFast == NULL) return false;
		SetProgram(pFast->mpProgram);
		SetTexture(1, abSoft ? mpPs3DepthTexture : NULL);
		if(abSoft)
		{
			float fBias;
			const cVector3f vScale = GetPs3DepthScale(fBias);
			pFast->mpProgram->SetVec4f(pFast->mvVars[cPs3FastEffect::eAoDepth],
				vScale.x, vScale.y, vScale.z, fBias);
			const cMatrixf& mtxProjection = mpCurrentFrustum->GetProjectionMatrix();
			pFast->mpProgram->SetVec4f(pFast->mvVars[cPs3FastEffect::eProjection],
				-0.5f * mtxProjection.m[0][0], 0.5f * mtxProjection.m[1][1], 0.5f, 0.5f);
		}
		pFast->mpProgram->SetFloat(pFast->mvVars[cPs3FastEffect::eAlpha], afAlpha);
		if(abFog)
		{
			const float fLength = cMath::Max(mpCurrentWorld->GetFogEnd() -
				mpCurrentWorld->GetFogStart(), 0.0001f);
			pFast->mpProgram->SetVec2f(
				pFast->mvVars[cPs3FastEffect::eFogStartLength], -1.0f / fLength,
				-mpCurrentWorld->GetFogStart() / fLength);
			pFast->mpProgram->SetFloat(pFast->mvVars[cPs3FastEffect::eFogFalloff],
				cMath::Max(mpCurrentWorld->GetFogFalloffExp(), 0.0001f));
			pFast->mpProgram->SetFloat(pFast->mvVars[cPs3FastEffect::eFogDensity],
				mpCurrentWorld->GetFogColor().a);
		}
		return true;
	}

	bool cRendererVitaForward::DrawPs3Water(iRenderable *apObject,
		cMaterial *apMaterial)
	{
		// 0: painted surface as before, 1: no reflection, 2: everything.
		static const int lMode = PS3ConfigNumber("water.cfg", 2);
		iTexture *pDiffuse = apMaterial->GetTexture(eMaterialTexture_Diffuse);
		iTexture *pNormal = apMaterial->GetTexture(eMaterialTexture_NMap);
		if(lMode == 0 || pDiffuse == NULL || pNormal == NULL ||
			mpSceneFrameBuffer == NULL ||
			mpLowLevelGraphics->GetCurrentFrameBuffer() != mpSceneFrameBuffer)
			return false;

		cMaterialType_Water_Vars *pVars =
			static_cast<cMaterialType_Water_Vars*>(apMaterial->GetVars());
		const bool bFog = mpCurrentWorld->GetFogActive() &&
			apMaterial->GetAffectedByFog();
		cPs3FastEffect *pFast = GetPs3FastEffect(ePs3FastEffect_Water,
			(bFog ? 1 : 0) | (pVars->mbHasReflection && lMode > 1 ? 2 : 0));
		if(pFast == NULL) return false;

		// As big as the biggest scene size, so that a change of size is free.
		const cVector2l vBehindSize(1280, 720);
		if(mpPs3BehindWater == NULL)
		{
			mpPs3BehindWater = mpGraphics->CreateTexture("Ps3BehindWater",
				eTextureType_2D, eTextureUsage_RenderTarget);
			if(mpPs3BehindWater && !mpPs3BehindWater->CreateFromRawData(
				cVector3l(vBehindSize.x, vBehindSize.y, 1), ePixelFormat_RGBA, NULL))
			{
				mpGraphics->DestroyTexture(mpPs3BehindWater);
				mpPs3BehindWater = NULL;
			}
			if(mpPs3BehindWater == NULL) return false;
			mpPs3BehindWater->SetFilter(eTextureFilter_Bilinear);
			mpPs3BehindWater->SetWrapSTR(eTextureWrap_ClampToEdge);
		}
		const cVector2l vScene(mpSceneColorTexture->GetWidth(),
			mpSceneColorTexture->GetHeight());
		if(mlPs3BehindWaterFrame != GetRenderFrameCount())
		{
			mlPs3BehindWaterFrame = GetRenderFrameCount();
			mpLowLevelGraphics->CopyFrameBufferToTexure(mpPs3BehindWater,
				cVector2l(0, 0), vScene, cVector2l(0, 0));
		}

		SetProgram(pFast->mpProgram);
		iGpuProgram *pProgram = pFast->mpProgram;
		const int *pVar = pFast->mvVars;
		pProgram->SetVec4f(pVar[cPs3FastEffect::eWaves],
			GetTimeCount() * pVars->mfWaveSpeed, pVars->mfWaveAmplitude * 0.04f,
			pVars->mfWaveFreq * 10.0f, pVars->mfRefractionScale);
		const cMatrixf& mtxProjection = mpCurrentFrustum->GetProjectionMatrix();
		const float fUsedX = (float)vScene.x / vBehindSize.x;
		const float fUsedY = (float)vScene.y / vBehindSize.y;
		pProgram->SetVec4f(pVar[cPs3FastEffect::eProjection],
			-0.5f * mtxProjection.m[0][0] * fUsedX,
			0.5f * mtxProjection.m[1][1] * fUsedY, 0.5f * fUsedX, 0.5f * fUsedY);
		pProgram->SetVec2f(pVar[cPs3FastEffect::eBehindMax],
			fUsedX - 0.5f / vBehindSize.x, fUsedY - 0.5f / vBehindSize.y);
		if(bFog)
		{
			const float fLength = cMath::Max(mpCurrentWorld->GetFogEnd() -
				mpCurrentWorld->GetFogStart(), 0.0001f);
			pProgram->SetVec2f(pVar[cPs3FastEffect::eFogStartLength],
				-1.0f / fLength, -mpCurrentWorld->GetFogStart() / fLength);
			pProgram->SetFloat(pVar[cPs3FastEffect::eFogFalloff],
				cMath::Max(mpCurrentWorld->GetFogFalloffExp(), 0.0001f));
			pProgram->SetColor4f(pVar[cPs3FastEffect::eFogColor],
				mpCurrentWorld->GetFogColor());
		}
		const cMatrixf& mtxView = mpCurrentFrustum->GetViewMatrix();
		pProgram->SetVec3f(pVar[cPs3FastEffect::eUp],
			mtxView.m[0][1], mtxView.m[1][1], mtxView.m[2][1]);
		// fade = saturate(viewZ * z + w), view z being negative ahead.
		float fFadeScale = 0.0f, fFadeBias = 1.0f;
		if(pVars->mfReflectionFadeEnd > 0)
		{
			const float fLength = cMath::Max(pVars->mfReflectionFadeEnd -
				pVars->mfReflectionFadeStart, 0.0001f);
			fFadeScale = 1.0f / fLength;
			fFadeBias = 1.0f + pVars->mfReflectionFadeStart / fLength;
		}
		pProgram->SetVec4f(pVar[cPs3FastEffect::eFresnel], pVars->mfFrenselBias,
			pVars->mfFrenselPow, fFadeScale, fFadeBias);

		SetBlendMode(eMaterialBlendMode_None);
		SetTexture(0, pDiffuse);
		SetTexture(1, pNormal);
		SetTexture(2, mpPs3BehindWater);
		SetTextureRange(NULL, 3);
		SetMatrix(apObject->GetModelMatrixPtr());
		SetVertexBuffer(apObject->GetVertexBuffer());
		DrawCurrent();
		return true;
	}

	void cRendererVitaForward::SetupPs3FastFog(cPs3FastSolid& aSolid)
	{
		iGpuProgram *pProgram = aSolid.mpProgram;
		const bool bFog = mpCurrentWorld->GetFogActive();
		const float fLength = cMath::Max(mpCurrentWorld->GetFogEnd() -
			mpCurrentWorld->GetFogStart(), 0.0001f);
		// fog = saturate(viewZ * x + y), view z being negative ahead.
		pProgram->SetVec2f(aSolid.mVars.mlFogStartLength,
			bFog ? -1.0f / fLength : 0.0f,
			bFog ? -mpCurrentWorld->GetFogStart() / fLength : 0.0f);
		cColor fogColor = mpCurrentWorld->GetFogColor();
		if(!bFog) fogColor.a = 0.0f;
		pProgram->SetColor4f(aSolid.mVars.mlFogColor, fogColor);
		pProgram->SetFloat(aSolid.mVars.mlFogFalloff,
			cMath::Max(mpCurrentWorld->GetFogFalloffExp(), 0.0001f));
	}

	const cVitaForwardFrameLightUploadPacket&
	cRendererVitaForward::GetFrameLightPacket(const cSelectedLight& aLight,
		cVitaForwardFrameLightUploadPacket& aFallback)
	{
		const int lOrder = aLight.mlStableOrder;
		if(lOrder >= 0 && static_cast<size_t>(lOrder) <
			mvFrameLightUploadPackets.size())
		{
			const cVitaForwardFrameLightUploadPacket& packet =
				mvFrameLightUploadPackets[static_cast<size_t>(lOrder)];
			if(VitaForwardFrameLightUploadPacketMatches(packet, aLight.mpLight,
				mpCurrentFrustum, static_cast<unsigned int>(lOrder),
				mlFrameLightUploadGeneration, GetRenderFrameCount()))
				return packet;
		}
		BuildFrameLightUploadPacket(aLight.mpLight,
			lOrder >= 0 ? static_cast<unsigned int>(lOrder) : 0, aFallback);
		return aFallback;
	}

	/* The falloff ramps of EvaluateFalloff in the shader source, by mode:
	 * position = saturate((coordinate - start) / (end - start)). */
	static const float gvPs3FalloffStart[3] = {
		0.0549019608f, 0.7568627451f, 0.9607843137f };
	static const float gvPs3FalloffInvLength[3] = {
		1.0f / (1.0039215686f - 0.0549019608f),
		1.0f / (0.9921568627f - 0.7568627451f),
		1.0f / (0.9921568627f - 0.9607843137f) };
	static const float gvPs3FalloffPeak[3] = { 1.0f, 1.0f, 0.9882352941f };

	extern bool gbPS3AllShadowCasters;	// Renderer.cpp
	static const int kPs3ShadowSize = 512;

	bool cRendererVitaForward::CreatePs3DepthProgram()
	{
		if(mpPs3ShadowProgram) return true;
		mpPs3ShadowProgram = CreateInlineProgram("VitaForwardShadowCaster",
			&mpPs3ShadowVertexShader, &mpPs3ShadowFragmentShader);
		if(mpPs3ShadowProgram == NULL) return false;
		mpPs3ShadowProgram->SetSamplerToUnit("uAlphaMap", 0);
		mvPs3ShadowVars[0] = mpPs3ShadowProgram->GetVariableId("uHasAlpha");
		mvPs3ShadowVars[1] = mpPs3ShadowProgram->GetVariableId("uCoverage");
		mvPs3ShadowVars[2] = mpPs3ShadowProgram->GetVariableId("uUvMatrix");
		return true;
	}

	/* The glow around a flame is a flat square that always faces the camera.
	 * Cut off by the depth buffer, its edge slides over the lamp as the camera
	 * moves. So, as on the PC, it is drawn whole, and as strong as the part of
	 * the flame that can be seen: the GPU counts the pixels of a box around the
	 * flame, with and without the depth test. The answer comes a few frames
	 * later, and the glow follows it smoothly. */
	void cRendererVitaForward::MeasurePs3Halos()
	{
		static const bool bOn = PS3ConfigNumber("nohalofix.cfg", 0) == 0;
		if(bOn == false || mpCurrentSettings->mbIsReflection ||
			mpShapeBox == NULL || CreatePs3DepthProgram() == false) return;
		const int lFrame = GetRenderFrameCount();

		// Answers, oldest first.
		for(unsigned int i = 1; i <= 4; ++i)
		{
			const unsigned int lSet = (mlPs3HaloSet + i) % 4;
			std::vector<iRenderable*>& vSet = mvPs3HaloSets[lSet];
			if(vSet.empty() || PS3PixelMarksReady(lSet) == false) continue;
			for(size_t h = 0; h < vSet.size(); ++h)
			{
				std::map<iRenderable*, cPs3Halo>::iterator it = m_mapPs3Halos.find(vSet[h]);
				if(it == m_mapPs3Halos.end()) continue;
				const int lSeen = (int)(PS3PixelMarkValue(lSet, h * 2 + 1) - PS3PixelMarkValue(lSet, h * 2));
				const int lAll = (int)(PS3PixelMarkValue(lSet, h * 2 + 2) - PS3PixelMarkValue(lSet, h * 2 + 1));
				if(lAll <= 0 || lSeen < 0) { it->second.mfTarget = 0; continue; }
				const float fSeen = cMath::Min((float)lSeen / (float)lAll, 1.0f);
				if(it->second.mfAlpha < 0) it->second.mfAlpha = fSeen;
				it->second.mfTarget = fSeen;
			}
			vSet.clear();
		}

		mlPs3HaloSet = (mlPs3HaloSet + 1) % 4;
		std::vector<iRenderable*>& vNow = mvPs3HaloSets[mlPs3HaloSet];
		vNow.clear();
		cRenderableVecIterator objectIt =
			mpCurrentRenderList->GetArrayIterator(eRenderListType_Translucent);
		while(objectIt.HasNext())
		{
			iRenderable *pObject = objectIt.Next();
			if(pObject->GetRenderType() != eRenderableType_Billboard ||
				pObject->UsesOcclusionQuery() == false) continue;
			std::map<iRenderable*, cPs3Halo>::iterator it = m_mapPs3Halos.find(pObject);
			if(it == m_mapPs3Halos.end() || it->second.mlFrame < lFrame - 8)
			{
				cPs3Halo& halo = m_mapPs3Halos[pObject];
				halo.mfAlpha = -1.0f;	// not known yet
				halo.mfTarget = 0;
				halo.mlFrame = lFrame;
				it = m_mapPs3Halos.find(pObject);
			}
			cPs3Halo& halo = it->second;
			halo.mlFrame = lFrame;
			if(halo.mfAlpha >= 0)
			{
				halo.mfAlpha += (halo.mfTarget - halo.mfAlpha) * 0.4f;
				if(cMath::Abs(halo.mfTarget - halo.mfAlpha) < 0.01f) halo.mfAlpha = halo.mfTarget;
			}
			if(vNow.size() < (kPS3PixelMarks - 1) / 2) vNow.push_back(pObject);
		}
		if(m_mapPs3Halos.size() > 256)
		{
			std::map<iRenderable*, cPs3Halo>::iterator it = m_mapPs3Halos.begin();
			while(it != m_mapPs3Halos.end())
			{
				if(it->second.mlFrame < lFrame - 8) m_mapPs3Halos.erase(it++);
				else ++it;
			}
		}
		if(vNow.empty()) return;

		SetDepthWrite(false);
		SetDepthTestFunc(eDepthTestFunc_LessOrEqual);
		SetBlendMode(eMaterialBlendMode_None);
		SetAlphaMode(eMaterialAlphaMode_Solid);
		SetChannelMode(eMaterialChannelMode_None);
		SetTextureRange(NULL, 0);
		SetProgram(mpPs3ShadowProgram);
		mpPs3ShadowProgram->SetFloat(mvPs3ShadowVars[0], 0.0f);
		mpPs3ShadowProgram->SetFloat(mvPs3ShadowVars[1], 1.0f);
		mpPs3ShadowProgram->SetMatrixf(mvPs3ShadowVars[2], cMatrixf::Identity);
		SetVertexBuffer(mpShapeBox);
		PS3PixelMark(mlPs3HaloSet, 0, false);
		for(size_t h = 0; h < vNow.size(); ++h)
		{
			cBillboard *pHalo = static_cast<cBillboard*>(vNow[h]);
			cPs3Halo& halo = m_mapPs3Halos[vNow[h]];
			halo.m_mtxSource = cMath::MatrixMul(pHalo->GetWorldMatrix(),
				cMath::MatrixScale(pHalo->GetHaloSourceSize()));
			SetMatrix(&halo.m_mtxSource);
			SetDepthTest(true);
			DrawCurrent();
			PS3PixelMark(mlPs3HaloSet, h * 2 + 1, false);
			SetDepthTest(false);
			DrawCurrent();
			PS3PixelMark(mlPs3HaloSet, h * 2 + 2, h + 1 == vNow.size());
		}
		SetDepthTest(true);
		SetChannelMode(eMaterialChannelMode_RGBA);
	}

	bool cRendererVitaForward::CreatePs3Shadows()
	{
		if(mlPs3ShadowState != 0) return mlPs3ShadowState > 0;
		mlPs3ShadowState = -1;
		if(PS3ConfigNumber("noshadows.cfg", 0) != 0) return false;
		if(CreatePs3DepthProgram() == false) return false;

		// Only depth is kept; the colour target is there because there has to
		// be one, and it borrows memory that is only used after the scene.
		const cVector2l vSize(kPs3ShadowSize, kPs3ShadowSize);
		mpPs3ShadowColor = mpGraphics->CreateTexture("Ps3ShadowColor",
			eTextureType_2D, eTextureUsage_RenderTarget);
		bool bOk = mpPs3ShadowColor && mpSceneEffectsResolveTexture &&
			PS3ShareTexture(mpPs3ShadowColor, mpSceneEffectsResolveTexture, vSize.x, vSize.y);
		for(int i = 0; bOk && i < kPs3Shadows; ++i)
		{
			cPs3Shadow& shadow = mvPs3Shadows[i];
			shadow.mpDepth = mpGraphics->CreateDepthStencilBuffer(vSize, 24, 8, false);
			shadow.mpTexture = mpGraphics->CreateTexture("Ps3Shadow",
				eTextureType_2D, eTextureUsage_RenderTarget);
			shadow.mpFrameBuffer = mpGraphics->CreateFrameBuffer("Ps3Shadow");
			bOk = shadow.mpDepth && shadow.mpTexture && shadow.mpFrameBuffer &&
				PS3ShareDepth(shadow.mpTexture, shadow.mpDepth, true);
			if(bOk == false) break;
			shadow.mpTexture->SetFilter(eTextureFilter_Bilinear);
			shadow.mpTexture->SetWrapSTR(eTextureWrap_ClampToEdge);
			shadow.mpFrameBuffer->SetTexture2D(0, mpPs3ShadowColor);
			shadow.mpFrameBuffer->SetDepthStencilBuffer(shadow.mpDepth);
			bOk = shadow.mpFrameBuffer->CompileAndValidate();
		}
		if(bOk == false)
		{
			Warning("No memory for shadow maps\n");
			DestroyPs3Shadows();
			mlPs3ShadowState = -1;
			return false;
		}
		mlPs3ShadowState = 1;
		return true;
	}

	void cRendererVitaForward::DestroyPs3Shadows()
	{
		for(int i = 0; i < kPs3Shadows; ++i)
		{
			cPs3Shadow& shadow = mvPs3Shadows[i];
			if(shadow.mpFrameBuffer) mpGraphics->DestroyFrameBuffer(shadow.mpFrameBuffer);
			if(shadow.mpTexture) mpGraphics->DestroyTexture(shadow.mpTexture);
			if(shadow.mpDepth) mpGraphics->DestoroyDepthStencilBuffer(shadow.mpDepth);
			shadow = cPs3Shadow();
		}
		if(mpPs3ShadowColor) mpGraphics->DestroyTexture(mpPs3ShadowColor);
		mpPs3ShadowColor = NULL;
		DestroyInlineProgram(mpPs3ShadowProgram, mpPs3ShadowVertexShader,
			mpPs3ShadowFragmentShader);
		mpPs3ShadowProgram = NULL;
		mlPs3ShadowState = 0;
	}

	int cRendererVitaForward::FindPs3Shadow(iLight *apLight) const
	{
		for(int i = 0; i < kPs3Shadows; ++i)
			if(mvPs3Shadows[i].mpLight == apLight && mvPs3Shadows[i].mbReady) return i;
		return -1;
	}

	void cRendererVitaForward::RenderPs3Shadows()
	{
		if(mpPs3ShadowWorld != mpCurrentWorld)
		{
			// The old world's lights are gone: only forget them.
			mpPs3ShadowWorld = mpCurrentWorld;
			for(int i = 0; i < kPs3Shadows; ++i)
			{
				mvPs3Shadows[i].mpLight = NULL;
				mvPs3Shadows[i].mbReady = false;
				mvPs3Shadows[i].mData.mCache = cShadowMapLightCache();
			}
		}
		if(mlPs3ShadowState < 0 || Ps3FastEffectsEnabled() == false) return;

		// The strongest lights around.
		struct cWanted { iLight *mpLight; float mfScore; };
		cWanted vWanted[kPs3Shadows];
		int lWanted = 0;
		const cVector3f vCamera = mpCurrentFrustum->GetOrigin();
		for(size_t i = 0; i < mvFrameLocalLights.size(); ++i)
		{
			iLight *pLight = mvFrameLocalLights[i];
			if(pLight->GetLightType() != eLightType_Spot ||
				!pLight->GetCastShadows()) continue;
			cLightSpot *pSpot = static_cast<cLightSpot*>(pLight);
			const float fRadius = LightSelectionRadius(pSpot);
			if(fRadius <= 0.0001f || !pSpot->CollidesWithFrustum(mpCurrentFrustum)) continue;
			const float fRatio = cMath::Vector3Dist(pSpot->GetWorldPosition(), vCamera) / fRadius;
			float fScore = LightSelectionIntensity(pSpot) * cMath::Max(1.0f - fRatio * fRatio, 0.05f);
			// Those that have a map already keep it when it is close.
			if(FindPs3Shadow(pLight) >= 0) fScore *= 1.3f;
			int lPos = lWanted < kPs3Shadows ? lWanted++ : kPs3Shadows;
			while(lPos > 0 && vWanted[lPos - 1].mfScore < fScore)
			{
				if(lPos < kPs3Shadows) vWanted[lPos] = vWanted[lPos - 1];
				--lPos;
			}
			if(lPos < kPs3Shadows) { vWanted[lPos].mpLight = pLight; vWanted[lPos].mfScore = fScore; }
		}
		if(lWanted == 0 || CreatePs3Shadows() == false) return;

		const int lFrame = GetRenderFrameCount();
		cPs3Shadow *vUse[kPs3Shadows];
		for(int i = 0; i < lWanted; ++i)
		{
			vUse[i] = NULL;
			for(int j = 0; j < kPs3Shadows; ++j)
				if(mvPs3Shadows[j].mpLight == vWanted[i].mpLight) vUse[i] = &mvPs3Shadows[j];
			if(vUse[i]) vUse[i]->mlWantedFrame = lFrame;
		}
		for(int i = 0; i < lWanted; ++i)
		{
			if(vUse[i]) continue;
			for(int j = 0; j < kPs3Shadows; ++j)
			{
				cPs3Shadow& shadow = mvPs3Shadows[j];
				if(shadow.mpLight && shadow.mlWantedFrame == lFrame) continue;
				if(vUse[i] == NULL || shadow.mpLight == NULL ||
					(vUse[i]->mpLight && shadow.mlWantedFrame < vUse[i]->mlWantedFrame))
					vUse[i] = &shadow;
			}
			if(vUse[i] == NULL) break;
			vUse[i]->mpLight = vWanted[i].mpLight;
			vUse[i]->mbReady = false;
			vUse[i]->mlWantedFrame = lFrame;
			vUse[i]->mlCheckedFrame = -1000;
			vUse[i]->mData.mCache = cShadowMapLightCache();
		}
		// Look at two of them in a frame, those first that waited longest.
		for(int n = 0; n < 2; ++n)
		{
			cPs3Shadow *pNext = NULL;
			for(int i = 0; i < lWanted; ++i)
				if(vUse[i] && vUse[i]->mlCheckedFrame != lFrame &&
					(pNext == NULL || vUse[i]->mlCheckedFrame < pNext->mlCheckedFrame))
					pNext = vUse[i];
			if(pNext == NULL) break;
			pNext->mlCheckedFrame = lFrame;
			const int lDraws = mlPs3ShadowDraws;
			RenderPs3ShadowMap(*pNext);
			// A big map is enough for one frame: the other one waits for the next.
			if(mlPs3ShadowDraws - lDraws > 40) break;
		}
	}

	void cRendererVitaForward::RenderPs3ShadowMap(cPs3Shadow& aShadow)
	{
		mvShadowCasters.resize(0);
		SetOcclusionPlanesActive(false);
		gbPS3AllShadowCasters = true;
		const bool bCasters = SetupShadowMapRendering(aShadow.mpLight);
		gbPS3AllShadowCasters = false;
		SetOcclusionPlanesActive(true);
		if(bCasters == false)
		{
			aShadow.mbReady = false;
			return;
		}
		if(ShadowMapNeedsUpdate(aShadow.mpLight, &aShadow.mData) == false && aShadow.mbReady) return;

		cLightSpot *pLight = static_cast<cLightSpot*>(aShadow.mpLight);
		cFrustum *pViewFrustum = mpCurrentFrustum;
		cFrustum *pLightFrustum = pLight->GetFrustum();
		SetDepthTest(true);
		SetDepthWrite(true);
		SetDepthTestFunc(eDepthTestFunc_LessOrEqual);
		SetBlendMode(eMaterialBlendMode_None);
		SetAlphaMode(eMaterialAlphaMode_Solid);
		SetChannelMode(eMaterialChannelMode_None);
		SetTextureRange(NULL, 0);
		mpLowLevelGraphics->SetPolygonOffsetActive(true);
		mpLowLevelGraphics->SetPolygonOffset(
			mpCurrentSettings->mfShadowMapBias * pLight->GetShadowMapBiasMul(),
			mpCurrentSettings->mfShadowMapSlopeScaleBias * pLight->GetShadowMapSlopeScaleBiasMul());
		SetFrameBuffer(aShadow.mpFrameBuffer, false, false);
		mpLowLevelGraphics->SetClearDepth(1.0f);
		ClearFrameBuffer(eClearFrameBufferFlag_Depth, false);

		mpCurrentFrustum = pLightFrustum;
		SetFrustumProjection(pLightFrustum);
		SetProgram(mpPs3ShadowProgram);
		for(size_t i = 0; i < mvShadowCasters.size(); ++i)
		{
			iRenderable *pObject = mvShadowCasters[i];
			cMaterial *pMaterial = pObject->GetMaterial();
			if(pMaterial == NULL || pMaterial->GetType()->IsTranslucent()) continue;
			iTexture *pAlpha = pMaterial->GetTexture(eMaterialTexture_Alpha);
			SetTexture(0, pAlpha);
			mpPs3ShadowProgram->SetFloat(mvPs3ShadowVars[0], pAlpha ? 1.0f : 0.0f);
			mpPs3ShadowProgram->SetFloat(mvPs3ShadowVars[1],
				cMath::Clamp(pObject->GetCoverageAmount(), 0.0f, 1.0f));
			mpPs3ShadowProgram->SetMatrixf(mvPs3ShadowVars[2],
				pMaterial->HasUvAnimation() ? pMaterial->GetUvMatrix() : cMatrixf::Identity);
			SetMatrix(pObject->GetModelMatrix(pLightFrustum));
			SetVertexBuffer(pObject->GetVertexBuffer());
			DrawCurrent();
			++mlPs3ShadowDraws;
		}
		static int lLogs = 0;
		if(lLogs < 40)
		{
			++lLogs;
			Log("[ps3 shadow] '%s': %u casters\n", pLight->GetName().c_str(), (unsigned)mvShadowCasters.size());
		}

		SetTextureRange(NULL, 0);
		mpLowLevelGraphics->SetPolygonOffsetActive(false);
		SetChannelMode(eMaterialChannelMode_RGBA);
		mpCurrentFrustum = pViewFrustum;
		if(mbScenePostFrameActive) SetFrameBuffer(mpSceneFrameBuffer, false, false);
		else SetFrameBuffer(mpCurrentRenderTarget->mpFrameBuffer, true, true);
		SetFrustumProjection(pViewFrustum);
		aShadow.mbReady = true;
	}

	int cRendererVitaForward::FindPs3Gobo(const cSelectedLight *apSelectedLights,
		int alCount, int& alSpot, int& alShadow) const
	{
		static const bool bOn = PS3ConfigNumber("nogobos.cfg", 0) == 0;
		alSpot = 0;
		alShadow = -1;
		for(int i = 0; i < alCount; ++i)
		{
			iLight *pLight = apSelectedLights[i].mpLight;
			if(pLight->GetLightType() != eLightType_Spot) continue;
			alSpot = 1;
			if(bOn && pLight->GetGoboTexture() &&
				pLight->GetGoboTexture()->GetType() == eTextureType_2D)
			{
				alShadow = FindPs3Shadow(pLight);
				alSpot = alShadow >= 0 ? 4 : 2;
				return i;
			}
		}
		if(alSpot == 0) return -1;
		for(int i = 0; i < alCount; ++i)
		{
			alShadow = FindPs3Shadow(apSelectedLights[i].mpLight);
			if(alShadow < 0) continue;
			alSpot = 3;
			return i;
		}
		return -1;
	}

	void cRendererVitaForward::UploadPs3FastLights(cPs3FastSolid& aSolid,
		const cSelectedLight *apSelectedLights, int alSelectedCount,
		const cColor& aBoxAmbient, int alGobo)
	{
		iGpuProgram *pProgram = aSolid.mpProgram;
		const cForwardProgramVars& vars = aSolid.mVars;
		pProgram->SetColor3f(vars.mlBoxAmbient, aBoxAmbient);
		if(alSelectedCount <= 0) return;

		cVitaForwardFrameLightUploadPacket vFallback[kMaxForwardLights];
		const cVitaForwardFrameLightUploadPacket *vPackets[kMaxForwardLights];
		float fLantern = 0.0f;
		const cVitaForwardFrameLightUploadPacket *pGoboPacket = NULL;
		for(int i = 0; i < alSelectedCount; ++i)
		{
			vPackets[i] = &GetFrameLightPacket(apSelectedLights[i], vFallback[i]);
			if(i == alGobo) pGoboPacket = vPackets[i];
			// The hand lantern ignores normal maps; only slot 0 can do that.
			if(vPackets[i]->mfCone < -1.5f)
			{
				fLantern = 1.0f;
				std::swap(vPackets[0], vPackets[i]);
			}
		}
		pProgram->SetFloat(aSolid.mlLantern, fLantern);
		if(pGoboPacket)
		{
			// The shader puts the picture on the last light.
			for(int i = 0; i < alSelectedCount; ++i)
				if(vPackets[i] == pGoboPacket)
				{
					std::swap(vPackets[i], vPackets[alSelectedCount - 1]);
					break;
				}
			struct cGoboProjection { iLight *mpLight; int mlFrame; cMatrixf mMatrix; };
			static cGoboProjection vCache[8] = {};
			static int lNext = 0;
			iLight *pLight = apSelectedLights[alGobo].mpLight;
			cGoboProjection *pUse = NULL;
			for(int i = 0; i < 8; ++i)
				if(vCache[i].mpLight == pLight && vCache[i].mlFrame == GetRenderFrameCount())
					pUse = &vCache[i];
			if(pUse == NULL)
			{
				pUse = &vCache[lNext++ & 7];
				pUse->mpLight = pLight;
				pUse->mlFrame = GetRenderFrameCount();
				pUse->mMatrix = cMath::MatrixMul(
					static_cast<cLightSpot*>(pLight)->GetViewProjMatrix(),
					cMath::MatrixInverse(mpCurrentFrustum->GetViewMatrix()));
			}
			const cMatrixf& m = pUse->mMatrix;
			pProgram->SetVec4f(aSolid.mlGoboX, m.m[0][0], m.m[0][1], m.m[0][2], m.m[0][3]);
			pProgram->SetVec4f(aSolid.mlGoboY, m.m[1][0], m.m[1][1], m.m[1][2], m.m[1][3]);
			pProgram->SetVec4f(aSolid.mlGoboW, m.m[3][0], m.m[3][1], m.m[3][2], m.m[3][3]);
			if(aSolid.mlSpot >= 3)
				pProgram->SetVec4f(aSolid.mlGoboZ, m.m[2][0], m.m[2][1], m.m[2][2], m.m[2][3]);
		}

		float vScale[4] = { 0, 0, 0, 0 }, vBias[4] = { 1, 1, 1, 1 };
		float vSpecular[4] = { 0, 0, 0, 0 };
		for(int i = 0; i < alSelectedCount; ++i)
		{
			const cVitaForwardFrameLightUploadPacket& packet = *vPackets[i];
			const int lPacked = static_cast<int>(packet.mfPackedFalloffMode + 0.5f);
			const int lRadial = cMath::Clamp(lPacked % 3, 0, 2);
			const int lSpot = cMath::Clamp(lPacked / 3, 0, 2);
			float fPeak = gvPs3FalloffPeak[lRadial];
			vScale[i] = packet.mfInverseRadius * packet.mfInverseRadius *
				gvPs3FalloffInvLength[lRadial];
			vBias[i] = -gvPs3FalloffStart[lRadial] * gvPs3FalloffInvLength[lRadial];
			vSpecular[i] = packet.mfColorA;
			pProgram->SetVec4f(vars.mlLightPositionRadius[i], packet.mfPositionX,
				packet.mfPositionY, packet.mfPositionZ, packet.mfInverseRadius);
			if(packet.mfCone >= 0.0f && (vPackets[i] != pGoboPacket || aSolid.mlSpot == 3))
			{
				// coordinate = 1 - (dot(L, dir) - cos) / (1 - cos)
				const float fInvLength = gvPs3FalloffInvLength[lSpot];
				const float fInvCone = 1.0f / cMath::Max(1.0f - packet.mfCone, 0.0001f);
				const float fLength = sqrtf(packet.mfDirectionX * packet.mfDirectionX +
					packet.mfDirectionY * packet.mfDirectionY +
					packet.mfDirectionZ * packet.mfDirectionZ);
				const float fScale = -fInvCone * fInvLength / cMath::Max(fLength, 0.0001f);
				fPeak *= gvPs3FalloffPeak[lSpot];
				pProgram->SetVec4f(vars.mlLightDirectionCone[i],
					packet.mfDirectionX * fScale, packet.mfDirectionY * fScale,
					packet.mfDirectionZ * fScale,
					(1.0f + packet.mfCone * fInvCone - gvPs3FalloffStart[lSpot]) *
						fInvLength);
			}
			else
				pProgram->SetVec4f(vars.mlLightDirectionCone[i], 0, 0, 0, 0);
			pProgram->SetVec4f(vars.mlLightColor[i], packet.mfColorR * fPeak,
				packet.mfColorG * fPeak, packet.mfColorB * fPeak, packet.mfColorA);
		}
		pProgram->SetVec4f(aSolid.mlFalloffScale, vScale[0], vScale[1],
			vScale[2], vScale[3]);
		pProgram->SetVec4f(aSolid.mlFalloffBias, vBias[0], vBias[1],
			vBias[2], vBias[3]);
		pProgram->SetVec4f(aSolid.mlSpecularAlpha, vSpecular[0], vSpecular[1],
			vSpecular[2], vSpecular[3]);
	}
#endif

	void cRendererVitaForward::UploadObjectLights(
		const cSelectedLight *apSelectedLights, int alSelectedCount,
		const cColor& aBoxAmbient)
	{
		if(mpActiveForwardProgram == NULL || mpActiveForwardVars == NULL) return;

		iGpuProgram *pProgram = mpActiveForwardProgram;
		cForwardProgramVars& vars = *mpActiveForwardVars;
		const int lMaximumActiveLights = GetMaximumActiveLights();
		int lActiveLightCount = cMath::Clamp(alSelectedCount, 0,
			lMaximumActiveLights);
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		if(lActiveLightCount > 0)
		{
			if(mbDirectLightEvaluationEnabledForDiagnostics)
			{
				if(mlLastDirectLightObjectCount != 0xFFFFFFFFu)
					++mlLastDirectLightObjectCount;
			}
			else
			{
				if(mlLastSuppressedDirectLightObjectCount != 0xFFFFFFFFu)
					++mlLastSuppressedDirectLightObjectCount;
				lActiveLightCount = 0;
			}
		}
#endif
		pProgram->SetColor3f(vars.mlBoxAmbient, aBoxAmbient);
		pProgram->SetFloat(vars.mlActiveLightCount,
			static_cast<float>(lActiveLightCount));
		float vPackedFalloffModes[kMaxForwardLights] = {
			0.0f, 0.0f, 0.0f, 0.0f
		};

		const int lUniformWriteSlotCount =
			VitaForwardLightUniformWriteSlotCount(lMaximumActiveLights,
				kMaxForwardLights);
		for(int i = 0; i < lUniformWriteSlotCount; ++i)
		{
			if(i >= lActiveLightCount || apSelectedLights[i].mpLight == NULL)
			{
				pProgram->SetVec4f(
					vars.mlLightPositionRadius[i], 0, 0, 0, 1);
				pProgram->SetVec4f(
					vars.mlLightColor[i], 0, 0, 0, 0);
				pProgram->SetVec4f(
					vars.mlLightDirectionCone[i], 0, 0, 1, -1);
				continue;
			}

			iLight *pLight = apSelectedLights[i].mpLight;
			const int lStableOrder = apSelectedLights[i].mlStableOrder;
			const cVitaForwardFrameLightUploadPacket *pPacket = NULL;
			if(lStableOrder >= 0 && static_cast<size_t>(lStableOrder) <
				mvFrameLightUploadPackets.size())
			{
				const cVitaForwardFrameLightUploadPacket& candidate =
					mvFrameLightUploadPackets[static_cast<size_t>(lStableOrder)];
				if(VitaForwardFrameLightUploadPacketMatches(candidate, pLight,
					mpCurrentFrustum, static_cast<unsigned int>(lStableOrder),
					mlFrameLightUploadGeneration, GetRenderFrameCount()))
					pPacket = &candidate;
			}

			// Stable identities can be invalidated by a map/view transition or by a
			// future selection path which does not originate in the frame list. Keep
			// that case correct by using the same packet builder as the cached path.
			cVitaForwardFrameLightUploadPacket fallbackPacket;
			if(pPacket == NULL)
			{
				BuildFrameLightUploadPacket(pLight,
					lStableOrder >= 0 ? static_cast<unsigned int>(lStableOrder) : 0,
					fallbackPacket);
				pPacket = &fallbackPacket;
			}
			vPackedFalloffModes[i] = pPacket->mfPackedFalloffMode;
			pProgram->SetVec4f(
				vars.mlLightPositionRadius[i], pPacket->mfPositionX,
				pPacket->mfPositionY, pPacket->mfPositionZ,
				pPacket->mfInverseRadius);
			pProgram->SetVec4f(vars.mlLightColor[i], pPacket->mfColorR,
				pPacket->mfColorG, pPacket->mfColorB, pPacket->mfColorA);
			pProgram->SetVec4f(vars.mlLightDirectionCone[i],
				pPacket->mfDirectionX, pPacket->mfDirectionY,
				pPacket->mfDirectionZ, pPacket->mfCone);
		}
		pProgram->SetVec4f(vars.mlLightFalloffModes,
			vPackedFalloffModes[0], vPackedFalloffModes[1],
			vPackedFalloffModes[2], vPackedFalloffModes[3]);
	}

#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
	bool cRendererVitaForward::CreateShadowResources()
	{
		DestroyShadowResources();
		if(!VitaForwardSpotShadowSupported(mpLowLevelGraphics->GetCaps(
			eGraphicCaps_MaxTextureImageUnits)))
		{
			Warning("Vita forward: bounded spotlight shadows require five "
				"fragment texture units; this backend reports fewer.\n");
			return false;
		}

		mpShadowColorTexture = mpGraphics->CreateTexture(
			"VitaForwardSpotShadowColor", eTextureType_2D,
			eTextureUsage_RenderTarget);
		if(mpShadowColorTexture == NULL ||
			!mpShadowColorTexture->CreateFromRawData(
				cVector3l(kVitaForwardShadowMapSize,
					kVitaForwardShadowMapSize, 1),
				ePixelFormat_RGBA, NULL))
		{
			Error("Vita forward: could not allocate the spotlight shadow color "
				"texture.\n");
			DestroyShadowResources();
			return false;
		}
		mpShadowColorTexture->SetFilter(eTextureFilter_Nearest);
		mpShadowColorTexture->SetWrapSTR(eTextureWrap_ClampToEdge);

		mpShadowDepthBuffer = mpGraphics->CreateDepthStencilBuffer(
			cVector2l(kVitaForwardShadowMapSize,
				kVitaForwardShadowMapSize), 16, 0, false);
		mpShadowFrameBuffer = mpGraphics->CreateFrameBuffer(
			"VitaForwardSpotShadowBuffer");
		if(mpShadowDepthBuffer == NULL || mpShadowFrameBuffer == NULL)
		{
			Error("Vita forward: could not allocate the spotlight shadow "
				"frame buffer.\n");
			DestroyShadowResources();
			return false;
		}

		mpShadowFrameBuffer->SetTexture2D(0, mpShadowColorTexture);
		mpShadowFrameBuffer->SetDepthStencilBuffer(mpShadowDepthBuffer);
		if(!mpShadowFrameBuffer->CompileAndValidate())
		{
			Error("Vita forward: the spotlight shadow frame buffer is not "
				"supported by this graphics backend.\n");
			DestroyShadowResources();
			return false;
		}

		mShadowCache.mpTempDiffTexture = NULL;
		mShadowCache.mpTexture = mpShadowColorTexture;
		mShadowCache.mpBuffer = mpShadowFrameBuffer;
		mShadowCache.mlFrameCount = -1;
		mShadowCache.mCache = cShadowMapLightCache();
		mlLastShadowRenderFrame = -1000;
		mlShadowTransitionStartFrame = -1;
		return true;
	}

	void cRendererVitaForward::DestroyShadowResources()
	{
		mbFrameShadowReady = false;
		mbShadowResourcesReady = false;
		mpFrameShadowLight = NULL;
		mpShadowWorld = NULL;

		if(mpShadowFrameBuffer)
			mpGraphics->DestroyFrameBuffer(mpShadowFrameBuffer);
		if(mpShadowDepthBuffer)
			mpGraphics->DestoroyDepthStencilBuffer(mpShadowDepthBuffer);
		if(mpShadowColorTexture)
			mpGraphics->DestroyTexture(mpShadowColorTexture);

		mpShadowFrameBuffer = NULL;
		mpShadowDepthBuffer = NULL;
		mpShadowColorTexture = NULL;
		mlShadowTransitionStartFrame = -1;
		mShadowCache.mpTempDiffTexture = NULL;
		mShadowCache.mpTexture = NULL;
		mShadowCache.mpBuffer = NULL;
		mShadowCache.mlFrameCount = -1;
		mShadowCache.mCache = cShadowMapLightCache();
		mbShadowRefreshWonPreviousImageTrailFrame = false;
		mtxCapturedShadowViewProjection = cMatrixf::Identity;
	}

	void cRendererVitaForward::SelectFrameShadowLight()
	{
		mbFrameShadowReady = false;
		if(mpShadowWorld != mpCurrentWorld)
		{
			// A world transition destroys its lights. Never inspect the previous
			// pointer after observing the world change.
			mpShadowWorld = mpCurrentWorld;
			mpFrameShadowLight = NULL;
			mShadowCache.mCache = cShadowMapLightCache();
			mlLastShadowRenderFrame = -1000;
			mlShadowTransitionStartFrame = -1;
		}

		if(!mbShadowResourcesReady || mpCurrentSettings == NULL ||
			!mpCurrentSettings->mbRenderShadows)
		{
			mpFrameShadowLight = NULL;
			return;
		}

		cLightSpot *pBestLight = NULL;
		float fBestScore = -1.0f;
		int lBestOrder = 0;
		cLightSpot *pPreviousLight = NULL;
		float fPreviousScore = -1.0f;
		const cVector3f& vCamera = mpCurrentFrustum->GetOrigin();

		for(size_t i = 0; i < mvFrameLocalLights.size(); ++i)
		{
			iLight *pLight = mvFrameLocalLights[i];
			if(pLight->GetLightType() != eLightType_Spot ||
				!pLight->GetCastShadows())
				continue;

			cLightSpot *pSpot = static_cast<cLightSpot*>(pLight);
			if(!pSpot->CollidesWithFrustum(mpCurrentFrustum)) continue;
			const float fRadius = LightSelectionRadius(pSpot);
			if(fRadius <= 0.0001f) continue;
			const float fDistanceRatio = cMath::Vector3Dist(
				pSpot->GetWorldPosition(), vCamera) / fRadius;
			const float fCameraWeight = cMath::Max(
				1.0f - fDistanceRatio * fDistanceRatio, 0.05f);
			const float fScore = LightSelectionIntensity(pSpot) * fCameraWeight;

			if(pSpot == mpFrameShadowLight)
			{
				pPreviousLight = pSpot;
				fPreviousScore = fScore;
			}
			if(pBestLight == NULL || fScore > fBestScore)
			{
				pBestLight = pSpot;
				fBestScore = fScore;
				lBestOrder = (int)i;
			}
			else if(fScore == fBestScore && (int)i < lBestOrder)
			{
				pBestLight = pSpot;
				lBestOrder = (int)i;
			}
		}

		// Keep the previous valid light until another candidate is decisively
		// stronger. This prevents two similar torches from exchanging the one
		// bounded shadow slot as the camera moves by a few pixels.
		if(pPreviousLight && pBestLight != pPreviousLight &&
			fBestScore <= fPreviousScore * 1.5f)
			pBestLight = pPreviousLight;

		if(mpFrameShadowLight != pBestLight)
			mlShadowTransitionStartFrame = GetRenderFrameCount();
		mpFrameShadowLight = pBestLight;
	}

	void cRendererVitaForward::RenderFrameShadowMap()
	{
		SelectFrameShadowLight();
		if(mpFrameShadowLight == NULL)
		{
			mbShadowRefreshWonPreviousImageTrailFrame = false;
			return;
		}
		const bool bImageTrail = mbScenePostFrameActive &&
			HasVisibleImageTrail();
		if(!bImageTrail)
			mbShadowRefreshWonPreviousImageTrailFrame = false;
		if(bImageTrail && !VitaForwardShadowRefreshWinsTrailFrame(
			mbShadowRefreshWonPreviousImageTrailFrame))
		{
			// The immediately following frame always belongs to the trail
			// recurrence, even for a caster whose authored animation would make a
			// refresh due every frame. Check shadow invalidation again next frame;
			// do not let its cache observe changes that have not been rendered yet.
			mbShadowRefreshWonPreviousImageTrailFrame = false;
			mbFrameShadowReady = mShadowCache.mlFrameCount >= 0 &&
				mShadowCache.mCache.mpLight == mpFrameShadowLight;
			return;
		}

		// SetupShadowMapRendering normally fills this vector. Clearing first also
		// makes the unsupported occlusion-query shortcut fail closed rather than
		// accidentally reusing another light's caster list.
		mvShadowCasters.resize(0);
		if(!SetupShadowMapRendering(mpFrameShadowLight)) return;

		const int lFrame = GetRenderFrameCount();
		const bool bCacheChanged = ShadowMapNeedsUpdate(mpFrameShadowLight,
			&mShadowCache);
		int lRefreshFrames = kVitaForwardShadowRefreshFrames;
		for(size_t i = 0; i < mvShadowCasters.size(); ++i)
		{
			iRenderable *pCaster = mvShadowCasters[i];
			cMaterial *pMaterial = pCaster->GetMaterial();
			if(pMaterial == NULL) continue;
			iTexture *pAlpha = pMaterial->GetTexture(eMaterialTexture_Alpha);
			const float fCoverage = pCaster->GetCoverageAmount();
			if(pMaterial->HasUvAnimation() ||
				(pAlpha && pAlpha->HasAnimation()) ||
				(fCoverage > 0.0f && fCoverage < 1.0f))
			{
				// Texture frames, UV transforms and dissolve coverage do not
				// increment an entity transform counter. Refresh them every frame.
				lRefreshFrames = VitaForwardSpotShadowRefreshCadence(true);
				break;
			}
			if(!pCaster->IsStatic())
			{
				lRefreshFrames = VitaForwardSpotShadowRefreshCadence(true);
				break;
			}
		}
		const bool bBoundedRefresh =
			VitaForwardSpotShadowRefreshDue(lFrame,
				mlLastShadowRenderFrame, lRefreshFrames);
		const bool bRefreshDue = bCacheChanged || bBoundedRefresh;
		if(bRefreshDue)
		{
			// A refresh already consumes scenes seven and eight. Preserve the
			// previous trail history on this frame, then resume accumulation on the
			// next one. This updates dynamic shadows throughout long trail effects
			// without ever opening a ninth GXM scene.
			if(bImageTrail)
				mbSkipImageTrailAccumulationThisFrame = true;
			mbShadowRefreshWonPreviousImageTrailFrame = bImageTrail;
			RenderShadowCastersToColor(mpFrameShadowLight);
			if(!mbShadowResourcesReady)
			{
				mbShadowRefreshWonPreviousImageTrailFrame = false;
				return;
			}
			mlLastShadowRenderFrame = lFrame;
			mShadowCache.mlFrameCount = lFrame;
			mtxCapturedShadowViewProjection =
				mpFrameShadowLight->GetViewProjMatrix();
		}
		else
		{
			mbShadowRefreshWonPreviousImageTrailFrame = false;
		}
		mbFrameShadowReady = true;
	}

	void cRendererVitaForward::RenderShadowCastersToColor(cLightSpot *apLight)
	{
		cFrustum *pViewFrustum = mpCurrentFrustum;
		cFrustum *pLightFrustum = apLight->GetFrustum();

		SetDepthTest(true);
		SetDepthWrite(true);
		SetDepthTestFunc(eDepthTestFunc_LessOrEqual);
		SetBlendMode(eMaterialBlendMode_None);
		SetAlphaMode(eMaterialAlphaMode_Solid);
		SetChannelMode(eMaterialChannelMode_RGBA);
		SetTextureRange(NULL, 0);
		SetOcclusionPlanesActive(false);
		mpLowLevelGraphics->SetPolygonOffsetActive(true);
		mpLowLevelGraphics->SetPolygonOffset(
			mpCurrentSettings->mfShadowMapBias * apLight->GetShadowMapBiasMul(),
			mpCurrentSettings->mfShadowMapSlopeScaleBias *
				apLight->GetShadowMapSlopeScaleBiasMul());

		SetFrameBuffer(mpShadowFrameBuffer, false, false);
		if(mpLowLevelGraphics->GetCurrentFrameBuffer() != mpShadowFrameBuffer)
		{
			Warning("Vita forward: spotlight shadow target transition failed; "
				"disabling shadows for a visible scene fallback.\n");
			mbShadowResourcesReady = false;
			mbFrameShadowReady = false;
			mpLowLevelGraphics->SetPolygonOffsetActive(false);
			SetOcclusionPlanesActive(true);
			mpLowLevelGraphics->SetClearColor(mpCurrentSettings->mClearColor);
			return;
		}
		mpLowLevelGraphics->SetClearColor(cColor(1.0f, 1.0f, 1.0f, 1.0f));
		mpLowLevelGraphics->SetClearDepth(1.0f);
		ClearFrameBuffer(eClearFrameBufferFlag_Color |
			eClearFrameBufferFlag_Depth, false);

		mpCurrentFrustum = pLightFrustum;
		SetFrustumProjection(pLightFrustum);
		SetProgram(mpShadowProgram);
		for(size_t i = 0; i < mvShadowCasters.size(); ++i)
		{
			iRenderable *pObject = mvShadowCasters[i];
			cMaterial *pMaterial = pObject->GetMaterial();
			if(pMaterial == NULL || pMaterial->GetType()->IsTranslucent())
				continue;

			iTexture *pAlpha =
				pMaterial->GetTexture(eMaterialTexture_Alpha);
			SetTexture(0, pAlpha);
			mpShadowProgram->SetFloat(mShadowVars.mlHasAlpha,
				pAlpha ? 1.0f : 0.0f);
			mpShadowProgram->SetFloat(mShadowVars.mlCoverage,
				cMath::Clamp(pObject->GetCoverageAmount(), 0.0f, 1.0f));
			mpShadowProgram->SetMatrixf(mShadowVars.mlUvMatrix,
				pMaterial->HasUvAnimation() ? pMaterial->GetUvMatrix() :
				cMatrixf::Identity);

			SetMatrix(pObject->GetModelMatrix(pLightFrustum));
			SetVertexBuffer(pObject->GetVertexBuffer());
			DrawCurrent();
		}

		SetTextureRange(NULL, 0);
		mpLowLevelGraphics->SetPolygonOffsetActive(false);
		SetOcclusionPlanesActive(true);
		mpCurrentFrustum = pViewFrustum;
		if(mbScenePostFrameActive)
		{
			SetFrameBuffer(mpSceneFrameBuffer, false, false);
			if(mpLowLevelGraphics->GetCurrentFrameBuffer() != mpSceneFrameBuffer)
			{
				FailScenePostProcess("shadow scene-color restore", false);
				SetFrameBuffer(mpCurrentRenderTarget->mpFrameBuffer, true, false);
			}
		}
		else
			SetFrameBuffer(mpCurrentRenderTarget->mpFrameBuffer, true, true);
		mpLowLevelGraphics->SetClearColor(mpCurrentSettings->mClearColor);
		SetFrustumProjection(pViewFrustum);
	}

	int cRendererVitaForward::FindSelectedShadowLight(
		const cSelectedLight *apSelectedLights, int alSelectedCount) const
	{
		if(!mbFrameShadowReady || mpFrameShadowLight == NULL) return -1;
		for(int i = 0; i < alSelectedCount; ++i)
			if(apSelectedLights[i].mpLight == mpFrameShadowLight) return i;
		return -1;
	}

	iTexture *cRendererVitaForward::FindSelectedSpotGobo(
		const cSelectedLight *apSelectedLights, int alSelectedCount,
		int alShadowLightIndex, int& alGoboLightIndex) const
	{
		alGoboLightIndex = -1;
		if(!mPerformanceSettings.mbSpotGobos || apSelectedLights == NULL ||
			alSelectedCount <= 0 ||
			alSelectedCount > kMaxForwardLights)
			return NULL;

		bool eligible[kMaxForwardLights] = { false, false, false, false };
		iTexture *gobos[kMaxForwardLights] = { NULL, NULL, NULL, NULL };
		for(int i = 0; i < alSelectedCount; ++i)
		{
			iLight *pLight = apSelectedLights[i].mpLight;
			iTexture *pGobo = pLight != NULL ? pLight->GetGoboTexture() : NULL;
			gobos[i] = pGobo;
			cVitaForwardGoboEligibilityMetadata metadata;
			if(pLight != NULL)
			{
				metadata.mLightKind = pLight->GetLightType() == eLightType_Spot
					? eVitaForwardGoboLightKind_Spot
					: (pLight->GetLightType() == eLightType_Point
						? eVitaForwardGoboLightKind_Point
						: eVitaForwardGoboLightKind_Invalid);
				metadata.mbLightVisible = pLight->IsVisible();
				metadata.mbSelectedForObject =
					apSelectedLights[i].mpLight == pLight;
			}
			if(pGobo != NULL)
			{
				metadata.mTextureKind = pGobo->GetType() == eTextureType_2D
					? eVitaForwardGoboTextureKind_2D
					: (pGobo->GetType() == eTextureType_CubeMap
						? eVitaForwardGoboTextureKind_Cube
						: eVitaForwardGoboTextureKind_Invalid);
#if defined(HPL2_VITA)
				cTextureVitaGxm *pNativeGobo =
					dynamic_cast<cTextureVitaGxm *>(pGobo);
				metadata.mbTextureReady = pNativeGobo != NULL &&
					pNativeGobo->IsValidForPreview();
#elif defined(HPL2_FORWARD_RENDERER)
				metadata.mbTextureReady = true;
#endif
			}
			metadata.mbProjectionReady = mpCurrentFrustum != NULL &&
				mForwardShadowGoboVars.mlShadowViewProjection >= 0 &&
				mForwardShadowGoboVars.mlShadowActive >= 0 &&
				mForwardShadowGoboVars.mlShadowLightIndex >= 0;
			metadata.mbProgramReady = mpForwardShadowGoboProgram != NULL;
			eligible[i] = VitaForwardSpotGoboEligible(metadata,
				mpLowLevelGraphics->GetCaps(
					eGraphicCaps_MaxTextureImageUnits));
		}

		alGoboLightIndex = VitaForwardChooseSpotGoboIndex(eligible,
			alSelectedCount, alShadowLightIndex);
		return alGoboLightIndex >= 0 ? gobos[alGoboLightIndex] : NULL;
	}

	void cRendererVitaForward::UploadObjectSpotProjection(
		cLightSpot *apProjectionLight, int alLightIndex, bool abUseShadow)
	{
		if(mpActiveForwardProgram == NULL || mpActiveForwardVars == NULL ||
			mpActiveForwardVars->mlShadowActive < 0 ||
			apProjectionLight == NULL)
			return;

		const bool bShadowProjection = abUseShadow && mbFrameShadowReady &&
			apProjectionLight == mpFrameShadowLight;
		const cMatrixf mtxInverseView = cMath::MatrixInverse(
			mpCurrentFrustum->GetViewMatrix());
		// GetViewProjMatrix already includes LightSpot's texture-unit fix
		// (clip xyz * 0.5 + 0.5). The vertex shader starts from camera-view
		// coordinates, hence only the inverse camera view is appended here.
		const cMatrixf mtxShadowViewProjection = cMath::MatrixMul(
			bShadowProjection ? mtxCapturedShadowViewProjection :
				apProjectionLight->GetViewProjMatrix(), mtxInverseView);
		mpActiveForwardProgram->SetFloat(mpActiveForwardVars->mlShadowActive,
			bShadowProjection ? VitaForwardSpotShadowTransitionStrength(
				GetRenderFrameCount(), mlShadowTransitionStartFrame) : 0.0f);
		mpActiveForwardProgram->SetFloat(
			mpActiveForwardVars->mlShadowLightIndex, (float)alLightIndex);
		mpActiveForwardProgram->SetMatrixf(
			mpActiveForwardVars->mlShadowViewProjection,
			mtxShadowViewProjection);
		if(bShadowProjection)
			SetTexture(kVitaForwardShadowTextureUnit, mpShadowColorTexture);
	}
#endif

	//////////////////////////////////////////////////////////////////////////
	// OBJECT RENDERING
	//////////////////////////////////////////////////////////////////////////

	void cRendererVitaForward::ActivateForwardProgram(iGpuProgram *apProgram,
		cForwardProgramVars *apVars)
	{
		mpActiveForwardProgram = apProgram;
		mpActiveForwardVars = apVars;
		SetProgram(apProgram);
	}

#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
	bool cRendererVitaForward::MaterialUsesAuthoredCubeMap(
		cMaterial *apMaterial) const
	{
		if(!mPerformanceSettings.mbAuthoredCubeReflections ||
			!mbCubeReflectionReady || apMaterial == NULL ||
			apMaterial->GetType() == NULL ||
			apMaterial->GetTexture(eMaterialTexture_CubeMap) == NULL ||
			cString::ToLowerCase(apMaterial->GetType()->GetName()) !=
				"soliddiffuse")
			return false;

		const bool bHasCubeAlpha =
			apMaterial->GetTexture(eMaterialTexture_CubeMapAlpha) != NULL;
		const bool bHasIndependentAux =
			apMaterial->GetTexture(eMaterialTexture_Alpha) != NULL ||
			apMaterial->GetTexture(eMaterialTexture_Illumination) != NULL;
		if(bHasCubeAlpha && bHasIndependentAux)
		{
			static bool bLoggedSharedAuxConflict = false;
			if(!bLoggedSharedAuxConflict)
			{
				Warning("Vita forward: a custom cubemap material combines a "
					"cubemap-alpha mask with alpha-test or illumination; omitting "
					"its reflection so both authored auxiliary inputs remain "
					"unambiguous.\n");
				bLoggedSharedAuxConflict = true;
			}
			return false;
		}

		return true;
	}

	void cRendererVitaForward::UploadMaterialCubeMap(cMaterial *apMaterial)
	{
		if(mpActiveForwardProgram == NULL || mpActiveForwardVars == NULL ||
			mpActiveForwardVars->mlHasCubeMap < 0 || apMaterial == NULL)
			return;

		iTexture *pCubeMap =
			apMaterial->GetTexture(eMaterialTexture_CubeMap);
		iTexture *pCubeMapAlpha =
			apMaterial->GetTexture(eMaterialTexture_CubeMapAlpha);
		mpActiveForwardProgram->SetFloat(mpActiveForwardVars->mlHasCubeMap,
			pCubeMap ? 1.0f : 0.0f);
		mpActiveForwardProgram->SetFloat(
			mpActiveForwardVars->mlHasCubeMapAlpha,
			pCubeMapAlpha ? 1.0f : 0.0f);
		if(pCubeMap == NULL) return;

		float fFresnelBias = 0.2f;
		float fFresnelPower = 8.0f;
		if(apMaterial->GetType() != NULL &&
			cString::ToLowerCase(apMaterial->GetType()->GetName()) ==
				"soliddiffuse")
		{
			const cMaterialType_SolidDiffuse_Vars *pVars =
				static_cast<cMaterialType_SolidDiffuse_Vars*>(
					apMaterial->GetVars());
			if(pVars != NULL)
			{
				fFresnelBias = pVars->mfFrenselBias;
				fFresnelPower = pVars->mfFrenselPow;
			}
		}

		mpActiveForwardProgram->SetVec2f(
			mpActiveForwardVars->mlFresnelBiasPower,
			cMath::Clamp(fFresnelBias, 0.0f, 1.0f),
			cMath::Max(fFresnelPower, 0.0001f));
		const cMatrixf mtxInverseView =
			mpCurrentFrustum->GetViewMatrix().GetTranspose();
		mpActiveForwardProgram->SetMatrixf(
			mpActiveForwardVars->mlInverseViewRotation,
			mtxInverseView.GetRotation());
		SetTexture(kVitaForwardCubeMapTextureUnit, pCubeMap);
	}
#endif

	void cRendererVitaForward::SetupForwardFog()
	{
		if(mpActiveForwardProgram == NULL || mpActiveForwardVars == NULL) return;
		iGpuProgram *pProgram = mpActiveForwardProgram;
		cForwardProgramVars& vars = *mpActiveForwardVars;
		const bool bFog = mpCurrentWorld->GetFogActive();
		pProgram->SetFloat(vars.mlFogEnabled, bFog ? 1.0f : 0.0f);
		pProgram->SetVec2f(vars.mlFogStartLength,
			mpCurrentWorld->GetFogStart(),
			mpCurrentWorld->GetFogEnd() - mpCurrentWorld->GetFogStart());
		pProgram->SetColor4f(vars.mlFogColor,
			mpCurrentWorld->GetFogColor());
		pProgram->SetFloat(vars.mlFogFalloff,
			mpCurrentWorld->GetFogFalloffExp());
		pProgram->SetFloat(vars.mlInverseGamma, GetSceneInverseGamma());
	}

	void cRendererVitaForward::SetupTransFog(iGpuProgram *apProgram,
		const cTransProgramVars& aVars)
	{
		const bool bFog = mpCurrentWorld->GetFogActive();
		apProgram->SetFloat(aVars.mlFogEnabled, bFog ? 1.0f : 0.0f);
		apProgram->SetVec2f(aVars.mlFogStartLength,
			mpCurrentWorld->GetFogStart(),
			mpCurrentWorld->GetFogEnd() - mpCurrentWorld->GetFogStart());
		apProgram->SetColor4f(aVars.mlFogColor,
			mpCurrentWorld->GetFogColor());
		apProgram->SetFloat(aVars.mlFogFalloff,
			mpCurrentWorld->GetFogFalloffExp());
		apProgram->SetFloat(aVars.mlInverseGamma,
			GetSceneInverseGamma());
	}

	void cRendererVitaForward::SetupMaterialUv(cMaterial *apMaterial)
	{
		if(mpActiveForwardProgram == NULL || mpActiveForwardVars == NULL) return;
		if(apMaterial->HasUvAnimation())
			mpActiveForwardProgram->SetMatrixf(mpActiveForwardVars->mlUvMatrix,
				apMaterial->GetUvMatrix());
		else
			mpActiveForwardProgram->SetMatrixf(mpActiveForwardVars->mlUvMatrix,
				cMatrixf::Identity);
	}

#if defined(HPL2_PS3)
	// Every 300th frame, log what the solid draws are made of: map geometry vs
	// entities, and how many draws would be left if they were merged further.
	static bool gbPs3Census = false;
	static unsigned int glPs3CensusFrame = 0;
	struct cPs3CensusDraw
	{
		bool mbStatic;
		const void *mpMaterial;
		const void *mpBuffer;
		size_t mlLights;
		int mvCell[3];
		int mlIndices;
	};
	static std::vector<cPs3CensusDraw> gvPs3Census;

	static void Ps3CensusBegin()
	{
		gbPs3Census = (++glPs3CensusFrame % 300) == 0;
		gPS3DrawStats = cPS3DrawStats();
		gvPs3Census.clear();
		if(gbPs3Census) { PS3GpuCountLog(); PS3GpuCountBegin(); }
	}

	template<class T>
	static void Ps3CensusAdd(iRenderable *apObject, cMaterial *apMaterial,
		const T *apLights, int alLights)
	{
		cPs3CensusDraw draw;
		draw.mbStatic = apObject->IsStatic();
		draw.mpMaterial = apMaterial;
		draw.mpBuffer = apObject->GetVertexBuffer();
		draw.mlLights = 0;
		for(int i = 0; i < alLights; ++i)
			draw.mlLights += ((size_t)apLights[i].mpLight >> 4) * 2654435761u;
		const cVector3f vCenter = apObject->GetBoundingVolume()->GetWorldCenter();
		draw.mvCell[0] = (int)floorf(vCenter.x / 10.0f);
		draw.mvCell[1] = (int)floorf(vCenter.y / 10.0f);
		draw.mvCell[2] = (int)floorf(vCenter.z / 10.0f);
		draw.mlIndices = apObject->GetVertexBuffer() ?
			apObject->GetVertexBuffer()->GetIndexNum() : 0;
		gvPs3Census.push_back(draw);
	}

	static void Ps3CensusEnd()
	{
		if(gbPs3Census == false) return;
		gbPs3Census = false;
		int lStatic = 0, lSmall = 0, lStaticIdx = 0, lEntityIdx = 0;
		std::set<size_t> setLights;
		std::set<const void*> setMat, setEntMat, setEntBuffer;
		std::set<std::pair<const void*, size_t> > setMatLight, setEntMatLight;
		std::set<std::pair<const void*, std::pair<int, std::pair<int,int> > > > setMatCell, setEntMatCell;
		for(size_t i = 0; i < gvPs3Census.size(); ++i)
		{
			const cPs3CensusDraw& d = gvPs3Census[i];
			const std::pair<const void*, std::pair<int, std::pair<int,int> > > cell(d.mpMaterial,
				std::make_pair(d.mvCell[0], std::make_pair(d.mvCell[1], d.mvCell[2])));
			if(d.mlIndices < 600) ++lSmall;
			setLights.insert(d.mlLights);
			if(d.mbStatic)
			{
				++lStatic; lStaticIdx += d.mlIndices;
				setMat.insert(d.mpMaterial);
				setMatLight.insert(std::make_pair(d.mpMaterial, d.mlLights));
				setMatCell.insert(cell);
			}
			else
			{
				lEntityIdx += d.mlIndices;
				setEntMat.insert(d.mpMaterial);
				setEntBuffer.insert(d.mpBuffer);
				setEntMatLight.insert(std::make_pair(d.mpMaterial, d.mlLights));
				setEntMatCell.insert(cell);
			}
		}
		Log("[ps3 census] solids %d (under 200 tris %d): map %d (%d tris; materials %d, material+lights %d, material+10m cell %d), "
			"entities %d (%d tris; materials %d, meshes %d, material+lights %d, material+10m cell %d)\n",
			(int)gvPs3Census.size(), lSmall, lStatic, lStaticIdx / 3, (int)setMat.size(), (int)setMatLight.size(),
			(int)setMatCell.size(), (int)gvPs3Census.size() - lStatic, lEntityIdx / 3, (int)setEntMat.size(),
			(int)setEntBuffer.size(), (int)setEntMatLight.size(), (int)setEntMatCell.size());
		const cPS3DrawStats& st = gPS3DrawStats;
		Log("[ps3 census] sent for the solids: %u draws, %u program switches, %u shader copies (%u KiB), %u textures, %u matrix sets, %d light sets\n",
			st.mlDraws, st.mlPrograms, st.mlUcodeCopies, st.mlUcodeBytes / 1024, st.mlTextures, st.mlMatrices, (int)setLights.size());
	}
#endif

	void cRendererVitaForward::RenderSolidObjects()
	{
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		uint64_t lMaterialUs = 0;
		uint64_t lLightSelectionUs = 0;
		uint64_t lProgramChoiceUs = 0;
		uint64_t lSetupUs = 0;
		uint64_t lLightUploadUs = 0;
		uint64_t lDrawUs = 0;
		uint64_t lEmissionUs = 0;
		unsigned int lObjectIndex = 0;
		unsigned int lSampledObjectCount = 0;
		const unsigned int lExpectedObjectCount = static_cast<unsigned int>(
			cMath::Max(mpCurrentRenderList->GetSolidObjectNum(), 0));
		const cVitaForwardSolidTimingSamplePlan lSamplePlan =
			cVitaForwardSolidTimingSamplePolicy::BuildPlan(
				lExpectedObjectCount,
				static_cast<unsigned int>(GetRenderFrameCount()));
		unsigned int lNextSampleObjectIndex = lSamplePlan.mlLane;
#endif

		START_RENDER_PASS(VitaForwardSolid);

		SetDepthTest(true);
		SetDepthWrite(true);
		SetDepthTestFunc(eDepthTestFunc_LessOrEqual);
		SetBlendMode(eMaterialBlendMode_None);
		SetAlphaMode(eMaterialAlphaMode_Solid);
		SetChannelMode(eMaterialChannelMode_RGBA);

		if(mbForwardProgramReady)
		{
#if defined(HPL2_PS3)
			// The per-light-count variants need the per-frame fog and gamma
			// uniforms like every other forward program.
			for(int l = 0; l < 5; ++l)
				for(int m = 0; m < 2; ++m)
					if(mvPs3SolidProgram[l][m])
					{
						ActivateForwardProgram(mvPs3SolidProgram[l][m],
							&mvPs3SolidVars[l][m]);
						SetupForwardFog();
					}
#endif
			ActivateForwardProgram(mpForwardProgram, &mForwardVars);
			SetupForwardFog();
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			if(mbFastLightMathEnabledForDiagnostics &&
				mpForwardFastLightMathProgram)
			{
				ActivateForwardProgram(mpForwardFastLightMathProgram,
					&mForwardFastLightMathVars);
				SetupForwardFog();
				ActivateForwardProgram(mpForwardProgram, &mForwardVars);
			}
#endif
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
			if(mbShadowResourcesReady && mpForwardShadowProgram)
			{
				ActivateForwardProgram(mpForwardShadowProgram,
					&mForwardShadowVars);
				SetupForwardFog();
				ActivateForwardProgram(mpForwardProgram, &mForwardVars);
			}
			if(mpForwardShadowGoboProgram)
			{
				ActivateForwardProgram(mpForwardShadowGoboProgram,
					&mForwardShadowGoboVars);
				SetupForwardFog();
				ActivateForwardProgram(mpForwardProgram, &mForwardVars);
			}
#endif
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
			if(mPerformanceSettings.mbAuthoredCubeReflections &&
				mbCubeReflectionReady && mpForwardCubeProgram)
			{
				ActivateForwardProgram(mpForwardCubeProgram,
					&mForwardCubeVars);
				SetupForwardFog();
				ActivateForwardProgram(mpForwardProgram, &mForwardVars);
			}
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
			if(mPerformanceSettings.mbAuthoredCubeReflections &&
				mbShadowResourcesReady && mbCubeReflectionReady &&
				mpForwardShadowCubeProgram)
			{
				ActivateForwardProgram(mpForwardShadowCubeProgram,
					&mForwardShadowCubeVars);
				SetupForwardFog();
				ActivateForwardProgram(mpForwardProgram, &mForwardVars);
			}
#endif
#endif
		}

#if defined(HPL2_PS3)
		Ps3CensusBegin();

		// Pick the lights of every object first, then draw objects with the
		// same shader and lights together. Light values are baked into a copy
		// of the shader code, so a run of such draws needs only one copy.
		// Near objects go first, in steps of distance, so that they hide what
		// is behind them before the GPU has shaded it.
		struct cPs3SolidEntry
		{
			iRenderable *mpObject;
			cMaterial *mpMaterial;
			iTexture *mpDiffuse;
			cSelectedLight mvLights[kMaxForwardLights];
			int mlLightCount;
			cColor mAmbient;
			int mlVariant;
			int mlFlags;	// material switches that are shader constants
			size_t mlLightHash;
			int mlDepth;

			bool SameLights(const cPs3SolidEntry& aB) const
			{
				if(mlLightCount != aB.mlLightCount || mAmbient.r != aB.mAmbient.r ||
					mAmbient.g != aB.mAmbient.g || mAmbient.b != aB.mAmbient.b)
					return false;
				for(int i = 0; i < mlLightCount; ++i)
					if(mvLights[i].mpLight != aB.mvLights[i].mpLight ||
						mvLights[i].mlStableOrder != aB.mvLights[i].mlStableOrder)
						return false;
				return true;
			}
		};
		static std::vector<cPs3SolidEntry> vPs3Entries;
		static std::vector<unsigned int> vPs3Order;
		vPs3Entries.clear();
		vPs3Order.clear();
		const bool bPs3Grouped = mbForwardProgramReady && PS3FastDraw();
		// 0: by lights only, 1: distance steps, 2: strictly by distance.
		static const int lPs3Sort = PS3ConfigNumber("solidsort.cfg", 1);
		const cVector3f vPs3Eye = mpCurrentFrustum->GetOrigin();
		if(bPs3Grouped)
		{
			cRenderableVecIterator it =
				mpCurrentRenderList->GetArrayIterator(eRenderListType_Diffuse);
			while(it.HasNext())
			{
				iRenderable *pObject = it.Next();
				cMaterial *pMaterial = pObject->GetMaterial();
				if(pMaterial == NULL) continue;
				vPs3Order.push_back((unsigned int)vPs3Entries.size());
				vPs3Entries.push_back(cPs3SolidEntry());
				cPs3SolidEntry& entry = vPs3Entries.back();
				entry.mpObject = pObject;
				entry.mpMaterial = pMaterial;
				entry.mpDiffuse = pMaterial->GetTexture(eMaterialTexture_Diffuse);
				entry.mlLightCount = 0;
				{ PS3_RPROF("      solids: light select");
				SelectLightsForObject(pObject, entry.mvLights,
					entry.mlLightCount, entry.mAmbient); }
				const bool bMaps =
					(mPerformanceSettings.mbNormalMaps && pMaterial->GetTexture(eMaterialTexture_NMap)) ||
					(mPerformanceSettings.mbSpecularMaps && pMaterial->GetTexture(eMaterialTexture_Specular));
				entry.mlVariant = entry.mlLightCount * 4 + (bMaps ? 2 : 0) +
					(pMaterial->GetTexture(eMaterialTexture_CubeMap) ? 1 : 0);
				entry.mlFlags =
					(pMaterial->GetTexture(eMaterialTexture_NMap) ? 1 : 0) |
					(pMaterial->GetTexture(eMaterialTexture_Specular) ? 2 : 0) |
					(pMaterial->GetTexture(eMaterialTexture_Alpha) ? 4 : 0) |
					(pMaterial->GetTexture(eMaterialTexture_Illumination) ? 8 : 0) |
					(pMaterial->HasUvAnimation() ? 16 : 0);
				entry.mlDepth = 0;
				if(lPs3Sort > 0)
				{
					const cVector3f& vMin = pObject->GetBoundingVolume()->GetMin();
					const cVector3f& vMax = pObject->GetBoundingVolume()->GetMax();
					float fDistSqr = 0, fCenterSqr = 0;
					for(int i = 0; i < 3; ++i)
					{
						const float fPos = vPs3Eye.v[i];
						const float fDelta = fPos < vMin.v[i] ? vMin.v[i] - fPos :
							(fPos > vMax.v[i] ? fPos - vMax.v[i] : 0.0f);
						const float fCenter = (vMin.v[i] + vMax.v[i]) * 0.5f - fPos;
						fDistSqr += fDelta * fDelta;
						fCenterSqr += fCenter * fCenter;
					}
					// Large meshes around the camera all have distance 0, so the
					// centre counts too.
					const float fDist = sqrtf(fDistSqr) * 0.5f + sqrtf(fCenterSqr) * 0.5f;
					entry.mlDepth = lPs3Sort == 1 ? (int)(log2f(1.0f + fDist) * 2.0f) :
						(int)(fDist * 1000.0f);
				}
				entry.mlLightHash = 0;
				for(int i = 0; i < entry.mlLightCount; ++i)
					entry.mlLightHash = entry.mlLightHash * 1000003u +
						((size_t)entry.mvLights[i].mpLight >> 4);
			}
			PS3_RPROF("      solids: group");
			std::sort(vPs3Order.begin(), vPs3Order.end(),
				[](unsigned int alA, unsigned int alB)
			{
				const cPs3SolidEntry& a = vPs3Entries[alA];
				const cPs3SolidEntry& b = vPs3Entries[alB];
				if(a.mlDepth != b.mlDepth) return a.mlDepth < b.mlDepth;
				if(a.mlVariant != b.mlVariant) return a.mlVariant < b.mlVariant;
				if(a.mlLightHash != b.mlLightHash) return a.mlLightHash < b.mlLightHash;
				if(a.mAmbient.r != b.mAmbient.r) return a.mAmbient.r < b.mAmbient.r;
				if(a.mAmbient.g != b.mAmbient.g) return a.mAmbient.g < b.mAmbient.g;
				if(a.mAmbient.b != b.mAmbient.b) return a.mAmbient.b < b.mAmbient.b;
				if(a.mlFlags != b.mlFlags) return a.mlFlags < b.mlFlags;
				if(a.mpDiffuse != b.mpDiffuse) return a.mpDiffuse < b.mpDiffuse;
				if(a.mpMaterial != b.mpMaterial) return a.mpMaterial < b.mpMaterial;
				return alA < alB;
			});
		}
		size_t lPs3Next = 0;
		// The last draw's setup, still in place for the next one.
		const cPs3SolidEntry *pPs3Last = NULL;
		/* The short programs write linear colour only, which is what the scene
		 * buffer wants. noshaderfast.cfg: 1 goes back to the general ones, 2
		 * changes over every two frames to compare the pictures. */
		const bool bPs3FastSolids = Ps3FastEffectsEnabled() &&
			fabsf(GetSceneInverseGamma() - 1.0f) < 0.0001f;
		static int lPs3FastFrame = 0;
		++lPs3FastFrame;
		iGpuProgram *pPs3LastProgram = NULL;
		float fPs3LastIllumination = 0, fPs3LastCoverage = 0;
#endif
		cRenderableVecIterator objectIt =
			mpCurrentRenderList->GetArrayIterator(eRenderListType_Diffuse);
#if defined(HPL2_PS3)
		while(bPs3Grouped ? lPs3Next < vPs3Order.size() : objectIt.HasNext())
#else
		while(objectIt.HasNext())
#endif
		{
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			const bool bSampleObject = lSamplePlan.mlStride > 0 &&
				lNextSampleObjectIndex < lExpectedObjectCount &&
				lObjectIndex == lNextSampleObjectIndex;
			++lObjectIndex;
			if(bSampleObject)
			{
				++lSampledObjectCount;
				lNextSampleObjectIndex =
					cVitaForwardSolidTimingSamplePolicy::NextSampleIndex(
						lNextSampleObjectIndex, lExpectedObjectCount,
						lSamplePlan);
			}
			SceUInt64 phaseStart = bSampleObject
				? sceKernelGetSystemTimeWide() : 0;
#endif
#if defined(HPL2_PS3)
			const cPs3SolidEntry *pPs3Entry =
				bPs3Grouped ? &vPs3Entries[vPs3Order[lPs3Next++]] : NULL;
			iRenderable *pObject = pPs3Entry ? pPs3Entry->mpObject : objectIt.Next();
#else
			iRenderable *pObject = objectIt.Next();
#endif
			cMaterial *pMaterial = pObject->GetMaterial();
			if(pMaterial == NULL)
			{
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
				if(bSampleObject)
					lMaterialUs += VitaForwardElapsedUs(phaseStart);
#endif
				continue;
			}

			if(!mbForwardProgramReady)
			{
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
				if(bSampleObject)
				{
					lMaterialUs += VitaForwardLapUs(phaseStart);
				}
#endif
				DrawFallbackObject(pObject, pMaterial, true);
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
				if(bSampleObject)
					lDrawUs += VitaForwardElapsedUs(phaseStart);
#endif
				continue;
			}

			iTexture *pDiffuse = pMaterial->GetTexture(eMaterialTexture_Diffuse);
			iTexture *pNormal = mPerformanceSettings.mbNormalMaps
				? pMaterial->GetTexture(eMaterialTexture_NMap) : NULL;
			iTexture *pSpecular = mPerformanceSettings.mbSpecularMaps
				? pMaterial->GetTexture(eMaterialTexture_Specular) : NULL;
			iTexture *pAlpha = pMaterial->GetTexture(eMaterialTexture_Alpha);
			iTexture *pIllumination =
				pMaterial->GetTexture(eMaterialTexture_Illumination);
			const bool bUseIllumination = pIllumination != NULL &&
				pObject->GetIlluminationAmount() > 0.0f;
			iTexture *pAux = pAlpha ? pAlpha :
				(bUseIllumination ? pIllumination : NULL);
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			if(bSampleObject)
			{
				lMaterialUs += VitaForwardLapUs(phaseStart);
			}
#endif

			cSelectedLight selectedLights[kMaxForwardLights];
			int lSelectedLightCount = 0;
			cColor boxAmbient;
#if defined(HPL2_PS3)
			if(pPs3Entry)
			{
				for(int i = 0; i < pPs3Entry->mlLightCount; ++i)
					selectedLights[i] = pPs3Entry->mvLights[i];
				lSelectedLightCount = pPs3Entry->mlLightCount;
				boxAmbient = pPs3Entry->mAmbient;
			}
			else
#endif
			{ PS3_RPROF("      solids: light select");
			SelectLightsForObject(pObject, selectedLights,
				lSelectedLightCount, boxAmbient); }
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			if(bSampleObject)
			{
				lLightSelectionUs += VitaForwardLapUs(phaseStart);
			}
#endif

			iGpuProgram *pSolidProgram = mpForwardProgram;
			cForwardProgramVars *pSolidVars = &mForwardVars;
			bool bSharedDiffuseAlpha = false;
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
			int lShadowLightIndex = -1;
			int lGoboLightIndex = -1;
			bool bUseShadow = false;
			bool bUseGobo = false;
			iTexture *pProjectedGobo = NULL;
#endif
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
			bool bUseCubeMap = false;
#endif
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
			lShadowLightIndex = FindSelectedShadowLight(
				selectedLights, lSelectedLightCount);
			bUseShadow = lShadowLightIndex >= 0 &&
				mpForwardShadowProgram != NULL;
			if(bUseShadow)
			{
				pSolidProgram = mpForwardShadowProgram;
				pSolidVars = &mForwardShadowVars;
			}
#endif
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
			const bool bWantsCubeMap =
				MaterialUsesAuthoredCubeMap(pMaterial);
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
			if(bWantsCubeMap && bUseShadow && mpForwardShadowCubeProgram)
			{
				pSolidProgram = mpForwardShadowCubeProgram;
				pSolidVars = &mForwardShadowCubeVars;
				bUseCubeMap = true;
			}
			else if(bWantsCubeMap && !bUseShadow && mpForwardCubeProgram)
#else
			if(bWantsCubeMap && mpForwardCubeProgram)
#endif
			{
				pSolidProgram = mpForwardCubeProgram;
				pSolidVars = &mForwardCubeVars;
				bUseCubeMap = true;
			}
#endif
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
			/* Cubemap materials deliberately keep the existing combined
			 * shadow/reflection permutation. A shadow+cube+gobo permutation is
			 * outside this bounded first gobo slice. */
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
			if(!bWantsCubeMap)
#endif
			{
				pProjectedGobo = FindSelectedSpotGobo(selectedLights,
					lSelectedLightCount,
					bUseShadow ? lShadowLightIndex : -1, lGoboLightIndex);
				bUseGobo = pProjectedGobo != NULL;
				if(bUseGobo)
				{
					pSolidProgram = mpForwardShadowGoboProgram;
					pSolidVars = &mForwardShadowGoboVars;
				}
			}
#endif
			/* Diagnostics can replace only an ordinary directly-lit base-solid
			 * draw. Shadow, gobo, cubemap, decal and emission paths keep their
			 * existing programs so the A/B isolates the one-light fragment math. */
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			if(mbFastLightMathEnabledForDiagnostics &&
				lSelectedLightCount > 0 && pSolidProgram == mpForwardProgram &&
				mpForwardFastLightMathProgram != NULL)
			{
				pSolidProgram = mpForwardFastLightMathProgram;
				pSolidVars = &mForwardFastLightMathVars;
				if(mlLastFastLightMathObjectCount != 0xFFFFFFFFu)
					++mlLastFastLightMathObjectCount;
			}
#endif
			/* A separate native permutation guarantees that the compiler sees only
			 * one texture fetch. Pointer equality is deliberately strict: matching
			 * names or files would not prove identical runtime sampler storage. Keep
			 * shadow, gobo and cubemap variants on their existing exact paths. */
			if(VitaGxmForwardSharedDiffuseAlphaEnabled() &&
				pSolidProgram == mpForwardProgram && pDiffuse != NULL &&
				pAlpha == pDiffuse && mpForwardSharedDiffuseAlphaProgram != NULL)
			{
				pSolidProgram = mpForwardSharedDiffuseAlphaProgram;
				pSolidVars = &mForwardSharedDiffuseAlphaVars;
				bSharedDiffuseAlpha = true;
			}
#if defined(HPL2_PS3)
			cPs3FastSolid *pPs3Fast = NULL;
			int lPs3Gobo = -1, lPs3Shadow = -1;
			// Holes and glow in one draw; 1 in noglowdraw.cfg brings back the
			// second, depth-equal draw.
			static const bool bPs3OneGlow = PS3ConfigNumber("noglowdraw.cfg", 0) == 0;
			bool bPs3GlowDrawn = false;
			if(pSolidProgram == mpForwardProgram && bPs3FastSolids &&
				pDiffuse != NULL && pObject->GetCoverageAmount() >= 0.999f)
			{
				int lSpot;
				lPs3Gobo = FindPs3Gobo(selectedLights, lSelectedLightCount, lSpot, lPs3Shadow);
				pPs3Fast = GetPs3FastSolid(lSelectedLightCount,
					pSpecular ? 2 : (pNormal ? 1 : 0), lSpot,
					pAlpha ? (bUseIllumination && bPs3OneGlow ? 4 : 1) :
						(bUseIllumination ? 2 : 0));
				if(pPs3Fast)
				{
					bPs3GlowDrawn = pAlpha && bUseIllumination && bPs3OneGlow;
					pSolidProgram = pPs3Fast->mpProgram;
					pSolidVars = &pPs3Fast->mVars;
				}
			}
			if(pSolidProgram == mpForwardProgram)
			{
				const int lVariantLights = cMath::Clamp(lSelectedLightCount, 0,
					kPs3SolidVariantLights - 1);
				const int lVariantMaps =
					(pNormal != NULL || pSpecular != NULL) ? 1 : 0;
				if(mvPs3SolidProgram[lVariantLights][lVariantMaps] != NULL)
				{
					pSolidProgram = mvPs3SolidProgram[lVariantLights][lVariantMaps];
					pSolidVars = &mvPs3SolidVars[lVariantLights][lVariantMaps];
				}
			}
#endif
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			if(bSampleObject)
			{
				lProgramChoiceUs += VitaForwardLapUs(phaseStart);
			}
#endif
			PS3_RPROF("      solids: program+textures+rest");
#if defined(HPL2_PS3)
			const float fPs3Illumination = pObject->GetIlluminationAmount();
			const float fPs3Coverage = pObject->GetCoverageAmount();
			const bool bPs3SameLights = pPs3Entry != NULL && pPs3Last != NULL &&
				pPs3LastProgram == pSolidProgram && pPs3Entry->SameLights(*pPs3Last);
			const bool bPs3SameSetup = bPs3SameLights &&
				pPs3Entry->mpMaterial == pPs3Last->mpMaterial &&
				fPs3Illumination == fPs3LastIllumination && fPs3Coverage == fPs3LastCoverage;
			pPs3Last = pPs3Entry;
			pPs3LastProgram = pSolidProgram;
			fPs3LastIllumination = fPs3Illumination;
			fPs3LastCoverage = fPs3Coverage;
			if(!bPs3SameSetup)
			{
#endif
			ActivateForwardProgram(pSolidProgram, pSolidVars);
#if defined(HPL2_PS3)
			if(pPs3Fast && pPs3Fast->mlFrame != lPs3FastFrame)
			{
				SetupPs3FastFog(*pPs3Fast);
				pPs3Fast->mlFrame = lPs3FastFrame;
			}
#endif

			SetTexture(0, pDiffuse);
#if defined(HPL2_PS3)
			/* PS3 shaders fetch every map unconditionally (fetches are hoisted
			 * out of branches), so never leave a sampled unit unbound. */
			SetTexture(1, pNormal ? pNormal : pDiffuse);
			SetTexture(2, pSpecular ? pSpecular : pDiffuse);
#else
			SetTexture(1, pNormal);
			SetTexture(2, pSpecular);
#endif
			iTexture *pSharedAux = pAux;
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
			if(pSharedAux == NULL && bUseCubeMap)
				pSharedAux = pMaterial->GetTexture(
					eMaterialTexture_CubeMapAlpha);
#endif
			/* The cube-alpha mask shares unit three with the mutually-exclusive
			 * alpha/illumination maps. A diffuse alias gives the GXM sampler a valid
			 * backing texture when both branches are inactive. */
			if(pSharedAux == NULL) pSharedAux = pDiffuse;
			SetTexture(3, pSharedAux);
			SetTextureRange(NULL, bSharedDiffuseAlpha ? 1 : 4);
#if defined(HPL2_PS3)
			if(bPs3GlowDrawn)
			{
				SetTexture(3, pMaterial->GetTexture(eMaterialTexture_Illumination));
				SetTexture(6, pAlpha);
			}
			if(pPs3Fast && (pPs3Fast->mlSpot == 2 || pPs3Fast->mlSpot == 4))
				SetTexture(4, selectedLights[lPs3Gobo].mpLight->GetGoboTexture());
			if(pPs3Fast && lPs3Shadow >= 0) SetTexture(5, mvPs3Shadows[lPs3Shadow].mpTexture);
#endif
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
			if(bUseShadow) SetTexture(kVitaForwardShadowTextureUnit,
				mpShadowColorTexture);
			if(bUseGobo)
				SetTexture(kVitaForwardGoboTextureUnit, pProjectedGobo);
#endif
#if defined(HPL2_VITA_FORWARD_CUBEMAP_REFLECTIONS)
			if(bUseCubeMap) UploadMaterialCubeMap(pMaterial);
#endif

			iGpuProgram *pProgram = mpActiveForwardProgram;
			cForwardProgramVars& vars = *mpActiveForwardVars;
			pProgram->SetFloat(vars.mlHasDiffuse,
				pDiffuse ? 1.0f : 0.0f);
			pProgram->SetFloat(vars.mlHasNormal,
				pNormal ? 1.0f : 0.0f);
			pProgram->SetFloat(vars.mlHasSpecular,
				pSpecular ? 1.0f : 0.0f);
			if(!bSharedDiffuseAlpha)
			{
				pProgram->SetFloat(vars.mlAuxMode,
					pAlpha ? 1.0f : (bUseIllumination ? 2.0f : 0.0f));
				pProgram->SetFloat(vars.mlIlluminationAmount,
					pObject->GetIlluminationAmount());
			}
			pProgram->SetFloat(vars.mlCoverage,
				cMath::Clamp(pObject->GetCoverageAmount(), 0.0f, 1.0f));
			if(!bSharedDiffuseAlpha)
				pProgram->SetFloat(vars.mlEmissionOnly, 0.0f);
			SetupMaterialUv(pMaterial);
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			if(bSampleObject)
			{
				lSetupUs += VitaForwardLapUs(phaseStart);
			}
#endif

#if defined(HPL2_PS3)
			if(!bPs3SameLights)
#endif
			{ PS3_RPROF("      solids: light upload");
#if defined(HPL2_PS3)
			if(pPs3Fast) UploadPs3FastLights(*pPs3Fast, selectedLights,
				lSelectedLightCount, boxAmbient, lPs3Gobo);
			else
#endif
			UploadObjectLights(selectedLights, lSelectedLightCount, boxAmbient); }
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
#if defined(HPL2_PS3)
			if(bPs3SameLights) {}
			else
#endif
			if(bUseGobo)
			{
				cLightSpot *pProjectionLight = static_cast<cLightSpot *>(
					selectedLights[lGoboLightIndex].mpLight);
				UploadObjectSpotProjection(pProjectionLight, lGoboLightIndex,
					bUseShadow);
			}
			else if(bUseShadow)
				UploadObjectSpotProjection(mpFrameShadowLight,
					lShadowLightIndex, true);
#endif
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			if(bSampleObject)
			{
				lLightUploadUs += VitaForwardLapUs(phaseStart);
			}
#endif

#if defined(HPL2_PS3)
			}
			if(gbPs3Census) Ps3CensusAdd(pObject, pMaterial, selectedLights, lSelectedLightCount);
#endif
			{ PS3_RPROF("      solids: matrix+vb+draw");
			SetMatrix(pObject->GetModelMatrixPtr());
			SetVertexBuffer(pObject->GetVertexBuffer());
			DrawCurrent(); }
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			if(bSampleObject)
				lDrawUs += VitaForwardElapsedUs(phaseStart);
#endif

			// The base material layout reserves units zero through three. An object
			// which needs both an independent alpha map and illumination uses one
			// extra depth-equal pass; all other solid objects remain one draw.
			if(pAlpha && bUseIllumination
#if defined(HPL2_PS3)
				&& bPs3GlowDrawn == false
#endif
				)
			{
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
				if(bSampleObject)
					phaseStart = sceKernelGetSystemTimeWide();
#endif
				RenderEmissionPass(pObject, pMaterial);
#if defined(HPL2_PS3)
				pPs3Last = NULL;
#endif
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
				if(bSampleObject)
					lEmissionUs += VitaForwardElapsedUs(phaseStart);
#endif
			}
		}

#if defined(HPL2_PS3)
		Ps3CensusEnd();
#endif
		END_RENDER_PASS();

#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		mlLastSolidMaterialUs =
			cVitaForwardSolidTimingSamplePolicy::ScaleToObjectCount(
				lMaterialUs, lObjectIndex, lSampledObjectCount);
		mlLastSolidLightSelectionUs =
			cVitaForwardSolidTimingSamplePolicy::ScaleToObjectCount(
				lLightSelectionUs, lObjectIndex, lSampledObjectCount);
		mlLastSolidProgramChoiceUs =
			cVitaForwardSolidTimingSamplePolicy::ScaleToObjectCount(
				lProgramChoiceUs, lObjectIndex, lSampledObjectCount);
		mlLastSolidSetupUs =
			cVitaForwardSolidTimingSamplePolicy::ScaleToObjectCount(
				lSetupUs, lObjectIndex, lSampledObjectCount);
		mlLastSolidLightUploadUs =
			cVitaForwardSolidTimingSamplePolicy::ScaleToObjectCount(
				lLightUploadUs, lObjectIndex, lSampledObjectCount);
		mlLastSolidDrawUs =
			cVitaForwardSolidTimingSamplePolicy::ScaleToObjectCount(
				lDrawUs, lObjectIndex, lSampledObjectCount);
		mlLastSolidEmissionUs =
			cVitaForwardSolidTimingSamplePolicy::ScaleToObjectCount(
				lEmissionUs, lObjectIndex, lSampledObjectCount);
#endif
	}

	void cRendererVitaForward::RenderEmissionPass(iRenderable *apObject,
		cMaterial *apMaterial)
	{
		iTexture *pIllumination =
			apMaterial->GetTexture(eMaterialTexture_Illumination);
		if(pIllumination == NULL) return;

		SetDepthTest(true);
		SetDepthWrite(false);
		SetDepthTestFunc(eDepthTestFunc_Equal);
		SetBlendMode(eMaterialBlendMode_Add);
		ActivateForwardProgram(mpForwardProgram, &mForwardVars);
		SetTextureRange(NULL, 0);
		SetTexture(3, pIllumination);

		mpActiveForwardProgram->SetFloat(mpActiveForwardVars->mlHasDiffuse,
			0.0f);
		mpActiveForwardProgram->SetFloat(mpActiveForwardVars->mlHasNormal,
			0.0f);
		mpActiveForwardProgram->SetFloat(mpActiveForwardVars->mlHasSpecular,
			0.0f);
		mpActiveForwardProgram->SetFloat(mpActiveForwardVars->mlAuxMode, 2.0f);
		mpActiveForwardProgram->SetFloat(
			mpActiveForwardVars->mlIlluminationAmount,
			apObject->GetIlluminationAmount());
		mpActiveForwardProgram->SetFloat(mpActiveForwardVars->mlCoverage,
			1.0f);
		mpActiveForwardProgram->SetFloat(mpActiveForwardVars->mlEmissionOnly,
			1.0f);
		SetupMaterialUv(apMaterial);
		cSelectedLight noLights[kMaxForwardLights];
		UploadObjectLights(noLights, 0, cColor(0.0f, 0.0f, 0.0f, 1.0f));

		SetMatrix(apObject->GetModelMatrixPtr());
		SetVertexBuffer(apObject->GetVertexBuffer());
		DrawCurrent();

		SetDepthWrite(true);
		SetDepthTestFunc(eDepthTestFunc_LessOrEqual);
		SetBlendMode(eMaterialBlendMode_None);
		mpActiveForwardProgram->SetFloat(mpActiveForwardVars->mlEmissionOnly,
			0.0f);
	}

	void cRendererVitaForward::RenderLitDecal(iRenderable *apObject,
		cMaterial *apMaterial, float afPresentationOpacity)
	{
		cSelectedLight selectedLights[kMaxForwardLights];
		int lSelectedLightCount = 0;
		cColor boxAmbient;
		SelectLightsForObject(apObject, selectedLights,
			lSelectedLightCount, boxAmbient);

		iGpuProgram *pProgram = mpLitDecalProgram;
		cForwardProgramVars *pVars = &mLitDecalVars;
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		const int lShadowLightIndex = FindSelectedShadowLight(
			selectedLights, lSelectedLightCount);
		const bool bUseShadow = lShadowLightIndex >= 0 &&
			mpLitDecalShadowProgram != NULL;
		int lGoboLightIndex = -1;
		iTexture *pProjectedGobo = FindSelectedSpotGobo(selectedLights,
			lSelectedLightCount, bUseShadow ? lShadowLightIndex : -1,
			lGoboLightIndex);
		const bool bUseGobo = pProjectedGobo != NULL &&
			mpLitDecalShadowGoboProgram != NULL;
		if(bUseGobo)
		{
			pProgram = mpLitDecalShadowGoboProgram;
			pVars = &mLitDecalShadowGoboVars;
		}
		else if(bUseShadow)
		{
			pProgram = mpLitDecalShadowProgram;
			pVars = &mLitDecalShadowVars;
		}
#endif

#if defined(HPL2_PS3)
		if(pProgram == mpLitDecalProgram && Ps3FastEffectsEnabled() &&
			fabsf(GetSceneInverseGamma() - 1.0f) < 0.0001f &&
			apMaterial->GetTexture(eMaterialTexture_Diffuse) != NULL &&
			apObject->GetCoverageAmount() * afPresentationOpacity >= 0.999f)
		{
			int lSpot, lShadow;
			const int lGobo = FindPs3Gobo(selectedLights, lSelectedLightCount, lSpot, lShadow);
			cPs3FastSolid *pFast = GetPs3FastSolid(lSelectedLightCount, 0, lSpot, 3);
			if(pFast)
			{
				ActivateForwardProgram(pFast->mpProgram, &pFast->mVars);
				SetupPs3FastFog(*pFast);
				const eVitaForwardDecalBlendBehavior blend =
					VitaForwardDecalBlendBehaviorFromMaterialBlendMode(
						apMaterial->GetBlendMode());
				// Added light fades to nothing in fog, as below.
				if(blend == eVitaForwardDecalBlendBehavior_Add ||
					blend == eVitaForwardDecalBlendBehavior_PremultipliedAlpha)
					pFast->mpProgram->SetColor4f(pFast->mVars.mlFogColor,
						cColor(0.0f, 0.0f, 0.0f, mpCurrentWorld->GetFogActive()
							? mpCurrentWorld->GetFogColor().a : 0.0f));
				SetTexture(0, apMaterial->GetTexture(eMaterialTexture_Diffuse));
				SetTextureRange(NULL, 1);
				if(lSpot == 2 || lSpot == 4) SetTexture(4, selectedLights[lGobo].mpLight->GetGoboTexture());
				if(lShadow >= 0) SetTexture(5, mvPs3Shadows[lShadow].mpTexture);
				SetupMaterialUv(apMaterial);
				UploadPs3FastLights(*pFast, selectedLights, lSelectedLightCount,
					boxAmbient, lGobo);
				SetMatrix(apObject->GetModelMatrixPtr());
				SetVertexBuffer(apObject->GetVertexBuffer());
				DrawCurrent();
				return;
			}
		}
#endif
		ActivateForwardProgram(pProgram, pVars);
		// Desktop/Android fog the combined albedo and lighting after decals.
		// Fogging both the forward-lit destination and source before alpha
		// composition is algebraically equivalent and prevents distant blood from
		// floating above the room fog.
		SetupForwardFog();
		const eVitaForwardDecalBlendBehavior blendBehavior =
			VitaForwardDecalBlendBehaviorFromMaterialBlendMode(
				apMaterial->GetBlendMode());
		if(blendBehavior == eVitaForwardDecalBlendBehavior_Add ||
			blendBehavior ==
				eVitaForwardDecalBlendBehavior_PremultipliedAlpha)
		{
			// An additive source must fade toward zero, not add a second copy of
			// the fog colour already present in the destination. The same
			// conservative rule avoids a bright fog halo for the uncommon
			// premultiplied decal case.
			pProgram->SetColor4f(pVars->mlFogColor,
				cColor(0.0f, 0.0f, 0.0f,
					mpCurrentWorld->GetFogColor().a));
		}

		iTexture *pDiffuse =
			apMaterial->GetTexture(eMaterialTexture_Diffuse);
		SetTexture(0, pDiffuse);
#if defined(HPL2_PS3)
		SetTexture(1, pDiffuse);
		SetTexture(2, pDiffuse);
		SetTexture(3, pDiffuse);
#else
		SetTexture(1, NULL);
		SetTexture(2, NULL);
		SetTexture(3, NULL);
#endif
		SetTextureRange(NULL, 4);
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		if(bUseShadow)
			SetTexture(kVitaForwardShadowTextureUnit, mpShadowColorTexture);
		if(bUseGobo)
			SetTexture(kVitaForwardGoboTextureUnit, pProjectedGobo);
#endif

		pProgram->SetFloat(pVars->mlHasDiffuse, pDiffuse ? 1.0f : 0.0f);
		pProgram->SetFloat(pVars->mlHasNormal, 0.0f);
		pProgram->SetFloat(pVars->mlHasSpecular, 0.0f);
		pProgram->SetFloat(pVars->mlAuxMode, 0.0f);
		pProgram->SetFloat(pVars->mlIlluminationAmount, 0.0f);
		pProgram->SetFloat(pVars->mlCoverage, cMath::Clamp(
			apObject->GetCoverageAmount() * afPresentationOpacity, 0.0f, 1.0f));
		pProgram->SetFloat(pVars->mlEmissionOnly, 0.0f);
		SetupMaterialUv(apMaterial);
		UploadObjectLights(selectedLights, lSelectedLightCount, boxAmbient);
#if defined(HPL2_VITA_FORWARD_SPOT_SHADOWS)
		if(bUseGobo)
		{
			cLightSpot *pProjectionLight = static_cast<cLightSpot *>(
				selectedLights[lGoboLightIndex].mpLight);
			UploadObjectSpotProjection(pProjectionLight, lGoboLightIndex,
				bUseShadow);
		}
		else if(bUseShadow)
			UploadObjectSpotProjection(mpFrameShadowLight,
				lShadowLightIndex, true);
#endif

		SetMatrix(apObject->GetModelMatrixPtr());
		SetVertexBuffer(apObject->GetVertexBuffer());
		DrawCurrent();
	}

	void cRendererVitaForward::RenderDecals()
	{
		if(!mpCurrentRenderList->ArrayHasObjects(eRenderListType_Decal)) return;
		START_RENDER_PASS(VitaForwardDecals);

		SetDepthTest(true);
		SetDepthWrite(false);
		SetDepthTestFunc(eDepthTestFunc_LessOrEqual);
		SetAlphaMode(eMaterialAlphaMode_Solid);
		SetChannelMode(eMaterialChannelMode_RGBA);
		if(mbTransProgramReady)
		{
			SetProgram(mpTransProgram);
			SetupTransFog(mpTransProgram, mTransVars);
		}

		cRenderableVecIterator objectIt =
			mpCurrentRenderList->GetArrayIterator(eRenderListType_Decal);
		while(objectIt.HasNext())
		{
			iRenderable *pObject = objectIt.Next();
			cMaterial *pMaterial = pObject->GetMaterial();
			if(pMaterial == NULL) continue;
			float fPresentationOpacity = 1.0f;
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			if(mbSelectiveLodEnabledForDiagnostics && pObject->IsStatic())
			{
				++mlLastSelectiveLodDecalCandidateCount;
				const cVitaSelectiveLodDecision lodDecision =
					EvaluateSelectiveLodForDiagnostics(pObject,
						eVitaSelectiveLodKind_Decal);
				if(!lodDecision.mbDraw)
				{
					++mlLastSelectiveLodDecalCulledCount;
					continue;
				}
				fPresentationOpacity = cMath::Clamp(
					lodDecision.mfOpacityMultiplier, 0.0f, 1.0f);
				if(lodDecision.mbUseFallbackOpacity &&
					fPresentationOpacity < 0.999f)
					++mlLastSelectiveLodDecalFadedCount;
			}
#endif
			SetBlendMode(pMaterial->GetBlendMode());
			if(mpLitDecalProgram != NULL &&
				VitaForwardDecalUsesExplicitLighting(
					VitaForwardDecalBlendBehaviorFromMaterialBlendMode(
						pMaterial->GetBlendMode())))
			{
				RenderLitDecal(pObject, pMaterial, fPresentationOpacity);
				continue;
			}

			if(!mbTransProgramReady)
			{
				DrawFallbackObject(pObject, pMaterial, true);
				continue;
			}

			// RenderLitDecal may have selected its base, shadow, or gobo program
			// for the preceding object. Multiplicative decals inherit lighting from
			// the destination, so restore their translucent program before updating
			// its uniforms and drawing. SetTextureRange below also clears any stale
			// shadow/gobo bindings left by the lit path.
			iTexture *pDiffuse = pMaterial->GetTexture(eMaterialTexture_Diffuse);
			const float fDecalLightLevel =
				pMaterial->GetBlendMode() == eMaterialBlendMode_Add
					? CalculateObjectLightLevel(pObject) : 1.0f;
#if defined(HPL2_PS3)
			if(SetupPs3FastTranslucent(pMaterial, mpCurrentWorld->GetFogActive(),
				fDecalLightLevel * fPresentationOpacity, pObject->GetCoverageAmount()))
			{
				SetTexture(0, pDiffuse);
				SetTextureRange(NULL, 1);
				SetMatrix(pObject->GetModelMatrixPtr());
				SetVertexBuffer(pObject->GetVertexBuffer());
				DrawCurrent();
				continue;
			}
#endif
			SetProgram(mpTransProgram);
			SetTexture(0, pDiffuse);
			SetTextureRange(NULL, 1);
			mpTransProgram->SetFloat(mTransVars.mlHasDiffuse,
				pDiffuse ? 1.0f : 0.0f);
			mpTransProgram->SetFloat(mTransVars.mlAlpha,
				fDecalLightLevel * fPresentationOpacity);
			mpTransProgram->SetFloat(mTransVars.mlBlendMode,
				(float)pMaterial->GetBlendMode());
			mpTransProgram->SetFloat(mTransVars.mlCoverage,
				cMath::Clamp(pObject->GetCoverageAmount(), 0.0f, 1.0f));
			SetMatrix(pObject->GetModelMatrixPtr());
			SetVertexBuffer(pObject->GetVertexBuffer());
			DrawCurrent();
		}

		END_RENDER_PASS();
	}

	void cRendererVitaForward::RenderTranslucent()
	{
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		if(!mbTranslucentRenderingEnabledForDiagnostics)
		{
			mlLastSuppressedTranslucentObjectCount =
				static_cast<unsigned int>(cMath::Max(
					mpCurrentRenderList->GetTransObjectNum(), 0));
			return;
		}
#endif
		if(!mpCurrentRenderList->ArrayHasObjects(eRenderListType_Translucent)) return;
		START_RENDER_PASS(VitaForwardTranslucent);
		// FixedPoint, DynamicPoint and Line particle vertices are generated in
		// view space for both World and Local emitter coordinates. Their model
		// matrix is therefore the inverse view matrix, which is identical for
		// every such emitter in this pass. Axis particles generate world-space
		// vertices and continue to use identity. Lazily cache both renderer-owned
		// matrix paths so a particle-free translucent pass pays no inversion cost.
		mbParticleInverseViewReady = false;
		const bool bCanUseOcclusionQueries =
			mpLowLevelGraphics->GetCaps(
				eGraphicCaps_NonBlockingOcclusionQueries) != 0;
		iMaterialType *pBasicTranslucentType =
			mpGraphics->GetMaterialType("translucent");
#if defined(HPL2_PS3)
		iMaterialType *pWaterType = mpGraphics->GetMaterialType("water");
#endif

#if defined(HPL2_PS3)
		MeasurePs3Halos();
#endif
		SetDepthWrite(false);
		SetDepthTestFunc(eDepthTestFunc_LessOrEqual);
		SetAlphaMode(eMaterialAlphaMode_Solid);
		SetChannelMode(eMaterialChannelMode_RGBA);
		if(mbTransProgramReady)
		{
			SetProgram(mpTransProgram);
			SetupTransFog(mpTransProgram, mTransVars);
			if(mpTransAddProgram)
			{
				SetProgram(mpTransAddProgram);
				SetupTransFog(mpTransAddProgram, mTransAddVars);
				SetProgram(mpTransProgram);
			}
		}

		cRenderableVecIterator objectIt =
			mpCurrentRenderList->GetArrayIterator(eRenderListType_Translucent);
		while(objectIt.HasNext())
		{
			iRenderable *pObject = objectIt.Next();
			cMaterial *pMaterial = pObject->GetMaterial();
			if(pMaterial == NULL) continue;

			const bool bViewportAccepted = pObject->UpdateGraphicsForViewport(
				mpCurrentFrustum, mfCurrentFrameTime);
			if(!bViewportAccepted)
				continue;

			float fPresentationOpacity = 1.0f;
			float fPresentationCoverage = cMath::Clamp(
				pObject->GetCoverageAmount(), 0.0f, 1.0f);
#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
			if(mbSelectiveLodEnabledForDiagnostics &&
				pObject->GetRenderType() == eRenderableType_ParticleEmitter)
			{
				iParticleEmitter *pEmitter =
					static_cast<iParticleEmitter*>(pObject);
				++mlLastSelectiveLodParticleCandidateCount;
				bool bPresentationReduced = false;
				// Preserve the engine-authored near/far fade as the sole authority. This
				// check intentionally follows UpdateGraphicsForViewport so LOD never
				// changes particle simulation or the existing Vita sleep bookkeeping.
				if(!pEmitter->HasAuthoredDistanceFade())
				{
					const cVitaSelectiveLodDecision lodDecision =
						EvaluateSelectiveLodForDiagnostics(pObject,
							eVitaSelectiveLodKind_Particle);
					if(!lodDecision.mbDraw)
					{
						++mlLastSelectiveLodParticleCulledCount;
						continue;
					}
					fPresentationOpacity = cMath::Clamp(
						lodDecision.mfOpacityMultiplier, 0.0f, 1.0f);
					if(lodDecision.mbUseFallbackOpacity &&
						fPresentationOpacity < 0.999f)
						bPresentationReduced = true;
				}

				cVitaSparseParticleCoverageInput sparseInput;
				sparseInput.mbDynamicPoint =
					pEmitter->UsesDynamicPointDrawMode();
				sparseInput.mbAlphaBlend =
					pMaterial->GetBlendMode() == eMaterialBlendMode_Alpha;
				sparseInput.mlMaximumParticles =
					pEmitter->GetMaximumParticleCount();
				sparseInput.mfMaximumHalfExtent =
					pEmitter->GetMaximumDrawHalfExtent();
				const float fSparseCoverage =
					VitaSelectiveLodSparseParticleCoverage(sparseInput);
				if(fSparseCoverage < 0.999f)
				{
					fPresentationCoverage *= fSparseCoverage;
					bPresentationReduced = true;
				}
				if(bPresentationReduced)
					++mlLastSelectiveLodParticleFadedCount;
			}
#endif

			// Halo materials deliberately disable depth testing on the desktop and
			// use a pair of occlusion queries to fade when their light source is
			// hidden. Vita has no usable non-blocking query path, so keep the glow
			// visible and let the already-populated scene depth buffer hide it
			// behind walls instead.
			bool bHaloDepthFallback = !bCanUseOcclusionQueries &&
				pObject->GetRenderType() == eRenderableType_Billboard &&
				pObject->UsesOcclusionQuery();
#if defined(HPL2_PS3)
			if(bHaloDepthFallback && m_mapPs3Halos.empty() == false)
			{
				std::map<iRenderable*, cPs3Halo>::iterator it = m_mapPs3Halos.find(pObject);
				if(it != m_mapPs3Halos.end() && it->second.mlFrame == GetRenderFrameCount())
				{
					cBillboard *pHalo = static_cast<cBillboard*>(pObject);
					const float fAlpha = cMath::Max(it->second.mfAlpha, 0.0f) *
						pHalo->GetHaloScreenPart(mpCurrentFrustum);
					if(fAlpha < 0.01f) continue;
					pHalo->SetHaloAlpha(fAlpha);
					bHaloDepthFallback = false;
				}
			}
#endif
			if(bHaloDepthFallback)
			{
				static_cast<cBillboard*>(pObject)->SetHaloAlpha(1.0f);
			}
#if defined(HPL2_PS3)
			else if(pObject->GetRenderType() == eRenderableType_Billboard && pObject->UsesOcclusionQuery()) {}
#endif
			else if(!pObject->RetrieveOcculsionQuery(this))
			{
				continue;
			}

			// Keep the authored refraction intent even when the global refraction
			// option is disabled. cMaterial::HasRefraction() is the runtime-enabled
			// flag, so it is false on Vita and cannot identify distortion textures.
			const cMaterialType_Translucent_Vars *pTranslucentVars =
				pMaterial->GetType() == pBasicTranslucentType
					? static_cast<cMaterialType_Translucent_Vars*>(
						pMaterial->GetVars()) : NULL;
			const bool bAuthoredRefraction = pTranslucentVars != NULL &&
				pTranslucentVars->mbRefraction;

			if(!mbLoggedUnsupportedMaterials &&
				(bAuthoredRefraction || pMaterial->HasWorldReflection()))
			{
				Warning("Vita forward renderer substitutes basic translucent "
					"blending for refraction/world-reflection materials.\n");
				mbLoggedUnsupportedMaterials = true;
			}

			SetDepthTest(bHaloDepthFallback ? true : pMaterial->GetDepthTest());
			SetBlendMode(pMaterial->GetBlendMode());
			if(!mbTransProgramReady)
			{
				DrawFallbackObject(pObject, pMaterial, false);
				continue;
			}

			// A multiplicative refraction texture stores distortion/tint vectors,
			// not display colour. Desktop and Android combine it with a copied scene
			// buffer; Vita's direct forward path has no such input. Bind neutral white
			// so these glass shells disappear instead of becoming purple geometry,
			// while their separate solid detail submeshes remain visible.
#if defined(HPL2_PS3)
			if(pMaterial->GetType() == pWaterType && fPresentationCoverage > 0.999f &&
				DrawPs3Water(pObject, pMaterial)) continue;
#endif
			const bool bNeutralMulRefraction = bAuthoredRefraction &&
				pMaterial->GetBlendMode() == eMaterialBlendMode_Mul;
			// White multiplied into the destination is an exact no-op. Avoid the
			// otherwise fill-rate-heavy glass shell while retaining its solid detail
			// submeshes and every non-multiplicative translucent material.
			if(bNeutralMulRefraction) continue;
			const bool bUseAddProgram =
				VitaGxmForwardTranslucentAddEnabled() &&
				pMaterial->GetBlendMode() == eMaterialBlendMode_Add &&
				mpTransAddProgram != NULL;
			iGpuProgram *pTransProgram = bUseAddProgram
				? mpTransAddProgram : mpTransProgram;
			cTransProgramVars& transVars = bUseAddProgram
				? mTransAddVars : mTransVars;
			iTexture *pDiffuse =
				pMaterial->GetTexture(eMaterialTexture_Diffuse);
#if defined(HPL2_PS3)
			static const bool bSoftOn = PS3ConfigNumber("nosoft.cfg", 1) == 0;
			const bool bSoft = bSoftOn && mlPs3DepthFrame == GetRenderFrameCount() &&
				pMaterial->GetDepthTest() &&
				pObject->GetRenderType() == eRenderableType_ParticleEmitter;
			if(SetupPs3FastTranslucent(pMaterial, mpCurrentWorld->GetFogActive() &&
				pMaterial->GetAffectedByFog(), fPresentationOpacity,
				fPresentationCoverage, bSoft))
			{
				SetTexture(0, pDiffuse);
				SetTextureRange(NULL, bSoft ? 2 : 1);
				SetMatrix(GetTranslucentObjectMatrix(pObject));
				SetVertexBuffer(pObject->GetVertexBuffer());
				DrawCurrent();
				continue;
			}
#endif
			SetProgram(pTransProgram);
			SetTexture(0, pDiffuse);
			SetTextureRange(NULL, 1);
			pTransProgram->SetFloat(transVars.mlFogEnabled,
				mpCurrentWorld->GetFogActive() && pMaterial->GetAffectedByFog()
					? 1.0f : 0.0f);
			pTransProgram->SetFloat(transVars.mlHasDiffuse,
				pDiffuse ? 1.0f : 0.0f);
			pTransProgram->SetFloat(transVars.mlAlpha, fPresentationOpacity);
			if(!bUseAddProgram)
				pTransProgram->SetFloat(transVars.mlBlendMode,
					(float)pMaterial->GetBlendMode());
			pTransProgram->SetFloat(transVars.mlCoverage,
				fPresentationCoverage);
			SetMatrix(GetTranslucentObjectMatrix(pObject));
			SetVertexBuffer(pObject->GetVertexBuffer());
			DrawCurrent();
		}

		END_RENDER_PASS();
	}

	cMatrixf *cRendererVitaForward::GetTranslucentObjectMatrix(
		iRenderable *apObject)
	{
		if(apObject->GetRenderType() != eRenderableType_ParticleEmitter)
			return apObject->GetModelMatrix(mpCurrentFrustum);

		iParticleEmitter *pEmitter = static_cast<iParticleEmitter*>(apObject);
		if(pEmitter->UsesAxisDrawMode()) return &m_mtxParticleIdentity;

		if(!mbParticleInverseViewReady)
		{
			m_mtxParticleInverseView =
				cMath::MatrixInverse(mpCurrentFrustum->GetViewMatrix());
			mbParticleInverseViewReady = true;
		}
		return &m_mtxParticleInverseView;
	}

	void cRendererVitaForward::DrawFallbackObject(iRenderable *apObject,
		cMaterial *apMaterial, bool abUseObjectMatrix)
	{
		if(!mbLoggedFallback)
		{
			Warning("Vita renderer is drawing the unlit fallback; lighting fidelity "
				"is disabled until inline shader compilation succeeds.\n");
			mbLoggedFallback = true;
		}
		SetProgram(NULL);
		SetTexture(0, apMaterial->GetTexture(eMaterialTexture_Diffuse));
		SetTextureRange(NULL, 1);
		mpLowLevelGraphics->SetColor(cColor(1.0f));
		SetMatrix(abUseObjectMatrix ? apObject->GetModelMatrixPtr() :
			GetTranslucentObjectMatrix(apObject));
		SetVertexBuffer(apObject->GetVertexBuffer());
		DrawCurrent();
	}

}
