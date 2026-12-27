cmake_minimum_required(VERSION 3.20)
project(hop VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(Systemd REQUIRED IMPORTED_TARGET libsystemd)

find_package(OpenSSL 3.0 REQUIRED)
find_package(Threads REQUIRED)

add_subdirectory(lib)

# A build for an operator's workstation needs only the configurator, and hopd would also need
# NetworkManager's headers.
option(HOP_BUILD_DAEMON "Build hopd" ON)
if(HOP_BUILD_DAEMON)
    add_subdirectory(daemon)
endif()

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
    if(HOP_BUILD_DAEMON)
        add_subdirectory(daemon/tests)
    endif()
    if(HOP_BUILD_LINUX_CONFIGURATOR)
        add_subdirectory(configurator/tests)
    endif()
    # hopd and the configurator talk to each other, so this needs both.
    if(HOP_BUILD_DAEMON AND HOP_BUILD_LINUX_CONFIGURATOR)
        add_subdirectory(tests/end_to_end)
    endif()
endif()
