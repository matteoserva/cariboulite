#!/usr/bin/env bash
#
# build-soapycariboulite.sh
#
# Build software/libsoapycariboulite, the SoapySDR device module of CaribouLite,
# and stage the module into release/ (flat, next to libcariboulite.so):
#
#   release/libSoapyCariboulite.so
#
# SoapySDR is not installed on the build host, so the cross flow mirrors the
# target's SoapySDR dev files into the same sysroot the driver build uses
# (rpi-sysroot/) and compiles against those:
#
#   rpi-sysroot/usr/include/SoapySDR/*.h(.hpp)      <- target /usr/include/SoapySDR
#   rpi-sysroot/usr/lib/aarch64-linux-gnu/libSoapySDR.so*
#
# They are fetched from the target on first use (auto, like build-driver.sh);
# --fetch re-syncs them, e.g. after a SoapySDR upgrade on the target.
#
# Modes (auto-detected from the host architecture, like the other scripts):
#   native (aarch64 host / the target itself): uses the locally installed
#     SoapySDR (pkg-config), no fetch
#   cross  (x86_64 host, gcc-aarch64-linux-gnu): compiles against the
#     SoapySDR dev files mirrored into rpi-sysroot/
#   Both modes use the same software/libsoapycariboulite/build tree: the module
#   is aarch64 either way and the folder is shared between host and target.
#   The Makefile recompiles everything when CXX changes.
#
# The module links the static archives left by the libcariboulite build
# (CARIBOULITE_BUILD=../libcariboulite/build), so no
# libcariboulite.so is needed at link time. The link still carries a
# '-rpath,$ORIGIN' RUNPATH: release/ is flat, so any sibling library the module
# ends up needing resolves from release/ itself, without LD_LIBRARY_PATH.
#
# Using it on the target:
#   $HOME/cariboulite/release/launch_soapy_server.sh   (staged into release/ by 'make')
#
# Host cross deps: apt install gcc-aarch64-linux-gnu g++-aarch64-linux-gnu rsync
# Target side: libsoapysdr-dev (headers + the dev .so symlink)
#
# Usage: scripts/build-soapycariboulite.sh [options]
#        scripts/build-soapycariboulite.sh --fetch

set -euo pipefail

PROGRAM_NAME="$(basename "$0")"
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$SCRIPT_DIR/.." && pwd)"
MODULE_DIR="$REPO_ROOT/software/libsoapycariboulite"

CROSS_COMPILE_PREFIX="${CROSS_COMPILE:-aarch64-linux-gnu-}"
TARGET="${TARGET:-pi@sdrpy}"
SYSROOT="${SYSROOT:-$REPO_ROOT/rpi-sysroot}"
# native (on-target) builds must stay light: the Pi has little RAM.
MAKE_JOBS="${MAKE_JOBS:-2}"
PREFIX="$REPO_ROOT/release"
STAGE=1
CLEAN=0
MODE=""
FETCH=0
USE_IIR=0

usage() {
    cat <<EOF
Usage: $PROGRAM_NAME [options]

Build libSoapyCariboulite.so and stage it into release/.

Options:
  --native        force a native build (default on aarch64 hosts)
  --cross         force an aarch64 cross build (default on x86_64 hosts)
  --fetch         (re)sync the target's SoapySDR headers + library into
                  rpi-sysroot/ before building (auto on first use)
  --prefix DIR    staging directory (default: $PREFIX)
  --no-install    build only, do not stage the module
  --use-iir       build the RX digital filters below the analog floor
                  (needs an aarch64 libiir: in CARIBOULITE_BUILD/src/iir or in
                  the sysroot; 'make USE_IIR=1' when building on the target)
  --clean         remove the libsoapycariboulite build directories and exit
  -h, --help      this help

Environment: TARGET, SYSROOT, CROSS_COMPILE, MAKE_JOBS, SSH_OPTS
EOF
}

die() { printf '%s: error: %s\n' "$PROGRAM_NAME" "$*" >&2; exit 1; }
say() { printf '%s\n' "$*" >&2; }

while [ $# -gt 0 ]; do
    case "$1" in
        --native)     MODE="native" ;;
        --cross)      MODE="cross" ;;
        --fetch)      FETCH=1 ;;
        --prefix)     PREFIX="$2"; shift ;;
        --no-install) STAGE=0 ;;
        --use-iir)    USE_IIR=1 ;;
        --clean)      CLEAN=1 ;;
        -h|--help)    usage; exit 0 ;;
        *)            usage >&2; die "unexpected argument: $1" ;;
    esac
    shift
done

if [ "$CLEAN" -eq 1 ]; then
    rm -rf "$MODULE_DIR/build"
    say "==> cleaned libsoapycariboulite build directory"
    exit 0
fi

command -v make >/dev/null || die "make not found"

# one build at a time - concurrent runs can exhaust the target's RAM
LOCK="$REPO_ROOT/.build-soapycariboulite.lock"
exec 9>"$LOCK"
flock -n 9 || die "another $PROGRAM_NAME is already running (lock: $LOCK)"

