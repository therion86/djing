#include "Rig.h"
#include "audio/AudioDecoder.h"
#include "video/MappingRenderer.h"
#include "video/VideoCompositor.h"

using namespace dj;
using Microsoft::WRL::ComPtr;

struct MappingMathTests : juce::UnitTest
{
    MappingMathTests() : UnitTest ("Projektionsmapping: Rechnung") {}
    void near_ (MapPoint a, MapPoint b, const juce::String& what, float limit = 1.0e-4f) { expect (a.getDistanceFrom (b) < limit, what + ": " + a.toString() + " statt " + b.toString()); }

    void runTest() override
    {
        const std::array<MapPoint, 4> quad { MapPoint { 0.1f, 0.2f }, { 0.9f, 0.05f }, { 0.75f, 0.9f }, { 0.2f, 0.7f } };
        beginTest ("Perspektive: Ecken, Diagonalen, Umkehrung");
        const Homography h (quad);
        const MapPoint unit[] { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
        for (int i = 0; i < 4; ++i) near_ (h.map (unit[i]), quad[(size_t) i], "Ecke");
        // Die Bildmitte liegt perspektivisch auf dem Schnittpunkt der Diagonalen.
        const auto a = quad[0], b = quad[2] - quad[0], c = quad[1], d = quad[3] - quad[1];
        const float t = ((c.x - a.x) * d.y - (c.y - a.y) * d.x) / (b.x * d.y - b.y * d.x);
        near_ (h.map ({ 0.5f, 0.5f }), a + b * t, "Mitte");
        juce::Random r (1);
        for (int i = 0; i < 200; ++i) { const MapPoint p (r.nextFloat() * 1.4f - 0.2f, r.nextFloat() * 1.4f - 0.2f); near_ (h.unmap (h.map (p)), p, "Umkehrung", 1.0e-3f); }
        expect (mapping::isConvex (quad) && ! mapping::isConvex ({ quad[1], quad[0], quad[2], quad[3] }) && ! mapping::isConvex ({ quad[0], quad[1], { 0.3f, 0.3f }, quad[3] }));

        beginTest ("Warp-Gitter: eben bleibt eben, Punkte werden getroffen, Aufteilen erhaelt die Form");
        for (bool smooth : { false, true })
        {
            MappingSlice s;
            s.smooth = smooth;
            s.setGridSize (4, 3);
            for (int i = 0; i < 100; ++i) { const MapPoint p (r.nextFloat(), r.nextFloat()); near_ (s.warp (p.x, p.y), p, "eben"); }
            s.gridPoint (2, 1) = { 0.6f, 0.45f };
            s.gridPoint (0, 0) = { -0.1f, 0.05f };
            for (int y = 0; y <= 3; ++y) for (int x = 0; x <= 4; ++x) near_ (s.warp ((float) x / 4.0f, (float) y / 3.0f), s.gridPoint (x, y), "Kontrollpunkt");
            const auto before = s;
            s.setGridSize (8, 6);
            near_ (s.warp (0.5f, 1.0f / 3.0f), { 0.6f, 0.45f }, "nach dem Aufteilen");
            if (! smooth) for (int i = 0; i < 100; ++i) { const float u = r.nextFloat(), v = r.nextFloat(); near_ (s.warp (u, v), before.warp (u, v), "Form", 0.02f); }
        }

        beginTest ("Keystone und weiche Kanten");
        MappingSlice k;
        k.keystoneY = 0.5f;
        const auto e = k.effectiveCorners();
        near_ (e[0], { 0.2f, 0.0f }, "oben schmal"); near_ (e[1], { 0.8f, 0.0f }, "oben schmal"); near_ (e[3], { 0.0f, 1.0f }, "unten breit");
        k.bakeKeystone();
        expect (k.keystoneY == 0.0f && k.corners == e);
        for (float gamma : { 1.0f, 2.2f, 2.6f })
            for (float x = 0.0f; x <= 1.0f; x += 0.05f)
                expectWithinAbsoluteError (std::pow (mapping::blendRamp (x, gamma), gamma) + std::pow (mapping::blendRamp (1.0f - x, gamma), gamma), 1.0f, 1.0e-4f, "Licht im Ueberlappungsbereich");

        beginTest ("Verteilen auf drei Projektoren");
        std::vector<MappingScreen> three (3);
        mapping::spreadAcross (three, 0.2f);
        for (int i = 0; i < 2; ++i)
        {
            const auto &l = three[(size_t) i].slices[0], &n = three[(size_t) i + 1].slices[0];
            expectWithinAbsoluteError ((l.crop.getRight() - n.crop.getX()) / l.crop.getWidth(), 0.2f, 1.0e-4f);
            expect (l.blend[2] == 0.2f && n.blend[0] == 0.2f);
        }
        expect (three[0].slices[0].crop.getX() == 0.0f && std::abs (three[2].slices[0].crop.getRight() - 1.0f) < 1.0e-5f && three[0].slices[0].blend[0] == 0.0f);

        beginTest ("Speichern, Laden, kaputte Daten");
        Mapping m;
        m.screens = three;
        m.screens[0].monitor = "\\\\.\\DISPLAY2";
        m.screens[0].mode = { 1280, 720, 50 };
        auto& s = m.screens[1].slices[0];
        s.corners = quad; s.setGridSize (3, 2); s.gridPoint (1, 1) = { 0.4f, 0.6f }; s.smooth = false; s.turns = 3; s.flipX = true; s.keystoneX = -0.25f; s.blend = { 0.1f, 0.2f, 0.3f, 0.4f }; s.gamma = 1.8f; s.red = 0.9f; s.enabled = false;
        m.screens[1].masks.push_back ({ "Tuer", true, true, 0.05f, { { 0.1f, 0.1f }, { 0.5f, 0.1f }, { 0.3f, 0.8f } } });
        const auto back = Mapping::fromVar (juce::JSON::parse (juce::JSON::toString (m.toVar())));
        expect (back.screens.size() == 3 && back.screens[0] == m.screens[0] && back.screens[2] == m.screens[2]);
        expect (back.screens[1] == m.screens[1], juce::JSON::toString (back.toVar()));
        expect (Mapping::fromVar ({}).screens.size() == 1);
        const auto bad = Mapping::fromVar (juce::JSON::parse (R"({"screens":[{"width":-5,"slices":[{"corners":[0,0,0,0,0,0,0,0],"columns":99,"rows":2,"grid":[1,2],"gamma":0,"crop":[2,2,5,5],"blend":[9,-1,0,0]},7],"masks":[{"points":[1,1]}]},3]})"));
        const auto& x = bad.screens[0].slices[0];
        expect (mapping::isConvex (x.corners) && x.columns == 1 && x.grid.empty() && x.gamma == 1.0f && x.crop.getRight() <= 1.0f && x.blend[0] == 0.5f && bad.screens[0].masks.empty() && bad.screens[0].mode.isDefault());
    }
};
static MappingMathTests mappingMathTests;

struct MappingRenderTests : juce::UnitTest
{
    MappingRenderTests() : UnitTest ("Projektionsmapping: Bild") {}

