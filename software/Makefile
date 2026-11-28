#
# software/ -- the build of everything in this folder.
#
# This file owns the software/ layout: one build/ tree per project, how each
# project is configured and compiled (cmake for libcariboulite and the three
# tools, the project's own Makefile for the SoapySDR module), and the order they
# need: the library goes first, since the tools link its shared library and the
# module links the static archives it leaves in its build tree.
# The top-level Makefile only asks for 'all' and points RELEASE_DIR at release/.
#
# scripts/build-flags.sh describes the machine: native (the target itself / any
# aarch64 box) or cross (aarch64 build from an x86_64 host), its compilers, and
# the parallelism that is safe there. MODE=native|cross overrides the detection.
# Each build/ tree holds one toolchain's objects, so switching machine or
# compiler means a 'make clean' first: this is one build flow per checkout, not
# a tree shared between the host and the target.
#
# Targets:
#   make [all]                  libcariboulite, flash_fpga, tx_test, rx_test,
#                               libSoapyCariboulite (SOAPY=0 skips the module)
#   make libcariboulite         C/C++ API library (libcariboulite.so + .a)
#   make flash_fpga             FPGA uploader          (software/flash_fpga)
#   make tx_test                TX stream tester       (software/tx_test)
#   make rx_test                RX stream tester       (software/rx_test)
#                               (the three tools link libcariboulite.so, see
#                               software/cmake/cariboulite-link.cmake)
#   make libsoapycariboulite    SoapySDR module (needs the libcariboulite archives;
#                               SoapySDR comes from pkg-config natively, or from
#                               the target's files mirrored in $(SYSROOT))
#   make clean                  remove every build/ tree of this folder
#
# Variables:
#   RELEASE_DIR=DIR   stage the built artifacts into DIR (what the top level
#                     passes); without it this only builds
#   MODE=native|cross force the build mode (default: scripts/build-flags.sh)
#   CROSS_COMPILE=..  cross tool prefix (default aarch64-linux-gnu-)
#   MAKE_JOBS=N       native parallelism (default 2: the Pi OOMs above)
#   APPS=0/1          libcariboulite helper executables (default: native only)
#   ZMQ=0/1           libcariboulite libzmq sources   (default: native only)
#   SOAPY=0           skip the SoapySDR module in 'all'
#   USE_IIR=1         module: the iir1 RX filters (needs an aarch64 libiir)
#   SYSROOT=DIR       cross sysroot (default: <repo>/rpi-sysroot)
#   TARGET=user@host  where the SoapySDR dev files are mirrored from
#   FETCH=1           re-sync those files before building
#

REPO_ROOT := $(abspath $(CURDIR)/..)
SCRIPTS   := $(REPO_ROOT)/scripts
SYSROOT   ?= $(REPO_ROOT)/rpi-sysroot
TARGET    ?= pi@sdrpy

# CROSS / CROSS_COMPILE / CC / CXX / BUILD_JOBS of this machine. $(shell) turns
# the script's lines into words, so each assignment gets its own eval.
BUILD_FLAGS := $(shell $(SCRIPTS)/build-flags.sh $(if $(MODE),--$(MODE)))
$(if $(BUILD_FLAGS),,$(error "scripts/build-flags.sh returned nothing -- see its error above"))
$(foreach flag,$(BUILD_FLAGS),$(eval $(flag)))

RELEASE_DIR ?=
TOOLS       := flash_fpga tx_test rx_test
LIB_BUILD   := $(CURDIR)/libcariboulite/build
MODULE      := libsoapycariboulite
MODULE_SO   := $(CURDIR)/$(MODULE)/build/libSoapyCariboulite.so
SOAPY_ENV   := $(SYSROOT)/soapysdr.env

# the cross build stays library-only: the helper executables and the libzmq
# based production / LCD sources would need aarch64 copies of libzmq
APPS ?= $(if $(filter 1,$(CROSS)),0,1)
ZMQ  ?= $(APPS)

# the parallelism lives in cmake / the sub-makes (-j$(BUILD_JOBS)), never here:
# two recipes of this file running at once would share one build/ tree
.NOTPARALLEL:

.PHONY: all libcariboulite $(TOOLS) libsoapycariboulite clean \
        clean-libcariboulite clean-tools clean-libsoapycariboulite help

all: libcariboulite $(TOOLS) $(if $(filter 0 n no off,$(SOAPY)),,libsoapycariboulite)

