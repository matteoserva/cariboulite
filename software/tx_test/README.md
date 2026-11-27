# tx_test

CaribouLite TX stream test utility. It links the shared **libcariboulite.so**
(no SoapySDR, no static archive): the library build of `software/libcariboulite`
must exist first, which `scripts/build-standalone.sh` and `make -C software
tx_test` take care of.

**This tool never programs the FPGA**. Before touching anything it checks the ICE40 CDONE pin and
refuses to run if the FPGA is not configured (use the `flash_fpga` tool
for that).

## Usage

```
sudo tx_test [options] [filename]
```

By default samples are streamed from `filename` (or `-` for stdin), which
is then required. With `-t` a test pattern is generated internally and no
input is needed at all.

| option | meaning | default |
|--------|---------|---------|
| `-c`   | TX channel (0: low, 1: high) | 0 |
| `-f`   | frequency [Hz] | 915e6 |
| `-r`   | sample rate [SPS] | 4000000 |
| `-g`   | tx power [dBm] (S1G: -14..14, HiF: -12..14) | 0 |
| `-p`   | ppm error | 0 |
| `-n`   | number of samples to write | 0 (stream until end of input) |
| `-t`   | test pattern: 0 = from input, 1 = CW, 2 = NBFM | 0 |
| `-q`   | quiet: no periodic statistics line | off |

All human-readable output - the log, the configuration banner and the
statistics - goes to **stderr**, mirroring `rx_test`, so the input side
(stdin in particular) stays a clean sample stream.

Test patterns (`-t`):

- `1` - continuous wave, via the hardware CW output
  (`cariboulite_radio_set_cw_outputs()`): the modem DAC input is forced to
  constant I/Q, the streamed buffer content is ignored.
- `2` - narrow-band FM: square-wave tone modulating the carrier with
  ±3 kHz deviation, tone frequency stepping through
  400 → 800 → 1000 → 1200 Hz, one step per second, looping. Generated
  with a plain phase accumulator (`fm_fill()`) - it is a test signal, not
  a compliant transmitter.

Examples:

```
# stream a file (int16 complex interleaved I/Q):
sudo tx_test -c 1 -f 433125000 -r 400000 -g 0 ~/starwars_400k.bin

# streaming from a pipe (stops when the pipe closes):
some_iq_source | sudo tx_test -c 1 -f 433125000 -r 400000 -

# continuous wave, no input required:
sudo tx_test -c 1 -f 433125000 -t 1

# NBFM test signal, no input required:
sudo tx_test -c 1 -f 433125000 -t 2
```

Without `-n` the tool streams forever (test patterns) or until the
file/pipe is exhausted (default mode); Ctrl-C always stops it and `-n`
caps the sample count (rounded up to whole native chunks, so a few thousand
samples more may be sent).

## Statistics

At startup the tool logs what the hardware actually got (the modem snaps
the rate, the PA register is modelled):

```
TX up: channel 1, 2439999744.0 Hz (LO 0.0, IF 2439999744.0), 4000000 SPS, 1000000 Hz analog BW, power 0 dBm (cmd 0), state 4, irq 03 (ready 1, trx_err 0, iq_sync ok), pll locked, fpga err 08, native chunk 65536 samples
```
then prints one line per second on stderr (unless `-q`), in the same shape
as `rx_test`:

```
[TX] ch 1 |  3.95 MSPS (  99% of 4.00) | sent 8000000 | rms   -4.8 dBFS | peak 32768 | dc   -16.6/   -1.8 | power   0 dBm | state 4, irq 00 (ready 0, trx_err 0, iq_sync ok), pll locked, fpga err 08 | short blocks 0, timeouts 0
```

- `ch` - the TX channel in use (0 = S1G / low, 1 = HiF / high).
- `MSPS` - the effective rate the driver actually accepted in the last
  window; this is the number to trust, not the `-r` argument.
- `sent` - samples handed to the driver since the start of the run
  (the same number the end-of-run summary reports in full).