    void runTest() override
    {
        const MediaFoundationScope mf;
        const auto gpu = Gpu::create();
        juce::String error;
        beginTest ("Aufbau");
        auto renderer = gpu != nullptr ? MappingRenderer::create (gpu, error) : nullptr;
        expect (renderer != nullptr, error);
        if (renderer == nullptr) return;

        const int w = 640, h = 360;
        ImageReader reader (gpu, w, h);
        const auto red = juce::Colour (0xffff0000), green = juce::Colour (0xff00ff00), blue = juce::Colour (0xff0000ff), white = juce::Colour (0xffffffff), black = juce::Colour (0xff000000);
        ComPtr<ID3D11ShaderResourceView> quads, plain;
        const auto texture = [&] (std::array<juce::Colour, 4> q, ComPtr<ID3D11ShaderResourceView>& view)
        {
            std::vector<juce::uint32> px ((size_t) (w * h));
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) px[(size_t) (y * w + x)] = q[(size_t) ((y >= h / 2 ? 2 : 0) + (x >= w / 2 ? 1 : 0))].getARGB();
            D3D11_TEXTURE2D_DESC d {};
            d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            const D3D11_SUBRESOURCE_DATA data { px.data(), (UINT) (w * 4), 0 };
            ComPtr<ID3D11Texture2D> t;
            gpu->device->CreateTexture2D (&d, &data, &t);
            gpu->device->CreateShaderResourceView (t.Get(), nullptr, &view);
        };
        texture ({ red, green, blue, white }, quads);
        texture ({ white, white, white, white }, plain);
        juce::Image image;
        MappingRenderer::Source source { quads.Get(), w, h };
        const auto render = [&] (const MappingScreen& s, int slot = 0)
        {
            renderer->draw (slot, s, source, reader.getTarget(), w, h);
            reader.finish();
            image = reader.poll (true);
        };
        const auto is = [&] (int x, int y, juce::Colour c, const char* what)
        {
            const auto p = image.getPixelAt (x, y);
            expect (std::abs (p.getRed() - c.getRed()) <= 4 && std::abs (p.getGreen() - c.getGreen()) <= 4 && std::abs (p.getBlue() - c.getBlue()) <= 4, juce::String (what) + " bei " + juce::String (x) + "," + juce::String (y) + ": " + p.toString() + " statt " + c.toString());
        };

