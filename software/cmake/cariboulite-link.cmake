# cariboulite-link.cmake
#
# Included by the software/<tool> projects (flash_fpga, tx_test, rx_test):
# link against the libcariboulite.so that the software/libcariboulite build
# leaves in its build tree, instead of compiling the library sources in.
#
#   CARIBOULITE_BUILD  the libcariboulite build tree, default ../libcariboulite/build
#                      (the one scripts/build-libcariboulite.sh uses on host and
#                      on target, and the one libsoapycariboulite uses too)
#   LIBCARIBOU_SRC     the header/source tree, default ../libcariboulite/src
#
# Headers are not staged: release/ carries the library only.
#
# cariboulite_link(<target>) links that library in and gives the executable a
# relative RUNPATH, so the same binary finds the library both in the tree it was
# built in ($ORIGIN/../../libcariboulite/build) and in the flat release/ folder
# the top-level Makefile stages it into ($ORIGIN). Written as an explicit linker
# flag with cmake's own build-tree RPATH switched off: no absolute path ever
# ends up in a shipped artifact.

if (NOT DEFINED CARIBOULITE_BUILD)
    set(CARIBOULITE_BUILD ${CMAKE_CURRENT_LIST_DIR}/../libcariboulite/build)
endif()
if (NOT DEFINED LIBCARIBOU_SRC)
    set(LIBCARIBOU_SRC ${CMAKE_CURRENT_LIST_DIR}/../libcariboulite/src)
endif()
set(LIBCARIBOU_SO ${CARIBOULITE_BUILD}/libcariboulite.so)

if (NOT EXISTS ${LIBCARIBOU_SRC})
    message(FATAL_ERROR "libcariboulite sources not found at ${LIBCARIBOU_SRC}")
endif()
if (NOT EXISTS ${LIBCARIBOU_SO})
    message(FATAL_ERROR
        "libcariboulite.so not found at ${LIBCARIBOU_SO}"
        " -- build the library first: make -C software libcariboulite")
endif()

add_library(cariboulite SHARED IMPORTED)
set_target_properties(cariboulite PROPERTIES IMPORTED_LOCATION ${LIBCARIBOU_SO})

set(CARIBOULITE_RPATH "$ORIGIN:$ORIGIN/../../libcariboulite/build")

function(cariboulite_link target)
    target_link_libraries(${target} PRIVATE cariboulite rt m pthread)
    set_target_properties(${target} PROPERTIES SKIP_BUILD_RPATH TRUE)
    target_link_options(${target} PRIVATE "LINKER:-rpath,${CARIBOULITE_RPATH}")
endfunction()
