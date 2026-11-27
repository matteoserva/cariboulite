#!/usr/bin/env bash
#
# build-flags.sh
#
# The build variables of the machine running them: one VAR=value per line, for
# make to read in ($(foreach f,$(shell scripts/build-flags.sh),$(eval $f))) and
# for the other scripts to eval ("eval "$($SCRIPTS/build-flags.sh)"").
#
# It only describes this machine: whether it builds natively for the aarch64
# target or cross-builds for it from an x86_64 host, which compilers that uses,
# and how much compiler parallelism is safe here. What gets built and where the
# build trees live stays in the Makefiles.
#
# Variables printed:
#   CROSS=0|1            1 = cross-building aarch64 (the x86_64 host)
#   CROSS_COMPILE=...    cross tool prefix ('' when native)
#   CC=..., CXX=...      the compilers of that mode
#   BUILD_JOBS=N         safe -j: nproc when cross-building, MAKE_JOBS (default
#                        2) when native -- the Pi has little RAM and more
#                        compiler parallelism OOM-crashes it
#
# Native / cross is taken from the host architecture; --native / --cross forces
# it (make passes MODE=native|cross through as that flag). No tool is run or
# required here, so 'make clean' works without a cross toolchain installed.
#
# Usage: scripts/build-flags.sh [--native|--cross]
#        environment: CROSS_COMPILE=aarch64-linux-gnu-, MAKE_JOBS=2
#
# Host cross deps: apt install cmake gcc-aarch64-linux-gnu g++-aarch64-linux-gnu

set -euo pipefail

PROGRAM_NAME="$(basename "$0")"

usage() {
    cat <<EOF
Usage: $PROGRAM_NAME [--native|--cross]

Print the build variables of this machine (CROSS, CROSS_COMPILE, CC, CXX,
BUILD_JOBS) as make / shell assignments, one per line.

  --native        pretend this is the target (aarch64, no cross prefix)
  --cross         pretend this is the host (aarch64 cross build)
  -h, --help      this help

Environment: CROSS_COMPILE=$CROSS_COMPILE_PREFIX, MAKE_JOBS=$MAKE_JOBS
EOF
}

die() { printf '%s: error: %s\n' "$PROGRAM_NAME" "$*" >&2; exit 1; }

CROSS_COMPILE_PREFIX="${CROSS_COMPILE:-aarch64-linux-gnu-}"
MAKE_JOBS="${MAKE_JOBS:-2}"
MODE=""

while [ $# -gt 0 ]; do
    case "$1" in
        --native)  MODE="native" ;;
        --cross)   MODE="cross" ;;
        -h|--help) usage; exit 0 ;;
        *)         usage >&2; die "unexpected argument: $1" ;;
    esac
    shift
done

if [ -z "$MODE" ]; then
    case "$(uname -m)" in
        aarch64|armv8l) MODE="native" ;;
        *)              MODE="cross" ;;
    esac
fi

if [ "$MODE" = "cross" ]; then
    printf 'CROSS=1\n'
    printf 'CROSS_COMPILE=%s\n' "$CROSS_COMPILE_PREFIX"
    printf 'CC=%sgcc\n'  "$CROSS_COMPILE_PREFIX"
    printf 'CXX=%sg++\n' "$CROSS_COMPILE_PREFIX"
    printf 'BUILD_JOBS=%s\n' "$(nproc)"
else
    printf 'CROSS=0\n'
    printf 'CROSS_COMPILE=\n'
    printf 'CC=gcc\n'
    printf 'CXX=g++\n'
    printf 'BUILD_JOBS=%s\n' "$MAKE_JOBS"
fi
