#!/usr/bin/env bash
# Build HPL2's OALWrapper for the PS3 against OpenAL Soft (build-openal.sh).
#   ps3/deps/build-oalwrapper.sh <out-dir>
set -euo pipefail
OUT="$1"
: "${PS3DEV:?set PS3DEV}"
HERE="$(cd "$(dirname "$0")" && pwd)"
HPL2="$HERE/../../HPL2"
SRC="$OUT/src/oalwrapper"
rm -rf "$SRC"; mkdir -p "$OUT/src" "$OUT/obj/oalwrapper" "$OUT/lib"
[ -d "$HPL2/dependencies/OALWrapper" ] || (cd "$HPL2" && unzip -q dependencies.zip)
cp -r "$HPL2/dependencies/OALWrapper" "$SRC"
printf 'include(%s/core/cmake/PatchOALWrapper.cmake)\nhpl2_patch_oalwrapper(%s)\n' "$HPL2" "$SRC" > "$OUT/src/patch-oalwrapper.cmake"
cmake -P "$OUT/src/patch-oalwrapper.cmake"
python3 "$HERE/patch_oalwrapper_ps3.py" "$SRC"
CXX="$PS3DEV/ppu/bin/ppu-g++"; AR="$PS3DEV/ppu/bin/ppu-ar"
FLAGS="-O2 -mcpu=cell -mhard-float -ffunction-sections -fdata-sections -fsigned-char -w
 -DUSE_SDL2 -DHPL2_PS3=1 -I$HERE/../shim -I$SRC/include -I$OUT/include
 -I$PS3DEV/portlibs/ppu/include -I$PS3DEV/portlibs/ppu/include/SDL2 -I$PS3DEV/ppu/include -I$HERE/../runtime"
objs=()
for f in "$SRC"/sources/*.cpp; do
    o="$OUT/obj/oalwrapper/$(basename "${f%.cpp}").o"
    "$CXX" $FLAGS -c "$f" -o "$o"
    objs+=("$o")
done
# Ogg samples are decoded on the SPUs (ps3/spu/vorbis_spu.c).
bash "$HERE/../spu/build-spu-vorbis.sh" "$OUT/spu"
CC="$PS3DEV/ppu/bin/ppu-gcc"
"$CC" -O2 -mcpu=cell -I$PS3DEV/ppu/include -c "$HERE/../runtime/ps3_spu_vorbis.c" -o "$OUT/obj/oalwrapper/ps3_spu_vorbis.o"
"$CC" -O2 -c "$OUT/spu/vorbis_spu_elf.c" -o "$OUT/obj/oalwrapper/vorbis_spu_elf.o"
objs+=("$OUT/obj/oalwrapper/ps3_spu_vorbis.o" "$OUT/obj/oalwrapper/vorbis_spu_elf.o")
rm -f "$OUT/lib/libOALWrapper.a"; "$AR" rcs "$OUT/lib/libOALWrapper.a" "${objs[@]}"
echo "oalwrapper: ${#objs[@]} files, headers in $SRC/include"
