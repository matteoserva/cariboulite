# rx_test

Standalone CaribouLite RX stream test utility. It links the shared
`libcariboulite.so` built by [`../libcariboulite`](../libcariboulite) (no
SoapySDR layer). It is the receive-side twin of [tx_test](../tx_test/README.md).

**This tool never programs the FPGA**. Before touching anything it checks the ICE40 CDONE pin and
refuses to run if the FPGA is not configured (use the `flash_fpga` tool for that).

## Usage

```
sudo rx_test [options] [filename]
```

Received samples are written to `filename` (binary complex int16
interleaved I/Q), or to **stdout** when `filename` is `-` or omitted -
the exact mirror of `tx_test` reading its samples from stdin.

**stdout carries samples only.** Every log line and the per-second
statistics go to stderr, so `rx_test | <consumer>` is a clean sample
stream.

| option | meaning | default |
|--------|---------|---------|
| `-c`   | RX channel (0: low, 1: high) | 0 |
| `-f`   | frequency [Hz] | 915e6 |
| `-r`   | sample rate [SPS]. The modem snaps it, but a kHz/Hz unit bug in its snapping table means any value >= 3000 ends up at 4 MSPS (see the note below) | 4000000 |
| `-g`   | gain 0..69, -1 = agc | -1 (agc) |
| `-b`   | RX bandwidth [Hz] (200k..2.5M, snapped by the modem to its filter set), 0 = follow the sample rate | 0 |
| `-p`   | ppm error (accepted for `tx_test` compatibility; the library has no ppm hook, so it is not applied) | 0 |
| `-n`   | number of samples to read | 0 (read until Ctrl-C) |
| `-t`   | what to do with the samples: 0 = stream out, 1 = null sink, 2 = null sink + preview | 0 |
| `-q`   | quiet: no periodic statistics line | off |

Sink modes (`-t`):

- `0` - stream out: `fwrite()` of every received block to the output file
  or stdout. With a closed pipe the tool reports the write failure and
  stops cleanly (SIGPIPE is ignored, so it does not die silently).
- `1` - null sink: read and discard. Use it for a stream health /
  throughput check without any I/O; the statistics still run.
- `2` - null sink plus a one-time text preview of the first 8 samples
  (I, Q and the SMI sync bit) on stderr: a quick "is the ADC alive" check.

A read that returns nothing at all is a timeout, not an error: the tool warns
once, retries, and gives up after 50 consecutive ones. A small `-n` asks for a
small chunk, for which the library's read timeout is only a few hundred
microseconds, so one or two timeouts at the very start of a run are normal.

Statistics (stderr, once per second unless `-q`):

```
[RX]  3.99 MSPS | rms  -21.4 dBFS | peak 22480 | dc    +3.1/   -1.8 | rssi  -87.0 dBm | gain  21 dB (agc)    | short blocks 12, timeouts 0
```

- `MSPS` - the rate actually delivered by the SMI link, not the commanded one.
- `rms` / `peak` - dBFS against a 32768-count full scale (the firmware
  delivers full range int16_t samples).
- `dc` - mean I / mean Q, in sample counts.
- `rssi` / `gain` - the modem's own RSSI and current (AGC) gain, read over
  SPI while the stream runs, so the RF and digital sides can be compared.
- `short blocks` / `timeouts` - reads that returned less than requested,
  and reads that returned nothing at all (an SMI-side underrun shows up here).
  The ADC stream is continuous, so 50 consecutive timeouts end the run with a
  "Stream stalled" error instead of spinning forever.

Warnings are raised when every sample is zero (RX path delivering nothing).

Unit bug inherited from libcariboulite (shared with `tx_test`): the
`sample_rate_middles[]` and `rx_bandwidth_middles[]` snapping tables are in kHz
while the `_flt` setters are called with Hz, so in practice any `-r` lands on
4 MSPS and any `-b` on the 2.5 MHz filter; `get_rx_bandwidth_flt()` then reads
the bandwidth back as `2500e5`, which is why the `RX up` line prints "250000000
Hz BW". The MSPS in the statistics line is the rate actually delivered over the
SMI link, so it is the number to trust.

