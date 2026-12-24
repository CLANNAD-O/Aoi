#pragma once

#include "gui.h"

struct ID3D12Device;
struct ID3D12CommandQueue;
struct IDXGISwapChain3;

namespace Aoi::Gui
{
    void Initialize(Handle hwnd, ID3D12Device* device, ID3D12CommandQueue* commandQueue, IDXGISwapChain3* swapChain, LogFile* logger = nullptr);
    void OnBeforeResizeDX12();
    void OnAfterResizeDX12(ID3D12CommandQueue* newQueue = nullptr);
}
