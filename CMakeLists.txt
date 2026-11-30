cmake_minimum_required(VERSION 3.21)
project(omatext LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB omatext_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omatext_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(omatext_core STATIC ${omatext_sources})
target_include_directories(omatext_core PUBLIC src)
target_link_libraries(omatext_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(omatext_core PUBLIC -Wall -Wextra)

add_executable(omatext src/main.cpp src/resources.qrc)
target_link_libraries(omatext PRIVATE omatext_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(omatext_tests tests/omatext_tests.cpp src/resources.qrc)
target_link_libraries(omatext_tests PRIVATE omatext_core Qt6::Test)
add_test(NAME omatext_tests COMMAND omatext_tests)
set_tests_properties(omatext_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS omatext RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/omatext.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/omatext.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
# The daemon starts with the desktop session once enabled:
# systemctl --user enable --now omatext
configure_file(share/omatext.service.in omatext.service @ONLY)
install(FILES ${CMAKE_BINARY_DIR}/omatext.service DESTINATION ${CMAKE_INSTALL_DATADIR}/systemd/user)
# The Omarchy bar widget; Settings links it into ~/.config/omarchy/plugins.
install(DIRECTORY share/omarchy-plugin/ DESTINATION ${CMAKE_INSTALL_DATADIR}/omatext/omarchy-plugin)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omatext)
