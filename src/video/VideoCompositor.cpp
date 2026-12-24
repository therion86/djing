#include "VideoCompositor.h"
#include "core/Text.h"
#include <d3dcompiler.h>
#include <map>

namespace dj
{
using Microsoft::WRL::ComPtr;

namespace videonames
{
juce::StringArray blends()      { return { "Normal", "Addieren", "Multiplizieren", "Negativ mult.", "Aufhellen", "Abdunkeln", "Differenz" }; }
juce::StringArray effects()     { return { "Kein Effekt", "Invertieren", "Posterisieren", "Verpixeln", "RGB-Versatz", "Kanten", "Spiegeln", "Kaleidoskop", "Weichzeichnen", "Wellen", "Farbkreis", "Beat-Zoom" }; }
juce::StringArray masks()       { return { "Keine Maske", "Kreis", "Rechteck", "Raute", "Streifen" }; }
juce::StringArray transitions() { return { T8 ("Überblenden"), "Schnitt", "Wischen", "Kreis", T8 ("Über Schwarz") }; }
juce::StringArray strobeRates() { return { "1 Beat", "1/2 Beat", "1/4 Beat", "1/8 Beat" }; }
juce::StringArray autoswitch()  { return { "Videowechsel aus", "alle 16 Beats", "alle 32 Beats", "alle 64 Beats", "alle 128 Beats" }; }
}

namespace
{
const char* const shaderSource = R"(
cbuffer Layer : register (b0)
{
    float4 fromInfo, toInfo;        // Seitenverhältnis, Vierteldrehungen, vorhanden, -
    float mixAmount, opacity, scale, rotation;
    float2 offset; float aspect, pixel;
    float brightness, contrast, saturation, hue;
    float amount, maskSize, maskSoft, beat;
    int transition, blend, effect, mask;
    int fill, maskInvert, pad0, pad1;
};
Texture2D fromTexture : register (t0);
Texture2D toTexture : register (t1);
Texture2D below : register (t2);
SamplerState smooth : register (s0);

struct Vertex { float4 position : SV_Position; float2 uv : TEXCOORD0; };

Vertex vertexMain (uint id : SV_VertexID)
{
    Vertex v;
    v.uv = float2 ((id << 1) & 2, id & 2);
    v.position = float4 (v.uv * float2 (2, -2) + float2 (-1, 1), 0, 1);
    return v;
}

static const float pi = 3.14159265;

float4 sampleClip (Texture2D t, float4 info, float2 q)      // q: Bildmitte = 0, Bildhöhe = 1
{
    if (info.z < 0.5) return 0;
    float h = fill != 0 ? max (1, aspect / info.x) : min (1, aspect / info.x);
    float2 size = float2 (info.x * h, h), uv = q / size;
    float2 edge = min (size, float2 (aspect, 1)) * 0.5 - abs (q);
    float inside = saturate (min (edge.x, edge.y) / pixel + 0.5);
    // Vierteldrehungen aus der Videodatei
    uv = info.y == 1 ? float2 (uv.y, -uv.x) : info.y == 2 ? -uv : info.y == 3 ? float2 (-uv.y, uv.x) : uv;
    float4 c = t.SampleLevel (smooth, uv + 0.5, 0);
    return float4 (c.rgb, 1) * (c.a * inside);              // ab hier mit Alpha multipliziert
}

float4 source (float2 q)
{
    if (mixAmount >= 1) return sampleClip (toTexture, toInfo, q);
    float4 a = sampleClip (fromTexture, fromInfo, q), b = sampleClip (toTexture, toInfo, q);
    float k = mixAmount;
    if (transition == 1) k = step (0.5, k);
    if (transition == 2) k = saturate ((k * 1.1 - (q.x / aspect + 0.5)) / 0.1);
    if (transition == 3) k = saturate ((k * 1.1 - length (q) / length (float2 (aspect, 1) * 0.5)) / 0.1);
    if (transition == 4)
    {
        float cover = lerp (a.a, b.a, k);                   // schwarz, wo eines der Bilder liegt
        return float4 (a.rgb * saturate (1 - 2 * k) + b.rgb * saturate (2 * k - 1), max (cover, max (a.a * step (k, 0.5), b.a * step (0.5, k))));
    }
    return lerp (a, b, k);
}

float2 mirrored (float2 q) { float2 s = float2 (aspect, 1), t = abs (frac ((q / s + 0.5) * 0.5) * 2 - 1); return (0.5 - t) * -s; }

float4 withEffect (float2 q)
{
    float2 texel = float2 (pixel, pixel) * max (scale, 0.1);
    if (effect == 3)  { float s = lerp (0.008, 0.16, amount); q = (floor (q / s) + 0.5) * s; }
    if (effect == 6)  { q.x = amount <= 0.5 ? -abs (q.x) : abs (q.x); if (amount > 0.75 || amount < 0.25) q.y = -abs (q.y); }
    if (effect == 7)
    {
        float n = floor (3 + amount * 9), a = atan2 (q.y, q.x) + beat * 0.1, w = 2 * pi / n;
        a = abs (a - w * floor (a / w) - w * 0.5);
        q = mirrored (length (q) * float2 (cos (a), sin (a)));
    }
    if (effect == 9)  q += float2 (sin (q.y * 14 + beat * pi * 0.5), sin (q.x * 11 + beat * pi * 0.5)) * 0.06 * amount;
    if (effect == 11) q /= 1 + amount * 0.35 * pow (1 - frac (beat), 2);

    if (effect == 4)
    {
        float d = amount * 0.06;
        float4 r = source (q - float2 (d, 0)), g = source (q), b = source (q + float2 (d, 0));
        return float4 (r.r, g.g, b.b, max (r.a, max (g.a, b.a)));
    }
    if (effect == 5)
    {
        float d = lerp (0.001, 0.006, amount);
        float4 c = source (q);
        float3 gx = source (q + float2 (d, 0)).rgb - source (q - float2 (d, 0)).rgb, gy = source (q + float2 (0, d)).rgb - source (q - float2 (0, d)).rgb;
        return float4 (saturate (sqrt (gx * gx + gy * gy) * 2) * c.a, c.a);
    }
    if (effect == 8)
    {
        float4 sum = source (q);
        [loop] for (int i = 0; i < 32; ++i)                 // gleichmäßig verteilte Punkte auf einer Scheibe
        {
            float r = sqrt ((i + 0.5) / 32) * amount * 0.05, a = i * 2.39996;
            sum += source (q + r * float2 (cos (a), sin (a)));
        }
        return sum / 33;
    }
    return source (q);
}

float3 turnHue (float3 c, float angle)
{
    float s = sin (angle), k = cos (angle);
    float3 axis = 0.57735;
    return c * k + cross (axis, c) * s + axis * dot (axis, c) * (1 - k);
}

float maskValue (float2 q)
{
    if (mask == 0) return 1;
    float2 half_ = float2 (aspect, 1) * 0.5;
    float d = mask == 1 ? length (q) / 0.5 : mask == 2 ? max (abs (q.x) / half_.x, abs (q.y) / half_.y)
            : mask == 3 ? abs (q.x) / half_.x + abs (q.y) / half_.y : abs (frac ((q.x / aspect + 0.5) * 6) * 2 - 1);
    float soft = max (maskSoft * 0.5, pixel * 2);
    float m = saturate ((maskSize - d) / soft + 0.5) * (maskSize > 0 ? 1 : 0);
    return maskInvert != 0 ? 1 - m : m;
}

float4 layerMain (Vertex v) : SV_Target
{
    float3 base = below.Load (int3 (v.position.xy, 0)).rgb;
    float2 p = (v.uv - 0.5 - offset * 0.5) * float2 (aspect, 1);
    float s = sin (rotation), k = cos (rotation);
    float2 q = float2 (p.x * k + p.y * s, p.y * k - p.x * s) / max (scale, 0.001);

    float4 c = withEffect (q);
    float alpha = c.a * maskValue (q) * opacity;
    if (alpha <= 0) return float4 (base, 1);
    float3 rgb = c.rgb / max (c.a, 0.0001);
    if (effect == 1) rgb = lerp (rgb, 1 - rgb, saturate (amount * 2));
    if (effect == 2) { float n = lerp (12, 2, amount); rgb = floor (rgb * n + 0.5) / n; }
    float angle = hue + (effect == 10 ? beat * pi * 0.5 * (0.25 + amount * 2) : 0);
    if (angle != 0) rgb = turnHue (rgb, angle);
    rgb = lerp (dot (rgb, float3 (0.299, 0.587, 0.114)), rgb, saturation >= 0 ? 1 + saturation * 2 : 1 + saturation);
    rgb = (rgb - 0.5) * (contrast >= 0 ? 1 + contrast * 3 : 1 + contrast) + 0.5 + brightness;
    rgb = saturate (rgb);

    float3 m = rgb;
    if (blend == 1) m = base + rgb;
    if (blend == 2) m = base * rgb;
    if (blend == 3) m = 1 - (1 - base) * (1 - rgb);
    if (blend == 4) m = max (base, rgb);
    if (blend == 5) m = min (base, rgb);
    if (blend == 6) m = abs (base - rgb);
    return float4 (lerp (base, saturate (m), alpha), 1);
}

float4 finishMain (Vertex v) : SV_Target                    // opacity = Helligkeit, amount = Blitz
{
    return float4 (lerp (fromTexture.SampleLevel (smooth, v.uv, 0).rgb, 1, amount) * opacity, 1);
}

float4 showMain (Vertex v) : SV_Target
{
    // Beim starken Verkleinern über vier Punkte mitteln
    float2 d = float2 (ddx (v.uv.x), ddy (v.uv.y)) * 0.25;
    return (fromTexture.SampleLevel (smooth, v.uv + d, 0) + fromTexture.SampleLevel (smooth, v.uv - d, 0)
          + fromTexture.SampleLevel (smooth, v.uv + float2 (d.x, -d.y), 0) + fromTexture.SampleLevel (smooth, v.uv + float2 (-d.x, d.y), 0)) * 0.25;
}
)";

struct Constants
{
    float fromInfo[4], toInfo[4];
    float mix, opacity, scale, rotation;
    float offset[2], aspect, pixel;
    float brightness, contrast, saturation, hue;
    float amount, maskSize, maskSoft, beat;
    int transition, blend, effect, mask;
    int fill, maskInvert, pad[2];
};
static_assert (sizeof (Constants) % 16 == 0);
}

