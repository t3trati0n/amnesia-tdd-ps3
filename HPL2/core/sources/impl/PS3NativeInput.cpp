/*
 * Copyright © 2026 contributors to the Amnesia PS3 port.
 *
 * This file is part of HPL2 and is distributed under the GNU General Public
 * License, version 3 or later.
 */

// PS3 input: DualShock 3 (ioPad) and USB mouse (ioMouse), turned into the SDL
// mouse and keyboard events the engine already understands. SDL's PSL1GHT
// video driver is not used (the RSX backend owns the display), so SDL never
// produces mouse or keyboard events of its own on this platform.
//
// Pad layout (menus and game):
//   left stick   cursor in menus, W/A/S/D in game
//   right stick  look (relative mouse) and cursor
//   Cross        left mouse button (use / click)
//   Circle       right mouse button
//   Square       Space (jump)          Triangle  Tab (inventory)
//   L1           Q (lean left)         R1        E (lean right)
//   L2           Left Ctrl (crouch)    R2        Left Shift (run)
//   L3           F (lantern)           Select    J (journal)
//   Start        Escape (menu)
//   D-pad up/down  mouse wheel         D-pad left/right  Q/E

#if defined(HPL2_PS3)

#include <list>
#include <stdio.h>
#include <string.h>
#include <io/pad.h>
#include <io/mouse.h>
#include "impl/SDLCompat.h"

#include "impl/PS3NativeInput.h"

namespace hpl {

	void Log(const char* fmt,...);
	int PS3ConfigNumber(const char* apFile, int alDefault);
	int PS3AutotestSeconds();
	unsigned long long PS3ProfNow();

	namespace {
		bool gbInitDone = false;
		bool gbMouseOk = false;
		padData gLastPad;
		bool gbHavePad = false;
		float gfCursorX = -1.0f, gfCursorY = -1.0f;
		int glRelX = 0, glRelY = 0;
		unsigned int glMouseButtons = 0;

		struct cKeyMap { int mlBit; SDL_Keycode mKey; };

		// Buttons as bits: 0-7 first byte (LEFT..SELECT), 8-15 second byte
		// (SQUARE..L2) of the padData bitfields.
		enum {
			kBtnLeft, kBtnDown, kBtnRight, kBtnUp, kBtnStart, kBtnR3, kBtnL3, kBtnSelect,
			kBtnSquare, kBtnCross, kBtnCircle, kBtnTriangle, kBtnR1, kBtnL1, kBtnR2, kBtnL2
		};

		unsigned int PadButtons(const padData& d)
		{
			unsigned int b = 0;
			b |= d.BTN_LEFT << kBtnLeft;     b |= d.BTN_DOWN << kBtnDown;
			b |= d.BTN_RIGHT << kBtnRight;   b |= d.BTN_UP << kBtnUp;
			b |= d.BTN_START << kBtnStart;   b |= d.BTN_R3 << kBtnR3;
			b |= d.BTN_L3 << kBtnL3;         b |= d.BTN_SELECT << kBtnSelect;
			b |= d.BTN_SQUARE << kBtnSquare; b |= d.BTN_CROSS << kBtnCross;
			b |= d.BTN_CIRCLE << kBtnCircle; b |= d.BTN_TRIANGLE << kBtnTriangle;
			b |= d.BTN_R1 << kBtnR1;         b |= d.BTN_L1 << kBtnL1;
			b |= d.BTN_R2 << kBtnR2;         b |= d.BTN_L2 << kBtnL2;
			return b;
		}

		const cKeyMap kvButtonKeys[] = {
			{ kBtnSquare, SDLK_SPACE }, { kBtnTriangle, SDLK_TAB },
			{ kBtnL1, SDLK_q }, { kBtnR1, SDLK_e },
			{ kBtnLeft, SDLK_q }, { kBtnRight, SDLK_e },
			{ kBtnL2, SDLK_LCTRL }, { kBtnR2, SDLK_LSHIFT },
			{ kBtnL3, SDLK_f }, { kBtnSelect, SDLK_j }, { kBtnStart, SDLK_ESCAPE },
		};

