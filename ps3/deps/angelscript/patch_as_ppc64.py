#!/usr/bin/env python3
"""Enable AngelScript native calls on 64-bit PowerPC ELFv1 (PSL1GHT, and
big-endian Linux ppc64 for testing). Idempotent.
Usage: patch_as_ppc64.py <angelscript-mirror root>"""
import os, shutil, sys

root = sys.argv[1]
src = os.path.join(root, 'sdk', 'angelscript', 'source')
here = os.path.dirname(os.path.abspath(__file__))

ELFV1_CONFIG = """		// 64-bit pointers, ELFv1: native calls in as_callfunc_ppc64_elfv1.cpp
		#define AS_PPC_64
		#define AS_PPC64_ELFV1
		#define THISCALL_RETURN_SIMPLE_IN_MEMORY
		#define CDECL_RETURN_SIMPLE_IN_MEMORY
		#define STDCALL_RETURN_SIMPLE_IN_MEMORY
		#undef AS_NO_THISCALL_FUNCTOR_METHOD
		#undef STDCALL
		#define STDCALL
"""

def patch(path, old, new, marker):
    s = open(path).read()
    if marker in s:
        return
    if old not in s:
        sys.exit('patch_as_ppc64: pattern not found in %s' % path)
    open(path, 'w').write(s.replace(old, new, 1))

cfg = os.path.join(src, 'as_config.h')

# PS3 branch of the GNUC section. PSL1GHT is LP64, Sony's SDK is not.
ps3_old = """	#elif (defined(__PPC__) || defined(__ppc__)) && defined(__PPU__)
		// Support native calling conventions on PS3
		#define AS_PS3
		#define AS_PPC_64
		#define SPLIT_OBJS_BY_MEMBER_TYPES
		#define THISCALL_RETURN_SIMPLE_IN_MEMORY
		#define CDECL_RETURN_SIMPLE_IN_MEMORY
		#define STDCALL_RETURN_SIMPLE_IN_MEMORY
		// PS3 doesn't have STDCALL
		#undef STDCALL
		#define STDCALL
"""
ps3_new = """	#elif (defined(__PPC__) || defined(__ppc__)) && defined(__PPU__)
		// Support native calling conventions on PS3
		#define AS_PS3
	#if defined(__LP64__)
		// PSL1GHT homebrew toolchain
""" + ELFV1_CONFIG + """	#else
		#define AS_PPC_64
		#define SPLIT_OBJS_BY_MEMBER_TYPES
		#define THISCALL_RETURN_SIMPLE_IN_MEMORY
		#define CDECL_RETURN_SIMPLE_IN_MEMORY
		#define STDCALL_RETURN_SIMPLE_IN_MEMORY
		// PS3 doesn't have STDCALL
		#undef STDCALL
		#define STDCALL
	#endif
"""
patch(cfg, ps3_old, ps3_new, '// PSL1GHT homebrew toolchain')

linux_old = """			// TODO: Add support for native calling conventions on Linux with PPC 64bit
			#define AS_MAX_PORTABILITY
"""
linux_new = """			#if defined(__BIG_ENDIAN__) && (!defined(_CALL_ELF) || _CALL_ELF == 1)
""" + ELFV1_CONFIG.replace('\t\t', '\t\t\t\t') + """			#else
			#define AS_MAX_PORTABILITY
			#endif
"""
patch(cfg, linux_old, linux_new, '#if defined(__BIG_ENDIAN__) && (!defined(_CALL_ELF)')

old_impl = os.path.join(src, 'as_callfunc_ppc_64.cpp')
patch(old_impl, "#ifdef AS_PPC_64\n#if AS_PTR_SIZE == 2\n",
      "#if defined(AS_PPC_64) && !defined(AS_PPC64_ELFV1)\n#if AS_PTR_SIZE == 2\n",
      '!defined(AS_PPC64_ELFV1)')

shutil.copy(os.path.join(here, 'as_callfunc_ppc64_elfv1.cpp'), src)

# Register the new file with AngelScript's CMake source list.
cm = os.path.join(root, 'sdk', 'angelscript', 'projects', 'cmake', 'CMakeLists.txt')
patch(cm, '    ../../source/as_callfunc_x64_mingw.cpp\n',
      '    ../../source/as_callfunc_x64_mingw.cpp\n    ../../source/as_callfunc_ppc64_elfv1.cpp\n',
      'as_callfunc_ppc64_elfv1.cpp')
print('patch_as_ppc64: ok')
