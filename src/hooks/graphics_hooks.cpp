#include <pch.h>

#include <app.h>
#include <hooks/graphics_hooks.h>
#include <hooks/hook_manager.h>
#include <hooks/input_hooks.h>
#include <overlay/overlay.h>

#include <atomic>

namespace Aoi::GraphicsHooks
{
    namespace
    {
        enum class Backend
        {
            None,
            Dx11,
            Dx12
        };

        using PFN_D3D12CreateDevice               = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
        using PFN_CreateDXGIFactory1              = HRESULT(WINAPI*)(REFIID, void**);
        using PFN_D3D11CreateDeviceAndSwapChain   = HRESULT(WINAPI*)(
            IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
            const DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

        SafetyHookInline                    g_PresentHook;
        SafetyHookInline                    g_Present1Hook;
        SafetyHookInline                    g_ResizeBuffersHook;
        SafetyHookInline                    g_ResizeBuffers1Hook;
        SafetyHookInline                    g_ExecuteCommandListsHook;

        Backend                             g_Backend = Backend::None;
        IDXGISwapChain*                     g_SwapChain = nullptr;
        Aoi::Handle                         g_UvmThread = 0;

        // DirectX 11 state
        ID3D11Device*                       g_D3D11Device = nullptr;
        ID3D11DeviceContext*                g_D3D11Context = nullptr;
        ID3D11RenderTargetView*             g_D3D11RenderTarget = nullptr;

        // DirectX 12 state
        std::atomic<ID3D12Device*>          g_D3D12Device{ nullptr };
        std::atomic<ID3D12CommandQueue*>    g_D3D12CommandQueue{ nullptr };
        std::atomic<bool>                   g_ExecuteHookInstalled{ false };

        thread_local bool                   t_InPresent = false;
        thread_local bool                   t_InResize = false;

        struct DummyWindow
        {
            WNDCLASSEXW Class{};
            HWND        Hwnd = nullptr;

            bool Create()
            {
                Class =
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
                ::RegisterClassExW(&Class);
                Hwnd = ::CreateWindowW(Class.lpszClassName, L"AoiDummyWindow", WS_OVERLAPPEDWINDOW,
                    0, 0, 100, 100, nullptr, nullptr, Class.hInstance, nullptr);
                if (Hwnd == nullptr)
                {
                    ::UnregisterClassW(Class.lpszClassName, Class.hInstance);
                    Class.lpszClassName = nullptr;
                    return false;
                }
                return true;
            }

            ~DummyWindow()
            {
                if (Hwnd != nullptr)
                    ::DestroyWindow(Hwnd);
                if (Class.lpszClassName != nullptr)
                    ::UnregisterClassW(Class.lpszClassName, Class.hInstance);
            }
        };

        void CreateD3D11RenderTarget(IDXGISwapChain* swapChain)
        {
            ID3D11Texture2D* backBuffer = nullptr;
            HRESULT result = swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
            if (FAILED(result))
            {
                Aoi::LogError(App::Logger(), L"IDXGISwapChain::GetBuffer failed: %08X", result);
                return;
            }

            if (backBuffer != nullptr && g_D3D11Device != nullptr)
            {
                result = g_D3D11Device->CreateRenderTargetView(backBuffer, nullptr, &g_D3D11RenderTarget);
                if (FAILED(result))
                {
                    g_D3D11RenderTarget = nullptr;
                    Aoi::LogError(App::Logger(), L"ID3D11Device::CreateRenderTargetView failed: %08X", result);
                }
                backBuffer->Release();
            }
        }

        void WINAPI Hooked_ExecuteCommandLists(ID3D12CommandQueue* queue, UINT numCommandLists, ID3D12CommandList* const* ppCommandLists)
        {
            if (g_D3D12CommandQueue.load(std::memory_order_acquire) == nullptr && queue != nullptr)
            {
                if (queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT)
                {
                    ID3D12Device* expectedDevice = g_D3D12Device.load(std::memory_order_acquire);
                    if (expectedDevice != nullptr)
                    {
                        ID3D12Device* queueDevice = nullptr;
                        if (SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&queueDevice))) && queueDevice != nullptr)
                        {
                            if (queueDevice == expectedDevice)
                            {
                                ID3D12CommandQueue* expectedNull = nullptr;
                                if (g_D3D12CommandQueue.compare_exchange_strong(expectedNull, queue, std::memory_order_acq_rel))
                                    queue->AddRef();
                            }
                            queueDevice->Release();
                        }
                    }
                }
            }

