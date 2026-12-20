# The portable core: protocol exchange over any Transport. It needs no Linux-only library.
add_library(hop_configurator STATIC src/client.cpp src/tls_transport.cpp)
target_include_directories(hop_configurator PUBLIC include)
target_link_libraries(hop_configurator PUBLIC hop)

# The Linux transport.
add_library(hop_configurator_l2cap STATIC src/l2cap_transport.cpp)
target_link_libraries(hop_configurator_l2cap PUBLIC hop_configurator)

add_executable(hop-cli cli/main.cpp)
target_link_libraries(hop-cli PRIVATE hop_configurator_l2cap)
