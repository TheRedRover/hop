include(zcbor.cmake)

add_library(hop STATIC
    src/provisioning/message_codec.cpp
    src/transport/ble/local_name.cpp
)
target_include_directories(hop PUBLIC include)
target_compile_features(hop PUBLIC cxx_std_20)
target_link_libraries(hop PRIVATE hop_cbor)
