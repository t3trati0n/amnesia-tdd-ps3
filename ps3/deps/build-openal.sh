#!/usr/bin/env bash
# Build OpenAL Soft 1.19.1 (the last C release) for the PS3 with a native
# PS3 libaudio backend (ps3/deps/openal/ps3_backend.c). Modern OpenAL Soft needs std::thread, which PSL1GHT's single-
# threaded libstdc++ does not provide; 1.19.1 uses pthreads (pthread-emb).
#   ps3/deps/build-openal.sh <openal-soft-1.19.1-src> <out-dir>
set -euo pipefail
SRC="$1"; OUT="$2"
: "${PS3DEV:?set PS3DEV}"
HERE="$(cd "$(dirname "$0")" && pwd)"
CC="$PS3DEV/ppu/bin/ppu-gcc"; AR="$PS3DEV/ppu/bin/ppu-ar"
mkdir -p "$OUT/obj/openal" "$OUT/lib" "$OUT/include/AL" "$OUT/gen/openal"
# bsinc_inc.h is a generated resampler table; build its generator for the host.
cc -O2 -o "$OUT/gen/openal/bsincgen" "$SRC/native-tools/bsincgen.c" -lm
"$OUT/gen/openal/bsincgen" "$OUT/gen/openal/bsinc_inc.h"
FLAGS="-std=gnu11 -O2 -mcpu=cell -mhard-float -ffunction-sections -fdata-sections -fsigned-char -fcommon
 -DAL_BUILD_LIBRARY -DAL_ALEXT_PROTOTYPES -D_GNU_SOURCE=1 -DRESTRICT=__restrict
 -I$HERE/openal -I$HERE/../shim -I$OUT/gen/openal -I$SRC/include -I$SRC/OpenAL32/Include -I$SRC/Alc -I$SRC/common
 -I$PS3DEV/ppu/include -I$PS3DEV/portlibs/ppu/include -I$PS3DEV/portlibs/ppu/include/SDL2 -w"
srcs=$(cd "$SRC" && ls common/*.c OpenAL32/*.c $(ls Alc/*.c | grep -v "^Alc/ALc.c$") Alc/effects/*.c Alc/filters/*.c \
       Alc/mixer/mixer_c.c Alc/backends/base.c Alc/backends/loopback.c Alc/backends/null.c)
objs=()
for f in $srcs; do
    o="$OUT/obj/openal/$(echo "${f%.c}" | tr / _).o"
    "$CC" $FLAGS -c "$SRC/$f" -o "$o"
    objs+=("$o")
done
# PS3 backend first in the backend list (ALc.c is patched into gen/).
sed 's|^    { "null", ALCnullBackendFactory_getFactory },|    { "ps3", ALCps3BackendFactory_getFactory },\n    { "null", ALCnullBackendFactory_getFactory },|' "$SRC/Alc/ALc.c" > "$OUT/gen/openal/ALc_ps3.c"
grep -q ALCps3BackendFactory "$OUT/gen/openal/ALc_ps3.c"
sed -i "/ALCsdl2BackendFactory_getFactory/d" "$OUT/gen/openal/ALc_ps3.c"
# The output limiter (mastering.c) silences the whole mix on the PS3, and the
# float output it would protect does not need it: keep it off.
sed -i 's|^    if(gainLimiter != ALC_FALSE)$|    gainLimiter = ALC_FALSE; /* PS3: limiter silences output */\n    if(gainLimiter != ALC_FALSE)|' "$OUT/gen/openal/ALc_ps3.c"
grep -q "PS3: limiter silences output" "$OUT/gen/openal/ALc_ps3.c"
sed -i 's|^#include "backends/base.h"|#include "backends/base.h"\nALCbackendFactory *ALCps3BackendFactory_getFactory(void);|' "$OUT/gen/openal/ALc_ps3.c"
for f in "$OUT/gen/openal/ALc_ps3.c" "$HERE/openal/ps3_backend.c"; do
    o="$OUT/obj/openal/$(basename "${f%.c}").o"
    "$CC" $FLAGS -c "$f" -o "$o"
    objs+=("$o")
done
rm -f "$OUT/lib/libopenal.a"; "$AR" rcs "$OUT/lib/libopenal.a" "${objs[@]}"
cp "$SRC"/include/AL/*.h "$OUT/include/AL/"
echo "openal: ${#objs[@]} files"
