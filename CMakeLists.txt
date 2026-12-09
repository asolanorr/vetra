cmake_minimum_required(VERSION 3.21)
project(vetra LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test Multimedia ShaderTools)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET gstreamer-app-1.0>=1.28 gstreamer-video-1.0)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB vetra_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM vetra_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(vetra_core STATIC ${vetra_sources})
target_include_directories(vetra_core PUBLIC src)
target_link_libraries(vetra_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus Qt6::Multimedia PkgConfig::GST)
target_compile_options(vetra_core PUBLIC -Wall -Wextra)

add_executable(vetra src/main.cpp src/resources.qrc)
target_link_libraries(vetra PRIVATE vetra_core)
qt_add_shaders(vetra "vetra-shaders" PREFIX "/" FILES src/shaders/detail.frag)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(vetra_tests tests/vetra_tests.cpp src/resources.qrc)
target_link_libraries(vetra_tests PRIVATE vetra_core Qt6::Test)
qt_add_shaders(vetra_tests "vetra-test-shaders" PREFIX "/" FILES src/shaders/detail.frag)
add_test(NAME vetra_tests COMMAND vetra_tests)
set_tests_properties(vetra_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS vetra RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/vetra.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/vetra.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/vetra)
