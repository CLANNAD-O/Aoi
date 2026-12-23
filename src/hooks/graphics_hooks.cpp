#include <pch.h>

#include <app.h>
#include <hooks/graphics_hooks.h>
#include <hooks/hook_manager.h>
#include <hooks/input_hooks.h>
#include <overlay/overlay.h>

namespace Aoi::GraphicsHooks
{
    namespace
    {
        SafetyHookInline        g_PresentHook;
        SafetyHookInline        g_ResizeBuffersHook;

        IDXGISwapChain*         g_SwapChain = nullptr;
        ID3D11Device*           g_Device = nullptr;
        ID3D11DeviceContext*    g_DeviceContext = nullptr;
        ID3D11RenderTargetView* g_RenderTarget = nullptr;
        Aoi::Handle             g_UvmThread = 0;

        void DestroyDummyGraphics(HWND hWnd, const WNDCLASSEXW& dummyWindow, ID3D11Device* device, ID3D11DeviceContext* context, IDXGISwapChain* swapChain)
        {
            if (swapChain != nullptr) swapChain->Release();
            if (context != nullptr) context->Release();
            if (device != nullptr) device->Release();
            if (hWnd != nullptr) ::DestroyWindow(hWnd);
            if (dummyWindow.lpszClassName != nullptr)
                ::UnregisterClassW(dummyWindow.lpszClassName, dummyWindow.hInstance);
        }

        void CreateRenderTarget(IDXGISwapChain* swapChain)
        {
            ID3D11Texture2D* backBuffer = nullptr;
            HRESULT result = swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
            if (FAILED(result))
            {
                Aoi::LogError(App::Logger(), L"IDXGISwapChain::GetBuffer failed: %08X", result);
                return;
            }

            if (backBuffer != nullptr && g_Device != nullptr)
            {
                result = g_Device->CreateRenderTargetView(backBuffer, nullptr, &g_RenderTarget);
                if (FAILED(result))
                {
                    g_RenderTarget = nullptr;
                    Aoi::LogError(App::Logger(), L"ID3D11Device::CreateRenderTargetView failed: %08X", result);
                }
                backBuffer->Release();
            }
        }

        HRESULT WINAPI Hooked_Present(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags)
        {
            if (!Aoi::Gui::Initialized())
            {
                ID3D11Device* device = nullptr;
                HRESULT result = swapChain->GetDevice(IID_PPV_ARGS(&device));
                if (FAILED(result) || device == nullptr)
                {
                    Aoi::LogError(App::Logger(), L"IDXGISwapChain::GetDevice failed: %08X", result);
                    return g_PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, syncInterval, flags);
                }

                ID3D11DeviceContext* context = nullptr;
                device->GetImmediateContext(&context);
                if (context == nullptr)
                {
                    device->Release();
                    Aoi::LogError(App::Logger(), L"ID3D11Device::GetImmediateContext failed");
                    return g_PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, syncInterval, flags);
                }

                DXGI_SWAP_CHAIN_DESC sd{};
                result = swapChain->GetDesc(&sd);
                if (FAILED(result))
                {
                    context->Release();
                    device->Release();
                    Aoi::LogError(App::Logger(), L"IDXGISwapChain::GetDesc failed: %08X", result);
                    return g_PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, syncInterval, flags);
                }

                g_SwapChain = swapChain;
                g_Device = device;
                g_DeviceContext = context;
                InputHooks::SetGameWindow(sd.OutputWindow);
                InputHooks::SetRenderThreadId(::GetCurrentThreadId());

