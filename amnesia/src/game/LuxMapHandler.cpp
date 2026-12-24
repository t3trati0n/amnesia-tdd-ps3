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

#include "LuxMapHandler.h"
#include "LuxProp.h"
#include "LuxMapHelper.h"
#if defined(HPL2_PS3)
#include "impl/RSXDevice.h"
#endif

#include "LuxMap.h"
#include "LuxPlayer.h"
#if defined(HPL2_PS3)
#include "LuxAreaNodes.h"
#endif
#include "LuxEffectRenderer.h"
#include "LuxEffectHandler.h"
#include "LuxDebugHandler.h"
#include "LuxHelpFuncs.h"
#include "LuxSavedGame.h"
#include "LuxSaveHandler.h"
#include "LuxConfigHandler.h"
#include "LuxLoadScreenHandler.h"
#include "LuxMainMenu.h"
#include "LuxMapPathPolicy.h"

#include "LuxEnemy.h"
#include "LuxAchievementHandler.h"

#include "resources/ParticleManager.h"
#include "resources/SoundManager.h"
#include "graphics/LowLevelGraphics.h"

#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
#include <malloc.h>
#include <psp2/kernel/sysmem.h>

extern "C" unsigned int _get_vita_heap_size();

namespace
{
	void LuxLogVitaFirstMapMemory()
	{
		static bool bLogged = false;
		if(bLogged) return;
		bLogged = true;

		SceKernelFreeMemorySizeInfo freeMemory;
		freeMemory.size = sizeof(freeMemory);
		const struct mallinfo heapInfo = mallinfo();
		const size_t heapSize = _get_vita_heap_size();
		const size_t heapCommitted = heapInfo.arena <= heapSize ?
			heapInfo.arena : heapSize;
		const size_t heapFree = heapSize - heapCommitted + heapInfo.fordblks;
		if(sceKernelGetFreeMemorySize(&freeMemory) == 0)
		{
			Log("Vita memory after first map: newlib free/total=%u/%u KiB "
				"(used=%u KiB), system user=%u KiB, CDRAM=%u KiB, "
				"phycont=%u KiB.\n",
				(unsigned int)(heapFree / 1024),
				(unsigned int)(heapSize / 1024),
				(unsigned int)(heapInfo.uordblks / 1024),
				(unsigned int)(freeMemory.size_user / 1024),
				(unsigned int)(freeMemory.size_cdram / 1024),
				(unsigned int)(freeMemory.size_phycont / 1024));
		}
		else
		{
			Warning("Could not query Vita memory after first map.\n");
		}
	}
}
#endif

//////////////////////////////////////////////////////////////////////////
// SOUND ENTITY CALLBACK
//////////////////////////////////////////////////////////////////////////

//-----------------------------------------------------------------------

cMapHandlerSoundCallback::cMapHandlerSoundCallback()
{
	///////////////////////
	//Load document
	tString sFile = "sounds/EnemySounds.dat";
	iXmlDocument* pXmlDoc = gpBase->mpEngine->GetResources()->LoadXmlDocument(sFile);
	if(pXmlDoc ==NULL)
	{
		Error("Couldn't load XML file '%s'!\n",sFile.c_str());
		return;
	}

	//////////////////////
	// Load data
	cXmlNodeListIterator it = pXmlDoc->GetChildIterator();
	while(it.HasNext())
	{
		cXmlElement *pChildElem = it.Next()->ToElement();

		tString sName = pChildElem->GetAttributeString("name");
		mvEnemyHearableSounds.push_back(sName);
	}

	gpBase->mpEngine->GetResources()->DestroyXmlDocument( pXmlDoc );
}

//-----------------------------------------------------------------------

void cMapHandlerSoundCallback::OnStart(cSoundEntity *apSoundEntity)
{
	cLuxMap *pMap = gpBase->mpMapHandler->GetCurrentMap();
	if(pMap==NULL) return;
	
	///////////////////////////
	//Check if the sound is something to worry bout
	tString sTypeName = apSoundEntity->GetData()->GetName();

	bool bUsed=false;
	for(size_t i=0; i< mvEnemyHearableSounds.size(); ++i)
	{
		tString &sName = mvEnemyHearableSounds[i];
		if(sTypeName.size() >= sName.size() && sName == sTypeName.substr(0,sName.size()))
		{
			bUsed = true;
			break;
		}
	}
	if(bUsed == false) return;
	
	///////////////////////////
	//Iterate enemies and send sound message to those close enough
	float fMaxDist = apSoundEntity->GetMaxDistance();
	float fMinDist = apSoundEntity->GetMaxDistance();
	float fVolume = apSoundEntity->GetVolume();
	cVector3f vPos = apSoundEntity->GetWorldPosition();
	
	pMap->BroadcastEnemySoundMessage(vPos, fVolume, fMinDist, fMaxDist);
}	

//-----------------------------------------------------------------------


//////////////////////////////////////////////////////////////////////////
// RENDER CALLBACK
//////////////////////////////////////////////////////////////////////////

//-----------------------------------------------------------------------

cLuxDebugRenderCallback::cLuxDebugRenderCallback()
{
}

//-----------------------------------------------------------------------

void cLuxDebugRenderCallback::OnPostSolidDraw(cRendererCallbackFunctions* apFunctions)
{
	if(mpPhysicsWorld)
	{
		apFunctions->SetMatrix(NULL);
		apFunctions->SetBlendMode(eMaterialBlendMode_Alpha);
		apFunctions->SetTextureRange(NULL,0);
		apFunctions->SetProgram(NULL);
		
		apFunctions->SetDepthTest(true);
		apFunctions->SetDepthWrite(false);

		//mpPhysicsWorld->RenderDebugGeometry(apFunctions->GetLowLevelGfx(), cColor(1,1,1,1));
	}

	gpBase->mpDebugHandler->RenderSolid(apFunctions);
	gpBase->mpMapHandler->RenderSolid(apFunctions);
	gpBase->mpPlayer->RenderSolid(apFunctions);
	gpBase->mpEffectRenderer->RenderSolid(apFunctions);
}

