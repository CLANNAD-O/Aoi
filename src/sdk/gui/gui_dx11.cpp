#define AOI_GUI_INCLUDE_INTERNAL
#include "gui_dx11.h"
#include "gui_shaders.h"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#pragma comment(lib, "d3dcompiler")

namespace Aoi::Gui
{
    struct DirectX11Backend : IBackend
    {
                                DirectX11Backend(Context& ctx, ID3D11Device* device);
                                ~DirectX11Backend() override;

        void                    Render() override;

        Texture2D               CreateTexture(TextureFormat format, const uint8* pixels, uint32 width, uint32 height, uint32 depth = 1) override;
        void                    UpdateTextureRegion(Texture2D tex, const RectU& region, const uint8* src, uint32 srcPitch, uint32 arraySlice = 0) override;
        void                    DestroyTexture(Texture2D handle) override;

    private:
        void                    CompileVertexShader(const char* vertexShaderText);
        void                    CompilePixelShader(const char* pixelShaderText);
        void                    CreateConstantBuffers();
        void                    CreateRenderStates();
        void                    SetupRenderState(const Vector2& viewportSize);
        void                    CopyRenderItems(Vector<Layer*>& layers);
        void                    RenderLayers(Vector<Layer*>& layers);

    private:
        Context&                m_Context;
        ID3D11Device*           m_Device                = nullptr;
        ID3D11DeviceContext*    m_DeviceContext         = nullptr;
        ID3D11VertexShader*     m_VertexShader          = nullptr;
        ID3D11InputLayout*      m_InputLayout           = nullptr;
        ID3D11Buffer*           m_MatrixContantBuffer   = nullptr;
        ID3D11PixelShader*      m_PixelShader           = nullptr;
        ID3D11BlendState*       m_BlendState            = nullptr;
        ID3D11RasterizerState*  m_RasterizerState       = nullptr;
        ID3D11DepthStencilState* m_DepthStencilState    = nullptr;
        ID3D11SamplerState*     m_Sampler               = nullptr;
        ID3D11Buffer*           m_InstanceBuffer        = nullptr;
        size_t                  m_InstanceBufferSize    = 0;
    };

    DirectX11Backend::DirectX11Backend(Context& ctx, ID3D11Device* device) : m_Context(ctx)
    {
        AOI_ASSERT(device != nullptr);

        m_Device = device;
        m_Device->AddRef();
        m_Device->GetImmediateContext(&m_DeviceContext);

        this->CompileVertexShader(g_VertexShaderText);
        this->CreateConstantBuffers();
        this->CompilePixelShader(g_PixelShaderText);
        this->CreateRenderStates();
    }

    DirectX11Backend::~DirectX11Backend()
    {
        if (m_BlendState) m_BlendState->Release();
        if (m_RasterizerState) m_RasterizerState->Release();
        if (m_DepthStencilState) m_DepthStencilState->Release();
        if (m_Sampler) m_Sampler->Release();
        if (m_PixelShader) m_PixelShader->Release();
        if (m_VertexShader) m_VertexShader->Release();
        if (m_InputLayout) m_InputLayout->Release();
        if (m_MatrixContantBuffer) m_MatrixContantBuffer->Release();
        if (m_InstanceBuffer) m_InstanceBuffer->Release();
        if (m_DeviceContext) m_DeviceContext->Release();
        if (m_Device) m_Device->Release();
    }

