
#define AOI_GUI_INCLUDE_INTERNAL
#include "gui.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <windowsx.h>
#include <wincodec.h>
#include <dwrite_3.h>
#include <wrl/client.h>
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "Windowscodecs.lib")

using Microsoft::WRL::ComPtr;

namespace Aoi::Gui
{
    Allocator g_StateAlloc;
}

namespace Aoi::Gui
{
    HotData G;

    struct ContainerState
    {
        Rect Bounds;
        struct
        {
            Vector2     Offset = { -1.f, -1.f };
            float       TargetOffsetY = 0.f;
            float       LastTimeHeldX, LastTimeHeldY;
            ScrollStyle Style;
        } Scroll;
    };

    struct Glyph
    {
        bool Baked;

        float OffX, OffY;
        int W, H;
        Vector2 UV0, UV1;
        float Advance;
    };

    class WoffLoader;
    struct Font
    {
        IDWriteFontFace* FontFace;
        WoffLoader* WoffLoader;
        Vector<IDWriteFontFace*> FallbackFaces;
        HashMap<Pair<char16, uint32>, Glyph> Glyphs;

        float Ascent, Descent, LineHeight, CapHeight;
        float DesignUnitsPerEm;
    };

    static Glyph& FindOrLoadGlyph(Font& font, char16 sym, float sz);
    static Glyph& FindOrLoadGlyph(Font& font, char16 sym, uint32 sz);
    static Font* ResolveFont(FontHandle hFont);

    static Layer* FindLayerById(size_t id);
    bool Initialize(Handle hwnd);
    void DestroyContextLocked();
    static void InitKeyNames();
    static void ProcessWndMsgs(Context& ctx);
    static void ResetLayer(Layer& layer);
    static void ResetFontAtlas(Context& ctx);
    static void PopulateFontFallbacks(Font& font, FontWeight weight);
    static void UpdateViewportSize(Viewport& viewport);
    static void UpdateViewportScale(Viewport& viewport);
    static void UpdateWheelScroll(size_t id, ContainerState& state, float maxHeight, float maxOffset);
    static void UpdateKeyboardInputs();
    static Vector2 AddGlyphToLayer(Layer& layer, Glyph& glyph, const Vector2& pos, float size, const GlyphParams& params = {});
    static FontHandle LoadWoffFont(Span<const uint8> rawData, FontWeight fallbackWeight);

    Context* g_Context;
    std::atomic<bool> g_Initialized{ false };
    static SRWLOCK g_ContextLock = SRWLOCK_INIT;
    static SRWLOCK g_WndMsgWriteLock = SRWLOCK_INIT;
    static Aoi::String g_KeyToName[256];

    void LockContextShared()      { ::AcquireSRWLockShared(&g_ContextLock); }
    void UnlockContextShared()    { ::ReleaseSRWLockShared(&g_ContextLock); }
    void LockContextExclusive()   { ::AcquireSRWLockExclusive(&g_ContextLock); }
    void UnlockContextExclusive() { ::ReleaseSRWLockExclusive(&g_ContextLock); }

    void SetBackBufferSize(uint32 width, uint32 height)
    {
        ScopedContextSharedLock lock;
        if (g_Context != nullptr)
        {
            const uint64 packed = static_cast<uint64>(width) | (static_cast<uint64>(height) << 32);
            g_Context->BackBufferSizePacked.store(packed, std::memory_order_release);
        }
    }

    void RefreshViewportScale()
    {
        ScopedContextSharedLock lock;
        if (g_Initialized.load(std::memory_order_acquire) && g_Context != nullptr)
            g_Context->ScaleDirty.store(true, std::memory_order_release);
    }

    void BeginFrame()
    {
        if (g_Context == nullptr)
            return;

        {
            Timer& timer = g_Context->Timer;

            int64 totalTicksThisFrame = 0;
            ::QueryPerformanceCounter((LARGE_INTEGER*)&totalTicksThisFrame);

            const int64 deltaTicks = Max<int64>(0, totalTicksThisFrame - timer.TotalTicksLastFrame);
            const float rawDelta = (timer.TicksPerSecond > 0) ? (static_cast<float>(deltaTicks) / static_cast<float>(timer.TicksPerSecond)) : 0.f;
            timer.DeltaTime = Clamp(rawDelta, 0.f, 0.25f);
            timer.Time += timer.DeltaTime;
            timer.TotalTicksLastFrame = totalTicksThisFrame;

            timer.FramerateSecPerFrame[timer.FramerateSecPerFrameIdx] = timer.DeltaTime;
            timer.FramerateSecPerFrameCount = Max(timer.FramerateSecPerFrameCount, ++timer.FramerateSecPerFrameIdx);
            timer.FramerateSecPerFrameIdx %= (int)_countof(timer.FramerateSecPerFrame);

            float accum = 0.f;
            for (int i = 0; i < timer.FramerateSecPerFrameCount; ++i)
                accum += timer.FramerateSecPerFrame[i];
            timer.FramerateSecPerFrameAccum = accum;
        }

        {
            Mouse& mouse = g_Context->Mouse;
            mouse.PrevLmbDown = mouse.LmbDown;
            mouse.LmbPressedThisFrame = false;
            mouse.LmbReleasedThisFrame = false;
            mouse.DeltaPos = mouse.DeltaWheel = Vector2();
            mouse.PrevIcon.store(mouse.Icon, std::memory_order_release);
            mouse.Icon = MouseIcon_Arrow;
            mouse.PrevDownDuration = mouse.DownDuration;
            if (mouse.DownDuration >= 0.f) 
                mouse.DownDuration += g_Context->Timer.DeltaTime;
        }

        {
            Viewport& viewport = g_Context->Viewport;
            UpdateViewportSize(viewport);
        }

        if (g_Context->Bitmap.NeedsReset)
            ResetFontAtlas(*g_Context);

        {
            g_Context->LayerStack.Clear();
            g_Context->CurrentLayer = g_Context->DefaultLayer;

            for (Layer* layer : g_Context->Layers)
                ResetLayer(*layer);
        }

        g_Context->KeysPressedThisFrame.Clear();
        g_Context->CharsPressedThisFrame.Clear();
        for (uint32 vkIdx = 0; vkIdx < 256; ++vkIdx)
            g_Context->KeysData[vkIdx].PressedThisFrame = false;
        ProcessWndMsgs(*g_Context);

        {
            Interaction& inter = g_Context->Interaction;

            inter.ThisFrame.HoveredItem = inter.NextFrame.HoveredItem;
            inter.ThisFrame.HoveredContainer = inter.NextFrame.HoveredContainer;
            inter.ThisFrame.ActiveItemId = inter.NextFrame.ActiveItemId;
            inter.NextFrame.ActiveItemId = kInvalidId;
            inter.ClickedItemId = kInvalidId;

            if (g_Context->Mouse.IsLmbJustPressed())
            {
                inter.ThisFrame.ActiveItemId = inter.ThisFrame.HoveredItem.Id;
                inter.FocusedItemId = inter.ThisFrame.ActiveItemId;
            }

            if (g_Context->Mouse.IsLmbJustReleased())
            {
                if (inter.ThisFrame.ActiveItemId == inter.ThisFrame.HoveredItem.Id)
                    inter.ClickedItemId = inter.ThisFrame.ActiveItemId;
                inter.ThisFrame.ActiveItemId = kInvalidId;
            }

            inter.NextFrame.HoveredItem = {};
            inter.NextFrame.HoveredContainer = {};
        }

        UpdateKeyboardInputs();

        {
            Timer& timer = g_Context->Timer;
            G.Time = timer.Time;
            G.DeltaTime = timer.DeltaTime;
            G.Framerate = (timer.FramerateSecPerFrameAccum > 0.f)
                ? (timer.FramerateSecPerFrameCount / timer.FramerateSecPerFrameAccum)
                : 0.f;

            Interaction& inter = g_Context->Interaction;
            G.ActiveItemId = inter.ThisFrame.ActiveItemId;
            G.HoveredItemId = inter.ThisFrame.HoveredItem.Id;
            G.ClickedItemId = inter.ClickedItemId;
            G.FocusedItemId = inter.FocusedItemId;

            G.MousePos = g_Context->Mouse.Pos;
            G.MouseDeltaPos = g_Context->Mouse.DeltaPos;

            G.ViewportSize = g_Context->Viewport.Size;
            G.ScaleFactor = g_Context->Viewport.ScaleFactor;
        }
    }

    void EndFrame()
    {
        if (g_Context == nullptr)
            return;

        for (Layer* layer : g_Context->Layers)
        {
            AOI_ASSERT(layer->ContainerStack.Empty() && "Begin / End container mismatch!");
            AOI_ASSERT(layer->ClipRectStack.Empty() && "Push / Pop cliprect mismatch!");
            AOI_ASSERT(layer->RotationStack.Empty() && "Begin / End rotation mismatch!");
            AOI_ASSERT(layer->LayoutStack.Empty() && "Begin / End layout mismatch!");
        }

        if (!g_Context->Bitmap.DirtyRect.IsInverted())
        {
            auto& bitmap = g_Context->Bitmap;
            uint8* src = bitmap.Pixels + kBitmapSize * bitmap.DirtyRect.MinY + bitmap.DirtyRect.MinX;
            g_Context->Backend->UpdateTextureRegion(bitmap.Texture, bitmap.DirtyRect, src, kBitmapSize);

            bitmap.DirtyRect.MinX =  bitmap.DirtyRect.MinY = (uint32)-1;
            bitmap.DirtyRect.MaxX =  bitmap.DirtyRect.MaxY = 0;
        }

        g_Context->Backend->Render();
    }

    void DestroyContextLocked()
    {
        if (g_Context == nullptr)
            return;

        g_Initialized.store(false, std::memory_order_release);

        for (auto& p : g_Context->StatePools)                   { Delete(g_StateAlloc, p.Value); }
        for (Layer* layer : g_Context->Layers)                  { Delete(g_Context->GeneralAlloc, layer); }
        for (size_t i = 0; i < g_Context->Fonts.Size(); ++i)    { UnloadFont((FontHandle)i); }
        for (size_t i = 0; i < g_Context->Textures.Size(); ++i) { UnloadImage((TextureHandle)i); }

        g_Context->Layers.ClearFree();
        g_Context->LayerStack.ClearFree();
        g_Context->Fonts.ClearFree();
        g_Context->Textures.ClearFree();
        g_Context->StatePools.ClearFree();
        g_Context->KeysPressedThisFrame.ClearFree();
        g_Context->CharsPressedThisFrame.ClearFree();
        g_Context->GlyphScratch.ClearFree();

        if (g_Context->Backend != nullptr && (g_Context->Bitmap.Texture.Tex != nullptr || g_Context->Bitmap.Texture.View != nullptr))
            g_Context->Backend->DestroyTexture(g_Context->Bitmap.Texture);
        g_Context->Bitmap.Texture = {};
        if (g_Context->Bitmap.Pixels != nullptr)
        {
            Free(g_Context->FontAlloc, g_Context->Bitmap.Pixels);
            g_Context->Bitmap.Pixels = nullptr;
        }

        for (IDWriteFontFamily* family : g_Context->FallbackFamilies)
        {
            if (family != nullptr)
                family->Release();
        }
        g_Context->FallbackFamilies.ClearFree();

        if (g_Context->DWriteFactory != nullptr && g_Context->DWriteFontFileLoader != nullptr)
            g_Context->DWriteFactory->UnregisterFontFileLoader(g_Context->DWriteFontFileLoader);
        if (g_Context->DWriteFontFileLoader != nullptr)
            g_Context->DWriteFontFileLoader->Release();
        if (g_Context->DWriteFactory != nullptr)
            g_Context->DWriteFactory->Release();

        for (int i = 0; i < MouseIcon_COUNT; ++i)
        {
            if (g_Context->Mouse.OwnedTextures[i])
            {
                if (Handle h = g_Context->Mouse.Textures[i].exchange(0, std::memory_order_acq_rel))
                    ::DestroyCursor(reinterpret_cast<HCURSOR>(h));
                g_Context->Mouse.OwnedTextures[i] = false;
            }
        }

        if (g_Context->Backend != nullptr)
            Delete(g_Context->GeneralAlloc, g_Context->Backend);

        #ifdef _DEBUG
        StringBuilder<> sb;
        sb.AppendF("Memory leaks:\nFonts - %zu\nGeneral - %zu\nState pools - %zu\n", 
            g_Context->FontAlloc.TotalAllocated.load(std::memory_order_relaxed),
            g_Context->GeneralAlloc.TotalAllocated.load(std::memory_order_relaxed),
            g_StateAlloc.TotalAllocated.load(std::memory_order_relaxed));
        ::OutputDebugStringA(sb.CStr());
        #endif

        Delete(g_Context);
        g_Context = nullptr;
    }

    void Shutdown()
    {
        ScopedContextExclusiveLock lock;
        DestroyContextLocked();
    }

    bool Initialized()
    {
        return g_Initialized.load(std::memory_order_acquire);
    }

    void SetLogFile(LogFile* logFile)
    {
        AOI_ASSERT(g_Context != nullptr);
        g_Context->Logger = logFile;
    }

