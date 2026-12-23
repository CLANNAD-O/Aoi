#include <pch.h>

#include <cheat.h>
#include <overlay/overlay.h>

namespace Cheat
{
    extern bool Hook(void* ptr, void* detour, SafetyHookInline& out, const char* name);

    static HRESULT WINAPI Hooked_Present(IDXGISwapChain* swapChain, UINT a1, UINT a2);
    static HRESULT WINAPI Hooked_ResizeBuffers(IDXGISwapChain* swapChain, UINT a1, UINT a2, UINT a3, DXGI_FORMAT a4, UINT a5);
    static void CreateRenderTarget(IDXGISwapChain* swapChain);

    static void DestroyDummyGraphics(HWND hWnd, const WNDCLASSEX& dummyWindow, ID3D11Device* device, ID3D11DeviceContext* context, IDXGISwapChain* swapChain)
    {
        if (swapChain != nullptr) swapChain->Release();
        if (context != nullptr) context->Release();
        if (device != nullptr) device->Release();
        if (hWnd != nullptr) ::DestroyWindow(hWnd);
        if (dummyWindow.lpszClassName != nullptr)
            ::UnregisterClass(dummyWindow.lpszClassName, dummyWindow.hInstance);
    }

    bool HookGraphics()
    {
        Hax::LogDebug(G->Logger, L"Hooking graphics...");

        WNDCLASSEX dummyWindow =
        {
            .cbSize = sizeof(WNDCLASSEX),
            .style = CS_HREDRAW | CS_VREDRAW,
            .lpfnWndProc = ::DefWindowProcW,
            .cbClsExtra = 0,
            .cbWndExtra = 0,
            .hInstance = ::GetModuleHandleW(NULL),
            .hIcon = NULL,
            .hCursor = NULL,
            .hbrBackground = NULL,
            .lpszMenuName = nullptr,
            .lpszClassName = L"Dummy window",
            .hIconSm = NULL
        };
        ::RegisterClassEx(&dummyWindow);
        HWND hWnd = ::CreateWindow(dummyWindow.lpszClassName, L"Dummy window", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, dummyWindow.hInstance, nullptr);
        if (hWnd == nullptr)
        {
            Hax::LogError(G->Logger, L"CreateWindow for dummy swapchain failed");
            ::UnregisterClass(dummyWindow.lpszClassName, dummyWindow.hInstance);
            return false;
        }

        DXGI_SWAP_CHAIN_DESC swapChainDesc =
        {
            .BufferDesc = {.Format = DXGI_FORMAT_R8G8B8A8_UNORM},
            .SampleDesc = {.Count = 1},
            .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
            .BufferCount = 2,
            .OutputWindow = hWnd,
            .Windowed = TRUE
        };

        const D3D_FEATURE_LEVEL featureLevels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
        const D3D_DRIVER_TYPE driverTypes[] = { D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP, D3D_DRIVER_TYPE_NULL };

        ID3D11Device* device = nullptr;
        ID3D11DeviceContext* context = nullptr;
        IDXGISwapChain* swapChain = nullptr;

        HRESULT result = E_FAIL;
        for (D3D_DRIVER_TYPE driverType : driverTypes)
        {
            const UINT flags = (driverType == D3D_DRIVER_TYPE_HARDWARE) ? D3D11_CREATE_DEVICE_SINGLETHREADED : 0;
            result = ::D3D11CreateDeviceAndSwapChain
            (
                NULL, driverType, NULL, flags, featureLevels, (UINT)_countof(featureLevels),
                D3D11_SDK_VERSION, &swapChainDesc, &swapChain, &device, nullptr, &context
            );
            if (SUCCEEDED(result) && swapChain != nullptr && device != nullptr && context != nullptr)
                break;

            if (swapChain != nullptr) { swapChain->Release(); swapChain = nullptr; }
            if (context != nullptr) { context->Release(); context = nullptr; }
            if (device != nullptr) { device->Release(); device = nullptr; }
        }

        if (FAILED(result) || swapChain == nullptr || device == nullptr || context == nullptr)
        {
            Hax::LogError(G->Logger, L"D3D11CreateDeviceAndSwapChain failed: 0x%08X", (unsigned)result);
            DestroyDummyGraphics(hWnd, dummyWindow, device, context, swapChain);
            return false;
        }

        void** vtable = *(void***)(swapChain);
        if (vtable == nullptr)
        {
            Hax::LogError(G->Logger, L"Failed to read dummy swapchain vtable");
            DestroyDummyGraphics(hWnd, dummyWindow, device, context, swapChain);
            return false;
        }

        const bool ok =
            Hook(vtable[8], Hooked_Present, G->PresentHook, "IDXGISwapChain::Present") &&
            Hook(vtable[13], Hooked_ResizeBuffers, G->ResizeBuffersHook, "IDXGISwapChain::ResizeBuffers");

        DestroyDummyGraphics(hWnd, dummyWindow, device, context, swapChain);
        return ok;
    }

