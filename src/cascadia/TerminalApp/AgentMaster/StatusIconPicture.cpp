// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — StatusIconPicture (see StatusIconPicture.h): the status icon's frames drawn with Direct2D into WIC bitmaps and
// written as a looping GIF with WIC's encoder. Every number of the drawing is StatusIconAnimation.h's (the card icon's twin).

#include "StatusIconPicture.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <objidl.h>
#include <propvarutil.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "ClaudeSpawn.h" // LogSwallowedException (Rule #18)
#include "StatusIconAnimation.h"

#pragma comment(lib, "d2d1.lib") // D2D1CreateFactory
#pragma comment(lib, "windowscodecs.lib") // the WIC GUIDs (CLSID_WICImagingFactory, the GIF container, the pixel formats)
#pragma comment(lib, "ole32.lib") // CoInitializeEx, CoCreateInstance, CreateStreamOnHGlobal
#pragma comment(lib, "propsys.lib") // InitPropVariantFromBuffer
#pragma comment(lib, "shlwapi.lib") // SHCreateMemStream

using Microsoft::WRL::ComPtr;

namespace Agentmaster
{
    namespace
    {
        /// <summary>A failed call as an error text: "&lt;what&gt; failed (0x8899000C)".</summary>
        /// <param name="what">The call that failed.</param>
        /// <param name="hr">Its HRESULT.</param>
        /// <returns>The text.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring Failed(const wchar_t* what, HRESULT hr)
        {
            wchar_t code[16]{};
            swprintf_s(code, L"0x%08X", static_cast<unsigned int>(hr));
            return std::wstring{ what } + L" failed (" + code + L")";
        }

        /// <summary>
        /// COM on the calling thread for one call: initialized multithreaded, and uninitialized at the end only when THIS call
        /// initialized it. A thread already in the single-threaded model (RPC_E_CHANGED_MODE — a UI thread) keeps its model:
        /// WIC and Direct2D work in either, and uninitializing a model this call did not set would pull COM from its owner.
        /// </summary>
        struct ComForThisCall
        {
            HRESULT hr;
            ComForThisCall() noexcept :
                hr(::CoInitializeEx(nullptr, COINIT_MULTITHREADED))
            {
            }
            ~ComForThisCall()
            {
                if (SUCCEEDED(hr))
                {
                    ::CoUninitialize();
                }
            }
            ComForThisCall(const ComForThisCall&) = delete;
            ComForThisCall& operator=(const ComForThisCall&) = delete;
        };

        /// <summary>A 0xAARRGGBB color as Direct2D's straight-alpha float color.</summary>
        /// <param name="argb">The color.</param>
        /// <returns>The D2D color.</returns>
        D2D1_COLOR_F ColorOf(uint32_t argb) noexcept
        {
            return D2D1::ColorF(((argb >> 16) & 0xFF) / 255.0f, ((argb >> 8) & 0xFF) / 255.0f, (argb & 0xFF) / 255.0f, ((argb >> 24) & 0xFF) / 255.0f);
        }

