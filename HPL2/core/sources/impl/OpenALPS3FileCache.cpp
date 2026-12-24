/*
 * Copyright © 2026 HPL2-handyman contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#if defined(HPL2_PS3)

#include "impl/OpenALPS3FileCache.h"
#include "pthread_extern_c.h"
#include "system/String.h"
#include "impl/OpenALSoundData.h"

#include <sys/thread.h>
#include <deque>
#include <map>

namespace hpl {

	enum { kState_Pending, kState_Ready, kState_Failed };

	struct cPS3SoundJob
	{
		int mlState;
		cOAL_Stream *mpStream;
		cOAL_Sample *mpSample;
		unsigned long mlRequest;
	};
	typedef std::map<std::string, cPS3SoundJob> tJobMap;

	// A source to stop, then a stream to close. Either may be missing.
	struct cPS3SoundRelease
	{
		int mlSource;
		cOAL_Stream *mpStream;
	};

	static pthread_mutex_t gMutex = PTHREAD_MUTEX_INITIALIZER;
	static pthread_cond_t gCond = PTHREAD_COND_INITIALIZER;
	static pthread_cond_t gIdleCond = PTHREAD_COND_INITIALIZER;
	static bool gbThreadStarted = false;
	static bool gbBusy = false;
	static unsigned long glUseClock = 0;
	static tJobMap gStreams, gSamples;
	static std::deque<std::string> gStreamQueue, gSampleQueue;
	static std::deque<cPS3SoundRelease> gReleaseQueue;
	// Opened streams nobody came back for (the sound was stopped meanwhile).
	static const size_t kMaxWaitingStreams = 8;

	static void* WorkerMain(void*)
	{
		// After the game thread (1001) and the stream updater (1100).
		sys_ppu_thread_t self;
		sysThreadGetId(&self);
		sysThreadSetPriority(self, 1200);

		// Samples being decoded on the SPUs. A few at once keep them busy while
		// a map loads.
		std::deque<std::pair<std::string, cOAL_Sample*> > decoding;
		static const size_t kMaxDecoding = 3;

		pthread_mutex_lock(&gMutex);
		for(;;)
		{
			if(decoding.empty() == false && gReleaseQueue.empty() && gStreamQueue.empty() &&
				(gSampleQueue.empty() || decoding.size() >= kMaxDecoding))
			{
				const std::pair<std::string, cOAL_Sample*> done = decoding.front();
				decoding.pop_front();
				pthread_mutex_unlock(&gMutex);
				OAL_Sample_FinishLoad(done.second);
				pthread_mutex_lock(&gMutex);
				cPS3SoundJob& job = gSamples[done.first];
				job.mpSample = done.second;
				job.mlState = kState_Ready;
				continue;
			}
			while(gReleaseQueue.empty() && gStreamQueue.empty() && gSampleQueue.empty())
			{
				gbBusy = false;
				pthread_cond_broadcast(&gIdleCond);
				pthread_cond_wait(&gCond, &gMutex);
			}
			gbBusy = true;

			if(gReleaseQueue.empty() == false)
			{
				const cPS3SoundRelease release = gReleaseQueue.front();
				gReleaseQueue.pop_front();
				pthread_mutex_unlock(&gMutex);
				if(release.mlSource >= 0) OAL_Source_Stop(release.mlSource);
				if(release.mpStream) OAL_Stream_Unload(release.mpStream);
				pthread_mutex_lock(&gMutex);
				continue;
			}

			const bool bStream = gStreamQueue.empty() == false;
			std::deque<std::string>& queue = bStream ? gStreamQueue : gSampleQueue;
			const std::string sPath = queue.front();
			queue.pop_front();
			pthread_mutex_unlock(&gMutex);

			cOAL_Stream *pStream = NULL;
			cOAL_Sample *pSample = NULL;
			if(bStream) pStream = OAL_Stream_Load(cString::To16Char(sPath).c_str());
			else pSample = OAL_Sample_Load(cString::To16Char(sPath).c_str());

			pthread_mutex_lock(&gMutex);
			if(pSample)
			{
				decoding.push_back(std::make_pair(sPath, pSample));
				continue;
			}
			cPS3SoundJob& job = (bStream ? gStreams : gSamples)[sPath];
			job.mpStream = pStream;
			job.mpSample = pSample;
			job.mlState = (pStream || pSample) ? kState_Ready : kState_Failed;
		}
		return NULL;
	}

	// Called with gMutex held.
	static bool StartWorkerLocked()
	{
		if(!gbThreadStarted)
		{
			pthread_t thread;
			gbThreadStarted = pthread_create(&thread, NULL, WorkerMain, NULL) == 0;
		}
		return gbThreadStarted;
	}

	static bool Request(tJobMap& aJobs, std::deque<std::string>& aQueue,
		const std::string& asPath)
	{
		pthread_mutex_lock(&gMutex);
		if(!StartWorkerLocked())
		{
			pthread_mutex_unlock(&gMutex);
			return true; // no worker: let the caller load it itself
		}
		tJobMap::iterator it = aJobs.find(asPath);
		if(it != aJobs.end())
		{
			const bool bDone = it->second.mlState != kState_Pending;
			pthread_mutex_unlock(&gMutex);
			return bDone;
		}
		if(&aJobs == &gStreams && aJobs.size() >= kMaxWaitingStreams)
		{
			tJobMap::iterator oldest = aJobs.end();
			for(it = aJobs.begin(); it != aJobs.end(); ++it)
				if(it->second.mlState != kState_Pending &&
					(oldest == aJobs.end() || it->second.mlRequest < oldest->second.mlRequest))
					oldest = it;
			if(oldest != aJobs.end())
			{
				const cPS3SoundRelease release = { -1, oldest->second.mpStream };
				if(release.mpStream) gReleaseQueue.push_back(release);
				aJobs.erase(oldest);
			}
		}
		const cPS3SoundJob job = { kState_Pending, NULL, NULL, ++glUseClock };
		aJobs[asPath] = job;
		aQueue.push_back(asPath);
		pthread_cond_signal(&gCond);
		pthread_mutex_unlock(&gMutex);
		return false;
	}

	static cPS3SoundJob Take(tJobMap& aJobs, const std::string& asPath)
	{
		cPS3SoundJob job = { kState_Failed, NULL, NULL, 0 };
		pthread_mutex_lock(&gMutex);
		tJobMap::iterator it = aJobs.find(asPath);
		if(it != aJobs.end() && it->second.mlState != kState_Pending)
		{
			job = it->second;
			aJobs.erase(it);
		}
		pthread_mutex_unlock(&gMutex);
		return job;
	}

	bool PS3SoundStreamRequest(const std::string& asPath) { return Request(gStreams, gStreamQueue, asPath); }
	bool PS3SoundSampleRequest(const std::string& asPath) { return Request(gSamples, gSampleQueue, asPath); }
	cOAL_Stream* PS3SoundStreamTake(const std::string& asPath) { return Take(gStreams, asPath).mpStream; }
	cOAL_Sample* PS3SoundSampleTake(const std::string& asPath) { return Take(gSamples, asPath).mpSample; }

	void PS3SoundRelease(int alSource, cOAL_Stream* apStream)
	{
		pthread_mutex_lock(&gMutex);
		if(StartWorkerLocked())
		{
			const cPS3SoundRelease release = { alSource, apStream };
			gReleaseQueue.push_back(release);
			gbBusy = true;
			pthread_cond_signal(&gCond);
			pthread_mutex_unlock(&gMutex);
			return;
		}
		pthread_mutex_unlock(&gMutex);
		if(alSource >= 0) OAL_Source_Stop(alSource);
		if(apStream) OAL_Stream_Unload(apStream);
	}

	void PS3SoundWorkerDrain()
	{
		pthread_mutex_lock(&gMutex);
		while(gbThreadStarted && (gbBusy || !gReleaseQueue.empty() ||
			!gStreamQueue.empty() || !gSampleQueue.empty()))
			pthread_cond_wait(&gIdleCond, &gMutex);
		pthread_mutex_unlock(&gMutex);
	}
}

#endif
