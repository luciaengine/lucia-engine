#pragma once

#include "GaussianSplatting/SplatCloud.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Ray.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace GameEngine::GaussianSplatting
{

struct SplatVoxelCell
{
    int32 X = 0;
    int32 Y = 0;
    int32 Z = 0;

    bool operator==(const SplatVoxelCell&) const = default;
};

struct SplatVoxelEntry
{
    SplatVoxelCell Cell{};
    Mathematics::AABB Bounds = Mathematics::AABB::Empty();
    Mathematics::Vector3 MeanColor{0.0f, 0.0f, 0.0f};
    uint32 SplatCount = 0u;
    float32 TotalOpacity = 0.0f;
    std::vector<uint32> SplatIndices;
};

struct SplatOccupancyGrid
{
    float32 VoxelSizeMeters = 0.25f;
    std::vector<SplatVoxelEntry> Cells;
    FlatMap<uint64, uint32> KeyToCellIndex;

    static SplatOccupancyGrid Build(const SplatCloud& cloud,
                                    float32 voxelSizeMeters = 0.25f,
                                    float32 minOpacity = 0.05f);

    const SplatVoxelEntry* FindCell(int32 x, int32 y, int32 z) const;
    std::optional<uint32> PickCell(const Mathematics::Ray3D& localRay,
                                   float32* outDistance = nullptr) const;
    std::vector<Mathematics::AABB> ExtractCollisionBoxes(uint32 maxBoxes = 256u) const;
};

struct SplatRegionGrowParams
{
    uint32 MaxCells = 4096u;
    float32 MaxColorDistance = 0.45f; // <= 0 disables color stopping
    float32 MaxRadiusMeters = 10.0f;   // <= 0 disables radius cap
    bool StopAtGroundPlane = true;
    float32 GroundY = 0.0f;
    float32 GroundMarginMeters = 0.12f;
    bool Use26Connectivity = true;
};

struct SplatRegionSelection
{
    uint32 RegionId = 0u;
    std::vector<uint32> CellIndices;
    std::vector<uint32> SplatIndices;
    Mathematics::AABB Bounds = Mathematics::AABB::Empty();
    Mathematics::Vector3 Pivot{0.0f, 0.0f, 0.0f};
};

SplatRegionSelection GrowConnectedRegion(const SplatOccupancyGrid& grid,
                                         uint32 seedCellIndex,
                                         const SplatRegionGrowParams& params = {});

struct SplatRegionTransform
{
    Mathematics::Vector3 Translation{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 Scale{1.0f, 1.0f, 1.0f};
    Mathematics::Vector3 Pivot{0.0f, 0.0f, 0.0f};
    float32 OpacityScale = 1.0f;
    bool Visible = true;

    Mathematics::Matrix4x4 ToLocalMatrix() const;
};

struct SplatRegionTable
{
    std::vector<uint32> SplatRegionIds; // 0 = background / unassigned
    std::vector<SplatRegionTransform> Regions{SplatRegionTransform{}};

    uint32 CreateRegionFromSelection(const SplatCloud& cloud, const SplatRegionSelection& selection);
    void SetRegionTransform(uint32 regionId, const SplatRegionTransform& transform);
    void SetRegionVisible(uint32 regionId, bool visible);
    uint32 DuplicateRegion(SplatCloud& cloud, uint32 sourceRegionId, const Mathematics::Vector3& offset);
    SplatCloud BakeTransformedCloud(const SplatCloud& source) const;
};

/// Serializes a SplatRegionTable into compact little-endian "SGR1" bytes.
std::vector<uint8> SaveSplatRegionTable(const SplatRegionTable& table);

/// Loads a SplatRegionTable from little-endian "SGR1" bytes.
bool LoadSplatRegionTable(std::span<const uint8> bytes,
                          SplatRegionTable& outTable,
                          std::string* outError = nullptr);

/// Generates a deterministic outdoor demo splat scene (ground meadow, watchtower, pine trees, monolith).
SplatCloud BuildDemoSplatScene();

} // namespace GameEngine::GaussianSplatting