//-----------------------------------------------------------------------

void cLuxDebugRenderCallback::OnPostTranslucentDraw(cRendererCallbackFunctions* apFunctions)
{
	gpBase->mpPlayer->RenderTrans(apFunctions);
	gpBase->mpEffectRenderer->RenderTrans(apFunctions);
}

//-----------------------------------------------------------------------


//////////////////////////////////////////////////////////////////////////
// CONSTRUCTORS
//////////////////////////////////////////////////////////////////////////

//-----------------------------------------------------------------------

cLuxMapHandler::cLuxMapHandler() : iLuxUpdateable("LuxMapHandler")
{
	//////////////////////////
	//Create and setup view port
	mpViewport = gpBase->mpEngine->GetScene()->CreateViewport();
	gpBase->mpEngine->GetScene()->SetCurrentListener(mpViewport);

	//////////////////////////
	//Set up post effects
	cGraphics *pGraphics = gpBase->mpEngine->GetGraphics();
	cPostEffectComposite *pPostEffectComp = pGraphics->CreatePostEffectComposite();
	mpViewport->SetPostEffectComposite(pPostEffectComp);
	
	//Bloom
	cPostEffectParams_Bloom bloomParams;
	bloomParams.mfBlurSize = 1.0f;
	bloomParams.mvRgbToIntensity = bloomParams.mvRgbToIntensity * 1.0f;
#if defined(__ANDROID__)
	// One horizontal/vertical blur pair preserves the authored glow while
	// avoiding a second pair on every phone frame. The full-resolution combine
	// pass remains unchanged.
	bloomParams.mlBlurIterations = 1;
#endif
	mpPostEffect_Bloom = pGraphics->CreatePostEffect(&bloomParams);
	pPostEffectComp->AddPostEffect(mpPostEffect_Bloom, 100);
	
	//Image trail
	cPostEffectParams_ImageTrail imageTrailParams;
	mpPostEffect_ImageTrail = pGraphics->CreatePostEffect(&imageTrailParams);
	pPostEffectComp->AddPostEffect(mpPostEffect_ImageTrail, 10);
	mpPostEffect_ImageTrail->SetActive(false);

	//Radial
	cPostEffectParams_RadialBlur radialBlurParams;
	radialBlurParams.mfSize = 0.0f;
	mpPostEffect_RadialBlur = pGraphics->CreatePostEffect(&radialBlurParams);
	pPostEffectComp->AddPostEffect(mpPostEffect_RadialBlur, 9);
	mpPostEffect_RadialBlur->SetActive(false);

	//Sepia
	cPostEffectParams_ColorConvTex sepiaParams;
	sepiaParams.msTextureFile = "colorconv_sepia.tga";
	sepiaParams.mfFadeAlpha = 0.0f;
	mpPostEffect_Sepia = pGraphics->CreatePostEffect(&sepiaParams);
	pPostEffectComp->AddPostEffect(mpPostEffect_Sepia, 4);
	mpPostEffect_Sepia->SetActive(false);

#if defined(HPL2_VITA) || defined(HPL2_FORWARD_RENDERER)
	// VitaForward consumes supported effect state through its renderer-owned
	// scene composite. Keep these legacy chain entries disabled so they cannot
	// allocate duplicate targets or add GXM scenes; their gameplay-active bits
	// still drive the fused image-trail, radial-blur and sepia bridges.
	mpPostEffect_Bloom->SetDisabled(true);
	mpPostEffect_ImageTrail->SetDisabled(true);
	mpPostEffect_RadialBlur->SetDisabled(true);
	mpPostEffect_Sepia->SetDisabled(true);
#endif
	
	//////////////////////////
	//Saving
	mpSavedGame = hplNew( cLuxSavedGameMapCollection, () );

	
	//////////////////////////
	//Callbacks
	mpSoundCallback = hplNew( cMapHandlerSoundCallback, () );
	cSoundEntity::AddGlobalCallback(mpSoundCallback);

	//////////////////////////
	//Threading
	mpSavedGameMutex = cPlatform::CreateMutEx();

	//////////////////////////
	//Variables
	mbPausedSoundsAndMusic = false;
	mpDataCache =NULL;

	Reset();
}

//-----------------------------------------------------------------------

cLuxMapHandler::~cLuxMapHandler()
{
	hplDelete(mpSavedGame);
	hplDelete(mpSavedGameMutex);
	hplDelete(mpSoundCallback);
	STLDeleteAll(mlstMaps);
}

//-----------------------------------------------------------------------

//////////////////////////////////////////////////////////////////////////
// PUBLIC METHODS
//////////////////////////////////////////////////////////////////////////

//-----------------------------------------------------------------------

void cLuxMapHandler::OnStart()
{
	//////////////////////
	//Set up viewport 	
	mpViewport->SetCamera(gpBase->mpPlayer->GetCamera());

	mpViewport->AddGuiSet(gpBase->mpGameDebugSet);
	mpViewport->AddGuiSet(gpBase->mpGameHudSet);

    
	mpViewport->AddRendererCallback(&mRenderCallback);
	UpdateViewportRenderProperties();
}

//-----------------------------------------------------------------------

void cLuxMapHandler::UpdateViewportRenderProperties()
{
	cRenderSettings *pRenderSettings = mpViewport->GetRenderSettings();
	pRenderSettings->mbRenderWorldReflection = gpBase->mpConfigHandler->mbWorldReflection;
	pRenderSettings->mbRenderShadows = gpBase->mpConfigHandler->mbShadowsActive;
}

//-----------------------------------------------------------------------

