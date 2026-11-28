cmake_minimum_required(VERSION 3.15)
project(flash_fpga
        VERSION 1.0.0
        LANGUAGES C
        DESCRIPTION "CaribouLite FPGA .bin flash utility")

set(CMAKE_BUILD_TYPE Release)

# The tool uses the FPGA-programming part of libcariboulite, which it gets by
# linking the shared library built by software/libcariboulite: one library build
# serves flash_fpga, tx_test, rx_test and libsoapycariboulite.
include(${PROJECT_SOURCE_DIR}/../cmake/cariboulite-link.cmake)

include_directories(${LIBCARIBOU_SRC})
add_compile_options(-Wall -Wextra -Wno-unused-variable -Wno-missing-braces)

add_executable(flash_fpga flash_fpga.c)
cariboulite_link(flash_fpga)

install(TARGETS flash_fpga RUNTIME DESTINATION bin)