    void SetMouseIcon(MouseIcon icon)
    {
        AOI_ASSERT(g_Context != nullptr);
        g_Context->Mouse.Icon = icon;
    }

    Handle GetMouseTexture()
    {
        MouseIcon icon = MouseIcon_Arrow;
        HCURSOR hCustomCursor = nullptr;
        {
            ScopedContextSharedLock lock;
            if (!g_Initialized.load(std::memory_order_acquire) || g_Context == nullptr)
                return (Handle)::LoadCursorW(nullptr, IDC_ARROW);

            icon = g_Context->Mouse.PrevIcon.load(std::memory_order_acquire);

            if (icon == MouseIcon_Default)
                return (Handle)::GetCursor();

            if (icon == MouseIcon_None)
                return 0;

            if (icon >= 0 && icon < MouseIcon_COUNT)
                hCustomCursor = (HCURSOR)g_Context->Mouse.Textures[icon].load(std::memory_order_acquire);
        }

        if (hCustomCursor != nullptr)
            return (Handle)hCustomCursor;

        LPTSTR winIcon = IDC_ARROW;
        switch (icon)
        {
            case MouseIcon_Arrow:        winIcon = IDC_ARROW; break;
            case MouseIcon_TextInput:    winIcon = IDC_IBEAM; break;
            case MouseIcon_ResizeAll:    winIcon = IDC_SIZEALL; break;
            case MouseIcon_ResizeEW:     winIcon = IDC_SIZEWE; break;
            case MouseIcon_ResizeNS:     winIcon = IDC_SIZENS; break;
            case MouseIcon_ResizeNESW:   winIcon = IDC_SIZENESW; break;
            case MouseIcon_ResizeNWSE:   winIcon = IDC_SIZENWSE; break;
            case MouseIcon_Hand:         winIcon = IDC_HAND; break;
            case MouseIcon_Wait:         winIcon = IDC_WAIT; break;
            case MouseIcon_Progress:     winIcon = IDC_APPSTARTING; break;
            case MouseIcon_NotAllowed:   winIcon = IDC_NO; break;
        }
        return (Handle)::LoadCursorW(nullptr, winIcon);
    }

    bool IsLmbReleased()
    {
        AOI_ASSERT(g_Context != nullptr);
        return !g_Context->Mouse.LmbDown;
    }

    bool IsLmbJustReleased()
    {
        AOI_ASSERT(g_Context != nullptr);
        return g_Context->Mouse.IsLmbJustReleased();
    }

    bool IsLmbJustPressed()
    {
        AOI_ASSERT(g_Context != nullptr);
        return g_Context->Mouse.IsLmbJustPressed();
    }

    bool IsLmbPressed()
    {
        AOI_ASSERT(g_Context != nullptr);
        return g_Context->Mouse.LmbDown;
    }

    static HCURSOR LoadCursorFromCurResource(HMODULE hModule, int resId)
    {
        HRSRC resInfo = ::FindResourceW(hModule, MAKEINTRESOURCEW(resId), L"CURDATA");
        if (resInfo == nullptr)
            return nullptr;

        HGLOBAL resMem = ::LoadResource(hModule, resInfo);
        if (resMem == nullptr)
            return nullptr;

        const uint8* data = static_cast<const uint8*>(::LockResource(resMem));
        const DWORD totalSize = ::SizeofResource(hModule, resInfo);
        if (data == nullptr || totalSize < 6)
            return nullptr;

        const uint16 type = static_cast<uint16>(data[2] | (data[3] << 8));
        const uint16 count = static_cast<uint16>(data[4] | (data[5] << 8));
        if (type != 2 || count == 0 || static_cast<size_t>(6 + count * 16) > totalSize)
            return nullptr;

        const int targetSize = Max(16, ::GetSystemMetrics(SM_CXCURSOR));
        int bestIdx = -1;
        int bestScore = INT_MAX;

        for (uint16 i = 0; i < count; ++i)
        {
            const uint8* e = data + 6 + i * 16;
            const int w = (e[0] == 0) ? 256 : static_cast<int>(e[0]);
            const int h = (e[1] == 0) ? 256 : static_cast<int>(e[1]);
            const uint32 bytesInRes = static_cast<uint32>(e[8]) | (static_cast<uint32>(e[9]) << 8) |
                                      (static_cast<uint32>(e[10]) << 16) | (static_cast<uint32>(e[11]) << 24);
            const uint32 imgOff = static_cast<uint32>(e[12]) | (static_cast<uint32>(e[13]) << 8) |
                                  (static_cast<uint32>(e[14]) << 16) | (static_cast<uint32>(e[15]) << 24);
            if (bytesInRes == 0 || imgOff > totalSize || bytesInRes > totalSize - imgOff)
                continue;

            const int diff = Abs(w - targetSize) + Abs(h - targetSize);
            // Slightly prefer larger over smaller on exact tie for crisp downscaling.
            const int score = diff * 2 + ((w < targetSize) ? 1 : 0);
            if (score < bestScore)
            {
                bestScore = score;
                bestIdx = static_cast<int>(i);
            }
        }

        if (bestIdx < 0)
            return nullptr;

        const uint8* e = data + 6 + bestIdx * 16;
        const int w = (e[0] == 0) ? 256 : static_cast<int>(e[0]);
        const int h = (e[1] == 0) ? 256 : static_cast<int>(e[1]);
        const uint16 hotX = static_cast<uint16>(e[4] | (e[5] << 8));
        const uint16 hotY = static_cast<uint16>(e[6] | (e[7] << 8));
        const uint32 bytesInRes = static_cast<uint32>(e[8]) | (static_cast<uint32>(e[9]) << 8) |
                                  (static_cast<uint32>(e[10]) << 16) | (static_cast<uint32>(e[11]) << 24);
        const uint32 imgOff = static_cast<uint32>(e[12]) | (static_cast<uint32>(e[13]) << 8) |
                              (static_cast<uint32>(e[14]) << 16) | (static_cast<uint32>(e[15]) << 24);

        Vector<uint8> buf(g_Context->GeneralAlloc);
        buf.Resize(static_cast<size_t>(bytesInRes) + 4);
        buf[0] = static_cast<uint8>(hotX & 0xFF);
        buf[1] = static_cast<uint8>(hotX >> 8);
        buf[2] = static_cast<uint8>(hotY & 0xFF);
        buf[3] = static_cast<uint8>(hotY >> 8);
        memcpy(buf.Data() + 4, data + imgOff, bytesInRes);

        return reinterpret_cast<HCURSOR>(::CreateIconFromResourceEx(
            buf.Data(), static_cast<DWORD>(buf.Size()), FALSE, 0x00030000, w, h, LR_DEFAULTCOLOR));
    }

    void SetMouseTexture(MouseIcon icon, Handle tex)
    {
        AOI_ASSERT(g_Context != nullptr);
        if (icon < 0 || icon >= MouseIcon_COUNT)
            return;
        if (g_Context->Mouse.OwnedTextures[icon])
        {
            if (Handle prev = g_Context->Mouse.Textures[icon].exchange(tex, std::memory_order_acq_rel))
                ::DestroyCursor(reinterpret_cast<HCURSOR>(prev));
            g_Context->Mouse.OwnedTextures[icon] = false;
        }
        else
        {
            g_Context->Mouse.Textures[icon].store(tex, std::memory_order_release);
        }
    }

    void SetMouseTextureFromRes(MouseIcon icon, Handle hModule, int res)
    {
        AOI_ASSERT(g_Context != nullptr);
        if (icon < 0 || icon >= MouseIcon_COUNT)
            return;

        HCURSOR cur = LoadCursorFromCurResource(reinterpret_cast<HMODULE>(hModule), res);
        bool owned = (cur != nullptr);
        if (cur == nullptr)
            cur = ::LoadCursorW(reinterpret_cast<HMODULE>(hModule), MAKEINTRESOURCEW(res));

        const Handle prev = g_Context->Mouse.Textures[icon].exchange(reinterpret_cast<Handle>(cur), std::memory_order_acq_rel);
        if (g_Context->Mouse.OwnedTextures[icon] && prev != 0)
            ::DestroyCursor(reinterpret_cast<HCURSOR>(prev));
        g_Context->Mouse.OwnedTextures[icon] = owned;
    }

    //

    long HandleWndMsg(void* hwnd, uint32 msg, uintptr wParam, uint64 lParam)
    {
        ScopedContextSharedLock lock;
        if (!g_Initialized.load(std::memory_order_acquire) || g_Context == nullptr)
            return 0;

        const HWND targetHwnd = (HWND)g_Context->Viewport.Hwnd;
        const bool sameWindow = (targetHwnd == nullptr) || (hwnd == nullptr) || ((HWND)hwnd == targetHwnd) ||
                                (::GetAncestor((HWND)hwnd, GA_ROOT) == targetHwnd);
        if (!sameWindow && msg != WM_ACTIVATEAPP && msg != WM_DISPLAYCHANGE)
            return 0;

        WndMsg newMsg
        {
            .Hwnd = (HWND)hwnd,
            .Msg = msg,
            .WParam = wParam,
            .LParam = lParam
        };
        
        switch (msg)
        {
            case WM_MOUSEMOVE:
            case WM_LBUTTONDOWN:
            case WM_LBUTTONDBLCLK:
            case WM_LBUTTONUP:
            case WM_MOUSEWHEEL:
            case WM_MOUSEHWHEEL:
            case WM_KEYDOWN:
            case WM_KEYUP:
            case WM_SYSKEYDOWN:
            case WM_SYSKEYUP:
            case WM_CHAR:
            case WM_KILLFOCUS:
            case WM_CAPTURECHANGED:
            case WM_ACTIVATEAPP:
            case WM_DISPLAYCHANGE:
#ifdef WM_DPICHANGED
            case WM_DPICHANGED:
#endif
            {
                ::AcquireSRWLockExclusive(&g_WndMsgWriteLock);
                g_Context->WndMsgQueue.Write(newMsg);
                ::ReleaseSRWLockExclusive(&g_WndMsgWriteLock);
                break;
            }
        }

        return 0;
    }

    // Layer

    void CreateLayer(WStringView name, int zOrder)
    {
        AOI_ASSERT(g_Context != nullptr);

        size_t id = Hash(name);

        for (Layer* layer : g_Context->Layers)
        {
            AOI_ASSERT(layer->Id != id && "Layer name already occupied");
            AOI_ASSERT(layer->ZOrder != zOrder && "Layer zorder already occupied");
        }

        Layer* newLayer = New<Layer>(g_Context->GeneralAlloc);
        newLayer->Id = id;
        newLayer->ZOrder = zOrder;
        ResetLayer(*newLayer);

        // Keep layers sorted by ZOrder on insertion so EndFrame does not need to sort every frame.
        size_t insertIdx = 0;
        while (insertIdx < g_Context->Layers.Size() && g_Context->Layers[insertIdx]->ZOrder < zOrder)
            ++insertIdx;
        g_Context->Layers.Insert(insertIdx, newLayer);

        if (g_Context->CurrentLayer == nullptr)
            g_Context->CurrentLayer = newLayer;
    }

    void SwitchLayer(WStringView name)
    {
        AOI_ASSERT(g_Context != nullptr);

        size_t id = Hash(name);
        Layer* layer = FindLayerById(id);

        AOI_ASSERT(layer != nullptr && "Layer not found");

        g_Context->LayerStack.PushBack(g_Context->CurrentLayer);
        g_Context->CurrentLayer = layer;
    }

    void RestoreLayer()
    {
        AOI_ASSERT(!g_Context->LayerStack.Empty() && "Layer stack empty");

        g_Context->CurrentLayer = g_Context->LayerStack.Last();
        g_Context->LayerStack.PopBack();
    }

    static Layer& GetCurrentLayer()
    {
        AOI_ASSERT(g_Context != nullptr);
        return *g_Context->CurrentLayer;
    }

    static void AddRenderItemToLayer(Layer& layer, RenderItem& item, const RenderItemRes& resources = {})
    {
        layer.RenderItems.PushBack(item);

        RenderBatch newBatch{};

        if (!layer.RenderBatches.Empty())
        {
            const RenderBatch& prevBatch = layer.RenderBatches.Last();

            newBatch = prevBatch;
            newBatch.ActionMask = RenderBatchAction_None;
            newBatch.InstancesNum = 0;
        }

        if (resources.Image != nullptr && resources.Image != newBatch.Texture)
        {
            newBatch.Texture = resources.Image;
            newBatch.ActionMask |= RenderBatchAction_SetTexture;
        }

        if (newBatch.ClipRect != layer.CurrentClipRect)
        {
            newBatch.ClipRect = layer.CurrentClipRect;
            newBatch.ActionMask |= RenderBatchAction_SetClipRect;
        }

        if (newBatch.ActionMask != RenderBatchAction_None)
            layer.RenderBatches.PushBack(newBatch);

        layer.RenderBatches.Last().InstancesNum++;
    }

