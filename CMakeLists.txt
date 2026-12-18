cmake_minimum_required(VERSION 3.20)
project(hop LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(Systemd REQUIRED IMPORTED_TARGET libsystemd)

add_subdirectory(lib)

add_library(hop_daemon STATIC
    daemon/src/provisioning_state_machine.cpp
    daemon/src/device_id_reader.cpp
    daemon/src/daemon.cpp
)
target_include_directories(hop_daemon PUBLIC daemon/src)
target_link_libraries(hop_daemon PUBLIC hop)

add_executable(hopd daemon/src/main.cpp)
target_compile_features(hopd PRIVATE cxx_std_20)
target_link_libraries(hopd PRIVATE hop_daemon PkgConfig::Systemd)

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_package(GTest CONFIG REQUIRED)
    include(GoogleTest)
    add_subdirectory(daemon/tests)
    add_subdirectory(lib/tests)
endif()
