#include "MappingRenderer.h"
#include "core/Text.h"
#include <d3dcompiler.h>

namespace dj
{
using Microsoft::WRL::ComPtr;

namespace
{
const char* const shaderSource = R"(
cbuffer Slice : register (b0)
{
    float4 crop;
    float4 blendEdges;                  // links, oben, rechts, unten
    float4 gain;                        // Farbe mal Helligkeit
    float2 screen; float gamma; int turns;
    int flipX, flipY; float2 pad;
};
Texture2D picture : register (t0);
Texture2D maskTexture : register (t1);
SamplerState smooth : register (s0);

struct Vertex { float4 position : SV_Position; float2 uv : TEXCOORD0; };

Vertex vertexMain (float4 position : POSITION, float2 uv : TEXCOORD0)
{
    Vertex v;
    v.position = position;
    v.uv = uv;
    return v;
}

float ramp (float x)
{
    x = saturate (x);
    float light = x < 0.5 ? 2 * x * x : 1 - 2 * (1 - x) * (1 - x);
    return pow (max (light, 0), 1 / gamma);
}

float4 pixelMain (Vertex v) : SV_Target
{
    float2 p = v.uv - 0.5;
    if (turns == 1) p = float2 (p.y, -p.x);
    if (turns == 2) p = -p;
    if (turns == 3) p = float2 (-p.y, p.x);
    if (flipX != 0) p.x = -p.x;
    if (flipY != 0) p.y = -p.y;
    float2 uv = crop.xy + (p + 0.5) * crop.zw;
    float2 dx = ddx (uv) * 0.25, dy = ddy (uv) * 0.25;
    float3 c = (picture.SampleLevel (smooth, uv + dx + dy, 0).rgb + picture.SampleLevel (smooth, uv - dx - dy, 0).rgb
              + picture.SampleLevel (smooth, uv + dx - dy, 0).rgb + picture.SampleLevel (smooth, uv - dx + dy, 0).rgb) * 0.25;

    float k = 1;
    if (blendEdges.x > 0) k *= ramp (v.uv.x / blendEdges.x);
    if (blendEdges.y > 0) k *= ramp (v.uv.y / blendEdges.y);
    if (blendEdges.z > 0) k *= ramp ((1 - v.uv.x) / blendEdges.z);
    if (blendEdges.w > 0) k *= ramp ((1 - v.uv.y) / blendEdges.w);
    k *= maskTexture.SampleLevel (smooth, v.position.xy / screen, 0).r;

    float2 inside = min (v.uv, 1 - v.uv) / max (fwidth (v.uv), 0.000001) + 0.5;     // glatte Kanten
    return float4 (saturate (c * gain.rgb) * k, saturate (min (inside.x, inside.y)));
}
)";

struct Constants
{
    float crop[4], blend[4], gain[4];
    float screen[2], gamma;
    int turns, flipX, flipY;
    float pad[2];
};
static_assert (sizeof (Constants) % 16 == 0);
struct MeshVertex { float x, y, z, w, u, v; };
constexpr int cells = 32, vertsPerSlice = cells * cells * 6;

/** Testbilder ohne Grafikkarte zeichnen: Der Render-Thread darf nicht auf JUCEs Oberflächen-Gerät zugreifen. */
juce::Image drawPattern (int kind, int w, int h, const juce::String& label, juce::Colour colour)
{
    juce::Image image (juce::SoftwareImageType().create (juce::Image::ARGB, w, h, true));
    juce::Graphics g (image);
    const auto area = image.getBounds();
    const auto font = [h] (float size) { return juce::Font (juce::FontOptions ("Segoe UI", (float) h * size, juce::Font::bold)); };
    g.fillAll (juce::Colours::black);
    if (kind == 1)
    {
        const float step = (float) h / 12.0f, cx = (float) w * 0.5f, cy = (float) h * 0.5f, line = juce::jmax (1.0f, (float) h / 540.0f);
        g.setColour (juce::Colour (0xff7a8594));
        for (int i = -(int) (cx / step); i <= (int) (cx / step); ++i) g.fillRect (cx + (float) i * step - line * 0.5f, 0.0f, line, (float) h);
        for (int i = -6; i <= 6; ++i)                                 g.fillRect (0.0f, juce::jlimit (0.0f, (float) h - line, cy + (float) i * step - line * 0.5f), (float) w, line);
        g.setColour (juce::Colours::white);
        const float r = (float) h * 0.45f;
        g.drawEllipse (cx - r, cy - r, r * 2.0f, r * 2.0f, line * 2.0f);
        g.drawLine (0.0f, 0.0f, (float) w, (float) h, line);
        g.drawLine ((float) w, 0.0f, 0.0f, (float) h, line);
        g.setColour (juce::Colour (0xff2fc4b2));
        g.drawRect (area, juce::roundToInt (line * 4.0f));
        g.setColour (juce::Colours::black);
        g.fillRect (area.withSizeKeepingCentre (juce::roundToInt ((float) h * 0.7f), h / 9));
        g.setColour (juce::Colours::white);
        g.setFont (font (0.06f));
        g.drawText (label, area, juce::Justification::centred);
    }
    else if (kind == 2)
    {
        g.fillAll (colour.withMultipliedBrightness (0.35f));
        g.setColour (colour);
        g.drawRect (area, h / 40);
        g.setColour (juce::Colours::white);
        g.setFont (font (0.14f));
        g.drawFittedText (label, area.reduced (h / 12), juce::Justification::centred, 3, 0.5f);
        g.setFont (font (0.09f));
        g.drawText ("oben", area.withHeight (h / 5), juce::Justification::centred);
    }
    else if (kind == 3) g.fillAll (juce::Colours::white);
    else if (kind == 4)
    {
        static const juce::uint32 bars[] { 0xffffffff, 0xffffff00, 0xff00ffff, 0xff00ff00, 0xffff00ff, 0xffff0000, 0xff0000ff, 0xff000000 };
        for (int i = 0; i < 8; ++i)
        {
            g.setColour (juce::Colour (bars[i]));
            g.fillRect (juce::Rectangle<int>::leftTopRightBottom (w * i / 8, 0, w * (i + 1) / 8, h));
        }
    }
    else if (kind == 5)
    {
        g.setGradientFill (juce::ColourGradient::horizontal (juce::Colours::black, 0.0f, juce::Colours::white, (float) w));
        g.fillRect (area);
    }
    else if (kind == 6)
    {
        g.setColour (juce::Colours::white);
        const int size = juce::jmax (1, h / 12);
        for (int y = 0; y * size < h; ++y)
            for (int x = y % 2; x * size < w; x += 2) g.fillRect (x * size, y * size, size, size);
    }
    return image;
}

/** Deckbild aller Masken in halber Auflösung. */
juce::Image drawMasks (const std::vector<MappingMask>& masks, int w, int h)
{
    const auto make = [w, h] { return juce::Image (juce::SoftwareImageType().create (juce::Image::SingleChannel, w, h, true)); };
    juce::Image result = make();
    {
        juce::Image::BitmapData d (result, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < h; ++y) std::memset (d.getLinePointer (y), 255, (size_t) w);
    }
    for (auto& m : masks)
    {
        if (! m.enabled || m.points.size() < 3)
            continue;
        juce::Path path;
        for (size_t i = 0; i < m.points.size(); ++i)
        {
            const auto p = juce::Point<float> (m.points[i].x * (float) w, m.points[i].y * (float) h);
            if (i == 0) path.startNewSubPath (p); else path.lineTo (p);
        }
        path.closeSubPath();
        auto one = make();
        {
            juce::Graphics g (one);
            g.setColour (juce::Colours::white);
            g.fillPath (path);
        }
        if (const int radius = juce::roundToInt (m.feather * (float) h * 0.5f); radius > 0)
        {
            // Zweimal gleitender Mittelwert je Richtung: dreieckiger, weicher Verlauf unabhängig vom Radius gleich schnell
            juce::Image::BitmapData d (one, juce::Image::BitmapData::readWrite);
            std::vector<juce::uint8> line ((size_t) juce::jmax (w, h));
            const auto blur = [&] (juce::uint8* start, int count, int step)
            {
                for (int i = 0; i < count; ++i) line[(size_t) i] = start[i * step];
                int sum = 0;
                const auto at = [&] (int i) { return (int) line[(size_t) juce::jlimit (0, count - 1, i)]; };
                for (int i = -radius; i <= radius; ++i) sum += at (i);
                for (int i = 0; i < count; ++i)
                {
                    start[i * step] = (juce::uint8) (sum / (2 * radius + 1));
                    sum += at (i + radius + 1) - at (i - radius);
                }
            };
            for (int pass = 0; pass < 2; ++pass)
            {
                for (int y = 0; y < h; ++y) blur (d.getLinePointer (y), w, d.pixelStride);
                for (int x = 0; x < w; ++x) blur (d.getPixelPointer (x, 0), h, d.lineStride);
            }
        }
        const juce::Image::BitmapData s (one, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData d (result, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const int v = *s.getPixelPointer (x, y);
                auto& out = *d.getPixelPointer (x, y);
                out = (juce::uint8) (out * (m.showInside ? v : 255 - v) / 255);
            }
    }
    return result;
}
}

struct MappingRenderer::Pimpl
{
    struct Slot
    {
        MappingScreen screen;
        int width = 0, height = 0;
        bool valid = false;
        ComPtr<ID3D11Buffer> mesh;
        ComPtr<ID3D11ShaderResourceView> mask;
    };

