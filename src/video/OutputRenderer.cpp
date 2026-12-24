#include "OutputRenderer.h"
#include "core/Text.h"
#include <windows.h>
#include <d3d11_4.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfmediaengine.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <atomic>

namespace dj
{
using Microsoft::WRL::ComPtr;


namespace
{
/** Meldungen der Media Engine kommen auf fremden Threads. */
struct EngineEvents : Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMFMediaEngineNotify>
{
    STDMETHODIMP EventNotify (DWORD event, DWORD_PTR, DWORD) override
    {
        if (event == MF_MEDIA_ENGINE_EVENT_ERROR)
            failed = true;
        return S_OK;
    }
    std::atomic<bool> failed { false };
};

D2D1_COLOR_F black (float alpha) { return { 0.0f, 0.0f, 0.0f, alpha }; }
}

struct OutputRenderer::Pimpl
{
    explicit Pimpl (ID3D11Device* shared)
    {
        mfOk = SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_LITE));
        if (shared != nullptr)
        {
            device = shared;
            device->GetImmediateContext (&context);
            createText();
            return;
        }
        const auto create = [this] (D3D_DRIVER_TYPE type, UINT flags)
        {
            return SUCCEEDED (D3D11CreateDevice (nullptr, type, nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
        };
        if (! create (D3D_DRIVER_TYPE_HARDWARE, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT)
            && ! create (D3D_DRIVER_TYPE_HARDWARE, D3D11_CREATE_DEVICE_BGRA_SUPPORT) && ! create (D3D_DRIVER_TYPE_WARP, D3D11_CREATE_DEVICE_BGRA_SUPPORT))
            return;

        // Die Videodekodierung benutzt das Gerät von eigenen Threads aus.
        if (ComPtr<ID3D11Multithread> mt; SUCCEEDED (context.As (&mt)))
            mt->SetMultithreadProtected (TRUE);
        createText();
    }

    void createText()
    {
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<ID2D1Factory1> d2d;
        ComPtr<ID2D1Device> d2dDevice;
        ready = SUCCEEDED (device.As (&dxgi))
             && SUCCEEDED (D2D1CreateFactory (D2D1_FACTORY_TYPE_MULTI_THREADED, IID_PPV_ARGS (&d2d)))
             && SUCCEEDED (d2d->CreateDevice (dxgi.Get(), &d2dDevice))
             && SUCCEEDED (d2dDevice->CreateDeviceContext (D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &dc))
             && SUCCEEDED (DWriteCreateFactory (DWRITE_FACTORY_TYPE_SHARED, __uuidof (IDWriteFactory), reinterpret_cast<IUnknown**> (dwrite.GetAddressOf())))
             && SUCCEEDED (dc->CreateSolidColorBrush (black (1.0f), &brush));
    }

    ~Pimpl()
    {
        closeVideo();
        if (mfOk) MFShutdown();
    }

    //==============================================================================
    void closeVideo()
    {
        if (engine != nullptr) engine->Shutdown();
        engine.Reset();
        events.Reset();
        manager.Reset();
        videoTexture.Reset();
        background.Reset();
    }

    void openBackground()
    {
        closeVideo();
        const auto& file = look.background;
        if (file == juce::File())
            return;
        const bool ok = file.existsAsFile() && (isVideoFile (file) ? openVideo (file) : openImage (file));
        if (! ok)
            error = T8 ("Hintergrund lässt sich nicht öffnen: ") + file.getFileName();
    }

    bool openVideo (const juce::File& file)
    {
        ComPtr<IMFMediaEngineClassFactory> factory;
        ComPtr<IMFAttributes> attributes;
        ComPtr<IMFByteStream> stream;
        UINT token = 0;
        events = Microsoft::WRL::Make<EngineEvents>();
        if (FAILED (CoCreateInstance (CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_ALL, IID_PPV_ARGS (&factory)))
            || FAILED (MFCreateDXGIDeviceManager (&token, &manager)) || FAILED (manager->ResetDevice (device.Get(), token))
            || FAILED (MFCreateAttributes (&attributes, 3))
            || FAILED (attributes->SetUnknown (MF_MEDIA_ENGINE_CALLBACK, events.Get()))
            || FAILED (attributes->SetUnknown (MF_MEDIA_ENGINE_DXGI_MANAGER, manager.Get()))
            || FAILED (attributes->SetUINT32 (MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM))
            // FORCEMUTE: Der Ton des Videos darf nie auf die Anlage gelangen.
            || FAILED (factory->CreateInstance (MF_MEDIA_ENGINE_FORCEMUTE, attributes.Get(), &engine)))
            return false;

        // Als Datenstrom statt als URL, damit Sonderzeichen im Pfad keine Rolle spielen.
        ComPtr<IMFMediaEngineEx> ex;
        if (FAILED (MFCreateFile (MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE, file.getFullPathName().toWideCharPointer(), &stream))
            || FAILED (engine.As (&ex)))
            return false;
        const auto url = SysAllocString (file.getFullPathName().toWideCharPointer());
        const auto result = ex->SetSourceFromByteStream (stream.Get(), url);
        SysFreeString (url);
        engine->SetLoop (TRUE);
        return SUCCEEDED (result) && SUCCEEDED (engine->Play());
    }

    bool openImage (const juce::File& file)
    {
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        UINT w = 0, h = 0;
        if (FAILED (CoCreateInstance (CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS (&wic)))
            || FAILED (wic->CreateDecoderFromFilename (file.getFullPathName().toWideCharPointer(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))
            || FAILED (decoder->GetFrame (0, &frame)) || FAILED (frame->GetSize (&w, &h)) || w == 0 || h == 0)
            return false;

        ComPtr<IWICBitmapSource> source = frame;
        if (const double scale = 4096.0 / juce::jmax (w, h); scale < 1.0)
        {
            ComPtr<IWICBitmapScaler> scaler;
            if (FAILED (wic->CreateBitmapScaler (&scaler))
                || FAILED (scaler->Initialize (frame.Get(), juce::jmax (1u, (UINT) (w * scale)), juce::jmax (1u, (UINT) (h * scale)), WICBitmapInterpolationModeFant)))
                return false;
            source = scaler;
        }
        if (FAILED (wic->CreateFormatConverter (&converter))
            || FAILED (converter->Initialize (source.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))
            || FAILED (dc->CreateBitmapFromWicBitmap (converter.Get(), nullptr, &background)))
            return false;
        const auto size = background->GetSize();
        aspect = size.width / size.height;
        return true;
    }

    bool fetchVideoFrame()
    {
        if (events != nullptr && events->failed.exchange (false))
        {
            error = T8 ("Video kann nicht abgespielt werden (Format oder Codec fehlt): ") + look.background.getFileName();
            closeVideo();
            return true;
        }
        LONGLONG time = 0;
        if (engine == nullptr || engine->OnVideoStreamTick (&time) != S_OK)
            return false;

        DWORD w = 0, h = 0, ax = 0, ay = 0;
        if (FAILED (engine->GetNativeVideoSize (&w, &h)) || w == 0 || h == 0)
            return false;
        D3D11_TEXTURE2D_DESC d {};
        if (videoTexture != nullptr) videoTexture->GetDesc (&d);
        if (d.Width != w || d.Height != h)
        {
            background.Reset();
            videoTexture.Reset();
            d = {};
            d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1;
            d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            d.SampleDesc.Count = 1;
            d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            ComPtr<IDXGISurface> surface;
            const auto props = D2D1::BitmapProperties1 (D2D1_BITMAP_OPTIONS_NONE, { DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE });
            if (FAILED (device->CreateTexture2D (&d, nullptr, &videoTexture)) || FAILED (videoTexture.As (&surface))
                || FAILED (dc->CreateBitmapFromDxgiSurface (surface.Get(), props, &background)))
                return false;
        }
        aspect = SUCCEEDED (engine->GetVideoAspectRatio (&ax, &ay)) && ax > 0 && ay > 0 ? (float) ax / (float) ay : (float) w / (float) h;
        const RECT all { 0, 0, (LONG) w, (LONG) h };
        const MFARGB border { 0, 0, 0, 255 };
        return SUCCEEDED (engine->TransferVideoFrame (videoTexture.Get(), nullptr, &all, &border));
    }

    //==============================================================================
    ComPtr<IDWriteTextLayout> makeLayout (const juce::String& text, float size, bool bold, float maxWidth, float maxHeight)
    {
        ComPtr<IDWriteTextLayout> layout;
        const auto wide = text.toWideCharPointer();
        const auto length = (UINT32) wcslen (wide);
        for (float shrink = 1.0f; length > 0; shrink -= 0.05f)
        {
            ComPtr<IDWriteTextFormat> format;
            layout.Reset();
            if (FAILED (dwrite->CreateTextFormat (L"Segoe UI", nullptr, bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_SEMI_LIGHT, DWRITE_FONT_STYLE_NORMAL,
                                                  DWRITE_FONT_STRETCH_NORMAL, size * shrink, L"de-de", &format)))
                return {};
            format->SetTextAlignment (look.horizontal == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER : look.horizontal == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
            // Lange Titel werden erst kleiner, dann umbrochen, zuletzt gekürzt.
            const bool wrap = shrink < 0.65f;
            format->SetWordWrapping (wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
            if (FAILED (dwrite->CreateTextLayout (wide, length, format.Get(), maxWidth, maxHeight, &layout)))
                return {};
            DWRITE_TEXT_METRICS m {};
            layout->GetMetrics (&m);
            if (m.widthIncludingTrailingWhitespace <= maxWidth && ! wrap)
                break;
            if (wrap)
            {
                DWRITE_TRIMMING trimming { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                ComPtr<IDWriteInlineObject> sign;
                dwrite->CreateEllipsisTrimmingSign (format.Get(), &sign);
                layout->SetTrimming (&trimming, sign.Get());
                break;
            }
        }
        return layout;
    }

    void updateCover()
    {
        cover.Reset();
        if (! shown.cover.isValid())
            return;
        const auto image = shown.cover.convertedToFormat (juce::Image::ARGB);
        const juce::Image::BitmapData data (image, juce::Image::BitmapData::readOnly);
        const auto props = D2D1::BitmapProperties1 (D2D1_BITMAP_OPTIONS_NONE, { DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED });
        dc->CreateBitmap ({ (UINT32) data.width, (UINT32) data.height }, data.data, (UINT32) data.lineStride, props, &cover);
    }

    void drawText (float w, float h)
    {
        if (shown.isEmpty() || alpha <= 0.0f)
            return;
        const float margin = 0.06f * juce::jmin (w, h), base = juce::jmin (w * 0.05f, h * 0.075f) * (w < h ? 1.5f : 1.0f) * (float) look.textSize;
        const bool withCover = look.cover && cover != nullptr, above = withCover && (look.horizontal == 1 || w < h);
        const float coverSize = withCover ? juce::jmin (base * (above ? 5.0f : 2.6f), 0.5f * juce::jmin (w, h)) : 0.0f, gap = withCover ? base * 0.5f : 0.0f;
        const float width = w - 2.0f * margin - (withCover && ! above ? coverSize + gap : 0.0f), maxHeight = h * 0.22f;

        ComPtr<IDWriteTextLayout> lines[2];
        if (look.singleLine)
        {
            const auto separator = shown.artist.isNotEmpty() && shown.title.isNotEmpty() ? T8 (" – ") : juce::String();
            lines[0] = makeLayout (shown.artist + separator + shown.title, base, true, width, maxHeight);
        }
        else
        {
            lines[0] = makeLayout (shown.artist, base, true, width, maxHeight);
            lines[1] = makeLayout (shown.title, base * 0.85f, false, width, maxHeight);
        }
        float heights[2] {}, textHeight = 0.0f;
        for (int i = 0; i < 2; ++i)
            if (lines[i] != nullptr)
            {
                DWRITE_TEXT_METRICS m {};
                lines[i]->GetMetrics (&m);
                heights[i] = juce::jmin (m.height, maxHeight);
                textHeight += heights[i];
            }

        const float block = above ? coverSize + gap + textHeight : juce::jmax (coverSize, textHeight);
        const float top = look.vertical == 0 ? margin : look.vertical == 1 ? (h - block) * 0.5f : h - margin - block;
        float x = margin, y = top;
        if (withCover)
        {
            const float cx = ! above && look.horizontal != 2 ? margin
                           : look.horizontal == 1 ? (w - coverSize) * 0.5f : look.horizontal == 2 ? w - margin - coverSize : margin;
            const auto s = cover->GetSize();
            const float k = coverSize / juce::jmax (s.width, s.height), cw = s.width * k, ch = s.height * k;
            const float ox = cx + (coverSize - cw) * 0.5f, oy = top + (coverSize - ch) * 0.5f;
            dc->DrawBitmap (cover.Get(), D2D1::RectF (ox, oy, ox + cw, oy + ch), alpha, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
        }
        if (above)          y += coverSize + gap;
        else if (withCover) { y += (block - textHeight) * 0.5f; if (look.horizontal != 2) x += coverSize + gap; }
        else                y += (block - textHeight) * 0.5f;

        for (int i = 0; i < 2; ++i)
        {
            if (lines[i] == nullptr)
                continue;
            // Weicher dunkler Rand, damit der Text auf jedem Hintergrund lesbar bleibt.
            const float r = base * 0.05f;
            brush->SetColor (black (0.22f * alpha));
            for (auto [dx, dy] : { std::pair { -1.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, -1.0f }, { 0.0f, 1.0f }, { 0.7f, 0.7f }, { -0.7f, 0.7f }, { 0.7f, -0.7f }, { -0.7f, -0.7f }, { 1.4f, 1.4f } })
                dc->DrawTextLayout ({ x + dx * r, y + dy * r }, lines[i].Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            const auto c = look.textColour;
            brush->SetColor ({ c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), alpha });
            dc->DrawTextLayout ({ x, y }, lines[i].Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            y += heights[i];
        }
    }

    bool draw (ID3D11Texture2D* target, bool textOnly = false)
    {
        ComPtr<IDXGISurface> surface;
        ComPtr<ID2D1Bitmap1> bitmap;
        const auto props = D2D1::BitmapProperties1 (D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, { DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE });
        if (FAILED (target->QueryInterface (IID_PPV_ARGS (&surface))) || FAILED (dc->CreateBitmapFromDxgiSurface (surface.Get(), props, &bitmap)))
            return false;
        dc->SetTarget (bitmap.Get());
        dc->SetTextAntialiasMode (D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        dc->BeginDraw();
        if (! textOnly) dc->Clear (black (1.0f));
        const auto size = bitmap->GetSize();
        if (background != nullptr && ! textOnly)
        {
            const bool byWidth = (size.width / size.height > aspect) == look.fill;
            const float bw = byWidth ? size.width : size.height * aspect, bh = byWidth ? size.width / aspect : size.height;
            const float x = (size.width - bw) * 0.5f, y = (size.height - bh) * 0.5f;
            dc->DrawBitmap (background.Get(), D2D1::RectF (x, y, x + bw, y + bh), 1.0f, D2D1_INTERPOLATION_MODE_LINEAR);
            brush->SetColor (black ((float) look.dim));
            dc->FillRectangle (D2D1::RectF (0.0f, 0.0f, size.width, size.height), brush.Get());
        }
        drawText (size.width, size.height);
        const auto result = dc->EndDraw();
        dc->SetTarget (nullptr);
        return SUCCEEDED (result);
    }

    bool mfOk = false, ready = false, dirty = true;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID2D1DeviceContext> dc;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteFactory> dwrite;
    ComPtr<ID2D1Bitmap1> background, cover;
    ComPtr<ID3D11Texture2D> videoTexture;
    ComPtr<IMFDXGIDeviceManager> manager;
    ComPtr<IMFMediaEngine> engine;
    ComPtr<EngineEvents> events;
    float aspect = 1.0f, alpha = 0.0f;
    OutputLook look;
    OutputText shown, next;
    bool changing = false;
    juce::String error;
};

OutputRenderer::OutputRenderer() : p (std::make_unique<Pimpl> (nullptr)) {}
OutputRenderer::OutputRenderer (ID3D11Device* d) : p (std::make_unique<Pimpl> (d)) {}
OutputRenderer::~OutputRenderer() = default;
bool OutputRenderer::isReady() const           { return p->ready; }
ID3D11Device* OutputRenderer::getDevice() const { return p->device.Get(); }
bool OutputRenderer::hasVideo() const          { return p->engine != nullptr; }
juce::String OutputRenderer::takeError()       { return std::exchange (p->error, {}); }
bool OutputRenderer::draw (ID3D11Texture2D* t) { p->dirty = false; return p->draw (t); }
bool OutputRenderer::drawOver (ID3D11Texture2D* t) { p->dirty = false; return p->shown.isEmpty() || p->alpha <= 0.0f || p->draw (t, true); }

void OutputRenderer::setLook (const OutputLook& l)
{
    const bool reopen = l.background != p->look.background;
    p->look = l;
    p->dirty = true;
    if (reopen)
        p->openBackground();
}

void OutputRenderer::setText (const OutputText& t)
{
    // Trifft nur das Cover nach, wird es ohne Überblendung ergänzt.
    if (! p->changing && t.artist == p->shown.artist && t.title == p->shown.title)
    {
        p->shown = t;
        p->updateCover();
        p->dirty = true;
        return;
    }
    p->next = t;
    p->changing = true;
}

bool OutputRenderer::advance (double seconds)
{
    bool redraw = p->fetchVideoFrame() || p->dirty;
    if (p->changing)
    {
        p->alpha -= (float) (seconds / 0.4);
        if (p->alpha <= 0.0f)
        {
            p->alpha = 0.0f;
            p->shown = p->next;
            p->changing = false;
            p->updateCover();
        }
        redraw = true;
    }
    else if (p->alpha < 1.0f && ! p->shown.isEmpty())
    {
        p->alpha = juce::jmin (1.0f, p->alpha + (float) (seconds / 0.6));
        redraw = true;
    }
    return redraw;
}

juce::Image OutputRenderer::renderToImage (int w, int h)
{
    D3D11_TEXTURE2D_DESC d {};
    d.Width = (UINT) w; d.Height = (UINT) h; d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target, staging;
    if (FAILED (p->device->CreateTexture2D (&d, nullptr, &target)) || ! draw (target.Get()))
        return {};
    d.BindFlags = 0;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    D3D11_MAPPED_SUBRESOURCE map {};
    if (FAILED (p->device->CreateTexture2D (&d, nullptr, &staging)))
        return {};
    p->context->CopyResource (staging.Get(), target.Get());
    if (FAILED (p->context->Map (staging.Get(), 0, D3D11_MAP_READ, 0, &map)))
        return {};
    juce::Image image (juce::Image::RGB, w, h, false);
    juce::Image::BitmapData out (image, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const auto* s = static_cast<const std::uint8_t*> (map.pData) + (size_t) y * map.RowPitch + (size_t) x * 4;
            out.setPixelColour (x, y, juce::Colour (s[2], s[1], s[0]));
        }
    p->context->Unmap (staging.Get(), 0);
    return image;
}
}
