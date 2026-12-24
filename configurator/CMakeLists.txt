# The Linux configurator. The L2CAP transport is its only part that depends on Linux, so another
# platform replaces just this transport and reuses hop_configurator.
add_library(hop_configurator_l2cap STATIC src/l2cap_transport.cpp)
target_include_directories(hop_configurator_l2cap PUBLIC src)
target_link_libraries(hop_configurator_l2cap PUBLIC hop_configurator)
