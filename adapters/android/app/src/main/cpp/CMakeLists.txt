cmake_minimum_required(VERSION 3.22)
project(serum_android LANGUAGES CXX)

set(SERUM_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../../../..")
set(PORTABLE "${SERUM_ROOT}/adapters/windows/src")
set(CORE_LIB "${CMAKE_CURRENT_LIST_DIR}/../jniLibs/${ANDROID_ABI}/libserum.so")

if(NOT EXISTS "${CORE_LIB}")
    message(WARNING "Blood shared library not found at ${CORE_LIB}; run adapters/android/build-core.sh with an Android-capable Blood toolchain first.")
endif()

add_library(blood_core SHARED IMPORTED)
set_target_properties(blood_core PROPERTIES IMPORTED_LOCATION "${CORE_LIB}")

add_library(serum_android SHARED
    bridge.cpp
    "${PORTABLE}/protocol.cpp"
    "${PORTABLE}/codec.cpp"
    "${PORTABLE}/session.cpp")

target_include_directories(serum_android PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/include"
    "${PORTABLE}"
    "${SERUM_ROOT}/adapters/windows/include")

target_compile_features(serum_android PRIVATE cxx_std_17)
target_compile_options(serum_android PRIVATE -Wall -Wextra)
target_link_libraries(serum_android PRIVATE blood_core)