    void DrawRect(const Vector2& a, const Vector2& b, const RectParams& params)
    {
        Layer& currentLayer = GetCurrentLayer();

        const bool colorsTransparent = params.FillColor.IsTransparent() && params.BorderColor.IsTransparent();
        if (colorsTransparent || IsDrawingSkipped())
            return;

        Vector4 r = params.Rounding; 
        Vector2 size = { Abs(b.X - a.X), Abs(b.Y - a.Y) };

        float scale = 1.0f;
        auto checkSide = [&](float r1, float r2, float sideLen) { if (sideLen > 0.001f && (r1 + r2) > sideLen) scale = Min(scale, sideLen / (r1 + r2)); };
        checkSide(r.X, r.Y, size.X);
        checkSide(r.W, r.Z, size.X);
        checkSide(r.X, r.W, size.Y);
        checkSide(r.Y, r.Z, size.Y);
        if (scale < 1.0f)
        {
            r.X *= scale;
            r.Y *= scale;
            r.Z *= scale;
            r.W *= scale;
        }

        RenderItem item{};
        item.Color1 = params.FillColor;
        item.Color2 = params.BorderColor;
        item.Type = RenderItemType::Rect;
        item.Sin = currentLayer.CurrentRotation.Sin;
        item.Cos = currentLayer.CurrentRotation.Cos;
        item.Rect.Min = a;
        item.Rect.Max = b;
        item.Rect.R = r;
        item.Rect.BorderTh = params.BorderTh;

        AddRenderItemToLayer(currentLayer, item);
    }

    void DrawEllipse(const Vector2& c, const Vector2& r, const EllipseParams& params)
    {
        Layer& currentLayer = GetCurrentLayer();

        const bool colorsTransparent = params.FillColor.IsTransparent() && params.BorderColor.IsTransparent();
        if (colorsTransparent || IsDrawingSkipped())
            return;

        RenderItem item{};
        item.Type = RenderItemType::Ellipse;
        item.Color1 = params.FillColor;
        item.Color2 = params.BorderColor;
        item.Sin = currentLayer.CurrentRotation.Sin;
        item.Cos = currentLayer.CurrentRotation.Cos;
        item.Ellipse.Center = c;
        item.Ellipse.R = r;
        item.Ellipse.BorderTh = params.BorderTh;

        AddRenderItemToLayer(currentLayer, item);
    }

    void DrawCircle(const Vector2& c, float r, const CircleParams& params)
    {
        DrawEllipse(c, Vector2(r, r), params);
    }

    void DrawTriangle(const Vector2& a, const Vector2& b, const Vector2& c, const TriangleParams& params)
    {
        Layer& currentLayer = GetCurrentLayer();

        const bool colorsTransparent = params.FillColor.IsTransparent() && params.BorderColor.IsTransparent();
        if (colorsTransparent || IsDrawingSkipped())
            return;

        RenderItem item{};
        item.Type = RenderItemType::Triangle;
        item.Color1 = params.FillColor;
        item.Color2 = params.BorderColor;
        item.Sin = currentLayer.CurrentRotation.Sin;
        item.Cos = currentLayer.CurrentRotation.Cos;
        item.Triangle.A = a;
        item.Triangle.B = b;
        item.Triangle.C = c;
        item.Triangle.BorderTh = params.BorderTh;

        AddRenderItemToLayer(currentLayer, item);
    }

    void DrawLine(Vector2 a, Vector2 b, const LineParams& params)
    {
        Layer& currentLayer = GetCurrentLayer();

        if (params.Th <= 0.f || IsDrawingSkipped())
            return;

        a.X = Floor(a.X) + 0.5f;
        a.Y = Floor(a.Y) + 0.5f;
        b.X = Floor(b.X) + 0.5f;
        b.Y = Floor(b.Y) + 0.5f;

        RenderItem item{};
        item.Type = RenderItemType::Line;
        item.Color1 = params.FillColor;
        item.Sin = currentLayer.CurrentRotation.Sin;
        item.Cos = currentLayer.CurrentRotation.Cos;
        item.Line.A = a;
        item.Line.B = b;
        item.Line.Th = params.Th;

        AddRenderItemToLayer(currentLayer, item);
    }

    void DrawImage(TextureHandle hImage, const Vector2& a, const Vector2& b, const ImageParams& params)
    {
        Layer& currentLayer = GetCurrentLayer();

        const size_t idx = (size_t)hImage;
        if (idx >= g_Context->Textures.Size())
            return;

        Texture2D image = g_Context->Textures[idx];

        if (image.View == nullptr || a.X >= b.X || a.Y >= b.Y || IsDrawingSkipped())
            return;

        RenderItem item{};
        item.Type = RenderItemType::Image;
        item.Sin = currentLayer.CurrentRotation.Sin;
        item.Cos = currentLayer.CurrentRotation.Cos;
        item.Color1 = params.BgColor;
        item.Image.A = a;
        item.Image.B = b;
        item.Image.UVmin = params.UVmin;
        item.Image.UVmax = params.UVmax;
        item.Image.R = params.R;

        AddRenderItemToLayer(currentLayer, item, {.Image = image.View});
    }

    static Vector2 AddGlyphToLayer(Layer& layer, Glyph& glyph, const Vector2& pos, float size, const GlyphParams& params)
    {
        Vector2 tl; tl.X = pos.X + glyph.OffX;
                    tl.Y = pos.Y + glyph.OffY;
        Vector2 br; br.X = tl.X + (float)glyph.W;
                    br.Y = tl.Y + (float)glyph.H;

        RenderItem item{};
        item.Type = RenderItemType::Glyph;
        item.Sin = layer.CurrentRotation.Sin;
        item.Cos = layer.CurrentRotation.Cos;
        item.Color1 = params.Color;
        item.Glyph.A = Round(tl);
        item.Glyph.B = Round(br);
        item.Glyph.UVmin = glyph.UV0;
        item.Glyph.UVmax = glyph.UV1;

        AddRenderItemToLayer(layer, item);

        Vector2 resultPos = pos;
        resultPos.X += Round(glyph.Advance * params.Spacing);
        return resultPos;
    }

    void DrawString(FontHandle hFont, WStringView text, const Vector2& pos, float size, const TextParams& params)
    {
        Layer& currentLayer = GetCurrentLayer();

        if (size < 1.f || IsDrawingSkipped())
            return;

        Font* fontPtr = ResolveFont(hFont);
        if (fontPtr == nullptr)
            return;
        Font& font = *fontPtr;

        Vector2 glyphPos = Round(pos);
        size_t len = text.Length();
        for (size_t i = 0; i < len; ++i)
        {
            char16 wc = text[i];

            if (wc == '\n')
            {
                glyphPos = Round(Vector2(pos.X, glyphPos.Y + font.LineHeight * size));
                continue;
            }

            Glyph& glyph = FindOrLoadGlyph(font, wc, size);
            glyphPos = AddGlyphToLayer(currentLayer, glyph, glyphPos, size, params);

            /*if (i + 1 < len)
                glyphPos.X += GetKerning(font, wc, text[i + 1]) * size;*/
        }
    }

    struct StringEditState { size_t CursorPos; float BlinkAnim; };

    bool StringEdit(size_t id, FontHandle hFont, wchar_t* buf, size_t bufSize, float fontH, const Rect& bounds, const StringEditParams& params)
    {
        AOI_ASSERT(g_Context != nullptr);

        if (fontH < 1.f || buf == nullptr || bufSize == 0)
            return false;

        fontH = Round(fontH);

        size_t len = wcsnlen(buf, bufSize - 1);
        buf[len] = L'\0';
        const Vector2 textSize = CalcTextSize(hFont, WStringView(buf, len), fontH);

        Rect area;
        area.Min = bounds.Min;
        area.Max = area.Min + Max(bounds.GetSize(), textSize);
        
        StringEditState& state = GetState<StringEditState>(id);

        auto res = Interact(id, area);
        bool clicked = res.Pressed;
        bool focused = res.Focused;

        Vector2 textPos;
        textPos.X = Round(bounds.Min.X);
        textPos.Y = Round(bounds.Min.Y + (area.GetHeight() - textSize.Y) / 2.f);

        if (buf[0] == '\0' && !params.Hint.Empty())
            DrawString(hFont, params.Hint, textPos, fontH, {.Color = params.HintColor});

        state.CursorPos = Min(state.CursorPos, len);
        const Vector2 mousePos = GetMousePos();
        if (clicked)
            state.CursorPos = (mousePos.X <= textPos.X) ? 0 : len;

        Font* fontPtr = ResolveFont(hFont);
        if (fontPtr == nullptr)
            return false;
        Font& font = *fontPtr;
        float caretVisualX = textPos.X;
        bool changed = false;

        if (focused)
        {
            state.BlinkAnim += GetDeltaTime();

            if (IsKeyDownRepeat(VK_DELETE) && state.CursorPos < len)
            {
                wmemmove(&buf[state.CursorPos], &buf[state.CursorPos + 1], len - state.CursorPos);
                state.BlinkAnim = 0;
                --len;
                changed = true;
            }

            if (IsKeyDownRepeat(VK_BACK) && state.CursorPos > 0)
            {
                wmemmove(&buf[state.CursorPos - 1], &buf[state.CursorPos], len - state.CursorPos + 1);
                state.CursorPos--;
                state.BlinkAnim = 0;
                --len;
                changed = true;
            }

            if (IsKeyDownRepeat(VK_LEFT) && state.CursorPos > 0)
            {
                state.CursorPos--;
                state.BlinkAnim = 0;
            }

            if (IsKeyDownRepeat(VK_RIGHT) && state.CursorPos < len)
            {
                state.BlinkAnim = 0;
                state.CursorPos++;
            }

            const size_t extraSpace = (len + 1 < bufSize) ? (bufSize - len - 1) : 0;
            for (size_t i = 0; i < g_Context->CharsPressedThisFrame.Size() && i < extraSpace; ++i)
            {
                wmemmove(&buf[state.CursorPos + 1], &buf[state.CursorPos], len - state.CursorPos + 1);
                buf[state.CursorPos++] = g_Context->CharsPressedThisFrame[i];
                state.BlinkAnim = 0;
                len++;
                changed = true;
            }
        }

        for (size_t i = 0; i <= len; ++i)
        {
            if (i == state.CursorPos)
                caretVisualX = textPos.X;

            if (i < len)
            {
                char16 sym = buf[i];
                Glyph& glyph = FindOrLoadGlyph(font, sym, fontH);
                float charWidth = glyph.Advance;

                if (clicked && mousePos.X >= textPos.X && mousePos.X < (textPos.X + charWidth))
                {
                    state.CursorPos = i + 1;
                    state.BlinkAnim = 0;

                    if (mousePos.X < (textPos.X + charWidth * 0.5f))
                    {
                        state.CursorPos = i;
                        caretVisualX = textPos.X;
                    }
                }

                if (!IsDrawingSkipped())
                    textPos = AddGlyphToLayer(GetCurrentLayer(), glyph, textPos, fontH, {.Color = params.TextColor});
                else
                    textPos.X += Round(glyph.Advance);
            }
        }

        if (focused)
        {
            if (bool cursorVisible = Mod(state.BlinkAnim, 1.20f) <= 0.80f)
            {
                Vector2 a{caretVisualX, textPos.Y};
                Vector2 b{caretVisualX, textPos.Y + textSize.Y};

                DrawLine(a, b, {.FillColor = params.CaretColor});
            }
        }

        return changed;
    }

    // Skip

    void PushSkipDrawing()
    {
        AOI_ASSERT(g_Context != nullptr);
        g_Context->CurrentLayer->SkipCounter++;
    }

    void PopSkipDrawing(uint32 count)
    {
        AOI_ASSERT(g_Context != nullptr);
        int& counter = g_Context->CurrentLayer->SkipCounter;
        AOI_ASSERT(counter >= (int)count && "Begin / End skip mismatch");
        counter = Max(0, counter - (int)count);
    }

    bool IsDrawingSkipped()
    {
        Layer& currentLayer = GetCurrentLayer();
        return currentLayer.SkipCounter > 0 || currentLayer.CurrentClipRect.IsInverted();
    }

    void BeginRotation(float angleRad)
    {
        Layer& currentLayer = GetCurrentLayer();
        Rotation& currentRotation = currentLayer.CurrentRotation;

        currentLayer.RotationStack.PushBack(currentRotation);

        currentRotation.Angle += angleRad;
        currentRotation.Sin = Sin(currentRotation.Angle);
        currentRotation.Cos = Cos(currentRotation.Angle);
    }

    void EndRotation()
    {
        Layer& currentLayer = GetCurrentLayer();

        AOI_ASSERT(!currentLayer.RotationStack.Empty() && "Begin / End rotation mismatch!");
        currentLayer.CurrentRotation = currentLayer.RotationStack.Last();
        currentLayer.RotationStack.PopBack();
    }

    void PushClipRect(const Rect& clipRect)
    {
        Layer& currentLayer = GetCurrentLayer();

        currentLayer.ClipRectStack.PushBack(currentLayer.CurrentClipRect); 
        currentLayer.CurrentClipRect = currentLayer.CurrentClipRect.Intersect(clipRect); 
    }

