cmake_minimum_required(VERSION 3.20)
project(hop_core LANGUAGES C CXX)

find_package(OpenSSL 3.0 REQUIRED)
find_package(Threads REQUIRED)
include(zcbor.cmake)

add_library(hop STATIC
    src/provisioning/message_codec.cpp
    src/provisioning/reply_text.cpp
    src/security/pre_shared_key.cpp
    src/security/tls_session.cpp
    src/security/wipe.cpp
    src/transport/ble/address.cpp
    src/wifi/credentials.cpp
)
target_compile_features(hop PUBLIC cxx_std_20)
target_include_directories(hop PUBLIC include)
target_link_libraries(hop PRIVATE hop_cbor OpenSSL::SSL OpenSSL::Crypto)

# The configurator's portable core talks to one device over any transport. hopd does not link it,
# and another platform reuses it with its own transport.
add_library(hop_configurator STATIC
    src/configurator/attempt.cpp
    src/configurator/channel_opener.cpp
    src/configurator/client.cpp
    src/configurator/inventory.cpp
    src/configurator/queue.cpp
    src/configurator/tls_transport.cpp
)
target_include_directories(hop_configurator PUBLIC include)
target_link_libraries(hop_configurator PUBLIC hop PRIVATE Threads::Threads)

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    include(CTest)
    if(BUILD_TESTING)
        find_package(GTest CONFIG REQUIRED)
        include(GoogleTest)
        add_subdirectory(tests/configurator)
        add_executable(hop_credential_tests
            tests/security/pre_shared_key_test.cpp
            tests/wifi/credentials_test.cpp
        )
        target_link_libraries(hop_credential_tests PRIVATE hop GTest::gtest_main)
        gtest_discover_tests(hop_credential_tests PROPERTIES LABELS lib)
    endif()
endif()
