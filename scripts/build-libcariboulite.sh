#!/usr/bin/env bash
#
# build-libcariboulite.sh
#
# Build software/libcariboulite, the CaribouLite C/C++ API library:
#
#   libcariboulite.so + libcariboulite.a  (the internal static sub-libraries
#   stay in the build tree)
#
# Modes (auto-detected from the host architecture, like build-standalone.sh):
#   native (aarch64 host / the target itself): software/libcariboulite/build
#   cross  (x86_64 host, gcc-aarch64-linux-gnu): the same build tree
#
# There is a single build/ directory: both modes produce aarch64 objects and the
# folder is shared between host and target through the NAS mount. When the cached
# tree comes from the other machine, scripts/cmake-config.sh wipes and
# re-configures it.
#
# The cross flow builds the library targets only: the helper executables
# (-DCARIBOULITE_BUILD_APPS=OFF) and the libzmq based LCD / production
# self-test sources (-DCARIBOULITE_BUILD_ZMQ=OFF) are left out, so no library
# other than the aarch64 libc/libstdc++ is needed on the host.
#
# Artifacts are then staged into release/ (nothing is installed system-wide):
#   release/libcariboulite.so
# The static archive, the pkg-config file and the headers stay where they are:
# only the shared library ships. release/ is shared with the target, and so is
# the source tree, so consumers there use both directly:
#   cc ... -I$HOME/cariboulite/software/libcariboulite/src \
#          -L$HOME/cariboulite/release -lcariboulite
#   LD_LIBRARY_PATH=$HOME/cariboulite/release
#
# libsoapycariboulite (target-only) links the internal archives; point it at
# this build tree, which keeps the layout it expects:
#   make CARIBOULITE_BUILD=$HOME/cariboulite/software/libcariboulite/build
#
# Host cross deps: apt install cmake gcc-aarch64-linux-gnu g++-aarch64-linux-gnu
#
# Usage: scripts/build-libcariboulite.sh [options]
#        scripts/build-libcariboulite.sh --cross --prefix /tmp/stage

set -euo pipefail

PROGRAM_NAME="$(basename "$0")"
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$SCRIPT_DIR/.." && pwd)"
LIB_DIR="$REPO_ROOT/software/libcariboulite"

CROSS_COMPILE_PREFIX="${CROSS_COMPILE:-aarch64-linux-gnu-}"
# native (on-target) builds must stay light: the Pi has little RAM and
# several concurrent CMake compiles can OOM-crash it.
MAKE_JOBS="${MAKE_JOBS:-2}"
PREFIX="$REPO_ROOT/release"
STAGE=1
CLEAN=0
ALL_TARGETS=0
MODE=""

usage() {
    cat <<EOF
Usage: $PROGRAM_NAME [options]

Build libcariboulite (shared + static) and stage libcariboulite.so into
release/. Headers are not copied: they are read from software/libcariboulite/src.

Options:
  --native        force a native build (default on aarch64 hosts)
  --cross         force an aarch64 cross build (default on x86_64 hosts)
  --all-targets   also build the helper executables (needs libzmq for some)
  --prefix DIR    staging directory (default: $PREFIX)
  --no-install    build only, do not stage the artifacts
  --clean         remove the libcariboulite build directories and exit
  -h, --help      this help
EOF
}

die() { printf '%s: error: %s\n' "$PROGRAM_NAME" "$*" >&2; exit 1; }
say() { printf '%s\n' "$*" >&2; }

while [ $# -gt 0 ]; do
    case "$1" in
        --native)      MODE="native" ;;
        --cross)       MODE="cross" ;;
        --all-targets) ALL_TARGETS=1 ;;
        --prefix)      PREFIX="$2"; shift ;;
        --no-install)  STAGE=0 ;;
        --clean)       CLEAN=1 ;;
        -h|--help)     usage; exit 0 ;;
        *)             usage >&2; die "unexpected argument: $1" ;;
    esac
    shift
done

if [ "$CLEAN" -eq 1 ]; then
    rm -rf "$LIB_DIR/build"
    say "==> cleaned libcariboulite build directory"
    exit 0
fi

command -v cmake >/dev/null || die "cmake not found -- install it (apt install cmake)"

