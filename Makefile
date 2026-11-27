#
# Top-level build Makefile -- HOST-side build of the shippable artifacts.
#
# Builds (all cross-compiled / produced on the host):
#   release/top.bin            FPGA bitstream   (firmware/, via yosys+nextpnr+icepack)
#   release/flash_fpga         FPGA uploader    (software/flash_fpga, cross build,
#                             links release/libcariboulite.so through $ORIGIN)
#   release/tx_test            TX stream tester (software/tx_test, cross build,
#                             links release/libcariboulite.so through $ORIGIN)
#   release/rx_test            RX stream tester (software/rx_test, cross build,
#                             links release/libcariboulite.so through $ORIGIN)
#   release/smi_stream_dev.ko  kernel module    (driver/, cross kbuild vs rpi-sysroot headers)
#   release/libcariboulite.so    C/C++ API library (software/libcariboulite, cross build)
#   release/libSoapyCariboulite.so SoapySDR module (software/libsoapycariboulite, cross build)
#   release/reload_kernel_module.sh  module reload helper (copied from scripts/, runnable on target)
#   release/launch_soapy_server.sh   SoapySDR server launcher (points the server and
#                                    the loader at release/, no environment to set up)
#
# Nothing is installed system-wide: release/ is the single flat tree the target
# uses (LD_LIBRARY_PATH=$HOME/cariboulite/release). Headers are not copied:
# consumers take them from software/libcariboulite/src, also shared with the target.
#
# Targets:
#   make [all]        build everything and populate release/
#   make firmware     build top.bin only
#   make release/top.bin  build top.bin and stage it as release/top.bin
#   make release_dir  just create the empty release/ directory
#   make flash_fpga   build + stage the flash_fpga binary
#   make tx_test      build + stage the tx_test binary
#   make rx_test      build + stage the rx_test binary
#   make libcariboulite  build + stage libcariboulite (shared and static)
#   make software/<project>/build/<artifact>  build it only, no staging
#   make libsoapycariboulite  build + stage the SoapySDR module (SOAPY=0 skips it)
#   make release/libSoapyCariboulite.so  build it, then stage it as such
#   make driver       build smi_stream_dev.ko only
#   make release      re-collect artifacts into release/ (no rebuild)
#   make clean        clean sub-project outputs + release/
#
# Notes:
#   - firmware/top.bin is a phony target that only delegates to firmware/Makefile,
#     which owns the yosys/nextpnr/icepack dependency tracking. release/top.bin
#     depends on it and copies it with a plain cp: the FPGA build and the release/
#     staging stay separate steps, and make alone decides when to run each.
#   - the software/ artifacts work the same way: a phony target named after the
#     build output (software/libcariboulite/build/libcariboulite.so, ...), which
#     only delegates to software/Makefile, and a release/<artifact> target that
#     depends on it and copies. software/Makefile owns how each one is built
#     (scripts/build-*.sh, native/cross detected by host architecture); the
#     phony prerequisite is what makes the sub-make run on every request, cmake
#     is then what decides what has to be compiled again.
#   - release_dir creates release/; every target that stages into it takes it as
#     an order-only prerequisite (so the directory's own mtime never makes the
#     dependents look stale).
#   - top.bin needs yosys, nextpnr-ice40, icepack on the host.
#   - the bitstream is never embedded in the software: release/flash_fpga uploads
#     release/top.bin to the FPGA, and libcariboulite only programs a .bin path it
#     is given (or just checks that the logic is already up). So rebuilding the
#     bitstream does not recompile libcariboulite.
#   - the driver needs gcc-aarch64-linux-gnu and the target kernel headers;
#     scripts/build-driver.sh auto-fetches them from the target (pi@sdrpy)
#     into rpi-sysroot/ on first use. Pass F=1 / FETCH=1 to force a re-fetch.
#   - the standalone tools need cmake + gcc/g++-aarch64-linux-gnu (see
#     scripts/build-standalone.sh; on an aarch64 host they build natively).
#     That script takes an exclusive lock and fails rather than wait, so the
#     three stay chained with order-only prerequisites: a parallel 'make -j'
#     cannot start two of them at once. All three link libcariboulite.so
#     (software/cmake/cariboulite-link.cmake), so the library build is the head
#     of that chain and no tool may run build-libcariboulite.sh concurrently.
#   - libcariboulite cross-compiles with gcc/g++-aarch64-linux-gnu, through
#     software/Makefile -> scripts/build-libcariboulite.sh. Only the library
#     targets are built that way: the helper executables and the libzmq based
#     production/LCD sources stay out, so no external aarch64 library is needed
#     on the host.
#     release/ only gets libcariboulite.so, no headers are copied: the internal
#     static archives stay in software/libcariboulite/build,
#     which is what libsoapycariboulite points CARIBOULITE_BUILD at.
#   - release/tx_test, release/rx_test and release/flash_fpga are linked against
#     libcariboulite.so with a '$ORIGIN' RUNPATH: release/ is a self-contained
#     tree, and running them from anywhere else falls back to
#     software/libcariboulite/build (also shared with the target). No shipped
#     tool needs LD_LIBRARY_PATH.
#   - libSoapyCariboulite.so cross-compiles too, against the target's SoapySDR
#     dev files mirrored into rpi-sysroot/ (FETCH=1 / F=1 forces a re-sync, and
#     scripts/build-soapycariboulite.sh --fetch does the same on its own). The
#     target needs libsoapysdr-dev installed. Like every other software/ artifact
#     it is built here through software/Makefile (--no-install) and staged by the
#     release/libSoapyCariboulite.so target, so 'make libsoapycariboulite',
#     'make libSoapyCariboulite.so' and 'make release/libSoapyCariboulite.so'
#     all follow the same pattern as the rest. The module links the static
#     libcariboulite archives and gets a '$ORIGIN' RUNPATH, so release/ is a
#     self-contained SoapySDR plugin directory:
#       release/launch_soapy_server.sh   (also staged into release/)
#     The C++ of that module deliberately avoids the constructs whose glibc /
#     libstdc++ symbols are newer on the host than on the target (C23 strtol
#     redirects, iostream library init), so it still loads on the Pi.
#   - on-target builds of the full software/ stack are NOT part of this
#     Makefile (they must run on the Pi; see README / AGENTS.md). They reuse the
#     same <project>/build directories: both flows produce aarch64 objects and
#     the tree is one and the same folder through the NAS mount. Whoever gets
#     there first owns it; scripts/cmake-config.sh (cmake) and the CXX stamp of
#     software/libsoapycariboulite/Makefile (make) detect a tree left by the
#     other machine and build it again instead of mixing objects.
#