    void PopClipRect()
    {
        Layer& currentLayer = GetCurrentLayer();

        AOI_ASSERT(!currentLayer.ClipRectStack.Empty()); 
        currentLayer.CurrentClipRect = currentLayer.ClipRectStack.Last(); 
        currentLayer.ClipRectStack.PopBack();
    }

    static void BeginLayout(float spacing, LayoutType type)
    {
        Layer& layer = GetCurrentLayer();
        Layout& currentLayout = layer.CurrentLayout;

        layer.LayoutStack.PushBack(currentLayout);
        currentLayout.Bounds = Rect(currentLayout.CursorPos, currentLayout.CursorPos);
        currentLayout.Type = type;
        currentLayout.Spacing = spacing;
    }

    static void EndLayout(LayoutType type)
    {
        Layer& currentLayer = GetCurrentLayer();
        Layout& currentLayout = currentLayer.CurrentLayout;

        AOI_ASSERT(currentLayout.Type == type);
        AOI_ASSERT(!currentLayer.LayoutStack.Empty() && "Begin / End layout mismatch!");

        const Vector2 size = currentLayout.Bounds.GetSize();

        currentLayout = currentLayer.LayoutStack.Last();
        PlaceItem(size);
        currentLayer.LayoutStack.PopBack();
    }

    void BeginVertical(float spacing)
    {
        BeginLayout(spacing, LayoutType::Vertical);
    }

    void EndVertical()
    {
        EndLayout(LayoutType::Vertical);
    }

    void BeginHorizontal(float spacing)
    {
        BeginLayout(spacing, LayoutType::Horizontal);
    }

    void EndHorizontal()
    {
        EndLayout(LayoutType::Horizontal);
    }

    void PlaceItem(const Vector2& size)
    {
        Layout& currentLayout = GetCurrentLayer().CurrentLayout;

        Rect itemBounds;
        itemBounds.Min = currentLayout.CursorPos;
        itemBounds.Max = itemBounds.Min + size;
        currentLayout.Bounds.Add(itemBounds);

        Space(currentLayout.Spacing + (currentLayout.IsHorizontal() ? size.X : size.Y));
    }

    void Space(float pixels)
    {
        Layout& currentLayout = GetCurrentLayer().CurrentLayout;

        if (currentLayout.IsHorizontal()) { currentLayout.CursorPos.X += pixels; }
        if (currentLayout.IsVertical())   { currentLayout.CursorPos.Y += pixels; }
    }

    Vector2 GetCursorPos()
    {
        return GetCurrentLayer().CurrentLayout.CursorPos;
    }

    void SetCursorPos(const Vector2& pos)
    {
        Layout& layout = GetCurrentLayer().CurrentLayout;
        AOI_ASSERT(layout.IsRoot() && "SetCursorPos must be used in root layers");
        layout.CursorPos = pos;
    }

    void VerticalLine(float th, const Color& color, float size)
    {
        if (size <= 0.f) 
            size = GetContentRegionAvail().Y + size;

        Rect bounds;
        bounds.Min = GetCursorPos();
        bounds.Max = bounds.Min + Vector2(th, size);

        PlaceItem(bounds.GetSize());
        if (IsItemVisible(bounds))
            DrawRect(bounds.Min, bounds.Max, {.FillColor = color});
    }

    void HorizontalLine(float th, const Color& color, float size)
    {
        if (size <= 0.f) 
            size = GetContentRegionAvail().X + size;

        Rect bounds;
        bounds.Min = GetCursorPos();
        bounds.Max = bounds.Min + Vector2(size, th);

        PlaceItem(bounds.GetSize());
        if (IsItemVisible(bounds))
            DrawRect(bounds.Min, bounds.Max, { .FillColor = color });
    }

    Rect GetLayoutBounds()
    {
        return g_Context->CurrentLayer->CurrentLayout.Bounds;
    }

    float GetLayoutSpacing()
    {
        return g_Context->CurrentLayer->CurrentLayout.Spacing;
    }

    void ResetCursor()
    {
        Layout& currentLayout = GetCurrentLayer().CurrentLayout;
        currentLayout.CursorPos = currentLayout.Bounds.Min;
    }

    bool IsItemVisible(const Rect& bounds)
    {
        Layer& currentLayer = GetCurrentLayer();
        return !IsDrawingSkipped() && currentLayer.CurrentClipRect.Intersects(bounds);
    }

    void BeginContainer(size_t id, const ContainerParams& params)
    {
        Layer& currentLayer = GetCurrentLayer();
        Container& currentContainer = currentLayer.CurrentContainer;

        // Calculate bounds
        Vector2 cursorPos = GetCursorPos();
        Vector2 spaceLeft = currentContainer.Bounds.Max - cursorPos;

        Vector2 size{params.W, params.H};
        if (size.X <= 0.f) size.X = spaceLeft.X + size.X;
        if (size.Y <= 0.f) size.Y = spaceLeft.Y + size.Y;

        uint32 flags = ContainerFlag_None;
        if (params.Clip)            { flags |= ContainerFlag_Clip; }
        if (params.ScrollX)         { flags |= ContainerFlag_ScrollX; }
        if (params.ScrollY)         { flags |= ContainerFlag_ScrollY; }
        if (params.ScrollVisible)   { flags |= ContainerFlag_ScrollVisible; }
        if (params.FitX)            { flags |= ContainerFlag_FitX; flags &= ~ContainerFlag_ScrollX; }
        if (params.FitY)            { flags |= ContainerFlag_FitY; flags &= ~ContainerFlag_ScrollY; }

        Rect bounds = Rect(cursorPos, cursorPos + size);

        Vector2 layoutPos = cursorPos;

        const size_t prevScrollId = currentLayer.CurrentScrollId;
        bool subtractedScrollX = false;
        bool subtractedScrollY = false;

        if (flags > ContainerFlag_Clip)
        {
            AOI_ASSERT(id > 0);
            auto& state = GetState<ContainerState>(id);
            state.Scroll.Style = params.Style;

            if (flags & ContainerFlag_FitX)
                bounds.Max.X = bounds.Min.X + state.Bounds.GetSize().X;
            if (flags & ContainerFlag_FitY)
                bounds.Max.Y = bounds.Min.Y + state.Bounds.GetSize().Y;

            auto& scroll = state.Scroll;
            if ((flags & ContainerFlag_ScrollY) != 0 && scroll.Offset.Y >= 0.f)
            {
                currentLayer.CurrentScrollId = id; 

                Vector2 mousePos = g_Context->Mouse.Pos;
                if (currentLayer.CurrentClipRect.Contains(mousePos) && bounds.Contains(mousePos))
                {
                    auto& hoveredCont = g_Context->Interaction.NextFrame.HoveredContainer;

                    if (currentLayer.ZOrder >= hoveredCont.ZOrder)
                    {
                        hoveredCont.Id = id;
                        hoveredCont.ZOrder = currentLayer.ZOrder;
                    }
                }

                bounds.Max.X -= params.Style.TrackWidth;
                subtractedScrollY = true;
                layoutPos.Y -= Floor(scroll.Offset.Y);
            }

            if ((flags & ContainerFlag_ScrollX) != 0 && scroll.Offset.X >= 0.f)
            {
                currentLayer.CurrentScrollId = id; 

                bounds.Max.Y -= params.Style.TrackWidth;
                subtractedScrollX = true;
                layoutPos.X -= Floor(scroll.Offset.X);
            }
        }

        currentLayer.LayoutStack.PushBack(currentLayer.CurrentLayout);

        Layout& currentLayout = currentLayer.CurrentLayout;
        currentLayout.CursorPos = layoutPos;
        currentLayout.Bounds = Rect(layoutPos, layoutPos);
        currentLayout.Spacing = 0.f;
        currentLayout.Type = LayoutType::Container;

        currentLayer.ContainerStack.PushBack(currentContainer);
        currentContainer.Bounds = bounds;
        currentContainer.Id = id;
        currentContainer.PrevScrollId = prevScrollId;
        currentContainer.Flags = flags;
        currentContainer.SubtractedScrollX = subtractedScrollX;
        currentContainer.SubtractedScrollY = subtractedScrollY;

        if ((flags & ContainerFlag_Clip))
            PushClipRect(bounds);
    }

    Vector2 GetContentRegionAvail()
    {
        Layer& layer = *g_Context->CurrentLayer;
        return layer.CurrentContainer.Bounds.Max - layer.CurrentLayout.CursorPos;
    }

    void ScrollYTo(float posY)
    {
        size_t id = g_Context->CurrentLayer->CurrentScrollId;
        if (id == kInvalidId)
            return;

        ContainerState& state = GetState<ContainerState>(id);

        float minY = state.Bounds.Min.Y;
        float maxY = state.Bounds.Max.Y;

        if (posY >= minY && posY <= maxY)
            state.Scroll.TargetOffsetY = posY - minY;
    }