if [ -z "$MODE" ]; then
    case "$(uname -m)" in
        aarch64|armv8l) MODE="native" ;;
        *)              MODE="cross" ;;
    esac
fi

SSH=(ssh -T -o BatchMode=yes -o ConnectTimeout=10)
if [ -n "${SSH_OPTS:-}" ]; then
    read -r -a _extra_ssh <<<"$SSH_OPTS"
    SSH+=("${_extra_ssh[@]}")
fi

sysroot_of() {
    case "$1" in
        /*) printf '%s%s\n' "$SYSROOT" "$1" ;;
        *)  die "unexpected non-absolute path on target: $1" ;;
    esac
}

# --- the aarch64 SoapySDR the cross build compiles against -----------------------------------------
SOAPY_INCLUDE=""
SOAPY_LIBDIR=""
SOAPY_ENV="$SYSROOT/soapysdr.env"

soapy_sysroot_ok() {
    [ -n "$SOAPY_INCLUDE" ] && [ -n "$SOAPY_LIBDIR" ] &&
        [ -f "$SOAPY_INCLUDE/SoapySDR/Version.hpp" ] &&
        [ -e "$SOAPY_LIBDIR/libSoapySDR.so" ]
}

find_soapy_sysroot() {
    [ -f "$SOAPY_ENV" ] || return 1
    local inc="" lib=""
    while IFS='=' read -r k v; do
        case "$k" in
            SOAPY_INCLUDE) inc="$v" ;;
            SOAPY_LIBDIR)  lib="$v" ;;
        esac
    done < "$SOAPY_ENV"
    SOAPY_INCLUDE="$inc" SOAPY_LIBDIR="$lib"
    soapy_sysroot_ok
}

fetch_soapy() {
    command -v rsync >/dev/null || die "rsync not found -- apt install rsync"
    say "==> querying $TARGET for its SoapySDR development files"

    probe=$(
        "${SSH[@]}" "$TARGET" sh -s <<'REMOTE' || exit 3
set -e
h=$(find /usr/include /usr/local/include -maxdepth 4 -type f -path '*/SoapySDR/Version.hpp' 2>/dev/null | head -n1)
[ -n "$h" ] || { echo "no SoapySDR headers on target (sudo apt-get install -y libsoapysdr-dev)" >&2; exit 3; }
printf 'INCLUDE=%s\n' "${h%/SoapySDR/Version.hpp}"
l=$(find /usr/lib /usr/local/lib -maxdepth 3 -name 'libSoapySDR.so' 2>/dev/null | head -n1)
[ -n "$l" ] || { echo "no libSoapySDR.so on target (sudo apt-get install -y libsoapysdr-dev)" >&2; exit 3; }
printf 'LIBDIR=%s\n' "$(dirname "$l")"
printf 'VERSION=%s\n' "$(SoapySDRUtil --info 2>/dev/null | awk '/Lib Version/{print $3; exit}')"
REMOTE
    ) || die "could not read the SoapySDR layout from $TARGET"

    local inc="" lib="" ver=""
    while IFS='=' read -r k v; do
        case "$k" in
            INCLUDE) inc="$v" ;;
            LIBDIR)  lib="$v" ;;
            VERSION) ver="$v" ;;
        esac
    done <<<"$probe"
    [ -n "$inc" ] && [ -n "$lib" ] || die "malformed reply from target: [$probe]"

    INC_LOCAL="$(sysroot_of "$inc")"
    LIB_LOCAL="$(sysroot_of "$lib")"
    say "==> rsync $TARGET:$inc/SoapySDR and $TARGET:$lib/libSoapySDR.so*"
    say "    -> $INC_LOCAL/SoapySDR"
    say "    -> $LIB_LOCAL/"
    mkdir -p "$INC_LOCAL/SoapySDR" "$LIB_LOCAL"
    # --insecure-links: our own generated sysroot tree, see fetch-kernel-headers.sh
    RSYNC=(-a --info=progress2 --no-motd --insecure-links)
    rsync "${RSYNC[@]}" --delete -e "${SSH[*]}" -- "$TARGET:$inc/SoapySDR/" "$INC_LOCAL/SoapySDR/" \
        || die "rsync failed for $TARGET:$inc/SoapySDR"
    # no --delete here: $LIB_LOCAL is shared with the kernel headers sysroot
    rsync "${RSYNC[@]}" -e "${SSH[*]}" -- "$TARGET:$lib/libSoapySDR.so*" "$LIB_LOCAL/" \
        || die "rsync failed for $TARGET:$lib/libSoapySDR.so*"

    {
        echo "# Generated by scripts/$PROGRAM_NAME -- do not edit, do not commit."
        echo "TARGET=$TARGET"
        echo "SOAPY_INCLUDE=$INC_LOCAL"
        echo "SOAPY_LIBDIR=$LIB_LOCAL"
        echo "SOAPY_VERSION=$ver"
        echo "FETCHED_AT=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
    } > "$SOAPY_ENV"
    SOAPY_INCLUDE="$INC_LOCAL" SOAPY_LIBDIR="$LIB_LOCAL"
}

