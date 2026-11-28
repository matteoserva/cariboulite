#!/usr/bin/env bash
#
# fetch-soapysdr.sh
#
# Mirror the target's SoapySDR development files into the cross-compile sysroot
# (rpi-sysroot/), the same tree scripts/fetch-kernel-headers.sh fills with the
# kernel headers. software/Makefile cross-builds software/libsoapycariboulite
# against them and reads their location out of rpi-sysroot/soapysdr.env:
#
#   rpi-sysroot/usr/include/SoapySDR/*.h(.hpp)      <- target /usr/include/SoapySDR
#   rpi-sysroot/usr/lib/aarch64-linux-gnu/libSoapySDR.so*
#
# Nothing is built here: the module itself is 'make -C software libsoapycariboulite'.
# Run it again to re-sync after a SoapySDR upgrade on the target (that is what
# 'make FETCH=1' does).
#
# Target side requirement: libsoapysdr-dev (headers + the dev .so symlink).
# Host requirement: rsync, openssh-client.
#
# Usage: scripts/fetch-soapysdr.sh [--target user@host] [--sysroot DIR]
#        environment: TARGET, SYSROOT, SSH_OPTS

set -euo pipefail

PROGRAM_NAME="$(basename "$0")"
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$SCRIPT_DIR/.." && pwd)"

TARGET="${TARGET:-pi@sdrpy}"
SYSROOT="${SYSROOT:-$REPO_ROOT/rpi-sysroot}"

usage() {
    cat <<EOF
Usage: $PROGRAM_NAME [--target user@host] [--sysroot DIR]

Copy the SoapySDR headers and libSoapySDR.so of the target into the sysroot and
write their local paths to <sysroot>/soapysdr.env.

  -t, --target USER@HOST  target ssh address (default: $TARGET, env TARGET)
  -o, --sysroot DIR       sysroot to populate  (default: $SYSROOT, env SYSROOT)
  -h, --help              this help

"--flag value" and "--flag=value" are the same, and an option whose value is
missing or looks like another option is an error: a variable that expanded to
nothing must not silently eat the next flag.

On the target itself nothing is needed: the module builds natively against the
installed libsoapysdr-dev (its Makefile goes through pkg-config). This script is
for the host cross build, which has no SoapySDR of its own.

Environment: TARGET, SYSROOT, SSH_OPTS
Exit codes: 0 ok, 1 local failure, 2 usage, 3 target-side failure (no dev files)
EOF
}

die() { printf '%s: error: %s\n' "$PROGRAM_NAME" "$*" >&2; exit 1; }
badusage() { usage >&2; printf '%s: error: %s\n' "$PROGRAM_NAME" "$*" >&2; exit 2; }
say() { printf '%s\n' "$*" >&2; }
val() { case "${2-}" in ''|-*) badusage "missing value for $1" ;; esac; printf '%s\n' "$2"; }

# --flag=value and --flag value are equivalent after this
split=()
for arg in "$@"; do
    case "$arg" in
        --*=*) split+=("${arg%%=*}" "${arg#*=}") ;;
        *)     split+=("$arg") ;;
    esac
done
set -- "${split[@]}"

while [ $# -gt 0 ]; do
    case "$1" in
        -t|--target)  TARGET=$(val "$1" "${2-}"); shift 2 ;;
        -o|--sysroot) SYSROOT=$(val "$1" "${2-}"); shift 2 ;;
        -h|--help)    usage; exit 0 ;;
        -*)           badusage "unexpected option: $1" ;;
        *)            badusage "unexpected argument: $1" ;;
    esac
done

command -v rsync >/dev/null || die "rsync not found -- apt install rsync"

SSH=(ssh -T -o BatchMode=yes -o ConnectTimeout=10)
if [ -n "${SSH_OPTS:-}" ]; then
    read -r -a _extra_ssh <<<"$SSH_OPTS"
    SSH+=("${_extra_ssh[@]}")
fi

mkdir -p "$SYSROOT"
SYSROOT="$(cd -- "$SYSROOT" && pwd)"
ENVFILE="$SYSROOT/soapysdr.env"

sysroot_of() {
    case "$1" in
        /*) printf '%s%s\n' "$SYSROOT" "$1" ;;
        *)  die "unexpected non-absolute path on target: $1" ;;
    esac
}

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

inc="" lib="" ver=""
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
} > "$ENVFILE"

say "==> $ENVFILE"
say "    headers: $INC_LOCAL"
say "    library: $LIB_LOCAL (${ver:-unknown version})"
