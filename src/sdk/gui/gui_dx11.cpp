#define AOI_GUI_INCLUDE_INTERNAL
#include "gui_dx11.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d11.h>

#include "gui_shaders.h"

#ifndef AOI_PRECOMPILED_SHADERS
#include <d3dcompiler.h>
#pragma comment(lib, "d3dcompiler")
#endif

namespace Aoi::Gui
{
    struct DirectX11Backend : IBackend
    {
                                DirectX11Backend(Context& ctx, ID3D11Device* device);
                                ~DirectX11Backend() override;

        bool                    IsValid() const { return m_Valid; }
        void                    Render() override;

        Texture2D               CreateTexture(TextureFormat format, const uint8* pixels, uint32 width, uint32 height, uint32 depth = 1) override;
        void                    UpdateTextureRegion(Texture2D tex, const RectU& region, const uint8* src, uint32 srcPitch, uint32 arraySlice = 0) override;
        void                    DestroyTexture(Texture2D handle) override;

    private:
        struct BackupState
        {
            UINT                        ScissorRectsCount = 0;
            UINT                        ViewportsCount = 0;
            D3D11_RECT                  ScissorRects[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
            D3D11_VIEWPORT              Viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
            ID3D11RasterizerState*      RS = nullptr;
            ID3D11BlendState*           BlendState = nullptr;
            FLOAT                       BlendFactor[4]{};
            UINT                        SampleMask = 0;
            UINT                        StencilRef = 0;
            ID3D11DepthStencilState*    DepthStencilState = nullptr;
            ID3D11ShaderResourceView*   PSShaderResources[3]{};
            ID3D11SamplerState*         PSSamplers[2]{};
            ID3D11PixelShader*          PS = nullptr;
            ID3D11VertexShader*         VS = nullptr;
            ID3D11GeometryShader*       GS = nullptr;
            ID3D11HullShader*           HS = nullptr;
            ID3D11DomainShader*         DS = nullptr;
            UINT                        PSInstancesCount = 0, VSInstancesCount = 0, GSInstancesCount = 0;
            UINT                        HSInstancesCount = 0, DSInstancesCount = 0;
            ID3D11ClassInstance*        PSInstances[256]{};
            ID3D11ClassInstance*        VSInstances[256]{};
            ID3D11ClassInstance*        GSInstances[256]{};
            ID3D11ClassInstance*        HSInstances[256]{};
            ID3D11ClassInstance*        DSInstances[256]{};
            D3D11_PRIMITIVE_TOPOLOGY    PrimitiveTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
            ID3D11Buffer*               VertexBuffer = nullptr;
            ID3D11Buffer*               VSConstantBuffer = nullptr;
            UINT                        VertexBufferStride = 0;
            UINT                        VertexBufferOffset = 0;
            ID3D11InputLayout*          InputLayout = nullptr;
        };

        bool                    CreateVertexShaderAndLayout();
        bool                    CreatePixelShader();
        bool                    CreateConstantBuffers();
        bool                    CreateRenderStates();
        bool                    UpdateProjectionBuffer(const Vector2& viewportSize);
        bool                    SetupRenderState(const Vector2& viewportSize);
        bool                    CopyRenderItems(Vector<Layer*>& layers, size_t totalItems);
        void                    RenderLayers(Vector<Layer*>& layers);

    private:
        Context&                m_Context;
        ID3D11Device*           m_Device                = nullptr;
        ID3D11DeviceContext*    m_DeviceContext         = nullptr;
        ID3D11VertexShader*     m_VertexShader          = nullptr;
        ID3D11InputLayout*      m_InputLayout           = nullptr;
        ID3D11Buffer*           m_MatrixConstantBuffer  = nullptr;
        ID3D11PixelShader*      m_PixelShader           = nullptr;
        ID3D11BlendState*       m_BlendState            = nullptr;
        ID3D11RasterizerState*  m_RasterizerState       = nullptr;
        ID3D11DepthStencilState* m_DepthStencilState    = nullptr;
        ID3D11SamplerState*     m_PointSampler          = nullptr;
        ID3D11SamplerState*     m_LinearSampler         = nullptr;
        ID3D11Buffer*           m_InstanceBuffer        = nullptr;
        size_t                  m_InstanceBufferSize    = 0;
        Vector2                 m_LastViewportSize{};
        bool                    m_MatrixDirty           = true;
        bool                    m_Valid                 = false;
        BackupState             m_BackupState{};
    };

