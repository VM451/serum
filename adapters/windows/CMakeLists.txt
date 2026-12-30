cmake_minimum_required(VERSION 3.20)
project(serum_windows_adapter LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Portable C++17 Serum adapter library: protocol, codec, core session wrapper,
# field sync, effect executor, recovery policy, reconciler, JSON diagnostics
# and the conformance runner. On Windows the Blood DLL supplies the import
# library used at link time. Portable macOS tests use the Blood static library.
set(SERUM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(WIN32)
    set(SERUM_CORE_LIB "${SERUM_ROOT}/build/windows/serum.lib" CACHE FILEPATH "Blood DLL import library")
    set(SERUM_CORE_DLL "${SERUM_ROOT}/build/windows/serum.dll" CACHE FILEPATH "Blood DLL")
    set(SERUM_CORE_INCLUDE "${SERUM_ROOT}/build/windows/include" CACHE PATH "Generated Blood C header root")
    if(NOT EXISTS "${SERUM_CORE_DLL}" OR NOT EXISTS "${SERUM_CORE_INCLUDE}/serum/serum.h")
        message(FATAL_ERROR "Build the Blood DLL and generate its C header first. See docs/windows.md.")
    endif()
else()
    set(SERUM_CORE_LIB "${SERUM_ROOT}/build/macos/libserum.a" CACHE FILEPATH "Blood static library")
    set(SERUM_CORE_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/include")
endif()

if(NOT EXISTS "${SERUM_CORE_LIB}")
    message(FATAL_ERROR "Blood link library missing at ${SERUM_CORE_LIB}. See docs/windows.md.")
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
    "${SERUM_CORE_INCLUDE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_options(serum_adapter PRIVATE
    "$<$<CXX_COMPILER_ID:MSVC>:/W4;/utf-8>"
    "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>"
)

add_executable(serum_adapter_tests tests/test_main.cpp)
target_link_libraries(serum_adapter_tests PRIVATE serum_adapter "${SERUM_CORE_LIB}")
target_compile_options(serum_adapter_tests PRIVATE
    "$<$<CXX_COMPILER_ID:MSVC>:/W4;/utf-8>"
    "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>"
)
if(WIN32)
    set(SERUM_TEST_RUNTIME_DIR "${CMAKE_CURRENT_BINARY_DIR}/bin/$<CONFIG>")
    set_target_properties(serum_adapter_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${SERUM_TEST_RUNTIME_DIR}")
    add_custom_target(serum_stage_test_dll
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${SERUM_TEST_RUNTIME_DIR}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${SERUM_CORE_DLL}" "${SERUM_TEST_RUNTIME_DIR}/serum.dll"
        VERBATIM)
    add_dependencies(serum_adapter_tests serum_stage_test_dll)
endif()

add_executable(serum_fuzz_decode tests/fuzz_decode.cpp src/codec.cpp src/protocol.cpp)
target_include_directories(serum_fuzz_decode PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

enable_testing()
add_test(NAME serum_adapter_tests
    COMMAND serum_adapter_tests
    WORKING_DIRECTORY "${SERUM_ROOT}")
add_test(NAME serum_fuzz_decode
    COMMAND serum_fuzz_decode . 2000
    WORKING_DIRECTORY "${SERUM_ROOT}")

# The WinUI 3 host (winui/) is a C++/WinRT XAML app. XAML code-behind headers
# (*.xaml.g.h) are produced by the MSBuild XAML compiler, so the WinUI target
# is built from a Windows App SDK project in Visual Studio rather than CMake.
# See adapters/windows/README.md ("WinUI 3 host").
if(WIN32)
    message(STATUS "WinUI 3 host: open adapters/windows/winui in a Windows App SDK C++ project (see README).")
endif()
