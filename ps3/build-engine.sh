#!/bin/bash
# Build libHPL2.a for PS3 (PSL1GHT). Expects deps from ps3/deps/*.sh in $OUT.
set -e
HERE=$(cd $(dirname $0) && pwd)
ROOT=$(cd $HERE/../HPL2 && pwd)
OUT=${OUT:-$HOME/ps3out}
export PS3DEV=${PS3DEV:-/usr/local/ps3dev}
export PSL1GHT=${PSL1GHT:-$PS3DEV}
PORT=$PS3DEV/portlibs/ppu
CXX=$PS3DEV/ppu/bin/ppu-g++
CC=$PS3DEV/ppu/bin/ppu-gcc
AR=$PS3DEV/ppu/bin/ppu-ar
B=$OUT/build/hpl2; mkdir -p $B/gen
JOBS=${JOBS:-$(nproc)}

# Build ID
cmake -DHPL2_BUILD_ID_NAME=HPL2_0 -DHPL2_BUILD_ID_HEADER=$B/gen/BuildID_HPL2_0.h \
      -DHPL2_BUILD_ID_SOURCE=$B/gen/BuildID_HPL2_0_PS3.cpp -P $ROOT/core/cmake/GenerateBuildID.cmake

export INC="-I$B/gen -I$OUT/src/angelscript/sdk/add_on/scriptarray -I$ROOT/core/include -I$OUT/src/newton/include \
 -I$OUT/include -I$PORT/include -I$PORT/include/SDL2 -I$PS3DEV/ppu/include -I$OUT/src/oalwrapper/include \
 -I$HERE/shim -I$ROOT/dependencies/include"
export DEF="-D__PS3__ -DHPL2_PS3=1 -DUSE_SDL2 -DHPL2_USE_SYSTEM_SDL2 -DUSE_OALWRAPPER -DHPL2_NEWTON_SERIALIZATION_CACHE_ABI=231 -DHPL2_FORWARD_RENDERER=1"
if [ "${PS3_SHADER_DEBUG:-0}" = 1 ] || [ "${PS3_FRAME_DUMPS:-0}" = 1 ]; then export DEF="$DEF -DHPL2_PS3_FRAME_DUMPS=1"; fi
export FLAGS="-O2 -mcpu=cell -fsigned-char -fpermissive -w"
export CXX B

cd $ROOT/core
SRCS=$(ls sources/{ai,engine,generate,graphics,gui,haptic,input,math,physics,resources,scene,sound,system}/*.cpp)
SRCS="$SRCS $(ls sources/impl/tinyXml/*.cpp)"
for f in XmlDocumentTiny TinyXmlFileLoader SqScript scripthelper scriptstring scriptstring_utils \
  VideoStreamTheora GamepadSDL GamepadSDL2 KeyboardSDL MouseSDL MutexSDL ThreadSDL TimerSDL \
  LowLevelInputSDL LowLevelResourcesSDL LowLevelSystemSDL SDLEngineSetup SDLFontData \
  LowLevelSoundOpenAL MeshLoaderCollada MeshLoaderColladaHelpers MeshLoaderColladaLoader MeshLoaderMSH MeshLoaderFBX \
  PlatformUnix PlatformSDL LowLevelGraphicsRSX RSXResources RSXDevice VertexBufferRSX VitaGxmForwardShaderSources PS3NativeInput PS3SmallFiles PS3Aa; do
  SRCS="$SRCS sources/impl/$f.cpp"
done
SRCS="$SRCS $(ls sources/impl/BitmapLoader*.cpp sources/impl/*Newton.cpp sources/impl/OpenAL*.cpp 2>/dev/null)"
SRCS="$SRCS $OUT/src/angelscript/sdk/add_on/scriptarray/scriptarray.cpp $B/gen/BuildID_HPL2_0_PS3.cpp"

# RSX programs: compiled offline with cgcomp into a C++ table (no shader
# compiler runs on the console).
bash $HERE/tools/gen_rsx_shaders.sh $B/gen
SRCS="$SRCS $B/gen/RSXShaderCatalog.cpp"

compile() {
  f=$1; o=$B/obj/$(echo ${f#$ROOT/core/} | sed 's#^/##; s#/#_#g; s#\.cpp$#.o#')
  # Rebuild when the source or any header it included (from the -MMD
  # dependency file) is newer than the object.
  stale=0
  if [ ! -f $o ] || [ ! -f $o.d ] || [ $f -nt $o ]; then stale=1
  else for h in $(sed 's/\\$//; s/^[^:]*://' $o.d); do [ $h -nt $o ] && { stale=1; break; }; done; fi
  if [ $stale = 1 ]; then
    $CXX $FLAGS $DEF $INC -MMD -MF $o.d -c $f -o $o 2> $o.err || { echo "FAIL $f"; head -5 $o.err; return 1; }
  fi
}
export -f compile; export ROOT
mkdir -p $B/obj
# SPU light selection job (ps3/spu/lightsel_spu.c) and its PPU host.
bash $HERE/spu/build-spu-lightsel.sh $B/gen
$CC -O2 -mcpu=cell -I$PS3DEV/ppu/include -c $HERE/runtime/ps3_spu_lightsel.c -o $B/obj/ps3_spu_lightsel.o
$CC -O2 -c $B/gen/lightsel_spu_elf.c -o $B/obj/lightsel_spu_elf.o
# SPU anti-aliasing job; its host is PS3Aa.cpp.
bash $HERE/spu/build-spu-aa.sh $B/gen
$CC -O2 -c $B/gen/aa_spu_elf.c -o $B/obj/aa_spu_elf.o
echo $SRCS | tr ' ' '\n' | sort -u | xargs -P $JOBS -I{} bash -c 'compile {}'
rm -f $OUT/lib/libHPL2.a; $AR rcs $OUT/lib/libHPL2.a $B/obj/*.o
echo "libHPL2.a: $(ls $B/obj/*.o | wc -l) objects"
