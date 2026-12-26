#define AOI_GUI_INCLUDE_INTERNAL
#include "gui_dx12.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>

#include "gui_shaders.h"

#ifndef AOI_PRECOMPILED_SHADERS
#include <d3dcompiler.h>
#pragma comment(lib, "d3dcompiler")
#endif

namespace Aoi::Gui
{
    namespace
    {
        constexpr uint32 kMaxSrvSlots = 256;

        using PFN_D3D12SerializeRootSignature = HRESULT(WINAPI*)(
            const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);

        DXGI_FORMAT ToDxgiFormat(TextureFormat format)
        {
            switch (format)
            {
                case TextureFormat::R8_UNorm:       return DXGI_FORMAT_R8_UNORM;
                case TextureFormat::R8G8B8A8_UNorm: return DXGI_FORMAT_R8G8B8A8_UNORM;
            }
            AOI_ASSERT(0);
            return DXGI_FORMAT_UNKNOWN;
        }

        DXGI_FORMAT ResolveRtvFormat(DXGI_FORMAT format)
        {
            switch (format)
            {
                case DXGI_FORMAT_R8G8B8A8_TYPELESS:     return DXGI_FORMAT_R8G8B8A8_UNORM;
                case DXGI_FORMAT_B8G8R8A8_TYPELESS:     return DXGI_FORMAT_B8G8R8A8_UNORM;
                case DXGI_FORMAT_B8G8R8X8_TYPELESS:     return DXGI_FORMAT_B8G8R8X8_UNORM;
                case DXGI_FORMAT_R10G10B10A2_TYPELESS:  return DXGI_FORMAT_R10G10B10A2_UNORM;
                case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
                case DXGI_FORMAT_UNKNOWN:               return DXGI_FORMAT_R8G8B8A8_UNORM;
                default:                                return format;
            }
        }

        uint32 BytesPerPixel(DXGI_FORMAT format)
        {
            switch (format)
            {
                case DXGI_FORMAT_R8_UNORM:       return 1;
                case DXGI_FORMAT_R8G8B8A8_UNORM: return 4;
                default:                         return 4;
            }
        }

        uint32 AlignUp(uint32 value, uint32 alignment)
        {
            return (value + alignment - 1) & ~(alignment - 1);
        }

        D3D12_HEAP_PROPERTIES MakeHeapProps(D3D12_HEAP_TYPE type)
        {
            D3D12_HEAP_PROPERTIES props{};
            props.Type = type;
            props.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
            props.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
            props.CreationNodeMask = 1;
            props.VisibleNodeMask = 1;
            return props;
        }

        D3D12_RESOURCE_DESC MakeBufferDesc(UINT64 byteSize)
        {
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Alignment = 0;
            desc.Width = byteSize;
            desc.Height = 1;
            desc.DepthOrArraySize = 1;
            desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_UNKNOWN;
            desc.SampleDesc.Count = 1;
            desc.SampleDesc.Quality = 0;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            desc.Flags = D3D12_RESOURCE_FLAG_NONE;
            return desc;
        }

        D3D12_RESOURCE_BARRIER MakeTransitionBarrier(
            ID3D12Resource* resource,
            D3D12_RESOURCE_STATES before,
            D3D12_RESOURCE_STATES after)
        {
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
            barrier.Transition.pResource = resource;
            barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            barrier.Transition.StateBefore = before;
            barrier.Transition.StateAfter = after;
            return barrier;
        }
    }

    struct DirectX12Backend : IBackend
    {
        DirectX12Backend(Context& ctx, ID3D12Device* device, ID3D12CommandQueue* commandQueue, IDXGISwapChain3* swapChain);
        ~DirectX12Backend() override;

        bool        IsValid() const { return m_Valid; }
        void        Render() override;

        Texture2D   CreateTexture(TextureFormat format, const uint8* pixels, uint32 width, uint32 height, uint32 depth = 1) override;
        void        UpdateTextureRegion(Texture2D tex, const RectU& region, const uint8* src, uint32 srcPitch, uint32 arraySlice = 0) override;
        void        DestroyTexture(Texture2D handle) override;

        void        OnBeforeResize();
        void        OnAfterResize();

    private:
        struct FrameContext
        {
            ID3D12CommandAllocator*     CommandAllocator = nullptr;
            ID3D12Resource*             BackBuffer = nullptr;
            D3D12_CPU_DESCRIPTOR_HANDLE RtvHandle{};
            ID3D12Resource*             InstanceBuffer = nullptr;
            uint8*                      InstanceBufferMapped = nullptr;
            size_t                      InstanceBufferCapacity = 0;
            UINT64                      FenceValue = 0;
        };

        struct PendingCopy
        {
            ID3D12Resource* DestResource = nullptr;
            ID3D12Resource* UploadBuffer = nullptr;
            uint32          Slot = 0;
            uint32          DstX = 0;
            uint32          DstY = 0;
            uint32          Width = 0;
            uint32          Height = 0;
            uint32          RowPitch = 0;
            uint32          ArraySlice = 0;
            DXGI_FORMAT     Format = DXGI_FORMAT_UNKNOWN;
        };

        struct DeferredRelease
        {
            ID3D12Resource* Resource = nullptr;
            uint32          SrvSlot = 0;
            UINT64          FenceValue = 0;
        };

        bool        CreateDescriptorHeaps();
        void        WriteNullSrv(uint32 slot);
        bool        CreateRootSignature();
        bool        CreateShaders();
        bool        CreatePipelineState(DXGI_FORMAT rtvFormat);
        bool        CreateBackBuffers();
        void        ReleaseBackBuffers();
        void        WaitForFenceValue(UINT64 fenceValue);
        void        WaitForGpu();
        void        FlushCompletedReleases();
        uint32      AllocateSrvSlot();
        D3D12_CPU_DESCRIPTOR_HANDLE GetSrvCpuHandle(uint32 slot) const;
        D3D12_GPU_DESCRIPTOR_HANDLE GetSrvGpuHandle(uint32 slot) const;
        bool        QueueTextureUpload(ID3D12Resource* destRes, uint32 slot, DXGI_FORMAT format, const RectU& region, const uint8* src, uint32 srcPitch, uint32 arraySlice);
        void        RecordPendingCopies(D3D12_RESOURCE_STATES* outNextStates);
        bool        EnsureInstanceBuffer(FrameContext& frame, size_t requiredItems);