    void DirectX11Backend::Render()
    {
        AOI_ASSERT(m_Device != nullptr && "API not initialized");

        if (m_Context.Viewport.Size.X <= 0.f || m_Context.Viewport.Size.Y <= 0.f)
            return;

        size_t totalItems = 0;
        for (Layer* layer : m_Context.Layers)
            totalItems += layer->RenderItems.Size();
        if (totalItems == 0)
            return;

        CopyRenderItems(m_Context.Layers);

        struct BackupState
        {
            UINT                        ScissorRectsCount, ViewportsCount;
            D3D11_RECT                  ScissorRects[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
            D3D11_VIEWPORT              Viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
            ID3D11RasterizerState*      RS;
            ID3D11BlendState*           BlendState;
            FLOAT                       BlendFactor[4];
            UINT                        SampleMask;
            UINT                        StencilRef;
            ID3D11DepthStencilState*    DepthStencilState;
            ID3D11ShaderResourceView*   PSShaderResources[3];
            ID3D11SamplerState*         PSSampler;
            ID3D11PixelShader*          PS;
            ID3D11VertexShader*         VS;
            ID3D11GeometryShader*       GS;
            ID3D11HullShader*           HS;
            ID3D11DomainShader*         DS;
            ID3D11ComputeShader*        CS;
            UINT                        PSInstancesCount, VSInstancesCount, GSInstancesCount;
            UINT                        HSInstancesCount, DSInstancesCount, CSInstancesCount;
            ID3D11ClassInstance*        PSInstances[256];
            ID3D11ClassInstance*        VSInstances[256];
            ID3D11ClassInstance*        GSInstances[256];
            ID3D11ClassInstance*        HSInstances[256];
            ID3D11ClassInstance*        DSInstances[256];
            ID3D11ClassInstance*        CSInstances[256];
            D3D11_PRIMITIVE_TOPOLOGY    PrimitiveTopology;
            ID3D11Buffer*               IndexBuffer, *VertexBuffer;
            ID3D11Buffer*               VSConstantBuffer;
            UINT                        IndexBufferOffset, VertexBufferStride, VertexBufferOffset;
            DXGI_FORMAT                 IndexBufferFormat;
            ID3D11InputLayout*          InputLayout;
        };

        BackupState old{};
        old.ScissorRectsCount = old.ViewportsCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        m_DeviceContext->RSGetScissorRects(&old.ScissorRectsCount, old.ScissorRects);
        m_DeviceContext->RSGetViewports(&old.ViewportsCount, old.Viewports);
        m_DeviceContext->RSGetState(&old.RS);
        m_DeviceContext->OMGetBlendState(&old.BlendState, old.BlendFactor, &old.SampleMask);
        m_DeviceContext->OMGetDepthStencilState(&old.DepthStencilState, &old.StencilRef);
        m_DeviceContext->PSGetShaderResources(0, 3, old.PSShaderResources);
        m_DeviceContext->PSGetSamplers(0, 1, &old.PSSampler);

        old.PSInstancesCount = old.VSInstancesCount = old.GSInstancesCount = 256;
        old.HSInstancesCount = old.DSInstancesCount = old.CSInstancesCount = 256;
        m_DeviceContext->PSGetShader(&old.PS, old.PSInstances, &old.PSInstancesCount);
        m_DeviceContext->VSGetShader(&old.VS, old.VSInstances, &old.VSInstancesCount);
        m_DeviceContext->GSGetShader(&old.GS, old.GSInstances, &old.GSInstancesCount);
        m_DeviceContext->HSGetShader(&old.HS, old.HSInstances, &old.HSInstancesCount);
        m_DeviceContext->DSGetShader(&old.DS, old.DSInstances, &old.DSInstancesCount);
        m_DeviceContext->CSGetShader(&old.CS, old.CSInstances, &old.CSInstancesCount);
        m_DeviceContext->VSGetConstantBuffers(0, 1, &old.VSConstantBuffer);

        m_DeviceContext->IAGetPrimitiveTopology(&old.PrimitiveTopology);
        m_DeviceContext->IAGetIndexBuffer(&old.IndexBuffer, &old.IndexBufferFormat, &old.IndexBufferOffset);
        m_DeviceContext->IAGetVertexBuffers(0, 1, &old.VertexBuffer, &old.VertexBufferStride, &old.VertexBufferOffset);
        m_DeviceContext->IAGetInputLayout(&old.InputLayout);

        SetupRenderState(m_Context.Viewport.Size);
        RenderLayers(m_Context.Layers);

        m_DeviceContext->RSSetScissorRects(old.ScissorRectsCount, old.ScissorRects);
        m_DeviceContext->RSSetViewports(old.ViewportsCount, old.Viewports);
        m_DeviceContext->RSSetState(old.RS); if (old.RS) old.RS->Release();
        m_DeviceContext->OMSetBlendState(old.BlendState, old.BlendFactor, old.SampleMask);  if (old.BlendState) old.BlendState->Release();
        m_DeviceContext->OMSetDepthStencilState(old.DepthStencilState, old.StencilRef);     if (old.DepthStencilState) old.DepthStencilState->Release();
        m_DeviceContext->PSSetShaderResources(0, 3, old.PSShaderResources);
                                                                                            if (old.PSShaderResources[0]) old.PSShaderResources[0]->Release();
                                                                                            if (old.PSShaderResources[1]) old.PSShaderResources[1]->Release();
                                                                                            if (old.PSShaderResources[2]) old.PSShaderResources[2]->Release();
        m_DeviceContext->PSSetSamplers(0, 1, &old.PSSampler);                               if (old.PSSampler) old.PSSampler->Release();
        m_DeviceContext->PSSetShader(old.PS, old.PSInstances, old.PSInstancesCount);        if (old.PS) old.PS->Release();
        for (UINT i = 0; i < old.PSInstancesCount; ++i) if (old.PSInstances[i]) old.PSInstances[i]->Release();
        m_DeviceContext->VSSetShader(old.VS, old.VSInstances, old.VSInstancesCount);        if (old.VS) old.VS->Release();
        for (UINT i = 0; i < old.VSInstancesCount; ++i) if (old.VSInstances[i]) old.VSInstances[i]->Release();
        m_DeviceContext->VSSetConstantBuffers(0, 1, &old.VSConstantBuffer);                 if (old.VSConstantBuffer) old.VSConstantBuffer->Release();
        m_DeviceContext->GSSetShader(old.GS, old.GSInstances, old.GSInstancesCount);        if (old.GS) old.GS->Release();
        for (UINT i = 0; i < old.GSInstancesCount; ++i) if (old.GSInstances[i]) old.GSInstances[i]->Release();
        m_DeviceContext->HSSetShader(old.HS, old.HSInstances, old.HSInstancesCount);        if (old.HS) old.HS->Release();
        for (UINT i = 0; i < old.HSInstancesCount; ++i) if (old.HSInstances[i]) old.HSInstances[i]->Release();
        m_DeviceContext->DSSetShader(old.DS, old.DSInstances, old.DSInstancesCount);        if (old.DS) old.DS->Release();
        for (UINT i = 0; i < old.DSInstancesCount; ++i) if (old.DSInstances[i]) old.DSInstances[i]->Release();
        m_DeviceContext->CSSetShader(old.CS, old.CSInstances, old.CSInstancesCount);        if (old.CS) old.CS->Release();
        for (UINT i = 0; i < old.CSInstancesCount; ++i) if (old.CSInstances[i]) old.CSInstances[i]->Release();

        m_DeviceContext->IASetPrimitiveTopology(old.PrimitiveTopology);
        m_DeviceContext->IASetIndexBuffer(old.IndexBuffer, old.IndexBufferFormat, old.IndexBufferOffset);               if (old.IndexBuffer) old.IndexBuffer->Release();
        m_DeviceContext->IASetVertexBuffers(0, 1, &old.VertexBuffer, &old.VertexBufferStride, &old.VertexBufferOffset); if (old.VertexBuffer) old.VertexBuffer->Release();
        m_DeviceContext->IASetInputLayout(old.InputLayout);                                                             if (old.InputLayout) old.InputLayout->Release();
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
        AOI_ASSERT(m_Device != nullptr && "API not initialized");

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
        if (tex.Tex == nullptr || src == nullptr || region.IsInverted() || region.MaxX == region.MinX || region.MaxY == region.MinY)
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
        AOI_ASSERT(m_Device != nullptr && "API not initialized");

        if (texture2D.View != nullptr)
            ((ID3D11ShaderResourceView*)texture2D.View)->Release();
        if (texture2D.Tex != nullptr)
            ((ID3D11Texture2D*)texture2D.Tex)->Release();
    }

    void DirectX11Backend::CompileVertexShader(const char* vertexShaderText)
    {
        HRESULT res;
        ID3DBlob* vertexShaderBlob;

        res = D3DCompile(vertexShaderText, strlen(vertexShaderText), nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, &vertexShaderBlob, nullptr);
        AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to compile vertex shader: %08X", res);

        res = m_Device->CreateVertexShader(vertexShaderBlob->GetBufferPointer(), vertexShaderBlob->GetBufferSize(), nullptr, &m_VertexShader);
        AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to create vertex shader: %08X", res);

        D3D11_INPUT_ELEMENT_DESC layout[] =
        {
            {"PARAMS",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (uint32)offsetof(RenderItem, Params14),  D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"PARAMS",  1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (uint32)offsetof(RenderItem, Params58),  D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"PARAMS",  2, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, (uint32)offsetof(RenderItem, Params912), D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"PARAM",   0, DXGI_FORMAT_R32_FLOAT,          0, (uint32)offsetof(RenderItem, Param13),   D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"PARAM",   1, DXGI_FORMAT_R32_FLOAT,          0, (uint32)offsetof(RenderItem, Param14),   D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"TYPE",    0, DXGI_FORMAT_R32_UINT,           0, (uint32)offsetof(RenderItem, Type),      D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"COLOR",   0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, (uint32)offsetof(RenderItem, Color1),    D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"COLOR",   1, DXGI_FORMAT_R8G8B8A8_UNORM,     0, (uint32)offsetof(RenderItem, Color2),    D3D11_INPUT_PER_INSTANCE_DATA, 1},
            {"SINCOS",  0, DXGI_FORMAT_R32G32_FLOAT,       0, (uint32)offsetof(RenderItem, Sin),       D3D11_INPUT_PER_INSTANCE_DATA, 1},
        };

        res = m_Device->CreateInputLayout(layout, _countof(layout), vertexShaderBlob->GetBufferPointer(), vertexShaderBlob->GetBufferSize(), &m_InputLayout);
        AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to create input layout: %08X", res);

        vertexShaderBlob->Release();
    }

    void DirectX11Backend::CompilePixelShader(const char* pixelShaderText)
    {
        HRESULT res;
        ID3DBlob* pixelShaderBlob;

        res = D3DCompile(pixelShaderText, strlen(pixelShaderText), nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, &pixelShaderBlob, nullptr);
        AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to compile pixel shader: %08X", res);

        res = m_Device->CreatePixelShader(pixelShaderBlob->GetBufferPointer(), pixelShaderBlob->GetBufferSize(), nullptr, &m_PixelShader);
        AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to create pixel shader: %08X", res);

        pixelShaderBlob->Release();
    }

    struct VERTEX_CONSTANT_BUFFER_DX11
    {
        float MVP[4][4];
    };

    void DirectX11Backend::CreateConstantBuffers()
    {
        D3D11_BUFFER_DESC desc =
        {
            .ByteWidth = sizeof(VERTEX_CONSTANT_BUFFER_DX11),
            .Usage = D3D11_USAGE_DYNAMIC,
            .BindFlags = D3D11_BIND_CONSTANT_BUFFER,
            .CPUAccessFlags = D3D11_CPU_ACCESS_WRITE,
            .MiscFlags = 0
        };

        HRESULT res = m_Device->CreateBuffer(&desc, nullptr, &m_MatrixContantBuffer);
        AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to create const buffer: %08X", res);
    }

    void DirectX11Backend::CreateRenderStates()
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
            AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to create blend state: %08X", res);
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
            AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to create rast state: %08X", res);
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
            AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to create depth state: %08X", res);
        }

