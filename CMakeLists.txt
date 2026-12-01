cmake_minimum_required(VERSION 3.22)
project(WorldExplorer VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Option 1: Use an installed CabbirdSDK package (e.g. -DCabbirdSDK_DIR=...).
find_package(CabbirdSDK CONFIG QUIET)

# Option 2: Build directly against a local clean checkout of https://github.com/CabbirdAP/Cabbird.git.
if(NOT TARGET Cabbird::sdk)
    set(CABBIRD_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/Cabbird" CACHE PATH "Path to local Cabbird repository")
    if(NOT EXISTS "${CABBIRD_ROOT}/include/cabbird/sdk/cabbird_sdk.h")
        message(FATAL_ERROR
            "CabbirdSDK not found. Either pass -DCabbirdSDK_DIR=<sdk-dir> or clone "
            "https://github.com/CabbirdAP/Cabbird.git into '${CABBIRD_ROOT}' (or set -DCABBIRD_ROOT=...).")
    endif()
    add_library(Cabbird::sdk INTERFACE IMPORTED)
    target_include_directories(Cabbird::sdk INTERFACE "${CABBIRD_ROOT}/include")
    if(EXISTS "${CABBIRD_ROOT}/.build/windows-vs2022/generated/include")
        target_include_directories(Cabbird::sdk INTERFACE "${CABBIRD_ROOT}/.build/windows-vs2022/generated/include")
    endif()
    include("${CABBIRD_ROOT}/cmake/sdk/CabbirdPlugin.cmake")
endif()

# Locate nlohmann_json (system/vcpkg, local Cabbird cache, or FetchContent).
find_package(nlohmann_json CONFIG QUIET)
if(NOT TARGET nlohmann_json::nlohmann_json)
    set(_cabbird_json_inc "${CABBIRD_ROOT}/.build/windows-vs2022/_deps/nlohmann_json-src/single_include")
    if(EXISTS "${_cabbird_json_inc}/nlohmann/json.hpp")
        add_library(nlohmann_json::nlohmann_json INTERFACE IMPORTED)
        target_include_directories(nlohmann_json::nlohmann_json INTERFACE "${_cabbird_json_inc}")
    else()
        include(FetchContent)
        FetchContent_Declare(
            nlohmann_json
            URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
        )
        FetchContent_MakeAvailable(nlohmann_json)
    endif()
endif()

cabbird_add_plugin(WorldExplorer
    SOURCES
        plugin.cpp
        world_scanner.hpp
    MANIFEST manifest.json
    PACKAGE_NAME WorldExplorer
    OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/packages/WorldExplorer")

target_link_libraries(WorldExplorer PRIVATE nlohmann_json::nlohmann_json)
if(MSVC)
    target_compile_options(WorldExplorer PRIVATE /utf-8)
endif()
