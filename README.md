# Amnesia: The Dark Descent on PS3

An unofficial PS3 homebrew port of *Amnesia: The Dark Descent*, built on the
GPLv3 source that Frictional Games released.

THIS DOES NOT PROVIDE YOU WITH ANY GAME FILES. To play, you must own the game files yourself.

Graphical fidelity and performance:
The game runs perfectly, all features, saving etc, work, all textures and maps work, the game renders natively at 720p, and is locked to 30 fps, but stuttering is rare and only in super crowded areas. I have moved SSAO, Bloom, and Anti Aliasing onto the PS3's SPUs, which means they are practically a free graphical improvement as the SPUs are generally not utilized, as most of the game runs on the main PPU core and the RSX. I later intend on moving physics to the SPEs, but I didn't deem that a necessity now. 

This is a beta. It has not been played from start to finish on a PS3, so if you play through, I will greatly appreciate mentioning any bugs so I can tackle them.

## Install

Obviously you need a PS3(HEN/CFW), but this also works with RPCS3(if for whatever reason you choose that). You will also need a copy of the game, Steam and GOG should work.

1. Download the PKG from Releases and install it with Package Manager.
2. Copy your whole game folder to `/dev_hdd0/data/Amnesia/game/`, for
   example over FTP. That folder must then hold `resources.cfg` and
   `config/main_init.cfg`.
3. Check that the date and time of the PS3 are right, since the saves load based on time. This means if you have multiple saves, the "continue" loads the most recent one by time. You can still "load game" to load a specific save, but I thought this was worth mentioning.
4. You're done, the game is in XMB similar to other PKG games.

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

Fully max settings can drop fps in some regions, but this is relative to your PS3. 

## Building

See [ps3/README.md](ps3/README.md). The port uses the open source PSL1GHT SDK.

The other platforms of HPL2 Handyman are still in this source, but have not
been built or tested with these changes. Their guide is in
[docs/HPL2-HANDYMAN.md](docs/HPL2-HANDYMAN.md).

## Credits

- [Frictional Games](https://frictionalgames.com) for the game and for
  releasing its source.
- FridiNaTor1 and the contributors of HPL2 Handyman, whose forward renderer
  for the PS Vita this port draws with. The Vita port was a huge help in the beginning
- The PSL1GHT and ps3dev projects, and the SDL2 port for PSL1GHT.
- Newton Game Dynamics, AngelScript, OpenAL Soft, DevIL, libjpeg-turbo, Ogg,
  Vorbis, Theora and stb_vorbis.

## License

GNU General Public License version 3, see [LICENSE](LICENSE). Third-party
parts keep their own licenses. The license does not cover the game's assets.

## Disclaimer

This project made use of AI(as do most porting endeavors)
