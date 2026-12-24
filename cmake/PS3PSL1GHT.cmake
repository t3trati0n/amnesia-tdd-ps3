# CMake toolchain file for PS3 homebrew with PSL1GHT.
#   cmake -DCMAKE_TOOLCHAIN_FILE=cmake/PS3PSL1GHT.cmake ...
# Needs PS3DEV (and PSL1GHT, defaulting to PS3DEV) in the environment.

if(NOT DEFINED ENV{PS3DEV})
    message(FATAL_ERROR "Set PS3DEV to the ps3toolchain install prefix")
endif()
set(PS3DEV "$ENV{PS3DEV}")
if(DEFINED ENV{PSL1GHT})
    set(PSL1GHT "$ENV{PSL1GHT}")
else()
    set(PSL1GHT "${PS3DEV}")
endif()

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR ppc64)
set(PS3 TRUE)
set(UNIX TRUE)

set(CMAKE_C_COMPILER   "${PS3DEV}/ppu/bin/ppu-gcc")
set(CMAKE_CXX_COMPILER "${PS3DEV}/ppu/bin/ppu-g++")
set(CMAKE_AR           "${PS3DEV}/ppu/bin/ppu-ar" CACHE FILEPATH "")
set(CMAKE_RANLIB       "${PS3DEV}/ppu/bin/ppu-ranlib" CACHE FILEPATH "")
set(CMAKE_STRIP        "${PS3DEV}/ppu/bin/ppu-strip" CACHE FILEPATH "")

set(PS3_MACHDEP "-mhard-float -fmodulo-sched -ffunction-sections -fdata-sections -mcpu=cell")
set(CMAKE_C_FLAGS_INIT   "${PS3_MACHDEP} -D__PS3__ -DHPL2_PS3=1")
set(CMAKE_CXX_FLAGS_INIT "${PS3_MACHDEP} -D__PS3__ -DHPL2_PS3=1")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${PS3_MACHDEP} -Wl,--gc-sections")

set(CMAKE_FIND_ROOT_PATH
    "${PSL1GHT}/ppu" "${PS3DEV}/ppu" "${PS3DEV}/portlibs/ppu")
include_directories(SYSTEM "${PSL1GHT}/ppu/include" "${PS3DEV}/portlibs/ppu/include")
link_directories("${PSL1GHT}/ppu/lib" "${PS3DEV}/portlibs/ppu/lib")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