struct VideoCompositor::Pimpl
{
    struct Surface { ComPtr<ID3D11Texture2D> texture; ComPtr<ID3D11RenderTargetView> target; ComPtr<ID3D11ShaderResourceView> view; };

    bool makeSurface (Surface& s)
    {
        D3D11_TEXTURE2D_DESC d {};
        d.Width = (UINT) width; d.Height = (UINT) height; d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        auto* dev = gpu->device.Get();
        return SUCCEEDED (dev->CreateTexture2D (&d, nullptr, &s.texture)) && SUCCEEDED (dev->CreateRenderTargetView (s.texture.Get(), nullptr, &s.target))
            && SUCCEEDED (dev->CreateShaderResourceView (s.texture.Get(), nullptr, &s.view));
    }

    static bool compile (const char* entry, const char* target, ComPtr<ID3DBlob>& code, juce::String& error)
    {
        // Übersetzen dauert einige hundert Millisekunden, das Ergebnis gilt für jedes Gerät.
        static std::map<juce::String, ComPtr<ID3DBlob>> done;
        static juce::CriticalSection lock;
        const juce::ScopedLock sl (lock);
        if (const auto it = done.find (entry); it != done.end())
        {
            code = it->second;
            return true;
        }
        ComPtr<ID3DBlob> messages;
        if (SUCCEEDED (D3DCompile (shaderSource, std::strlen (shaderSource), "video", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &messages)))
        {
            done[entry] = code;
            return true;
        }
        error = messages != nullptr ? juce::String::fromUTF8 ((const char*) messages->GetBufferPointer()) : juce::String ("D3DCompile");
        return false;
    }

