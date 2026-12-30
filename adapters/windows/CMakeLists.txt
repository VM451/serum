cmake_minimum_required(VERSION 3.20)
project(serum_windows_adapter LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Portable C++17 Serum adapter library: protocol, codec, core session wrapper,
# field sync, effect executor, recovery policy, reconciler, JSON diagnostics
# and the conformance runner. It links the Blood-built static library:
#   Windows: build/windows/serum.lib  (cmake --build ... or `serum build`)
#   macOS:   build/macos/libserum.a   (portable tests run on the macOS CI job)
if(WIN32)
    set(SERUM_CORE_LIB "${CMAKE_CURRENT_SOURCE_DIR}/../../build/windows/serum.lib" CACHE FILEPATH "Blood static library")
else()
    set(SERUM_CORE_LIB "${CMAKE_CURRENT_SOURCE_DIR}/../../build/macos/libserum.a" CACHE FILEPATH "Blood static library")
endif()

if(NOT EXISTS "${SERUM_CORE_LIB}")
    message(WARNING "Blood static library not found at ${SERUM_CORE_LIB}; build it first with `serum build` (or `blood build serum.reference.abi --release --emit staticlib ...`).")
endif()

add_library(serum_adapter STATIC
    src/protocol.cpp
    src/codec.cpp
    src/session.cpp
    src/field_sync.cpp
    src/reconciler.cpp
    src/effects.cpp
    src/mini_json.cpp
    src/conformance.cpp
)
target_include_directories(serum_adapter PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/serum"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_options(serum_adapter PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /utf-8>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra>
)

add_executable(serum_adapter_tests tests/test_main.cpp)
target_link_libraries(serum_adapter_tests PRIVATE serum_adapter "${SERUM_CORE_LIB}")
target_compile_options(serum_adapter_tests PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/W4 /utf-8>
    $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall -Wextra>
)

add_executable(serum_fuzz_decode tests/fuzz_decode.cpp src/codec.cpp src/protocol.cpp)
target_include_directories(serum_fuzz_decode PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

enable_testing()
add_test(NAME serum_adapter_tests
    COMMAND serum_adapter_tests "${CMAKE_CURRENT_SOURCE_DIR}/../..")
add_test(NAME serum_fuzz_decode
    COMMAND serum_fuzz_decode "${CMAKE_CURRENT_SOURCE_DIR}/../.." 2000)

# The WinUI 3 host (winui/) is a C++/WinRT XAML app. XAML code-behind headers
# (*.xaml.g.h) are produced by the MSBuild XAML compiler, so the WinUI target
# is built from a Windows App SDK project in Visual Studio rather than CMake.
# See adapters/windows/README.md ("WinUI 3 host").
if(WIN32)
    message(STATUS "WinUI 3 host: open adapters/windows/winui in a Windows App SDK C++ project (see README).")
endif()