#if defined(HPL2_PS3)
// lamps.cfg: this many lamps per map. The tour goes to each, moves around it
// in a short arc and takes ten pictures. True when the map is done.
static bool PS3UpdateLamps(cLuxMap* apMap, bool abNewMap, int alMost, float afTimeStep)
{
	struct cStop { cVector3f mvCenter; float mfRadius, mfAngle; };
	static std::vector<cStop> vStops;
	static size_t lStop = 0;
	static float fTime = 0, fEye = 1.6f;
	static const float fSeconds = 3.0f;
	cLuxPlayer* pPlayer = gpBase->mpPlayer;
	iCharacterBody* pBody = pPlayer->GetCharacterBody();
	cCamera* pCamera = pPlayer->GetCamera();
	if(abNewMap)
	{
		vStops.clear(); lStop = 0; fTime = -1.5f;
		fEye = pCamera->GetPosition().y - pBody->GetFeetPosition().y;
		std::map<tString, int> mapSeen;
		cLuxEntityIterator it = apMap->GetEntityIterator();
		while(it.HasNext() && (int)vStops.size() < alMost)
		{
			iLuxEntity* pEntity = it.Next();
			if(pEntity->GetEntityType() != eLuxEntityType_Prop) continue;
			iLuxProp* pProp = static_cast<iLuxProp*>(pEntity);
			if(pProp->GetPropType() != eLuxPropType_Lamp || pProp->GetMeshEntity() == NULL) continue;
			const tString sMesh = pProp->GetMeshEntity()->GetMesh()->GetName();
			if(mapSeen[sMesh] >= 2) continue;
			cStop stop;
			stop.mvCenter = pProp->GetMeshEntity()->GetBoundingVolume()->GetWorldCenter();
			stop.mfRadius = cMath::Min(pProp->GetMeshEntity()->GetBoundingVolume()->GetRadius(), 2.0f);
			bool bFound = false;
			for(int i = 0; i < 12 && bFound == false; ++i)
			{
				stop.mfAngle = i * k2Pif / 12;
				bFound = true;
				for(int s = -1; s <= 1 && bFound; ++s)
				{
					const float a = stop.mfAngle + s * 0.4f;
					const cVector3f vDir(sinf(a), 0, cosf(a));
					bFound = gpBase->mpMapHelper->CheckLineOfSight(stop.mvCenter + vDir * (stop.mfRadius + 1.3f),
						stop.mvCenter + vDir * (stop.mfRadius + 0.1f), false);
				}
			}
			if(bFound == false) continue;
			++mapSeen[sMesh];
			Log("[ps3 lamps] %s stop %d: %s (%s) at %s\n", apMap->GetName().c_str(), (int)vStops.size(),
				sMesh.c_str(), pProp->GetName().c_str(), stop.mvCenter.ToString().c_str());
			vStops.push_back(stop);
		}
	}
	if(lStop >= vStops.size()) return true;
	const cStop& stop = vStops[lStop];
	const float fOldTime = fTime;
	fTime += afTimeStep;
	const float a = stop.mfAngle + 0.4f * (cMath::Clamp(fTime / fSeconds, 0.0f, 1.0f) * 2 - 1);
	const cVector3f vEye = stop.mvCenter + cVector3f(sinf(a), 0, cosf(a)) * (stop.mfRadius + 1.1f);
	const cVector3f vAngle = cMath::GetAngleFromPoints3D(vEye, stop.mvCenter);
	pBody->SetGravityActive(false);
	pBody->StopMovement();
	pBody->SetFeetPosition(vEye - cVector3f(0, fEye, 0));
	pBody->SetYaw(vAngle.y);
	pCamera->SetYaw(vAngle.y);
	pCamera->SetPitch(vAngle.x);
	pCamera->SetPosition(vEye);
	for(int i = 0; i < 10; ++i)
	{
		const float fWhen = fSeconds * (i + 0.5f) / 10;
		if(fOldTime < fWhen && fTime >= fWhen)
			PS3RequestFrameDump(("lamp_" + apMap->GetName().substr(0, 5) + "_s" + cString::ToString((int)lStop) + "_" + cString::ToString(i)).c_str());
	}
	if(fTime >= fSeconds) { fTime = -0.5f; ++lStop; }
	return false;
}