    bool init (juce::String& error)
    {
        auto* dev = gpu->device.Get();
        ComPtr<ID3DBlob> code;
        if (! compile ("vertexMain", "vs_4_0", code, error) || FAILED (dev->CreateVertexShader (code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vertex)))
            return false;
        for (auto [entry, shader] : { std::pair { "layerMain", std::addressof (layer) }, { "finishMain", std::addressof (final) }, { "showMain", std::addressof (display) } })
        {
            code.Reset();
            if (! compile (entry, "ps_4_0", code, error) || FAILED (dev->CreatePixelShader (code->GetBufferPointer(), code->GetBufferSize(), nullptr, shader->GetAddressOf())))
                return false;
        }
        D3D11_BUFFER_DESC b { sizeof (Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
        D3D11_SAMPLER_DESC s {};
        s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        s.MaxLOD = D3D11_FLOAT32_MAX;
        error = "Grafikspeicher";
        if (FAILED (dev->CreateBuffer (&b, nullptr, &buffer)) || FAILED (dev->CreateSamplerState (&s, &sampler))
            || ! makeSurface (canvas[0]) || ! makeSurface (canvas[1]) || ! makeSurface (result))
            return false;
        error.clear();
        return true;
    }

    void draw (ID3D11PixelShader* shader, ID3D11RenderTargetView* target, D3D11_VIEWPORT port, const Constants& c, std::array<ID3D11ShaderResourceView*, 3> views)
    {
        // Text und Dekoder benutzen denselben Kontext, daher jedes Mal alles setzen.
        auto* x = gpu->context.Get();
        x->ClearState();
        x->UpdateSubresource (buffer.Get(), 0, nullptr, &c, 0, 0);
        x->OMSetRenderTargets (1, &target, nullptr);
        x->RSSetViewports (1, &port);
        x->IASetPrimitiveTopology (D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        x->VSSetShader (vertex.Get(), nullptr, 0);
        x->PSSetShader (shader, nullptr, 0);
        x->PSSetConstantBuffers (0, 1, buffer.GetAddressOf());
        x->PSSetSamplers (0, 1, sampler.GetAddressOf());
        x->PSSetShaderResources (0, 3, views.data());
        x->Draw (3, 0);
        x->ClearState();
    }

    D3D11_VIEWPORT whole() const { return { 0.0f, 0.0f, (float) width, (float) height, 0.0f, 1.0f }; }

    std::shared_ptr<Gpu> gpu;
    int width = 0, height = 0;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> layer, final, display;
    ComPtr<ID3D11Buffer> buffer;
    ComPtr<ID3D11SamplerState> sampler;
    Surface canvas[2], result;
    int current = 0;
};

VideoCompositor::VideoCompositor (std::unique_ptr<Pimpl> x) : p (std::move (x)) {}
VideoCompositor::~VideoCompositor() = default;
int VideoCompositor::getWidth() const               { return p->width; }
int VideoCompositor::getHeight() const              { return p->height; }
ID3D11Texture2D* VideoCompositor::getCanvas() const { return p->canvas[p->current].texture.Get(); }
ID3D11Texture2D* VideoCompositor::getResult() const { return p->result.texture.Get(); }

void VideoCompositor::warmUp()
{
    ComPtr<ID3DBlob> code;
    juce::String error;
    Pimpl::compile ("vertexMain", "vs_4_0", code, error);
    for (auto* entry : { "layerMain", "finishMain", "showMain" })
        Pimpl::compile (entry, "ps_4_0", code, error);
}

ID3D11ShaderResourceView* VideoCompositor::getResultView() const { return p->result.view.Get(); }

std::unique_ptr<VideoCompositor> VideoCompositor::create (std::shared_ptr<Gpu> gpu, int width, int height, juce::String& error)
{
    auto x = std::make_unique<Pimpl>();
    x->gpu = std::move (gpu);
    x->width = width;
    x->height = height;
    if (! x->init (error))
        return nullptr;
    return std::unique_ptr<VideoCompositor> (new VideoCompositor (std::move (x)));
}

void VideoCompositor::begin()
{
    constexpr float black[] { 0.0f, 0.0f, 0.0f, 1.0f };
    p->current = 0;
    p->gpu->context->ClearRenderTargetView (p->canvas[0].target.Get(), black);
}

void VideoCompositor::add (const LayerInput& in, double beat)
{
    const auto& l = in.look;
    const bool a = in.from.view != nullptr && in.mix < 1.0f, b = in.to.view != nullptr;
    if ((! a && ! b) || l.opacity <= 0.0f)
        return;
    const auto info = [] (float (&out)[4], const ClipPlayer::Frame& f)
    {
        out[0] = (f.quarterTurns & 1) != 0 ? 1.0f / f.aspect : f.aspect;
        out[1] = (float) f.quarterTurns;
        out[2] = f.view != nullptr ? 1.0f : 0.0f;
    };
    Constants c {};
    info (c.fromInfo, in.from);
    info (c.toInfo, in.to);
    c.mix = in.mix;
    c.opacity = l.opacity;
    c.scale = l.scale;
    c.rotation = juce::degreesToRadians (l.rotation);
    c.offset[0] = l.x;
    c.offset[1] = l.y;
    c.aspect = (float) p->width / (float) p->height;
    c.pixel = 1.0f / ((float) p->height * juce::jmax (l.scale, 0.001f));
    c.brightness = l.brightness;
    c.contrast = l.contrast;
    c.saturation = l.saturation;
    c.hue = juce::degreesToRadians (l.hue);
    c.amount = l.amount;
    c.maskSize = l.maskSize;
    c.maskSoft = l.maskSoft;
    c.beat = (float) std::fmod (beat, 4096.0);
    c.transition = in.transition;
    c.blend = l.blend;
    c.effect = l.effect;
    c.mask = l.mask;
    c.fill = l.fill ? 1 : 0;
    c.maskInvert = l.maskInvert ? 1 : 0;
    const int next = 1 - p->current;
    p->draw (p->layer.Get(), p->canvas[next].target.Get(), p->whole(), c, { in.from.view, in.to.view, p->canvas[p->current].view.Get() });
    p->current = next;
}

void VideoCompositor::finish (float level, float flash)
{
    Constants c {};
    c.opacity = level;
    c.amount = flash;
    p->draw (p->final.Get(), p->result.target.Get(), p->whole(), c, { p->canvas[p->current].view.Get(), nullptr, nullptr });
}

void VideoCompositor::show (ID3D11RenderTargetView* target, int w, int h)
{
    constexpr float black[] { 0.0f, 0.0f, 0.0f, 1.0f };
    p->gpu->context->ClearRenderTargetView (target, black);
    const float k = juce::jmin ((float) w / (float) p->width, (float) h / (float) p->height), pw = (float) p->width * k, ph = (float) p->height * k;
    p->draw (p->display.Get(), target, { ((float) w - pw) * 0.5f, ((float) h - ph) * 0.5f, pw, ph, 0.0f, 1.0f }, {}, { p->result.view.Get(), nullptr, nullptr });
}

//==============================================================================
ImageReader::ImageReader (std::shared_ptr<Gpu> g, int w, int h) : gpu (std::move (g)), width (w), height (h)
{
    D3D11_TEXTURE2D_DESC d {};
    d.Width = (UINT) w; d.Height = (UINT) h; d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED (gpu->device->CreateTexture2D (&d, nullptr, &target)) || FAILED (gpu->device->CreateRenderTargetView (target.Get(), nullptr, &view)))
        return;
    d.BindFlags = 0;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    gpu->device->CreateTexture2D (&d, nullptr, &staging);
}

bool ImageReader::request (VideoCompositor& c)
{
    if (pending || staging == nullptr)
        return false;
    c.show (view.Get(), width, height);
    finish();
    return true;
}

void ImageReader::finish()
{
    gpu->context->CopyResource (staging.Get(), target.Get());
    pending = true;
}

juce::Image ImageReader::poll (bool wait)
{
    D3D11_MAPPED_SUBRESOURCE map {};
    if (! pending)
        return {};
    const auto result = gpu->context->Map (staging.Get(), 0, D3D11_MAP_READ, wait ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &map);
    if (result == DXGI_ERROR_WAS_STILL_DRAWING)
        return {};
    pending = false;
    if (FAILED (result))
        return {};
    // Im Arbeitsspeicher liegendes Bild: darf auf den Message-Thread weitergegeben werden.
    juce::Image image (juce::SoftwareImageType().create (juce::Image::RGB, width, height, false));
    {
        juce::Image::BitmapData out (image, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < height; ++y)
        {
            const auto* s = static_cast<const std::uint8_t*> (map.pData) + (size_t) y * map.RowPitch;
            auto* d = out.getLinePointer (y);
            for (int x = 0; x < width; ++x, s += 4, d += out.pixelStride)
                reinterpret_cast<juce::PixelRGB*> (d)->setARGB (255, s[2], s[1], s[0]);
        }
    }
    gpu->context->Unmap (staging.Get(), 0);
    return image;
}
}
