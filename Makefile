#
# Top-level build Makefile -- HOST-side build of the shippable artifacts.
#
# Builds (all cross-compiled / produced on the host):
#   release/top.bin            FPGA bitstream   (firmware/, via yosys+nextpnr+icepack)
#   release/flash_fpga         FPGA uploader    (software/flash_fpga, standalone cross build)
#   release/tx_test            TX stream tester (software/tx_test, standalone cross build)
#   release/rx_test            RX stream tester (software/rx_test, standalone cross build)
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
#   make flash_fpga   build the flash_fpga binary only
#   make tx_test      build the tx_test binary only
#   make rx_test      build the rx_test binary only
#   make libcariboulite  build + stage libcariboulite (shared and static)
#   make libsoapycariboulite  build + stage the SoapySDR module (SOAPY=0 skips it)
#   make driver       build smi_stream_dev.ko only
#   make release      re-collect artifacts into release/ (no rebuild)
#   make clean        clean sub-project outputs + release/
#
# Notes:
#   - firmware/top.bin is a phony target that only delegates to firmware/Makefile,
#     which owns the yosys/nextpnr/icepack dependency tracking. release/top.bin
#     depends on it and copies it with a plain cp: the FPGA build and the release/
#     staging stay separate steps, and make alone decides when to run each.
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
#   - the standalone tools need cmake + gcc-aarch64-linux-gnu (see
#     scripts/build-standalone.sh; on an aarch64 host they build natively).
#   - libcariboulite cross-compiles with gcc/g++-aarch64-linux-gnu (see
#     scripts/build-libcariboulite.sh). Only the library targets are built that
#     way: the helper executables and the libzmq based production/LCD sources
#     stay out, so no external aarch64 library is needed on the host.
#     release/ only gets libcariboulite.so, no headers are copied: the internal
#     static archives stay in software/libcariboulite/build-aarch64,
#     which is what libsoapycariboulite points CARIBOULITE_BUILD at.
#   - libSoapyCariboulite.so cross-compiles too, against the target's SoapySDR
#     dev files mirrored into rpi-sysroot/ (FETCH=1 / F=1 forces a re-sync, and
#     scripts/build-soapycariboulite.sh --fetch does the same on its own). The
#     target needs libsoapysdr-dev installed. The module links the static
#     libcariboulite archives and gets a '$ORIGIN' RUNPATH, so release/ is a
#     self-contained SoapySDR plugin directory:
#       release/launch_soapy_server.sh   (also staged into release/)
#     The C++ of that module deliberately avoids the constructs whose glibc /
#     libstdc++ symbols are newer on the host than on the target (C23 strtol
#     redirects, iostream library init), so it still loads on the Pi.
#   - on-target builds of the full software/ stack are NOT part of this
#     Makefile (they must run on the Pi; see README / AGENTS.md).
#

REPO_ROOT  := $(shell pwd)
RELEASE_DIR:= $(REPO_ROOT)/release
SCRIPTS    := $(REPO_ROOT)/scripts
TARGET     ?= pi@sdrpy
FETCH      ?= 0
JOBS       ?= $(shell nproc)

# driver/build-host copies are re-stamped from these:
KO_SRC     := driver/build-host/smi_stream_dev.ko
BIN_SRC    := software/flash_fpga/build-aarch64/flash_fpga
TX_SRC     := software/tx_test/build-aarch64/tx_test
RX_SRC     := software/rx_test/build-aarch64/rx_test
# on a native (aarch64) host, build-standalone.sh uses build/ instead:
BIN_NATIVE := software/flash_fpga/build/flash_fpga
TX_NATIVE  := software/tx_test/build/tx_test
RX_NATIVE  := software/rx_test/build/rx_test

.PHONY: all release release_dir clean firmware firmware/top.bin flash_fpga tx_test rx_test libcariboulite libsoapycariboulite libSoapyCariboulite.so driver help

# SOAPY=0 skips the SoapySDR module (e.g. no target to read the SoapySDR dev files from)
SOAPY ?= 1
ARTIFACTS := firmware flash_fpga tx_test rx_test libcariboulite driver
ifeq ($(filter 0 n no off,$(SOAPY)),)
ARTIFACTS += libsoapycariboulite
endif

all: release