// See PS3TourMap.
static void PS3UpdateTour(cLuxMap* apMap, bool abChanging, float afTimeStep)
{
	if(PS3TourMap(0)[0] == 0 || apMap == NULL || abChanging) return;

	static int lNextMap = 0, lPlace = -1;
	static float fTime = 0;
	static tString sLastMap;
	static bool bLoaded = false;
	const bool bNewMap = apMap->GetName() != sLastMap;
	if(bNewMap)
	{
		sLastMap = apMap->GetName();
		bLoaded = false;
		lPlace = 0;
		fTime = 0;
		Log("[ps3 tour] in %s, %d places\n", apMap->GetName().c_str(), apMap->GetPlayerStartNodeNum());
	}

	gpBase->mpPlayer->SetHealth(100);
	gpBase->mpPlayer->SetSanity(100);
	static const int lLamps = PS3ConfigNumber("lamps.cfg", 0);
	if(lLamps > 0)
	{
		if(PS3UpdateLamps(apMap, bNewMap, lLamps, afTimeStep) == false) return;
		const char* pNext = PS3TourMap(lNextMap++);
		if(pNext[0] == 0) PS3TourDone();
		else gpBase->mpMapHandler->ChangeMap(pNext, "", "", "");
		return;
	}
	static const int lFxTest = PS3ConfigNumber("fxtest.cfg", 0);
	if(lFxTest > 0)
	{
		// The effects on and off at three gammas, with the image trail on.
		static const int vLevels[8][3] = { {3,3,3}, {0,0,0}, {3,3,3}, {3,0,0}, {0,0,0}, {0,3,0}, {0,0,3}, {3,3,3} };
		static const float vGamma[3] = { 1.0f, 1.5f, 0.8f };
		static int lPhase = -1;
		const int lNow = (int)(fTime / 3.0f);
		const float fIn = fTime - lNow * 3.0f;
		if(lNow != lPhase && lNow < 24)
		{
			lPhase = lNow;
			for(int i = 0; i < 3; ++i) PS3SetEffect(i, vLevels[lNow % 8][i]);
			gpBase->mpEngine->GetGraphics()->GetLowLevel()->SetGammaCorrection(vGamma[lNow / 8]);
			gpBase->mpEffectHandler->GetImageTrail()->FadeTo(1.0f, 100.0f);
			Log("[ps3 fxtest] %d: gamma %.1f, effects %d %d %d\n", lNow, vGamma[lNow / 8],
				vLevels[lNow % 8][0], vLevels[lNow % 8][1], vLevels[lNow % 8][2]);
		}
		if(fIn < 2.0f && fIn + afTimeStep >= 2.0f)
			PS3RequestFrameDump(("fx" + cString::ToString(lNow)).c_str());
		fTime += afTimeStep;
		gpBase->mpPlayer->GetCharacterBody()->AddYaw(k2Pif * afTimeStep / 72.0f);
		gpBase->mpPlayer->GetCamera()->AddYaw(k2Pif * afTimeStep / 72.0f);
		if(fTime >= 72.0f) PS3TourDone();
		return;
	}
	const float fOldTime = fTime;
	fTime += afTimeStep;
	static bool bDropped = false;
	if(bNewMap) bDropped = false;
	// Four pictures per turn, in builds that can take them.
	for(int i = 0; i < 4; ++i)
	{
		const float fWhen = PS3TourSeconds() * (0.125f + 0.25f * i);
		if(bLoaded == false && fOldTime < fWhen && fTime >= fWhen)
			PS3RequestFrameDump((apMap->GetName().substr(0, 5) + (bDropped ? "_half" : "_p") + cString::ToString(lPlace) + "_" + cString::ToString(i)).c_str());
	}
	const float fYawStep = k2Pif * afTimeStep / PS3TourSeconds();
	gpBase->mpPlayer->GetCharacterBody()->AddYaw(fYawStep);
	gpBase->mpPlayer->GetCamera()->AddYaw(fYawStep);
	if(fTime < PS3TourSeconds()) return;

	fTime = 0;
	// droptest.cfg: the first place again, with this many textures shrunk.
	static const int lDrop = PS3ConfigNumber("droptest.cfg", 0);
	if(lDrop > 0 && bDropped == false)
	{
		bDropped = true;
		PS3DropTest(lDrop);
		return;
	}
	if(++lPlace == 1) gpBase->mpSaveHandler->AutoSave(true);
	if(lPlace < PS3TourPlaces() && lPlace < apMap->GetPlayerStartNodeNum())
	{
		cLuxNode_PlayerStart* pNode = apMap->GetPlayerStartNode(lPlace);
		Log("[ps3 tour] place %s\n", pNode->GetName().c_str());
		gpBase->mpPlayer->PlaceAtStartNode(pNode);
		return;
	}
	if(bLoaded == false && PS3TestNoSaves() == false)
	{
		// Back to the save from this map's first place.
		bLoaded = true;
		const unsigned long long lStart = PS3ProfNow();
		const bool bOk = gpBase->mpSaveHandler->AutoLoad(false);
		Log("[ps3 tour] save load %s in %u ms\n", bOk ? "worked" : "FAILED",
			(unsigned int)((PS3ProfNow() - lStart) / 1000));
		return;
	}
	const char* pNext = PS3TourMap(lNextMap++);
	if(pNext[0] == 0) PS3TourDone();
	else gpBase->mpMapHandler->ChangeMap(pNext, "", "", "");
}
#endif

void cLuxMapHandler::Update(float afTimeStep)
{
	//TODO: Bad placement! Moooove!
	gpBase->mpEffectRenderer->ClearRenderLists();

#if defined(HPL2_PS3)
	if(mpCurrentMap)
		gpBase->mpEngine->GetResources()->GetSoundManager()->SetPS3PreloadInBackground(true);
#endif
	CheckMapChange(afTimeStep);

#if defined(HPL2_PS3)
	// RPCS3 autotest: change level once, to test the loading screen.
	{
		static float fAutotestTime = 0;
		static bool bAutotestChanged = false;
		const int lChangeAfter = PS3AutotestChangeAfter();
		if(lChangeAfter > 0 && !bAutotestChanged && mpCurrentMap && !mMapChangeData.mbActive)
		{
			fAutotestTime += afTimeStep;
			if(fAutotestTime >= (float)lChangeAfter)
			{
				bAutotestChanged = true;
				Log("[ps3 autotest] changing map to %s\n", PS3AutotestNextMap());
				ChangeMap(PS3AutotestNextMap(), PS3AutotestNextPos(), "", "");
			}
		}
	}
#endif

#if defined(HPL2_PS3)
	PS3UpdateTour(mpCurrentMap, mMapChangeData.mbActive, afTimeStep);
#endif

	if(mpCurrentMap && mMapChangeData.mbActive==false)
		mpCurrentMap->Update(afTimeStep);
}

//-----------------------------------------------------------------------

void cLuxMapHandler::Reset()
{
	// Stop all sounds (deleting maps will stop world entries, but will let GUI ones live)
	cSound *pSound = gpBase->mpEngine->GetSound();
	pSound->GetSoundHandler()->StopAll(eSoundEntryType_All);

	STLDeleteAll(mlstMaps);
	mpCurrentMap = NULL;

	ResumeSoundsAndMusic(); //Make sure that all sounds and music are resumed!

	msMapFolder = "";

	mbUpdateActive = true;

	mMapChangeData.mbActive = false;

	mpSavedGame->Reset();

	gpBase->mpHelpFuncs->CleanupData();

	DestroyDataCache();
}

//-----------------------------------------------------------------------

