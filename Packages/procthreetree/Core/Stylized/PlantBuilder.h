#pragma once

#include "VegetationPaint.h"
#include "ProcThreeTreeTypes.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"

#include <random>

namespace GameEngine::ProcThreeTree
{
/// Grow independent parts in meters. Every part carries its own texture coordinates and wind phase.
class PlantBuilder
{
    using Vector3 = Mathematics::Vector3;

public:
    PlantBuilder(GeneratedAsset& asset, const VegetationPaint& paint, const nlohmann::json& recipe);

    float Random(float low, float high);
    void Stem(const std::vector<Vector3>& path, float baseRadius, float tipRadius, uint32_t color,
              Paint paint = Paint::Bark, int sides = 10, float flex = 0.0f);
    void Oval(Vector3 center, Vector3 radii, uint32_t color, Paint paint = Paint::Leaf,
              int sides = 10, float flex = 0.0f);
    void Leaf(Vector3 start, Vector3 tip, float halfWidth, uint32_t color, Paint paint = Paint::Leaf,
              float bow = 0.0f, float roll = 0.0f);
    /// Grow a moss mantle on a sloped ledge. The origin is at the center of the ledge.
    void WoodlandMoss(Vector3 origin, Vector3 radii);
    void MossCushion(Vector3 center, Vector3 radii, float lean, uint32_t shade, uint32_t light,
                     Vector3 face = {0, 1, 0});
    void BananaBud(Vector3 anchor);
    void IvySupport(const std::vector<Vector3>& path);
    void SplitBlade(Vector3 stem, Vector3 tip, float halfWidth, uint32_t color);
    void IvyBlade(Vector3 stem, Vector3 tip, float halfWidth, uint32_t color, float roll);
    void BananaBlade(Vector3 start, Vector3 elbow, Vector3 tip, float halfWidth, uint32_t color);
    void Cap(Vector3 center, Vector3 radii, uint32_t color, uint32_t gillColor, Paint paint = Paint::Spots,
             float wave = 0.06f, float tilt = -0.035f);
    void Trumpet(Vector3 base, Vector3 rim, float width, uint32_t color, uint32_t gills, float wave);
    void Amanita(Vector3 foot, Vector3 brim, float width, float dome, float roll, float tilt);
    void Flower(Vector3 center, float radius, uint32_t color, int petals = 5, uint32_t heart = 0xffc245);
    void FinishCollars();
    void GrowOak();
    void GrowCherry();
    void GrowMagnolia();
    void WisteriaTrunk(const std::vector<Vector3>& path, float radius, uint32_t color);
    void GrowSequoia();
    void GroveBlade(Vector3 start, Vector3 end, Vector3 arch, float width, float roll, uint32_t color, Paint paint);
    void GrowTrumpets();
    void Collider(Vector3 start, Vector3 end, float radius);
    /// Place a stone at its base center. Span gives the horizontal radii and full height.
    void Crag(Vector3 foot, Vector3 span, uint32_t color, float lean = 0, float crown = 0.6f, int sides = 8);

    const float Density;
    const float Shape;
    const float Detail;

private:
    void Point(Mesh& mesh, Vector3 position, Vector3 normal, Mathematics::Vector2 uv, float weight);
    static void Connect(Mesh& mesh, int columns, bool reverse = false);
    void CherryBloom(Vector3 hub, float radius, Vector3 face, uint32_t color);
    struct TrunkPatch
    {
        Mathematics::AABB Bounds;
        size_t First;
        int Stride;
        int Rows;
        int Columns;
    };
    struct TrunkGrid
    {
        uint32_t First;
        size_t Index;
        int Rows;
        int Sides;
        int Fixed;
    };
    TrunkGrid m_Bole{};
    std::vector<std::pair<size_t, size_t>> m_Cuts;
    bool JoinLimb(uint32_t first, size_t index, int rows, int sides, float radius);
    std::vector<TrunkPatch> m_Trunk;
    static void FitBarkChart(Mesh& mesh, size_t first, int rows, int sides);
    void IndexTrunk(int rows, int sides, int fixedRows = 0);
    void BlendCollar(size_t first, size_t firstIndex, float radius);
    void MossFringe(size_t first, int rows, int half, float size, bool marsh);
    void RootMoss(size_t first, int sides, int rows, float radius, int habitat);
    void CloseWoodTip(int sides, Vector3 normal);
    void Shelf(Vector3 center, float radius);
    void Tint(uint32_t rgb);
    void Begin(Paint paint, uint32_t rgb);
    GeneratedAsset& m_Asset;
    const VegetationPaint& m_Paint;
    std::mt19937 m_Random;
    float m_Phase = 0;
    ColorLinear m_Color;
    Mathematics::Vector2 m_Tile;
    int m_Specimen;
    const nlohmann::json& m_Recipe;
    float m_Size;
    float m_Spread;
};

void Trunk(PlantBuilder& builder, const std::vector<Mathematics::Vector3>& path, float base, float tip,
           uint32_t wood, Paint surface = Paint::Bark);
void Rosette(PlantBuilder& builder, Mathematics::Vector3 hub, float spread, float rise, float bow, float width,
             int count, uint32_t dark, uint32_t light, Paint surface = Paint::Leaf);
void WoodlandGroundCover(PlantBuilder& builder, Mathematics::Vector3 base, float size, uint32_t shade, uint32_t light);
void GroundCover(PlantBuilder& builder, Mathematics::Vector3 base, float size, uint32_t shade, uint32_t light, bool spores = false);
void Grass(PlantBuilder& builder, Mathematics::Vector3 base, float length, uint32_t light, uint32_t dark);
void MossTuft(PlantBuilder& builder, Mathematics::Vector3 base, float length, float lean, uint32_t shade, uint32_t light);

bool FinishPlant(GeneratedAsset& asset, int specimen, float shape);
void GrowRock(PlantBuilder& builder, int habitat);
void GrowCanopy(PlantBuilder& builder, int habitat, int slot);
void GrowUnderstory(PlantBuilder& builder, int habitat, int slot);
}
