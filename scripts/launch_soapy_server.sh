#!/bin/sh
#
# launch_soapy_server.sh -- start the SoapySDR server with the CaribouLite module
# that sits next to this script (release/), so no plugin/library setup is needed:
#
#   ./launch_soapy_server.sh                                # SoapySDRServer --bind
#   ./launch_soapy_server.sh --bind=tcp://:55132            # extra server args
#   SOAPY_SERVER=/path/to/SoapySDRServer ./launch_soapy_server.sh
#

self=$0
# follow symlinks ($HOME/cariboulite is one) to get the folder holding the module
resolved=$(readlink -f -- "$self" 2>/dev/null)
[ -n "$resolved" ] && self=$resolved
dir=$(CDPATH= cd -- "$(dirname -- "$self")" && pwd)

SERVER=${SOAPY_SERVER:-SoapySDRServer}
command -v "$SERVER" >/dev/null 2>&1 || {
    echo "$self: '$SERVER' not found -- sudo apt-get install soapyremote-server" >&2
    exit 1
}
[ -f "$dir/libSoapyCariboulite.so" ] ||
    echo "$self: no libSoapyCariboulite.so in $dir, the server will not find CaribouLite" >&2

LD_LIBRARY_PATH="$dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
SOAPY_SDR_PLUGIN_PATH="$dir"
export LD_LIBRARY_PATH SOAPY_SDR_PLUGIN_PATH

# SoapySDRServer without arguments only prints its usage
[ $# -gt 0 ] || set -- --bind

echo "==> $SERVER $*"
echo "    LD_LIBRARY_PATH=$LD_LIBRARY_PATH"
echo "    SOAPY_SDR_PLUGIN_PATH=$SOAPY_SDR_PLUGIN_PATH"

exec "$SERVER" "$@"