REPO_ROOT  := $(shell pwd)
RELEASE_DIR:= $(REPO_ROOT)/release
SCRIPTS    := $(REPO_ROOT)/scripts
TARGET     ?= pi@sdrpy
FETCH      ?= 0
JOBS       ?= $(shell nproc)

# the driver has no Makefile of its own: 'make driver' runs the script and
# release: stages this output.
KO_SRC     := driver/build/smi_stream_dev.ko

.PHONY: all release release_dir clean firmware firmware/top.bin libcariboulite \
        software/libcariboulite/build/libcariboulite.so \
        software/flash_fpga/build/flash_fpga software/tx_test/build/tx_test \
        software/rx_test/build/rx_test \
        software/libsoapycariboulite/build/libSoapyCariboulite.so \
        flash_fpga tx_test rx_test libsoapycariboulite libSoapyCariboulite.so driver help

# SOAPY=0 skips the SoapySDR module (e.g. no target to read the SoapySDR dev files from)
SOAPY ?= 1
ARTIFACTS := firmware flash_fpga tx_test rx_test libcariboulite driver
ifeq ($(filter 0 n no off,$(SOAPY)),)
ARTIFACTS += libsoapycariboulite
endif

all: release

release: $(ARTIFACTS) release/top.bin | release_dir
	@[ -f $(KO_SRC) ] || { echo "driver module missing"; exit 1; }; cp -f $(KO_SRC) $(RELEASE_DIR)/
	@cp -f $(SCRIPTS)/reload_kernel_module.sh $(RELEASE_DIR)/reload_kernel_module.sh
	@cp -f $(SCRIPTS)/launch_soapy_server.sh $(RELEASE_DIR)/launch_soapy_server.sh
	@chmod 755 $(RELEASE_DIR)/launch_soapy_server.sh
	@echo "==> release/ contents:"
	@ls -l $(RELEASE_DIR)

