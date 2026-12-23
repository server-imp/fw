cmake_minimum_required(VERSION 3.31)
set(PROJECT_NAME "fw")
project(${PROJECT_NAME} LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

include(FetchContent)

if (POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif ()

set(FETCHCONTENT_UPDATES_DISCONNECTED ON CACHE BOOL "" FORCE)

FetchContent_Declare(
        minhook
        URL "https://github.com/TsudaKageyu/minhook/archive/c3fcafdc10146beb5919319d0683e44e3c30d537.tar.gz"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_GetProperties(minhook)
if (NOT minhook_POPULATED)
    FetchContent_Populate(minhook)
endif ()

add_library(minhook STATIC
        ${minhook_SOURCE_DIR}/src/buffer.c
        ${minhook_SOURCE_DIR}/src/hook.c
        ${minhook_SOURCE_DIR}/src/trampoline.c
        ${minhook_SOURCE_DIR}/src/hde/hde64.c
)

target_include_directories(minhook PUBLIC
        ${minhook_SOURCE_DIR}/include
)

FetchContent_Declare(
        json
        URL "https://github.com/nlohmann/json/archive/55f93686c01528224f448c19128836e7df245f72.tar.gz" # 3.12.0
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_GetProperties(json)
if (NOT json_POPULATED)
    FetchContent_Populate(json)
endif ()

FetchContent_Declare(
        zycore
        URL "https://github.com/zyantific/zycore-c/archive/0b2432ced0884fd152b471d97ecf0258ff4d859f.tar.gz" # 1.5.2
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_GetProperties(zycore)
if (NOT zycore_POPULATED)
    FetchContent_Populate(zycore)
endif ()

set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_MAN OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
set(ZYDIS_FEATURE_ENCODER OFF CACHE BOOL "" FORCE)
set(ZYDIS_FEATURE_FORMATTER OFF CACHE BOOL "" FORCE)
set(ZYDIS_FEATURE_AVX512 OFF CACHE BOOL "" FORCE)
set(ZYDIS_FEATURE_KNC OFF CACHE BOOL "" FORCE)
set(ZYAN_ZYCORE_PATH "${zycore_SOURCE_DIR}" CACHE PATH "" FORCE)
FetchContent_Declare(
        zydis
        URL "https://github.com/zyantific/zydis/archive/a2278f1d254e492f6a6b39f6cb5d1f5d515659dc.tar.gz" # 4.1.1
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(zydis)

add_library(${PROJECT_NAME} STATIC
        src/logger.cpp
        src/proxy.cpp
        src/settings.cpp
        src/util.cpp
        src/bitset.cpp
        src/toggleable.cpp

        src/memory/handle.cpp
        src/memory/hook.cpp
        src/memory/memory.cpp
        src/memory/module.cpp
        src/memory/pattern.cpp
        src/memory/pointer_validator.cpp
        src/memory/protection.cpp
        src/memory/range.cpp
        src/memory/scanner.cpp
        src/memory/patch.cpp

        src/memory/hooks/d3d11.cpp
        src/memory/hooks/wndproc.cpp
)

target_include_directories(${PROJECT_NAME}
        PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${minhook_SOURCE_DIR}/include
        ${json_SOURCE_DIR}/single_include
)

target_include_directories(${PROJECT_NAME}
        PRIVATE
        ${zydis_SOURCE_DIR}/include
        ${zydis_SOURCE_DIR}/dependencies/zycore/include
)

target_precompile_headers(${PROJECT_NAME}
        PRIVATE
        src/pch.hpp
)

set_target_properties(${PROJECT_NAME} PROPERTIES
        UNITY_BUILD ON
)

if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(${PROJECT_NAME} PRIVATE
            -ffunction-sections
            -fdata-sections
            -fno-strict-aliasing
    )
endif ()

if (MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE
            /Ob2
            /Oi
            /Ot
            /Gw
            /Gy
    )
endif ()

target_link_libraries(${PROJECT_NAME} PUBLIC
        minhook
        d3d11
        dxgi
        d3dcompiler
        xinput
        gdi32
        user32
        dwmapi
        Zydis
)