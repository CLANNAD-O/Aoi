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
        HWND                                g_OutputWindow = nullptr;
        bool                                g_InitialMenuToggleSent = false;

        // DirectX 11 state
        ID3D11Device*                       g_D3D11Device = nullptr;
        ID3D11DeviceContext*                g_D3D11Context = nullptr;
        ID3D11RenderTargetView*             g_D3D11RenderTarget = nullptr;

        // DirectX 12 state
        SRWLOCK                             g_Dx12CaptureLock = SRWLOCK_INIT;
        std::atomic<bool>                   g_Dx12CaptureActive{ false };
        ID3D12Device*                       g_D3D12Device = nullptr;
        ID3D12CommandQueue*                 g_D3D12CommandQueue = nullptr;
        std::atomic<bool>                   g_ExecuteHookInstalled{ false };
        std::atomic<bool>                   g_ExecuteHookAttempted{ false };

        thread_local bool                   t_InPresent = false;
        thread_local bool                   t_InResize = false;

        INIT_ONCE                           g_RenderLockOnce = INIT_ONCE_STATIC_INIT;
        CRITICAL_SECTION                    g_RenderLock{};

        BOOL CALLBACK InitRenderLockOnce(PINIT_ONCE, PVOID, PVOID*)
        {
            ::InitializeCriticalSection(&g_RenderLock);
            return TRUE;
        }

        CRITICAL_SECTION& GetRenderLock()
        {
            ::InitOnceExecuteOnce(&g_RenderLockOnce, InitRenderLockOnce, nullptr, nullptr);
            return g_RenderLock;
        }

        struct ScopedRenderLock
        {
            CRITICAL_SECTION& Cs;
            ScopedRenderLock() : Cs(GetRenderLock()) { ::EnterCriticalSection(&Cs); }
            ~ScopedRenderLock() { ::LeaveCriticalSection(&Cs); }
            ScopedRenderLock(const ScopedRenderLock&) = delete;
            ScopedRenderLock& operator=(const ScopedRenderLock&) = delete;
        };

        struct ScopedFlag
        {
            bool& Flag;
            explicit ScopedFlag(bool& flag) : Flag(flag) { Flag = true; }
            ~ScopedFlag() { Flag = false; }
            ScopedFlag(const ScopedFlag&) = delete;
            ScopedFlag& operator=(const ScopedFlag&) = delete;
        };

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

        bool SameComIdentity(IUnknown* a, IUnknown* b)
        {
            if (a == b)
                return true;
            if (a == nullptr || b == nullptr)
                return false;

            IUnknown* unkA = nullptr;
            IUnknown* unkB = nullptr;
            const bool okA = SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&unkA))) && unkA != nullptr;
            const bool okB = SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&unkB))) && unkB != nullptr;
            const bool same = okA && okB && (unkA == unkB);
            if (unkA != nullptr) unkA->Release();
            if (unkB != nullptr) unkB->Release();
            return same;
        }

        bool IsValidOutputWindow(HWND hwnd)
        {
            if (hwnd == nullptr || !::IsWindow(hwnd))
                return false;

            RECT rc{};
            if (!::GetClientRect(hwnd, &rc))
                return false;
            return (rc.right - rc.left) > 0 && (rc.bottom - rc.top) > 0;
        }

        void EnsureCurrentThreadAttachedToUnity()
        {
            struct ThreadAttachGuard
            {
                Aoi::Handle Thread = 0;
                ThreadAttachGuard() : Thread(Aoi::Unity::AttachThread()) {}
                ~ThreadAttachGuard()
                {
                    if (Thread != 0)
                        Aoi::Unity::DetachThread(Thread);
                }
            };
            static thread_local ThreadAttachGuard t_AttachGuard;
            (void)t_AttachGuard;
        }

        void CreateD3D11RenderTarget(IDXGISwapChain* swapChain)
        {
            ID3D11Texture2D* backBuffer = nullptr;
            HRESULT result = swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
            if (FAILED(result) || backBuffer == nullptr)
            {
                Aoi::LogError(App::Logger(), L"IDXGISwapChain::GetBuffer failed: %08X", result);
                return;
            }

            D3D11_TEXTURE2D_DESC bbDesc{};
            backBuffer->GetDesc(&bbDesc);
            if (bbDesc.Width > 0 && bbDesc.Height > 0)
                Aoi::Gui::SetBackBufferSize(bbDesc.Width, bbDesc.Height);

            if (g_D3D11Device != nullptr)
            {
                result = g_D3D11Device->CreateRenderTargetView(backBuffer, nullptr, &g_D3D11RenderTarget);
                if (FAILED(result))
                {
                    g_D3D11RenderTarget = nullptr;
                    Aoi::LogError(App::Logger(), L"ID3D11Device::CreateRenderTargetView failed: %08X", result);
                }
            }
            backBuffer->Release();
        }

        void WINAPI Hooked_ExecuteCommandLists(ID3D12CommandQueue* queue, UINT numCommandLists, ID3D12CommandList* const* ppCommandLists)
        {
            if (g_Dx12CaptureActive.load(std::memory_order_acquire) && queue != nullptr)
            {
                if (queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT)
                {
                    ID3D12Device* queueDevice = nullptr;
                    if (SUCCEEDED(queue->GetDevice(IID_PPV_ARGS(&queueDevice))) && queueDevice != nullptr)
                    {
                        ::AcquireSRWLockExclusive(&g_Dx12CaptureLock);
                        if (g_Dx12CaptureActive.load(std::memory_order_relaxed) &&
                            g_D3D12CommandQueue == nullptr &&
                            g_D3D12Device != nullptr &&
                            SameComIdentity(queueDevice, g_D3D12Device))
                        {
                            queue->AddRef();
                            g_D3D12CommandQueue = queue;
                            g_Dx12CaptureActive.store(false, std::memory_order_release);
                        }
                        ::ReleaseSRWLockExclusive(&g_Dx12CaptureLock);
                        queueDevice->Release();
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
            if (g_ExecuteHookAttempted.exchange(true, std::memory_order_acq_rel))
                return false;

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

        void ReleaseCapturedDx12Refs()
        {
            ID3D12CommandQueue* capturedQueue = nullptr;
            ID3D12Device* capturedDevice = nullptr;

            ::AcquireSRWLockExclusive(&g_Dx12CaptureLock);
            g_Dx12CaptureActive.store(false, std::memory_order_release);
            capturedQueue = g_D3D12CommandQueue;
            g_D3D12CommandQueue = nullptr;
            capturedDevice = g_D3D12Device;
            g_D3D12Device = nullptr;
            ::ReleaseSRWLockExclusive(&g_Dx12CaptureLock);

            if (capturedQueue != nullptr)
                capturedQueue->Release();
            if (capturedDevice != nullptr)
                capturedDevice->Release();
        }

        void ResetGraphicsBackendLocked()
        {
            if (Aoi::Gui::Initialized())
                Aoi::Gui::Shutdown();

            if (g_D3D11RenderTarget != nullptr)
            {
                g_D3D11RenderTarget->Release();
                g_D3D11RenderTarget = nullptr;
            }
            if (g_D3D11Context != nullptr)
            {
                g_D3D11Context->Release();
                g_D3D11Context = nullptr;
            }
            if (g_D3D11Device != nullptr)
            {
                g_D3D11Device->Release();
                g_D3D11Device = nullptr;
            }

            ReleaseCapturedDx12Refs();
            g_ExecuteHookAttempted.store(false, std::memory_order_release);
            g_SwapChain = nullptr;
            g_OutputWindow = nullptr;
            g_Backend = Backend::None;
        }

        void FinishCommonOverlayInit(HWND outputWindow)
        {
            InputHooks::SetGameWindow(outputWindow);
            Aoi::Gui::SetLogFile(&App::Logger());
            Menu::Prepare();
            if (!g_InitialMenuToggleSent)
            {
                g_InitialMenuToggleSent = true;
                InputHooks::RequestToggleMenu();
            }
            EnsureCurrentThreadAttachedToUnity();
        }

        bool TryInitializeBackend(IDXGISwapChain* swapChain)
        {
            DXGI_SWAP_CHAIN_DESC sd{};
            if (FAILED(swapChain->GetDesc(&sd)) || !IsValidOutputWindow(sd.OutputWindow))
                return false;

            // Probe DirectX 12 first (DX12 games may also have d3d11.dll loaded by overlays/media).
            ID3D12Device* d3d12Device = nullptr;
            if (SUCCEEDED(swapChain->GetDevice(IID_PPV_ARGS(&d3d12Device))) && d3d12Device != nullptr)
            {
                ID3D12CommandQueue* queue = nullptr;
                ::AcquireSRWLockExclusive(&g_Dx12CaptureLock);
                if (g_D3D12Device == nullptr)
                {
                    d3d12Device->AddRef();
                    g_D3D12Device = d3d12Device;
                }
                if (g_D3D12CommandQueue != nullptr)
                {
                    queue = g_D3D12CommandQueue;
                    queue->AddRef();
                }
                else
                {
                    g_Dx12CaptureActive.store(true, std::memory_order_release);
                }
                ::ReleaseSRWLockExclusive(&g_Dx12CaptureLock);

                if (!g_ExecuteHookInstalled.load(std::memory_order_acquire))
                    EnsureExecuteCommandListsHook(d3d12Device);

                if (queue == nullptr)
                {
                    d3d12Device->Release();
                    return false; // Wait until ExecuteCommandLists captures the game's Direct queue.
                }

                IDXGISwapChain3* swapChain3 = nullptr;
                if (FAILED(swapChain->QueryInterface(IID_PPV_ARGS(&swapChain3))) || swapChain3 == nullptr)
                {
                    Aoi::LogError(App::Logger(), L"IDXGISwapChain3 query failed on DX12 swapchain");
                    queue->Release();
                    d3d12Device->Release();
                    return false;
                }

                if (!Aoi::Gui::Initialize((Aoi::Handle)sd.OutputWindow, d3d12Device, queue, swapChain3, &App::Logger()))
                {
                    Aoi::LogError(App::Logger(), L"Failed to initialize DirectX 12 GUI backend");
                    swapChain3->Release();
                    queue->Release();
                    d3d12Device->Release();
                    return false;
                }

                g_SwapChain = swapChain;
                g_OutputWindow = sd.OutputWindow;
                g_Backend = Backend::Dx12;

                FinishCommonOverlayInit(sd.OutputWindow);
                if (g_ExecuteHookInstalled.exchange(false, std::memory_order_acq_rel))
                    Hooks::Disable(g_ExecuteCommandListsHook);
                ReleaseCapturedDx12Refs();
                Aoi::Log(App::Logger(), L"Initialized DirectX 12 overlay backend");

                swapChain3->Release();
                queue->Release();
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

                if (!Aoi::Gui::Initialize((Aoi::Handle)sd.OutputWindow, d3d11Device, &App::Logger()))
                {
                    context->Release();
                    d3d11Device->Release();
                    Aoi::LogError(App::Logger(), L"Failed to initialize DirectX 11 GUI backend");
                    return false;
                }

                if (g_ExecuteHookInstalled.exchange(false, std::memory_order_acq_rel))
                    Hooks::Disable(g_ExecuteCommandListsHook);
                ReleaseCapturedDx12Refs();

                g_SwapChain = swapChain;
                g_OutputWindow = sd.OutputWindow;
                g_D3D11Device = d3d11Device;
                g_D3D11Context = context;
                g_Backend = Backend::Dx11;

                FinishCommonOverlayInit(sd.OutputWindow);
                Aoi::Log(App::Logger(), L"Initialized DirectX 11 overlay backend");
                return true;
            }

            return false;
        }

        void RenderOverlayForPresent(IDXGISwapChain* swapChain)
        {
            if (Aoi::Gui::Initialized())
            {
                if (g_Backend == Backend::Dx11 && g_D3D11Device != nullptr && g_D3D11Device->GetDeviceRemovedReason() != S_OK)
                {
                    Aoi::LogWarning(App::Logger(), L"DX11 device lost; resetting overlay backend");
                    ResetGraphicsBackendLocked();
                    return;
                }

                if (g_SwapChain != nullptr && swapChain != g_SwapChain)
                {
                    DXGI_SWAP_CHAIN_DESC sd{};
                    const bool validNew = SUCCEEDED(swapChain->GetDesc(&sd)) && IsValidOutputWindow(sd.OutputWindow);
                    const bool oldWindowGone = (g_OutputWindow == nullptr || !::IsWindow(g_OutputWindow));
                    const bool replacedPrimary = validNew && (oldWindowGone || sd.OutputWindow == g_OutputWindow);
                    if (!replacedPrimary)
                        return;

                    Aoi::LogWarning(App::Logger(), L"Primary swapchain recreated; reinitializing overlay backend");
                    ResetGraphicsBackendLocked();
                }
            }

            if (!Aoi::Gui::Initialized())
            {
                if (!TryInitializeBackend(swapChain))
                    return;
            }

            EnsureCurrentThreadAttachedToUnity();

            if (g_Backend == Backend::Dx11)
            {
                if (g_D3D11RenderTarget == nullptr)
                    CreateD3D11RenderTarget(swapChain);
                if (g_D3D11RenderTarget == nullptr)
                    return;

                struct D3D11RtvRestoreGuard
                {
                    ID3D11DeviceContext*    Ctx = nullptr;
                    ID3D11RenderTargetView* Rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
                    ID3D11DepthStencilView* Dsv = nullptr;

                    explicit D3D11RtvRestoreGuard(ID3D11DeviceContext* ctx) : Ctx(ctx)
                    {
                        Ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, Rtvs, &Dsv);
                    }

                    ~D3D11RtvRestoreGuard()
                    {
                        Ctx->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, Rtvs, Dsv);
                        for (ID3D11RenderTargetView* rtv : Rtvs)
                        {
                            if (rtv != nullptr)
                                rtv->Release();
                        }
                        if (Dsv != nullptr)
                            Dsv->Release();
                    }
                };

                D3D11RtvRestoreGuard rtvGuard(g_D3D11Context);
                g_D3D11Context->OMSetRenderTargets(1, &g_D3D11RenderTarget, nullptr);

                Aoi::Guarded(App::Logger(), __LINE__, [&]
                {
                    Aoi::Gui::BeginFrame();
                    Overlay::Render();
                    Aoi::Gui::EndFrame();
                });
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
                ScopedFlag inPresent(t_InPresent);
                ScopedRenderLock lock;
                RenderOverlayForPresent(swapChain);
            }

            return g_PresentHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT>(swapChain, syncInterval, flags);
        }

        HRESULT WINAPI Hooked_Present1(IDXGISwapChain1* swapChain, UINT syncInterval, UINT presentFlags, const DXGI_PRESENT_PARAMETERS* presentParameters)
        {
            if (!t_InPresent && (presentFlags & DXGI_PRESENT_TEST) == 0)
            {
                ScopedFlag inPresent(t_InPresent);
                ScopedRenderLock lock;
                RenderOverlayForPresent(swapChain);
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
            if (g_SwapChain != nullptr && swapChain != g_SwapChain)
                return;

            const bool deviceLost = (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET);
            if (deviceLost)
            {
                Aoi::LogWarning(App::Logger(), L"SwapChain ResizeBuffers reported device lost (0x%08X); resetting overlay backend", (unsigned)hr);
                ResetGraphicsBackendLocked();
                return;
            }
            if (g_Backend == Backend::Dx12)
                Aoi::Gui::OnAfterResizeDX12();
            if (SUCCEEDED(hr) && Aoi::Gui::Initialized())
                Aoi::Gui::RefreshViewportScale();
        }

        HRESULT WINAPI Hooked_ResizeBuffers(IDXGISwapChain* swapChain, UINT bufferCount, UINT width, UINT height, DXGI_FORMAT newFormat, UINT swapChainFlags)
        {
            if (!t_InResize)
            {
                ScopedFlag inResize(t_InResize);
                ScopedRenderLock lock;
                OnBeforeSwapChainResize(swapChain);

                HRESULT hr = g_ResizeBuffersHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT>(
                    swapChain, bufferCount, width, height, newFormat, swapChainFlags);

                OnAfterSwapChainResize(swapChain, hr);
                return hr;
            }

            return g_ResizeBuffersHook.unsafe_stdcall<HRESULT, IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT>(
                swapChain, bufferCount, width, height, newFormat, swapChainFlags);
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
            if (!t_InResize)
            {
                ScopedFlag inResize(t_InResize);
                ScopedRenderLock lock;
                OnBeforeSwapChainResize(swapChain);

                HRESULT hr = g_ResizeBuffers1Hook.unsafe_stdcall<
                    HRESULT, IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*>(
                    swapChain, bufferCount, width, height, format, swapChainFlags, pCreationNodeMask, ppPresentQueue);

                OnAfterSwapChainResize(swapChain, hr);
                return hr;
            }

            return g_ResizeBuffers1Hook.unsafe_stdcall<
                HRESULT, IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*>(
                swapChain, bufferCount, width, height, format, swapChainFlags, pCreationNodeMask, ppPresentQueue);
        }

        bool InstallSwapChainHooks(IDXGISwapChain* swapChain)
        {
            void** vtable = *reinterpret_cast<void***>(swapChain);
            if (vtable == nullptr)
            {
                Aoi::LogError(App::Logger(), L"Failed to read dummy swapchain vtable");
                return false;
            }

            if (!Hooks::Install(vtable[8], Hooked_Present, g_PresentHook, "IDXGISwapChain::Present"))
                return false;

            if (!Hooks::Install(vtable[13], Hooked_ResizeBuffers, g_ResizeBuffersHook, "IDXGISwapChain::ResizeBuffers"))
            {
                Hooks::Disable(g_PresentHook);
                g_PresentHook = {};
                return false;
            }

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

            return true;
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

                if (!ok && g_ExecuteHookInstalled.exchange(false, std::memory_order_acq_rel))
                {
                    Hooks::Disable(g_ExecuteCommandListsHook);
                    g_ExecuteCommandListsHook = {};
                }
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

    void Shutdown()
    {
        ScopedRenderLock lock;
        if (g_ExecuteHookInstalled.exchange(false, std::memory_order_acq_rel))
            Hooks::Disable(g_ExecuteCommandListsHook);
        ResetGraphicsBackendLocked();
    }
}
