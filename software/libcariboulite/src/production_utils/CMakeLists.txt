cmake_minimum_required(VERSION 3.15)
project(cariboulite)
set(CMAKE_BUILD_TYPE Release)

#Bring the headers, such as Student.h into the project
set(SUPER_DIR ${PROJECT_SOURCE_DIR}/..)
include_directories(/.)
include_directories(${SUPER_DIR})

#However, the file(GLOB...) allows for wildcard additions:
set(SOURCES_LCD lcd.c test_lcd.c)
set(SOURCES_POWERMON hat_powermon.c hat_powermon_test.c)
set(SOURCES_LIB production_utils.c hat_powermon.c)
# lcd.c pulls in libzmq, production_testing.c pulls in lcd: both are only used
# by the production self-test app, so a library-only cross build leaves them out
if (CARIBOULITE_BUILD_ZMQ)
    list(APPEND SOURCES_LIB lcd.c production_testing.c)
endif ()
#add_compile_options(-Wall -Wextra -pedantic -Werror)
add_compile_options(-Wall -Wextra -Wno-missing-braces)

if (CARIBOULITE_BUILD_APPS AND CARIBOULITE_BUILD_ZMQ)
add_executable(test_lcd ${SOURCES_LCD})
target_link_libraries(test_lcd rt m pthread zmq ${SUPER_DIR}/zf_log/build/libzf_log.a ${SUPER_DIR}/io_utils/build/libio_utils.a ${EXTERN_LIBS})
endif ()

if (CARIBOULITE_BUILD_APPS)
add_executable(test_power_mon ${SOURCES_POWERMON})
target_link_libraries(test_power_mon rt m pthread zmq ${SUPER_DIR}/zf_log/build/libzf_log.a ${SUPER_DIR}/io_utils/build/libio_utils.a ${EXTERN_LIBS})
endif ()

#Generate the static library from the sources
add_library(production_utils STATIC ${SOURCES_LIB})
target_include_directories(production_utils PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
