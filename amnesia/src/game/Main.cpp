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

#include "LuxBase.h"
#include "LuxAppIcon.h"

#if defined(HPL2_VITA)
#include "LuxVitaClock.h"
#include "LuxVitaMemoryPolicy.h"

// Override Vita newlib's 128 MiB default before the runtime initializes.
extern "C"
{
	unsigned int _newlib_heap_size_user =
		LUX_VITA_NEWLIB_HEAP_SIZE_BYTES;
}
#endif

//---------------------------------------
#ifdef WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

//---------------------------------------

cLuxBase* gpBase = NULL;

//---------------------------------------

#if defined(HPL2_PS3)
#include <sys/process.h>
// Without this the main thread gets lv2's default 64 KB stack. Newton's
// broadphase alone puts ~115 KB on the stack, which overflowed and hung on a
// real PS3 (RPCS3 gives the main thread a bigger stack, so it ran there).
// 1 MB is the largest primary-thread stack lv2 allows.
SYS_PROCESS_PARAM(1001, 0x100000);
#endif

int hplMain(const tString &asCommandline)
{
#if defined(HPL2_VITA)
	// Apply the fixed hardware policy before resource indexing and renderer
	// creation. Real-hardware diagnostics showed the title otherwise remained
	// at 333/222/111/111 MHz, making the forward renderer display-queue bound.
	const cLuxVitaClockApplyResult vitaClockResult =
		LuxVitaApplyFixedClocks();
#endif

	// This must run before cLuxBase constructs SDL's video subsystem so native
	// Wayland creates the toplevel with the desktop-file application id.
	LuxConfigureApplicationIcon();

	//////////////////////////
	// Init BlackBox
	#ifdef WIN32
		HINSTANCE hBlackBoxLib = LoadLibrary( "BlackBox.dll" );
	#endif


	//////////////////////////
	// Game creation and exit
	gpBase = hplNew( cLuxBase, ());

	//Init and run if all okay
	const bool bInitSucceeded = gpBase->Init(asCommandline);
#if defined(HPL2_VITA)
	// InitApp has selected ux0:data/Amnesia/debug/hpl.log by this point.
	// Logging the saved startup result here keeps the clock request early while
	// making every setter return and immediate readback visible on hardware.
	LuxVitaLogClockApplyResult("startup", vitaClockResult);
#endif
	if(bInitSucceeded)
	{
		gpBase->Run();
		gpBase->Exit();
#if defined(HPL2_PS3)
		// Settings and saves are written by now. Tearing the whole engine down
		// on the console is slow and has ended in a restart instead of the
		// XMB; leave directly (atexit: SPUs stopped, RSX idle, process exit).
		Log("[ps3 quit] game exit; returning to the XMB\n");
		exit(0);
#endif
	}
	//Error occurred
	else
	{
		if(gpBase->msErrorMessage==_W(""))
			gpBase->msErrorMessage = _W("Error occured");
		// No message boxes on some targets: make sure the reason is logged.
		Error("Init failed: %s\n", cString::To8Char(gpBase->msErrorMessage).c_str());

		cPlatform::CreateMessageBox(_W("Error!"),gpBase->msErrorMessage.c_str());
		//No Exit, since it was not sure everything was created as it should.
	}

	hplDelete(gpBase);

	cMemoryManager::LogResults();

	//////////////////////////
	// Exit BlackBox
	#ifdef WIN32
			if(hBlackBoxLib) FreeLibrary(hBlackBoxLib);
	#endif

	return 0;
}
