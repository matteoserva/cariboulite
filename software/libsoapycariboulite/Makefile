#
# libsoapycariboulite -- the SoapySDR driver module of CaribouLite.
#
# Produces build/libSoapyCariboulite.so out of src/*.cpp, linking the archives
# that the libcariboulite cmake build leaves in software/libcariboulite/build:
#
#   cmake -S software/libcariboulite -B software/libcariboulite/build
#   cmake --build software/libcariboulite/build -j2
#
# SoapySDR has to be installed where this builds natively; from the host,
# software/Makefile passes SOAPY_CFLAGS/SOAPY_LIBS pointing at the copy of the
# target's SoapySDR headers and libSoapySDR.so that scripts/fetch-soapysdr.sh
# mirrors into rpi-sysroot/. build/ holds whichever toolchain compiled it: 'make
# clean' is what separates the host build from the on-target one.
#
# Targets:
#   make [all]      build build/libSoapyCariboulite.so
#   make install    copy the module into the SoapySDR module path (sudo)
#   make uninstall  remove the installed module
#   make info       print the resolved compiler / library / module paths
#   make clean      remove $(BUILD_DIR)
#
# Variables:
#   CXX=...             compiler (default g++, or $(CROSS_COMPILE)g++)
#   CROSS_COMPILE=...   prefix for a cross build
#   BUILD_DIR=...       build directory (default build)
#   SOAPY_CFLAGS=...    -I of the SoapySDR headers to use instead of pkg-config
#   SOAPY_LIBDIR=DIR    directory of libSoapySDR.so (cross: the sysroot copy)
#   CARIBOULITE_BUILD=  libcariboulite build dir (default ../libcariboulite/build)
#   USE_IIR=1           build the RX digital filters below the 200 kHz analog
#                       floor; needs the iir1 library (the vendored
#                       libcariboulite/src/iir submodule, or a system -liir).
#                       Off by default: the module then only offers the analog
#                       bandwidths and links no external DSP library.
#   RPATH=...           DT_RUNPATH of the module (default '$ORIGIN': shipped
#                       flat next to its libraries in release/)
#   MODULE_DIR=         SoapySDR module directory to install into
#   DESTDIR=            staging root, for packaging
#   VERSION=            version stamped into the module (shown by SoapySDRUtil)
#
#

# MODULE_NAME rather than TARGET: the top level passes TARGET=user@host down to
# every sub-make, and a command line assignment would override a plain ':='
MODULE_NAME := SoapyCariboulite
VERSION     ?= 1.2.0

BUILD_DIR ?= build
SRC_DIR   := src

CROSS_COMPILE ?=
# make predefines CXX=g++, so '?=' would never fire: only replace the default
ifeq ($(origin CXX),default)
CXX := $(CROSS_COMPILE)g++
endif

LIBCARIBOULITE_SRC   := $(abspath $(CURDIR)/../libcariboulite/src)
CARIBOULITE_BUILD    ?= $(abspath $(CURDIR)/../libcariboulite/build)
CARIBOULITE_IIR      := $(CARIBOULITE_BUILD)/src/iir
USE_IIR              ?= 0

# SoapySDR discovery: the cross flow passes SOAPY_CFLAGS / SOAPY_LIBDIR (the
# mirrored target files), everything else falls back to pkg-config, then to a
# bare -lSoapySDR.
ifneq ($(strip $(SOAPY_LIBDIR)),)
    SOAPY_LIBS ?= -L$(SOAPY_LIBDIR) -Wl,-rpath-link,$(SOAPY_LIBDIR) -lSoapySDR
else
    SOAPY_LIBS ?= $(shell pkg-config --libs SoapySDR 2>/dev/null || echo -lSoapySDR)
endif
SOAPY_CFLAGS ?= $(shell pkg-config --cflags SoapySDR 2>/dev/null)
# first "Search path:" line of SoapySDRUtil --info, same as the old cmake module did
MODULE_DIR   ?= $(shell SoapySDRUtil --info 2>/dev/null | awk '/Search path/{print $$3; exit}')

CXXFLAGS ?= -O3 -std=c++11 -fPIC
INCLUDES  = -I$(SRC_DIR) -I$(LIBCARIBOULITE_SRC) $(SOAPY_CFLAGS)
DEFINES  ?=
WARN      = -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
            -Wno-parentheses -Wno-psabi -fvisibility=hidden -fvisibility-inlines-hidden
ALL_CXXFLAGS = $(CXXFLAGS) $(WARN) $(DEFINES) $(INCLUDES)

