#
# driver/ -- the smi_stream_dev kernel module.
#
# kbuild does the compiling. This Makefile only mirrors the module sources and
# the kbuild fragment (Kbuild) into $(BUILD_DIR), then runs
#
#   make -C <kernel build dir> ARCH=.. CROSS_COMPILE=.. M=<abs BUILD_DIR> modules
#
# The same flow works on the target (KDIR = its own headers, no cross variables)
# and from the x86_64 host (KDIR = the kernel headers scripts/fetch-kernel-headers.sh
# mirrors into rpi-sysroot/, ARCH/CROSS_COMPILE/CC taken from its env file).
# $(BUILD_DIR) holds one kernel/one toolchain's objects: switching either means
# 'make clean' first.
#
# Targets:
#   make [all]      build $(BUILD_DIR)/smi_stream_dev.ko
#   make clean      remove $(BUILD_DIR)
#   make info       print the resolved kbuild variables
#
# Variables:
#   BUILD_DIR=build           the module build tree (also used on the target)
#   KDIR=/usr/src/linux-headers-$(uname -r)
#                             kernel build directory to compile against
#   ARCH=, CROSS_COMPILE=     kbuild's cross variables ('' = native)
#   KERNEL_CC=...             CC to pass to kbuild: Debian's .kernelvariables
#                             pins CC to the target's gcc flavour, which the host
#                             does not have, so the host passes its own cross gcc
#   SMI_STREAM_EXTRA_CFLAGS=  extra ccflags (test-only hooks; see Kbuild)
#   V=1                       verbose kbuild
#
# Host cross deps: gcc-aarch64-linux-gnu + the mirrored headers.
# On the target: build-essential + linux-headers-$(uname -r).
#

BUILD_DIR ?= build
MODULE    := smi_stream_dev
KDIR      ?= /usr/src/linux-headers-$(shell uname -r)
ARCH      ?=
CROSS_COMPILE ?=
KERNEL_CC ?=
V         ?=

SOURCES := $(wildcard *.c) $(wildcard *.h)
MIRROR  := $(addprefix $(BUILD_DIR)/,$(SOURCES) Kbuild)
KO      := $(BUILD_DIR)/$(MODULE).ko

.PHONY: all modules clean info

all: modules

# the goals after M= are kbuild's, not this file's: only the mirror is done here
modules: $(MIRROR)
	@test -f $(KDIR)/Makefile || { \
		echo "no kernel build tree at $(KDIR): from the host build with 'make driver'"; \
		echo "at the repo root, or pass KDIR=<sysroot>/lib/modules/<ver>/build"; exit 1; }
	$(MAKE) -C $(KDIR) $(if $(ARCH),ARCH=$(ARCH)) $(if $(CROSS_COMPILE),CROSS_COMPILE=$(CROSS_COMPILE)) \
		$(if $(KERNEL_CC),CC=$(KERNEL_CC)) M=$(abspath $(BUILD_DIR)) modules \
		$(if $(SMI_STREAM_EXTRA_CFLAGS),SMI_STREAM_EXTRA_CFLAGS='$(SMI_STREAM_EXTRA_CFLAGS)') $(if $(V),V=1)
	@echo "==> built $(abspath $(KO))"

$(BUILD_DIR)/%: % | $(BUILD_DIR)
	@cp -f $< $@

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

clean:
	@rm -rf $(BUILD_DIR)

info:
	@echo "BUILD_DIR     = $(BUILD_DIR)"
	@echo "KDIR          = $(KDIR)"
	@echo "ARCH          = $(ARCH)"
	@echo "CROSS_COMPILE = $(CROSS_COMPILE)"
	@echo "KERNEL_CC     = $(KERNEL_CC)"
	@echo "SOURCES       = $(SOURCES)"
	@echo "MIRROR        = $(MIRROR)"