    void EndContainer()
    {
        Layer& currentLayer = GetCurrentLayer();
        Layout& currentLayout = currentLayer.CurrentLayout;
        Container& currentContainer = currentLayer.CurrentContainer;

        AOI_ASSERT(currentLayout.Type == LayoutType::Container);

        ContainerState* state = nullptr;
        if (currentContainer.RequiresState())
            state = &GetState<ContainerState>(currentContainer.Id);

        if (state)
            state->Bounds = currentLayout.Bounds;

        Rect contentBounds = currentLayout.Bounds;
        float maxHeight = currentContainer.Bounds.GetSize().Y;
        float maxWidth = currentContainer.Bounds.GetSize().X;
        float height = contentBounds.GetSize().Y;
        float width = contentBounds.GetSize().X;
        bool yScrollVisible = currentContainer.ScrollY() && (height > maxHeight || currentContainer.ScrollVisible());
        bool xScrollVisible = currentContainer.ScrollX() && (width > maxWidth || currentContainer.ScrollVisible());
        Vector2 realSize = currentContainer.Bounds.GetSize();
        if (currentContainer.SubtractedScrollY && state != nullptr)
            realSize.X += state->Scroll.Style.TrackWidth;
        if (currentContainer.SubtractedScrollX && state != nullptr)
            realSize.Y += state->Scroll.Style.TrackWidth;

        currentLayout = currentLayer.LayoutStack.Last();
        currentLayer.LayoutStack.PopBack();
        PlaceItem(realSize);

        if ((currentContainer.Flags & ContainerFlag_Clip))
            PopClipRect();

        // Scroll
        if (currentContainer.ScrollX() || currentContainer.ScrollY())
        {
            auto& scroll = state->Scroll;

            const size_t internalId = Hash(&currentContainer.Id, sizeof(currentContainer.Id), 0x9E3779B97F4A7C15ULL);

            float trackWidth = Max(3.f, state->Scroll.Style.TrackWidth);
            float padding = Max(0.f, Min(state->Scroll.Style.ThumbPadding, (trackWidth - 1.f) / 2.f));
            float thumbWidth = trackWidth - padding * 2.f;

            // ScrollY
            if (currentLayer.CurrentContainer.ScrollY())
            {
                if (yScrollVisible && maxHeight > 0.f)
                {
                    height = Max(height, maxHeight);

                    bool firstFrameVisible = scroll.Offset.Y < 0.f;
                    const float maxOffsetY = Max(0.f, height - maxHeight);
                    scroll.Offset.Y = Clamp(scroll.Offset.Y, 0.f, maxOffsetY);

                    Rect trackBounds;
                    trackBounds.Min = currentLayer.CurrentContainer.Bounds.GetTR();
                    trackBounds.Max = currentLayer.CurrentContainer.Bounds.GetBR() + Vector2(trackWidth, 0.f);
                    const float trackH = trackBounds.GetSize().Y;
                    const float usableTrackH = Max(0.f, trackH - padding * 2.f);

                    if (usableTrackH > 0.f && height > 0.f)
                    {
                        const float minThumbH = Min(usableTrackH, 20_px);
                        const float thumbH = Clamp(maxHeight / height * usableTrackH, minThumbH, usableTrackH);
                        const float travelH = Max(0.f, usableTrackH - thumbH);
                        const float normY = (maxOffsetY > 0.f) ? (scroll.Offset.Y / maxOffsetY) : 0.f;

                        Rect thumbBounds;
                        thumbBounds.Min = trackBounds.Min + Vector2(padding, padding + normY * travelH);
                        thumbBounds.Max = thumbBounds.Min + Vector2(thumbWidth, thumbH);

                        InterRes trackHitTest = Interact(internalId, trackBounds);
                        InterRes thumbHitTest = Interact(internalId + 1, thumbBounds);

                        if (!firstFrameVisible)
                        {
                            Color trackColor = state->Scroll.Style.TrackCol;
                            DrawRect(trackBounds.Min, trackBounds.Max, {.BorderColor = trackColor, .FillColor = trackColor});

                            Color thumbColorHeld = state->Scroll.Style.ThumbActiveCol;
                            Color thumbColorHovered = state->Scroll.Style.ThumbHovCol;
                            Color thumbColor = thumbHitTest.Active ? thumbColorHeld : thumbHitTest.Hovered ? thumbColorHovered : state->Scroll.Style.ThumbCol;
                            DrawRect(thumbBounds.Min, thumbBounds.Max, {.FillColor = thumbColor, .Rounding = 5_px});
                        }

                        UpdateWheelScroll(currentContainer.Id, *state, maxHeight, maxOffsetY);

                        if (trackHitTest.Pressed && (float)g_Context->Timer.Time - scroll.LastTimeHeldY > 0.2f)
                        {
                            scroll.LastTimeHeldY = (float)g_Context->Timer.Time;

                            float delta = 0.f;
                            if (g_Context->Mouse.Pos.Y < thumbBounds.Min.Y) delta = -maxHeight;
                            if (g_Context->Mouse.Pos.Y > thumbBounds.Max.Y) delta = maxHeight;

                            scroll.Offset.Y += delta;
                            scroll.TargetOffsetY += delta;
                        }

                        if (thumbHitTest.Active && travelH > 0.f)
                        {
                            float delta = g_Context->Mouse.DeltaPos.Y / travelH * maxOffsetY;
                            scroll.Offset.Y += delta;
                            scroll.TargetOffsetY += delta;
                        }
                    }

                    scroll.Offset.Y = Clamp(scroll.Offset.Y, 0.f, maxOffsetY);
                    scroll.TargetOffsetY = Clamp(scroll.TargetOffsetY, 0.f, maxOffsetY);
                }
                else
                {
                    scroll.Offset.Y = -1;
                    scroll.TargetOffsetY = 0.f;
                }
            }

            // ScrollX
            if (currentContainer.ScrollX())
            {
                if (xScrollVisible && maxWidth > 0.f)
                {
                    width = Max(width, maxWidth);

                    bool firstFrameVisible = scroll.Offset.X < 0.f;
                    const float maxOffsetX = Max(0.f, width - maxWidth);
                    scroll.Offset.X = Clamp(scroll.Offset.X, 0.f, maxOffsetX);

                    Rect trackBounds;
                    trackBounds.Min = currentContainer.Bounds.GetBL();
                    trackBounds.Max = currentContainer.Bounds.GetBR() + Vector2(0.f, trackWidth);
                    const float trackW = trackBounds.GetSize().X;
                    const float usableTrackW = Max(0.f, trackW - padding * 2.f);

                    if (usableTrackW > 0.f && width > 0.f)
                    {
                        const float minThumbW = Min(usableTrackW, 20_px);
                        const float thumbW = Clamp(maxWidth / width * usableTrackW, minThumbW, usableTrackW);
                        const float travelW = Max(0.f, usableTrackW - thumbW);
                        const float normX = (maxOffsetX > 0.f) ? (scroll.Offset.X / maxOffsetX) : 0.f;

                        Rect thumbBounds;
                        thumbBounds.Min = trackBounds.Min + Vector2(padding + normX * travelW, padding);
                        thumbBounds.Max = thumbBounds.Min + Vector2(thumbW, thumbWidth);

                        InterRes trackHitTest = Interact(internalId + 2, trackBounds);
                        InterRes thumbHitTest = Interact(internalId + 3, thumbBounds);

                        if (!firstFrameVisible)
                        {
                            Color trackColor = state->Scroll.Style.TrackCol;
                            DrawRect(trackBounds.Min, trackBounds.Max, {.FillColor = trackColor});

                            Color thumbColorHeld = state->Scroll.Style.ThumbActiveCol;
                            Color thumbColorHovered = state->Scroll.Style.ThumbHovCol;
                            Color thumbColor = thumbHitTest.Active ? thumbColorHeld : thumbHitTest.Hovered ? thumbColorHovered : state->Scroll.Style.ThumbCol;
                            DrawRect(thumbBounds.Min, thumbBounds.Max, {.FillColor = thumbColor, .Rounding = 5_px});
                        }

                        if (trackHitTest.Pressed && (float)g_Context->Timer.Time - scroll.LastTimeHeldX > 0.2f)
                        {
                            scroll.LastTimeHeldX = (float)g_Context->Timer.Time;

                            if (g_Context->Mouse.Pos.X < thumbBounds.Min.X) scroll.Offset.X -= maxWidth;
                            if (g_Context->Mouse.Pos.X > thumbBounds.Max.X) scroll.Offset.X += maxWidth;
                        }

                        if (thumbHitTest.Active && travelW > 0.f)
                            scroll.Offset.X += g_Context->Mouse.DeltaPos.X / travelW * maxOffsetX;
                    }

                    scroll.Offset.X = Clamp(scroll.Offset.X, 0.f, maxOffsetX);
                }
                else
                    scroll.Offset.X = -1;
            }
        }

        currentLayer.CurrentScrollId = currentContainer.PrevScrollId;
        currentContainer = currentLayer.ContainerStack.Last();
        currentLayer.ContainerStack.PopBack();
    }

    Rect GetContainerBounds()
    {
        return g_Context->CurrentLayer->CurrentContainer.Bounds;
    }

    Span<const uint8> GetResourceData(Handle resModule, int resId, const char16* resType)
    {
        HRSRC resInfo = ::FindResource((HMODULE)resModule, MAKEINTRESOURCE(resId), resType);
        AOI_ASSERT(resInfo);

        HGLOBAL resMem = ::LoadResource((HMODULE)resModule, resInfo);
        AOI_ASSERT(resMem);

        const uint8* resData = (uint8*)::LockResource(resMem);
        AOI_ASSERT(resData);

        DWORD resDataSize = ::SizeofResource((HMODULE)resModule, resInfo);
        return Span(resData, resDataSize);
    }

    Vector2 CalcTextSize(FontHandle hFont, WStringView text, float size, float spacing)
    {
        AOI_ASSERT(g_Context != nullptr);
        if (size < 1.f)
            return {};

        Font* fontPtr = ResolveFont(hFont);
        if (fontPtr == nullptr)
            return {};
        Font& font = *fontPtr;
        size = Round(size);

        Vector2 textSize = {0.f, Round(font.LineHeight * size)};
        float curLineWidth = 0.f;

        size_t len = text.Length();
        for (size_t i = 0; i < len; ++i)
        {
            char16 wc = text[i];

            if (wc == '\n')
            {
                textSize.X = Max(textSize.X, curLineWidth);
                textSize.Y += font.LineHeight * size;
                curLineWidth = 0.f;
                continue;
            }

            const Glyph& glyph = FindOrLoadGlyph(font, wc, (uint32)size);
            const float adv = Round(glyph.Advance * spacing);
            const bool isLineEnd = (i + 1 == len) || (text[i + 1] == '\n');
            curLineWidth += isLineEnd ? Max(adv, glyph.OffX + (float)glyph.W) : adv;
        }

        textSize.X = Max(textSize.X, curLineWidth);
        return textSize;
    }

    Vector2 GetGlyphSize(FontHandle hFont, char16 sym, float h)
    {
        AOI_ASSERT(g_Context != nullptr);
        if (h < 1.f)
            return {};

        Font* fontPtr = ResolveFont(hFont);
        if (fontPtr == nullptr)
            return {};
        Font& font = *fontPtr;
        h = Round(h);

        const Glyph& glyph = FindOrLoadGlyph(font, sym, (uint32)h);
        return Vector2((float)glyph.W, (float)glyph.H);
    }

    FontMetrics GetFontMetrics(FontHandle hFont, float fontH)
    {
        AOI_ASSERT(g_Context != nullptr);

        Font* fontPtr = ResolveFont(hFont);
        if (fontPtr == nullptr)
            return {};
        Font& font = *fontPtr;
        fontH = Round(fontH);

        return FontMetrics
        {
            .Ascent = font.Ascent * fontH,
            .CapHeight = font.CapHeight * fontH,
            .Descent = font.Descent * fontH,
            .LineHeight = font.LineHeight * fontH
        };
    }

    float GetFontLineHeight(FontHandle hFont, float fontH)
    {
        AOI_ASSERT(g_Context != nullptr);

        Font* fontPtr = ResolveFont(hFont);
        return fontPtr != nullptr ? fontPtr->LineHeight * fontH : 0.f;
    }

    float GetFontAscent(FontHandle hFont, float fontH)
    {
        AOI_ASSERT(g_Context != nullptr);

        Font* fontPtr = ResolveFont(hFont);
        return fontPtr != nullptr ? fontPtr->Ascent * fontH : 0.f;
    }

    float GetFontCapHeight(FontHandle hFont, float fontH)
    {
        AOI_ASSERT(g_Context != nullptr);

        Font* fontPtr = ResolveFont(hFont);
        return fontPtr != nullptr ? fontPtr->CapHeight * fontH : 0.f;
    }

    FontHandle LoadFont(Span<const uint8> rawData, FontWeight fallbackWeight)
    {
        AOI_ASSERT(g_Context != nullptr);
        if (rawData.Data() == nullptr || rawData.Size() == 0)
            return static_cast<FontHandle>(kSizeMax);

        IDWriteFactory5* factory = g_Context->DWriteFactory;
        IDWriteInMemoryFontFileLoader* loader = g_Context->DWriteFontFileLoader;

        DWRITE_CONTAINER_TYPE containerType = factory->AnalyzeContainerType(rawData.Data(), (UINT32)rawData.Size());
        if (containerType == DWRITE_CONTAINER_TYPE_WOFF || containerType == DWRITE_CONTAINER_TYPE_WOFF2)
            return LoadWoffFont(rawData, fallbackWeight);

        ComPtr<IDWriteFontFile> pFontFile = nullptr;
        HRESULT res = loader->CreateInMemoryFontFileReference(factory, rawData.Data(), (UINT32)rawData.Size(), nullptr, &pFontFile);
        if (FAILED(res) || pFontFile == nullptr)
        {
            if (g_Context->Logger != nullptr)
                LogError(*g_Context->Logger, L"CreateInMemoryFontFileReference failed: %08X", res);
            return static_cast<FontHandle>(kSizeMax);
        }

        BOOL isSupported = FALSE;
        DWRITE_FONT_FILE_TYPE fileType = DWRITE_FONT_FILE_TYPE_UNKNOWN;
        DWRITE_FONT_FACE_TYPE faceType = DWRITE_FONT_FACE_TYPE_UNKNOWN;
        UINT32 numFaces = 0;
        res = pFontFile->Analyze(&isSupported, &fileType, &faceType, &numFaces);
        if (FAILED(res) || !isSupported || faceType == DWRITE_FONT_FACE_TYPE_UNKNOWN)
        {
            if (g_Context->Logger != nullptr)
                LogError(*g_Context->Logger, L"Unsupported font data (hr=%08X, faceType=%d)", res, (int)faceType);
            return static_cast<FontHandle>(kSizeMax);
        }

        IDWriteFontFile* files[] = { pFontFile.Get() };
        IDWriteFontFace* pFontFace = nullptr;
        res = factory->CreateFontFace(faceType, 1, files, 0, DWRITE_FONT_SIMULATIONS_NONE, &pFontFace);
        if (FAILED(res) || pFontFace == nullptr)
        {
            if (g_Context->Logger != nullptr)
                LogError(*g_Context->Logger, L"CreateFontFace failed: %08X", res);
            return static_cast<FontHandle>(kSizeMax);
        }

        DWRITE_FONT_METRICS metrics;
        pFontFace->GetMetrics(&metrics);
        const float invEm = 1.0f / (float)metrics.designUnitsPerEm;

        Font* newFont = New<Font>(g_Context->FontAlloc);
        newFont->FontFace = pFontFace;
        newFont->Ascent = metrics.ascent * invEm;
        newFont->Descent = metrics.descent * invEm;
        newFont->CapHeight = metrics.capHeight * invEm;
        newFont->LineHeight = (metrics.ascent + metrics.descent + metrics.lineGap) * invEm;
        newFont->DesignUnitsPerEm = (float)metrics.designUnitsPerEm;
        PopulateFontFallbacks(*newFont, fallbackWeight);

        g_Context->Fonts.PushBack(newFont);
        return (FontHandle)(g_Context->Fonts.Size() - 1);
    }

    class WoffLoader : public IDWriteFontFileLoader 
    {
    public:
        WoffLoader(IDWriteFontFileStream* s) : m_Stream(s)    { m_Stream->AddRef(); }
        ~WoffLoader()                                         { if (m_Stream) m_Stream->Release(); }

        HRESULT STDMETHODCALLTYPE CreateStreamFromKey(const void*, UINT32, IDWriteFontFileStream** stream) override
        {
            if (stream == nullptr)
                return E_POINTER;
            *stream = m_Stream;
            m_Stream->AddRef();
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
        {
            if (ppv == nullptr)
                return E_POINTER;
            if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteFontFileLoader))
            {
                *ppv = this;
                AddRef();
                return S_OK;
            }
            *ppv = nullptr;
            return E_NOINTERFACE;
        }

        ULONG STDMETHODCALLTYPE AddRef() override
        {
            return static_cast<ULONG>(::InterlockedIncrement(&m_RefCount));
        }

        ULONG STDMETHODCALLTYPE Release() override
        {
            const LONG count = ::InterlockedDecrement(&m_RefCount);
            if (count == 0)
            {
                Delete(g_GlobalAlloc, this);
                return 0;
            }
            return static_cast<ULONG>(count);
        }

