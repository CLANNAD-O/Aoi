cmake_minimum_required(VERSION 3.24)

project(Aoi VERSION 0.1.0 LANGUAGES C CXX)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Aoi only supports Windows x64 targets.")
endif()

set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

include(FetchContent)

set(SAFETYHOOK_FETCH_ZYDIS ON CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_MAN OFF CACHE BOOL "" FORCE)
set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    safetyhook
    GIT_REPOSITORY https://github.com/cursey/safetyhook.git
    GIT_TAG        v0.8.0
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(safetyhook)

# Internal SDK static library (core utilities, DX11 GUI, Unity Mono/IL2CPP bridge)
add_library(aoi_sdk STATIC
    src/sdk/core.cpp
    src/sdk/gui/gui.cpp
    src/sdk/gui/gui_dx11.cpp
    src/sdk/unity/unity.cpp
    src/sdk/unity/modules/unity_ai.cpp
    src/sdk/unity/modules/unity_core.cpp
    src/sdk/unity/modules/unity_mscorlib.cpp
    src/sdk/unity/modules/unity_physics.cpp
    src/sdk/unity/modules/unity_physics2d.cpp
)

target_include_directories(aoi_sdk PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_features(aoi_sdk PUBLIC cxx_std_23)
target_compile_definitions(aoi_sdk PUBLIC UNICODE _UNICODE)

if(MSVC)
    target_compile_options(aoi_sdk PRIVATE /W3 /utf-8 /permissive- /sdl)
endif()

# Main proxy DLL (dwmapi.dll)
add_library(Aoi SHARED
    src/dllmain.cpp
    src/app.cpp
    src/hooks/hook_manager.cpp
    src/hooks/game_hooks.cpp
    src/hooks/graphics_hooks.cpp
    src/hooks/input_hooks.cpp
    src/overlay/overlay.cpp
    src/overlay/menu/menu.cpp
    src/overlay/menu/widgets.cpp
    src/overlay/menu/tabs/settings_tab.cpp
    Aoi.rc
)

set_target_properties(Aoi PROPERTIES
    OUTPUT_NAME "dwmapi"
    PREFIX ""
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

foreach(cfg IN ITEMS Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${cfg}" CFG_UPPER)
    set_target_properties(Aoi PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_${CFG_UPPER} "${CMAKE_SOURCE_DIR}/build/${cfg}/bin"
        ARCHIVE_OUTPUT_DIRECTORY_${CFG_UPPER} "${CMAKE_SOURCE_DIR}/build/${cfg}/lib"
        PDB_OUTPUT_DIRECTORY_${CFG_UPPER}     "${CMAKE_SOURCE_DIR}/build/${cfg}/bin"
    )
endforeach()

target_include_directories(Aoi PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_precompile_headers(Aoi PRIVATE src/pch.h)

target_compile_definitions(Aoi PRIVATE
    AOI_EXPORTS
    _WINDOWS
    _USRDLL
    UNICODE
    _UNICODE
)

if(MSVC)
    target_compile_options(Aoi PRIVATE /W3 /utf-8 /permissive- /sdl)
    target_link_options(Aoi PRIVATE /SUBSYSTEM:WINDOWS /DEBUG)
endif()

target_link_libraries(Aoi PRIVATE
    aoi_sdk
    safetyhook::safetyhook
    d3d11
    d3dcompiler
    dwrite
    windowscodecs
)
