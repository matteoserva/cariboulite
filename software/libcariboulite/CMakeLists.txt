cmake_minimum_required(VERSION 3.15)
project(cariboulite 
        VERSION 1.2.0
        LANGUAGES C CXX
        DESCRIPTION "CaribouLite RpiSDR C API")
        
set(CMAKE_BUILD_TYPE Release)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# The helper executables and the libzmq based production self-test / LCD
# sources are the only parts needing external libraries, so a library-only
# build (cross included) works with both switched off.
option(CARIBOULITE_BUILD_APPS "Build the helper executables" ON)
option(CARIBOULITE_BUILD_ZMQ "Build the libzmq based lcd / production_testing sources" ON)

# Bring the headers
include_directories(./src)
include_directories(${PROJECT_SOURCE_DIR}/src)
add_compile_options(-Wall -Wextra -Wno-unused-variable -Wno-missing-braces)

# ------------------------------------
# MAIN - Source files for main library
# ------------------------------------
set(SOURCES_LIB src/cariboulite.c src/cariboulite_setup.c src/cariboulite_events.c src/cariboulite_radio.c)
set(TARGET_LINK_LIBS    datatypes
                        production_utils
                        caribou_fpga
                        at86rf215
                        rffc507x
                        caribou_smi
                        caribou_prog
                        hat
                        io_utils
                        zf_log
                        rt
                        m
                        pthread)

set(SOURCES_CPP_LIB src/CaribouLiteCpp.cpp src/CaribouLiteRadioCpp.cpp)

# Add internal project dependencies
add_subdirectory(src/datatypes EXCLUDE_FROM_ALL)
add_subdirectory(src/caribou_programming EXCLUDE_FROM_ALL)
add_subdirectory(src/caribou_fpga EXCLUDE_FROM_ALL)
add_subdirectory(src/at86rf215 EXCLUDE_FROM_ALL)
add_subdirectory(src/caribou_smi EXCLUDE_FROM_ALL)
add_subdirectory(src/io_utils EXCLUDE_FROM_ALL)
add_subdirectory(src/rffc507x EXCLUDE_FROM_ALL)
add_subdirectory(src/hat EXCLUDE_FROM_ALL)
add_subdirectory(src/production_utils EXCLUDE_FROM_ALL)
add_subdirectory(src/zf_log EXCLUDE_FROM_ALL)
# src/iir is vendored but not used here: it is a standalone library that only
# libsoapycariboulite / examples link. Build it on its own if needed.

# Create the library cariboulite
add_library(cariboulite STATIC ${SOURCES_LIB} ${SOURCES_CPP_LIB})
target_link_libraries(cariboulite PRIVATE ${TARGET_LINK_LIBS})                                                                  
set_target_properties(cariboulite PROPERTIES PUBLIC_HEADER "src/cariboulite.h;src/cariboulite_radio.h;src/CaribouLite.hpp")
set_target_properties(cariboulite PROPERTIES OUTPUT_NAME cariboulite)

add_library(cariboulite_shared SHARED ${SOURCES_LIB} ${SOURCES_CPP_LIB})
target_link_libraries(cariboulite_shared PRIVATE ${TARGET_LINK_LIBS})                                                                  
set_target_properties(cariboulite_shared PROPERTIES PUBLIC_HEADER "src/cariboulite.h;src/cariboulite_radio.h;src/CaribouLite.hpp")
set_property(TARGET cariboulite_shared PROPERTY POSITION_INDEPENDENT_CODE 1)
set_target_properties(cariboulite_shared PROPERTIES OUTPUT_NAME cariboulite)



# ----------------------------------
# TESTS - source files for the tests
# ----------------------------------
if (CARIBOULITE_BUILD_APPS)
set(SOURCES_CARIBOU_PROGRAMMER test/caribou_programmer.c)
set(SOURCES_FPGA_COMM test/fpga_comm_test.c)
set(SOURCES_TEST_MAIN src/cariboulite_test_app.c src/app_menu.c)
set(SOURCES_MAIN src/cariboulite_util.c)
set(SOURCES_PROD src/cariboulite_production.c)

add_executable(caribou_programmer ${SOURCES_CARIBOU_PROGRAMMER})
add_executable(fpgacomm ${SOURCES_FPGA_COMM})
add_executable(cariboulite_test_app ${SOURCES_TEST_MAIN})
add_executable(cariboulite_util ${SOURCES_MAIN})

target_link_libraries(caribou_programmer cariboulite)
target_link_libraries(fpgacomm cariboulite)
target_link_libraries(cariboulite_test_app cariboulite)
target_link_libraries(cariboulite_util cariboulite)

set_target_properties( caribou_programmer PROPERTIES RUNTIME_OUTPUT_DIRECTORY test)
set_target_properties( fpgacomm PROPERTIES RUNTIME_OUTPUT_DIRECTORY test)
endif (CARIBOULITE_BUILD_APPS)

# ------------
# INSTALLATION
# ------------

# Nothing is installed system-wide by default: without an explicit
# -DCMAKE_INSTALL_PREFIX the artifacts go to the repo release/ folder,
# which is the same tree the target sees (cariboulite/release/).
if (CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${PROJECT_SOURCE_DIR}/../../release"
        CACHE PATH "install prefix" FORCE)
endif ()

install(TARGETS cariboulite
        LIBRARY DESTINATION lib
        ARCHIVE DESTINATION lib
        PUBLIC_HEADER DESTINATION include)

install(TARGETS cariboulite_shared
        LIBRARY DESTINATION lib
        ARCHIVE DESTINATION lib
        PUBLIC_HEADER DESTINATION include)

# generate pc file for pkg-config (prefix is ${pcfiledir} relative, so the
# file stays valid wherever release/ ends up being placed)
set(PC_FILE cariboulite)
configure_file(cariboulite.pc.in
               cariboulite.pc @ONLY)
install(FILES ${CMAKE_BINARY_DIR}/cariboulite.pc
        DESTINATION lib/pkgconfig/)

if (CARIBOULITE_BUILD_APPS)
    install(TARGETS cariboulite_util DESTINATION bin)
endif ()
