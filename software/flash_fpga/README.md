# flash_fpga

Minimal standalone utility that does exactly one thing: upload a
CaribouLite FPGA firmware `.bin` file to the on-board Lattice ICE40.
It is the command-line equivalent of pushing `[3]` (Program FPGA),
`[1]` (program from file), `[99]` (quit) in `cariboulite_test_app`.

It only uses the FPGA-programming part of the API (`caribou_fpga` +
`caribou_programming` + `io_utils` + `zf_log`), which it gets by linking the
shared `libcariboulite.so` built by [`../libcariboulite`](../libcariboulite) -
no SoapySDR, no SMI driver involvement.

## Usage

```
sudo flash_fpga [options] [path/to/top.bin]
```

* The `.bin` path is optional - when omitted, `top.bin` is searched for in
  the current directory, then `firmware/top.bin` relative to the current
  directory (same layout as the repo),
  then `/usr/share/cariboulite/top.bin`.
* `-v` enables debug logging, `-h` prints usage.
* Run from the repo root to pick up `firmware/top.bin`, or from `release/`
  (after `make`) to pick up `top.bin`, with no arguments.

The tool performs a hard reset (discarding the running firmware),
programs the bitstream, soft-resets, prints the firmware versions and
puts the RF frontend back to low power - the same sequence as the test
application.

## Building

Recommended: `make -C software flash_fpga` from the repo root - it builds the
library first, then this tool, and decides native (the target / any aarch64
machine) vs cross (x86_64 host) from `scripts/build-flags.sh`
(`MODE=native` / `MODE=cross` forces it). The top-level `make` and
`make software` add the staging step that puts the binary into `release/`.
On-target builds run with `-j2` at most (`BUILD_JOBS=N` overrides): the Pi OOMs
with more compiler parallelism.

The tool links `libcariboulite.so` (the shared rule lives in
`software/cmake/cariboulite-link.cmake`, `-DCARIBOULITE_BUILD=DIR` points it
elsewhere), which `software/Makefile` builds first. The
binary gets a relative RUNPATH,
`$ORIGIN:$ORIGIN/../../libcariboulite/build`, so it finds the library both in the
tree it was built in and in the flat `release/` folder it is staged into; no
`LD_LIBRARY_PATH` is needed either way.

Manually:

```
# the library first (on the target, -j2 there)
cmake -S software/libcariboulite -B software/libcariboulite/build
cmake --build software/libcariboulite/build -j2 -- cariboulite_shared
cmake -S software/flash_fpga -B software/flash_fpga/build
cmake --build software/flash_fpga/build -j2

# on an x86_64 host (needs: apt install cmake gcc-aarch64-linux-gnu
# g++-aarch64-linux-gnu), same build/ trees
cmake -S software/libcariboulite -B software/libcariboulite/build \
      -DCMAKE_TOOLCHAIN_FILE=software/libcariboulite/aarch64-toolchain.cmake \
      -DCARIBOULITE_BUILD_APPS=OFF -DCARIBOULITE_BUILD_ZMQ=OFF
cmake --build software/libcariboulite/build -j -- cariboulite_shared
cmake -S software/flash_fpga -B software/flash_fpga/build \
      -DCMAKE_TOOLCHAIN_FILE=software/flash_fpga/aarch64-toolchain.cmake
cmake --build software/flash_fpga/build -j
```

Both flows configure the same `build/`, which holds whichever toolchain
configured it: clean it (`make -C software clean`) before building from the
other machine.

No target sysroot is needed: the library and this tool only use libc, libm,
libpthread and libstdc++, all present on the Pi.
