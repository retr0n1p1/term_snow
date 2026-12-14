cmake_minimum_required(VERSION 3.16)
project(snowterm VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(VTERM REQUIRED IMPORTED_TARGET vterm)

find_package(nlohmann_json 3.2.0 REQUIRED)

add_executable(snowterm
    src/main.cpp
    src/config.cpp
    src/terminal.cpp
    src/pty.cpp
    src/vterm_screen.cpp
    src/snow_engine.cpp
    src/shoveler.cpp
    src/renderer.cpp
)

target_include_directories(snowterm PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(snowterm PRIVATE
    PkgConfig::VTERM
    nlohmann_json::nlohmann_json
    util
)

target_compile_options(snowterm PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

include(GNUInstallDirs)
install(TARGETS snowterm RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES config.json DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/snowterm)
