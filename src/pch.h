#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <process.h>
#include <dxgi.h>
#include <d3d11.h>
#pragma comment(lib, "d3d11.lib")

#include <sdk/unity/unity.h>
#include <sdk/guarded.h>
#include <sdk/gui/gui_dx11.h>
#include <safetyhook.hpp>