    DirectX11Backend::DirectX11Backend(Context& ctx, ID3D11Device* device) : m_Context(ctx)
    {
        if (device == nullptr)
            return;

        m_Device = device;
        m_Device->AddRef();
        m_Device->GetImmediateContext(&m_DeviceContext);
        if (m_DeviceContext == nullptr)
            return;

        if (!CreateVertexShaderAndLayout())
            return;
        if (!CreateConstantBuffers())
            return;
        if (!CreatePixelShader())
            return;
        if (!CreateRenderStates())
            return;

        m_Valid = true;
    }

    DirectX11Backend::~DirectX11Backend()
    {
        if (m_BlendState) m_BlendState->Release();
        if (m_RasterizerState) m_RasterizerState->Release();
        if (m_DepthStencilState) m_DepthStencilState->Release();
        if (m_PointSampler) m_PointSampler->Release();
        if (m_LinearSampler) m_LinearSampler->Release();
        if (m_PixelShader) m_PixelShader->Release();
        if (m_VertexShader) m_VertexShader->Release();
        if (m_InputLayout) m_InputLayout->Release();
        if (m_MatrixConstantBuffer) m_MatrixConstantBuffer->Release();
        if (m_InstanceBuffer) m_InstanceBuffer->Release();
        if (m_DeviceContext) m_DeviceContext->Release();
        if (m_Device) m_Device->Release();
    }