    static HRESULT WINAPI Hooked_Present(IDXGISwapChain* swapChain, UINT a1, UINT a2)
    {
        if (!Hax::Gui::Initialized())
        {
            ID3D11Device* device = nullptr;
            HRESULT result = swapChain->GetDevice(IID_PPV_ARGS(&device));
            if (FAILED(result) || device == nullptr)
            {
                Hax::LogError(G->Logger, L"IDXGISwapChain::GetDevice failed: %08X", result);
                return G->PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, a1, a2);
            }

            ID3D11DeviceContext* context = nullptr;
            device->GetImmediateContext(&context);
            if (context == nullptr)
            {
                device->Release();
                Hax::LogError(G->Logger, L"ID3D11Device::GetImmediateContext failed");
                return G->PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, a1, a2);
            }

            DXGI_SWAP_CHAIN_DESC sd{};
            result = swapChain->GetDesc(&sd);
            if (FAILED(result))
            {
                context->Release();
                device->Release();
                Hax::LogError(G->Logger, L"IDXGISwapChain::GetDesc failed: %08X", result);
                return G->PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, a1, a2);
            }

            G->SwapChain = swapChain;
            G->Device = device;
            G->DeviceContext = context;
            G->GameWndHandle.store(sd.OutputWindow, std::memory_order_release);
            G->RenderThreadId.store(::GetCurrentThreadId(), std::memory_order_release);

            Hax::Gui::Initialize((Hax::Handle)sd.OutputWindow, G->Device);
            Hax::Gui::SetLogFile(&G->Logger);
            PrepareMenu();
            ToggleMenuVisibility();
            G->UvmThread = Hax::Unity::AttachThread();
        }
        else if (G->SwapChain != nullptr && swapChain != G->SwapChain)
        {
            return G->PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, a1, a2);
        }

        G->RenderThreadId.store(::GetCurrentThreadId(), std::memory_order_release);

        if (G->RenderTarget == nullptr)
            CreateRenderTarget(swapChain);

        ID3D11RenderTargetView* gameRTV = nullptr;
        ID3D11DepthStencilView* backupDSV = nullptr;
        bool renderTargetsBackedUp = false;
        Hax::Guarded(G->Logger, __LINE__, [&]
        {
            G->DeviceContext->OMGetRenderTargets(1, &gameRTV, &backupDSV);
            renderTargetsBackedUp = true;
            if (G->RenderTarget != nullptr)
                G->DeviceContext->OMSetRenderTargets(1, &G->RenderTarget, nullptr);

            Hax::Gui::BeginFrame();
            RenderOverlay();
            Hax::Gui::EndFrame();
        });

        if (renderTargetsBackedUp)
            G->DeviceContext->OMSetRenderTargets(1, &gameRTV, backupDSV);
        if (gameRTV != nullptr)
            gameRTV->Release();
        if (backupDSV != nullptr)
            backupDSV->Release();

        return G->PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, a1, a2);
    }

    static HRESULT WINAPI Hooked_ResizeBuffers(IDXGISwapChain* swapChain, UINT a1, UINT a2, UINT a3, DXGI_FORMAT a4, UINT a5)
    {
        if ((G->SwapChain == nullptr || swapChain == G->SwapChain) && G->RenderTarget != nullptr)
        {
            G->RenderTarget->Release();
            G->RenderTarget = nullptr;
        }

        return G->ResizeBuffersHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT>(swapChain, a1, a2, a3, a4, a5);
    }

    static void CreateRenderTarget(IDXGISwapChain* swapChain)
    {
        ID3D11Texture2D* backBuffer = nullptr;
        HRESULT result = swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
        if (FAILED(result))
        {
            Hax::LogError(G->Logger, L"IDXGISwapChain::GetBuffer failed: %08X", result);
            return;
        }

        if (backBuffer != nullptr && G->Device != nullptr)
        {
            result = G->Device->CreateRenderTargetView(backBuffer, nullptr, &G->RenderTarget);
            if (FAILED(result))
            {
                G->RenderTarget = nullptr;
                Hax::LogError(G->Logger, L"ID3D11Device::CreateRenderTargetView failed: %08X", result);
            }
            backBuffer->Release();
        }
    }
}