            g_ExecuteCommandListsHook.unsafe_stdcall<void, ID3D12CommandQueue*, UINT, ID3D12CommandList* const*>(
                queue, numCommandLists, ppCommandLists);
        }

        bool EnsureExecuteCommandListsHook(ID3D12Device* device)
        {
            if (g_ExecuteHookInstalled.load(std::memory_order_acquire))
                return true;

            if (device == nullptr)
                return false;

            D3D12_COMMAND_QUEUE_DESC qDesc{};
            qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;

            ID3D12CommandQueue* tempQueue = nullptr;
            if (FAILED(device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&tempQueue))) || tempQueue == nullptr)
                return false;

            void** qVtable = *reinterpret_cast<void***>(tempQueue);
            bool ok = false;
            if (qVtable != nullptr)
                ok = Hooks::Install(qVtable[10], Hooked_ExecuteCommandLists, g_ExecuteCommandListsHook, "ID3D12CommandQueue::ExecuteCommandLists");

            tempQueue->Release();
            if (ok)
                g_ExecuteHookInstalled.store(true, std::memory_order_release);
            return ok;
        }

        void FinishCommonOverlayInit(HWND outputWindow)
        {
            InputHooks::SetGameWindow(outputWindow);
            Aoi::Gui::SetLogFile(&App::Logger());
            Menu::Prepare();
            InputHooks::RequestToggleMenu();
            g_UvmThread = Aoi::Unity::AttachThread();
        }

        bool TryInitializeBackend(IDXGISwapChain* swapChain)
        {
            // Probe DirectX 12 first (DX12 games may also have d3d11.dll loaded by overlays/media).
            ID3D12Device* d3d12Device = nullptr;
            if (SUCCEEDED(swapChain->GetDevice(IID_PPV_ARGS(&d3d12Device))) && d3d12Device != nullptr)
            {
                ID3D12Device* expectedNull = nullptr;
                if (g_D3D12Device.compare_exchange_strong(expectedNull, d3d12Device, std::memory_order_acq_rel))
                    d3d12Device->AddRef();

                if (!g_ExecuteHookInstalled.load(std::memory_order_acquire))
                    EnsureExecuteCommandListsHook(d3d12Device);

                ID3D12CommandQueue* queue = g_D3D12CommandQueue.load(std::memory_order_acquire);
                if (queue == nullptr)
                {
                    d3d12Device->Release();
                    return false; // Wait until ExecuteCommandLists captures the game's Direct queue.
                }

                IDXGISwapChain3* swapChain3 = nullptr;
                if (FAILED(swapChain->QueryInterface(IID_PPV_ARGS(&swapChain3))) || swapChain3 == nullptr)
                {
                    Aoi::LogError(App::Logger(), L"IDXGISwapChain3 query failed on DX12 swapchain");
                    d3d12Device->Release();
                    return false;
                }

                DXGI_SWAP_CHAIN_DESC sd{};
                if (FAILED(swapChain->GetDesc(&sd)))
                {
                    Aoi::LogError(App::Logger(), L"IDXGISwapChain::GetDesc failed on DX12 swapchain");
                    swapChain3->Release();
                    d3d12Device->Release();
                    return false;
                }

                g_SwapChain = swapChain;
                g_Backend = Backend::Dx12;

                Aoi::Gui::Initialize((Aoi::Handle)sd.OutputWindow, d3d12Device, queue, swapChain3, &App::Logger());
                FinishCommonOverlayInit(sd.OutputWindow);
                if (g_ExecuteHookInstalled.exchange(false, std::memory_order_acq_rel))
                    Hooks::Disable(g_ExecuteCommandListsHook);
                Aoi::Log(App::Logger(), L"Initialized DirectX 12 overlay backend");

                swapChain3->Release();
                d3d12Device->Release();
                return true;
            }

            // Probe DirectX 11.
            ID3D11Device* d3d11Device = nullptr;
            if (SUCCEEDED(swapChain->GetDevice(IID_PPV_ARGS(&d3d11Device))) && d3d11Device != nullptr)
            {
                ID3D11DeviceContext* context = nullptr;
                d3d11Device->GetImmediateContext(&context);
                if (context == nullptr)
                {
                    d3d11Device->Release();
                    Aoi::LogError(App::Logger(), L"ID3D11Device::GetImmediateContext failed");
                    return false;
                }

                DXGI_SWAP_CHAIN_DESC sd{};
                HRESULT result = swapChain->GetDesc(&sd);
                if (FAILED(result))
                {
                    context->Release();
                    d3d11Device->Release();
                    Aoi::LogError(App::Logger(), L"IDXGISwapChain::GetDesc failed: %08X", result);
                    return false;
                }

                if (g_ExecuteHookInstalled.exchange(false, std::memory_order_acq_rel))
                    Hooks::Disable(g_ExecuteCommandListsHook);

                g_SwapChain = swapChain;
                g_D3D11Device = d3d11Device;
                g_D3D11Context = context;
                g_Backend = Backend::Dx11;

                Aoi::Gui::Initialize((Aoi::Handle)sd.OutputWindow, g_D3D11Device, &App::Logger());
                FinishCommonOverlayInit(sd.OutputWindow);
                Aoi::Log(App::Logger(), L"Initialized DirectX 11 overlay backend");
                return true;
            }

            return false;
        }

        void RenderOverlayForPresent(IDXGISwapChain* swapChain)
        {
            if (!Aoi::Gui::Initialized())
            {
                if (!TryInitializeBackend(swapChain))
                    return;
            }
            else if (g_SwapChain != nullptr && swapChain != g_SwapChain)
            {
                return;
            }

            if (g_Backend == Backend::Dx11)
            {
                if (g_D3D11RenderTarget == nullptr)
                    CreateD3D11RenderTarget(swapChain);

                ID3D11RenderTargetView* gameRTV = nullptr;
                ID3D11DepthStencilView* backupDSV = nullptr;
                bool renderTargetsBackedUp = false;
                Aoi::Guarded(App::Logger(), __LINE__, [&]
                {
                    g_D3D11Context->OMGetRenderTargets(1, &gameRTV, &backupDSV);
                    renderTargetsBackedUp = true;
                    if (g_D3D11RenderTarget != nullptr)
                        g_D3D11Context->OMSetRenderTargets(1, &g_D3D11RenderTarget, nullptr);

                    Aoi::Gui::BeginFrame();
                    Overlay::Render();
                    Aoi::Gui::EndFrame();
                });

                if (renderTargetsBackedUp)
                    g_D3D11Context->OMSetRenderTargets(1, &gameRTV, backupDSV);
                if (gameRTV != nullptr)
                    gameRTV->Release();
                if (backupDSV != nullptr)
                    backupDSV->Release();
            }
            else if (g_Backend == Backend::Dx12)
            {
                Aoi::Guarded(App::Logger(), __LINE__, [&]
                {
                    Aoi::Gui::BeginFrame();
                    Overlay::Render();
                    Aoi::Gui::EndFrame();
                });
            }
        }

        HRESULT WINAPI Hooked_Present(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags)
        {
            if (!t_InPresent && (flags & DXGI_PRESENT_TEST) == 0)
            {
                t_InPresent = true;
                RenderOverlayForPresent(swapChain);
                t_InPresent = false;
            }

            return g_PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, syncInterval, flags);
        }

        HRESULT WINAPI Hooked_Present1(IDXGISwapChain1* swapChain, UINT syncInterval, UINT presentFlags, const DXGI_PRESENT_PARAMETERS* presentParameters)
        {
            if (!t_InPresent && (presentFlags & DXGI_PRESENT_TEST) == 0)
            {
                t_InPresent = true;
                RenderOverlayForPresent(swapChain);
                t_InPresent = false;
            }

            return g_Present1Hook.unsafe_stdcall<HRESULT, IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*>(
                swapChain, syncInterval, presentFlags, presentParameters);
        }

        void OnBeforeSwapChainResize(IDXGISwapChain* swapChain)
        {
            if (g_SwapChain != nullptr && swapChain != g_SwapChain)
                return;

            if (g_Backend == Backend::Dx11 && g_D3D11RenderTarget != nullptr)
            {
                g_D3D11RenderTarget->Release();
                g_D3D11RenderTarget = nullptr;
            }
            else if (g_Backend == Backend::Dx12)
            {
                Aoi::Gui::OnBeforeResizeDX12();
            }
        }

        void OnAfterSwapChainResize(IDXGISwapChain* swapChain, HRESULT hr)
        {
            if (FAILED(hr) || (g_SwapChain != nullptr && swapChain != g_SwapChain))
                return;

            if (g_Backend == Backend::Dx12)
                Aoi::Gui::OnAfterResizeDX12();
            if (Aoi::Gui::Initialized())
                Aoi::Gui::RefreshViewportScale();
        }

        HRESULT WINAPI Hooked_ResizeBuffers(IDXGISwapChain* swapChain, UINT bufferCount, UINT width, UINT height, DXGI_FORMAT newFormat, UINT swapChainFlags)
        {
            const bool outer = !t_InResize;
            if (outer)
            {
                t_InResize = true;
                OnBeforeSwapChainResize(swapChain);
            }

            HRESULT hr = g_ResizeBuffersHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT>(
                swapChain, bufferCount, width, height, newFormat, swapChainFlags);

            if (outer)
            {
                OnAfterSwapChainResize(swapChain, hr);
                t_InResize = false;
            }

            return hr;
        }

        HRESULT WINAPI Hooked_ResizeBuffers1(
            IDXGISwapChain3* swapChain,
            UINT bufferCount,
            UINT width,
            UINT height,
            DXGI_FORMAT format,
            UINT swapChainFlags,
            const UINT* pCreationNodeMask,
            IUnknown* const* ppPresentQueue)
        {
            const bool outer = !t_InResize;
            if (outer)
            {
                t_InResize = true;
                OnBeforeSwapChainResize(swapChain);
            }

            HRESULT hr = g_ResizeBuffers1Hook.unsafe_stdcall<
                HRESULT, IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*>(
                swapChain, bufferCount, width, height, format, swapChainFlags, pCreationNodeMask, ppPresentQueue);

            if (outer)
            {
                OnAfterSwapChainResize(swapChain, hr);
                t_InResize = false;
            }

            return hr;
        }

        bool InstallSwapChainHooks(IDXGISwapChain* swapChain)
        {
            void** vtable = *reinterpret_cast<void***>(swapChain);
            if (vtable == nullptr)
            {
                Aoi::LogError(App::Logger(), L"Failed to read dummy swapchain vtable");
                return false;
            }

            bool ok =
                Hooks::Install(vtable[8],  Hooked_Present,       g_PresentHook,       "IDXGISwapChain::Present") &&
                Hooks::Install(vtable[13], Hooked_ResizeBuffers, g_ResizeBuffersHook, "IDXGISwapChain::ResizeBuffers");

            if (ok)
            {
                IDXGISwapChain1* sc1 = nullptr;
                if (SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&sc1))) && sc1 != nullptr)
                {
                    void** vtable1 = *reinterpret_cast<void***>(sc1);
                    if (vtable1 != nullptr && vtable1[22] != nullptr && vtable1[22] != vtable[8])
                        (void)Hooks::Install(vtable1[22], Hooked_Present1, g_Present1Hook, "IDXGISwapChain1::Present1");
                    sc1->Release();
                }

                IDXGISwapChain3* sc3 = nullptr;
                if (SUCCEEDED(swapChain->QueryInterface(IID_PPV_ARGS(&sc3))) && sc3 != nullptr)
                {
                    void** vtable3 = *reinterpret_cast<void***>(sc3);
                    if (vtable3 != nullptr && vtable3[39] != nullptr && vtable3[39] != vtable[13])
                        (void)Hooks::Install(vtable3[39], Hooked_ResizeBuffers1, g_ResizeBuffers1Hook, "IDXGISwapChain3::ResizeBuffers1");
                    sc3->Release();
                }
            }

            return ok;
        }

        bool TryInstallViaDummyDx12(HWND hWnd)
        {
            HMODULE d3d12Mod = ::GetModuleHandleW(L"d3d12.dll");
            HMODULE dxgiMod  = ::GetModuleHandleW(L"dxgi.dll");
            if (d3d12Mod == nullptr || dxgiMod == nullptr)
                return false;

            auto createDeviceFn = reinterpret_cast<PFN_D3D12CreateDevice>(::GetProcAddress(d3d12Mod, "D3D12CreateDevice"));
            auto createFactoryFn = reinterpret_cast<PFN_CreateDXGIFactory1>(::GetProcAddress(dxgiMod, "CreateDXGIFactory1"));
            if (createDeviceFn == nullptr || createFactoryFn == nullptr)
                return false;

            IDXGIFactory4* factory = nullptr;
            if (FAILED(createFactoryFn(IID_PPV_ARGS(&factory))) || factory == nullptr)
                return false;

            ID3D12Device* device = nullptr;
            HRESULT hr = createDeviceFn(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
            if (FAILED(hr) || device == nullptr)
            {
                IDXGIAdapter* warpAdapter = nullptr;
                if (SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warpAdapter))) && warpAdapter != nullptr)
                {
                    hr = createDeviceFn(warpAdapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
                    warpAdapter->Release();
                }
            }

            if (FAILED(hr) || device == nullptr)
            {
                factory->Release();
                return false;
            }

            D3D12_COMMAND_QUEUE_DESC qDesc{};
            qDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            qDesc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;

            ID3D12CommandQueue* queue = nullptr;
            if (FAILED(device->CreateCommandQueue(&qDesc, IID_PPV_ARGS(&queue))) || queue == nullptr)
            {
                device->Release();
                factory->Release();
                return false;
            }

            DXGI_SWAP_CHAIN_DESC1 scDesc{};
            scDesc.BufferCount = 2;
            scDesc.Width = 100;
            scDesc.Height = 100;
            scDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            scDesc.SampleDesc.Count = 1;

            IDXGISwapChain1* swapChain = nullptr;
            hr = factory->CreateSwapChainForHwnd(queue, hWnd, &scDesc, nullptr, nullptr, &swapChain);

            bool ok = false;
            if (SUCCEEDED(hr) && swapChain != nullptr)
            {
                void** qVtable = *reinterpret_cast<void***>(queue);
                if (qVtable != nullptr)
                {
                    if (Hooks::Install(qVtable[10], Hooked_ExecuteCommandLists, g_ExecuteCommandListsHook, "ID3D12CommandQueue::ExecuteCommandLists"))
                        g_ExecuteHookInstalled.store(true, std::memory_order_release);
                }

                ok = InstallSwapChainHooks(swapChain);
                swapChain->Release();
            }

            queue->Release();
            device->Release();
            factory->Release();
            return ok;
        }

        bool TryInstallViaDummyDx11(HWND hWnd)
        {
            HMODULE d3d11Mod = ::GetModuleHandleW(L"d3d11.dll");
            if (d3d11Mod == nullptr)
            {
                Aoi::LogError(App::Logger(), L"d3d11.dll is not loaded");
                return false;
            }

            auto createDeviceAndSwapChainFn = reinterpret_cast<PFN_D3D11CreateDeviceAndSwapChain>(
                ::GetProcAddress(d3d11Mod, "D3D11CreateDeviceAndSwapChain"));
            if (createDeviceAndSwapChainFn == nullptr)
            {
                Aoi::LogError(App::Logger(), L"D3D11CreateDeviceAndSwapChain not found");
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
                result = createDeviceAndSwapChainFn
                (
                    nullptr, driverType, nullptr, flags, featureLevels, (UINT)_countof(featureLevels),
                    D3D11_SDK_VERSION, &swapChainDesc, &swapChain, &device, nullptr, &context
                );
                if (SUCCEEDED(result) && swapChain != nullptr && device != nullptr && context != nullptr)
                    break;

                if (swapChain != nullptr) { swapChain->Release(); swapChain = nullptr; }
                if (context != nullptr)   { context->Release(); context = nullptr; }
                if (device != nullptr)    { device->Release(); device = nullptr; }
            }

            if (FAILED(result) || swapChain == nullptr || device == nullptr || context == nullptr)
            {
                Aoi::LogError(App::Logger(), L"D3D11CreateDeviceAndSwapChain failed: 0x%08X", (unsigned)result);
                if (swapChain != nullptr) swapChain->Release();
                if (context != nullptr)   context->Release();
                if (device != nullptr)    device->Release();
                return false;
            }

            const bool ok = InstallSwapChainHooks(swapChain);
            swapChain->Release();
            context->Release();
            device->Release();
            return ok;
        }
    }

    bool Install()
    {
        Aoi::LogDebug(App::Logger(), L"Hooking graphics (DX11 / DX12)...");

        DummyWindow dummy;
        if (!dummy.Create())
        {
            Aoi::LogError(App::Logger(), L"CreateWindow for dummy swapchain failed");
            return false;
        }

        if (::GetModuleHandleW(L"d3d12.dll") != nullptr)
        {
            if (TryInstallViaDummyDx12(dummy.Hwnd))
                return true;
            Aoi::LogWarning(App::Logger(), L"Dummy DX12 swapchain setup failed; falling back to DX11 DXGI probe");
        }

        return TryInstallViaDummyDx11(dummy.Hwnd);
    }
}