    void DirectX11Backend::Render()
    {
        if (!m_Valid || m_Device == nullptr || m_DeviceContext == nullptr)
            return;
        if (m_Device->GetDeviceRemovedReason() != S_OK)
            return;

        if (m_Context.Viewport.Size.X <= 0.f || m_Context.Viewport.Size.Y <= 0.f)
            return;

        size_t totalItems = 0;
        for (Layer* layer : m_Context.Layers)
            totalItems += layer->RenderItems.Size();
        if (totalItems == 0)
            return;

        if (!CopyRenderItems(m_Context.Layers, totalItems))
            return;

        if (!UpdateProjectionBuffer(m_Context.Viewport.Size))
            return;

        BackupState& old = m_BackupState;
        old.ScissorRectsCount = old.ViewportsCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        m_DeviceContext->RSGetScissorRects(&old.ScissorRectsCount, old.ScissorRects);
        m_DeviceContext->RSGetViewports(&old.ViewportsCount, old.Viewports);
        m_DeviceContext->RSGetState(&old.RS);
        m_DeviceContext->OMGetBlendState(&old.BlendState, old.BlendFactor, &old.SampleMask);
        m_DeviceContext->OMGetDepthStencilState(&old.DepthStencilState, &old.StencilRef);
        m_DeviceContext->PSGetShaderResources(0, 3, old.PSShaderResources);
        m_DeviceContext->PSGetSamplers(0, 2, old.PSSamplers);

        old.PSInstancesCount = old.VSInstancesCount = old.GSInstancesCount = 256;
        old.HSInstancesCount = old.DSInstancesCount = 256;
        m_DeviceContext->PSGetShader(&old.PS, old.PSInstances, &old.PSInstancesCount);
        m_DeviceContext->VSGetShader(&old.VS, old.VSInstances, &old.VSInstancesCount);
        m_DeviceContext->GSGetShader(&old.GS, old.GSInstances, &old.GSInstancesCount);
        m_DeviceContext->HSGetShader(&old.HS, old.HSInstances, &old.HSInstancesCount);
        m_DeviceContext->DSGetShader(&old.DS, old.DSInstances, &old.DSInstancesCount);
        m_DeviceContext->VSGetConstantBuffers(0, 1, &old.VSConstantBuffer);

        m_DeviceContext->IAGetPrimitiveTopology(&old.PrimitiveTopology);
        m_DeviceContext->IAGetVertexBuffers(0, 1, &old.VertexBuffer, &old.VertexBufferStride, &old.VertexBufferOffset);
        m_DeviceContext->IAGetInputLayout(&old.InputLayout);

        if (SetupRenderState(m_Context.Viewport.Size))
            RenderLayers(m_Context.Layers);

        m_DeviceContext->RSSetScissorRects(old.ScissorRectsCount, old.ScissorRects);
        m_DeviceContext->RSSetViewports(old.ViewportsCount, old.Viewports);
        m_DeviceContext->RSSetState(old.RS); if (old.RS) old.RS->Release();
        m_DeviceContext->OMSetBlendState(old.BlendState, old.BlendFactor, old.SampleMask);  if (old.BlendState) old.BlendState->Release();
        m_DeviceContext->OMSetDepthStencilState(old.DepthStencilState, old.StencilRef);     if (old.DepthStencilState) old.DepthStencilState->Release();
        m_DeviceContext->PSSetShaderResources(0, 3, old.PSShaderResources);
        for (ID3D11ShaderResourceView*& srv : old.PSShaderResources)
        {
            if (srv != nullptr) { srv->Release(); srv = nullptr; }
        }
        m_DeviceContext->PSSetSamplers(0, 2, old.PSSamplers);
        for (ID3D11SamplerState*& smp : old.PSSamplers)
        {
            if (smp != nullptr) { smp->Release(); smp = nullptr; }
        }
        m_DeviceContext->PSSetShader(old.PS, old.PSInstances, old.PSInstancesCount);        if (old.PS) old.PS->Release();
        for (UINT i = 0; i < old.PSInstancesCount; ++i) if (old.PSInstances[i]) old.PSInstances[i]->Release();
        m_DeviceContext->VSSetShader(old.VS, old.VSInstances, old.VSInstancesCount);        if (old.VS) old.VS->Release();
        for (UINT i = 0; i < old.VSInstancesCount; ++i) if (old.VSInstances[i]) old.VSInstances[i]->Release();
        m_DeviceContext->VSSetConstantBuffers(0, 1, &old.VSConstantBuffer);                 if (old.VSConstantBuffer) old.VSConstantBuffer->Release();

        if (old.GS != nullptr || old.GSInstancesCount > 0)
        {
            m_DeviceContext->GSSetShader(old.GS, old.GSInstances, old.GSInstancesCount);
            if (old.GS) old.GS->Release();
            for (UINT i = 0; i < old.GSInstancesCount; ++i) if (old.GSInstances[i]) old.GSInstances[i]->Release();
        }
        if (old.HS != nullptr || old.HSInstancesCount > 0)
        {
            m_DeviceContext->HSSetShader(old.HS, old.HSInstances, old.HSInstancesCount);
            if (old.HS) old.HS->Release();
            for (UINT i = 0; i < old.HSInstancesCount; ++i) if (old.HSInstances[i]) old.HSInstances[i]->Release();
        }
        if (old.DS != nullptr || old.DSInstancesCount > 0)
        {
            m_DeviceContext->DSSetShader(old.DS, old.DSInstances, old.DSInstancesCount);
            if (old.DS) old.DS->Release();
            for (UINT i = 0; i < old.DSInstancesCount; ++i) if (old.DSInstances[i]) old.DSInstances[i]->Release();
        }

        m_DeviceContext->IASetPrimitiveTopology(old.PrimitiveTopology);
        m_DeviceContext->IASetVertexBuffers(0, 1, &old.VertexBuffer, &old.VertexBufferStride, &old.VertexBufferOffset); if (old.VertexBuffer) old.VertexBuffer->Release();
        m_DeviceContext->IASetInputLayout(old.InputLayout);                                                             if (old.InputLayout) old.InputLayout->Release();

        old.RS = nullptr;
        old.BlendState = nullptr;
        old.DepthStencilState = nullptr;
        old.PS = nullptr;
        old.VS = nullptr;
        old.GS = nullptr;
        old.HS = nullptr;
        old.DS = nullptr;
        old.VSConstantBuffer = nullptr;
        old.VertexBuffer = nullptr;
        old.InputLayout = nullptr;
    }