void cLuxMapHandler::OnQuit()
{
    gpBase->mpEngine->GetUpdater()->SetContainer("MainMenu");

    gpBase->mpLoadScreenHandler->DrawMenuScreen();
    
    //Destroy map
    cLuxMapHandler *mpMapHandler = gpBase->mpMapHandler;
    if(mpMapHandler->GetCurrentMap())
    {
        //Save
        gpBase->mpSaveHandler->AutoSave();
        
        mpMapHandler->DestroyMap(mpMapHandler->GetCurrentMap(),false);

        //Reset game
        gpBase->mpEngine->GetUpdater()->BroadcastMessageToAll(eUpdateableMessage_Reset);
        gpBase->SetCustomStory(NULL);
    }

    //Start up menu again
    gpBase->mpMainMenu->OnLeaveContainer("");
    gpBase->mpMainMenu->OnEnterContainer("");
}


//-----------------------------------------------------------------------

void cLuxMapHandler::LoadUserConfig()
{
	mbShowCommentary = gpBase->mpUserConfig->GetBool("Game","ShowCommentary", false);
}

void cLuxMapHandler::SaveUserConfig()
{
	gpBase->mpUserConfig->SetBool("Game","ShowCommentary", mbShowCommentary);
}

//-----------------------------------------------------------------------

void cLuxMapHandler::CreateDataCache()
{
	if(mpDataCache) DestroyDataCache();

#if defined(HPL2_VITA) || defined(HPL2_FORWARD_RENDERER)
	// This optional cache pins every current texture, mesh and animation. Vita
	// needs that memory available for gameplay and the next map instead.
	return;
#endif

	mpDataCache = hplNew(cLuxModelCache, () );
	mpDataCache->Create();
}

void cLuxMapHandler::DestroyDataCache()
{
	if(mpDataCache==NULL) return;
	hplDelete(mpDataCache);
	mpDataCache = NULL;
}

//-----------------------------------------------------------------------

void cLuxMapHandler::SetUpdateActive(bool abX)
{
	mbUpdateActive = abX;
	
	if(mpCurrentMap) mpCurrentMap->GetWorld()->SetActive(mbUpdateActive);
}

//-----------------------------------------------------------------------

void cLuxMapHandler::RenderSolid(cRendererCallbackFunctions* apFunctions)
{
	//mpViewport->GetRenderSettings()->mbLog = false;
	if(mpCurrentMap) mpCurrentMap->OnRenderSolid(apFunctions);
}

//-----------------------------------------------------------------------

void cLuxMapHandler::OnEnterContainer(const tString& asOldContainer)
{
	mpViewport->SetActive(true);
	mpViewport->SetVisible(true);

	if(mpCurrentMap) mpCurrentMap->GetWorld()->SetActive(true);

	ResumeSoundsAndMusic();
}

void cLuxMapHandler::OnLeaveContainer(const tString& asNewContainer)
{
	mpViewport->SetActive(false);
	mpViewport->SetVisible(false);

	if(mpCurrentMap) mpCurrentMap->GetWorld()->SetActive(false);
}


//-----------------------------------------------------------------------

void cLuxMapHandler::ChangeMap(const tString& asMapName, const tString& asStartPos, const tString& asStartSound, const tString& asEndSound)
{
	mMapChangeData.mbActive = true;
	mMapChangeData.msMapFile = cString::SetFileExt(asMapName, "map");
	mMapChangeData.msStartPos = asStartPos;
    mMapChangeData.msSound = asEndSound;

    gpBase->mpHelpFuncs->PlayGuiSoundData(asStartSound, eSoundEntryType_Gui);

	gpBase->mpEffectHandler->GetFade()->FadeOut(1.5f);

	gpBase->mpPlayer->SetActive(false);
}

//-----------------------------------------------------------------------

#if defined(HPL2_PS3)
// Objects are placed slightly above or inside what they rest on. Until they
// have settled and gone to sleep, one physics step takes 10-50 ms, so do that
// behind the load screen.
static void PS3LogAwake(iPhysicsWorld* apPhysics, int alSteps, double afMs, bool abNames)
{
	int lAwake = 0;
	std::map<tString, int> mapNames;
	cPhysicsBodyIterator it = apPhysics->GetBodyIterator();
	while(it.HasNext())
	{
		iPhysicsBody* pBody = it.Next();
		if(pBody->GetMass() <= 0 || pBody->IsActive() == false || pBody->GetEnabled() == false) continue;
		++lAwake;
		if(abNames) Log("[ps3 physics]   %s at %s, speed %.4f, spin %.4f, mass %.2f\n", pBody->GetName().c_str(), pBody->GetWorldPosition().ToString().c_str(), pBody->GetLinearVelocity().Length(), pBody->GetAngularVelocity().Length(), pBody->GetMass());
		if(abNames) ++mapNames[pBody->GetName() + (pBody->GetAutoDisable() ? "" : " (never sleeps)")];
	}
	Log("[ps3 physics] step %d: %.1f ms, %d objects awake\n", alSteps, afMs, lAwake);
	for(std::map<tString, int>::iterator i = mapNames.begin(); i != mapNames.end(); ++i)
		Log("[ps3 physics]   awake: %s x%d\n", i->first.c_str(), i->second);
}

void PS3SettlePhysics(cLuxMap* apMap)
{
	gpBase->mpEngine->GetResources()->GetSoundManager()->PS3FinishPreload();

	iPhysicsWorld* pPhysics = apMap ? apMap->GetPhysicsWorld() : NULL;
	if(pPhysics == NULL) return;

	cSoundHandler* pSounds = gpBase->mpEngine->GetSound()->GetSoundHandler();
	pSounds->SetSilent(true);
	const unsigned long lStart = cPlatform::GetApplicationTime();
	double fFirst = 0, fLast = 0;
	int lSteps = 0, lCheap = 0;
	// The physics engine lets a pile that still jitters sleep after 357 calm steps.
	static const int lMost = PS3ConfigNumber("settle.cfg", 480);
	static const bool bReport = PS3ConfigNumber("settlelog.cfg", 0) != 0;
	while(lSteps < lMost && lCheap < 10 && cPlatform::GetApplicationTime() - lStart < 6000)
	{
		const unsigned long long lStepStart = PS3ProfNow();
		pPhysics->Update(1.0f / 60.0f);
		fLast = (PS3ProfNow() - lStepStart) / 1000.0;
		if(lSteps++ == 0) fFirst = fLast;
		lCheap = fLast < 3.0 ? lCheap + 1 : 0;
		if(bReport)
		{
			lCheap = 0;
			if(lSteps % 50 == 0) PS3LogAwake(pPhysics, lSteps, fLast, lSteps >= lMost - 150);
		}
	}
	pSounds->SetSilent(false);
	Log("[ps3 physics] settled in %d steps, %lu ms (first step %.1f ms, last %.1f ms)\n", lSteps,
		cPlatform::GetApplicationTime() - lStart, fFirst, fLast);
}
#endif