    private:
        IDWriteFontFileStream*      m_Stream;
        volatile LONG               m_RefCount = 1;
    };

    static FontHandle LoadWoffFont(Span<const uint8> rawData, FontWeight fallbackWeight)
    {
        AOI_ASSERT(g_Context != nullptr);
        IDWriteFactory5* factory = g_Context->DWriteFactory;

        DWRITE_CONTAINER_TYPE containerType = factory->AnalyzeContainerType(rawData.Data(), (UINT32)rawData.Size());
        if (containerType != DWRITE_CONTAINER_TYPE_WOFF && containerType != DWRITE_CONTAINER_TYPE_WOFF2)
        {
            if (g_Context->Logger != nullptr)
                LogError(*g_Context->Logger, L"Invalid WOFF/WOFF2 font container");
            return static_cast<FontHandle>(kSizeMax);
        }
        
        ComPtr<IDWriteFontFileStream> unpackedStream = nullptr;
        HRESULT res = factory->UnpackFontFile(containerType, rawData.Data(), (UINT32)rawData.Size(), &unpackedStream);
        if (FAILED(res) || unpackedStream == nullptr)
        {
            if (g_Context->Logger != nullptr)
                LogError(*g_Context->Logger, L"UnpackFontFile failed: %08X", res);
            return static_cast<FontHandle>(kSizeMax);
        }

        WoffLoader* loader = New<WoffLoader>(g_GlobalAlloc, unpackedStream.Get());
        res = factory->RegisterFontFileLoader(loader);
        if (FAILED(res))
        {
            loader->Release();
            if (g_Context->Logger != nullptr)
                LogError(*g_Context->Logger, L"RegisterFontFileLoader failed: %08X", res);
            return static_cast<FontHandle>(kSizeMax);
        }

        static std::atomic<uint64> s_NextWoffKey{ 1 };
        const uint64 fontKey = s_NextWoffKey.fetch_add(1, std::memory_order_relaxed);
        ComPtr<IDWriteFontFile> fontFile = nullptr;
        res = factory->CreateCustomFontFileReference(&fontKey, sizeof(fontKey), loader, &fontFile);
        if (FAILED(res) || fontFile == nullptr)
        {
            factory->UnregisterFontFileLoader(loader);
            loader->Release();
            if (g_Context->Logger != nullptr)
                LogError(*g_Context->Logger, L"CreateCustomFontFileReference failed: %08X", res);
            return static_cast<FontHandle>(kSizeMax);
        }

        BOOL isSupported = FALSE;
        DWRITE_FONT_FILE_TYPE fileType = DWRITE_FONT_FILE_TYPE_UNKNOWN;
        DWRITE_FONT_FACE_TYPE faceType = DWRITE_FONT_FACE_TYPE_TRUETYPE;
        UINT32 numFaces = 0;
        if (FAILED(fontFile->Analyze(&isSupported, &fileType, &faceType, &numFaces)) || !isSupported)
            faceType = DWRITE_FONT_FACE_TYPE_TRUETYPE;

        IDWriteFontFace* pFontFace = nullptr;
        IDWriteFontFile* files[] = { fontFile.Get() };
        res = factory->CreateFontFace(faceType, 1, files, 0, DWRITE_FONT_SIMULATIONS_NONE, &pFontFace);
        if (FAILED(res) || pFontFace == nullptr)
        {
            factory->UnregisterFontFileLoader(loader);
            loader->Release();
            if (g_Context->Logger != nullptr)
                LogError(*g_Context->Logger, L"CreateFontFace (WOFF) failed: %08X", res);
            return static_cast<FontHandle>(kSizeMax);
        }

        DWRITE_FONT_METRICS metrics;
        pFontFace->GetMetrics(&metrics);
        const float invEm = 1.0f / (float)metrics.designUnitsPerEm;

        Font* newFont = New<Font>(g_Context->FontAlloc);
        newFont->FontFace = pFontFace;
        newFont->Ascent = metrics.ascent * invEm;
        newFont->Descent = metrics.descent * invEm;
        newFont->CapHeight = metrics.capHeight * invEm;
        newFont->LineHeight = (metrics.ascent + metrics.descent + metrics.lineGap) * invEm;
        newFont->DesignUnitsPerEm = (float)metrics.designUnitsPerEm;
        newFont->WoffLoader = loader;
        PopulateFontFallbacks(*newFont, fallbackWeight);

        g_Context->Fonts.PushBack(newFont);
        return (FontHandle)(g_Context->Fonts.Size() - 1);
    }

    FontHandle LoadSystemFont(const char16* fontFamilyName, FontWeight weight, bool italic)
    {
        IDWriteFactory5* factory = g_Context->DWriteFactory;

        ComPtr<IDWriteFontCollection> pCollection;
        HRESULT res = factory->GetSystemFontCollection(&pCollection);
        if (FAILED(res) || pCollection == nullptr)
        {
            if (g_Context->Logger != nullptr)
                LogError(*g_Context->Logger, L"GetSystemFontCollection failed: %08X", res);
            return static_cast<FontHandle>(kSizeMax);
        }

        uint32 index = 0;
        BOOL exists = FALSE;
        res = pCollection->FindFamilyName(fontFamilyName, &index, &exists);
        if (FAILED(res) || !exists)
        {
            if (g_Context->Logger != nullptr)
                LogError(*g_Context->Logger, L"System font family not found: %ls", fontFamilyName);
            return static_cast<FontHandle>(kSizeMax);
        }

        ComPtr<IDWriteFontFamily> pFamily;
        res = pCollection->GetFontFamily(index, &pFamily);
        if (FAILED(res) || pFamily == nullptr)
            return static_cast<FontHandle>(kSizeMax);

        ComPtr<IDWriteFont> pFont;
        res = pFamily->GetFirstMatchingFont
        (
            (DWRITE_FONT_WEIGHT)weight,
            DWRITE_FONT_STRETCH_NORMAL,
            italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
            &pFont
        );
        if (FAILED(res) || pFont == nullptr)
            return static_cast<FontHandle>(kSizeMax);

        IDWriteFontFace* pFontFace = nullptr;
        res = pFont->CreateFontFace(&pFontFace);
        if (FAILED(res) || pFontFace == nullptr)
            return static_cast<FontHandle>(kSizeMax);

        DWRITE_FONT_METRICS metrics;
        pFontFace->GetMetrics(&metrics);
        const float invEm = 1.0f / (float)metrics.designUnitsPerEm;

        Font* newFont = New<Font>(g_Context->FontAlloc);
        newFont->FontFace = pFontFace;
        newFont->Ascent = (float)metrics.ascent * invEm;
        newFont->Descent = (float)metrics.descent * invEm;
        newFont->CapHeight = (float)metrics.capHeight * invEm;
        newFont->LineHeight = (float)(metrics.ascent + metrics.descent + metrics.lineGap) * invEm;
        newFont->DesignUnitsPerEm = (float)metrics.designUnitsPerEm;
        PopulateFontFallbacks(*newFont, weight);

        g_Context->Fonts.PushBack(newFont);
        return (FontHandle)(g_Context->Fonts.Size() - 1);
    }

    static Font* ResolveFont(FontHandle hFont)
    {
        if (g_Context == nullptr)
            return nullptr;
        const size_t idx = static_cast<size_t>(hFont);
        if (idx >= g_Context->Fonts.Size())
            return nullptr;
        return g_Context->Fonts[idx];
    }

    void UnloadFont(FontHandle hFont)
    {
        AOI_ASSERT(g_Context != nullptr);
        const size_t idx = static_cast<size_t>(hFont);
        if (idx >= g_Context->Fonts.Size())
            return;

        if (Font*& font = g_Context->Fonts[idx])
        {
            font->Glyphs.ClearFree();
            for (IDWriteFontFace* fallback : font->FallbackFaces)
            {
                if (fallback != nullptr)
                    fallback->Release();
            }
            font->FallbackFaces.ClearFree();
            font->FontFace->Release();
            if (font->WoffLoader)
            {
                if (g_Context->DWriteFactory != nullptr)
                    g_Context->DWriteFactory->UnregisterFontFileLoader(font->WoffLoader);
                font->WoffLoader->Release();
            }
            Delete(g_Context->FontAlloc, font);
            font = nullptr;
        }
    }

    static Glyph& FindOrLoadGlyph(Font& font, char16 sym, uint32 size)
    {
        Glyph& glyph = font.Glyphs.FindOrAdd({sym, size});
        if (glyph.Baked) return glyph;

        if (size == 0)
        {
            glyph = {};
            glyph.Baked = true;
            return glyph;
        }

        IDWriteFontFace* face = font.FontFace;
        uint32 codePoint = (uint32)sym;
        uint16 glyphIndex = 0;
        face->GetGlyphIndices(&codePoint, 1, &glyphIndex);

        if (glyphIndex == 0)
        {
            for (IDWriteFontFace* fallbackFace : font.FallbackFaces)
            {
                if (fallbackFace == nullptr)
                    continue;

                uint16 fallbackIndex = 0;
                fallbackFace->GetGlyphIndices(&codePoint, 1, &fallbackIndex);
                if (fallbackIndex != 0)
                {
                    face = fallbackFace;
                    glyphIndex = fallbackIndex;
                    break;
                }
            }
        }

        DWRITE_GLYPH_RUN run{};
        run.fontFace = face;
        run.fontEmSize = (float)size;
        run.glyphCount = 1;
        run.glyphIndices = &glyphIndex;

        IDWriteGlyphRunAnalysis* analysis = nullptr;
        HRESULT hr = g_Context->DWriteFactory->CreateGlyphRunAnalysis
        (
            &run,
            nullptr,
            DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
            DWRITE_MEASURING_MODE_NATURAL,
            DWRITE_GRID_FIT_MODE_DISABLED,
            DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE,
            0.0f, 0.0f,
            &analysis
        );

        RECT rect{};
        if (SUCCEEDED(hr) && analysis != nullptr)
            analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &rect);

        uint32 w = (uint32)Max(0L, rect.right - rect.left);
        uint32 h = (uint32)Max(0L, rect.bottom - rect.top);
        auto& atlas = g_Context->Bitmap;

        bool atlasSpaceOk = true;
        if (w > 0 && h > 0 && analysis != nullptr)
        {
            const bool oversizedGlyph = (w + 2 >= kBitmapSize || h + 2 >= kBitmapSize);
            if (oversizedGlyph)
            {
                w = 0;
                h = 0;
            }
            else
            {
                uint32 targetX = atlas.CurX;
                uint32 targetY = atlas.CurY;
                uint32 nextLineH = atlas.LineH;
                if (targetX + w + 1 >= kBitmapSize)
                {
                    targetX = 1;
                    targetY += atlas.LineH + 1;
                    nextLineH = 0;
                }

                if (targetY + h + 1 >= kBitmapSize || targetX + w + 1 >= kBitmapSize)
                {
                    atlasSpaceOk = false;
                    atlas.NeedsReset = true;
                    w = 0;
                    h = 0;
                }
                else
                {
                    atlas.CurX = targetX;
                    atlas.CurY = targetY;
                    atlas.LineH = nextLineH;

                    const uint32 bufferSize = w * h;
                    g_Context->GlyphScratch.Resize(bufferSize);
                    uint8* alphaBuffer = g_Context->GlyphScratch.Data();
                    if (alphaBuffer != nullptr &&
                        SUCCEEDED(analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &rect, alphaBuffer, bufferSize)))
                    {
                        for (uint32 y = 0; y < h; ++y)
                        {
                            uint8* dstRow = atlas.Pixels + (atlas.CurY + y) * kBitmapSize + atlas.CurX;
                            const uint8* srcRow = alphaBuffer + y * w;
                            for (uint32 x = 0; x < w; ++x)
                                dstRow[x] = g_Context->GammaLUT[srcRow[x]];
                        }

                        atlas.DirtyRect.MinX = Min(atlas.DirtyRect.MinX, atlas.CurX);
                        atlas.DirtyRect.MinY = Min(atlas.DirtyRect.MinY, atlas.CurY);
                        atlas.DirtyRect.MaxX = Max(atlas.DirtyRect.MaxX, atlas.CurX + w);
                        atlas.DirtyRect.MaxY = Max(atlas.DirtyRect.MaxY, atlas.CurY + h);
                    }
                    else
                    {
                        w = 0;
                        h = 0;
                    }
                }
            }
        }

        DWRITE_FONT_METRICS fontMetrics{};
        face->GetMetrics(&fontMetrics);
        DWRITE_GLYPH_METRICS glyphMetrics{};
        const HRESULT metricsHr = face->GetDesignGlyphMetrics(&glyphIndex, 1, &glyphMetrics, false);

        const float scale = (fontMetrics.designUnitsPerEm > 0) ? ((float)size / (float)fontMetrics.designUnitsPerEm) : 0.f;

        glyph.W = (int)w;
        glyph.H = (int)h;
        glyph.Advance = SUCCEEDED(metricsHr) ? Round((float)glyphMetrics.advanceWidth * scale) : 0.f;
        glyph.OffX = (float)rect.left;
        glyph.OffY = Round((font.Ascent * (float)size)) + (float)rect.top;

        if (atlasSpaceOk && w > 0 && h > 0)
        {
            const float invSize = 1.0f / (float)kBitmapSize;
            glyph.UV0 = { static_cast<float>(atlas.CurX) * invSize, static_cast<float>(atlas.CurY) * invSize };
            glyph.UV1 = { static_cast<float>(atlas.CurX + w) * invSize, static_cast<float>(atlas.CurY + h) * invSize };

            atlas.CurX += w + 1;
            atlas.LineH = Max(atlas.LineH, h);
        }
        else
        {
            glyph.UV0 = {};
            glyph.UV1 = {};
        }
        // Mark baked even on overflow so repeated glyphs do not re-rasterize in the same frame before ResetFontAtlas().
        glyph.Baked = true;

        if (analysis != nullptr)
            analysis->Release();
        return glyph;
    }

    static Glyph& FindOrLoadGlyph(Font& font, char16 sym, float fSize)
    {
        fSize = Round(fSize);
        return FindOrLoadGlyph(font, sym, (uint32)fSize);
    }

    void BakeGlyphsInRange(FontHandle hFont, char16 from, char16 to, uint32 size)
    {
        AOI_ASSERT(g_Context != nullptr);

        Font* fontPtr = ResolveFont(hFont);
        if (fontPtr == nullptr || size == 0)
            return;

        for (char16 sym = from; sym < to; ++sym)
            FindOrLoadGlyph(*fontPtr, sym, size);
    }

    static bool ConvertImageToBytes(Span<const uint8> rawImage, Vector<uint8>& outPixels, uint32& outW, uint32& outH)
    {
        outW = 0;
        outH = 0;
        if (rawImage.Data() == nullptr || rawImage.Size() == 0)
            return false;

        const HRESULT coHr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
        const bool shouldUninit = SUCCEEDED(coHr);
        struct CoScope
        {
            bool Uninit;
            ~CoScope() { if (Uninit) CoUninitialize(); }
        } coScope{ shouldUninit };

        ComPtr<IWICImagingFactory> pFactory;
        HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pFactory));
        if (FAILED(hr) || pFactory == nullptr)
            return false;

        ComPtr<IWICStream> pWICStream;
        hr = pFactory->CreateStream(&pWICStream);
        if (FAILED(hr) || pWICStream == nullptr)
            return false;

        hr = pWICStream->InitializeFromMemory(const_cast<BYTE*>(rawImage.Data()), (DWORD)rawImage.Size());
        if (FAILED(hr))
            return false;

        ComPtr<IWICBitmapDecoder> pDecoder;
        hr = pFactory->CreateDecoderFromStream(pWICStream.Get(), NULL, WICDecodeMetadataCacheOnLoad, &pDecoder);
        if (FAILED(hr) || pDecoder == nullptr)
            return false;

        ComPtr<IWICBitmapFrameDecode> pFrame;
        hr = pDecoder->GetFrame(0, &pFrame);
        if (FAILED(hr) || pFrame == nullptr)
            return false;

        hr = pFrame->GetSize(&outW, &outH);
        if (FAILED(hr) || outW == 0 || outH == 0)
            return false;

        const size_t stride = (size_t)outW * 4;
        if (stride > UINT_MAX || (size_t)outH > UINT_MAX / stride)
            return false;

        ComPtr<IWICFormatConverter> pConverter;
        hr = pFactory->CreateFormatConverter(&pConverter);
        if (FAILED(hr) || pConverter == nullptr)
            return false;

        hr = pConverter->Initialize
        (
            pFrame.Get(),
            GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone,
            NULL, 0.0f,
            WICBitmapPaletteTypeCustom
        );
        if (FAILED(hr))
            return false;

        outPixels.Resize(stride * (size_t)outH);
        hr = pConverter->CopyPixels(NULL, (UINT)stride, (UINT)outPixels.Size(), outPixels.Data());
        return SUCCEEDED(hr);
    }

    TextureHandle LoadImageFromMemory(Span<const uint8> data)
    {
        AOI_ASSERT(g_Context != nullptr);

        uint32 w = 0, h = 0;
        Vector<uint8> pixels;
        Texture2D texture{};
        if (ConvertImageToBytes(data, pixels, w, h))
            texture = g_Context->Backend->CreateTexture(TextureFormat::R8G8B8A8_UNorm, pixels.Data(), w, h, 1);

        g_Context->Textures.PushBack(texture);
        return (TextureHandle)(g_Context->Textures.Size() - 1);
    }

    Vector2 GetImageSize(TextureHandle hImage)
    {
        AOI_ASSERT(g_Context != nullptr);
        const size_t idx = (size_t)hImage;
        if (idx >= g_Context->Textures.Size())
            return {};

        Texture2D texture = g_Context->Textures[idx];
        return {(float)texture.Width, (float)texture.Height};
    }

    void UnloadImage(TextureHandle hImage)
    {
        AOI_ASSERT(g_Context != nullptr);
        const size_t idx = (size_t)hImage;
        if (idx >= g_Context->Textures.Size())
            return;

        Texture2D& tex = g_Context->Textures[idx];
        if (tex.Tex != nullptr || tex.View != nullptr)
        {
            g_Context->Backend->DestroyTexture(tex);
            tex = {};
        }
    }

    bool IsKeyDown(uint8 vk)
    {
        return g_Context->KeysData[vk].Down;
    }

    bool IsKeyJustDown(uint8 vk)
    {
        return g_Context->KeysData[vk].DownDuration == 0.f;
    }

    bool IsKeyDownRepeat(uint8 vk, float delay, float interval)
    {
        KeyData& key = g_Context->KeysData[vk];

        if (!key.Down)
            return false;

        if (key.DownDuration == 0.f)
            return true;

        if (key.DownDuration <= delay || interval <= 0.f)
            return false;

        float currentRel = key.DownDuration - delay;
        float prevRel = key.DownDurationPrev - delay;

        int currentStep = (int)Floor(currentRel / interval);
        int prevStep = (int)Floor(prevRel / interval);

        return currentStep > prevStep;
    }

    bool IsKeyUp(uint8 vk)
    {
        return !g_Context->KeysData[vk].Down;
    }

    bool IsKeyJustUp(uint8 vk)
    {
        return g_Context->KeysData[vk].DownDurationPrev >= 0.f && !g_Context->KeysData[vk].Down;
    }

    WStringView GetKeyName(uint8 vk)
    {
        return g_KeyToName[vk].View();
    }

    const Vector<uint8>& GetJustPressedKeys()
    {
        AOI_ASSERT(g_Context != nullptr);
        return g_Context->KeysPressedThisFrame;
    }

    IStatePool** GetStatePool(size_t typeId)
    {
        return g_Context->StatePools.Get(typeId);
    }

    void AddStatePool(size_t typeId, IStatePool* pool)
    {
        g_Context->StatePools.Insert(typeId, pool);
    }

    Allocator* IterAllocators(void*& iter)
    {
        size_t& idx = (size_t&)iter;

        Allocator* allocators[] = {&g_GlobalAlloc, &g_StateAlloc, &g_Context->FontAlloc, &g_Context->GeneralAlloc};
        return idx < _countof(allocators) ? allocators[idx++] : nullptr;
    }
}

