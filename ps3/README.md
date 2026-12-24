# Building the PS3 port

Game data is not included: see the [main README](../README.md) for how to
install it on the console.

## Toolchain (built from source, Dec 2026)

- ps3toolchain (ps3dev) at /usr/local/ps3dev: ppu-gcc 13.2.0, spu-gcc 9.5.0,
  binutils 2.42 / 2.22, newlib 1.20.0, PSL1GHT @ b457f95 (16 Dec 2026).
  GDB steps skipped.
- cgcomp linked against NVIDIA Cg 3.1 (Ubuntu package nvidia-cg-toolkit).
- Apply `ps3/patches/cgcomp-output-reg.patch` to PSL1GHT's cgcomp and rebuild it. Stock cgcomp lets cgc temporaries share R0 with the colour output, which wipes out the diffuse colour in the forward shaders.
- Apply `ps3/patches/psl1ght-cgcomp-perspective-correct-inputs.patch` to PSL1GHT's cgcomp too. Stock cgcomp sets the "disable perspective correction" bit on every DP3/MUL/DIV/NRM that reads a texcoord input. Those reads then see the value divided by w, so the view position arrives about 1 m from the camera and distant surfaces such as floors miss their lights.
- Apply `ps3/patches/sdl2-psl1ght-thread-stack.patch` to sdl2_psl1ght and rebuild it. Stock SDL threads get a 16 KiB stack, which is too small for the OpenAL mixer running in the audio thread.
- ps3libraries: zlib, libpng, libogg, libvorbis, libtheora (lib only),
  SDL2 (shagkur/SDL_PSL1GHT sdl2_master), pthread-emb.
- Environment:
      export PS3DEV=/usr/local/ps3dev PSL1GHT=$PS3DEV
      export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin

Notes from the build:
- PSL1GHT is LP64: 64-bit pointers, ELFv1 (`_CALL_ELF 1`), big-endian,
  `__PPU__`, `__PPC__`, `__ALTIVEC__` defined, `__ppc__` and `__linux__` not.
- gcc's download_prerequisites step was replaced by system gmp/mpfr/mpc/isl.

## Layout

- `hello-rsx/`  a small test: RSX clear-colour cycle, pad, XMB exit, UDP log.
- `tools/udplog.py`  PC-side log viewer (UDP 18194, broadcast).
- `deps/build-deps.sh`  builds Newton 2.31 (scalar, pthreads) and
  AngelScript as PPU static libraries.
- `../cmake/PS3PSL1GHT.cmake`  CMake toolchain file for the engine build.

## Build

Sources pinned: Newton 2.31 (OSS-Cosmic bf41f7e), AngelScript
(codecat/angelscript-mirror 5ac1ca8), OpenAL Soft 1.19.1 (last C release, SDL2
backend), DevIL (master), libjpeg-turbo 2.1.5.1. Order:

    deps/build-deps.sh <Newton dir> <angelscript-mirror dir> ~/ps3out
    deps/build-openal.sh <openal-soft-1.19.1 dir> ~/ps3out
    deps/build-oalwrapper.sh ...            # HPL2/dependencies/OALWrapper
    (libjpeg-turbo: cmake with ../cmake/PS3PSL1GHT.cmake, static, no SIMD)
    deps/build-devil.sh <DevIL repo>
    ./build-engine.sh                       # -> ~/ps3out/lib/libHPL2.a
    ./build-game.sh                         # -> ~/ps3out/build/amnesia/amnesia.elf
    ./package.sh                            # -> amnesia.self, amnesia-ps3.pkg (AMNE00001)

`deps/build-deps.sh` also changes Newton: `deps/ps3_newton_sleep.py` lets objects
that creep along come to rest.

PS3 specifics:
- `shim/ps3_std_compat.h` (force-included in game sources): pthread-backed
  `std::mutex` and `ps3compat::thread`, `std::to_wstring`, `lstat`. The
  toolchain uses gcc's single thread model, so libstdc++ has none of these.
- `shim/pthread_extern_c.h`: pthread-emb's header lacks an extern "C" guard.
- `runtime/ps3_posix.c`: posix_memalign, nanosleep, sysconf, readlink.
- OpenAL is built with `-fcommon` (1.19 uses tentative definitions).
- OALWrapper: endianness detection fixed for PPU, WAV loader made
  little-endian aware.
- DevIL keeps BMP/DDS/TGA/PNG/JPG and drops formats needing other libs.

## RSX renderer

The PS3 draws through the engine's forward renderer (the one the Vita port
uses, `cRendererVitaForward`), enabled with `-DHPL2_FORWARD_RENDERER=1`. The
PC deferred renderer needs MRT and GLSL features we don't emulate.

- Shaders: `tools/gen_rsx_shaders.sh` dumps the forward renderer's Cg sources
  (`tools/dump_forward_shaders.cpp`) plus the GUI shaders in `shaders/`, runs
  PSL1GHT's `cgcomp` on each, and writes `gen/RSXShaderCatalog.cpp`.
  At runtime a shader is found by the FNV-1a hash of its
  source, so the console never compiles shaders. `build-engine.sh` runs it.
- `RSXDevice.cpp`: RSX local memory allocator, a 24MB per-frame ring for
  dynamic vertices, fragment programs and immediate draws (3 frames, fenced
  with RSX label 254), and deferred frees.
- `RSXResources.cpp`: textures (DXT uploaded as-is, everything else
  converted to A8R8G8B8 with box-filtered mips; cube maps), depth buffers,
  framebuffers, and shader programs (vertex constants through the command
  buffer, fragment constants patched into a per-change ucode copy).
- `VertexBufferRSX.cpp`: static buffers in RSX memory, dynamic ones in the
  ring; missing attributes read a stride-0 default stream.
- `LowLevelGraphicsRSX.cpp`: GL-style state (blend, depth, stencil, cull,
  scissor, colour mask, alpha test), render-target switching, frame-buffer
  copies, and the immediate/GUI drawing paths. GUI clip planes become a
  scissor rectangle.

Other PS3 parts:

- `spu/`: the effects on the finished picture (`aa_spu.c`, `fx_core.h`), the
  choice of lights per object (`lightsel_spu.c`) and an optional sound decoder.
  `PS3Aa.cpp` drives the effects: picture N is copied to main memory, worked on
  by four SPUs while the RSX draws picture N + 1, and shown one frame later.
- `PS3NativeInput.cpp`: DualShock 3 and USB mouse.
- Test switches are small files in `/dev_hdd0/data/Amnesia/`, each holding a
  number, such as `anisoall.cfg`. The log names every one it looks for.

Limits: one colour target, occlusion queries always report visible, and user
clip planes in 3D are ignored.

## hello-rsx test

1. Install hello-rsx.pkg (HEN/CFW Package Manager) or load hello-rsx.self
   with ps3load; on RPCS3 boot the .self or install the .pkg.
2. On the PC: `python3 ps3/tools/udplog.py`
3. The screen cycles red, green, blue, white once a second, and the log
   names each colour. A wrong colour means a byte-order or format bug.
   X logs the sticks; START quits.

## AngelScript

`deps/angelscript/as_callfunc_ppc64_elfv1.cpp` implements native calls for the
64-bit PowerPC ELFv1 convention PSL1GHT uses, and
`deps/angelscript/patch_as_ppc64.py` enables it. `tests/as-ppc64/run.sh
<angelscript-mirror> --full` runs AngelScript's test_feature suite on big-endian
Linux ppc64 under qemu: 151 of 153 suites pass, and the other two test byte
order, not calls.