        // Sampler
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

            HRESULT res = m_Device->CreateSamplerState(&desc, &m_Sampler);
            AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to create sampler state: %08X", res);
        }
    }

    void DirectX11Backend::SetupRenderState(const Vector2& viewportSize)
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

        {
            D3D11_MAPPED_SUBRESOURCE mappedResource;
            HRESULT res = m_DeviceContext->Map(m_MatrixContantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResource);
            AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to map const buffer: %08X", res);

            VERTEX_CONSTANT_BUFFER_DX11* constantBuffer = (VERTEX_CONSTANT_BUFFER_DX11*)mappedResource.pData;
            float L = 0.0f;
            float R = viewportSize.X > 0.0f ? viewportSize.X : 1.0f;
            float T = 0.0f;
            float B = viewportSize.Y > 0.0f ? viewportSize.Y : 1.0f;
            float mvp[4][4] =
            {
                {2.0f / (R - L),    0.0f,               0.0f,   0.0f },
                {0.0f,              2.0f / (T - B),     0.0f,   0.0f },
                {0.0f,              0.0f,               0.5f,   0.0f },
                {(R + L) / (L - R), (T + B) / (B - T),  0.5f,   1.0f },
            };
            memcpy(&constantBuffer->MVP, mvp, sizeof(mvp));
            m_DeviceContext->Unmap(m_MatrixContantBuffer, 0);
        }

        uint32 stride = sizeof(RenderItem);
        uint32 offset = 0;
        m_DeviceContext->IASetInputLayout(m_InputLayout);
        m_DeviceContext->IASetVertexBuffers(0, 1, &m_InstanceBuffer, &stride, &offset);
        m_DeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_DeviceContext->VSSetShader(m_VertexShader, nullptr, 0);
        m_DeviceContext->VSSetConstantBuffers(0, 1, &m_MatrixContantBuffer);
        m_DeviceContext->PSSetShader(m_PixelShader, nullptr, 0);
        m_DeviceContext->PSSetSamplers(0, 1, &m_Sampler);
        m_DeviceContext->GSSetShader(nullptr, nullptr, 0);
        m_DeviceContext->HSSetShader(nullptr, nullptr, 0);
        m_DeviceContext->DSSetShader(nullptr, nullptr, 0);
        m_DeviceContext->CSSetShader(nullptr, nullptr, 0);

        const float blend_factor[4] = {0.f, 0.f, 0.f, 0.f};
        m_DeviceContext->OMSetBlendState(m_BlendState, blend_factor, 0xffffffff);
        m_DeviceContext->OMSetDepthStencilState(m_DepthStencilState, 0);
        m_DeviceContext->RSSetState(m_RasterizerState);

        m_DeviceContext->PSSetShaderResources(2, 1, (ID3D11ShaderResourceView**)&g_Context->Bitmap.Texture.View);
    }

    void DirectX11Backend::CopyRenderItems(Vector<Layer*>& layers)
    {
        size_t totalItems = 0;
        for (Layer* layer : layers)
            totalItems += layer->RenderItems.Size();

        if (m_InstanceBuffer == nullptr || m_InstanceBufferSize < totalItems)
        {
            if (m_InstanceBuffer) 
            { 
                m_InstanceBuffer->Release();
                m_InstanceBuffer = nullptr;
            }

            m_InstanceBufferSize = totalItems + 100;

            D3D11_BUFFER_DESC desc =
            {
                .ByteWidth = (uint32)m_InstanceBufferSize * (uint32)sizeof(RenderItem),
                .Usage = D3D11_USAGE_DYNAMIC,
                .BindFlags = D3D11_BIND_VERTEX_BUFFER,
                .CPUAccessFlags = D3D11_CPU_ACCESS_WRITE
            };

            HRESULT res = m_Device->CreateBuffer(&desc, nullptr, &m_InstanceBuffer);
            AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to create instance buffer: %08X", res);

            #ifdef _DEBUG
            StringBuilder<> sb;
            sb.AppendF("Instance buffer resized to %zu\n", m_InstanceBufferSize);
            ::OutputDebugStringA(sb.CStr());
            #endif
        }

        D3D11_MAPPED_SUBRESOURCE resource;
        HRESULT res = m_DeviceContext->Map(m_InstanceBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &resource);
        AOI_PANIC(res == S_OK, g_Context->Logger, L"Unable to map instance buffer: %08X", res);

        size_t offset = 0;
        for (Layer* layer : layers)
        {
            const size_t bytes = layer->RenderItems.Size() * sizeof(RenderItem);
            if (bytes > 0)
            {
                memcpy((uint8*)resource.pData + offset, layer->RenderItems.Data(), bytes);
                offset += bytes;
            }
        }
        m_DeviceContext->Unmap(m_InstanceBuffer, 0);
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

    extern void Initialize(Handle hwnd);

    void Initialize(Handle hwnd, ID3D11Device* device, LogFile* logger)
    {
        ScopedContextExclusiveLock lock;
        AOI_ASSERT(g_Context == nullptr && "Context already initialized");

        g_Context = New<Context>();
        g_Context->Logger = logger;
        Initialize(hwnd);

        DirectX11Backend* graphicsApi = New<DirectX11Backend>(g_Context->GeneralAlloc, *g_Context, device);
        g_Context->Backend = graphicsApi;
        g_Context->Bitmap.Texture = g_Context->Backend->CreateTexture(TextureFormat::R8_UNorm, g_Context->Bitmap.Pixels, kBitmapSize, kBitmapSize, 1);
        g_Initialized.store(true, std::memory_order_release);
    }
}