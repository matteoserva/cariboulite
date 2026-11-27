# CMake toolchain file for cross-compiling rx_test to aarch64
# (the Raspberry Pi OS 64-bit userland on the cariboulite target).
#
# Used by scripts/build-standalone.sh (into ./build, the same directory the
# on-target native build uses), or manually:
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=aarch64-toolchain.cmake
#
# Host requirement (Debian/Ubuntu): gcc-aarch64-linux-gnu
# (pulls in libc6-dev-arm64-cross, which is all this tool needs -
# rx_test links libc + libm + librt + pthread only).

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

if (NOT DEFINED CROSS_COMPILE)
    set(CROSS_COMPILE "aarch64-linux-gnu-")
endif()

# Dynamic link for cross builds. The host's libc6-dev-arm64-cross headers can
# be much newer than the glibc on the target; to keep the resulting binaries
# loadable on the target, the sources must not reference any libc symbol whose
# version is newer than the target runtime. The getenv()/atoi() SMI timing
# debug overrides were removed from caribou_smi.c for exactly this reason --
# there is no environment-variable configuration support anymore; SMI timings
# are compiled in. Rebuild on the target if the target's glibc ever moves and
# symbols stop resolving.

set(CMAKE_C_COMPILER   ${CROSS_COMPILE}gcc)
set(CMAKE_CXX_COMPILER ${CROSS_COMPILE}g++)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
