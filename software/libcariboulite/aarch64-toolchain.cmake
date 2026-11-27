# CMake toolchain file for cross-compiling libcariboulite to aarch64
# (the Raspberry Pi OS 64-bit userland on the cariboulite target).
#
# Used by scripts/build-libcariboulite.sh (into ./build, the same directory the
# on-target native build uses), or manually:
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=aarch64-toolchain.cmake \
#         -DCARIBOULITE_BUILD_APPS=OFF -DCARIBOULITE_BUILD_ZMQ=OFF
#
# Host requirement (Debian/Ubuntu): gcc-aarch64-linux-gnu g++-aarch64-linux-gnu
# (they pull in libc6-dev-arm64-cross / libstdc++-...-arm64-cross, which is all
# this needs: the library links libc + libstdc++ + libm + libpthread only, and
# the helper executables / libzmq sources are switched off in the cross flow).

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
