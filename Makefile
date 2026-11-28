######################
# Targets:
#   make [all]        build everything and populate release/
#   make firmware     build top.bin only
#   make software     the whole software/ stack: builds it and stages the results
#                     into release/ (SOAPY=0 skips the SoapySDR module). On the
#                     host the cross module build first mirrors the target's
#                     SoapySDR dev files into $(SYSROOT); native builds use the
#                     installed libsoapysdr-dev and touch no sysroot.
#   make driver       build smi_stream_dev.ko only (driver/Makefile runs kbuild:
#                     this machine's headers when native, the sysroot's when cross)
#   make clean        clean sub-projects + release/
#   make help
#

REPO_ROOT  := $(shell pwd)
RELEASE_DIR:= $(REPO_ROOT)/release
SCRIPTS    := $(REPO_ROOT)/scripts
TARGET     ?= pi@sdrpy
SYSROOT    ?= $(REPO_ROOT)/rpi-sysroot
FETCH      ?= 0
KERNEL_ENV := $(SYSROOT)/kernel-headers.env

# CROSS / CROSS_COMPILE / CC / CXX / BUILD_JOBS of this machine. $(shell) turns
# the script's lines into words, so each assignment gets its own eval.
BUILD_FLAGS := $(shell $(SCRIPTS)/build-flags.sh $(if $(MODE),--$(MODE)))
$(if $(BUILD_FLAGS),,$(error "scripts/build-flags.sh returned nothing -- see its error above"))
$(foreach flag,$(BUILD_FLAGS),$(eval $(flag)))

# the driver: driver/Makefile + driver/Kbuild run kbuild (also on the target),
# 'make release' stages this output.
KO_SRC     := driver/build/smi_stream_dev.ko

.PHONY: all release release_dir firmware firmware/top.bin software driver help scripts

# SOAPY=0 skips the SoapySDR module (e.g. no target to read the SoapySDR dev files
# from); the choice is only forwarded to software/Makefile, which owns the module
SOAPY ?= 0
ARTIFACTS := firmware driver software scripts

all: release

release: $(ARTIFACTS) | release_dir
	@echo "==> release/ contents:"
	@ls -l $(RELEASE_DIR)

release_dir:
	@mkdir -p $(RELEASE_DIR)

scripts: $(SCRIPTS)/reload_kernel_module.sh $(SCRIPTS)/launch_soapy_server.sh | release_dir
	@cp -f $(SCRIPTS)/reload_kernel_module.sh $(RELEASE_DIR)/reload_kernel_module.sh
	@cp -f $(SCRIPTS)/launch_soapy_server.sh $(RELEASE_DIR)/launch_soapy_server.sh
	@chmod 755 $(RELEASE_DIR)/launch_soapy_server.sh

# firmware
firmware: release/top.bin

firmware/top.bin:
	$(MAKE) -C firmware top.bin

release/top.bin: firmware/top.bin | release_dir
	@cp -f firmware/top.bin $@

software:
	$(MAKE) -C software all RELEASE_DIR=$(RELEASE_DIR) SOAPY=$(SOAPY) \
		TARGET=$(TARGET) SYSROOT=$(SYSROOT) \
		$(if $(filter 1 y yes on,$(FETCH) $(F)),FETCH=1)


# read at recipe time, so a header fetch in this same run is already visible
kernel_var = $(shell sed -n 's/^$(1)=//p' $(KERNEL_ENV) 2>/dev/null | head -n1)

DRIVER_XFLAGS = $(if $(filter 1,$(CROSS)),KDIR=$(call kernel_var,KERNEL_BUILD_DIR) ARCH=$(call kernel_var,KERNEL_ARCH) CROSS_COMPILE=$(call kernel_var,CROSS_COMPILE) KERNEL_CC=$(call kernel_var,CROSS_COMPILE)gcc)

driver: release/smi_stream_dev.ko

release/smi_stream_dev.ko: $(KO_SRC)
	cp -f $(KO_SRC) $(RELEASE_DIR)/

$(KO_SRC): $(if $(filter 1,$(CROSS)),$(KERNEL_ENV))
	$(MAKE) -C driver $(DRIVER_XFLAGS)

# one rsync of the target's kernel headers per sysroot; FETCH=1 / F=1 makes that
# file target phony again, so it re-syncs.
.PHONY: $(if $(filter 1 y yes on,$(FETCH) $(F)),$(KERNEL_ENV))
$(KERNEL_ENV):
	$(SCRIPTS)/fetch-kernel-headers.sh --target=$(TARGET) --sysroot=$(SYSROOT)

clean:
	@echo "==> cleaning firmware"
	-$(MAKE) -C firmware clean
	@echo "==> cleaning software/ (flash_fpga, tx_test, rx_test, libcariboulite, libsoapycariboulite)"
	-$(MAKE) -C software clean
	@echo "==> cleaning driver"
	-$(MAKE) -C driver clean
	@echo "==> removing $(RELEASE_DIR)"
	@rm -rf $(RELEASE_DIR)

help:
	@grep -E '^#(   |  )' Makefile | sed 's/^#//'
