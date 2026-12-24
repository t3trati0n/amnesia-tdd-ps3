#!/bin/bash
# Build DevIL (libIL.a) for PS3. Usage: build-devil.sh <DevIL repo root>
set -e
SRC=$1/DevIL/src-IL
HERE=$(cd $(dirname $0) && pwd)
OUT=${OUT:-$HOME/ps3out}
PORT=$PS3DEV/portlibs/ppu
CXX=$PS3DEV/ppu/bin/ppu-g++
AR=$PS3DEV/ppu/bin/ppu-ar
B=$OUT/build/devil; rm -rf $B; mkdir -p $B
FLAGS="-O2 -mcpu=cell -fsigned-char -D__PS3__ -DIL_STATIC_LIB -I$HERE/devil -I$SRC/include -I$1/DevIL/include -I$OUT/include -I$PORT/include -I$PS3DEV/ppu/include -I$HERE/../shim"
for f in $SRC/src/*.cpp; do
  n=$(basename $f .cpp)
  case $n in altivec_*|il_exr|il_jp2|il_tiff|il_squish|il_nvidia|il_wdp|il_mng|il_utx) continue;; esac
  if [ $n = il_internal ]; then
    # newlib's string.h has "#define stricmp strcasecmp", which turns DevIL's
    # stricmp wrapper into a strcasecmp that calls itself (an endless loop that
    # every library in the program then links against). Drop the wrappers;
    # the macros already map stricmp/strnicmp to newlib.
    sed -e 's/^#if !_WIN32 || (_WIN32 \&\& __GNUC__) \/\/ Cygwin$/#if (!_WIN32 || (_WIN32 \&\& __GNUC__)) \&\& !defined(__PPU__)/' $f > $B/il_internal.cpp
    grep -q '!defined(__PPU__)' $B/il_internal.cpp
    $CXX $FLAGS -I$SRC/src -c $B/il_internal.cpp -o $B/$n.o
    continue
  fi
  $CXX $FLAGS -c $f -o $B/$n.o
done
rm -f $OUT/lib/libIL.a; $AR rcs $OUT/lib/libIL.a $B/*.o
mkdir -p $OUT/include/IL; cp $1/DevIL/include/IL/*.h $OUT/include/IL/
echo "libIL.a: $(ls $B/*.o | wc -l) objects"
