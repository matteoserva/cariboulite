# libsoapycariboulite

The SoapySDR driver module of CaribouLite: `make` produces
`build/libSoapyCariboulite.so` from `src/*.cpp`, linking the archives left by the
libcariboulite cmake build. It is a target-side build (SoapySDR must be
installed where this builds).

```
cmake -S ../libcariboulite -B ../libcariboulite/build && cmake --build ../libcariboulite/build -j2
make CARIBOULITE_BUILD=../libcariboulite/build          # or build-aarch64 when cross built
sudo make install                                       # or run with SOAPY_SDR_PLUGIN_PATH=<this>/build
```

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
