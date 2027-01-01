#pragma once

#include "ConceptRules.h"
#include "Mathematics/Vector2.h"

namespace GameEngine::ProcThreeTree
{
/// Bake the illustration light into each vertex for the freely rotating tree mesh.
void PaintCanopyLight(GeneratedAsset& asset);
void EmphasizeStrokes(GeneratedMip& image, float strength = 1.0f);

/// Orthographic paint pass shared by sheet export, asset thumbnails and the animated sprite atlas.
class PlantIllustration
{
public:
    PlantIllustration(const GeneratedAsset& model, int resolution, bool pixel, int specimen);
    void FrameStudy(int resolution);
    void PaintLayers(const GeneratedAsset& model, const GeneratedTexture& surfaces);
    bool MakeLayers(GeneratedAsset& asset, bool withTexture, float detail, std::string& error);
    GeneratedMip Composite() const;

private:
    struct Sample
    {
        float Depth = 1.0e20f;
        ColorSRGB Color{};
        float Flex = 0;
        float Phase = 0;
    };

    Mathematics::Vector3 Project(const Vertex& vertex) const;
    void Draw(const Mesh& mesh, bool wood, const GeneratedTexture& surfaces);
    void Shade();
    void BalanceLight();
    size_t Offset(int layer, int x, int y) const;
    int m_Width;
    int m_Height;
    float m_Scale;
    float m_Left;
    float m_Top;
    bool m_Pixel;
    int m_Specimen;
    bool m_Gnarled;
    ConceptRule m_Rule;
    int m_Palette = -1;
    std::vector<Sample> m_Samples;
    GeneratedMip m_Atlas;
};
}