release: $(ARTIFACTS) release/top.bin | release_dir
	@u=$$(for f in $(BIN_SRC) $(BIN_NATIVE); do [ -x "$$f" ] && { echo "$$f"; break; }; done); \
		 [ -n "$$u" ] || { echo "flash_fpga binary missing"; exit 1; }; cp -f "$$u" $(RELEASE_DIR)/flash_fpga
	@u=$$(for f in $(TX_SRC) $(TX_NATIVE); do [ -x "$$f" ] && { echo "$$f"; break; }; done); \
		 [ -n "$$u" ] || { echo "tx_test binary missing"; exit 1; }; cp -f "$$u" $(RELEASE_DIR)/tx_test
	@u=$$(for f in $(RX_SRC) $(RX_NATIVE); do [ -x "$$f" ] && { echo "$$f"; break; }; done); \
		 [ -n "$$u" ] || { echo "rx_test binary missing"; exit 1; }; cp -f "$$u" $(RELEASE_DIR)/rx_test
	@[ -f $(KO_SRC) ] || { echo "driver module missing"; exit 1; }; cp -f $(KO_SRC) $(RELEASE_DIR)/
	@cp -f $(SCRIPTS)/reload_kernel_module.sh $(RELEASE_DIR)/reload_kernel_module.sh
	@cp -f $(SCRIPTS)/launch_soapy_server.sh $(RELEASE_DIR)/launch_soapy_server.sh
	@chmod 755 $(RELEASE_DIR)/launch_soapy_server.sh
	@echo "==> release/ contents:"
	@ls -l $(RELEASE_DIR)

firmware: release/top.bin

firmware/top.bin:
	@command -v yosys >/dev/null || { echo "yosys not found -- apt install yosys nextpnr-ice40 icestudio  (or: iverilog)"; exit 1; }
	$(MAKE) -C firmware top.bin

# staged separately from the rest of release/: a plain copy, no content compare
# and no helper script -- the phony firmware/top.bin prerequisite is what makes
# make re-run this whenever the bitstream may have changed.
# order-only: the directory only has to exist before the copy, its mtime must
# not decide whether release/top.bin is up to date.
release/top.bin: firmware/top.bin | release_dir
	@cp -f firmware/top.bin $@

# the flat tree the target uses; kept phony because a real directory target is
# trivially "up to date" once the directory exists and never notices its removal.
release_dir:
	@mkdir -p $(RELEASE_DIR)

flash_fpga:
	$(SCRIPTS)/build-standalone.sh flash_fpga

# all three tools run build-standalone.sh, which holds an exclusive lock:
# chain them so a parallel 'make -j' stays safe
tx_test: | flash_fpga
	$(SCRIPTS)/build-standalone.sh tx_test

rx_test: | tx_test
	$(SCRIPTS)/build-standalone.sh rx_test

# shared + static libcariboulite; only libcariboulite.so is staged into
# release/ (headers stay in software/libcariboulite/src). It ships no bitstream, so it does not wait for
# the FPGA build.
libcariboulite: | release_dir
	$(SCRIPTS)/build-libcariboulite.sh --prefix $(RELEASE_DIR)

# the SoapySDR module: built against the SoapySDR dev files mirrored from the
# target into rpi-sysroot/, linked with a '$ORIGIN' RUNPATH and staged into
# release/ as release/libSoapyCariboulite.so. Needs the libcariboulite archives.
# 'make libSoapyCariboulite.so' works as an alias.
libsoapycariboulite: libcariboulite | release_dir
	$(SCRIPTS)/build-soapycariboulite.sh --prefix $(RELEASE_DIR) \
		$(if $(filter 1 y yes on,$(FETCH) $(F)),--fetch)

libSoapyCariboulite.so: libsoapycariboulite

driver:
	$(SCRIPTS)/build-driver.sh $(if $(filter 1 y yes on,$(FETCH) $(F)),--fetch)

clean:
	@echo "==> cleaning firmware"
	-$(MAKE) -C firmware clean
	@echo "==> cleaning standalone tools (flash_fpga, tx_test, rx_test)"
	-$(SCRIPTS)/build-standalone.sh all --clean
	@echo "==> cleaning libcariboulite"
	-$(SCRIPTS)/build-libcariboulite.sh --clean
	@echo "==> cleaning libsoapycariboulite"
	-$(SCRIPTS)/build-soapycariboulite.sh --clean
	@echo "==> cleaning driver"
	-$(SCRIPTS)/build-driver.sh --clean
	@echo "==> removing $(RELEASE_DIR)"
	@rm -rf $(RELEASE_DIR)

help:
	@grep -E '^#(   |  )' Makefile | sed 's/^#//'
