cmake_minimum_required(VERSION 3.24)

project(Nagisa VERSION 0.1.0 LANGUAGES C CXX)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Nagisa only supports Windows x64 targets.")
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

# Internal SDK static library (GUI, core utilities, Unity Mono/IL2CPP bridge)
add_library(nagisa_sdk STATIC
    src/sdk/hax.cpp
    src/sdk/gui/hax_gui.cpp
    src/sdk/gui/hax_gui_dx11.cpp
    src/sdk/unity/hax_unity.cpp
    src/sdk/unity/modules/hax_unity_ai.cpp
    src/sdk/unity/modules/hax_unity_core.cpp
    src/sdk/unity/modules/hax_unity_mscorlib.cpp
    src/sdk/unity/modules/hax_unity_physics.cpp
    src/sdk/unity/modules/hax_unity_physics2d.cpp
)

target_include_directories(nagisa_sdk PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_features(nagisa_sdk PUBLIC cxx_std_23)
target_compile_definitions(nagisa_sdk PUBLIC UNICODE _UNICODE)

if(MSVC)
    target_compile_options(nagisa_sdk PRIVATE /W3 /utf-8 /permissive- /sdl)
endif()

# Main proxy DLL (dwmapi.dll)
add_library(Nagisa SHARED
    src/dllmain.cpp
    src/cheat.cpp
    src/hooks/game_hooks.cpp
    src/hooks/graphics_hooks.cpp
    src/hooks/win_hooks.cpp
    src/overlay/overlay.cpp
    src/overlay/menu/menu.cpp
    src/overlay/menu/widgets.cpp
    src/overlay/menu/tabs/settings_tab.cpp
    Nagisa.rc
)

set_target_properties(Nagisa PROPERTIES
    OUTPUT_NAME "dwmapi"
    PREFIX ""
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

foreach(cfg IN ITEMS Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${cfg}" CFG_UPPER)
    set_target_properties(Nagisa PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_${CFG_UPPER} "${CMAKE_SOURCE_DIR}/build/${cfg}/bin"
        ARCHIVE_OUTPUT_DIRECTORY_${CFG_UPPER} "${CMAKE_SOURCE_DIR}/build/${cfg}/lib"
        PDB_OUTPUT_DIRECTORY_${CFG_UPPER}     "${CMAKE_SOURCE_DIR}/build/${cfg}/bin"
    )
endforeach()

target_include_directories(Nagisa PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_precompile_headers(Nagisa PRIVATE src/pch.h)

target_compile_definitions(Nagisa PRIVATE
    NAGISA_EXPORTS
    _WINDOWS
    _USRDLL
    UNICODE
    _UNICODE
)

if(MSVC)
    target_compile_options(Nagisa PRIVATE /W3 /utf-8 /permissive- /sdl)
    target_link_options(Nagisa PRIVATE /SUBSYSTEM:WINDOWS /DEBUG)
endif()

target_link_libraries(Nagisa PRIVATE
    nagisa_sdk
    safetyhook::safetyhook
    d3d11
    d3dcompiler
    dwrite
    windowscodecs
)