# one build at a time - concurrent runs can exhaust the target's RAM
LOCK="$REPO_ROOT/.build-libcariboulite.lock"
exec 9>"$LOCK"
flock -n 9 || die "another $PROGRAM_NAME is already running (lock: $LOCK)"

if [ -z "$MODE" ]; then
    case "$(uname -m)" in
        aarch64|armv8l) MODE="native" ;;
        *)              MODE="cross" ;;
    esac
fi

CMAKE_ARGS=()
BUILD_TARGETS=(cariboulite cariboulite_shared)
if [ "$ALL_TARGETS" -eq 1 ]; then
    BUILD_TARGETS=()
elif [ "$MODE" = "cross" ]; then
    # executables need libzmq (and produce aarch64 binaries nobody runs here)
    CMAKE_ARGS+=(-DCARIBOULITE_BUILD_APPS=OFF -DCARIBOULITE_BUILD_ZMQ=OFF)
fi

BUILD_DIR="$LIB_DIR/build"

if [ "$MODE" = "cross" ]; then
    CC="${CROSS_COMPILE_PREFIX}gcc"
    CXX="${CROSS_COMPILE_PREFIX}g++"
    command -v "$CC" >/dev/null || die \
        "cross compiler $CC not found -- install gcc-aarch64-linux-gnu (apt install), or build natively on the target"
    command -v "$CXX" >/dev/null || die \
        "cross compiler $CXX not found -- install g++-aarch64-linux-gnu (apt install)"
    say "==> cross-building libcariboulite for aarch64 with $CC / $CXX"
    "$SCRIPT_DIR/cmake-config.sh" "$LIB_DIR" "$BUILD_DIR" \
          -DCMAKE_TOOLCHAIN_FILE="$LIB_DIR/aarch64-toolchain.cmake" \
          -DCROSS_COMPILE="$CROSS_COMPILE_PREFIX" \
          "${CMAKE_ARGS[@]}"
    JOBS="$(nproc)"
else
    say "==> natively building libcariboulite on $(uname -m) (-j$MAKE_JOBS)"
    "$SCRIPT_DIR/cmake-config.sh" "$LIB_DIR" "$BUILD_DIR" "${CMAKE_ARGS[@]+"${CMAKE_ARGS[@]}"}"
    JOBS="$MAKE_JOBS"
fi

if [ ${#BUILD_TARGETS[@]} -gt 0 ]; then
    cmake --build "$BUILD_DIR" -j"$JOBS" -- "${BUILD_TARGETS[@]}"
else
    cmake --build "$BUILD_DIR" -j"$JOBS"
fi

SO="$BUILD_DIR/libcariboulite.so"
[ -f "$SO" ] || die "build finished but $SO is missing"
file "$SO" >&2
# build/ is shared with the target's native build: refuse to stage a library
# that was not produced for aarch64
arch="ARM aarch64"
[ "$MODE" = native ] && arch="$(uname -m | sed 's/^aarch64$/ARM aarch64/;s/^x86_64$/x86-64/')"
file "$SO" | grep -q "$arch" || die "$SO is not a $arch library -- stale build tree (run with --clean)"
# the archive is not staged: libsoapycariboulite links it from the build tree
AR="$BUILD_DIR/libcariboulite.a"
[ -f "$AR" ] || die "build finished but $AR is missing"

if [ "$STAGE" -eq 0 ]; then
    say "==> built: $BUILD_DIR (staging skipped)"
    exit 0
fi

PREFIX="$(realpath -m "$PREFIX")"
say "==> staging libcariboulite into $PREFIX"
mkdir -p "$PREFIX"
# cp -f (not -a): the NAS mount refuses permission preservation, and the
# library currently has no VERSION symlinks to carry over
rm -f "$PREFIX"/libcariboulite.so* "$PREFIX"/lib/libcariboulite.so* \
      "$PREFIX"/lib/libcariboulite.a "$PREFIX"/lib/pkgconfig/cariboulite.pc
rmdir "$PREFIX"/lib/pkgconfig "$PREFIX"/lib "$PREFIX"/include 2>/dev/null || true
cp -f "$BUILD_DIR"/libcariboulite.so* "$PREFIX/"
chmod 755 "$PREFIX"/libcariboulite.so*

say "==> $PREFIX now holds:"
find "$PREFIX" -maxdepth 1 -iname '*cariboulite*' -printf '%y %p\n' 2>/dev/null | sort