release_dir:
	@mkdir -p $(RELEASE_DIR)

# firmware
firmware: release/top.bin

firmware/top.bin:
	@command -v yosys >/dev/null || { echo "yosys not found -- apt install yosys nextpnr-ice40 icestudio  (or: iverilog)"; exit 1; }
	$(MAKE) -C firmware top.bin

release/top.bin: firmware/top.bin | release_dir
	@cp -f firmware/top.bin $@

libcariboulite: release/libcariboulite.so

software/libcariboulite/build/libcariboulite.so:
	$(MAKE) -C software libcariboulite

release/libcariboulite.so: software/libcariboulite/build/libcariboulite.so | release_dir
	@cp -f software/libcariboulite/build/libcariboulite.so $@

# the standalone tools: one build-standalone.sh run per tool, order-only chained
# because that script holds an exclusive lock. All three link libcariboulite.so
# (software/cmake/cariboulite-link.cmake) with a '$ORIGIN' RUNPATH, so release/
# is a self-contained tree and the library build heads their chain.
flash_fpga: release/flash_fpga

software/flash_fpga/build/flash_fpga: | software/libcariboulite/build/libcariboulite.so
	$(MAKE) -C software flash_fpga

release/flash_fpga: software/flash_fpga/build/flash_fpga | release_dir
	@cp -f software/flash_fpga/build/flash_fpga $@

tx_test: release/tx_test

software/tx_test/build/tx_test: | software/flash_fpga/build/flash_fpga
	$(MAKE) -C software tx_test

release/tx_test: software/tx_test/build/tx_test | release_dir
	@cp -f software/tx_test/build/tx_test $@

rx_test: release/rx_test

software/rx_test/build/rx_test: | software/tx_test/build/tx_test
	$(MAKE) -C software rx_test

release/rx_test: software/rx_test/build/rx_test | release_dir
	@cp -f software/rx_test/build/rx_test $@


# the SoapySDR module: built against the SoapySDR dev files mirrored from the
# target into rpi-sysroot/ (software/Makefile turns FETCH=1 / F=1 into --fetch),
# linked with a '$ORIGIN' RUNPATH and staged flat into release/, which then works
# as a SoapySDR plugin directory. It needs the libcariboulite build tree, hence
# the order-only prerequisite: build-libcariboulite.sh aborts on its lock rather
# than wait, so the two must not run at the same time under 'make -j'.
# 'make libSoapyCariboulite.so' works as an alias.
libsoapycariboulite: release/libSoapyCariboulite.so

software/libsoapycariboulite/build/libSoapyCariboulite.so: | software/libcariboulite/build/libcariboulite.so
	$(MAKE) -C software libsoapycariboulite

release/libSoapyCariboulite.so: software/libsoapycariboulite/build/libSoapyCariboulite.so | release_dir
	@cp -f software/libsoapycariboulite/build/libSoapyCariboulite.so $@

libSoapyCariboulite.so: libsoapycariboulite

driver:
	$(SCRIPTS)/build-driver.sh $(if $(filter 1 y yes on,$(FETCH) $(F)),--fetch)

clean:
	@echo "==> cleaning firmware"
	-$(MAKE) -C firmware clean
	@echo "==> cleaning software/ (flash_fpga, tx_test, rx_test, libcariboulite, libsoapycariboulite)"
	-$(MAKE) -C software clean
	@echo "==> cleaning driver"
	-$(SCRIPTS)/build-driver.sh --clean
	@echo "==> removing $(RELEASE_DIR)"
	@rm -rf $(RELEASE_DIR)

help:
	@grep -E '^#(   |  )' Makefile | sed 's/^#//'