# libcariboulite.a plus its internal static sub-libraries; the optional iir1
# comes either from the libcariboulite build tree or from the system installation
CARIBOU_AR = $(wildcard $(CARIBOULITE_BUILD)/libcariboulite.a) \
             $(wildcard $(CARIBOULITE_BUILD)/src/*/lib*.a)

ifeq ($(USE_IIR),1)
IIR_CFLAGS = -DCARIBOULITE_ENABLE_IIR -I$(LIBCARIBOULITE_SRC)/iir
# the vendored aarch64 libiir when present (also a link prerequisite), the
# system one otherwise
IIR_FILE   = $(firstword $(wildcard $(CARIBOULITE_IIR)/libiir.a $(CARIBOULITE_IIR)/libiir.so))
IIR_LIB    = $(if $(IIR_FILE),$(IIR_FILE),-liir)
else
IIR_CFLAGS =
IIR_FILE   =
IIR_LIB    =
endif
ALL_CXXFLAGS += $(IIR_CFLAGS)

LDFLAGS ?=
# release/ is flat: resolve the module's direct dependencies from its own
# directory, so it finds libcariboulite.so / libiir.so without LD_LIBRARY_PATH
RPATH     ?= '$$ORIGIN'
ifeq ($(strip $(RPATH)),)
RPATH_FLAG =
else
RPATH_FLAG = -Wl,-rpath,$(RPATH)
endif
LIBS     = -Wl,--start-group $(CARIBOU_AR) $(IIR_LIB) -Wl,--end-group \
           $(SOAPY_LIBS) -lpthread -lrt -lm $(RPATH_FLAG)

SOURCES := $(wildcard $(SRC_DIR)/*.cpp)
HEADERS := $(wildcard $(SRC_DIR)/*.hpp)
OBJECTS := $(patsubst $(SRC_DIR)/%.cpp,$(BUILD_DIR)/%.o,$(SOURCES)) $(BUILD_DIR)/Version.o
MODULE_SO := $(BUILD_DIR)/lib$(MODULE_NAME).so

.PHONY: all clean install uninstall info check-libcariboulite

all: $(MODULE_SO)

# the archives are taken as real prerequisites so that a libcariboulite change
# relinks the module; the check stays order-only, as a phony prerequisite would
# be "remade" on every run and would force the link even with nothing to do
$(MODULE_SO): $(OBJECTS) $(CARIBOU_AR) $(IIR_FILE) | check-libcariboulite
	$(CXX) -shared -o $@ $(OBJECTS) $(LDFLAGS) $(LIBS)
	@echo "==> built $@ (+ $(words $(CARIBOU_AR)) libcariboulite archives)"

check-libcariboulite:
	@test -f $(CARIBOULITE_BUILD)/libcariboulite.a || \
	  { echo "libcariboulite not built: no $(CARIBOULITE_BUILD)/libcariboulite.a"; \
	    echo "build it with: cmake -S ../libcariboulite -B $(CARIBOULITE_BUILD) && cmake --build $(CARIBOULITE_BUILD) -j2"; \
	    exit 1; }

$(BUILD_DIR)/Version.o: $(BUILD_DIR)/Version.cpp | $(BUILD_DIR)
	$(CXX) $(ALL_CXXFLAGS) -c -o $@ $<

# regenerated when this Makefile changes, but rewritten only if VERSION (or the
# module name) actually changed, so its mtime stays stable under clock skew
$(BUILD_DIR)/Version.cpp: Makefile | $(BUILD_DIR)
	@printf '#include <SoapySDR/Modules.hpp>\nstatic const SoapySDR::ModuleVersion register$(MODULE_NAME)Version("$(VERSION)");\n' > $@.new
	@if cmp -s $@.new $@ 2>/dev/null; then rm -f $@.new; else mv -f $@.new $@; fi

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.cpp $(HEADERS) | $(BUILD_DIR)
	$(CXX) $(ALL_CXXFLAGS) -c -o $@ $<

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

install: $(MODULE_SO)
	@test -n "$(MODULE_DIR)" || { echo "no SoapySDR module directory: install SoapySDR or set MODULE_DIR"; exit 1; }
	install -d $(DESTDIR)$(MODULE_DIR)
	install -m 0755 $(MODULE_SO) $(DESTDIR)$(MODULE_DIR)/
	@echo "==> installed $(MODULE_SO) in $(DESTDIR)$(MODULE_DIR)"

uninstall:
	@test -n "$(MODULE_DIR)" || { echo "no SoapySDR module directory: set MODULE_DIR"; exit 1; }
	rm -f $(DESTDIR)$(MODULE_DIR)/lib$(MODULE_NAME).so
	@echo "==> removed $(DESTDIR)$(MODULE_DIR)/lib$(MODULE_NAME).so"

info:
	@echo "CXX            = $(CXX)"
	@echo "ALL_CXXFLAGS   = $(ALL_CXXFLAGS)"
	@echo "USE_IIR        = $(USE_IIR)"
	@echo "LIBS           = $(LIBS)"
	@echo "RPATH          = $(RPATH)"
	@echo "CARIBOU_AR     = $(CARIBOU_AR)"
	@echo "IIR_LIB        = $(IIR_LIB)"
	@echo "MODULE_DIR     = $(MODULE_DIR)"

clean:
	@rm -rf $(BUILD_DIR)