Examples:

```
# capture 4M samples to a file:
sudo rx_test -c 1 -f 433125000 -r 400000 -n 4000000 ~/capture_400k.bin

# to stdout / a pipe (the mirror of tx_test's stdin):
sudo rx_test -c 1 -f 433125000 -r 400000 | some_iq_sink
sudo rx_test -f 915e6 -q | socat - tcp-connect:host:9999

# stream health / throughput, no output at all:
sudo rx_test -f 915e6 -t 1

# look at the first samples (is the ADC alive?):
sudo rx_test -f 915e6 -n 40000 -t 2

# capture, then retransmit the same capture (two sequential runs - the
# SMI stream is half-duplex, see below)
sudo rx_test -f 915e6 -n 4000000 -q /tmp/cap.bin
sudo tx_test -f 915e6 -g 0 /tmp/cap.bin
```

## Half-duplex: do not run rx_test and tx_test at the same time

A channel is either TX or RX, never both, and the FPGA SMI stream carries one
direction at a time. Verified on target:

- RX + TX on the same channel: the RX stream stops - read timeouts, then
  `Stream stalled: 50 consecutive read timeouts`.
- RX on one channel while TX runs on the other: the RX rate collapses to
  ~0.2 MSPS with timeouts, or the read fails outright with
  `SMI data synchronization failed`.

So a "loopback" is two runs, the second one starting only after the first has
finished:

```
sudo rx_test -f 915e6 -n 4000000 -q /tmp/cap.bin
sudo tx_test -f 915e6 -g 0 /tmp/cap.bin
```

Piping the samples to a plain consumer (`wc -c`, a file, `socat` to the host) is
fine - it is only `tx_test` on the other end of that pipe that is not.

Only one channel can receive at a time: activating a receive channel
deactivates the other one, as in the rest of the library.

## Building

Recommended: `scripts/build-standalone.sh rx_test` from the repo root -
auto-detects native (target) vs cross (x86_64 host) build, supports
`--clean`, `--deploy` (scp to `pi@sdrpy`) and `-h`. The top-level
`make` / `make rx_test` also builds it into `release/rx_test`.
On-target builds are capped at `-j2` (`MAKE_JOBS=N` to override): the Pi
has little RAM and too much compiler parallelism OOM-crashes it.

The tool links `libcariboulite.so` (the shared rule lives in
`software/cmake/cariboulite-link.cmake`, `-DCARIBOULITE_BUILD=DIR` points it
elsewhere), which the script builds first when its build tree is empty. The
binary gets a relative RUNPATH,
`$ORIGIN:$ORIGIN/../../libcariboulite/build`, so it finds the library both in the
tree it was built in and in the flat `release/` folder it is staged into; no
`LD_LIBRARY_PATH` is needed either way.

Manually:

```
# the library first (on the target, -j2 there)
cmake -S software/libcariboulite -B software/libcariboulite/build
cmake --build software/libcariboulite/build -j2 -- cariboulite_shared
cmake -S software/rx_test -B software/rx_test/build
cmake --build software/rx_test/build -j2

# on an x86_64 host (needs: apt install cmake gcc-aarch64-linux-gnu
# g++-aarch64-linux-gnu), same build/ trees
cmake -S software/libcariboulite -B software/libcariboulite/build \
      -DCMAKE_TOOLCHAIN_FILE=software/libcariboulite/aarch64-toolchain.cmake \
      -DCARIBOULITE_BUILD_APPS=OFF -DCARIBOULITE_BUILD_ZMQ=OFF
cmake --build software/libcariboulite/build -j -- cariboulite_shared
cmake -S software/rx_test -B software/rx_test/build \
      -DCMAKE_TOOLCHAIN_FILE=software/rx_test/aarch64-toolchain.cmake
cmake --build software/rx_test/build -j
```

`build/` is shared by the two flows: a cache written on the other machine is not
reusable, `scripts/cmake-config.sh` wipes and re-configures it (delete `build/`
when configuring by hand).
