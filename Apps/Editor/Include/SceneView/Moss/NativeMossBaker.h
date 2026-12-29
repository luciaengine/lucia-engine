#pragma once

// Native C++20 port of WeedsJS surface moss baker.
// WeedsJS 61e89963, copyright 2026 maxliebscher, MIT. See THIRD_PARTY_NOTICES.md.

#include "AssetCore/GUID.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <glm/mat3x3.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace GameEngine::Editor
{

struct NativeMossHostMesh
{
    GUID MeshGuid{};
    uint64_t GeometryRevision = 0;
    // Column-major 3x3 host linear basis applied to vertex positions (winding flipped if det < 0).
    std::array<float, 9> HostBasis{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    // Object-space vertex positions (x, y, z packed).
    std::span<const float> Positions;
    std::span<const uint32_t> Indices;
};

struct NativeMossStamp
{
    std::array<float, 3> Position{0.0f, 0.0f, 0.0f};
    // Column-major 3x3 basis matching glm::mat3.
    std::array<float, 9> Basis{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    std::optional<uint32_t> FaceIndex;
    float Opacity = 0.95f;
    size_t Preset = 0; // 0=Cushion, 1=Feather, 2=Star, 3=Gold, 4=Silver
    float Density = 1.0f;
    bool MossOnly = false;
    bool Bake = true;
    std::string PreviousModelFile; // Basename of previous coat GLB for 32x32 chart reuse.
};

struct NativeMossTuftInstance
{
    std::string ModelFile; // "Tuft-<sha256hex>.glb"
    std::array<float, 3> Position{0.0f, 0.0f, 0.0f};
    std::array<float, 9> Basis{1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    std::array<float, 3> Color{1.0f, 1.0f, 1.0f}; // Clamped linear RGB in [0, 1].
};

struct NativeMossBakeResult
{
    std::string ModelFile; // Empty if bake == false, mossOnly, or no coat triangles emitted.
    std::vector<NativeMossTuftInstance> Tufts;
};

namespace NativeMossBaker
{

bool Bake(const NativeMossHostMesh& host, std::span<const NativeMossStamp> stamps,
          const std::filesystem::path& outputDirectory, std::vector<NativeMossBakeResult>& outResults,
          std::string* outError = nullptr);

} // namespace NativeMossBaker

namespace NativeMossDetail
{

struct SurfaceGrain
{
    uint32_t Width = 0;
    uint32_t Height = 0;
    std::vector<uint8_t> Data; // RGBA8
};

struct SurfaceBounds
{
    glm::dvec3 Min{0.0};
    glm::dvec3 Max{0.0};
    bool Empty = true;

    void ExpandByPoint(const glm::dvec3& p);
    void ExpandByScalar(double s);
    bool Intersects(const SurfaceBounds& other) const;
    bool Contains(const SurfaceBounds& other) const;
    double DistanceToPoint(const glm::dvec3& p) const;
};

struct SurfaceNet
{
    std::vector<float> Position; // count * 3
    std::vector<float> Normal;   // count * 3
    std::vector<float> Cap;      // count
    std::vector<float> Cavity;   // count
    std::vector<float> Area;     // count
    std::vector<uint32_t> Index;
    std::vector<uint32_t> CoarseIndex;
    size_t BaseCount = 0;
    std::vector<uint32_t> Parents;
    std::vector<uint32_t> Offset;
    std::vector<uint32_t> Adjacent;
    std::vector<float> Length;
    std::unordered_map<uint32_t, std::pair<size_t, size_t>> Range;
    double Spacing = 0.034;
    size_t Count = 0;
    double SurfaceArea = 0.0;
    SurfaceBounds Bounds;
};

struct SurfaceSites
{
    std::vector<float> Damp;
    std::vector<float> Shelter;
    std::vector<float> Potential;
    std::vector<float> Mask;
    std::vector<float> Pillow;
    std::vector<float> Tone;
    std::vector<float> Wear;
    std::vector<uint8_t> Kind;
};

struct SurfaceFieldSnapshot
{
    std::vector<uint8_t> Species;
    std::vector<float> Amount;
    std::vector<float> Damage;
    double Growth = 1.0;
    double Wetness = 0.66;
    double Shade = 0.52;
    double Drought = 0.0;
    double Remainder = 0.0;
};

struct TuftTemplate
{
    std::vector<float> Position; // N * 3
    std::vector<float> Normal;   // N * 3
    std::vector<float> Color;    // N * 3
    std::vector<uint16_t> Index;
};

struct TuftBatch
{
    uint8_t SpeciesIndex = 0;
    size_t Count = 0;
    TuftTemplate Template;
    std::vector<float> Matrix; // Count * 16 (column-major 4x4)
    std::vector<float> Color;  // Count * 3
};

struct SurfaceOutput
{
    std::vector<uint32_t> Index;
    std::vector<float> Position;   // count * 3
    std::vector<float> Normal;     // count * 3
    std::vector<float> Root;       // count * 3
    std::vector<float> BaseNormal; // count * 3
    std::vector<float> Color;      // count * 3
    std::vector<float> Layer;      // count * 4 (mass, moisture, crust, softness)
    std::vector<TuftBatch> Tufts;
};

class SurfaceField
{
  public:
    SurfaceField(std::shared_ptr<const SurfaceNet> net, int32_t seed = 713);

    const SurfaceNet& Net() const { return *m_Net; }
    int32_t Seed() const { return m_Seed; }

    size_t Paint(const glm::dvec3& point, std::optional<uint32_t> faceIndex, double radius, uint8_t speciesIndex,
                 double strength);
    SurfaceFieldSnapshot Snapshot() const;
    void Restore(const SurfaceFieldSnapshot& state);

    double Moisture(size_t i) const;
    double Mass(size_t i) const;

    SurfaceOutput BuildNearData(uint32_t maxTufts, double detailDensity, double thickness = 1.0) const;

  private:
    struct FaceChunkBox
    {
        SurfaceBounds Box;
    };

    double Suitability(size_t i, double moist, double localShade) const;
    double LocalShade(size_t i) const;
    const std::vector<FaceChunkBox>* GetOrBuildChunkBoxes(int64_t faceKey, size_t first, size_t end,
                                                          bool indexed) const;

    std::shared_ptr<const SurfaceNet> m_Net;
    SurfaceSites m_Sites;
    std::vector<uint8_t> m_Species;
    std::vector<float> m_Amount;
    std::vector<float> m_Damage;
    int32_t m_Seed = 713;
    double m_Wetness = 0.66;
    double m_Shade = 0.52;
    double m_Drought = 0.0;
    double m_Growth = 1.0;
    double m_Remainder = 0.0;

    mutable std::unordered_map<int64_t, std::vector<FaceChunkBox>> m_ChunkBoxes;
};

double Smoothstep(double x, double minVal, double maxVal) noexcept;
int32_t CellSeed(int32_t seed, int32_t x, int32_t z) noexcept;
const SurfaceGrain& CachedSurfacePixels();
TuftTemplate BuildSurfaceTuft(uint8_t speciesIndex);

// Looks up or builds a SurfaceNet. Full-mesh nets (<= 4500 source vertices or when unclipped fits
// in budget) are cached in a mutex-protected 8-entry LRU keyed by (meshGuid, geometryRevision,
// quantizedHostBasis).
std::shared_ptr<const SurfaceNet> GetOrBuildSurfaceNet(const NativeMossHostMesh& host, const SurfaceBounds& stampBounds,
                                                       double spacing, std::string* outError);

} // namespace NativeMossDetail

} // namespace GameEngine::Editor
