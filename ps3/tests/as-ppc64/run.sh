#!/bin/bash
# Check AngelScript's ELFv1 native calls on a PC, without a PS3 or RPCS3.
# Big-endian Linux ppc64 uses the same ELFv1 ABI as PSL1GHT, so this builds
# the patched AngelScript plus a small call test for it and runs it in qemu.
#   needs: g++-powerpc64-linux-gnu qemu-user
#   usage: run.sh <angelscript-mirror root> [--full]   (--full: test_feature too)
set -e
HERE=$(cd $(dirname $0) && pwd)
W=${WORK:-/tmp/as-ppc64}; rm -rf $W; cp -r "$1" $W
python3 $HERE/../../deps/angelscript/patch_as_ppc64.py $W
CXX=powerpc64-linux-gnu-g++
SDK=$W/sdk; mkdir -p $W/obj
for f in $SDK/angelscript/source/*.cpp; do echo $f; done | \
  xargs -P $(nproc) -I{} sh -c "$CXX -O1 -g -fno-strict-aliasing -c {} -o $W/obj/\$(basename {} .cpp).o"
powerpc64-linux-gnu-ar rcs $W/libangelscript.a $W/obj/*.o
A=$SDK/add_on
$CXX -O1 -g -static -I$SDK/angelscript/include -I$A $HERE/native_calls.cpp \
  $A/scriptstdstring/scriptstdstring.cpp $A/scriptstdstring/scriptstdstring_utils.cpp \
  $A/scriptarray/scriptarray.cpp $W/libangelscript.a -lpthread -o $W/native_calls
qemu-ppc64 $W/native_calls
if [ "$2" = "--full" ]; then
  cd $SDK/tests/test_feature/projects/gnuc
  sed -i 's|^\treturn allTests();|\tsetvbuf(stdout, NULL, _IONBF, 0);\n\treturn allTests();|' ../../source/main.cpp
  # Two suites are byte-order specific, not call tests: TestSaveLoad checks a
  # little-endian bytecode CRC and TestGetSet binds uint16& to char&.
  sed -i -E 's/if\( (Test[A-Za-z0-9_:]*)::Test\(\) *\) goto failed; else PRINTF/if( \1::Test() ) PRINTF("!! FAILED \1\\n"); else PRINTF/' ../../source/main.cpp
  sed -i 's|^\tif( TestGetSet::Test().*|\t/* TestGetSet skipped: little-endian only */|' ../../source/main.cpp
  mkdir -p obj $SDK/angelscript/lib; cp $W/libangelscript.a $SDK/angelscript/lib/
  make -j$(nproc) CXX=$CXX CXXFLAGS="-O1 -g -I../../../../angelscript/include -Wno-missing-field-initializers -DDONT_WAIT" obj/main.o >/dev/null 2>&1 || true
  make -j$(nproc) CXX=$CXX CXXFLAGS="-O1 -g -I../../../../angelscript/include -Wno-missing-field-initializers -DDONT_WAIT" 2>/dev/null | tail -1 || true
  $CXX -static -o ../../bin/testgnuc obj/*.o -L$SDK/angelscript/lib -langelscript -lpthread
  cd ../../bin && qemu-ppc64 ./testgnuc | grep -E "FAILED|passed with success|One of the tests"
fi
