cmake_minimum_required(VERSION 3.21)
project(neoview LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test Multimedia)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-app-1.0>=1.28 gstreamer-video-1.0)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB neoview_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM neoview_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(neoview_core STATIC ${neoview_sources})
target_include_directories(neoview_core PUBLIC src)
target_link_libraries(neoview_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus Qt6::Multimedia PkgConfig::GST)
target_compile_options(neoview_core PUBLIC -Wall -Wextra)

add_executable(neoview src/main.cpp src/resources.qrc)
target_link_libraries(neoview PRIVATE neoview_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(neoview_tests tests/neoview_tests.cpp src/resources.qrc)
target_link_libraries(neoview_tests PRIVATE neoview_core Qt6::Test)
add_test(NAME neoview_tests COMMAND neoview_tests)
set_tests_properties(neoview_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS neoview RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/neoview.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/neoview.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/neoview)
