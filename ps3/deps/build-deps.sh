#!/usr/bin/env bash
# Build HPL2's pinned Newton 2.31 and AngelScript for the PS3 (PSL1GHT PPU).
#   ps3/deps/build-deps.sh <newton-src> <angelscript-root> <out-dir>
# <newton-src>:       external/Newton from OSS-Cosmic/AmnesiaTheDarkDescent @ bf41f7e
# <angelscript-root>: codecat/angelscript-mirror @ 5ac1ca8 (the repository root)
#
# Newton: scalar maths (no SSE, no AltiVec yet), pthreads from pthread-emb.
# AngelScript: native calls through angelscript/as_callfunc_ppc64_elfv1.cpp
# (64-bit PowerPC ELFv1, which PSL1GHT uses), enabled by
# angelscript/patch_as_ppc64.py. The upstream PPC64 code only supports Sony's
# 32-bit-pointer ABI. Tested with AngelScript's test_feature suite on
# big-endian Linux ppc64 under qemu (same ABI).
set -euo pipefail
NEWTON="$1"; AS="$2"; OUT="$3"
: "${PS3DEV:?set PS3DEV}"
CXX="$PS3DEV/ppu/bin/ppu-g++"
AR="$PS3DEV/ppu/bin/ppu-ar"
FLAGS="-O2 -mcpu=cell -mhard-float -ffunction-sections -fdata-sections -I$PS3DEV/ppu/include"
mkdir -p "$OUT/obj/newton" "$OUT/obj/as" "$OUT/lib"

echo "== Newton"
# Work on a patched copy: PSL1GHT is treated as Linux for pthreads, but the
# x86 cpuid probe must not be compiled for the PPU.
rm -rf "$OUT/src/newton"; mkdir -p "$OUT/src"; cp -r "$NEWTON" "$OUT/src/newton"
NEWTON="$OUT/src/newton"
sed -i 's/^#if (defined (__linux__) || defined (__MINGW32__)/#if ((defined (__linux__) \&\& !defined (__PPU__)) || defined (__MINGW32__)/' "$NEWTON/core/dgTypes.cpp"
grep -q '__PPU__' "$NEWTON/core/dgTypes.cpp" || { echo "Newton cpuid patch did not apply"; exit 1; }
# The PPU has no SSE: report a scalar CPU (the x86 detection above is skipped).
cat >> "$NEWTON/core/dgTypes.cpp" <<'EON'

#if defined (__PPU__)
	dgCpuClass dgApi dgGetCpuType ()
	{
		return dgNoSimdPresent;
	}
#endif
EON
python3 "$(cd "$(dirname "$0")" && pwd)/ps3_newton_marks.py" "$NEWTON"
python3 "$(cd "$(dirname "$0")" && pwd)/ps3_newton_sleep.py" "$NEWTON"
# Every new world started two helper threads and stopped them at once. A helper
# that had not begun yet missed the stop and went on reading the freed world.
sed -i 's/SetThreadsCount (DG_MAXIMUN_THREADS);/SetThreadsCount (1);/' "$NEWTON/physics/dgWorld.cpp"
! grep -q 'SetThreadsCount (DG_MAXIMUN_THREADS)' "$NEWTON/physics/dgWorld.cpp" || { echo "Newton thread patch did not apply"; exit 1; }
# floorf is a library call on the PPU; truncate and correct instead.
python3 - "$NEWTON/core/dgTypes.h" <<'PY'
import sys
p = sys.argv[1]; s = open(p).read()
a = "#define dgFastInt(x) ((dgInt32) dgFloor(x))"
assert s.count(a) == 1
open(p, "w").write(s.replace(a, """static inline dgInt32 dgFastIntPpu (dgFloat32 x) { dgInt32 i = (dgInt32) x; return i - (dgFloat32 (i) > x ? 1 : 0); }
	#define dgFastInt(x) dgFastIntPpu(x)"""))
PY
srcs=$(sed -n 's/^\s*\(core\/[A-Za-z0-9_]*\.cpp\|physics\/[A-Za-z0-9_]*\.cpp\|newton\/[A-Za-z0-9_]*\.cpp\)\s*$/\1/p' "$NEWTON/CMakeLists.txt")
objs=()
for f in $srcs; do
    o="$OUT/obj/newton/$(basename "${f%.cpp}").o"
    "$CXX" $FLAGS -fno-math-errno -fno-trapping-math ${NEWTON_FLAGS:-} -include "$(cd "$(dirname "$0")" && pwd)/../shim/pthread_extern_c.h" -D_SCALAR_ARITHMETIC_ONLY -D__linux__ -w \
        -I"$NEWTON/include" -I"$NEWTON/core" -I"$NEWTON/physics" \
        -c "$NEWTON/$f" -o "$o"
    objs+=("$o")
done
rm -f "$OUT/lib/libNewton.a"; "$AR" rcs "$OUT/lib/libNewton.a" "${objs[@]}"
echo "   ${#objs[@]} files"

echo "== AngelScript"
# Patched copy with HPL2's script-compatibility fixes (GENERIC target).
HERE="$(cd "$(dirname "$0")" && pwd)"
rm -rf "$OUT/src/angelscript"; cp -r "$AS" "$OUT/src/angelscript"
cmake -DHPL2_MODERN_ANGELSCRIPT_SOURCE_DIR="$OUT/src/angelscript" \
      -DHPL2_MODERN_ANGELSCRIPT_TARGET=GENERIC \
      -P "$HERE/../../HPL2/core/cmake/PatchModernAngelScript.cmake"
python3 "$HERE/angelscript/patch_as_ppc64.py" "$OUT/src/angelscript"
AS="$OUT/src/angelscript/sdk/angelscript/source"
objs=()
for f in "$AS"/*.cpp; do
    o="$OUT/obj/as/$(basename "${f%.cpp}").o"
    "$CXX" $FLAGS -w -c "$f" -o "$o"
    objs+=("$o")
done
rm -f "$OUT/lib/libangelscript.a"; "$AR" rcs "$OUT/lib/libangelscript.a" "${objs[@]}"
echo "   ${#objs[@]} files"
mkdir -p "$OUT/include"; cp "$AS/../include/angelscript.h" "$OUT/include/"
echo "AngelScript add-ons: $OUT/src/angelscript/sdk/add_on"
ls -la "$OUT/lib"