        beginTest ("Ohne Flaechen: ganzes Bild bis zum Rand, sonst schwarze Balken");
        render ({});
        is (0, 0, red, "Rand"); is (639, 0, green, "Rand"); is (0, 359, blue, "Rand"); is (639, 359, white, "Rand"); is (318, 178, red, "Mitte");
        source.width = 360; render ({});
        is (100, 100, black, "Balken"); is (160, 20, red, "eingepasst");
        source.width = w;

        beginTest ("Ecken, Ausschnitt, Drehung, Spiegelung");
        MappingScreen s;
        s.slices.emplace_back();
        auto& a = s.slices[0];
        a.corners = { MapPoint { 0.25f, 0.0f }, { 0.75f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } };
        render (s);
        is (100, 20, black, "neben dem Trapez"); is (180, 10, red, "Trapez"); is (20, 350, blue, "Trapez"); is (620, 350, white, "Trapez");
        // Perspektive: Diagonalen schneiden sich bei einem Drittel der Hoehe
        is (300, 110, red, "ueber der Mitte"); is (300, 130, blue, "unter der Mitte");
        a = {}; a.crop = { 0.5f, 0.0f, 0.5f, 0.5f }; render (s); is (5, 5, green, "Ausschnitt"); is (630, 350, green, "Ausschnitt");
        a = {}; a.turns = 1; render (s); is (5, 5, blue, "Vierteldrehung"); is (630, 5, red, "Vierteldrehung"); is (630, 350, green, "Vierteldrehung");
        a = {}; a.flipX = true; render (s); is (5, 5, green, "Spiegelung"); is (630, 350, blue, "Spiegelung");
        a = {}; a.enabled = false; render (s); is (320, 100, black, "ausgeschaltet");

        beginTest ("Warping bewegt nur den gezogenen Bereich");
        a = {}; a.setGridSize (2, 2); a.gridPoint (1, 1) = { 0.75f, 0.5f };
        render (s);
        is (400, 178, red, "Mitte nach rechts gezogen"); is (300, 3, red, "Rand unveraendert"); is (340, 3, green, "Rand unveraendert");
        a.gridPoint (1, 1) = { 0.5f, 0.5f }; a.gridPoint (0, 0) = { 0.2f, 0.2f }; render (s); is (10, 10, black, "Ecke eingezogen"); is (635, 5, green, "andere Ecke bleibt");