namespace Aoi::Gui
{
    LinearColor LinearColor::Brighten(float factor) const
    {
        LinearColor target{1.f, 1.f, 1.f, A};
        return Lerp(*this, target, factor);
    }

    LinearColor LinearColor::Darken(float factor) const
    {
        LinearColor target{0.f, 0.f, 0.f, A};
        return Lerp(*this, target, factor);
    }
}

namespace Aoi::Gui
{
    static void InitFallbackFamilies(IDWriteFactory5* factory, Vector<IDWriteFontFamily*>& outFamilies)
    {
        static const wchar_t* kFallbackFamilies[] =
        {
            L"Microsoft YaHei UI",
            L"Microsoft YaHei",
            L"Yu Gothic UI",
            L"Malgun Gothic",
            L"Segoe UI",
            L"Segoe UI Symbol"
        };

        ComPtr<IDWriteFontCollection> collection;
        if (FAILED(factory->GetSystemFontCollection(&collection)) || collection == nullptr)
            return;

        for (const wchar_t* familyName : kFallbackFamilies)
        {
            UINT32 index = 0;
            BOOL exists = FALSE;
            if (FAILED(collection->FindFamilyName(familyName, &index, &exists)) || !exists)
                continue;

            IDWriteFontFamily* family = nullptr;
            if (SUCCEEDED(collection->GetFontFamily(index, &family)) && family != nullptr)
                outFamilies.PushBack(family);
        }
    }

    static void PopulateFontFallbacks(Font& font, FontWeight weight)
    {
        if (g_Context == nullptr)
            return;

        const DWRITE_FONT_WEIGHT dwriteWeight = static_cast<DWRITE_FONT_WEIGHT>(weight);
        for (IDWriteFontFamily* family : g_Context->FallbackFamilies)
        {
            if (family == nullptr)
                continue;

            ComPtr<IDWriteFont> matched;
            if (FAILED(family->GetFirstMatchingFont(dwriteWeight, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, &matched)) || matched == nullptr)
                continue;

            IDWriteFontFace* face = nullptr;
            if (SUCCEEDED(matched->CreateFontFace(&face)) && face != nullptr)
                font.FallbackFaces.PushBack(face);
        }
    }

    static void ResetFontAtlas(Context& ctx)
    {
        auto& atlas = ctx.Bitmap;
        memset(atlas.Pixels, 0, (size_t)kBitmapSize * kBitmapSize);
        atlas.CurX = 2;
        atlas.CurY = 2;
        atlas.LineH = 0;
        atlas.NeedsReset = false;
        atlas.DirtyRect = { 0, 0, kBitmapSize, kBitmapSize };

        for (Font* font : ctx.Fonts)
        {
            if (font != nullptr)
                font->Glyphs.Clear();
        }

        if (ctx.Logger != nullptr)
            LogDebug(*ctx.Logger, L"Font atlas full; resetting glyph cache");
    }

    static void GenerateGammaLUT(uint8_t* table, float gamma, float contrast)
    {
        for (int i = 0; i < 256; ++i) 
            table[i] = (uint8)Clamp(255.f * std::pow(((float)i / 255.f), gamma), 0.f, 255.f);
    }

    static Layer* FindLayerById(size_t id)
    {
        for (Layer* layer : g_Context->Layers)
            if (layer->Id == id)
                return layer;

        return nullptr;
    }

    bool Initialize(Handle hwnd)
    {        
        AOI_ASSERT(g_Context != nullptr && "Not initialized");
        Context& ctx = *g_Context;

        // Timer
        {
            Timer& timer = ctx.Timer;

            ::QueryPerformanceFrequency((LARGE_INTEGER*)&timer.TicksPerSecond);
            ::QueryPerformanceCounter((LARGE_INTEGER*)&timer.TotalTicksLastFrame);
        }

        // Viewport
        {
            Viewport& viewport = ctx.Viewport;
            viewport.Hwnd = hwnd;
            UpdateViewportSize(viewport);
            UpdateViewportScale(viewport);
        }

        // Layers
        {
            CreateLayer(L"Default", 0);
            ctx.DefaultLayer = ctx.Layers[0];
        }

        {
            ctx.Bitmap.Pixels = (uint8*)Alloc(ctx.FontAlloc, (size_t)kBitmapSize * kBitmapSize);
            if (ctx.Bitmap.Pixels == nullptr)
            {
                if (ctx.Logger != nullptr)
                    LogError(*ctx.Logger, L"Failed to allocate font atlas buffer");
                return false;
            }
            memset(ctx.Bitmap.Pixels, 0, (size_t)kBitmapSize * kBitmapSize);
            ctx.Bitmap.DirtyRect.MinX = ctx.Bitmap.DirtyRect.MinY = (uint32)-1;
        }

        // DirectWrite
        {
            HRESULT res = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), (IUnknown**)&ctx.DWriteFactory);
            if (FAILED(res) || ctx.DWriteFactory == nullptr)
            {
                if (ctx.Logger != nullptr)
                    LogError(*ctx.Logger, L"DWriteCreateFactory failed: %08X", res);
                return false;
            }

            ctx.Gamma = 1.2f;
            GenerateGammaLUT(ctx.GammaLUT, ctx.Gamma, ctx.Contrast);

            res = ctx.DWriteFactory->CreateInMemoryFontFileLoader(&ctx.DWriteFontFileLoader);
            if (FAILED(res) || ctx.DWriteFontFileLoader == nullptr)
            {
                if (ctx.Logger != nullptr)
                    LogError(*ctx.Logger, L"CreateInMemoryFontFileLoader failed: %08X", res);
                return false;
            }

            res = ctx.DWriteFactory->RegisterFontFileLoader(ctx.DWriteFontFileLoader);
            if (FAILED(res))
            {
                if (ctx.Logger != nullptr)
                    LogError(*ctx.Logger, L"RegisterFontFileLoader failed: %08X", res);
                return false;
            }