		// Stick deflection outside the dead zone, -1..1.
		float Axis(unsigned int alRaw)
		{
			float f = ((float)alRaw - 128.0f) / 127.0f;
			const float kDead = 0.20f;
			if(f > -kDead && f < kDead) return 0.0f;
			if(f > 1.0f) f = 1.0f;
			if(f < -1.0f) f = -1.0f;
			return f > 0 ? (f - kDead) / (1.0f - kDead) : (f + kDead) / (1.0f - kDead);
		}

		unsigned int glPlaySeed = 0;
		unsigned int PlayRandom(unsigned int alBelow)
		{
			glPlaySeed = glPlaySeed * 1103515245u + 12345u;
			return (glPlaySeed >> 16) % alBelow;
		}

		// Automatic test, play.cfg: a seed. Plays with a made-up pad: walks,
		// looks around, grabs, crouches, uses the lantern, inventory and
		// journal. Never Start: the menu can load, delete and quit.
		bool PlayPad(padData& aPad)
		{
			static const int lSeed = PS3AutotestSeconds() > 0 ? PS3ConfigNumber("play.cfg", 0) : 0;
			if(lSeed <= 0) return false;
			if(glPlaySeed == 0) glPlaySeed = (unsigned int)lSeed;
			static unsigned long long lNextStick = 0, lNextButton = 0, lRelease = 0;
			static int lWhat = -1, lOpen = -1;
			static unsigned int vStick[4] = { 128, 128, 128, 128 };
			const unsigned long long lNow = PS3ProfNow();
			if(lNow >= lNextStick)
			{
				lNextStick = lNow + 300000 + PlayRandom(2200) * 1000ull;
				vStick[0] = PlayRandom(3) == 0 ? PlayRandom(256) : 128;
				vStick[1] = PlayRandom(5) == 0 ? PlayRandom(256) : 0;	// mostly forward
				vStick[2] = PlayRandom(4) == 0 ? 128 : 40 + PlayRandom(176);
				vStick[3] = PlayRandom(2) == 0 ? 128 : 88 + PlayRandom(80);
			}
			if(lWhat < 0 && lNow >= lNextButton)
			{
				static const char* const vNames[] = { "grab", "lantern", "inventory", "journal", "crouch", "run", "jump", "throw" };
				lWhat = lOpen >= 0 ? lOpen : (PlayRandom(2) == 0 ? 0 : (int)PlayRandom(8));
				Log("[ps3 play] %s%s\n", vNames[lWhat], lOpen >= 0 ? " closed" : "");
				if(lOpen >= 0) lOpen = -1;
				else if(lWhat == 2 || lWhat == 3) lOpen = lWhat;
				lRelease = lNow + ((lWhat == 0 || lWhat == 5) ? 600000 + PlayRandom(2000) * 1000ull : 150000);
			}
			if(lWhat >= 0 && lNow >= lRelease)
			{
				lWhat = -1;
				lNextButton = lNow + 500000 + PlayRandom(2500) * 1000ull;
			}
			memset(&aPad, 0, sizeof(aPad));
			aPad.ANA_L_H = vStick[0]; aPad.ANA_L_V = vStick[1];
			aPad.ANA_R_H = vStick[2]; aPad.ANA_R_V = vStick[3];
			switch(lWhat)
			{
			case 0: aPad.BTN_CROSS = 1; break;
			case 1: aPad.BTN_L3 = 1; break;
			case 2: aPad.BTN_TRIANGLE = 1; break;
			case 3: aPad.BTN_SELECT = 1; break;
			case 4: aPad.BTN_L2 = 1; break;
			case 5: aPad.BTN_R2 = 1; break;
			case 6: aPad.BTN_SQUARE = 1; break;
			case 7: aPad.BTN_CIRCLE = 1; break;
			}
			return true;
		}

		void PushKey(std::list<SDL_Event>& alstEvents, SDL_Keycode aKey, bool abDown)
		{
			SDL_Event e;
			memset(&e, 0, sizeof(e));
			e.type = abDown ? SDL_KEYDOWN : SDL_KEYUP;
			e.key.state = abDown ? SDL_PRESSED : SDL_RELEASED;
			e.key.keysym.sym = aKey;
			e.key.keysym.scancode = SDL_GetScancodeFromKey(aKey);
			alstEvents.push_back(e);
		}

