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
#   make software/libcariboulite/build/libcariboulite.so  build it, no staging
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
#   - software/libcariboulite/build/libcariboulite.so is the same deal: phony,
#     delegating to software/Makefile, which owns the cmake build of
#     libcariboulite (scripts/build-libcariboulite.sh, native/cross detected by
#     host architecture), and release/libcariboulite.so depends on it and copies.
#     The phony prerequisite is what makes the sub-make run on every request;
#     cmake is then what decides what has to be compiled again.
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
#   - libcariboulite cross-compiles with gcc/g++-aarch64-linux-gnu, through
#     software/Makefile -> scripts/build-libcariboulite.sh. Only the library
#     targets are built that way: the helper executables and the libzmq based
#     production/LCD sources stay out, so no external aarch64 library is needed
#     on the host.
#     release/ only gets libcariboulite.so, no headers are copied: the internal
#     static archives stay in software/libcariboulite/build,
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

# build outputs are re-stamped into release/ from these:
KO_SRC     := driver/build/smi_stream_dev.ko
BIN_SRC    := software/flash_fpga/build/flash_fpga
TX_SRC     := software/tx_test/build/tx_test
RX_SRC     := software/rx_test/build/rx_test

.PHONY: all release release_dir clean firmware/top.bin software/libcariboulite/build/libcariboulite.so flash_fpga tx_test rx_test libsoapycariboulite libSoapyCariboulite.so driver help

# SOAPY=0 skips the SoapySDR module (e.g. no target to read the SoapySDR dev files from)
SOAPY ?= 1
ARTIFACTS := firmware flash_fpga tx_test rx_test libcariboulite driver
ifeq ($(filter 0 n no off,$(SOAPY)),)
ARTIFACTS += libsoapycariboulite
endif

all: release

release: $(ARTIFACTS) release/top.bin | release_dir
	@[ -x $(BIN_SRC) ] || { echo "flash_fpga binary missing"; exit 1; }; cp -f $(BIN_SRC) $(RELEASE_DIR)/flash_fpga
	@[ -x $(TX_SRC) ] || { echo "tx_test binary missing"; exit 1; }; cp -f $(TX_SRC) $(RELEASE_DIR)/tx_test
	@[ -x $(RX_SRC) ] || { echo "rx_test binary missing"; exit 1; }; cp -f $(RX_SRC) $(RELEASE_DIR)/rx_test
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

# flash fpga

flash_fpga:
	$(SCRIPTS)/build-standalone.sh flash_fpga

# all three tools run build-standalone.sh, which holds an exclusive lock:
# chain them so a parallel 'make -j' stays safe
tx_test: | flash_fpga
	$(SCRIPTS)/build-standalone.sh tx_test

rx_test: | tx_test
	$(SCRIPTS)/build-standalone.sh rx_test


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
	@echo "==> cleaning software/ (libcariboulite, libsoapycariboulite)"
	-$(MAKE) -C software clean
	@echo "==> cleaning driver"
	-$(SCRIPTS)/build-driver.sh --clean
	@echo "==> removing $(RELEASE_DIR)"
	@rm -rf $(RELEASE_DIR)

help:
	@grep -E '^#(   |  )' Makefile | sed 's/^#//'
