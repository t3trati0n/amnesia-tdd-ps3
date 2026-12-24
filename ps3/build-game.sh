#!/bin/bash
# Compile the Amnesia game sources for PS3 and link against libHPL2.a.
set -e
HERE=$(cd $(dirname $0) && pwd)
ROOT=$(cd $HERE/../HPL2 && pwd)
GAME=$(cd $HERE/../amnesia/src/game && pwd)
OUT=${OUT:-$HOME/ps3out}
export PS3DEV=${PS3DEV:-/usr/local/ps3dev}
export PSL1GHT=${PSL1GHT:-$PS3DEV}
PORT=$PS3DEV/portlibs/ppu
export CXX=$PS3DEV/ppu/bin/ppu-g++
B=$OUT/build/amnesia; mkdir -p $B/obj
export INC="-I$OUT/build/hpl2/gen -I$OUT/src/angelscript/sdk/add_on/scriptarray -I$ROOT/core/include -I$OUT/src/newton/include \
 -I$OUT/include -I$PORT/include -I$PORT/include/SDL2 -I$PS3DEV/ppu/include -I$OUT/src/oalwrapper/include \
 -I$HERE/shim -I$ROOT/dependencies/include"
export DEF="-D__PS3__ -DHPL2_PS3=1 -DUSE_SDL2 -DHPL2_USE_SYSTEM_SDL2 -DUSE_OALWRAPPER -DUSE_GAMEPAD -DHPL2_FORWARD_RENDERER=1"
export FLAGS="-include $HERE/shim/ps3_std_compat.h -O2 -mcpu=cell -fsigned-char -fpermissive -w"
export B
compile() {
  f=$1; o=$B/obj/$(basename $f .cpp).o
  stale=0
  if [ ! -f $o ] || [ ! -f $o.d ] || [ $f -nt $o ]; then stale=1
  else for h in $(sed 's/\\$//; s/^[^:]*://' $o.d); do [ $h -nt $o ] && { stale=1; break; }; done; fi
  if [ $stale = 1 ]; then
    $CXX $FLAGS $DEF $INC -MMD -MF $o.d -c $f -o $o 2> $o.err || { echo "FAIL $f"; grep -m3 error $o.err; return 1; }
  fi
}
export -f compile
ls $GAME/*.cpp | grep -v -E '/(LuxCopyProtection|LuxKeyEntry|LuxVitaInstallCompactor|LuxVitaDevLink)\.cpp$' \
  | xargs -P ${JOBS:-$(nproc)} -I{} bash -c 'compile {}' || exit 1
n=$(ls $GAME/*.cpp | grep -v -c -E '/(LuxCopyProtection|LuxKeyEntry|LuxVitaInstallCompactor|LuxVitaDevLink)\.cpp$')
echo "game objects: $(ls $B/obj/*.o | wc -l) / $n"
[ "$1" = "--compile-only" ] && exit 0

$PS3DEV/ppu/bin/ppu-gcc -O2 -mcpu=cell -I$PS3DEV/ppu/include -c $HERE/runtime/ps3_posix.c -o $B/ps3_posix.o
$PS3DEV/ppu/bin/ppu-gcc -O2 -mcpu=cell -I$PS3DEV/ppu/include -c $HERE/runtime/ps3_threads.c -o $B/ps3_threads.o
$CXX -O2 -mcpu=cell -I$PS3DEV/ppu/include -c $HERE/runtime/ps3_throw.cpp -o $B/ps3_throw.o
WRAP="-Wl,--wrap=pte_osSemaphoreCancellablePend,--wrap=pte_osTlsGetValue,--wrap=pte_osTlsSetValue,--wrap=sysThreadCreate,--wrap=sysThreadExit,--wrap=SDL_TryLockMutex,--wrap=__cxa_throw,--wrap=malloc,--wrap=free,--wrap=_free_r,--wrap=calloc,--wrap=realloc,--wrap=memalign,--wrap=abort,--wrap=_ZSt9terminatev"
LIBS="-L$OUT/lib -L$PORT/lib -L$PS3DEV/ppu/lib -L$PS3DEV/psl1ght/ppu/lib \
 -lHPL2 -lOALWrapper -lopenal -lNewton -langelscript -lIL -ljpeg -lpng -lz \
 -ltheoradec -lvorbisfile -lvorbis -logg -lSDL2 \
 -lrsx -lgcm_sys -lsysutil -lio -laudio -lnet -lsysmodule -lrt -llv2 -lpthread -lm -lstdc++"
$CXX -mcpu=cell -Wl,--gc-sections $WRAP $B/obj/*.o $B/ps3_posix.o $B/ps3_threads.o $B/ps3_throw.o -Wl,--start-group $LIBS -Wl,--end-group -o $B/amnesia.elf
echo "linked $B/amnesia.elf"
