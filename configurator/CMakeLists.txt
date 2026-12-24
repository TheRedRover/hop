# The configurator's core talks to one device over any transport and knows nothing of the user
# interface, so tests drive it without one.
add_library(hop_configurator STATIC src/client.cpp src/tls_transport.cpp)
target_include_directories(hop_configurator PUBLIC src)
target_link_libraries(hop_configurator PUBLIC hop)