    ComPtr<ID3D11ShaderResourceView> upload (const juce::Image& image)
    {
        const juce::Image::BitmapData d (image, juce::Image::BitmapData::readOnly);
        const bool single = image.getFormat() == juce::Image::SingleChannel;
        D3D11_TEXTURE2D_DESC t {};
        t.Width = (UINT) d.width; t.Height = (UINT) d.height; t.MipLevels = t.ArraySize = 1;
        t.Format = single ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
        t.SampleDesc.Count = 1;
        t.Usage = D3D11_USAGE_IMMUTABLE;
        t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA data { d.data, (UINT) d.lineStride, 0 };
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> view;
        if (SUCCEEDED (gpu->device->CreateTexture2D (&t, &data, &texture)))
            gpu->device->CreateShaderResourceView (texture.Get(), nullptr, &view);
        return view;
    }

    ID3D11ShaderResourceView* pattern (int kind, int w, int h, const juce::String& label, juce::Colour colour)
    {
        const auto key = juce::String (kind) + "|" + juce::String (w) + "x" + juce::String (h) + "|" + label + colour.toString();
        if (const auto it = patterns.find (key); it != patterns.end())
            return it->second.Get();
        if (patterns.size() > 40)
            patterns.clear();
        return (patterns[key] = upload (drawPattern (kind, w, h, label, colour))).Get();
    }

