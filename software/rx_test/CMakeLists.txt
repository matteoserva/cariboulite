cmake_minimum_required(VERSION 3.15)
project(rx_test
        VERSION 1.0.0
        LANGUAGES C
        DESCRIPTION "CaribouLite RX stream test utility")

set(CMAKE_BUILD_TYPE Release)

# The tool needs the full radio data path, which it gets by linking the shared
# libcariboulite built by software/libcariboulite (no C++/SoapySDR layer here:
# the module in software/libsoapycariboulite is what adds that).
include(${PROJECT_SOURCE_DIR}/../cmake/cariboulite-link.cmake)

include_directories(${LIBCARIBOU_SRC})
add_compile_options(-Wall -Wextra -Wno-unused-variable -Wno-missing-braces -Wno-unused-parameter)

add_executable(rx_test rx_test.c)
cariboulite_link(rx_test)

install(TARGETS rx_test RUNTIME DESTINATION bin)
