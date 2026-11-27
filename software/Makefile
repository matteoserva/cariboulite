
SCRIPTS := $(abspath $(CURDIR)/../scripts)

.PHONY: all libcariboulite libsoapycariboulite clean clean-libcariboulite clean-libsoapycariboulite help

all: libcariboulite

# cmake owns the dependency tracking inside libcariboulite/build: this target is
# phony and always re-runs the build, which is a no-op when nothing changed.
libcariboulite:
	$(SCRIPTS)/build-libcariboulite.sh --no-install

# links the static archives left by the libcariboulite build, so it goes second
libsoapycariboulite: libcariboulite
	$(SCRIPTS)/build-soapycariboulite.sh --no-install \
		$(if $(filter 1 y yes on,$(FETCH) $(F)),--fetch)

clean: clean-libcariboulite clean-libsoapycariboulite

clean-libcariboulite:
	$(SCRIPTS)/build-libcariboulite.sh --clean

clean-libsoapycariboulite:
	$(SCRIPTS)/build-soapycariboulite.sh --clean

help:
	@grep -E '^#(   |  )' Makefile | sed 's/^#//'