    static DXGI_FORMAT ToDxgiFormat(TextureFormat format)
    {
        switch (format)
        {
            case TextureFormat::R8_UNorm: return DXGI_FORMAT_R8_UNORM;
            case TextureFormat::R8G8B8A8_UNorm: return DXGI_FORMAT_R8G8B8A8_UNORM;
        }

        AOI_ASSERT(0);
        return DXGI_FORMAT_UNKNOWN;
    }

    Texture2D DirectX11Backend::CreateTexture(TextureFormat format, const uint8* pixels, uint32 width, uint32 height, uint32 depth)
    {
        if (m_Device == nullptr || width == 0 || height == 0 || depth == 0)
            return Texture2D{};

        DXGI_FORMAT dxgiFormat = ToDxgiFormat(format);
        D3D11_TEXTURE2D_DESC desc =
        {
            .Width = width,
            .Height = height,
            .MipLevels = 1,
            .ArraySize = depth,
            .Format = dxgiFormat,
            .SampleDesc = {.Count = 1},
            .Usage = D3D11_USAGE_DEFAULT,
            .BindFlags = D3D11_BIND_SHADER_RESOURCE,
            .CPUAccessFlags = 0,
        };

        ID3D11Texture2D* texture = nullptr;
        const uint32 rowPitch = GetBytesPerChannel(format) * GetChannelCount(format) * width;
        const uint32 slicePitch = rowPitch * height;

        HRESULT hr = E_FAIL;
        if (pixels != nullptr)
        {
            Vector<D3D11_SUBRESOURCE_DATA> subResources;
            subResources.Resize(depth);
            for (uint32 slice = 0; slice < depth; ++slice)
            {
                subResources[slice] = D3D11_SUBRESOURCE_DATA
                {
                    .pSysMem = pixels + static_cast<size_t>(slice) * slicePitch,
                    .SysMemPitch = rowPitch,
                    .SysMemSlicePitch = slicePitch
                };
            }
            hr = m_Device->CreateTexture2D(&desc, subResources.Data(), &texture);
        }
        else
        {
            hr = m_Device->CreateTexture2D(&desc, nullptr, &texture);
        }

        if (FAILED(hr) || texture == nullptr)
            return Texture2D{};

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {.Format = desc.Format};
        if (depth > 1)
        {
            srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            srvDesc.Texture2DArray = {.MipLevels = desc.MipLevels, .ArraySize = depth};
        }
        else
        {
            srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D = {.MipLevels = desc.MipLevels};
        }

        ID3D11ShaderResourceView* srv = nullptr;
        hr = m_Device->CreateShaderResourceView(texture, &srvDesc, &srv);
        if (FAILED(hr) || srv == nullptr)
        {
            texture->Release();
            return Texture2D{};
        }

        return Texture2D 
        {
            .Tex = (void*)texture,
            .View = (void*)srv,
            .Width = width,
            .Height = height,
            .Depth = depth
        };
    }

    void DirectX11Backend::UpdateTextureRegion(Texture2D tex, const RectU& region, const uint8* src, uint32 srcPitch, uint32 arraySlice)
    {
        if (m_DeviceContext == nullptr || tex.Tex == nullptr || src == nullptr || region.IsInverted() || region.MaxX == region.MinX || region.MaxY == region.MinY)
            return;

        D3D11_BOX dstBox =
        {
            .left   = (UINT)region.MinX,
            .top    = (UINT)region.MinY,
            .front  = 0,
            .right  = (UINT)region.MaxX,
            .bottom = (UINT)region.MaxY,
            .back   = 1
        };

        UINT subresource = D3D11CalcSubresource(0, arraySlice, 1);
        m_DeviceContext->UpdateSubresource((ID3D11Resource*)tex.Tex, subresource, &dstBox, src, srcPitch, 0);
    }

    void DirectX11Backend::DestroyTexture(Texture2D texture2D)
    {
        if (texture2D.View != nullptr)
            ((ID3D11ShaderResourceView*)texture2D.View)->Release();
        if (texture2D.Tex != nullptr)
            ((ID3D11Texture2D*)texture2D.Tex)->Release();
    }

