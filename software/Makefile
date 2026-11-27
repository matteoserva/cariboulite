#
# software/ build: how the sub-projects of this folder are built. The top-level
# Makefile delegates here and stages the results into release/ itself, so every
# build here runs --no-install. Each project keeps one build/ directory, shared
# by the host cross build and the on-target native one (scripts/cmake-config.sh
# and the CXX stamp of libsoapycariboulite/Makefile detect a tree left by the
# other machine and start over).
#
# Targets:
#   make [all]          flash_fpga, tx_test, rx_test, libcariboulite
#   make flash_fpga      FPGA uploader          (software/flash_fpga)
#   make tx_test         TX stream tester       (software/tx_test)
#   make rx_test         RX stream tester       (software/rx_test)
#                       (the three tools link libcariboulite.so, see
#                       software/cmake/cariboulite-link.cmake)
#   make libcariboulite  C/C++ API library      (libcariboulite/build/libcariboulite.so + .a)
#   make libsoapycariboulite  SoapySDR module   (libsoapycariboulite/build/libSoapyCariboulite.so;
#                       needs the libcariboulite build tree, built first)
#   make clean           remove all the build/ directories
#
# Variables (read from the environment by the scripts):
#   CROSS_COMPILE=...   cross prefix (default aarch64-linux-gnu-)
#   MAKE_JOBS=...       native parallelism (default 2: the Pi OOMs above)
#   TARGET=user@host    where the SoapySDR dev files are fetched from
#   FETCH=1             re-sync those files before building
#

SCRIPTS := $(abspath $(CURDIR)/../scripts)

.PHONY: all libcariboulite libsoapycariboulite flash_fpga tx_test rx_test \
        clean clean-standalone clean-libcariboulite clean-libsoapycariboulite help

all: flash_fpga tx_test rx_test libcariboulite

# cmake owns the dependency tracking inside each build/: these targets are phony
# and always re-run the build, which is a no-op when nothing changed.
libcariboulite:
	$(SCRIPTS)/build-libcariboulite.sh --no-install

# links the static archives left by the libcariboulite build, so it goes second
libsoapycariboulite: libcariboulite
	$(SCRIPTS)/build-soapycariboulite.sh --no-install \
		$(if $(filter 1 y yes on,$(FETCH) $(F)),--fetch)

# build-standalone.sh holds an exclusive lock and fails rather than wait: call
# one tool at a time, or 'all' (the top level chains them for 'make -j').
# All three tools link libcariboulite.so: the top level chains the library build
# in front of them, and build-standalone.sh runs that build itself when its build
# tree is empty. No dependency is declared here, or 'make -j' would start two
# build-libcariboulite.sh runs and one of them would die on its lock.
flash_fpga:
	$(SCRIPTS)/build-standalone.sh flash_fpga

tx_test:
	$(SCRIPTS)/build-standalone.sh tx_test

rx_test:
	$(SCRIPTS)/build-standalone.sh rx_test

clean: clean-standalone clean-libcariboulite clean-libsoapycariboulite

clean-standalone:
	$(SCRIPTS)/build-standalone.sh all --clean

clean-libcariboulite:
	$(SCRIPTS)/build-libcariboulite.sh --clean

clean-libsoapycariboulite:
	$(SCRIPTS)/build-soapycariboulite.sh --clean

help:
	@grep -E '^#(   |  )' Makefile | sed 's/^#//'
