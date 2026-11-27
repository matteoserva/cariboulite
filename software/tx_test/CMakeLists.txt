cmake_minimum_required(VERSION 3.15)
project(tx_test
        VERSION 1.0.0
        LANGUAGES C
        DESCRIPTION "CaribouLite TX stream test utility")

set(CMAKE_BUILD_TYPE Release)

# The tool needs the full radio data path, which it gets by linking the shared
# libcariboulite built by software/libcariboulite (no C++/SoapySDR layer here:
# the module in software/libsoapycariboulite is what adds that).
include(${PROJECT_SOURCE_DIR}/../cmake/cariboulite-link.cmake)

include_directories(${LIBCARIBOU_SRC})
add_compile_options(-Wall -Wextra -Wno-unused-variable -Wno-missing-braces -Wno-unused-parameter)

add_executable(tx_test tx_test.c)
cariboulite_link(tx_test)

install(TARGETS tx_test RUNTIME DESTINATION bin)
