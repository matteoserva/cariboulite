# CMake toolchain file for cross-compiling libcariboulite to aarch64
# (the Raspberry Pi OS 64-bit userland on the cariboulite target).
#
# Used by 'make -C software libcariboulite' (which passes -DCROSS_COMPILE=<prefix>
# and switches APPS/ZMQ off), or manually:
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=aarch64-toolchain.cmake \
#         -DCARIBOULITE_BUILD_APPS=OFF -DCARIBOULITE_BUILD_ZMQ=OFF
# ./build is also the tree the on-target native build uses; it holds whichever
# toolchain configured it, so clean it before the other machine configures it.
#
# Host requirement (Debian/Ubuntu): gcc-aarch64-linux-gnu g++-aarch64-linux-gnu
# (they pull in libc6-dev-arm64-cross / libstdc++-...-arm64-cross, which is all
# this needs: the library links libc + libstdc++ + libm + libpthread only, and
# the helper executables / libzmq sources are switched off in the cross flow).
#
# Dynamic link for cross builds: the host's libc6-dev-arm64-cross headers can be
# much newer than the glibc on the target; the sources must not reference any
# libc symbol whose version is newer than the target runtime, or neither this
# library nor the tools that link it (software/cmake/cariboulite-link.cmake)
# load on the Pi. The getenv()/atoi() SMI timing debug overrides were removed
# from caribou_smi.c for exactly this reason -- there is no environment-variable
# configuration support anymore; SMI timings are compiled in. Rebuild on the
# target if the target's glibc ever moves and symbols stop resolving.

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

if (NOT DEFINED CROSS_COMPILE)
    set(CROSS_COMPILE "aarch64-linux-gnu-")
endif()

set(CMAKE_C_COMPILER   ${CROSS_COMPILE}gcc)
set(CMAKE_CXX_COMPILER ${CROSS_COMPILE}g++)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