if [ "$MODE" = "cross" ]; then
    CXX="${CROSS_COMPILE_PREFIX}g++"
    command -v "$CXX" >/dev/null || die \
        "cross compiler $CXX not found -- install g++-aarch64-linux-gnu (apt install), or build natively on the target"
    if [ "$FETCH" -eq 0 ] && find_soapy_sysroot; then
        ver=""
        [ -f "$SOAPY_ENV" ] && ver=$(sed -n 's/^SOAPY_VERSION=//p' "$SOAPY_ENV")
        say "==> using the SoapySDR already mirrored in $SYSROOT (${ver:-unknown version}, --fetch to re-sync)"
    else
        fetch_soapy
    fi
    soapy_sysroot_ok || die "no aarch64 SoapySDR in $SYSROOT"
    say "==> cross-building libSoapyCariboulite for aarch64 with $CXX"
    BUILD_DIR="$MODULE_DIR/build"
    CARIBOU_BUILD="${CARIBOULITE_BUILD:-$REPO_ROOT/software/libcariboulite/build}"
    MAKE_ARGS=(
        "CROSS_COMPILE=$CROSS_COMPILE_PREFIX"
        "SOAPY_CFLAGS=-I$SOAPY_INCLUDE"
        "SOAPY_LIBS=-L$SOAPY_LIBDIR -Wl,-rpath-link,$SOAPY_LIBDIR -lSoapySDR"
    )
    JOBS="$(nproc)"
else
    say "==> natively building libSoapyCariboulite on $(uname -m) (-j$MAKE_JOBS)"
    BUILD_DIR="$MODULE_DIR/build"
    CARIBOU_BUILD="${CARIBOULITE_BUILD:-$REPO_ROOT/software/libcariboulite/build}"
    MAKE_ARGS=()
    JOBS="$MAKE_JOBS"
fi

[ -f "$CARIBOU_BUILD/libcariboulite.a" ] || die \
    "libcariboulite archives missing in $CARIBOU_BUILD -- run 'make libcariboulite' first"

IIR_SO=""
IIR_SYSTEM=0
if [ "$USE_IIR" -eq 1 ]; then
    for cand in "$CARIBOU_BUILD/src/iir/libiir.so" "$SYSROOT/usr/lib/aarch64-linux-gnu/libiir.so"; do
        [ -e "$cand" ] && { IIR_SO="$cand"; break; }
    done
    if [ -z "$IIR_SO" ] && [ "$MODE" = native ] &&
       ls /usr/lib/libiir.so* /usr/lib/*/libiir.so* /usr/local/lib/libiir.so* >/dev/null 2>&1; then
        IIR_SYSTEM=1
        say "==> using the installed system libiir (nothing to stage)"
    fi
    [ -n "$IIR_SO" ] || [ "$IIR_SYSTEM" -eq 1 ] || die \
        "USE_IIR needs libiir: none in $CARIBOU_BUILD/src/iir or $SYSROOT -- build the "\
"vendored libcariboulite/src/iir into that tree, or leave USE_IIR off"
fi

make -C "$MODULE_DIR" -j"$JOBS" \
     BUILD_DIR="$(realpath --relative-to="$MODULE_DIR" "$BUILD_DIR")" \
     CARIBOULITE_BUILD="$CARIBOU_BUILD" \
     USE_IIR="$USE_IIR" \
     ${MAKE_ARGS[@]+"${MAKE_ARGS[@]}"}

SO="$BUILD_DIR/libSoapyCariboulite.so"
[ -f "$SO" ] || die "build finished but $SO is missing"
file "$SO" >&2
# build/ is shared with the target's native build: refuse to stage a module that
# was not produced for aarch64
arch="ARM aarch64"
[ "$MODE" = native ] && arch="$(uname -m | sed 's/^aarch64$/ARM aarch64/;s/^x86_64$/x86-64/')"
file "$SO" | grep -q "$arch" || die "$SO is not a $arch module -- stale build tree (run with --clean)"
"${CROSS_COMPILE_PREFIX}readelf" -d "$SO" 2>/dev/null | grep -E 'NEEDED|RPATH|RUNPATH' | sed 's/^/    /' || true

if [ "$STAGE" -eq 0 ]; then
    say "==> built: $SO (staging skipped)"
    exit 0
fi

PREFIX="$(realpath -m "$PREFIX")"
say "==> staging the module into $PREFIX"
mkdir -p "$PREFIX"
# cp -f (not -a): the NAS mount refuses permission preservation
rm -f "$PREFIX/libSoapyCariboulite.so"
cp -f "$SO" "$PREFIX/libSoapyCariboulite.so"
chmod 755 "$PREFIX/libSoapyCariboulite.so"

# the iir filters are an external library: the '$ORIGIN' RUNPATH only helps if the
# .so sits next to the module, so stage it too
if [ -n "$IIR_SO" ]; then
    for cand in "$IIR_SO"*; do
        [ -e "$cand" ] || continue
        cp -f "$cand" "$PREFIX/"
        say "==> staged $(basename "$cand") (used by the RX digital filters)"
    done
fi

say "==> done. On the target:"
say "    \$HOME/cariboulite/release/launch_soapy_server.sh"
