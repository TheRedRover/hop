# The Linux configurator: what this client adds to hop_configurator. Another platform reuses
# hop_configurator and brings its own transport and inventory import.
add_library(hop_linux_configurator STATIC
    src/bluez_channel_opener.cpp
    src/bluez_scanner.cpp
    src/device_table.cpp
    src/inventory_csv.cpp
    src/l2cap_transport.cpp
)
target_include_directories(hop_linux_configurator PUBLIC src)
target_link_libraries(hop_linux_configurator PUBLIC hop_configurator hop_systemd PRIVATE Threads::Threads)

# The window. Qt runs it, and every Qt type stays in this target.
find_package(Qt6 REQUIRED COMPONENTS Widgets)
add_executable(hop-configurator
    src/gui/device_table_model.cpp
    src/gui/device_view.cpp
    src/gui/icons.cpp
    src/gui/icons.qrc
    src/gui/main.cpp
    src/gui/main_window.cpp
    src/gui/row_delegates.cpp
    src/gui/theme.cpp
)
set_target_properties(hop-configurator PROPERTIES AUTOMOC ON AUTORCC ON)
target_link_libraries(hop-configurator PRIVATE hop_linux_configurator Qt6::Widgets)

include(GNUInstallDirs)
install(TARGETS hop-configurator)
install(FILES packaging/hop-configurator.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES packaging/hop-configurator.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