    private:
        Context&                    m_Context;
        ID3D12Device*               m_Device = nullptr;
        ID3D12CommandQueue*         m_CommandQueue = nullptr;
        IDXGISwapChain3*            m_SwapChain = nullptr;

        ID3D12GraphicsCommandList*  m_CommandList = nullptr;
        ID3D12DescriptorHeap*       m_RtvHeap = nullptr;
        ID3D12DescriptorHeap*       m_SrvHeap = nullptr;
        uint32                      m_RtvDescriptorSize = 0;
        uint32                      m_SrvDescriptorSize = 0;

        ID3D12RootSignature*        m_RootSignature = nullptr;
        ID3D12PipelineState*        m_PipelineState = nullptr;
#ifndef AOI_PRECOMPILED_SHADERS
        ID3DBlob*                   m_VsBlob = nullptr;
        ID3DBlob*                   m_PsBlob = nullptr;
#endif
        DXGI_FORMAT                 m_RtvFormat = DXGI_FORMAT_UNKNOWN;

        ID3D12Fence*                m_Fence = nullptr;
        HANDLE                      m_FenceEvent = nullptr;
        UINT64                      m_NextFenceValue = 1;
        UINT64                      m_LastSubmittedFence = 0;

        Vector<FrameContext>        m_Frames;
        Vector<PendingCopy>         m_PendingCopies;
        Vector<DeferredRelease>     m_DeferredReleases;

        bool                        m_SrvSlotUsed[kMaxSrvSlots]{};
        DXGI_FORMAT                 m_SlotFormat[kMaxSrvSlots]{};
        D3D12_RESOURCE_STATES       m_SlotState[kMaxSrvSlots]{};
        bool                        m_BackBuffersReady = false;
        bool                        m_Valid = false;
    };

    static DirectX12Backend* g_Dx12Backend = nullptr;

