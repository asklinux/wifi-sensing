cmake_minimum_required(VERSION 3.16)

project(wifi_sensing_gui LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
include(GNUInstallDirs)
set(CMAKE_INSTALL_DOCDIR ${CMAKE_INSTALL_DATAROOTDIR}/doc/human-sensing-rada)

find_package(Qt5 REQUIRED COMPONENTS Widgets OpenGL Network)
find_package(OpenGL REQUIRED)

add_executable(wifi-sensing
    src/MainWindow.cpp
    src/SensingModel.cpp
    src/SensingView.cpp
    src/main.cpp
    resources.qrc
)

target_include_directories(wifi-sensing PRIVATE src)

target_link_libraries(wifi-sensing PRIVATE
    Qt5::Widgets
    Qt5::OpenGL
    Qt5::Network
    OpenGL::GL
)

install(TARGETS wifi-sensing
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(FILES wifi-sensing.desktop
    DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications
)

install(FILES icon.png
    RENAME wifi-sensing.png
    DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/256x256/apps
)

install(FILES README.md CSI_SETUP.md manual.txt
    DESTINATION ${CMAKE_INSTALL_DOCDIR}
)

set(CPACK_PACKAGE_NAME "human-sensing-rada")
set(CPACK_PACKAGE_VENDOR "tunnelbiz")
set(CPACK_PACKAGE_CONTACT "tunnelbiz")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Human sensing radar desktop GUI")
set(CPACK_PACKAGE_VERSION "0.1.0")
set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}_${CPACK_PACKAGE_VERSION}_${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_GENERATOR "DEB")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "tunnelbiz")
set(CPACK_DEBIAN_PACKAGE_SECTION "science")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libqt5widgets5, libqt5opengl5, libqt5network5, libopengl0, tcpdump, iw, iproute2")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
include(CPack)
