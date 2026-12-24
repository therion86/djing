#pragma once
#include "Gpu.h"
#include "ProjectionMapping.h"
#include <map>

namespace dj
{
/** Zeichnet die Projektionsflächen eines Ausgangs mit Direct3D. Alle Aufrufe vom Render-Thread. */
class MappingRenderer
{
public:
    static std::unique_ptr<MappingRenderer> create (std::shared_ptr<Gpu>, juce::String& error);
    ~MappingRenderer();

    struct Source
    {
        ID3D11ShaderResourceView* view = nullptr;
        int width = 1920, height = 1080;
        int pattern = 0;                // > 0: Testbild statt Video, siehe mapping::patternNames()
        float level = 1.0f;             // Helligkeit des Testbilds (Blackout)
    };
    static constexpr int previewSlot = 100;
    /** slot: Zwischenspeicher für Gitter und Masken, je Ausgang ein eigener. */
    void draw (int slot, const MappingScreen&, const Source&, ID3D11RenderTargetView*, int width, int height);

private:
    struct Pimpl;
    explicit MappingRenderer (std::unique_ptr<Pimpl>);
    std::unique_ptr<Pimpl> p;
};
}
