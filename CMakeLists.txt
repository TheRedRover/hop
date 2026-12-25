cmake_minimum_required(VERSION 3.20)
project(hop LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(Systemd REQUIRED IMPORTED_TARGET libsystemd)

find_package(OpenSSL 3.0 REQUIRED)
find_package(Threads REQUIRED)

add_subdirectory(lib)
add_subdirectory(daemon)

# The device needs only hopd, so the Linux configurator is built only on request.
option(HOP_BUILD_LINUX_CONFIGURATOR "Build the Linux configurator" OFF)
if(HOP_BUILD_LINUX_CONFIGURATOR)
    add_subdirectory(configurator)
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_package(GTest CONFIG REQUIRED)
    include(GoogleTest)
    add_subdirectory(lib/tests)
    add_subdirectory(daemon/tests)
    if(HOP_BUILD_LINUX_CONFIGURATOR)
        add_subdirectory(configurator/tests)
        # hopd and the configurator talk to each other, so this needs both.
        add_subdirectory(tests/end_to_end)
    endif()
endif()
