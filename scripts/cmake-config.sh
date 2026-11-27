#!/usr/bin/env bash
#
# cmake-config.sh
#
# "cmake -S <src> -B <build>" for the single build/ directory each project
# uses. build/ is shared between the host cross build and the target's native
# build (both produce aarch64 objects, and the folder itself is the same through
# the NAS mount), so the CMake cache written by one machine is found by the
# other -- where it is not usable: its source path, toolchain file, compilers
# and cmake version belong to the machine that wrote it. Wipe the tree in that
# case, instead of letting cmake abort on the mismatch or, worse, keep the
# cached compiler and silently build binaries for the other machine.
#
# Usage: scripts/cmake-config.sh SRC_DIR BUILD_DIR [extra cmake arguments...]

set -euo pipefail

PROGRAM_NAME="$(basename "$0")"

usage() { printf 'Usage: %s SRC_DIR BUILD_DIR [cmake arguments...]\n' "$PROGRAM_NAME"; }
die() { printf '%s: error: %s\n' "$PROGRAM_NAME" "$*" >&2; exit 1; }
say() { printf '%s\n' "$*" >&2; }

[ $# -ge 2 ] || { usage >&2; exit 1; }
SRC="$(realpath -m -- "$1")"
BUILD="$(realpath -m -- "$2")"
shift 2

command -v cmake >/dev/null || die "cmake not found -- install it (apt install cmake)"

cache_get() { sed -n "s/^$1\(:[A-Za-z]*\)\?=//p" "$BUILD/CMakeCache.txt" | head -n1; }

# what a toolchain-file build records: the compiler cmake really ran, which the
# cache does not carry (set() in the toolchain file stays out of the cache)
compiler_of() {
    local f
    for f in "$BUILD"/CMakeFiles/*/CMake"$1"Compiler.cmake "$BUILD"/CMakeFiles/CMake"$1"Compiler.cmake; do
        [ -f "$f" ] || continue
        sed -n "s/^set(CMAKE_${1}_COMPILER \"\(.*\)\")$/\1/p" "$f" | head -n1
        return
    done
}

stale=""
mark() { [ -n "$stale" ] || stale="$1"; }

if [ -f "$BUILD/CMakeCache.txt" ]; then
    [ "$(cache_get CMAKE_HOME_DIRECTORY)" = "$SRC" ] || mark "configured in another tree"

    req_tc=""
    for a in "$@"; do
        case "$a" in -DCMAKE_TOOLCHAIN_FILE=*) req_tc="$(realpath -m -- "${a#*=}")" ;; esac
    done
    [ "$(cache_get CMAKE_TOOLCHAIN_FILE)" = "$req_tc" ] || mark "toolchain file changed"

    for lang in C CXX; do
        c="$(cache_get CMAKE_${lang}_COMPILER)"
        [ -n "$c" ] || c="$(compiler_of "$lang")"
        [ -z "$c" ] && continue
        case "$c" in
            /*) [ -x "$c" ] || mark "$c is not usable here" ;;
            *)  command -v "$c" >/dev/null || mark "$c is not usable here" ;;
        esac
    done

    cache_ver="$(cache_get CMAKE_CACHE_MAJOR_VERSION).$(cache_get CMAKE_CACHE_MINOR_VERSION)"
    local_ver="$(cmake --version | awk 'NR==1{split($3,v,"."); print v[1]"."v[2]}')"
    [ "$cache_ver" = "$local_ver" ] || mark "cache written by cmake $cache_ver, this is cmake $local_ver"
elif [ -d "$BUILD/CMakeFiles" ]; then
    mark "cache gone, objects left"
fi

if [ -n "$stale" ]; then
    say "==> $BUILD: $stale -- starting over"
    rm -rf "$BUILD"
fi

exec cmake -S "$SRC" -B "$BUILD" "$@"