        /// <summary>Fills one circle of the icon, in DIPs of the icon cell (the target's transform maps them to pixels).</summary>
        /// <param name="rt">The render target.</param>
        /// <param name="brush">The brush (its color and opacity already set).</param>
        /// <param name="cx">The center's x, DIPs.</param>
        /// <param name="cy">The center's y, DIPs.</param>
        /// <param name="diameter">The diameter, DIPs.</param>
        void FillCircle(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, double cx, double cy, double diameter) noexcept
        {
            const float r = static_cast<float>(diameter / 2.0);
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(static_cast<float>(cx), static_cast<float>(cy)), r, r), brush);
        }

        /// <summary>
        /// Draws the icon at time t (StatusIconAnimation.h's timeline) in the card's z-order — the glow first, then the ring, the
        /// dot over both, the sparks over the dot, the draft dots in the band. The target must be cleared and transformed so
        /// that one unit is one DIP of the icon cell.
        /// </summary>
        /// <param name="rt">The render target, inside BeginDraw.</param>
        /// <param name="brush">A brush to recolor.</param>
        /// <param name="look">What the icon shows.</param>
        /// <param name="t">The time within the loop (ms); ignored when the look does not animate.</param>
        void DrawIconAt(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, const StatusIconLook& look, int t) noexcept
        {
            const double c = kStatusIconCellDip / 2.0; // the cell's center: every round element is centered on it
            if (look.warm)
            {
                // The glow's two discs are ONE group whose opacity breathes: drawn into a layer at the group's opacity, as XAML
                // composes the glow Grid (two overlapping discs at 0.5 and 0.55, then the Grid's own opacity over both).
                const double groupOpacity = look.animate ? StatusIconGlowOpacityAt(t) : kStatusIconGlowStill;
                ComPtr<ID2D1Layer> layer;
                if (SUCCEEDED(rt->CreateLayer(nullptr, &layer)))
                {
                    rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), static_cast<float>(groupOpacity)), layer.Get());
                    brush->SetColor(ColorOf(look.warmArgb));
                    brush->SetOpacity(static_cast<float>(kStatusIconGlowOuterOpacity));
                    FillCircle(rt, brush, c, c, kStatusIconGlowOuterDip);
                    brush->SetOpacity(static_cast<float>(kStatusIconGlowInnerOpacity));
                    FillCircle(rt, brush, c, c, kStatusIconGlowInnerDip);
                    rt->PopLayer();
                }
                brush->SetOpacity(1.0f);
            }
            if (look.ring && (!look.animate || StatusIconRingLitAt(t)))
            {
                brush->SetColor(ColorOf(look.ringArgb)); // its alpha is the ring's opacity (flashRingColor's leading byte)
                FillCircle(rt, brush, c, c, kStatusIconRingDip);
            }
            // The dot: its black stroke lies INSIDE its diameter (XAML's shape stroke), so a black disc with the fill disc on it.
            brush->SetColor(D2D1::ColorF(0, 0, 0, 1));
            FillCircle(rt, brush, c, c, kStatusIconDotDip);
            brush->SetColor(ColorOf(look.stateArgb));
            FillCircle(rt, brush, c, c, kStatusIconDotDip - 2 * kStatusIconDotStrokeDip);
            if (look.warm && look.animate)
            {
                brush->SetColor(ColorOf(look.warmArgb));
                for (size_t i = 0; i < kStatusIconEmbers.size(); ++i)
                {
                    const auto& e = kStatusIconEmbers[i];
                    const StatusIconEmberState s = StatusIconEmberAt(static_cast<int>(i), t);
                    if (s.opacity <= 0.0)
                    {
                        continue;
                    }
                    brush->SetOpacity(static_cast<float>(s.opacity));
                    FillCircle(rt, brush, e.left + e.diameter / 2.0, e.top + s.dyDip + e.diameter / 2.0, e.diameter);
                }
                brush->SetOpacity(1.0f);
            }
            if (look.draft)
            {
                // The three dots, centered in the band under the cell (the card's StackPanel: 2.5 DIP dots, 1.5 DIP apart).
                const double width = 3 * kStatusIconDraftDotDip + 2 * kStatusIconDraftDotGapDip;
                const double left = (kStatusIconCellDip - width) / 2.0;
                const double cy = kStatusIconCellDip + kStatusIconBandDip / 2.0;
                brush->SetColor(ColorOf(look.draftArgb));
                for (int j = 0; j < 3; ++j)
                {
                    brush->SetOpacity(static_cast<float>((look.animate && look.draftPulses) ? StatusIconDraftDotOpacityAt(j, t) : 1.0));
                    FillCircle(rt, brush, left + j * (kStatusIconDraftDotDip + kStatusIconDraftDotGapDip) + kStatusIconDraftDotDip / 2.0, cy, kStatusIconDraftDotDip);
                }
                brush->SetOpacity(1.0f);
            }
        }

        /// <summary>Sets one value through a WIC metadata query writer.</summary>
        /// <param name="qw">The writer.</param>
        /// <param name="name">The query ("/grctlext/Delay").</param>
        /// <param name="value">The value (copied by WIC).</param>
        /// <returns>The HRESULT.</returns>
        HRESULT SetMeta(IWICMetadataQueryWriter* qw, const wchar_t* name, const PROPVARIANT& value) noexcept
        {
            return qw->SetMetadataByName(name, &value);
        }

        /// <summary>
        /// Writes one frame into the GIF encoder: the premultiplied BGRA pixels are turned into straight opaque pixels blended
        /// over the matte, every nearly transparent pixel (alpha under 8) is marked transparent, a palette with a transparent
        /// entry is made from the frame, and the frame is converted to 8-bit indexed with its delay, its disposal (restore to
        /// the background, so a lit ring never shows through the next frame's transparent pixels) and its transparent index.
        /// </summary>
        /// <param name="wic">The WIC factory.</param>
        /// <param name="encoder">The GIF encoder.</param>
        /// <param name="pixels">The frame's premultiplied BGRA pixels (top-down, side × side × 4 bytes; changed in place).</param>
        /// <param name="side">The frame's side in pixels.</param>
        /// <param name="matteArgb">The color partly transparent pixels are blended over.</param>
        /// <param name="delayCs">The frame's delay in hundredths of a second (0 for a still picture).</param>
        /// <param name="error">Receives why it failed.</param>
        /// <returns>True when the frame was written.</returns>
        bool WriteGifFrame(IWICImagingFactory* wic, IWICBitmapEncoder* encoder, std::vector<uint8_t>& pixels, UINT side, uint32_t matteArgb, USHORT delayCs, std::wstring& error) noexcept
        {
            try
            {
                const uint8_t mr = static_cast<uint8_t>((matteArgb >> 16) & 0xFF);
                const uint8_t mg = static_cast<uint8_t>((matteArgb >> 8) & 0xFF);
                const uint8_t mb = static_cast<uint8_t>(matteArgb & 0xFF);
                for (size_t p = 0; p + 3 < pixels.size(); p += 4)
                {
                    const uint8_t a = pixels[p + 3];
                    if (a < 8)
                    {
                        // Too faint to show: transparent (the converter maps alpha under its threshold to the transparent entry).
                        pixels[p] = pixels[p + 1] = pixels[p + 2] = pixels[p + 3] = 0;
                        continue;
                    }
                    // Premultiplied color + the matte under the uncovered part = the color this pixel shows on the matte.
                    const int inv = 255 - a;
                    pixels[p] = static_cast<uint8_t>(std::min(255, pixels[p] + (mb * inv + 127) / 255));
                    pixels[p + 1] = static_cast<uint8_t>(std::min(255, pixels[p + 1] + (mg * inv + 127) / 255));
                    pixels[p + 2] = static_cast<uint8_t>(std::min(255, pixels[p + 2] + (mr * inv + 127) / 255));
                    pixels[p + 3] = 255;
                }
                ComPtr<IWICBitmap> source;
                HRESULT hr = wic->CreateBitmapFromMemory(side, side, GUID_WICPixelFormat32bppBGRA, side * 4, static_cast<UINT>(pixels.size()), pixels.data(), &source);
                if (FAILED(hr))
                {
                    error = Failed(L"CreateBitmapFromMemory", hr);
                    return false;
                }
                ComPtr<IWICPalette> palette;
                hr = wic->CreatePalette(&palette);
                if (SUCCEEDED(hr))
                {
                    hr = palette->InitializeFromBitmap(source.Get(), 256, TRUE); // TRUE: one entry is the transparent color
                }
                if (FAILED(hr))
                {
                    error = Failed(L"InitializeFromBitmap", hr);
                    return false;
                }
                // Which entry is the transparent one: the GIF's control extension names it by index.
                UINT count = 0;
                palette->GetColorCount(&count);
                std::vector<WICColor> colors(count);
                UINT got = 0;
                palette->GetColors(count, colors.data(), &got);
                UINT transparentIndex = 0;
                bool haveTransparent = false;
                for (UINT i = 0; i < got; ++i)
                {
                    if ((colors[i] >> 24) == 0)
                    {
                        transparentIndex = i;
                        haveTransparent = true;
                        break;
                    }
                }
                ComPtr<IWICFormatConverter> indexed;
                hr = wic->CreateFormatConverter(&indexed);
                if (SUCCEEDED(hr))
                {
                    hr = indexed->Initialize(source.Get(), GUID_WICPixelFormat8bppIndexed, WICBitmapDitherTypeNone, palette.Get(), 50.0, WICBitmapPaletteTypeCustom);
                }
                if (FAILED(hr))
                {
                    error = Failed(L"IWICFormatConverter::Initialize", hr);
                    return false;
                }
                ComPtr<IWICBitmapFrameEncode> frame;
                ComPtr<IPropertyBag2> props;
                hr = encoder->CreateNewFrame(&frame, &props);
                if (SUCCEEDED(hr))
                {
                    hr = frame->Initialize(props.Get());
                }
                if (SUCCEEDED(hr))
                {
                    hr = frame->SetSize(side, side);
                }
                WICPixelFormatGUID format = GUID_WICPixelFormat8bppIndexed;
                if (SUCCEEDED(hr))
                {
                    hr = frame->SetPixelFormat(&format);
                }
                if (SUCCEEDED(hr))
                {
                    hr = frame->SetPalette(palette.Get());
                }
                if (FAILED(hr))
                {
                    error = Failed(L"the GIF frame's setup", hr);
                    return false;
                }
                ComPtr<IWICMetadataQueryWriter> meta;
                if (SUCCEEDED(frame->GetMetadataQueryWriter(&meta)))
                {
                    // Each write is best effort: a frame without its delay still shows (at the decoder's default pace).
                    PROPVARIANT v;
                    PropVariantInit(&v);
                    v.vt = VT_UI2;
                    v.uiVal = delayCs;
                    SetMeta(meta.Get(), L"/grctlext/Delay", v);
                    v.vt = VT_UI1;
                    v.bVal = 2; // restore to the background: the next frame starts from transparent
                    SetMeta(meta.Get(), L"/grctlext/Disposal", v);
                    if (haveTransparent)
                    {
                        v.vt = VT_BOOL;
                        v.boolVal = VARIANT_TRUE;
                        SetMeta(meta.Get(), L"/grctlext/TransparencyFlag", v);
                        v.vt = VT_UI1;
                        v.bVal = static_cast<UCHAR>(transparentIndex);
                        SetMeta(meta.Get(), L"/grctlext/TransparentColorIndex", v);
                    }
                }
                hr = frame->WriteSource(indexed.Get(), nullptr);
                if (SUCCEEDED(hr))
                {
                    hr = frame->Commit();
                }
                if (FAILED(hr))
                {
                    error = Failed(L"the GIF frame's write", hr);
                    return false;
                }
                return true;
            }
            catch (...)
            {
                // Rule #18. Recovery: this picture fails; the notification goes out without its picture.
                LogSwallowedException(L"StatusIconPicture WriteGifFrame");
                error = L"a frame could not be written";
                return false;
            }
        }

        /// <summary>FNV-1a over a 32-bit value's bytes, folded into the running hash.</summary>
        /// <param name="h">The running hash.</param>
        /// <param name="v">The value.</param>
        void HashU32(uint64_t& h, uint32_t v) noexcept
        {
            for (int i = 0; i < 4; ++i)
            {
                h ^= (v >> (8 * i)) & 0xFF;
                h *= 1099511628211ull;
            }
        }
    }

    std::wstring StatusIconPictureKey(const StatusIconLook& look, int sidePx)
    {
        uint64_t h = 14695981039346656037ull;
        HashU32(h, look.stateArgb);
        HashU32(h, look.ring ? 1u : 0u);
        HashU32(h, look.ringArgb);
        HashU32(h, look.warm ? 1u : 0u);
        HashU32(h, look.warmArgb);
        HashU32(h, look.draft ? 1u : 0u);
        HashU32(h, look.draftArgb);
        HashU32(h, look.draftPulses ? 1u : 0u);
        HashU32(h, look.matteArgb);
        HashU32(h, look.animate ? 1u : 0u);
        // The drawing's own version: a change of the drawing itself must not reuse a picture an older build cached.
        HashU32(h, 1u);
        wchar_t hex[17]{};
        swprintf_s(hex, L"%016llX", static_cast<unsigned long long>(h));
        return L"si-" + std::wstring{ hex } + L"-" + std::to_wstring(sidePx);
    }

    StatusIconPictureResult RenderStatusIconGif(const StatusIconLook& look, int sidePx, std::vector<uint8_t>& bytes) noexcept
    {
        StatusIconPictureResult out;
        try
        {
            bytes.clear();
            const UINT side = static_cast<UINT>(std::clamp(sidePx, 16, 512));
            ComForThisCall com;
            if (FAILED(com.hr) && com.hr != RPC_E_CHANGED_MODE)
            {
                out.error = Failed(L"CoInitializeEx", com.hr);
                return out;
            }
            ComPtr<IWICImagingFactory> wic;
            HRESULT hr = ::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic));
            if (FAILED(hr))
            {
                out.error = Failed(L"CoCreateInstance(WICImagingFactory)", hr);
                return out;
            }
            ComPtr<ID2D1Factory> d2d;
            hr = ::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf()); // this call's thread only
            if (FAILED(hr))
            {
                out.error = Failed(L"D2D1CreateFactory", hr);
                return out;
            }
            ComPtr<IWICBitmap> canvas;
            hr = wic->CreateBitmap(side, side, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &canvas);
            if (FAILED(hr))
            {
                out.error = Failed(L"CreateBitmap", hr);
                return out;
            }
            // 96 DPI: one unit of the target is one pixel; the transform below scales DIPs of the icon to pixels.
            const auto targetProperties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
            ComPtr<ID2D1RenderTarget> target;
            hr = d2d->CreateWicBitmapRenderTarget(canvas.Get(), &targetProperties, &target);
            if (FAILED(hr))
            {
                out.error = Failed(L"CreateWicBitmapRenderTarget", hr);
                return out;
            }
            ComPtr<ID2D1SolidColorBrush> brush;
            hr = target->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0, 1), &brush);
            if (FAILED(hr))
            {
                out.error = Failed(L"CreateSolidColorBrush", hr);
                return out;
            }
            ComPtr<IStream> stream;
            stream.Attach(::SHCreateMemStream(nullptr, 0));
            if (!stream)
            {
                out.error = L"SHCreateMemStream failed";
                return out;
            }
            ComPtr<IWICBitmapEncoder> encoder;
            hr = wic->CreateEncoder(GUID_ContainerFormatGif, nullptr, &encoder);
            if (SUCCEEDED(hr))
            {
                hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
            }
            if (FAILED(hr))
            {
                out.error = Failed(L"the GIF encoder's setup", hr);
                return out;
            }
            const size_t frameCount = look.animate ? static_cast<size_t>(kStatusIconLoopMs / kStatusIconFrameMs) : 1;
            ComPtr<IWICMetadataQueryWriter> globalMeta;
            if (SUCCEEDED(encoder->GetMetadataQueryWriter(&globalMeta)))
            {
                // The logical screen: the picture's size, said once for the whole file (every frame covers it).
                PROPVARIANT size;
                PropVariantInit(&size);
                size.vt = VT_UI2;
                size.uiVal = static_cast<USHORT>(side);
                SetMeta(globalMeta.Get(), L"/logscrdesc/Width", size);
                SetMeta(globalMeta.Get(), L"/logscrdesc/Height", size);
            }
            if (frameCount > 1 && globalMeta)
            {
                // Loop forever: the NETSCAPE2.0 application extension with a loop count of 0 (best effort: without it a viewer
                // plays the loop once, which still shows the motion when the notification pops up).
                {
                    static constexpr char app[] = "NETSCAPE2.0";
                    static constexpr unsigned char loop[] = { 3, 1, 0, 0, 0 };
                    PROPVARIANT v;
                    if (SUCCEEDED(::InitPropVariantFromBuffer(app, 11, &v)))
                    {
                        SetMeta(globalMeta.Get(), L"/appext/application", v);
                        PropVariantClear(&v);
                    }
                    if (SUCCEEDED(::InitPropVariantFromBuffer(loop, sizeof(loop), &v)))
                    {
                        SetMeta(globalMeta.Get(), L"/appext/data", v);
                        PropVariantClear(&v);
                    }
                }
            }
            // One unit = one DIP of the icon cell: the square is kStatusIconLogoSquareDip DIPs, the cell sits at its right edge.
            const float scale = static_cast<float>(side / kStatusIconLogoSquareDip);
            const auto transform = D2D1::Matrix3x2F::Scale(scale, scale) *
                                   D2D1::Matrix3x2F::Translation(static_cast<float>(kStatusIconLogoCellLeftDip * scale), static_cast<float>(kStatusIconLogoCellTopDip * scale));
            std::vector<uint8_t> pixels(static_cast<size_t>(side) * side * 4);
            const USHORT delayCs = static_cast<USHORT>(look.animate ? kStatusIconFrameMs / 10 : 0);
            for (size_t f = 0; f < frameCount; ++f)
            {
                target->BeginDraw();
                target->SetTransform(D2D1::IdentityMatrix());
                target->Clear(D2D1::ColorF(0, 0, 0, 0));
                target->SetTransform(transform);
                DrawIconAt(target.Get(), brush.Get(), look, static_cast<int>(f) * kStatusIconFrameMs);
                hr = target->EndDraw();
                if (FAILED(hr))
                {
                    out.error = Failed(L"EndDraw", hr);
                    return out;
                }
                hr = canvas->CopyPixels(nullptr, side * 4, static_cast<UINT>(pixels.size()), pixels.data());
                if (FAILED(hr))
                {
                    out.error = Failed(L"CopyPixels", hr);
                    return out;
                }
                if (!WriteGifFrame(wic.Get(), encoder.Get(), pixels, side, look.matteArgb, delayCs, out.error))
                {
                    return out;
                }
            }
            hr = encoder->Commit();
            if (FAILED(hr))
            {
                out.error = Failed(L"the GIF encoder's commit", hr);
                return out;
            }
            // The bytes: the stream's whole content.
            STATSTG stat{};
            hr = stream->Stat(&stat, STATFLAG_NONAME);
            if (FAILED(hr))
            {
                out.error = Failed(L"IStream::Stat", hr);
                return out;
            }
            bytes.resize(static_cast<size_t>(stat.cbSize.QuadPart));
            const LARGE_INTEGER zero{};
            stream->Seek(zero, STREAM_SEEK_SET, nullptr);
            ULONG read = 0;
            hr = stream->Read(bytes.data(), static_cast<ULONG>(bytes.size()), &read);
            if (FAILED(hr) || read != bytes.size())
            {
                out.error = Failed(L"IStream::Read", FAILED(hr) ? hr : E_FAIL);
                bytes.clear();
                return out;
            }
            out.ok = true;
            out.frames = frameCount;
            return out;
        }
        catch (...)
        {
            // Rule #18. Recovery: no picture; the notification goes out without it.
            LogSwallowedException(L"RenderStatusIconGif");
            bytes.clear();
            out.ok = false;
            if (out.error.empty())
            {
                out.error = L"the picture could not be drawn";
            }
            return out;
        }
    }

    StatusIconPictureResult EnsureStatusIconPicture(const StatusIconLook& look, int sidePx, const std::wstring& folder) noexcept
    {
        StatusIconPictureResult out;
        try
        {
            const std::filesystem::path dir{ folder };
            std::error_code ec;
            std::filesystem::create_directories(dir, ec); // an error shows as the write below failing
            const std::wstring key = StatusIconPictureKey(look, sidePx);
            const std::filesystem::path file = dir / (key + L".gif");
            if (std::filesystem::is_regular_file(file, ec) && std::filesystem::file_size(file, ec) > 0)
            {
                out.ok = true;
                out.reused = true;
                out.path = file.wstring();
                return out;
            }
            std::vector<uint8_t> bytes;
            out = RenderStatusIconGif(look, sidePx, bytes);
            if (!out.ok)
            {
                return out;
            }
            // A temporary name unique to this thread, renamed into place: a notification reading the picture while another
            // window draws the same look sees the whole file or none, and two writers never write into one file.
            const std::filesystem::path temp = dir / (key + L"." + std::to_wstring(::GetCurrentThreadId()) + L".tmp");
            {
                std::ofstream o(temp, std::ios::binary | std::ios::trunc);
                o.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                if (!o)
                {
                    out.ok = false;
                    out.error = L"the picture could not be written to " + temp.wstring();
                    std::filesystem::remove(temp, ec);
                    return out;
                }
            }
            if (!::MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING))
            {
                const DWORD err = ::GetLastError();
                std::filesystem::remove(temp, ec);
                // Another window renamed the same look into place a moment earlier: the picture is there, so it is used.
                if (std::filesystem::is_regular_file(file, ec))
                {
                    out.ok = true;
                    out.path = file.wstring();
                    return out;
                }
                out.ok = false;
                out.error = Failed(L"MoveFileExW", HRESULT_FROM_WIN32(err));
                return out;
            }
            out.path = file.wstring();
            return out;
        }
        catch (...)
        {
            // Rule #18. Recovery: no picture; the notification goes out without it.
            LogSwallowedException(L"EnsureStatusIconPicture");
            out.ok = false;
            out.path.clear();
            if (out.error.empty())
            {
                out.error = L"the picture could not be prepared";
            }
            return out;
        }
    }

    void PruneStatusIconPictures(const std::wstring& folder, int64_t maxAgeMs) noexcept
    {
        try
        {
            std::error_code ec;
            const auto now = std::filesystem::file_time_type::clock::now();
            for (std::filesystem::directory_iterator it{ std::filesystem::path{ folder }, ec }, end; !ec && it != end; it.increment(ec))
            {
                const std::wstring name = it->path().filename().wstring();
                // Only the pictures this file makes (and a temporary one a crash left behind): nothing else in the folder.
                const bool ours = name.rfind(L"si-", 0) == 0 && (it->path().extension() == L".gif" || it->path().extension() == L".tmp");
                if (!ours)
                {
                    continue;
                }
                std::error_code tec;
                const auto written = std::filesystem::last_write_time(it->path(), tec);
                if (tec)
                {
                    continue;
                }
                const auto ageMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - written).count();
                if (ageMs > maxAgeMs)
                {
                    std::filesystem::remove(it->path(), tec); // a picture a notification still shows is held open: passed by
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the old pictures stay until the next prune.
            LogSwallowedException(L"PruneStatusIconPictures");
        }
    }
}