    DirectX12Backend::DirectX12Backend(Context& ctx, ID3D12Device* device, ID3D12CommandQueue* commandQueue, IDXGISwapChain3* swapChain)
        : m_Context(ctx)
        , m_Frames(ctx.GeneralAlloc)
        , m_PendingCopies(ctx.GeneralAlloc)
        , m_DeferredReleases(ctx.GeneralAlloc)
    {
        if (device == nullptr || commandQueue == nullptr || swapChain == nullptr)
            return;

        // Only store the interfaces once the AddRef below pairs with the destructor's Release.
        m_Device = device;
        m_CommandQueue = commandQueue;
        m_SwapChain = swapChain;

        m_Device->AddRef();
        m_CommandQueue->AddRef();
        m_SwapChain->AddRef();

        HRESULT hr = m_Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_Fence));
        if (FAILED(hr) || m_Fence == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"ID3D12Device::CreateFence failed: %08X", hr);
            return;
        }

        m_FenceEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (m_FenceEvent == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"CreateEventW for DX12 fence failed");
            return;
        }

        if (!CreateDescriptorHeaps())
            return;
        if (!CreateRootSignature())
            return;
        if (!CreateShaders())
            return;
        if (!CreateBackBuffers())
            return;

        m_Valid = true;
    }

    DirectX12Backend::~DirectX12Backend()
    {
        if (g_Dx12Backend == this)
            g_Dx12Backend = nullptr;

        WaitForGpu();

        for (PendingCopy& copy : m_PendingCopies)
        {
            if (copy.UploadBuffer != nullptr)
                copy.UploadBuffer->Release();
        }
        m_PendingCopies.ClearFree();

        for (DeferredRelease& item : m_DeferredReleases)
        {
            if (item.Resource != nullptr)
                item.Resource->Release();
        }
        m_DeferredReleases.ClearFree();

        ReleaseBackBuffers();
        for (FrameContext& frame : m_Frames)
        {
            if (frame.InstanceBuffer != nullptr)
            {
                frame.InstanceBuffer->Unmap(0, nullptr);
                frame.InstanceBuffer->Release();
            }
            if (frame.CommandAllocator != nullptr)
                frame.CommandAllocator->Release();
        }
        m_Frames.ClearFree();

        if (m_CommandList != nullptr) m_CommandList->Release();
        if (m_PipelineState != nullptr) m_PipelineState->Release();
        if (m_RootSignature != nullptr) m_RootSignature->Release();
#ifndef AOI_PRECOMPILED_SHADERS
        if (m_VsBlob != nullptr) m_VsBlob->Release();
        if (m_PsBlob != nullptr) m_PsBlob->Release();
#endif
        if (m_SrvHeap != nullptr) m_SrvHeap->Release();
        if (m_RtvHeap != nullptr) m_RtvHeap->Release();
        if (m_Fence != nullptr) m_Fence->Release();
        if (m_FenceEvent != nullptr) ::CloseHandle(m_FenceEvent);
        if (m_SwapChain != nullptr) m_SwapChain->Release();
        if (m_CommandQueue != nullptr) m_CommandQueue->Release();
        if (m_Device != nullptr) m_Device->Release();
    }

    void DirectX12Backend::WriteNullSrv(uint32 slot)
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC nullSrv{};
        nullSrv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        nullSrv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        nullSrv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        nullSrv.Texture2D.MipLevels = 1;
        m_Device->CreateShaderResourceView(nullptr, &nullSrv, GetSrvCpuHandle(slot));
    }

    bool DirectX12Backend::CreateDescriptorHeaps()
    {
        D3D12_DESCRIPTOR_HEAP_DESC srvDesc{};
        srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        srvDesc.NumDescriptors = kMaxSrvSlots;
        srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

        HRESULT hr = m_Device->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&m_SrvHeap));
        if (FAILED(hr) || m_SrvHeap == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Failed to create DX12 SRV heap: %08X", hr);
            return false;
        }

        m_SrvDescriptorSize = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        m_RtvDescriptorSize = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

        // Reserve slot 0 as a valid null SRV so t0 is always legally bound.
        m_SrvSlotUsed[0] = true;
        WriteNullSrv(0);
        return true;
    }

    bool DirectX12Backend::CreateRootSignature()
    {
        HMODULE d3d12Mod = ::GetModuleHandleW(L"d3d12.dll");
        if (d3d12Mod == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"d3d12.dll is not loaded");
            return false;
        }

        auto serializeFn = reinterpret_cast<PFN_D3D12SerializeRootSignature>(
            ::GetProcAddress(d3d12Mod, "D3D12SerializeRootSignature"));
        if (serializeFn == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"D3D12SerializeRootSignature not found");
            return false;
        }

        D3D12_DESCRIPTOR_RANGE imageRange{};
        imageRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        imageRange.NumDescriptors = 1;
        imageRange.BaseShaderRegister = 0; // t0
        imageRange.RegisterSpace = 0;
        imageRange.OffsetInDescriptorsFromTableStart = 0;

        D3D12_DESCRIPTOR_RANGE atlasRange{};
        atlasRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        atlasRange.NumDescriptors = 1;
        atlasRange.BaseShaderRegister = 2; // t2
        atlasRange.RegisterSpace = 0;
        atlasRange.OffsetInDescriptorsFromTableStart = 0;

        D3D12_ROOT_PARAMETER params[3]{};

        // Param 0: 4x4 projection matrix (b0)
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants.ShaderRegister = 0;
        params[0].Constants.RegisterSpace = 0;
        params[0].Constants.Num32BitValues = 16;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;

        // Param 1: texture0 (t0)
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable.NumDescriptorRanges = 1;
        params[1].DescriptorTable.pDescriptorRanges = &imageRange;
        params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        // Param 2: atlasTexture (t2)
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[2].DescriptorTable.NumDescriptorRanges = 1;
        params[2].DescriptorTable.pDescriptorRanges = &atlasRange;
        params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC samplers[2]{};
        for (uint32 i = 0; i < 2; ++i)
        {
            samplers[i].Filter = (i == 0) ? D3D12_FILTER_MIN_MAG_MIP_POINT : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            samplers[i].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[i].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[i].MipLODBias = 0.0f;
            samplers[i].MaxAnisotropy = 0;
            samplers[i].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            samplers[i].BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
            samplers[i].MinLOD = 0.0f;
            samplers[i].MaxLOD = 0.0f;
            samplers[i].ShaderRegister = i; // s0 = point, s1 = linear
            samplers[i].RegisterSpace = 0;
            samplers[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        }

        D3D12_ROOT_SIGNATURE_DESC rootDesc{};
        rootDesc.NumParameters = (UINT)_countof(params);
        rootDesc.pParameters = params;
        rootDesc.NumStaticSamplers = (UINT)_countof(samplers);
        rootDesc.pStaticSamplers = samplers;
        rootDesc.Flags =
            D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT |
            D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS |
            D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS |
            D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;

        ID3DBlob* sigBlob = nullptr;
        ID3DBlob* errBlob = nullptr;
        HRESULT hr = serializeFn(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sigBlob, &errBlob);
        if (errBlob != nullptr)
            errBlob->Release();
        if (FAILED(hr) || sigBlob == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"D3D12SerializeRootSignature failed: %08X", hr);
            return false;
        }

        hr = m_Device->CreateRootSignature(0, sigBlob->GetBufferPointer(), sigBlob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
        sigBlob->Release();
        if (FAILED(hr) || m_RootSignature == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"ID3D12Device::CreateRootSignature failed: %08X", hr);
            return false;
        }
        return true;
    }

    bool DirectX12Backend::CreateShaders()
    {
#ifdef AOI_PRECOMPILED_SHADERS
        return true;
#else
        HRESULT hr = D3DCompile(
            g_VertexShaderText, strlen(g_VertexShaderText), nullptr, nullptr, nullptr,
            "main", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &m_VsBlob, nullptr);
        if (FAILED(hr) || m_VsBlob == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Unable to compile DX12 vertex shader: %08X", hr);
            return false;
        }

        hr = D3DCompile(
            g_PixelShaderText, strlen(g_PixelShaderText), nullptr, nullptr, nullptr,
            "main", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &m_PsBlob, nullptr);
        if (FAILED(hr) || m_PsBlob == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Unable to compile DX12 pixel shader: %08X", hr);
            return false;
        }
        return true;
#endif
    }

    bool DirectX12Backend::CreatePipelineState(DXGI_FORMAT rtvFormat)
    {
        rtvFormat = ResolveRtvFormat(rtvFormat);
        if (m_PipelineState != nullptr && m_RtvFormat == rtvFormat)
            return true;

        if (m_PipelineState != nullptr)
        {
            m_PipelineState->Release();
            m_PipelineState = nullptr;
        }

        D3D12_INPUT_ELEMENT_DESC layout[] =
        {
            { "PARAMS", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(RenderItem, Params14),  D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "PARAMS", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (UINT)offsetof(RenderItem, Params58),  D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "PARAM",  0, DXGI_FORMAT_R32_FLOAT,          0, (UINT)offsetof(RenderItem, Param9),    D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "TYPE",   0, DXGI_FORMAT_R32_UINT,           0, (UINT)offsetof(RenderItem, Type),      D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "COLOR",  0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, (UINT)offsetof(RenderItem, Color1),    D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "COLOR",  1, DXGI_FORMAT_R8G8B8A8_UNORM,     0, (UINT)offsetof(RenderItem, Color2),    D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
            { "SINCOS", 0, DXGI_FORMAT_R32G32_FLOAT,       0, (UINT)offsetof(RenderItem, Sin),       D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1 },
        };

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc{};
        psoDesc.pRootSignature = m_RootSignature;
#ifdef AOI_PRECOMPILED_SHADERS
        psoDesc.VS = { g_GuiVsBytecodeDx12, sizeof(g_GuiVsBytecodeDx12) };
        psoDesc.PS = { g_GuiPsBytecodeDx12, sizeof(g_GuiPsBytecodeDx12) };
#else
        psoDesc.VS = { m_VsBlob->GetBufferPointer(), m_VsBlob->GetBufferSize() };
        psoDesc.PS = { m_PsBlob->GetBufferPointer(), m_PsBlob->GetBufferSize() };
#endif
        psoDesc.InputLayout = { layout, (UINT)_countof(layout) };

        psoDesc.BlendState.AlphaToCoverageEnable = FALSE;
        psoDesc.BlendState.IndependentBlendEnable = FALSE;
        auto& rtBlend = psoDesc.BlendState.RenderTarget[0];
        rtBlend.BlendEnable = TRUE;
        rtBlend.SrcBlend = D3D12_BLEND_ONE;
        rtBlend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        rtBlend.BlendOp = D3D12_BLEND_OP_ADD;
        rtBlend.SrcBlendAlpha = D3D12_BLEND_ONE;
        rtBlend.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        rtBlend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        rtBlend.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

        psoDesc.SampleMask = UINT_MAX;
        psoDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        psoDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        psoDesc.RasterizerState.DepthClipEnable = TRUE;

        psoDesc.DepthStencilState.DepthEnable = FALSE;
        psoDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        psoDesc.DepthStencilState.StencilEnable = FALSE;

        psoDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        psoDesc.NumRenderTargets = 1;
        psoDesc.RTVFormats[0] = rtvFormat;
        psoDesc.SampleDesc.Count = 1;

        HRESULT hr = m_Device->CreateGraphicsPipelineState(&psoDesc, IID_PPV_ARGS(&m_PipelineState));
        if (FAILED(hr) || m_PipelineState == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"ID3D12Device::CreateGraphicsPipelineState failed (fmt=%u): %08X", (unsigned)rtvFormat, hr);
            return false;
        }

        m_RtvFormat = rtvFormat;
        return true;
    }

    bool DirectX12Backend::CreateBackBuffers()
    {
        ReleaseBackBuffers();

        DXGI_SWAP_CHAIN_DESC sd{};
        HRESULT hr = m_SwapChain->GetDesc(&sd);
        if (FAILED(hr) || sd.BufferCount == 0)
            return false;

        const uint32 bufferCount = sd.BufferCount;

        if (m_RtvHeap != nullptr)
        {
            m_RtvHeap->Release();
            m_RtvHeap = nullptr;
        }

        D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{};
        rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvDesc.NumDescriptors = bufferCount;
        rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        hr = m_Device->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&m_RtvHeap));
        if (FAILED(hr) || m_RtvHeap == nullptr)
            return false;

        if (m_Frames.Size() > bufferCount)
        {
            for (size_t i = bufferCount; i < m_Frames.Size(); ++i)
            {
                if (m_Frames[i].InstanceBuffer != nullptr)
                {
                    m_Frames[i].InstanceBuffer->Unmap(0, nullptr);
                    m_Frames[i].InstanceBuffer->Release();
                }
                if (m_Frames[i].CommandAllocator != nullptr)
                    m_Frames[i].CommandAllocator->Release();
            }
            m_Frames.Resize(bufferCount);
        }
        else if (m_Frames.Size() < bufferCount)
        {
            const size_t oldCount = m_Frames.Size();
            m_Frames.Resize(bufferCount);
            for (size_t i = oldCount; i < bufferCount; ++i)
            {
                m_Frames[i] = FrameContext{};
                hr = m_Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_Frames[i].CommandAllocator));
                if (FAILED(hr) || m_Frames[i].CommandAllocator == nullptr)
                {
                    if (m_Context.Logger != nullptr)
                        LogError(*m_Context.Logger, L"CreateCommandAllocator failed: %08X", hr);
                    m_Frames.Resize(i);
                    return false;
                }
            }
        }

        DXGI_FORMAT backBufferFormat = ResolveRtvFormat(sd.BufferDesc.Format);
        D3D12_CPU_DESCRIPTOR_HANDLE rtvStart = m_RtvHeap->GetCPUDescriptorHandleForHeapStart();

        uint32 bbWidth = 0;
        uint32 bbHeight = 0;

        for (uint32 i = 0; i < bufferCount; ++i)
        {
            ID3D12Resource* backBuffer = nullptr;
            hr = m_SwapChain->GetBuffer(i, IID_PPV_ARGS(&backBuffer));
            if (FAILED(hr) || backBuffer == nullptr)
            {
                ReleaseBackBuffers();
                return false;
            }

            const D3D12_RESOURCE_DESC bbDesc = backBuffer->GetDesc();
            if (i == 0)
            {
                backBufferFormat = ResolveRtvFormat(bbDesc.Format);
                bbWidth = static_cast<uint32>(bbDesc.Width);
                bbHeight = bbDesc.Height;
            }

            D3D12_RENDER_TARGET_VIEW_DESC rtvViewDesc{};
            rtvViewDesc.Format = ResolveRtvFormat(bbDesc.Format);
            rtvViewDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;

            D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvStart;
            handle.ptr += static_cast<SIZE_T>(i) * m_RtvDescriptorSize;

            m_Device->CreateRenderTargetView(backBuffer, &rtvViewDesc, handle);
            m_Frames[i].BackBuffer = backBuffer;
            m_Frames[i].RtvHandle = handle;
        }

        if (bbWidth > 0 && bbHeight > 0)
        {
            const uint64 packed = static_cast<uint64>(bbWidth) | (static_cast<uint64>(bbHeight) << 32);
            m_Context.BackBufferSizePacked.store(packed, std::memory_order_release);
        }

        if (!CreatePipelineState(backBufferFormat))
        {
            ReleaseBackBuffers();
            return false;
        }

        if (m_CommandList == nullptr && !m_Frames.Empty())
        {
            hr = m_Device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_Frames[0].CommandAllocator, nullptr, IID_PPV_ARGS(&m_CommandList));
            if (FAILED(hr) || m_CommandList == nullptr)
            {
                if (m_Context.Logger != nullptr)
                    LogError(*m_Context.Logger, L"ID3D12Device::CreateCommandList failed: %08X", hr);
                ReleaseBackBuffers();
                return false;
            }
            m_CommandList->Close();
        }

        m_BackBuffersReady = true;
        return true;
    }

    void DirectX12Backend::ReleaseBackBuffers()
    {
        m_BackBuffersReady = false;
        for (FrameContext& frame : m_Frames)
        {
            if (frame.BackBuffer != nullptr)
            {
                frame.BackBuffer->Release();
                frame.BackBuffer = nullptr;
            }
        }
    }

    void DirectX12Backend::OnBeforeResize()
    {
        WaitForGpu();
        ReleaseBackBuffers();
    }

    void DirectX12Backend::OnAfterResize()
    {
        (void)CreateBackBuffers();
    }

    void DirectX12Backend::WaitForFenceValue(UINT64 fenceValue)
    {
        if (fenceValue == 0 || m_Fence == nullptr)
            return;

        if (m_Fence->GetCompletedValue() < fenceValue)
        {
            if (SUCCEEDED(m_Fence->SetEventOnCompletion(fenceValue, m_FenceEvent)))
                ::WaitForSingleObject(m_FenceEvent, INFINITE);
        }
    }

    void DirectX12Backend::WaitForGpu()
    {
        if (m_CommandQueue == nullptr || m_Fence == nullptr)
            return;

        const UINT64 fenceValue = m_NextFenceValue++;
        if (SUCCEEDED(m_CommandQueue->Signal(m_Fence, fenceValue)))
        {
            m_LastSubmittedFence = fenceValue;
            WaitForFenceValue(fenceValue);
        }

        FlushCompletedReleases();
    }

    void DirectX12Backend::FlushCompletedReleases()
    {
        if (m_Fence == nullptr || m_DeferredReleases.Empty())
            return;

        const UINT64 completed = m_Fence->GetCompletedValue();
        size_t writeIdx = 0;
        for (size_t i = 0; i < m_DeferredReleases.Size(); ++i)
        {
            DeferredRelease& item = m_DeferredReleases[i];
            if (item.FenceValue <= completed)
            {
                if (item.SrvSlot > 0 && item.SrvSlot < kMaxSrvSlots)
                {
                    WriteNullSrv(item.SrvSlot);
                    m_SrvSlotUsed[item.SrvSlot] = false;
                    m_SlotFormat[item.SrvSlot] = DXGI_FORMAT_UNKNOWN;
                    m_SlotState[item.SrvSlot] = D3D12_RESOURCE_STATE_COMMON;
                }
                if (item.Resource != nullptr)
                    item.Resource->Release();
            }
            else
            {
                if (writeIdx != i)
                    m_DeferredReleases[writeIdx] = item;
                ++writeIdx;
            }
        }
        m_DeferredReleases.Resize(writeIdx);
    }

    uint32 DirectX12Backend::AllocateSrvSlot()
    {
        for (uint32 i = 1; i < kMaxSrvSlots; ++i)
        {
            if (!m_SrvSlotUsed[i])
            {
                m_SrvSlotUsed[i] = true;
                return i;
            }
        }
        return 0;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE DirectX12Backend::GetSrvCpuHandle(uint32 slot) const
    {
        D3D12_CPU_DESCRIPTOR_HANDLE handle = m_SrvHeap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<SIZE_T>(slot) * m_SrvDescriptorSize;
        return handle;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE DirectX12Backend::GetSrvGpuHandle(uint32 slot) const
    {
        D3D12_GPU_DESCRIPTOR_HANDLE handle = m_SrvHeap->GetGPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<UINT64>(slot) * m_SrvDescriptorSize;
        return handle;
    }

    bool DirectX12Backend::QueueTextureUpload(
        ID3D12Resource* destRes,
        uint32 slot,
        DXGI_FORMAT format,
        const RectU& region,
        const uint8* src,
        uint32 srcPitch,
        uint32 arraySlice)
    {
        if (destRes == nullptr || src == nullptr || region.IsInverted())
            return false;

        const uint32 copyW = region.MaxX - region.MinX;
        const uint32 copyH = region.MaxY - region.MinY;
        if (copyW == 0 || copyH == 0)
            return false;

        const uint32 bpp = BytesPerPixel(format);
        const uint32 rowBytes = copyW * bpp;
        const uint32 uploadPitch = AlignUp(rowBytes, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT);
        const UINT64 uploadSize = static_cast<UINT64>(uploadPitch) * copyH;

        FlushCompletedReleases();

        D3D12_HEAP_PROPERTIES uploadHeap = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
        D3D12_RESOURCE_DESC uploadDesc = MakeBufferDesc(uploadSize);

        ID3D12Resource* uploadBuf = nullptr;
        HRESULT hr = m_Device->CreateCommittedResource(
            &uploadHeap,
            D3D12_HEAP_FLAG_NONE,
            &uploadDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,
            IID_PPV_ARGS(&uploadBuf));
        if (FAILED(hr) || uploadBuf == nullptr)
            return false;

        uint8* mapped = nullptr;
        D3D12_RANGE readRange{ 0, 0 };
        if (SUCCEEDED(uploadBuf->Map(0, &readRange, reinterpret_cast<void**>(&mapped))) && mapped != nullptr)
        {
            for (uint32 y = 0; y < copyH; ++y)
                memcpy(mapped + static_cast<size_t>(y) * uploadPitch, src + static_cast<size_t>(y) * srcPitch, rowBytes);
            uploadBuf->Unmap(0, nullptr);
        }
        else
        {
            uploadBuf->Release();
            return false;
        }

        m_PendingCopies.PushBack(PendingCopy
        {
            .DestResource = destRes,
            .UploadBuffer = uploadBuf,
            .Slot = slot,
            .DstX = region.MinX,
            .DstY = region.MinY,
            .Width = copyW,
            .Height = copyH,
            .RowPitch = uploadPitch,
            .ArraySlice = arraySlice,
            .Format = format
        });
        return true;
    }

    Texture2D DirectX12Backend::CreateTexture(TextureFormat format, const uint8* pixels, uint32 width, uint32 height, uint32 depth)
    {
        if (!m_Valid || m_Device == nullptr || width == 0 || height == 0 || depth == 0)
            return Texture2D{};

        FlushCompletedReleases();

        const uint32 slot = AllocateSrvSlot();
        if (slot == 0)
            return Texture2D{};

        const DXGI_FORMAT dxgiFormat = ToDxgiFormat(format);
        const D3D12_RESOURCE_STATES initialState =
            (pixels != nullptr) ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;

        D3D12_HEAP_PROPERTIES defaultHeap = MakeHeapProps(D3D12_HEAP_TYPE_DEFAULT);
        D3D12_RESOURCE_DESC texDesc{};
        texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        texDesc.Width = width;
        texDesc.Height = height;
        texDesc.DepthOrArraySize = static_cast<UINT16>(depth);
        texDesc.MipLevels = 1;
        texDesc.Format = dxgiFormat;
        texDesc.SampleDesc.Count = 1;
        texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

        ID3D12Resource* texture = nullptr;
        HRESULT hr = m_Device->CreateCommittedResource(
            &defaultHeap,
            D3D12_HEAP_FLAG_NONE,
            &texDesc,
            initialState,
            nullptr,
            IID_PPV_ARGS(&texture));
        if (FAILED(hr) || texture == nullptr)
        {
            m_SrvSlotUsed[slot] = false;
            return Texture2D{};
        }

        if (pixels != nullptr)
        {
            const uint32 srcPitch = GetBytesPerChannel(format) * GetChannelCount(format) * width;
            const size_t sliceSize = static_cast<size_t>(srcPitch) * height;
            bool uploadOk = true;
            for (uint32 slice = 0; slice < depth; ++slice)
            {
                if (!QueueTextureUpload(texture, slot, dxgiFormat, RectU{ 0, 0, width, height }, pixels + static_cast<size_t>(slice) * sliceSize, srcPitch, slice))
                {
                    uploadOk = false;
                    break;
                }
            }

            if (!uploadOk)
            {
                size_t writeIdx = 0;
                for (size_t i = 0; i < m_PendingCopies.Size(); ++i)
                {
                    if (m_PendingCopies[i].DestResource == texture)
                    {
                        if (m_PendingCopies[i].UploadBuffer != nullptr)
                            m_PendingCopies[i].UploadBuffer->Release();
                    }
                    else
                    {
                        if (writeIdx != i)
                            m_PendingCopies[writeIdx] = m_PendingCopies[i];
                        ++writeIdx;
                    }
                }
                m_PendingCopies.Resize(writeIdx);
                texture->Release();
                m_SrvSlotUsed[slot] = false;
                return Texture2D{};
            }
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = dxgiFormat;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if (depth > 1)
        {
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            srvDesc.Texture2DArray.MipLevels = 1;
            srvDesc.Texture2DArray.ArraySize = depth;
        }
        else
        {
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MipLevels = 1;
        }
        m_Device->CreateShaderResourceView(texture, &srvDesc, GetSrvCpuHandle(slot));

        m_SlotFormat[slot] = dxgiFormat;
        m_SlotState[slot] = initialState;

        return Texture2D
        {
            .Tex = texture,
            .View = reinterpret_cast<void*>(static_cast<uintptr_t>(slot)),
            .Width = width,
            .Height = height,
            .Depth = depth
        };
    }

    void DirectX12Backend::UpdateTextureRegion(Texture2D tex, const RectU& region, const uint8* src, uint32 srcPitch, uint32 arraySlice)
    {
        if (!m_Valid || tex.Tex == nullptr || tex.View == nullptr || src == nullptr)
            return;

        const uint32 slot = static_cast<uint32>(reinterpret_cast<uintptr_t>(tex.View));
        if (slot == 0 || slot >= kMaxSrvSlots || !m_SrvSlotUsed[slot])
            return;

        (void)QueueTextureUpload(
            static_cast<ID3D12Resource*>(tex.Tex),
            slot,
            m_SlotFormat[slot],
            region,
            src,
            srcPitch,
            arraySlice);
    }

    void DirectX12Backend::DestroyTexture(Texture2D texture2D)
    {
        if (texture2D.Tex == nullptr)
            return;

        // Purge any queued copies targeting this resource to prevent UAF on next Render().
        size_t writeIdx = 0;
        for (size_t i = 0; i < m_PendingCopies.Size(); ++i)
        {
            if (m_PendingCopies[i].DestResource == texture2D.Tex)
            {
                if (m_PendingCopies[i].UploadBuffer != nullptr)
                    m_PendingCopies[i].UploadBuffer->Release();
            }
            else
            {
                if (writeIdx != i)
                    m_PendingCopies[writeIdx] = m_PendingCopies[i];
                ++writeIdx;
            }
        }
        m_PendingCopies.Resize(writeIdx);

        const uint32 slot = static_cast<uint32>(reinterpret_cast<uintptr_t>(texture2D.View));
        auto* resource = static_cast<ID3D12Resource*>(texture2D.Tex);

        if (m_LastSubmittedFence == 0 || (m_Fence != nullptr && m_Fence->GetCompletedValue() >= m_LastSubmittedFence))
        {
            if (slot > 0 && slot < kMaxSrvSlots)
            {
                WriteNullSrv(slot);
                m_SrvSlotUsed[slot] = false;
                m_SlotFormat[slot] = DXGI_FORMAT_UNKNOWN;
                m_SlotState[slot] = D3D12_RESOURCE_STATE_COMMON;
            }
            resource->Release();
            return;
        }

        // Defer release & SRV slot reuse until the last submitted GPU work completes (no pipeline stall).
        m_DeferredReleases.PushBack(DeferredRelease
        {
            .Resource = resource,
            .SrvSlot = (slot > 0 && slot < kMaxSrvSlots) ? slot : 0,
            .FenceValue = m_LastSubmittedFence
        });
    }

    bool DirectX12Backend::EnsureInstanceBuffer(FrameContext& frame, size_t requiredItems)
    {
        if (frame.InstanceBuffer != nullptr && frame.InstanceBufferCapacity >= requiredItems)
            return true;

        if (frame.InstanceBuffer != nullptr)
        {
            frame.InstanceBuffer->Unmap(0, nullptr);
            frame.InstanceBuffer->Release();
            frame.InstanceBuffer = nullptr;
            frame.InstanceBufferMapped = nullptr;
            frame.InstanceBufferCapacity = 0;
        }

        const size_t newCap = requiredItems + 100;
        const UINT64 byteSize = static_cast<UINT64>(newCap) * sizeof(RenderItem);

        D3D12_HEAP_PROPERTIES uploadHeap = MakeHeapProps(D3D12_HEAP_TYPE_UPLOAD);
        D3D12_RESOURCE_DESC bufDesc = MakeBufferDesc(byteSize);

        HRESULT hr = m_Device->CreateCommittedResource(
            &uploadHeap,
            D3D12_HEAP_FLAG_NONE,
            &bufDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr,
            IID_PPV_ARGS(&frame.InstanceBuffer));
        if (FAILED(hr) || frame.InstanceBuffer == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Failed to create DX12 instance buffer: %08X", hr);
            return false;
        }

        D3D12_RANGE readRange{ 0, 0 };
        hr = frame.InstanceBuffer->Map(0, &readRange, reinterpret_cast<void**>(&frame.InstanceBufferMapped));
        if (FAILED(hr) || frame.InstanceBufferMapped == nullptr)
        {
            frame.InstanceBuffer->Release();
            frame.InstanceBuffer = nullptr;
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Failed to map DX12 instance buffer: %08X", hr);
            return false;
        }

        frame.InstanceBufferCapacity = newCap;
        return true;
    }

    void DirectX12Backend::RecordPendingCopies(D3D12_RESOURCE_STATES* nextStates)
    {
        if (m_PendingCopies.Empty())
            return;

        for (const PendingCopy& copy : m_PendingCopies)
        {
            if (nextStates[copy.Slot] != D3D12_RESOURCE_STATE_COPY_DEST)
            {
                D3D12_RESOURCE_BARRIER toCopy = MakeTransitionBarrier(
                    copy.DestResource, nextStates[copy.Slot], D3D12_RESOURCE_STATE_COPY_DEST);
                m_CommandList->ResourceBarrier(1, &toCopy);
                nextStates[copy.Slot] = D3D12_RESOURCE_STATE_COPY_DEST;
            }

            D3D12_TEXTURE_COPY_LOCATION dstLoc{};
            dstLoc.pResource = copy.DestResource;
            dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dstLoc.SubresourceIndex = copy.ArraySlice;

            D3D12_TEXTURE_COPY_LOCATION srcLoc{};
            srcLoc.pResource = copy.UploadBuffer;
            srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            srcLoc.PlacedFootprint.Offset = 0;
            srcLoc.PlacedFootprint.Footprint.Format = copy.Format;
            srcLoc.PlacedFootprint.Footprint.Width = copy.Width;
            srcLoc.PlacedFootprint.Footprint.Height = copy.Height;
            srcLoc.PlacedFootprint.Footprint.Depth = 1;
            srcLoc.PlacedFootprint.Footprint.RowPitch = copy.RowPitch;

            m_CommandList->CopyTextureRegion(&dstLoc, copy.DstX, copy.DstY, 0, &srcLoc, nullptr);
        }

        // Transition all copied textures back to PIXEL_SHADER_RESOURCE.
        for (const PendingCopy& copy : m_PendingCopies)
        {
            if (nextStates[copy.Slot] == D3D12_RESOURCE_STATE_COPY_DEST)
            {
                D3D12_RESOURCE_BARRIER toSrv = MakeTransitionBarrier(
                    copy.DestResource, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                m_CommandList->ResourceBarrier(1, &toSrv);
                nextStates[copy.Slot] = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            }
        }
    }

    void DirectX12Backend::Render()
    {
        if (!m_Valid || m_Device == nullptr || m_Device->GetDeviceRemovedReason() != S_OK)
            return;

        if (!m_BackBuffersReady)
            (void)CreateBackBuffers();

        if (!m_BackBuffersReady || m_Frames.Empty() || m_CommandList == nullptr || m_PipelineState == nullptr)
            return;

        size_t totalItems = 0;
        for (Layer* layer : m_Context.Layers)
            totalItems += layer->RenderItems.Size();

        if (m_Context.Viewport.Size.X <= 0.f || m_Context.Viewport.Size.Y <= 0.f)
            totalItems = 0;

        if (totalItems == 0 && m_PendingCopies.Empty())
        {
            FlushCompletedReleases();
            return;
        }

        const uint32 frameIdx = m_SwapChain->GetCurrentBackBufferIndex();
        if (frameIdx >= m_Frames.Size())
            return;

        FrameContext& frame = m_Frames[frameIdx];
        WaitForFenceValue(frame.FenceValue);
        FlushCompletedReleases();

        if (totalItems > 0 && frame.BackBuffer != nullptr && !EnsureInstanceBuffer(frame, totalItems))
            totalItems = 0;

        if (totalItems == 0 && m_PendingCopies.Empty())
            return;

        if (FAILED(frame.CommandAllocator->Reset()))
            return;

        if (FAILED(m_CommandList->Reset(frame.CommandAllocator, m_PipelineState)))
            return;

        D3D12_RESOURCE_STATES nextStates[kMaxSrvSlots];
        memcpy(nextStates, m_SlotState, sizeof(nextStates));
        RecordPendingCopies(nextStates);

        if (totalItems > 0 && frame.BackBuffer != nullptr)
        {
            const D3D12_RESOURCE_DESC bbDesc = frame.BackBuffer->GetDesc();
            const Vector2 vpSize(static_cast<float>(bbDesc.Width), static_cast<float>(bbDesc.Height));

            size_t byteOffset = 0;
            for (Layer* layer : m_Context.Layers)
            {
                const size_t bytes = layer->RenderItems.Size() * sizeof(RenderItem);
                if (bytes > 0)
                {
                    memcpy(frame.InstanceBufferMapped + byteOffset, layer->RenderItems.Data(), bytes);
                    byteOffset += bytes;
                }
            }

            D3D12_RESOURCE_BARRIER toRt = MakeTransitionBarrier(
                frame.BackBuffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
            m_CommandList->ResourceBarrier(1, &toRt);

            m_CommandList->OMSetRenderTargets(1, &frame.RtvHandle, FALSE, nullptr);

            D3D12_VIEWPORT vp{};
            vp.TopLeftX = 0.0f;
            vp.TopLeftY = 0.0f;
            vp.Width = vpSize.X;
            vp.Height = vpSize.Y;
            vp.MinDepth = 0.0f;
            vp.MaxDepth = 1.0f;
            m_CommandList->RSSetViewports(1, &vp);

            const float L = 0.0f;
            const float R = vpSize.X > 0.0f ? vpSize.X : 1.0f;
            const float T = 0.0f;
            const float B = vpSize.Y > 0.0f ? vpSize.Y : 1.0f;
            const float mvp[4][4] =
            {
                { 2.0f / (R - L),    0.0f,               0.0f,   0.0f },
                { 0.0f,              2.0f / (T - B),     0.0f,   0.0f },
                { 0.0f,              0.0f,               0.5f,   0.0f },
                { (R + L) / (L - R), (T + B) / (B - T),  0.5f,   1.0f },
            };

            ID3D12DescriptorHeap* heaps[] = { m_SrvHeap };
            m_CommandList->SetDescriptorHeaps(1, heaps);
            m_CommandList->SetGraphicsRootSignature(m_RootSignature);
            m_CommandList->SetGraphicsRoot32BitConstants(0, 16, mvp, 0);

            // Default t0 to null SRV and bind t2 to font atlas SRV.
            m_CommandList->SetGraphicsRootDescriptorTable(1, GetSrvGpuHandle(0));
            const uint32 atlasSlot = static_cast<uint32>(reinterpret_cast<uintptr_t>(m_Context.Bitmap.Texture.View));
            m_CommandList->SetGraphicsRootDescriptorTable(2, GetSrvGpuHandle(atlasSlot < kMaxSrvSlots ? atlasSlot : 0));

            D3D12_VERTEX_BUFFER_VIEW vbView{};
            vbView.BufferLocation = frame.InstanceBuffer->GetGPUVirtualAddress();
            vbView.StrideInBytes = sizeof(RenderItem);
            vbView.SizeInBytes = static_cast<UINT>(totalItems * sizeof(RenderItem));
            m_CommandList->IASetVertexBuffers(0, 1, &vbView);
            m_CommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

            const LONG maxW = static_cast<LONG>(vpSize.X);
            const LONG maxH = static_cast<LONG>(vpSize.Y);
            D3D12_RECT defaultScissor{ 0, 0, Max(1L, maxW), Max(1L, maxH) };
            m_CommandList->RSSetScissorRects(1, &defaultScissor);

            size_t instanceOffset = 0;
            for (Layer* layer : m_Context.Layers)
            {
                for (RenderBatch& batch : layer->RenderBatches)
                {
                    if (batch.ActionMask & RenderBatchAction_SetClipRect)
                    {
                        Rect clipRect = batch.ClipRect.Value();
                        const float maxWf = Max(0.f, vpSize.X);
                        const float maxHf = Max(0.f, vpSize.Y);
                        LONG left   = static_cast<LONG>(Clamp(clipRect.Min.X, 0.f, maxWf));
                        LONG top    = static_cast<LONG>(Clamp(clipRect.Min.Y, 0.f, maxHf));
                        LONG right  = static_cast<LONG>(Clamp(clipRect.Max.X, (float)left, maxWf));
                        LONG bottom = static_cast<LONG>(Clamp(clipRect.Max.Y, (float)top, maxHf));
                        D3D12_RECT rect{ left, top, right, bottom };
                        m_CommandList->RSSetScissorRects(1, &rect);
                    }

                    if (batch.ActionMask & RenderBatchAction_SetTexture)
                    {
                        const uint32 texSlot = static_cast<uint32>(reinterpret_cast<uintptr_t>(batch.Texture));
                        const uint32 boundSlot = (texSlot < kMaxSrvSlots && m_SrvSlotUsed[texSlot]) ? texSlot : 0;
                        m_CommandList->SetGraphicsRootDescriptorTable(1, GetSrvGpuHandle(boundSlot));
                    }

                    m_CommandList->DrawInstanced(6, static_cast<UINT>(batch.InstancesNum), 0, static_cast<UINT>(instanceOffset));
                    instanceOffset += batch.InstancesNum;
                }
            }

            D3D12_RESOURCE_BARRIER toPresent = MakeTransitionBarrier(
                frame.BackBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
            m_CommandList->ResourceBarrier(1, &toPresent);
        }

        if (FAILED(m_CommandList->Close()))
            return;

        ID3D12CommandList* cmdLists[] = { m_CommandList };
        m_CommandQueue->ExecuteCommandLists(1, cmdLists);
        memcpy(m_SlotState, nextStates, sizeof(m_SlotState));

        const UINT64 fenceValue = m_NextFenceValue++;
        if (SUCCEEDED(m_CommandQueue->Signal(m_Fence, fenceValue)))
        {
            frame.FenceValue = fenceValue;
            m_LastSubmittedFence = fenceValue;
            for (PendingCopy& copy : m_PendingCopies)
            {
                if (copy.UploadBuffer != nullptr)
                    m_DeferredReleases.PushBack(DeferredRelease{ copy.UploadBuffer, 0, fenceValue });
            }
        }
        else
        {
            for (PendingCopy& copy : m_PendingCopies)
            {
                if (copy.UploadBuffer != nullptr)
                    copy.UploadBuffer->Release();
            }
            m_BackBuffersReady = false;
        }
        m_PendingCopies.Clear();
    }

    extern bool Initialize(Handle hwnd);
    extern void DestroyContextLocked();

    bool Initialize(Handle hwnd, ID3D12Device* device, ID3D12CommandQueue* commandQueue, IDXGISwapChain3* swapChain, LogFile* logger)
    {
        ScopedContextExclusiveLock lock;
        if (g_Context != nullptr)
            DestroyContextLocked();

        g_Context = New<Context>();
        if (g_Context == nullptr)
            return false;
        g_Context->Logger = logger;
        if (!Initialize(hwnd))
        {
            DestroyContextLocked();
            return false;
        }

        DirectX12Backend* graphicsApi = New<DirectX12Backend>(g_Context->GeneralAlloc, *g_Context, device, commandQueue, swapChain);
        g_Context->Backend = graphicsApi;
        if (graphicsApi == nullptr || !graphicsApi->IsValid())
        {
            DestroyContextLocked();
            return false;
        }

        g_Dx12Backend = graphicsApi;
        // Upload the zeroed CPU atlas so stray samples outside glyph boxes never read stale VRAM.
        g_Context->Bitmap.Texture = g_Context->Backend->CreateTexture(TextureFormat::R8_UNorm, g_Context->Bitmap.Pixels, kBitmapSize, kBitmapSize, 1);
        if (g_Context->Bitmap.Texture.View == nullptr)
        {
            DestroyContextLocked();
            return false;
        }

        g_Initialized.store(true, std::memory_order_release);
        return true;
    }

    void OnBeforeResizeDX12()
    {
        if (g_Dx12Backend != nullptr)
            g_Dx12Backend->OnBeforeResize();
    }

    void OnAfterResizeDX12()
    {
        if (g_Dx12Backend != nullptr)
            g_Dx12Backend->OnAfterResize();
    }
}
