include(zcbor.cmake)

add_library(hop STATIC src/provisioning/accepted.cpp)
target_include_directories(hop PUBLIC include ${public_headers})
target_compile_features(hop PUBLIC cxx_std_20)
target_link_libraries(hop PRIVATE hop_cbor)