    bool init (juce::String& error)
    {
        static ComPtr<ID3DBlob> vs, ps;                 // nur der eine Render-Thread; Übersetzung gilt für jedes Gerät
        static juce::CriticalSection lock;
        const juce::ScopedLock sl (lock);
        for (auto [code, entry, target] : { std::tuple { std::addressof (vs), "vertexMain", "vs_4_0" }, { std::addressof (ps), "pixelMain", "ps_4_0" } })
        {
            ComPtr<ID3DBlob> messages;
            if (*code == nullptr && FAILED (D3DCompile (shaderSource, std::strlen (shaderSource), "mapping", nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, code->GetAddressOf(), &messages)))
            {
                error = messages != nullptr ? juce::String::fromUTF8 ((const char*) messages->GetBufferPointer()) : juce::String ("D3DCompile");
                return false;
            }
        }
        auto* dev = gpu->device.Get();
        const D3D11_INPUT_ELEMENT_DESC elements[] { { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
        const D3D11_BUFFER_DESC b { sizeof (Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
        D3D11_SAMPLER_DESC s {};
        s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        s.MaxLOD = D3D11_FLOAT32_MAX;
        D3D11_BLEND_DESC blend {};
        blend.RenderTarget[0] = { TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL };
        D3D11_RASTERIZER_DESC r {};
        r.FillMode = D3D11_FILL_SOLID;
        r.CullMode = D3D11_CULL_NONE;                   // gespiegelt gezogene Gitterfelder bleiben sichtbar
        const juce::uint8 white[] { 255 };
        juce::Image none (juce::SoftwareImageType().create (juce::Image::SingleChannel, 1, 1, true));
        { juce::Image::BitmapData d (none, juce::Image::BitmapData::writeOnly); *d.data = white[0]; }
        noMask = upload (none);
        error = "Grafikspeicher";
        if (FAILED (dev->CreateVertexShader (vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vertex)) || FAILED (dev->CreatePixelShader (ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &pixel))
            || FAILED (dev->CreateInputLayout (elements, 2, vs->GetBufferPointer(), vs->GetBufferSize(), &layout)) || FAILED (dev->CreateBuffer (&b, nullptr, &constants))
            || FAILED (dev->CreateSamplerState (&s, &sampler)) || FAILED (dev->CreateBlendState (&blend, &blending)) || FAILED (dev->CreateRasterizerState (&r, &raster)) || noMask == nullptr)
            return false;
        error.clear();
        return true;
    }

    static void addMesh (std::vector<MeshVertex>& out, const MappingSlice& s)
    {
        const Homography h (s.effectiveCorners());
        const auto vertexAt = [&] (int x, int y) -> MeshVertex
        {
            const float u = (float) x / (float) cells, v = (float) y / (float) cells;
            const auto q = h.project (s.warp (u, v));
            return { 2.0f * q.x - q.w, q.w - 2.0f * q.y, 0.0f, q.w, u, v };
        };
        for (int y = 0; y < cells; ++y)
            for (int x = 0; x < cells; ++x)
                for (auto [dx, dy] : { std::pair { 0, 0 }, { 1, 0 }, { 0, 1 }, { 0, 1 }, { 1, 0 }, { 1, 1 } })
                    out.push_back (vertexAt (x + dx, y + dy));
    }

    bool update (Slot& slot, const MappingScreen& screen, int w, int h)
    {
        const bool sizeChanged = slot.width != w || slot.height != h;
        if (! slot.valid || sizeChanged || slot.screen.masks != screen.masks)
        {
            const bool any = std::any_of (screen.masks.begin(), screen.masks.end(), [] (auto& m) { return m.enabled; });
            slot.mask = any ? upload (drawMasks (screen.masks, juce::jmax (1, w / 2), juce::jmax (1, h / 2))) : noMask;
        }
        if (! slot.valid || slot.screen.slices != screen.slices)
        {
            std::vector<MeshVertex> vertices;
            vertices.reserve (screen.slices.size() * vertsPerSlice);
            for (auto& s : screen.slices) addMesh (vertices, s);
            const D3D11_BUFFER_DESC b { (UINT) (vertices.size() * sizeof (MeshVertex)), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0 };
            const D3D11_SUBRESOURCE_DATA data { vertices.data(), 0, 0 };
            slot.mesh.Reset();
            if (vertices.empty() || FAILED (gpu->device->CreateBuffer (&b, &data, &slot.mesh)))
                return false;
        }
        slot.screen = screen;
        slot.width = w;
        slot.height = h;
        return slot.valid = slot.mask != nullptr;
    }

    std::shared_ptr<Gpu> gpu;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> blending;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11ShaderResourceView> noMask;
    std::map<int, Slot> slots;
    std::map<juce::String, ComPtr<ID3D11ShaderResourceView>> patterns;
};

MappingRenderer::MappingRenderer (std::unique_ptr<Pimpl> x) : p (std::move (x)) {}
MappingRenderer::~MappingRenderer() = default;

std::unique_ptr<MappingRenderer> MappingRenderer::create (std::shared_ptr<Gpu> gpu, juce::String& error)
{
    auto x = std::make_unique<Pimpl>();
    x->gpu = std::move (gpu);
    if (! x->init (error))
        return nullptr;
    return std::unique_ptr<MappingRenderer> (new MappingRenderer (std::move (x)));
}

void MappingRenderer::draw (int index, const MappingScreen& given, const Source& source, ID3D11RenderTargetView* target, int w, int h)
{
    auto* x = p->gpu->context.Get();
    constexpr float black[] { 0.0f, 0.0f, 0.0f, 1.0f };
    x->ClearRenderTargetView (target, black);

    const auto* screen = &given;
    MappingScreen simple;
    if (given.slices.empty())
    {
        simple = given;
        simple.slices = { mapping::fittedSlice ((float) source.width / (float) source.height, (float) w / (float) h) };
        screen = &simple;
    }
    auto& slot = p->slots[index];
    if (! p->update (slot, *screen, w, h))
        return;

    for (size_t i = 0; i < screen->slices.size(); ++i)
    {
        const auto& s = screen->slices[i];
        if (! s.enabled)
            continue;
        auto* view = source.view;
        Constants c {};
        const bool named = source.pattern == 2;
        if (named)
        {
            const auto name = s.name.isNotEmpty() ? s.name : juce::String ("Ganzes Bild");
            view = p->pattern (2, 640, 360, "Ausgang " + juce::String (index % previewSlot + 1) + "\n" + name, juce::Colour::fromHSV (std::fmod ((float) i * 0.19f + 0.47f, 1.0f), 0.75f, 0.95f, 1.0f));
        }
        else if (source.pattern > 0)
            view = p->pattern (source.pattern, source.width, source.height, juce::String (source.width) + " x " + juce::String (source.height), {});
        const float level = source.pattern > 0 ? source.level * s.brightness : s.brightness;
        const float values[] { named ? 0.0f : s.crop.getX(), named ? 0.0f : s.crop.getY(), named ? 1.0f : s.crop.getWidth(), named ? 1.0f : s.crop.getHeight() };
        std::copy_n (values, 4, c.crop);
        std::copy_n (s.blend.data(), 4, c.blend);
        c.gain[0] = s.red * level; c.gain[1] = s.green * level; c.gain[2] = s.blue * level;
        c.screen[0] = (float) w; c.screen[1] = (float) h;
        c.gamma = s.gamma;
        c.turns = named ? 0 : s.turns;
        c.flipX = ! named && s.flipX;
        c.flipY = ! named && s.flipY;

        const D3D11_VIEWPORT port { 0.0f, 0.0f, (float) w, (float) h, 0.0f, 1.0f };
        const UINT stride = sizeof (MeshVertex), offset = 0;
        ID3D11ShaderResourceView* views[] { view, slot.mask.Get() };
        x->ClearState();
        x->UpdateSubresource (p->constants.Get(), 0, nullptr, &c, 0, 0);
        x->OMSetRenderTargets (1, &target, nullptr);
        x->OMSetBlendState (p->blending.Get(), nullptr, 0xffffffff);
        x->RSSetState (p->raster.Get());
        x->RSSetViewports (1, &port);
        x->IASetInputLayout (p->layout.Get());
        x->IASetPrimitiveTopology (D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        x->IASetVertexBuffers (0, 1, slot.mesh.GetAddressOf(), &stride, &offset);
        x->VSSetShader (p->vertex.Get(), nullptr, 0);
        x->PSSetShader (p->pixel.Get(), nullptr, 0);
        x->PSSetConstantBuffers (0, 1, p->constants.GetAddressOf());
        x->PSSetSamplers (0, 1, p->sampler.GetAddressOf());
        x->PSSetShaderResources (0, 2, views);
        x->Draw ((UINT) vertsPerSlice, (UINT) (i * vertsPerSlice));
        x->ClearState();
    }
}
}
