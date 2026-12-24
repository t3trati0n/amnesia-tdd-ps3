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

#ifndef HPL_SOUND_MANAGER_H
#define HPL_SOUND_MANAGER_H

#include "resources/ResourceManager.h"

namespace hpl {

	class cSound;
	class cResources;
	class iSoundData;

	typedef std::list<iSoundData*> tSoundDataList;
	typedef tSoundDataList::iterator tSoundDataListIt;

	class cSoundManager : public iResourceManager
	{
	public:
		cSoundManager(cSound* apSound,cResources *apResources);
		~cSoundManager();

		iSoundData* CreateSoundData(const tString& asName, bool abStream, bool abLoopStream=false);

		/** Resolve the exact sound file selected by playback. Extensionless names
		 * follow the low-level backend's supported-format order. */
		bool ResolveSoundPath(const tString& asName, tWString& asFilePath,
			tString* apResolvedName=NULL);
#if defined(HPL2_PS3)
		/** True when the sound can start without touching the HDD on this
		 * thread: a loaded sample or an opened stream. Otherwise queues it
		 * on the sound worker thread. */
		bool PS3SoundReadyToPlay(const tString& asName, bool abStream);
		/** While on, preloading a sound entity queues its samples on the worker
		 * thread instead of loading them at once. Off during map loads. */
		void SetPS3PreloadInBackground(bool abX){ mbPS3Background = abX; }
		bool GetPS3PreloadInBackground(){ return mbPS3Background; }
		/** Turns samples the worker finished into resources. Once per frame. */
		void PS3CollectSamples();
		// Waits for the sounds a map asked for while it loaded.
		void PS3FinishPreload();
#endif

		void Destroy(iResourceBase* apResource);
		void Unload(iResourceBase* apResource);

		void DestroyAll();

	private:
		cSound* mpSound;
		cResources *mpResources;

		tStringList mlstFileFormats;

		tSoundDataList mlstStreamData;
#if defined(HPL2_PS3)
		struct cPS3Sample { tString msName; tWString msPath; };
		std::list<cPS3Sample> mlstPS3Samples; // asked for, not collected yet
		bool mbPS3Background;
#endif

		iSoundData *FindSampleData(const tString &asName, tWString &asFilePath);
		void FindStreamPath(const tString &asName, tWString &asFilePath);

	};

};
#endif // HPL_SOUND_MANAGER_H