		void PushButton(std::list<SDL_Event>& alstEvents, int alButton, bool abDown, int x, int y)
		{
			SDL_Event e;
			memset(&e, 0, sizeof(e));
			e.type = abDown ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
			e.button.button = (Uint8)alButton;
			e.button.state = abDown ? SDL_PRESSED : SDL_RELEASED;
			e.button.clicks = 1;
			e.button.x = x;
			e.button.y = y;
			alstEvents.push_back(e);
		}

		void PushWheel(std::list<SDL_Event>& alstEvents, int alY)
		{
			SDL_Event e;
			memset(&e, 0, sizeof(e));
			e.type = SDL_MOUSEWHEEL;
			e.wheel.y = alY;
			alstEvents.push_back(e);
		}
	}

	void PS3InputPoll(std::list<SDL_Event>& alstEvents, int alScreenW, int alScreenH)
	{
		if(gbInitDone == false)
		{
			gbInitDone = true;
			ioPadInit(7);
			gbMouseOk = ioMouseInit(2) == 0;
			memset(&gLastPad, 0, sizeof(gLastPad));
		}
		if(alScreenW <= 0 || alScreenH <= 0) return;
		if(gfCursorX < 0) { gfCursorX = alScreenW * 0.5f; gfCursorY = alScreenH * 0.5f; }

		const float fOldX = gfCursorX, fOldY = gfCursorY;
		float fRelX = 0, fRelY = 0;
		unsigned int lMouseButtons = 0;

		/////////////////////////////
		// Pad (first connected port)
		padInfo info;
		unsigned int lPrevButtons = gbHavePad ? PadButtons(gLastPad) : 0;
		unsigned int lButtons = lPrevButtons;
		if(ioPadGetInfo(&info) == 0)
		{
			for(int port = 0; port < 7; ++port)
			{
				if(info.status[port] == 0) continue;
				padData data;
				// len 0 means "no change since the last read": keep the old state.
				if(ioPadGetData(port, &data) == 0 && data.len > 0)
				{
					gLastPad = data;
					gbHavePad = true;
				}
				break;
			}
		}
		if(PlayPad(gLastPad)) gbHavePad = true;
		if(gbHavePad)
		{
			lButtons = PadButtons(gLastPad);
			const float lx = Axis(gLastPad.ANA_L_H), ly = Axis(gLastPad.ANA_L_V);
			const float rx = Axis(gLastPad.ANA_R_H), ry = Axis(gLastPad.ANA_R_V);

			// Left stick: cursor (absolute only) and W/A/S/D.
			const float kCursorSpeed = alScreenH * 0.02f;
			gfCursorX += lx * kCursorSpeed;
			gfCursorY += ly * kCursorSpeed;
			static bool vWasd[4] = { false, false, false, false };
			const bool vNow[4] = { ly < -0.3f, lx < -0.3f, ly > 0.3f, lx > 0.3f };
			const SDL_Keycode vKeys[4] = { SDLK_w, SDLK_a, SDLK_s, SDLK_d };
			for(int i = 0; i < 4; ++i)
				if(vNow[i] != vWasd[i]) { PushKey(alstEvents, vKeys[i], vNow[i]); vWasd[i] = vNow[i]; }

			// Right stick: look, and the cursor too.
			const float kLookSpeed = 14.0f;
			fRelX += rx * kLookSpeed;
			fRelY += ry * kLookSpeed;

			// Face and shoulder buttons.
			const unsigned int lChanged = lButtons ^ lPrevButtons;
			if(lChanged & (1u << kBtnCross))
				lMouseButtons |= 0; // handled below with the mouse state
			for(size_t i = 0; i < sizeof(kvButtonKeys) / sizeof(kvButtonKeys[0]); ++i)
			{
				const unsigned int bit = 1u << kvButtonKeys[i].mlBit;
				if(lChanged & bit) PushKey(alstEvents, kvButtonKeys[i].mKey, (lButtons & bit) != 0);
			}
			if((lChanged & (1u << kBtnUp)) && (lButtons & (1u << kBtnUp))) PushWheel(alstEvents, 1);
			if((lChanged & (1u << kBtnDown)) && (lButtons & (1u << kBtnDown))) PushWheel(alstEvents, -1);
			if(lButtons & (1u << kBtnCross)) lMouseButtons |= 1;
			if(lButtons & (1u << kBtnCircle)) lMouseButtons |= 4;
		}

#if defined(HPL2_PS3_FRAME_DUMPS)
		// Test build: click.txt has "<number> <x> <y> <1 = click, 2 = Esc>",
		// the place in thousandths of the screen. A new number does it.
		{
			static int lLast = 0, lWait = 0, lHold = 0, lWhat = 0;
			if(++lWait >= 10)
			{
				lWait = 0;
				if(FILE* pFile = fopen("/dev_hdd0/data/Amnesia/click.txt", "r"))
				{
					int n = 0, x = 0, y = 0, b = 0;
					if(fscanf(pFile, "%d %d %d %d", &n, &x, &y, &b) == 4 && n != lLast)
					{
						lLast = n; lWhat = b; lHold = 10;
						gfCursorX = alScreenW * x * 0.001f;
						gfCursorY = alScreenH * y * 0.001f;
					}
					fclose(pFile);
				}
			}
			if(lHold > 0)
			{
				--lHold;
				if((lWhat & 1) && lHold < 6 && lHold > 1) lMouseButtons |= 1;
				if((lWhat & 2) && (lHold == 6 || lHold == 1)) PushKey(alstEvents, SDLK_ESCAPE, lHold == 6);
			}
		}
#endif

		/////////////////////////////
		// USB mouse (RPCS3: Settings, I/O, Mouse handler "Basic")
		if(gbMouseOk)
		{
			mouseInfo minfo;
			if(ioMouseGetInfo(&minfo) == 0 && minfo.connected > 0)
			{
				for(int port = 0; port < 2; ++port)
				{
					if(minfo.status[port] != 1) continue;
					mouseData m;
					while(ioMouseGetData(port, &m) == 0 && m.update)
					{
						fRelX += m.x_axis;
						fRelY += m.y_axis;
						if(m.wheel > 0) PushWheel(alstEvents, 1);
						else if(m.wheel < 0) PushWheel(alstEvents, -1);
						glMouseButtons = m.buttons;
					}
					lMouseButtons |= glMouseButtons & 7;
				}
			}
		}

		gfCursorX += fRelX;
		gfCursorY += fRelY;
		if(gfCursorX < 0) gfCursorX = 0;
		if(gfCursorY < 0) gfCursorY = 0;
		if(gfCursorX > alScreenW - 1) gfCursorX = (float)(alScreenW - 1);
		if(gfCursorY > alScreenH - 1) gfCursorY = (float)(alScreenH - 1);
		glRelX += (int)fRelX;
		glRelY += (int)fRelY;

		const int x = (int)gfCursorX, y = (int)gfCursorY;
		if(gfCursorX != fOldX || gfCursorY != fOldY)
		{
			SDL_Event e;
			memset(&e, 0, sizeof(e));
			e.type = SDL_MOUSEMOTION;
			e.motion.x = x;
			e.motion.y = y;
			e.motion.xrel = (int)fRelX;
			e.motion.yrel = (int)fRelY;
			alstEvents.push_back(e);
		}

		// Mouse buttons: bit 0 left, bit 1 right, bit 2 middle on ioMouse;
		// the pad's Circle is folded in as right.
		static unsigned int lLastMouse = 0;
		unsigned int lMouse = (lMouseButtons & 1) | ((lMouseButtons & 2) ? 4 : 0) | ((lMouseButtons & 4) ? 2 : 0);
		const unsigned int lMChanged = lMouse ^ lLastMouse;
		if(lMChanged & 1) PushButton(alstEvents, SDL_BUTTON_LEFT, (lMouse & 1) != 0, x, y);
		if(lMChanged & 2) PushButton(alstEvents, SDL_BUTTON_RIGHT, (lMouse & 2) != 0, x, y);
		if(lMChanged & 4) PushButton(alstEvents, SDL_BUTTON_MIDDLE, (lMouse & 4) != 0, x, y);
		lLastMouse = lMouse;
	}

	void PS3InputTakeRelative(int& alX, int& alY)
	{
		alX = glRelX; alY = glRelY;
		glRelX = glRelY = 0;
	}
}

#endif
