cmake_minimum_required(VERSION 3.20)
project(serum_linux LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4>=4.10)
pkg_check_modules(LIBSOUP REQUIRED IMPORTED_TARGET libsoup-3.0)
pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)
find_package(Threads REQUIRED)

set(SERUM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(SERUM_CORE_LIB "${SERUM_ROOT}/build/linux/libserum.a" CACHE FILEPATH "Blood static library")
if(NOT EXISTS "${SERUM_CORE_LIB}")
    message(FATAL_ERROR "Blood library missing: ${SERUM_CORE_LIB}. See adapters/linux/README.md")
endif()

set(PORTABLE "${SERUM_ROOT}/adapters/windows/src")
add_executable(serum-reference
    src/main.cpp
    src/host.cpp
    src/render.cpp
    src/entry_widgets.cpp
    src/modals.cpp
    src/async_effects.cpp
    "${PORTABLE}/protocol.cpp"
    "${PORTABLE}/codec.cpp"
    "${PORTABLE}/session.cpp"
    "${PORTABLE}/field_sync.cpp"
    "${PORTABLE}/reconciler.cpp"
)

target_include_directories(serum-reference PRIVATE
    "${PORTABLE}"
    "${SERUM_ROOT}/build/linux/include"
    "${SERUM_ROOT}/adapters/windows/include"
)
target_compile_options(serum-reference PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(serum-reference PRIVATE
    PkgConfig::GTK4
    PkgConfig::LIBSOUP
    PkgConfig::LIBSECRET
    Threads::Threads
    "${SERUM_CORE_LIB}"
    ${CMAKE_DL_LIBS}
    m
)