            InitFallbackFamilies(ctx.DWriteFactory, ctx.FallbackFamilies);
        }

        InitKeyNames();
        return true;
    }

    static void InitKeyNames()
    {
        static bool s_Inited;
        if (s_Inited)
            return;

        s_Inited = true;

        g_KeyToName[0] = L"None";
        for (uint32 vk = 1; vk < 256; ++vk)
        {
            wchar_t buffer[64];

            uint32 scanCode = ::MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
            long lParam = (scanCode << 16);

            if (vk >= VK_PRIOR && vk <= VK_HELP)                        lParam |= (1 << 24);
            if (vk >= VK_LWIN  && vk <= VK_APPS)                        lParam |= (1 << 24);
            if (vk == VK_DIVIDE || vk == VK_RCONTROL || vk == VK_RMENU) lParam |= (1 << 24);

            if (::GetKeyNameTextW(lParam, buffer, 64) < 1)
                wsprintf(buffer, L"Key%d", vk);

            g_KeyToName[vk].Append(buffer);
        }
    }

    InterRes Interact(size_t id, const Rect& bounds)
    {
        AOI_ASSERT(g_Context != nullptr);
        Context& ctx = *g_Context;

        if (id == kInvalidId)
            return InterRes();

        if (id == ctx.Interaction.ThisFrame.ActiveItemId)
            ctx.Interaction.NextFrame.ActiveItemId = id;

        bool isOtherItemActive = ctx.Interaction.ThisFrame.ActiveItemId != kInvalidId && ctx.Interaction.ThisFrame.ActiveItemId != id;
        bool isBoundsHovered = bounds.Contains(ctx.Mouse.Pos) && ctx.CurrentLayer->CurrentClipRect.Contains(ctx.Mouse.Pos);
        if (!isOtherItemActive && isBoundsHovered)
        {
            auto& hoveredItem = ctx.Interaction.NextFrame.HoveredItem;

            if (ctx.CurrentLayer->ZOrder >= hoveredItem.ZOrder)
            {
                hoveredItem.Id = id;
                hoveredItem.ZOrder = ctx.CurrentLayer->ZOrder;
            }
        }

        InterRes res{};
        res.Active = ctx.Interaction.ThisFrame.ActiveItemId == id;
        res.Focused = ctx.Interaction.FocusedItemId == id;
        res.Hovered = ctx.Interaction.ThisFrame.HoveredItem.Id == id;
        res.Pressed = res.Active && res.Hovered;
        res.Clicked = ctx.Interaction.ClickedItemId == id;
        return res;
    }

    bool IsItemPressedRepeat(size_t id, float delay, float interval)
    {
        AOI_ASSERT(g_Context != nullptr);

        if (!IsItemPressed(id))
            return false;

        float downDur = g_Context->Mouse.DownDuration;

        if (downDur == 0.f)
            return true;

        if (downDur <= delay || interval <= 0.f)
            return false;

        float currentRel = downDur - delay;
        float prevRel = g_Context->Mouse.PrevDownDuration - delay;

        int currentStep = (int)Floor(currentRel / interval);
        int prevStep = (int)Floor(prevRel / interval);

        return currentStep > prevStep;
    }

    static void ProcessWndMsgs(Context& ctx)
    {
        Mouse& mouse = ctx.Mouse;

        WndMsg message;
        while (ctx.WndMsgQueue.Read(message))
        {
            uint32 msg = message.Msg;
            uint64 lParam = message.LParam;
            uint64 vk = message.WParam;

            switch (msg)
            {
                case WM_MOUSEMOVE:
                {
                    POINT pt{ GET_X_LPARAM(message.LParam), GET_Y_LPARAM(message.LParam) };
                    const HWND targetHwnd = (HWND)ctx.Viewport.Hwnd;
                    if (message.Hwnd != nullptr && targetHwnd != nullptr && (HWND)message.Hwnd != targetHwnd)
                        ::MapWindowPoints((HWND)message.Hwnd, targetHwnd, &pt, 1);
                    Vector2 newPos((float)pt.x, (float)pt.y);
                    if (ctx.Viewport.ClientSize.X > 0.f && ctx.Viewport.ClientSize.Y > 0.f &&
                        ctx.Viewport.Size.X > 0.f && ctx.Viewport.Size.Y > 0.f &&
                        ctx.Viewport.ClientSize != ctx.Viewport.Size)
                    {
                        newPos.X *= ctx.Viewport.Size.X / ctx.Viewport.ClientSize.X;
                        newPos.Y *= ctx.Viewport.Size.Y / ctx.Viewport.ClientSize.Y;
                    }
                    mouse.DeltaPos += (newPos - mouse.Pos);
                    mouse.Pos = newPos;
                    break;
                }
                case WM_LBUTTONDBLCLK:
                case WM_LBUTTONDOWN:
                    mouse.LmbDown = true;
                    mouse.LmbPressedThisFrame = true;
                    mouse.DownDuration = 0.f;
                    break;
                case WM_LBUTTONUP:
                    mouse.LmbDown = false;
                    mouse.LmbReleasedThisFrame = true;
                    mouse.DownDuration = -1.f;
                    break;
                case WM_MOUSEWHEEL:
                    mouse.DeltaWheel.Y += (float)GET_WHEEL_DELTA_WPARAM(message.WParam) / (float)WHEEL_DELTA;
                    break;
                case WM_MOUSEHWHEEL:
                    mouse.DeltaWheel.X -= (float)GET_WHEEL_DELTA_WPARAM(message.WParam) / (float)WHEEL_DELTA;
                    break;
                case WM_KEYDOWN:
                case WM_KEYUP:
                case WM_SYSKEYDOWN:
                case WM_SYSKEYUP:
                {
                    const bool isDown = (message.Msg == WM_KEYDOWN || message.Msg == WM_SYSKEYDOWN);
                    const bool isAutoRepeat = isDown && ((lParam & (1ULL << 30)) != 0);

                    if (vk < 256)
                    {
                        if (isDown && !isAutoRepeat)
                        {
                            ctx.KeysPressedThisFrame.PushBack((uint8)vk);
                            ctx.KeysData[vk].PressedThisFrame = true;
                        }

                        ctx.KeysData[vk].Down = isDown;

                        if (vk == VK_SHIFT)
                        {
                            const UINT scanCode = static_cast<UINT>((lParam >> 16) & 0xFF);
                            const UINT mapped = ::MapVirtualKeyW(scanCode, MAPVK_VSC_TO_VK_EX);
                            if (mapped == VK_LSHIFT || mapped == VK_RSHIFT)
                            {
                                ctx.KeysData[mapped].Down = isDown;
                                if (isDown && !isAutoRepeat)
                                    ctx.KeysData[mapped].PressedThisFrame = true;
                            }
                        }
                        else if (vk == VK_CONTROL)
                        {
                            const uint8 sideVk = ((lParam & (1ULL << 24)) != 0) ? VK_RCONTROL : VK_LCONTROL;
                            ctx.KeysData[sideVk].Down = isDown;
                            if (isDown && !isAutoRepeat)
                                ctx.KeysData[sideVk].PressedThisFrame = true;
                        }
                        else if (vk == VK_MENU)
                        {
                            const uint8 sideVk = ((lParam & (1ULL << 24)) != 0) ? VK_RMENU : VK_LMENU;
                            ctx.KeysData[sideVk].Down = isDown;
                            if (isDown && !isAutoRepeat)
                                ctx.KeysData[sideVk].PressedThisFrame = true;
                        }
                    }
                    break;
                }
                case WM_CHAR:
                    if (vk >= 32 && vk != 127)
                        ctx.CharsPressedThisFrame.PushBack((char16)vk);
                    break;
                case WM_KILLFOCUS:
                case WM_CAPTURECHANGED:
                case WM_ACTIVATEAPP:
                    if (msg != WM_ACTIVATEAPP || message.WParam == FALSE)
                    {
                        mouse.LmbDown = false;
                        mouse.LmbPressedThisFrame = false;
                        mouse.LmbReleasedThisFrame = false;
                        mouse.DownDuration = -1.f;
                        for (uint32 vkIdx = 0; vkIdx < 256; ++vkIdx)
                        {
                            ctx.KeysData[vkIdx].Down = false;
                            ctx.KeysData[vkIdx].PressedThisFrame = false;
                        }
                    }
                    break;
                case WM_DISPLAYCHANGE:
#ifdef WM_DPICHANGED
                case WM_DPICHANGED:
#endif
                    UpdateViewportScale(ctx.Viewport);
                    break;
            }
        }
    }

    static void ResetLayer(Layer& layer)
    {
        layer.RenderItems.Clear();
        layer.RenderBatches.Clear();
        layer.RotationStack.Clear();
        layer.ClipRectStack.Clear();
        layer.LayoutStack.Clear();
        layer.ContainerStack.Clear();
        layer.SkipCounter = 0;
        layer.CurrentScrollId = 0;
        layer.CurrentLayout.Type = LayoutType::Root;
        layer.CurrentLayout.Spacing = 0.f;
        layer.CurrentLayout.Bounds = Rect();
        layer.CurrentLayout.CursorPos = Vector2();
        layer.CurrentContainer = {};
        layer.CurrentContainer.Bounds = layer.CurrentClipRect = Rect{{}, g_Context->Viewport.Size};
        layer.CurrentRotation = Rotation{.Angle = 0.f, .Sin = 0.f, .Cos = 1.f};
    }

    static void UpdateViewportSize(Viewport& viewport)
    {
        RECT rect = {};
        ::GetClientRect((HWND)viewport.Hwnd, &rect);
        viewport.ClientSize = Vector2((float)(rect.right - rect.left), (float)(rect.bottom - rect.top));

        if (g_Context != nullptr)
        {
            const uint64 packed = g_Context->BackBufferSizePacked.load(std::memory_order_acquire);
            const uint32 bbW = static_cast<uint32>(packed & 0xFFFFFFFFULL);
            const uint32 bbH = static_cast<uint32>(packed >> 32);
            viewport.BackBufferSize = Vector2(static_cast<float>(bbW), static_cast<float>(bbH));
        }

        const Vector2 newSize = (viewport.BackBufferSize.X > 0.f && viewport.BackBufferSize.Y > 0.f)
            ? viewport.BackBufferSize
            : viewport.ClientSize;
        const bool sizeChanged = (newSize != viewport.Size);
        viewport.Size = newSize;

        HMONITOR monitor = ::MonitorFromWindow((HWND)viewport.Hwnd, MONITOR_DEFAULTTONEAREST);
        const bool monitorChanged = ((Handle)monitor != viewport.LastMonitor);
        const bool scaleDirty = (g_Context != nullptr) && g_Context->ScaleDirty.exchange(false, std::memory_order_acq_rel);
        if (sizeChanged || monitorChanged || scaleDirty)
            UpdateViewportScale(viewport);
    }

    static void UpdateViewportScale(Viewport& viewport)
    {
        HMONITOR handle = ::MonitorFromWindow((HWND)viewport.Hwnd, MONITOR_DEFAULTTONEAREST);
        viewport.LastMonitor = (Handle)handle;
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        if (::GetMonitorInfo(handle, &mi))
        {
            int screenHeight = mi.rcMonitor.bottom - mi.rcMonitor.top;
            viewport.ScaleFactor = (screenHeight > 0) ? (screenHeight / kScalingBaseHeight) : 1.f;
        }
        else if (viewport.ScaleFactor <= 0.f)
        {
            viewport.ScaleFactor = 1.f;
        }
    }

    static void UpdateWheelScroll(size_t id, ContainerState& state, float maxHeight, float maxOffset)
    {
        AOI_ASSERT(g_Context != nullptr);
        Context& ctx = *g_Context;

        auto& scroll = state.Scroll;

        if (ctx.Interaction.ThisFrame.HoveredContainer.Id == id && ctx.Mouse.DeltaWheel.Y != 0.f)
        {
            scroll.TargetOffsetY -= ctx.Mouse.DeltaWheel.Y * maxHeight * 0.2f;
            scroll.TargetOffsetY = Max(scroll.TargetOffsetY, 0.f);
            scroll.TargetOffsetY = Min(scroll.TargetOffsetY, maxOffset);
        }

        const float stiffness = 15.0f; 

        float delta = scroll.TargetOffsetY - scroll.Offset.Y;

        if (Abs(delta) < 0.1f)
        {
            scroll.Offset.Y = scroll.TargetOffsetY;
            return;
        }

        scroll.Offset.Y += delta * (1.0f - expf(-stiffness * ctx.Timer.DeltaTime));
    }

    static void UpdateKeyboardInputs()
    {
        AOI_ASSERT(g_Context != nullptr);
        Context& ctx = *g_Context;
        const float dt = ctx.Timer.DeltaTime;

        for (uint32 vk = 0; vk < 256; ++vk)
        {
            float& downDuration = ctx.KeysData[vk].DownDuration;
            ctx.KeysData[vk].DownDurationPrev = downDuration;
            const bool isActive = ctx.KeysData[vk].Down || ctx.KeysData[vk].PressedThisFrame;
            downDuration = isActive
                ? ((downDuration < 0.f || ctx.KeysData[vk].PressedThisFrame) ? 0.f : (downDuration + dt))
                : -1.f;
        }
    }
}