- `of %.2f` - that rate as a percentage of the modem's own TX sample rate
  (read back over SPI at startup, printed in the `TX up:` line). Below 90%
  means the input cannot keep up: the TX fifo underruns and the radiated
  signal has gaps - a one-shot warning is logged. Above 100% for the first
  window is normal (the driver fifo is absorbing the initial burst).
- `rms` / `peak` - drive level of the samples being handed over, dBFS
  against a 32768-count full scale, as in `rx_test`. Shown as `n/a (hw cw)`
  with `-t 1`, where the buffer content never reaches the modem DAC.
- `dc` - mean I / mean Q of the same samples, in counts: the baseband DC
  offset that shows up as carrier leakage.
- `power` - the commanded TX power (`TX up:` also shows the modem's own
  estimate from the PA register).
- `state` / `irq` / `pll` / `fpga err` - the hardware side, the values the
  old `cariboulite_radio_debug()` dump showed and more: the modem state
  (4 = TX), the raw MAIN1 irq byte with the flags decoded (`trx_ready`,
  `trx_error` and `iq_sync`, the AT86RF215 I/Q interface sync-fail bit - the
  one that says whether the sample link to the FPGA is in step), the modem
  PLL lock and the FPGA error word. MAIN1 and the FPGA error word are
  read-to-clear, so both are "since the previous report": a non-zero `irq`
  with `ready 0` or an `fpga err` that moves between lines is a real event,
  and `iq_sync FAIL` is also raised as an error line. Reading MAIN1 from the
  tool steals the latch from the library's own irq handler, which is
  harmless once the channel is up (nothing waits on those events while
  streaming) - it is why the readback happens only during the stream.
- `short blocks` / `timeouts` - batches that needed more than one write to get
  through, and writes that returned nothing at all (a full, undrained TX fifo).
  50 consecutive timeouts end the run with a "Stream stalled" error instead
  of spinning forever.

Warnings are raised when the feed rate collapses below the modem rate, when
every sample of the input is zero (transmitting silence), and an error line
when the I/Q interface loses sync.

At the end a one-line summary of the whole run is printed:

```
samples sent: 8000000 in 123 blocks (0 short, 0 timeouts) over 2.0 s => 3.99 MSPS, overall rms -4.8 dBFS, peak 32768
```

## Building

Recommended: `scripts/build-standalone.sh tx_test` from the repo root -
auto-detects native (target) vs cross (x86_64 host) build, supports
`--clean`, `--deploy` (scp to `pi@sdrpy`) and `-h`. It builds
`software/libcariboulite` first when its build tree has no `libcariboulite.so`
yet. On-target builds are capped at `-j2` (`MAKE_JOBS=N` to override): the Pi
has little RAM and too much compiler parallelism OOM-crashes it.

The tool links `libcariboulite.so` through the shared rule in
`software/cmake/cariboulite-link.cmake` and gets a relative RUNPATH,
`$ORIGIN:$ORIGIN/../../libcariboulite/build`, so it finds the library both in the
tree it was built in and in the flat `release/` folder it is staged into - no
`LD_LIBRARY_PATH` needed either way.

Manually:

```
# on the target
cmake -S software/libcariboulite -B software/libcariboulite/build
cmake --build software/libcariboulite/build -j2 -- cariboulite_shared
cmake -S software/tx_test -B software/tx_test/build
cmake --build software/tx_test/build -j2

# on an x86_64 host (needs: apt install cmake gcc-aarch64-linux-gnu
# g++-aarch64-linux-gnu), same build/
cmake -S software/libcariboulite -B software/libcariboulite/build \
      -DCMAKE_TOOLCHAIN_FILE=software/libcariboulite/aarch64-toolchain.cmake \
      -DCARIBOULITE_BUILD_APPS=OFF -DCARIBOULITE_BUILD_ZMQ=OFF
cmake --build software/libcariboulite/build -j -- cariboulite_shared
cmake -S software/tx_test -B software/tx_test/build \
      -DCMAKE_TOOLCHAIN_FILE=software/tx_test/aarch64-toolchain.cmake
cmake --build software/tx_test/build -j
```

`build/` is shared by the two flows: a cache written on the other machine is not
reusable, `scripts/cmake-config.sh` wipes and re-configures it (delete `build/`
when configuring by hand).
