/*
 * Copyright © 2026 contributors to the Amnesia PS3 port.
 *
 * This file is part of HPL2 and is distributed under the GNU General Public
 * License, version 3 or later.
 */
#ifndef HPL_PS3_NATIVE_INPUT_H
#define HPL_PS3_NATIVE_INPUT_H

#if defined(HPL2_PS3)
#include <list>
#include "impl/SDLCompat.h"

namespace hpl {
	// Reads the pad and mouse and appends SDL mouse/keyboard events.
	void PS3InputPoll(std::list<SDL_Event>& alstEvents, int alScreenW, int alScreenH);
	// Relative mouse motion since the last call (for looking around).
	void PS3InputTakeRelative(int& alX, int& alY);
}
#endif

#endif
