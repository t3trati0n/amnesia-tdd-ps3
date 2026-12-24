/*
 * Copyright © 2026 HPL2-handyman contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef HPL_OPENAL_PS3_FILE_CACHE_H
#define HPL_OPENAL_PS3_FILE_CACHE_H

#if defined(HPL2_PS3)

#include <cstddef>
#include <string>

class cOAL_Stream;
class cOAL_Sample;

namespace hpl {

	/*
	 * PS3: reading a sound from the HDD, decoding it, and stopping a stream
	 * that is being refilled each stall the game thread for 50-300 ms. One
	 * worker thread does all three; the game thread only takes what is ready.
	 */
	/** Ask for a sound. Returns true once it can be taken (or failed). */
	bool PS3SoundStreamRequest(const std::string& asPath);
	bool PS3SoundSampleRequest(const std::string& asPath);
	/** Take it (the caller owns it), or NULL to load it directly. */
	cOAL_Stream* PS3SoundStreamTake(const std::string& asPath);
	cOAL_Sample* PS3SoundSampleTake(const std::string& asPath);

	/** Stop a source (-1 for none), then close a stream (or NULL). In order. */
	void PS3SoundRelease(int alSource, cOAL_Stream* apStream);
	/** Wait until the worker has nothing left to do (before closing OpenAL). */
	void PS3SoundWorkerDrain();
}

#endif
#endif
