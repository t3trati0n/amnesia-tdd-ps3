# Amnesia: The Dark Descent on PS3

An unofficial PS3 homebrew port of *Amnesia: The Dark Descent*, built on the
GPLv3 source that Frictional Games released and on the
[HPL2 Handyman](https://github.com/FridiNaTor1/HPL2-handyman) fork.

**You need your own copy of the game.** No game files are included here or in
the PKG. This project is not affiliated with or endorsed by Frictional Games
or Sony.

## What works

- The game runs at 720p with a 30 fps lock, drawn by a native RSX renderer.
- Saving, loading, sound, music, shadows, water and screen effects.
- Anti-aliasing, ambient occlusion (SSAO) and bloom run on the SPUs. Set each
  one from Off to High in the graphics options.
- DualShock 3 and USB mouse.

This is a beta. It has not been played from start to finish on a PS3.

## Install

You need a PS3 with HEN or custom firmware, and the Steam version of the game.
Other versions may work but have not been tried.

1. Download the PKG from Releases and install it with Package Manager.
2. Copy your whole Steam game folder to `/dev_hdd0/data/Amnesia/game/`, for
   example over FTP. That folder must then hold `resources.cfg` and
   `config/main_init.cfg`.
3. Check that the date and time of the PS3 are right. The game sorts saves by
   date, so with a wrong clock "Continue" can load an old save.
4. Start the game from the XMB.

Saves, settings and the log are in `/dev_hdd0/data/Amnesia/Main/`.

## Controls

| Button | Action |
| --- | --- |
| Left stick / right stick | Move / look |
| Cross | Use, grab |
| Circle | Right mouse button (throw) |
| Square | Jump |
| Triangle | Inventory |
| L1 / R1 | Lean left / right |
| L2 / R2 | Crouch / run |
| L3 | Lantern |
| Select | Journal |
| Start | Menu |
| D-pad up / down | Mouse wheel |

## Known issues

- With all settings at maximum, places with several overlapping lights drop to
  about 20 fps. Lower SSAO, Bloom or Anti-Aliasing there.
- One freeze with a black screen was seen in `00_rainy_hall`, and its cause is
  not known. If it happens to you, restart the PS3 and copy
  `/dev_hdd0/data/Amnesia/Main/hpl.log` before you start the game again, then
  attach it to an issue. Look for lines with `[ps3 gpu hang]`.
- Custom Stories have not been tested.

## Building

See [ps3/README.md](ps3/README.md). The port uses the open source PSL1GHT SDK.

The other platforms of HPL2 Handyman are still in this source, but have not
been built or tested with these changes. Their guide is in
[docs/HPL2-HANDYMAN.md](docs/HPL2-HANDYMAN.md).

## Credits

- [Frictional Games](https://frictionalgames.com) for the game and for
  releasing its source.
- FridiNaTor1 and the contributors of HPL2 Handyman, whose forward renderer
  for the PS Vita this port draws with.
- The PSL1GHT and ps3dev projects, and the SDL2 port for PSL1GHT.
- Newton Game Dynamics, AngelScript, OpenAL Soft, DevIL, libjpeg-turbo, Ogg,
  Vorbis, Theora and stb_vorbis.

## License

GNU General Public License version 3, see [LICENSE](LICENSE). Third-party
parts keep their own licenses. The license does not cover the game's assets.