cLuxMap* cLuxMapHandler::LoadMap(const tString& asFileName, bool abLoadEntities)
{
#if defined(HPL2_PS3)
	// Sounds are decoded beside the rest of the loading. PS3SettlePhysics(),
	// the last step before a map starts, waits for them.
	gpBase->mpEngine->GetResources()->GetSoundManager()->SetPS3PreloadInBackground(true);
#endif
	cLuxMap *pMap = hplNew( cLuxMap, ( FileToMapName(asFileName)) );
	
	pMap->LoadFromFile(LuxComposeMapPath(msMapFolder, asFileName),
		abLoadEntities);

	mlstMaps.push_back(pMap);

	return pMap;
}
//-----------------------------------------------------------------------

void cLuxMapHandler::DestroyMap(cLuxMap* apMap, bool abLoadingSaveGame)
{
	////////////////////////////////
	//If the map do me destroyed is current, make sure it is not current
	if(mpCurrentMap == apMap) SetCurrentMap(NULL, abLoadingSaveGame, false,"");

    STLFindAndDelete(mlstMaps,apMap);
#if defined(HPL2_PS3)
	PS3ReleaseFreedMemory();
	PS3LogMainMemory("map destroyed");
#endif
}

//-----------------------------------------------------------------------

void cLuxMapHandler::SetCurrentMap(cLuxMap* apMap, bool abRunScript, bool abFirstTime, const tString& asPlayerPos)
{
	if(mpCurrentMap == apMap) return;

	//////////////////////////////////
	//Unload stuff from previous map
    if(mpCurrentMap)
	{
		mpCurrentMap->OnLeave(abRunScript);
		
		//Leave callback for modules
		gpBase->RunModuleMessage(eLuxUpdateableMessage_DestroyWorldEntities, mpCurrentMap);
		gpBase->RunModuleMessage(eLuxUpdateableMessage_OnMapLeave, mpCurrentMap);
	}

	mpCurrentMap = apMap;

	//////////////////////////////////
	//Setup stuff for previous map
	if(mpCurrentMap)
	{
		//Enter callback for modules
#if defined(HPL2_PS3)
		PS3Mark("map: create world entities");
#endif
		gpBase->RunModuleMessage(eLuxUpdateableMessage_CreateWorldEntities, mpCurrentMap);
#if defined(HPL2_PS3)
		PS3Mark("map: modules OnMapEnter");
#endif
		gpBase->RunModuleMessage(eLuxUpdateableMessage_OnMapEnter, mpCurrentMap);

		//Set the player position
#if defined(HPL2_PS3)
		PS3Mark("map: place player");
#endif
		mpCurrentMap->PlacePlayerAtStartPos(asPlayerPos);

		//Create an automatic checkpoint
#if defined(HPL2_PS3)
		PS3Mark("map: auto checkpoint");
#endif
		mpCurrentMap->SetCheckPoint("_auto", asPlayerPos, "");
		
		//Map enter callback
#if defined(HPL2_PS3)
		PS3Mark("map: OnEnter");
#endif
		mpCurrentMap->OnEnter(abRunScript, abFirstTime);
#if defined(HPL2_PS3)
		if(abRunScript && abFirstTime) PS3SettlePhysics(mpCurrentMap);
		if(abRunScript) PS3UploadPendingGeometry();
#endif

		//Set this as world in viewport
#if defined(HPL2_PS3)
		PS3Mark("map: set viewport world");
#endif
		mpViewport->SetWorld(mpCurrentMap->GetWorld());

		mRenderCallback.mpPhysicsWorld = mpCurrentMap->GetPhysicsWorld();
		mRenderCallback.mpLowLevelGfx = gpBase->mpEngine->GetGraphics()->GetLowLevel();
#if defined(HPL2_PS3)
		PS3Mark("map: entered");
#endif

#if defined(HPL2_VITA_DEBUG_DIAGNOSTICS)
		LuxLogVitaFirstMapMemory();
#endif
	}
	else
	{
		//If no map, set NULL as world
		mpViewport->SetWorld(NULL);
	}
}

//-----------------------------------------------------------------------

void cLuxMapHandler::PauseSoundsAndMusic()
{
	if(mbPausedSoundsAndMusic) return;

	cSound *pSound = gpBase->mpEngine->GetSound();
	pSound->GetSoundHandler()->PauseAll(eSoundEntryType_All);
	pSound->GetMusicHandler()->Pause();
	mbPausedSoundsAndMusic = true;
}

void cLuxMapHandler::ResumeSoundsAndMusic()
{
	if(mbPausedSoundsAndMusic)
	{
		cSound *pSound = gpBase->mpEngine->GetSound();
		pSound->GetSoundHandler()->ResumeAll(eSoundEntryType_All);
		pSound->GetMusicHandler()->Resume();
		mbPausedSoundsAndMusic = false;
	}
}

//-----------------------------------------------------------------------

void cLuxMapHandler::ClearSaveMapCollection()
{
#if defined(HPL2_PS3)
	gpBase->mpSaveHandler->FlushPendingSaves();
#endif
	mpSavedGameMutex->Lock();
		mpSavedGame->Reset();
	mpSavedGameMutex->Unlock();
}