                Aoi::Gui::Initialize((Aoi::Handle)sd.OutputWindow, g_Device);
                Aoi::Gui::SetLogFile(&App::Logger());
                Menu::Prepare();
                InputHooks::RequestToggleMenu();
                g_UvmThread = Aoi::Unity::AttachThread();
            }
            else if (g_SwapChain != nullptr && swapChain != g_SwapChain)
            {
                return g_PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, syncInterval, flags);
            }

            InputHooks::SetRenderThreadId(::GetCurrentThreadId());

            if (g_RenderTarget == nullptr)
                CreateRenderTarget(swapChain);

            ID3D11RenderTargetView* gameRTV = nullptr;
            ID3D11DepthStencilView* backupDSV = nullptr;
            bool renderTargetsBackedUp = false;
            Aoi::Guarded(App::Logger(), __LINE__, [&]
            {
                g_DeviceContext->OMGetRenderTargets(1, &gameRTV, &backupDSV);
                renderTargetsBackedUp = true;
                if (g_RenderTarget != nullptr)
                    g_DeviceContext->OMSetRenderTargets(1, &g_RenderTarget, nullptr);

                Aoi::Gui::BeginFrame();
                Overlay::Render();
                Aoi::Gui::EndFrame();
            });

            if (renderTargetsBackedUp)
                g_DeviceContext->OMSetRenderTargets(1, &gameRTV, backupDSV);
            if (gameRTV != nullptr)
                gameRTV->Release();
            if (backupDSV != nullptr)
                backupDSV->Release();

            return g_PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, syncInterval, flags);
        }

        HRESULT WINAPI Hooked_ResizeBuffers(IDXGISwapChain* swapChain, UINT bufferCount, UINT width, UINT height, DXGI_FORMAT newFormat, UINT swapChainFlags)
        {
            if ((g_SwapChain == nullptr || swapChain == g_SwapChain) && g_RenderTarget != nullptr)
            {
                g_RenderTarget->Release();
                g_RenderTarget = nullptr;
            }

            return g_ResizeBuffersHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT>(
                swapChain, bufferCount, width, height, newFormat, swapChainFlags);
        }
    }

    bool Install()
    {
        Aoi::LogDebug(App::Logger(), L"Hooking graphics...");

        WNDCLASSEXW dummyWindow =
        {
            .cbSize = sizeof(WNDCLASSEXW),
            .style = CS_HREDRAW | CS_VREDRAW,
            .lpfnWndProc = ::DefWindowProcW,
            .cbClsExtra = 0,
            .cbWndExtra = 0,
            .hInstance = ::GetModuleHandleW(nullptr),
            .hIcon = nullptr,
            .hCursor = nullptr,
            .hbrBackground = nullptr,
            .lpszMenuName = nullptr,
            .lpszClassName = L"AoiDummyWindow",
            .hIconSm = nullptr
        };
        ::RegisterClassExW(&dummyWindow);
        HWND hWnd = ::CreateWindowW(dummyWindow.lpszClassName, L"AoiDummyWindow", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, dummyWindow.hInstance, nullptr);
        if (hWnd == nullptr)
        {
            Aoi::LogError(App::Logger(), L"CreateWindow for dummy swapchain failed");
            ::UnregisterClassW(dummyWindow.lpszClassName, dummyWindow.hInstance);
            return false;
        }

        DXGI_SWAP_CHAIN_DESC swapChainDesc =
        {
            .BufferDesc = { .Format = DXGI_FORMAT_R8G8B8A8_UNORM },
            .SampleDesc = { .Count = 1 },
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
                nullptr, driverType, nullptr, flags, featureLevels, (UINT)_countof(featureLevels),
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
            Aoi::LogError(App::Logger(), L"D3D11CreateDeviceAndSwapChain failed: 0x%08X", (unsigned)result);
            DestroyDummyGraphics(hWnd, dummyWindow, device, context, swapChain);
            return false;
        }

        void** vtable = *(void***)(swapChain);
        if (vtable == nullptr)
        {
            Aoi::LogError(App::Logger(), L"Failed to read dummy swapchain vtable");
            DestroyDummyGraphics(hWnd, dummyWindow, device, context, swapChain);
            return false;
        }

        const bool ok =
            Hooks::Install(vtable[8], Hooked_Present, g_PresentHook, "IDXGISwapChain::Present") &&
            Hooks::Install(vtable[13], Hooked_ResizeBuffers, g_ResizeBuffersHook, "IDXGISwapChain::ResizeBuffers");

        DestroyDummyGraphics(hWnd, dummyWindow, device, context, swapChain);
        return ok;
    }
}