# $(call cmake_build,<project>,<extra cmake arguments>)
# cross: that project's own aarch64-toolchain.cmake; native: plain cmake.
# cmake owns the dependency tracking inside build/, so re-running a build that
# has nothing to do costs a configure pass and nothing else.
define cmake_build
	cmake -S $(CURDIR)/$(1) -B $(CURDIR)/$(1)/build \
		$(if $(filter 1,$(CROSS)),\
		-DCMAKE_TOOLCHAIN_FILE=$(CURDIR)/$(1)/aarch64-toolchain.cmake \
		-DCROSS_COMPILE=$(CROSS_COMPILE)) \
		$(2)
	cmake --build $(CURDIR)/$(1)/build -j$(BUILD_JOBS)
endef

# $(call stage,<artifact>): a no-op unless RELEASE_DIR was given, which is how
# the top level collects the results without knowing this folder's layout
stage = @if [ -n "$(RELEASE_DIR)" ]; then \
		mkdir -p "$(RELEASE_DIR)" && cp -f $(1) "$(RELEASE_DIR)/" && \
		chmod 755 "$(RELEASE_DIR)/$(notdir $(1))"; \
	fi

# $(call env_var,<VAR>,<env file>): one value out of a generated *.env file, read
# when the recipe runs (a fetch done earlier in the same make run is visible)
env_var = $(shell sed -n 's/^$(1)=//p' $(2) 2>/dev/null | head -n1)

libcariboulite:
	$(call cmake_build,libcariboulite,\
		-DCARIBOULITE_BUILD_APPS=$(APPS) -DCARIBOULITE_BUILD_ZMQ=$(ZMQ))
	$(call stage,$(LIB_BUILD)/libcariboulite.so)

# the library rule runs first: the tools link the libcariboulite.so it leaves
# in its build tree (software/cmake/cariboulite-link.cmake)
$(TOOLS): libcariboulite
	$(call cmake_build,$@,-DCARIBOULITE_BUILD=$(LIB_BUILD))
	$(call stage,$(CURDIR)/$@/build/$@)

# links the static archives of the libcariboulite build tree too. The project's
# own Makefile does the compiling; the only thing decided here is where SoapySDR
# comes from: its Makefile's pkg-config probe when this machine is the target,
# the mirrored files when it is not.
# cross: SoapySDR comes from the mirrored target files instead of pkg-config.
# Deferred on purpose: the env file may have been fetched by this very run.
SOAPY_INC    = $(call env_var,SOAPY_INCLUDE,$(SOAPY_ENV))
SOAPY_LIBDIR = $(call env_var,SOAPY_LIBDIR,$(SOAPY_ENV))
SOAPY_XFLAGS = $(if $(filter 1,$(CROSS)),CROSS_COMPILE=$(CROSS_COMPILE) SOAPY_CFLAGS=-I$(SOAPY_INC) SOAPY_LIBDIR=$(SOAPY_LIBDIR))

libsoapycariboulite: libcariboulite $(if $(filter 1,$(CROSS)),$(SOAPY_ENV))
	$(MAKE) -C $(MODULE) CARIBOULITE_BUILD=$(LIB_BUILD) USE_IIR=$(USE_IIR) $(SOAPY_XFLAGS)
	$(call stage,$(MODULE_SO))

# one rsync of the target's SoapySDR headers + libSoapySDR.so per sysroot; the
# env file it leaves behind is what says whether that already happened. FETCH=1
# turns that file target back into a phony one, so it re-syncs. Cross only: the
# target builds the module against its own libsoapysdr-dev (pkg-config).
.PHONY: $(if $(filter 1 y yes on,$(FETCH) $(F)),$(SOAPY_ENV))
$(SOAPY_ENV):
	@$(SCRIPTS)/fetch-soapysdr.sh --sysroot=$(SYSROOT) $(if $(TARGET),--target=$(TARGET))

clean: clean-libcariboulite clean-tools clean-libsoapycariboulite

clean-libcariboulite:
	@rm -rf $(LIB_BUILD)

clean-tools:
	@rm -rf $(addprefix $(CURDIR)/,$(addsuffix /build,$(TOOLS)))

clean-libsoapycariboulite:
	@$(MAKE) -C $(MODULE) clean

help:
	@grep -E '^#(   |  )' Makefile | sed 's/^#//'