//-----------------------------------------------------------------------

void cLuxMapHandler::SetSavedMapCollection(cLuxSavedGameMapCollection *apMaps)
{
#if defined(HPL2_PS3)
	gpBase->mpSaveHandler->FlushPendingSaves();
#endif
	mpSavedGameMutex->Lock();
	{
		hplDelete(mpSavedGame);

		mpSavedGame = apMaps;
	}
	mpSavedGameMutex->Unlock();
}

//-----------------------------------------------------------------------

void cLuxMapHandler::AppLostInputFocus()
{
	PauseSoundsAndMusic();
}

//-----------------------------------------------------------------------

void cLuxMapHandler::AppGotInputFocus()
{
	ResumeSoundsAndMusic();
}

//-----------------------------------------------------------------------

//////////////////////////////////////////////////////////////////////////
// PRIVATE METHODS
//////////////////////////////////////////////////////////////////////////

//-----------------------------------------------------------------------

void cLuxMapHandler::LoadMainConfig()
{
#if defined(HPL2_VITA) || defined(HPL2_FORWARD_RENDERER)
	// Never trust a copied/stale desktop config to enable the legacy multi-pass
	// chain. VitaForward consumes gameplay state through bounded native targets.
	mpPostEffect_Bloom->SetDisabled(true);
	mpPostEffect_ImageTrail->SetDisabled(true);
	mpPostEffect_Sepia->SetDisabled(true);
	mpPostEffect_RadialBlur->SetDisabled(true);
#if defined(HPL2_PS3)
	// The renderer has its own bloom. The other key is always off here.
	gbPS3EffectsChosen = gpBase->mpMainConfig->GetBool("Graphics", "PS3EffectsChosen", false);
	PS3SetEffect(ePS3Effect_AntiAliasing, gpBase->mpMainConfig->GetInt("Graphics", "PS3AntiAliasing", 2));
	PS3SetEffect(ePS3Effect_Shading, gpBase->mpMainConfig->GetInt("Graphics", "PS3Shading", 2));
	PS3SetEffect(ePS3Effect_Bloom, gpBase->mpMainConfig->GetInt("Graphics", "PS3BloomLevel",
		gpBase->mpMainConfig->GetBool("Graphics", "PS3Bloom", true) ? 2 : 0));
#endif
#else
	mpPostEffect_Bloom->SetDisabled(gpBase->mpMainConfig->GetBool("Graphics", "PostEffectBloom", true)==false);
	mpPostEffect_ImageTrail->SetDisabled(gpBase->mpMainConfig->GetBool("Graphics", "PostEffectImageTrail", true)==false);
	mpPostEffect_Sepia->SetDisabled(gpBase->mpMainConfig->GetBool("Graphics", "PostEffectSepia", true)==false);
	mpPostEffect_RadialBlur->SetDisabled(gpBase->mpMainConfig->GetBool("Graphics", "PostEffectRadialBlur", true)==false);
#endif

	cRenderSettings *pRenderSettings = mpViewport->GetRenderSettings();
	pRenderSettings->mbUseEdgeSmooth = gpBase->mpConfigHandler->mbEdgeSmooth; //This is saved in config handler!
}

void cLuxMapHandler::SaveMainConfig()
{
#if defined(HPL2_VITA) || defined(HPL2_FORWARD_RENDERER)
	gpBase->mpMainConfig->SetBool("Graphics", "PostEffectBloom", false);
	gpBase->mpMainConfig->SetBool("Graphics", "PostEffectImageTrail", false);
	gpBase->mpMainConfig->SetBool("Graphics", "PostEffectSepia", false);
	gpBase->mpMainConfig->SetBool("Graphics", "PostEffectRadialBlur", false);
#if defined(HPL2_PS3)
	gpBase->mpMainConfig->SetBool("Graphics", "PS3EffectsChosen", gbPS3EffectsChosen);
	gpBase->mpMainConfig->SetInt("Graphics", "PS3AntiAliasing", gvPS3Effects[ePS3Effect_AntiAliasing]);
	gpBase->mpMainConfig->SetInt("Graphics", "PS3Shading", gvPS3Effects[ePS3Effect_Shading]);
	gpBase->mpMainConfig->SetInt("Graphics", "PS3BloomLevel", gvPS3Effects[ePS3Effect_Bloom]);
#endif
#else
	gpBase->mpMainConfig->SetBool("Graphics", "PostEffectBloom", mpPostEffect_Bloom->IsDisabled()==false);
	gpBase->mpMainConfig->SetBool("Graphics", "PostEffectImageTrail", mpPostEffect_ImageTrail->IsDisabled()==false);
	gpBase->mpMainConfig->SetBool("Graphics", "PostEffectSepia", mpPostEffect_Sepia->IsDisabled()==false);
	gpBase->mpMainConfig->SetBool("Graphics", "PostEffectRadialBlur", mpPostEffect_RadialBlur->IsDisabled()==false);
#endif
}

//-----------------------------------------------------------------------

tString cLuxMapHandler::FileToMapName(const tString& asFile)
{
	return cString::ToLowerCase(cString::GetFileName(cString::SetFileExt(asFile, "")));
}

//-----------------------------------------------------------------------

void cLuxMapHandler::SetShowCommentary(bool abX)
{
	mbShowCommentary = abX;

	if(mbShowCommentary==false)
	{
		gpBase->mpEffectHandler->GetPlayCommentary()->Stop();
	}
}

//-----------------------------------------------------------------------