        beginTest ("Mehrere Flaechen, Farbabgleich");
        s.slices = { MappingSlice {}, MappingSlice {} };
        s.slices[1].corners = { MapPoint { 0.4f, 0.4f }, { 0.6f, 0.4f }, { 0.6f, 0.6f }, { 0.4f, 0.6f } };
        s.slices[1].crop = { 0.6f, 0.6f, 0.3f, 0.3f };
        s.slices[1].green = 0.5f; s.slices[1].brightness = 0.8f;
        render (s); is (320, 200, { 204, 102, 204 }, "obere Flaeche"); is (100, 100, red, "untere Flaeche");

        beginTest ("Masken: verdecken, nur innen zeigen, weich");
        source.view = plain.Get();
        s = {};
        s.masks.push_back ({ {}, true, false, 0.0f, { { 0.25f, 0.25f }, { 0.75f, 0.25f }, { 0.75f, 0.75f }, { 0.25f, 0.75f } } });
        render (s); is (320, 180, black, "verdeckt"); is (50, 180, white, "frei"); is (170, 100, black, "nahe der Ecke"); is (150, 80, white, "nahe der Ecke");
        s.masks[0].showInside = true; render (s); is (320, 180, white, "innen"); is (50, 180, black, "aussen");
        s.masks[0].feather = 0.1f; render (s);
        expect (std::abs (image.getPixelAt (160, 180).getRed() - 128) < 12 && image.getPixelAt (320, 180).getRed() > 250 && image.getPixelAt (110, 180).getRed() < 5, "weiche Kante " + image.getPixelAt (160, 180).toString());
        s.masks[0].enabled = false; render (s); is (50, 180, white, "Maske aus");

        beginTest ("Edge Blending: zwei Projektoren ergeben gleichmaessiges Licht");
        std::vector<MappingScreen> two (2);
        mapping::spreadAcross (two, 0.25f);
        render (two[0], 0); const auto left = image;
        render (two[1], 1); const auto right = image;
        float worst = 0.0f;
        for (int x = 480; x < 640; ++x)
            worst = juce::jmax (worst, std::abs (std::pow (left.getPixelAt (x, 100).getRed() / 255.0f, 2.2f) + std::pow (right.getPixelAt (x - 480, 100).getRed() / 255.0f, 2.2f) - 1.0f));
        expect (worst < 0.02f && left.getPixelAt (639, 100).getRed() < 20 && left.getPixelAt (300, 100) == juce::Colours::white, "groesste Abweichung " + juce::String (worst, 3));

        beginTest ("Testbilder, Blackout, Rechenzeit");
        for (int i = 1; i < mapping::patternNames().size(); ++i)
        {
            source.pattern = i; source.level = 1.0f;
            render ({});
            int bright = 0;
            for (int y = 0; y < h; y += 4) for (int x = 0; x < w; x += 4) bright += image.getPixelAt (x, y).getBrightness() > 0.3f ? 1 : 0;
            expect (bright > 200, mapping::patternNames()[i]);
        }
        source.pattern = 3; source.level = 0.0f; render ({}); is (300, 100, black, "Blackout"); 
        source.pattern = 0;
        MappingScreen many;
        for (int i = 0; i < 16; ++i) { many.slices.emplace_back(); many.slices.back().setGridSize (4, 4); }
        const auto start = juce::Time::getMillisecondCounterHiRes();
        for (int i = 0; i < 100; ++i) render (many);
        logMessage ("  16 bildfuellende Flaechen: " + juce::String ((juce::Time::getMillisecondCounterHiRes() - start) / 100.0, 2) + " ms je Bild einschliesslich Ruecklesen");
    }
};
static MappingRenderTests mappingRenderTests;
