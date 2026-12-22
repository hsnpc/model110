cmake_minimum_required(VERSION 3.22.1)
project(tuner110 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Portable DSP library. The host runner uses the same source manifest.
include("${CMAKE_CURRENT_SOURCE_DIR}/core_sources.cmake")
add_library(tuner110_core STATIC ${TUNER_CORE_SOURCES})
set_target_properties(tuner110_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(tuner110_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(tuner110_core PRIVATE -O3 -Wall -Wextra)

if(NOT ANDROID)
    return()
endif()

target_compile_options(tuner110_core PRIVATE -fno-math-errno)

# Option A (Recommended in build.gradle): android { buildFeatures { prefab true } }
# and implementation 'com.google.oboe:oboe:1.9.3' (16KB page-size aligned)
find_package(oboe QUIET CONFIG)

if(NOT oboe_FOUND)
    include(FetchContent)
    FetchContent_Declare(
        oboe
        GIT_REPOSITORY https://github.com/google/oboe.git
        GIT_TAG 1.9.3
    )
    FetchContent_MakeAvailable(oboe)
endif()

add_library(tuner110 SHARED
    android_jni_bridge.cpp
)

# Debug-only observer of the transport and Android/WebView handoff.
target_compile_definitions(tuner110_core PUBLIC "$<$<CONFIG:Debug>:MODEL110_DEVICE_TRACE>")
target_sources(tuner110 PRIVATE "$<$<CONFIG:Debug>:device_trace.cpp>")

target_compile_options(tuner110 PRIVATE
    -O3
    -Wall
    -Wextra
    -fno-math-errno
)

# Keep both ELF page sizes explicit when building with an older side-by-side NDK.
target_link_options(tuner110 PRIVATE
    "-Wl,-z,max-page-size=16384"
    "-Wl,-z,common-page-size=16384"
)

find_library(log-lib log)

target_link_libraries(tuner110
    PRIVATE
    tuner110_core
    oboe::oboe
    ${log-lib}
)
