cmake_minimum_required(VERSION 3.22.1)
project(tuner110 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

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
    tuner.cpp
    android_jni_bridge.cpp
)

target_compile_options(tuner110 PRIVATE
    -O3
    -Wall
    -Wextra
    -fno-math-errno
)

# Android 15+ 16KB memory page size ELF alignment
target_link_options(tuner110 PRIVATE
    "-Wl,-z,max-page-size=16384"
)

find_library(log-lib log)

target_link_libraries(tuner110
    PRIVATE
    oboe::oboe
    ${log-lib}
)
