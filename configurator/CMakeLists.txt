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
target_link_libraries(hop_linux_configurator PUBLIC hop_configurator hop_systemd PRIVATE hop_linux_ble Threads::Threads)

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
install(TARGETS hop-configurator COMPONENT configurator)
install(FILES packaging/hop-configurator.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications COMPONENT configurator)
install(FILES packaging/hop-configurator.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps COMPONENT configurator)

# `cpack -G DEB` in the build directory makes a Debian package for an operator's workstation. It
# holds only the configurator: hopd belongs to the device's image.
set(CPACK_PACKAGE_NAME hop-configurator)
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Sends Wi-Fi settings to HOP devices over Bluetooth LE")
set(CPACK_PACKAGE_CONTACT "Yevhen Mykhno <yevhen.mykhno@gmail.com>")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/TheRedRover/hop")
set(CPACK_STRIP_FILES ON)
set(CPACK_DEB_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL configurator)
set(CPACK_DEBIAN_CONFIGURATOR_PACKAGE_NAME hop-configurator)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION net)
# dpkg-shlibdeps finds the libraries the program links. Qt loads the SVG image plugin only at run
# time, and the scanner and the channels go through the BlueZ daemon.
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_CONFIGURATOR_PACKAGE_DEPENDS "libqt6svg6, bluez")
include(CPack)