    bool DirectX11Backend::CreateVertexShaderAndLayout()
    {
        const void* bytecode = nullptr;
        size_t bytecodeSize = 0;

#ifdef AOI_PRECOMPILED_SHADERS
        bytecode = g_GuiVsBytecodeDx11;
        bytecodeSize = sizeof(g_GuiVsBytecodeDx11);
#else
        ID3DBlob* vertexShaderBlob = nullptr;
        HRESULT compileHr = D3DCompile(
            g_VertexShaderText, strlen(g_VertexShaderText), nullptr, nullptr, nullptr,
            "main", "vs_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vertexShaderBlob, nullptr);
        if (FAILED(compileHr) || vertexShaderBlob == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Unable to compile DX11 vertex shader: %08X", compileHr);
            return false;
        }
        bytecode = vertexShaderBlob->GetBufferPointer();
        bytecodeSize = vertexShaderBlob->GetBufferSize();
#endif

        HRESULT res = m_Device->CreateVertexShader(bytecode, bytecodeSize, nullptr, &m_VertexShader);
        if (FAILED(res) || m_VertexShader == nullptr)
        {
#ifndef AOI_PRECOMPILED_SHADERS
            vertexShaderBlob->Release();
#endif
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Unable to create DX11 vertex shader: %08X", res);
            return false;
        }

        D3D11_INPUT_ELEMENT_DESC layout[] =
        {
            {"PARAMS",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (uint32)offsetof(RenderItem, Params14),  D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"PARAMS",  1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (uint32)offsetof(RenderItem, Params58),  D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"PARAM",   0, DXGI_FORMAT_R32_FLOAT,          0, (uint32)offsetof(RenderItem, Param9),    D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TYPE",    0, DXGI_FORMAT_R32_UINT,           0, (uint32)offsetof(RenderItem, Type),      D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"COLOR",   0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, (uint32)offsetof(RenderItem, Color1),    D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"COLOR",   1, DXGI_FORMAT_R8G8B8A8_UNORM,     0, (uint32)offsetof(RenderItem, Color2),    D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"SINCOS",  0, DXGI_FORMAT_R32G32_FLOAT,       0, (uint32)offsetof(RenderItem, Sin),       D3D11_INPUT_PER_INSTANCE_DATA, 1},
        };

        res = m_Device->CreateInputLayout(layout, _countof(layout), bytecode, bytecodeSize, &m_InputLayout);
#ifndef AOI_PRECOMPILED_SHADERS
        vertexShaderBlob->Release();
#endif
        if (FAILED(res) || m_InputLayout == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Unable to create DX11 input layout: %08X", res);
            return false;
        }
        return true;
    }

    bool DirectX11Backend::CreatePixelShader()
    {
        const void* bytecode = nullptr;
        size_t bytecodeSize = 0;

#ifdef AOI_PRECOMPILED_SHADERS
        bytecode = g_GuiPsBytecodeDx11;
        bytecodeSize = sizeof(g_GuiPsBytecodeDx11);
#else
        ID3DBlob* pixelShaderBlob = nullptr;
        HRESULT compileHr = D3DCompile(
            g_PixelShaderText, strlen(g_PixelShaderText), nullptr, nullptr, nullptr,
            "main", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pixelShaderBlob, nullptr);
        if (FAILED(compileHr) || pixelShaderBlob == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Unable to compile DX11 pixel shader: %08X", compileHr);
            return false;
        }
        bytecode = pixelShaderBlob->GetBufferPointer();
        bytecodeSize = pixelShaderBlob->GetBufferSize();
#endif

        HRESULT res = m_Device->CreatePixelShader(bytecode, bytecodeSize, nullptr, &m_PixelShader);
#ifndef AOI_PRECOMPILED_SHADERS
        pixelShaderBlob->Release();
#endif
        if (FAILED(res) || m_PixelShader == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Unable to create DX11 pixel shader: %08X", res);
            return false;
        }
        return true;
    }

    struct VERTEX_CONSTANT_BUFFER_DX11
    {
        float MVP[4][4];
    };

    bool DirectX11Backend::CreateConstantBuffers()
    {
        D3D11_BUFFER_DESC desc =
        {
            .ByteWidth = sizeof(VERTEX_CONSTANT_BUFFER_DX11),
            .Usage = D3D11_USAGE_DYNAMIC,
            .BindFlags = D3D11_BIND_CONSTANT_BUFFER,
            .CPUAccessFlags = D3D11_CPU_ACCESS_WRITE,
            .MiscFlags = 0
        };

        HRESULT res = m_Device->CreateBuffer(&desc, nullptr, &m_MatrixConstantBuffer);
        if (FAILED(res) || m_MatrixConstantBuffer == nullptr)
        {
            if (m_Context.Logger != nullptr)
                LogError(*m_Context.Logger, L"Unable to create DX11 constant buffer: %08X", res);
            return false;
        }
        return true;
    }

    bool DirectX11Backend::CreateRenderStates()
    {
        // Blend
        {
            D3D11_BLEND_DESC desc =
            {
                .AlphaToCoverageEnable = false,
                .RenderTarget = 
                {
                    {
                        .BlendEnable = true,
                        .SrcBlend = D3D11_BLEND_ONE,
                        .DestBlend = D3D11_BLEND_INV_SRC_ALPHA,
                        .BlendOp = D3D11_BLEND_OP_ADD,
                        .SrcBlendAlpha = D3D11_BLEND_ONE,
                        .DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA,
                        .BlendOpAlpha = D3D11_BLEND_OP_ADD,
                        .RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL,
                    }
                }
            };

            HRESULT res = m_Device->CreateBlendState(&desc, &m_BlendState);
            if (FAILED(res) || m_BlendState == nullptr)
            {
                if (m_Context.Logger != nullptr)
                    LogError(*m_Context.Logger, L"Unable to create DX11 blend state: %08X", res);
                return false;
            }
        }

        // Rasterizer
        {
            D3D11_RASTERIZER_DESC desc =
            {
                .FillMode = D3D11_FILL_SOLID,
                .CullMode = D3D11_CULL_NONE,
                .DepthClipEnable = true,
                .ScissorEnable = true
            };

            HRESULT res = m_Device->CreateRasterizerState(&desc, &m_RasterizerState);
            if (FAILED(res) || m_RasterizerState == nullptr)
            {
                if (m_Context.Logger != nullptr)
                    LogError(*m_Context.Logger, L"Unable to create DX11 rasterizer state: %08X", res);
                return false;
            }
        }

        // Depth-stencil
        {
            D3D11_DEPTH_STENCIL_DESC desc =
            {
                .DepthEnable = false,
                .DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO,
                .StencilEnable = false,
            };

            HRESULT res = m_Device->CreateDepthStencilState(&desc, &m_DepthStencilState);
            if (FAILED(res) || m_DepthStencilState == nullptr)
            {
                if (m_Context.Logger != nullptr)
                    LogError(*m_Context.Logger, L"Unable to create DX11 depth state: %08X", res);
                return false;
            }
        }

        // Samplers (s0 = point for pixel-snapped glyphs, s1 = linear for scaled images)
        {
            D3D11_SAMPLER_DESC desc =
            {
                .Filter = D3D11_FILTER_MIN_MAG_MIP_POINT,
                .AddressU = D3D11_TEXTURE_ADDRESS_CLAMP,
                .AddressV = D3D11_TEXTURE_ADDRESS_CLAMP,
                .AddressW = D3D11_TEXTURE_ADDRESS_CLAMP,
                .MipLODBias = 0.0f,
                .ComparisonFunc = D3D11_COMPARISON_ALWAYS,
                .MinLOD = 0.0f,
                .MaxLOD = 0.0f
            };

            HRESULT res = m_Device->CreateSamplerState(&desc, &m_PointSampler);
            if (FAILED(res) || m_PointSampler == nullptr)
            {
                if (m_Context.Logger != nullptr)
                    LogError(*m_Context.Logger, L"Unable to create DX11 point sampler: %08X", res);
                return false;
            }

            desc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            res = m_Device->CreateSamplerState(&desc, &m_LinearSampler);
            if (FAILED(res) || m_LinearSampler == nullptr)
            {
                if (m_Context.Logger != nullptr)
                    LogError(*m_Context.Logger, L"Unable to create DX11 linear sampler: %08X", res);
                return false;
            }
        }

        return true;
    }

    bool DirectX11Backend::UpdateProjectionBuffer(const Vector2& viewportSize)
    {
        if (!m_MatrixDirty && m_LastViewportSize == viewportSize)
            return true;

        D3D11_MAPPED_SUBRESOURCE mappedResource{};
        HRESULT res = m_DeviceContext->Map(m_MatrixConstantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResource);
        if (FAILED(res) || mappedResource.pData == nullptr)
            return false;

        VERTEX_CONSTANT_BUFFER_DX11* constantBuffer = static_cast<VERTEX_CONSTANT_BUFFER_DX11*>(mappedResource.pData);
        const float L = 0.0f;
        const float R = viewportSize.X > 0.0f ? viewportSize.X : 1.0f;
        const float T = 0.0f;
        const float B = viewportSize.Y > 0.0f ? viewportSize.Y : 1.0f;
        const float mvp[4][4] =
        {
            {2.0f / (R - L),    0.0f,               0.0f,   0.0f },
            {0.0f,              2.0f / (T - B),     0.0f,   0.0f },
            {0.0f,              0.0f,               0.5f,   0.0f },
            {(R + L) / (L - R), (T + B) / (B - T),  0.5f,   1.0f },
        };
        memcpy(&constantBuffer->MVP, mvp, sizeof(mvp));
        m_DeviceContext->Unmap(m_MatrixConstantBuffer, 0);

        m_LastViewportSize = viewportSize;
        m_MatrixDirty = false;
        return true;
    }

    bool DirectX11Backend::SetupRenderState(const Vector2& viewportSize)
    {
        D3D11_VIEWPORT vp =
        {
            .TopLeftX = 0.0f,
            .TopLeftY = 0.0f,
            .Width = viewportSize.X,
            .Height = viewportSize.Y,
            .MinDepth = 0.0f,
            .MaxDepth = 1.0f
        };
        m_DeviceContext->RSSetViewports(1, &vp);

        D3D11_RECT defaultScissor =
        {
            0,
            0,
            Max(1L, static_cast<LONG>(viewportSize.X)),
            Max(1L, static_cast<LONG>(viewportSize.Y))
        };
        m_DeviceContext->RSSetScissorRects(1, &defaultScissor);

        const uint32 stride = sizeof(RenderItem);
        const uint32 offset = 0;
        m_DeviceContext->IASetInputLayout(m_InputLayout);
        m_DeviceContext->IASetVertexBuffers(0, 1, &m_InstanceBuffer, &stride, &offset);
        m_DeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_DeviceContext->VSSetShader(m_VertexShader, nullptr, 0);
        m_DeviceContext->VSSetConstantBuffers(0, 1, &m_MatrixConstantBuffer);
        m_DeviceContext->PSSetShader(m_PixelShader, nullptr, 0);

        ID3D11SamplerState* samplers[2] = { m_PointSampler, m_LinearSampler };
        m_DeviceContext->PSSetSamplers(0, 2, samplers);

        if (m_BackupState.GS != nullptr || m_BackupState.GSInstancesCount > 0)
            m_DeviceContext->GSSetShader(nullptr, nullptr, 0);
        if (m_BackupState.HS != nullptr || m_BackupState.HSInstancesCount > 0)
            m_DeviceContext->HSSetShader(nullptr, nullptr, 0);
        if (m_BackupState.DS != nullptr || m_BackupState.DSInstancesCount > 0)
            m_DeviceContext->DSSetShader(nullptr, nullptr, 0);

        const float blend_factor[4] = {0.f, 0.f, 0.f, 0.f};
        m_DeviceContext->OMSetBlendState(m_BlendState, blend_factor, 0xffffffff);
        m_DeviceContext->OMSetDepthStencilState(m_DepthStencilState, 0);
        m_DeviceContext->RSSetState(m_RasterizerState);

        m_DeviceContext->PSSetShaderResources(2, 1, (ID3D11ShaderResourceView**)&m_Context.Bitmap.Texture.View);
        return true;
    }

    bool DirectX11Backend::CopyRenderItems(Vector<Layer*>& layers, size_t totalItems)
    {
        if (m_InstanceBuffer == nullptr || m_InstanceBufferSize < totalItems)
        {
            if (m_InstanceBuffer) 
            { 
                m_InstanceBuffer->Release();
                m_InstanceBuffer = nullptr;
                m_InstanceBufferSize = 0;
            }

            const size_t newCap = totalItems + 100;
            D3D11_BUFFER_DESC desc =
            {
                .ByteWidth = static_cast<uint32>(newCap * sizeof(RenderItem)),
                .Usage = D3D11_USAGE_DYNAMIC,
                .BindFlags = D3D11_BIND_VERTEX_BUFFER,
                .CPUAccessFlags = D3D11_CPU_ACCESS_WRITE
            };

            HRESULT res = m_Device->CreateBuffer(&desc, nullptr, &m_InstanceBuffer);
            if (FAILED(res) || m_InstanceBuffer == nullptr)
            {
                if (m_Context.Logger != nullptr)
                    LogError(*m_Context.Logger, L"Unable to create DX11 instance buffer: %08X", res);
                return false;
            }
            m_InstanceBufferSize = newCap;

            #ifdef _DEBUG
            StringBuilder<> sb;
            sb.AppendF("Instance buffer resized to %zu\n", m_InstanceBufferSize);
            ::OutputDebugStringA(sb.CStr());
            #endif
        }

        D3D11_MAPPED_SUBRESOURCE resource{};
        HRESULT res = m_DeviceContext->Map(m_InstanceBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &resource);
        if (FAILED(res) || resource.pData == nullptr)
            return false;

        size_t offset = 0;
        for (Layer* layer : layers)
        {
            const size_t bytes = layer->RenderItems.Size() * sizeof(RenderItem);
            if (bytes > 0)
            {
                memcpy(static_cast<uint8*>(resource.pData) + offset, layer->RenderItems.Data(), bytes);
                offset += bytes;
            }
        }
        m_DeviceContext->Unmap(m_InstanceBuffer, 0);
        return true;
    }

    void DirectX11Backend::RenderLayers(Vector<Layer*>& layers)
    {
        const LONG maxW = Max(0L, static_cast<LONG>(m_Context.Viewport.Size.X));
        const LONG maxH = Max(0L, static_cast<LONG>(m_Context.Viewport.Size.Y));

        size_t instanceOffset = 0;
        for (Layer* layer : layers)
        {
            for (RenderBatch& batch : layer->RenderBatches)
            {
                if (batch.ActionMask & RenderBatchAction_SetClipRect)
                {
                    Rect clipRect = batch.ClipRect.Value();
                    const float maxWf = Max(0.f, (float)maxW);
                    const float maxHf = Max(0.f, (float)maxH);
                    LONG left   = static_cast<LONG>(Clamp(clipRect.Min.X, 0.f, maxWf));
                    LONG top    = static_cast<LONG>(Clamp(clipRect.Min.Y, 0.f, maxHf));
                    LONG right  = static_cast<LONG>(Clamp(clipRect.Max.X, (float)left, maxWf));
                    LONG bottom = static_cast<LONG>(Clamp(clipRect.Max.Y, (float)top, maxHf));
                    RECT rect{ left, top, right, bottom };
                    m_DeviceContext->RSSetScissorRects(1, &rect);
                }

                if (batch.ActionMask & RenderBatchAction_SetTexture)
                {
                    m_DeviceContext->PSSetShaderResources(0, 1, (ID3D11ShaderResourceView**)&batch.Texture);
                }

                m_DeviceContext->DrawInstanced(6, (uint32)batch.InstancesNum, 0, (uint32)instanceOffset);
                instanceOffset += batch.InstancesNum;
            }
        }
    }

    extern bool Initialize(Handle hwnd);
    extern void DestroyContextLocked();

    bool Initialize(Handle hwnd, ID3D11Device* device, LogFile* logger)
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

        DirectX11Backend* graphicsApi = New<DirectX11Backend>(g_Context->GeneralAlloc, *g_Context, device);
        g_Context->Backend = graphicsApi;
        if (graphicsApi == nullptr || !graphicsApi->IsValid())
        {
            DestroyContextLocked();
            return false;
        }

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
}
