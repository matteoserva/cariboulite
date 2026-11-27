# libsoapycariboulite

The SoapySDR driver module of CaribouLite: `make` produces
`build/libSoapyCariboulite.so` from `src/*.cpp`, linking the archives left by the
libcariboulite cmake build. It builds natively on the target (where SoapySDR is
installed) and cross-builds from the host with `make -C software
libsoapycariboulite`: the target's SoapySDR dev files are mirrored into
`rpi-sysroot/` by `scripts/fetch-soapysdr.sh`, and `make software` stages the
result as `release/libSoapyCariboulite.so`.

```
cmake -S ../libcariboulite -B ../libcariboulite/build && cmake --build ../libcariboulite/build -j2
make CARIBOULITE_BUILD=../libcariboulite/build                          # the default
sudo make install                                       # or run with SOAPY_SDR_PLUGIN_PATH=<this>/build

# from the host (see ../../AGENTS.md); the module lands in release/:
cd ../.. && make software                               # SOAPY=0 skips it

# release/ then doubles as the plugin directory ('make' stages a launcher there):
cd release && ./launch_soapy_server.sh
```

The module carries a `'$ORIGIN'` RUNPATH (`RPATH=` to change, `RPATH=` empty to drop),
so the libraries it needs resolve from its own directory: `release/` is a self-contained
`SOAPY_SDR_PLUGIN_PATH`.

The cross build compiles with the host's glibc/libstdc++ headers, which are newer than
the Pi's. The sources therefore parse integers by hand instead of `atoi`/`strtol`/`sscanf`
(glibc >= 2.38 redirects them to the C23 `__isoc23_*` symbols) and stay away from
`<iostream>`/`<sstream>` (libstdc++ >= 14 needs `ios_base_library_init` at load time).
Those symbols do not exist on the target, and the module would fail to `dlopen()`.

`build/` holds whichever toolchain compiled it (host cross or target native).
Clean it before building from the other machine: mixing the objects of two
toolchains in one tree produces a module that does not load.

## The optional iir1 dependency (`USE_IIR`)

The RX analog chain bottoms out at 200 kHz (`cariboulite_radio_rx_bw_200KHz`) and
the sample rate at 400 kSPS, so RX bandwidths below that only exist as software
Butterworth filters applied to the sample stream. Those filters come from the
iir1 library (the vendored `../libcariboulite/src/iir` submodule, or a system
`-liir`) and they cost roughly half a Pi core at 4 MSPS, so they are off by
default:

| | `make` (default) | `make USE_IIR=1` |
|---|---|---|
| external dependency | libcariboulite + SoapySDR only | plus `libiir.so.1` at runtime |
| `listBandwidths(RX)` | 200 kHz .. 2.5 MHz | also 20, 50, 100 kHz |
| `setBandwidth()` below 200 kHz | snapped up to 200 kHz | analog floor + digital low-pass |
| RX sample stream | unfiltered | filtered when a narrow bandwidth is selected |

Requests that are not one of the advertised bandwidths are snapped to the
closest one in both configurations, and `getBandwidth()` reports what was
actually applied.

`USE_IIR=1` needs the submodule checked out and, when there is no
`../libcariboulite/build/src/iir/libiir.*` in the tree, a system iir1: the
`install.sh` "libIIR" step builds and installs it from the submodule.