void cLuxMapHandler::CheckMapChange(float afTimeStep)
{
	if(mMapChangeData.mbActive==false) return;
	if(gpBase->mpEffectHandler->GetFade()->IsFading()) return;

	///////////////////////////////////////
	// Setup variables
    float fTimeTaken =0;

	///////////////////////////////////////
	// Fade out and disable player
	mMapChangeData.mbActive = false;
	gpBase->mpEffectHandler->GetFade()->FadeIn(2.0f);
	gpBase->mpPlayer->SetActive(true);

#if defined(HPL2_PS3)
	gpBase->mpSaveHandler->FlushPendingSaves();
#endif
	///////////////////////////////////////
	// Write pending savegame queries
	cLuxSaveHandlerThreadClass* pThreadClass = gpBase->mpSaveHandler->GetThreadClass();
	if(pThreadClass->IsRunning())
		pThreadClass->ProcessPendingSaves();

	//////////////////////////////////
	//Clean up
	// Must do this before OnEnter!
	gpBase->mpHelpFuncs->CleanupData();

	///////////////////////
	// Load map
	tString sNewMapName = FileToMapName(mMapChangeData.msMapFile);
	if(mpCurrentMap->GetName() != sNewMapName)
	{
		mpSavedGameMutex->Lock();
#if defined(HPL2_PS3)
		gpBase->mpSaveHandler->SetPS3BackgroundAllowed(false);
#endif

		//////////////////////
		// Run onleave before saving!
		mpCurrentMap->RunScript("OnLeave()");//since script is not run in SetCurrenMap

		///////////////////////////////////////
		// Draw loading screen
		unsigned long lLoadStartTime = cPlatform::GetApplicationTime();
		gpBase->mpLoadScreenHandler->DrawGameScreen();

		//////////////////////
		// Save old map
		mpSavedGame->SaveMap(mpCurrentMap);

		//////////////////////
		// Fadeout sounds and disable stop (meaning they will fade even when sound entities are destroyed)
		gpBase->mpEngine->GetSound()->GetSoundHandler()->FadeOutAll(eSoundEntryType_World, 0.5f, true);

		cLuxMap *pLastMap = mpCurrentMap;
		const tString sOldMapName = pLastMap ? pLastMap->GetName() : "";
		const bool bFirstTime = mpSavedGame->MapExists(sNewMapName)==false;

#if defined(HPL2_VITA) || defined(HPL2_FORWARD_RENDERER)
		{
			// A second full map does not fit beside the current world and its cached
			// models on Vita. The old state is already saved above, so release it and
			// the inexpensive particle/sound caches before allocating the new map.
			// Keep one outer retirement scope around all of those managers. The map's
			// narrower destructor scope nests without another GXM finish.
			cLowLevelGraphicsResourceRetirementScope retirementScope(
				gpBase->mpEngine->GetGraphics()->GetLowLevel());
			DestroyDataCache();
			if(pLastMap)
			{
				DestroyMap(pLastMap, false);
				pLastMap = NULL;
			}
			gpBase->mpEngine->GetResources()->GetParticleManager()->DestroyUnused(0);
			gpBase->mpEngine->GetResources()->GetSoundManager()->DestroyUnused(0);
		}
#endif

		//////////////////////
		// Load new map
		cLuxMap *pMap = LoadMap(mMapChangeData.msMapFile,true);
		if(pMap == NULL)
		{
			Error("Could not load map '%s'!\n", mMapChangeData.msMapFile.c_str());
			mpSavedGameMutex->Unlock();
#if defined(HPL2_PS3)
			gpBase->mpSaveHandler->SetPS3BackgroundAllowed(true);
#endif
			return;
		}

		if(sOldMapName.empty()==false)
		{
			if (sOldMapName == "08_cellar_maze" && pMap->GetName() == "09_back_hall")
			{
				gpBase->mpAchievementHandler->UnlockAchievement(eLuxAchievement_EscapeArtist);
			}

			if (sOldMapName == "14_elevator" && pMap->GetName() == "15_prison_south")
			{
				gpBase->mpAchievementHandler->UnlockAchievement(eLuxAchievement_Descendant);
			}

			//////////////
			// HARDMODE
			if (gpBase->mbHardMode &&
				sOldMapName == "27_torture_chancel_redux" && pMap->GetName() == "28_inner_sanctum")
			{
				gpBase->mpPlayer->AddSanity(100.f, true);
			}
		}

		//////////////////////
		// Set new and destroy old
		SetCurrentMap(pMap, false, bFirstTime, mMapChangeData.msStartPos);
#if !defined(HPL2_VITA) && !defined(HPL2_FORWARD_RENDERER)
		DestroyMap(pLastMap, false);
#endif

		//////////////////////
		// Load new map data
		mpSavedGame->LoadMap(mpCurrentMap);

		//////////////////////
		// Run enter script! (otherwise a save in oneter will not be correct!)
#if defined(HPL2_PS3)
		PS3Mark("map: script OnStart");
#endif
		if(bFirstTime) mpCurrentMap->RunScript("OnStart()");
#if defined(HPL2_PS3)
		PS3Mark("map: script OnEnter");
#endif
		mpCurrentMap->RunScript("OnEnter()");
#if defined(HPL2_PS3)
		PS3SettlePhysics(mpCurrentMap);
		PS3UploadPendingGeometry();
		gpBase->mpSaveHandler->SetPS3BackgroundAllowed(true);
#endif


		mpSavedGameMutex->Unlock();

		//////////////////////////////////
		//Check if any more load time needed
		fTimeTaken = (float)(cPlatform::GetApplicationTime() - lLoadStartTime)/1000.0f;
		
		ProgLog(eLuxProgressLogLevel_High, "Entering map "+ mpCurrentMap->GetName());
	}
	///////////////////////
	// Map already loaded.
	else
	{
		mpCurrentMap->PlacePlayerAtStartPos(mMapChangeData.msStartPos);
	}

	//////////////////////////////////
	// Check if text should be left on a bit longer
	if(fTimeTaken>0)
	{
		gpBase->mpLoadScreenHandler->GameScreenLoadDone(mMapChangeData.msSound, fTimeTaken);
	}
	else
	{
		//Play finished sound
		gpBase->mpHelpFuncs->PlayGuiSoundData(mMapChangeData.msSound, eSoundEntryType_Gui);

	}
}

//-----------------------------------------------------------------------
