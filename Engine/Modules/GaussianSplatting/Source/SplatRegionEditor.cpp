#include "GaussianSplatting/SplatRegionEditor.h"

#include "Mathematics/Interpolation.h"
#include "Types/FlatSet.h"
#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <queue>

namespace GameEngine::GaussianSplatting
{
namespace
{

constexpr float32 kShC0 = 0.28209479177387814f;

uint64 PackVoxelKey(int32 cx, int32 cy, int32 cz)
{
    const uint64 ux = static_cast<uint64>(static_cast<uint32>(cx)) & 0x1FFFFFULL;
    const uint64 uy = static_cast<uint64>(static_cast<uint32>(cy)) & 0x1FFFFFULL;
    const uint64 uz = static_cast<uint64>(static_cast<uint32>(cz)) & 0x3FFFFFULL;
    return (ux << 43u) | (uy << 22u) | uz;
}

Mathematics::Vector3 LinearDcColor(const SplatGaussian& splat)
{
    return Mathematics::Vector3{
        std::max(0.0f, 0.5f + splat.ShDc.x * kShC0),
        std::max(0.0f, 0.5f + splat.ShDc.y * kShC0),
        std::max(0.0f, 0.5f + splat.ShDc.z * kShC0)};
}

Mathematics::Vector3 CellCenter(const SplatVoxelCell& cell, float32 voxelSize)
{
    return Mathematics::Vector3{
        (static_cast<float32>(cell.X) + 0.5f) * voxelSize,
        (static_cast<float32>(cell.Y) + 0.5f) * voxelSize,
        (static_cast<float32>(cell.Z) + 0.5f) * voxelSize};
}

bool BoxLess(const Mathematics::AABB& a, const Mathematics::AABB& b)
{
    if (a.min.y != b.min.y)
        return a.min.y < b.min.y;
    if (a.min.z != b.min.z)
        return a.min.z < b.min.z;
    if (a.min.x != b.min.x)
        return a.min.x < b.min.x;
    if (a.max.x != b.max.x)
        return a.max.x < b.max.x;
    if (a.max.z != b.max.z)
        return a.max.z < b.max.z;
    return a.max.y < b.max.y;
}

bool SameYZAndHeight(const Mathematics::AABB& a, const Mathematics::AABB& b)
{
    constexpr float32 kEps = 1.0e-4f;
    return std::fabs(a.min.y - b.min.y) <= kEps && std::fabs(a.max.y - b.max.y) <= kEps &&
           std::fabs(a.min.z - b.min.z) <= kEps && std::fabs(a.max.z - b.max.z) <= kEps;
}

bool SameXZAndHeight(const Mathematics::AABB& a, const Mathematics::AABB& b)
{
    constexpr float32 kEps = 1.0e-4f;
    return std::fabs(a.min.x - b.min.x) <= kEps && std::fabs(a.max.x - b.max.x) <= kEps &&
           std::fabs(a.min.y - b.min.y) <= kEps && std::fabs(a.max.y - b.max.y) <= kEps;
}

bool SameXZ(const Mathematics::AABB& a, const Mathematics::AABB& b)
{
    constexpr float32 kEps = 1.0e-4f;
    return std::fabs(a.min.x - b.min.x) <= kEps && std::fabs(a.max.x - b.max.x) <= kEps &&
           std::fabs(a.min.z - b.min.z) <= kEps && std::fabs(a.max.z - b.max.z) <= kEps;
}

std::vector<Mathematics::AABB> MergeBoxesPass(std::vector<Mathematics::AABB> boxes, int axis)
{
    if (boxes.size() < 2u)
        return boxes;

    std::sort(boxes.begin(), boxes.end(), [axis](const Mathematics::AABB& a, const Mathematics::AABB& b)
              {
                  if (axis == 0)
                      return BoxLess(a, b);
                  if (axis == 2)
                  {
                      if (a.min.y != b.min.y)
                          return a.min.y < b.min.y;
                      if (a.min.x != b.min.x)
                          return a.min.x < b.min.x;
                      if (a.max.x != b.max.x)
                          return a.max.x < b.max.x;
                      return a.min.z < b.min.z;
                  }
                  if (a.min.x != b.min.x)
                      return a.min.x < b.min.x;
                  if (a.min.z != b.min.z)
                      return a.min.z < b.min.z;
                  if (a.max.x != b.max.x)
                      return a.max.x < b.max.x;
                  if (a.max.z != b.max.z)
                      return a.max.z < b.max.z;
                  return a.min.y < b.min.y;
              });

    constexpr float32 kEps = 1.0e-4f;
    std::vector<Mathematics::AABB> merged;
    merged.reserve(boxes.size());
    merged.push_back(boxes[0]);

    for (size_t i = 1; i < boxes.size(); ++i)
    {
        Mathematics::AABB& back = merged.back();
        const Mathematics::AABB& cur = boxes[i];
        bool canMerge = false;
        if (axis == 0)
            canMerge = SameYZAndHeight(back, cur) && cur.min.x <= back.max.x + kEps;
        else if (axis == 2)
            canMerge = SameXZAndHeight(back, cur) && cur.min.z <= back.max.z + kEps;
        else
            canMerge = SameXZ(back, cur) && cur.min.y <= back.max.y + kEps;

        if (canMerge)
            back.Expand(cur);
        else
            merged.push_back(cur);
    }

    return merged;
}

} // namespace

SplatOccupancyGrid SplatOccupancyGrid::Build(const SplatCloud& cloud,
                                             float32 voxelSizeMeters,
                                             float32 minOpacity)
{
    SplatOccupancyGrid grid;
    grid.VoxelSizeMeters = std::max(voxelSizeMeters, 1.0e-3f);
    if (cloud.Empty())
        return grid;

    const float32 invVoxel = 1.0f / grid.VoxelSizeMeters;
    grid.KeyToCellIndex.Reserve(cloud.Size());

    for (uint32 i = 0u; i < static_cast<uint32>(cloud.Splats.size()); ++i)
    {
        const SplatGaussian& splat = cloud.Splats[i];
        if (splat.Opacity < minOpacity)
            continue;

        const int32 cx = static_cast<int32>(std::floor(splat.Position.x * invVoxel));
        const int32 cy = static_cast<int32>(std::floor(splat.Position.y * invVoxel));
        const int32 cz = static_cast<int32>(std::floor(splat.Position.z * invVoxel));
        const uint64 key = PackVoxelKey(cx, cy, cz);

        uint32 cellIdx = 0u;
        if (const uint32* existing = grid.KeyToCellIndex.Find(key))
        {
            cellIdx = *existing;
        }
        else
        {
            cellIdx = static_cast<uint32>(grid.Cells.size());
            SplatVoxelEntry entry{};
            entry.Cell = SplatVoxelCell{cx, cy, cz};
            const Mathematics::Vector3 bmin{
                static_cast<float32>(cx) * grid.VoxelSizeMeters,
                static_cast<float32>(cy) * grid.VoxelSizeMeters,
                static_cast<float32>(cz) * grid.VoxelSizeMeters};
            const Mathematics::Vector3 bmax{
                bmin.x + grid.VoxelSizeMeters,
                bmin.y + grid.VoxelSizeMeters,
                bmin.z + grid.VoxelSizeMeters};
            entry.Bounds = Mathematics::AABB{bmin, bmax};
            grid.Cells.push_back(std::move(entry));
            grid.KeyToCellIndex.InsertOrAssign(key, cellIdx);
        }

        SplatVoxelEntry& entry = grid.Cells[cellIdx];
        const float32 weight = std::max(splat.Opacity, 1.0e-3f);
        entry.MeanColor = entry.MeanColor + LinearDcColor(splat) * weight;
        entry.TotalOpacity += weight;
        entry.SplatCount += 1u;
        entry.SplatIndices.push_back(i);
    }

    for (SplatVoxelEntry& entry : grid.Cells)
    {
        if (entry.TotalOpacity > 0.0f)
            entry.MeanColor = entry.MeanColor * (1.0f / entry.TotalOpacity);
    }

    return grid;
}

const SplatVoxelEntry* SplatOccupancyGrid::FindCell(int32 x, int32 y, int32 z) const
{
    const uint32* idx = KeyToCellIndex.Find(PackVoxelKey(x, y, z));
    if (!idx || *idx >= Cells.size())
        return nullptr;
    return &Cells[*idx];
}

std::optional<uint32> SplatOccupancyGrid::PickCell(const Mathematics::Ray3D& localRay,
                                                   float32* outDistance) const
{
    float32 bestT = std::numeric_limits<float32>::infinity();
    std::optional<uint32> bestIdx;

    for (uint32 i = 0u; i < static_cast<uint32>(Cells.size()); ++i)
    {
        float32 tMin = 0.0f;
        float32 tMax = 0.0f;
        if (Mathematics::IntersectRayAABB(localRay, Cells[i].Bounds, tMin, tMax))
        {
            if (tMin < bestT)
            {
                bestT = tMin;
                bestIdx = i;
            }
        }
    }

    if (bestIdx.has_value() && outDistance)
        *outDistance = bestT;
    return bestIdx;
}

std::vector<Mathematics::AABB> SplatOccupancyGrid::ExtractCollisionBoxes(uint32 maxBoxes) const
{
    std::vector<Mathematics::AABB> boxes;
    if (Cells.empty() || maxBoxes == 0u)
        return boxes;

    boxes.reserve(Cells.size());
    for (const SplatVoxelEntry& entry : Cells)
        boxes.push_back(entry.Bounds);

    boxes = MergeBoxesPass(std::move(boxes), 0);
    boxes = MergeBoxesPass(std::move(boxes), 2);
    boxes = MergeBoxesPass(std::move(boxes), 1);

    if (boxes.size() > maxBoxes)
    {
        std::sort(boxes.begin(), boxes.end(), [](const Mathematics::AABB& a, const Mathematics::AABB& b)
                  {
                      const Mathematics::Vector3 sa = a.max - a.min;
                      const Mathematics::Vector3 sb = b.max - b.min;
                      return (sa.x * sa.y * sa.z) > (sb.x * sb.y * sb.z);
                  });
        boxes.resize(maxBoxes);
    }

    return boxes;
}

SplatRegionSelection GrowConnectedRegion(const SplatOccupancyGrid& grid,
                                         uint32 seedCellIndex,
                                         const SplatRegionGrowParams& params)
{
    SplatRegionSelection result;
    if (seedCellIndex >= grid.Cells.size() || params.MaxCells == 0u)
        return result;

    const SplatVoxelEntry& seed = grid.Cells[seedCellIndex];
    const Mathematics::Vector3 seedCenter = CellCenter(seed.Cell, grid.VoxelSizeMeters);
    const float32 groundCutoff = params.GroundY + params.GroundMarginMeters;
    const bool filterGround = params.StopAtGroundPlane && seedCenter.y > groundCutoff;
    const float32 maxRadiusSq = params.MaxRadiusMeters > 0.0f
                                    ? params.MaxRadiusMeters * params.MaxRadiusMeters
                                    : std::numeric_limits<float32>::infinity();

    std::queue<uint32> frontier;
    FlatSet<uint32> visited;
    visited.Reserve(std::min<size_t>(grid.Cells.size(), params.MaxCells));

    frontier.push(seedCellIndex);
    visited.Insert(seedCellIndex);

    while (!frontier.empty() && result.CellIndices.size() < params.MaxCells)
    {
        const uint32 currentIdx = frontier.front();
        frontier.pop();

        const SplatVoxelEntry& current = grid.Cells[currentIdx];
        result.CellIndices.push_back(currentIdx);
        result.Bounds.Expand(current.Bounds);
        result.SplatIndices.insert(result.SplatIndices.end(),
                                   current.SplatIndices.begin(),
                                   current.SplatIndices.end());

        if (result.CellIndices.size() >= params.MaxCells)
            break;

        for (int32 dx = -1; dx <= 1; ++dx)
        {
            for (int32 dy = -1; dy <= 1; ++dy)
            {
                for (int32 dz = -1; dz <= 1; ++dz)
                {
                    if (dx == 0 && dy == 0 && dz == 0)
                        continue;
                    if (!params.Use26Connectivity && (std::abs(dx) + std::abs(dy) + std::abs(dz)) != 1)
                        continue;

                    const uint64 neighborKey =
                        PackVoxelKey(current.Cell.X + dx, current.Cell.Y + dy, current.Cell.Z + dz);
                    const uint32* neighborIdxPtr = grid.KeyToCellIndex.Find(neighborKey);
                    if (!neighborIdxPtr || *neighborIdxPtr >= grid.Cells.size())
                        continue;
                    const uint32 neighborIdx = *neighborIdxPtr;
                    if (visited.Contains(neighborIdx))
                        continue;

                    const SplatVoxelEntry& neighbor = grid.Cells[neighborIdx];
                    const Mathematics::Vector3 neighborCenter = CellCenter(neighbor.Cell, grid.VoxelSizeMeters);
                    if (filterGround && neighborCenter.y <= groundCutoff)
                        continue;

                    const Mathematics::Vector3 fromSeed = neighborCenter - seedCenter;
                    if (fromSeed.LengthSquared() > maxRadiusSq)
                        continue;

                    if (params.MaxColorDistance > 0.0f)
                    {
                        const float32 distToNeighbor = (neighbor.MeanColor - current.MeanColor).Length();
                        const float32 distToSeed = (neighbor.MeanColor - seed.MeanColor).Length();
                        if (std::min(distToNeighbor, distToSeed) > params.MaxColorDistance)
                            continue;
                    }

                    visited.Insert(neighborIdx);
                    frontier.push(neighborIdx);
                }
            }
        }
    }

    if (!result.Bounds.IsEmpty())
    {
        result.Pivot = Mathematics::Vector3{
            0.5f * (result.Bounds.min.x + result.Bounds.max.x),
            result.Bounds.min.y,
            0.5f * (result.Bounds.min.z + result.Bounds.max.z)};
    }

    return result;
}

Mathematics::Matrix4x4 SplatRegionTransform::ToLocalMatrix() const
{
    glm::mat4 m(1.0f);
    m = glm::translate(m, glm::vec3(Translation.x + Pivot.x, Translation.y + Pivot.y, Translation.z + Pivot.z));
    m = m * glm::mat4_cast(glm::normalize(Rotation.GetGLM()));
    m = glm::scale(m, glm::vec3(Scale.x, Scale.y, Scale.z));
    m = glm::translate(m, glm::vec3(-Pivot.x, -Pivot.y, -Pivot.z));
    return Mathematics::Matrix4x4(m);
}

uint32 SplatRegionTable::CreateRegionFromSelection(const SplatCloud& cloud, const SplatRegionSelection& selection)
{
    if (Regions.empty())
        Regions.push_back(SplatRegionTransform{});
    if (SplatRegionIds.size() != cloud.Size())
        SplatRegionIds.resize(cloud.Size(), 0u);

    const uint32 regionId = static_cast<uint32>(Regions.size());
    SplatRegionTransform transform{};
    transform.Pivot = selection.Pivot;
    Regions.push_back(transform);

    for (uint32 splatIdx : selection.SplatIndices)
    {
        if (splatIdx < SplatRegionIds.size())
            SplatRegionIds[splatIdx] = regionId;
    }

    return regionId;
}

void SplatRegionTable::SetRegionTransform(uint32 regionId, const SplatRegionTransform& transform)
{
    if (regionId < Regions.size())
        Regions[regionId] = transform;
}

void SplatRegionTable::SetRegionVisible(uint32 regionId, bool visible)
{
    if (regionId < Regions.size())
        Regions[regionId].Visible = visible;
}

uint32 SplatRegionTable::DuplicateRegion(SplatCloud& cloud,
                                         uint32 sourceRegionId,
                                         const Mathematics::Vector3& offset)
{
    if (Regions.empty())
        Regions.push_back(SplatRegionTransform{});
    if (sourceRegionId >= Regions.size())
        return 0u;
    if (SplatRegionIds.size() != cloud.Size())
        SplatRegionIds.resize(cloud.Size(), 0u);

    const size_t originalCount = cloud.Splats.size();
    const uint32 newRegionId = static_cast<uint32>(Regions.size());
    SplatRegionTransform clonedTransform = Regions[sourceRegionId];
    clonedTransform.Translation = clonedTransform.Translation + offset;
    Regions.push_back(clonedTransform);

    for (size_t i = 0; i < originalCount; ++i)
    {
        if (SplatRegionIds[i] != sourceRegionId)
            continue;
        cloud.Splats.push_back(cloud.Splats[i]);
        SplatRegionIds.push_back(newRegionId);
    }

    cloud.RecomputeBounds();
    return newRegionId;
}

SplatCloud SplatRegionTable::BakeTransformedCloud(const SplatCloud& source) const
{
    SplatCloud baked;
    baked.ShDegree = source.ShDegree;
    if (source.Empty())
        return baked;

    baked.Splats.reserve(source.Splats.size());
    for (size_t i = 0; i < source.Splats.size(); ++i)
    {
        uint32 regionId = (i < SplatRegionIds.size()) ? SplatRegionIds[i] : 0u;
        if (regionId >= Regions.size())
            regionId = 0u;

        const SplatRegionTransform reg = Regions.empty() ? SplatRegionTransform{} : Regions[regionId];
        if (!reg.Visible || reg.OpacityScale <= 0.0f)
            continue;

        const SplatGaussian& src = source.Splats[i];
        const float32 bakedOpacity = Math::Clamp01(src.Opacity * reg.OpacityScale);
        if (bakedOpacity <= 0.0f)
            continue;

        const glm::mat4 m = reg.ToLocalMatrix().GetGLM();
        const glm::vec4 wp = m * glm::vec4(src.Position.x, src.Position.y, src.Position.z, 1.0f);
        const glm::quat combinedRot = glm::normalize(glm::normalize(reg.Rotation.GetGLM()) * src.Rotation.GetGLM());

        SplatGaussian dst = src;
        dst.Position = Mathematics::Vector3{wp.x, wp.y, wp.z};
        dst.Rotation = Mathematics::Quaternion(combinedRot);
        dst.Scale = Mathematics::Vector3{
            src.Scale.x * std::fabs(reg.Scale.x),
            src.Scale.y * std::fabs(reg.Scale.y),
            src.Scale.z * std::fabs(reg.Scale.z)};
        dst.Opacity = bakedOpacity;
        baked.Splats.push_back(dst);
    }

    baked.RecomputeBounds();
    return baked;
}

std::vector<uint8> SaveSplatRegionTable(const SplatRegionTable& table)
{
    std::vector<uint8> out;
    out.reserve(16u + table.Regions.size() * 60u + table.SplatRegionIds.size() * 4u);
    LittleEndianWriter writer(out);

    // Magic "SGR1" + version 1
    writer.Write<uint8>('S');
    writer.Write<uint8>('G');
    writer.Write<uint8>('R');
    writer.Write<uint8>('1');
    writer.Write<uint32>(1u);
    writer.Write<uint32>(static_cast<uint32>(table.Regions.size()));
    writer.Write<uint32>(static_cast<uint32>(table.SplatRegionIds.size()));

    for (const SplatRegionTransform& reg : table.Regions)
    {
        writer.WriteFloat32(reg.Translation.x);
        writer.WriteFloat32(reg.Translation.y);
        writer.WriteFloat32(reg.Translation.z);
        const auto& q = reg.Rotation.GetGLM();
        writer.WriteFloat32(q.w);
        writer.WriteFloat32(q.x);
        writer.WriteFloat32(q.y);
        writer.WriteFloat32(q.z);
        writer.WriteFloat32(reg.Scale.x);
        writer.WriteFloat32(reg.Scale.y);
        writer.WriteFloat32(reg.Scale.z);
        writer.WriteFloat32(reg.Pivot.x);
        writer.WriteFloat32(reg.Pivot.y);
        writer.WriteFloat32(reg.Pivot.z);
        writer.WriteFloat32(reg.OpacityScale);
        writer.Write<uint8>(reg.Visible ? 1u : 0u);
    }

    for (uint32 id : table.SplatRegionIds)
        writer.Write<uint32>(id);

    return out;
}

bool LoadSplatRegionTable(std::span<const uint8> bytes,
                          SplatRegionTable& outTable,
                          std::string* outError)
{
    LittleEndianReader reader(bytes);
    const uint8* magic = nullptr;
    if (!reader.Take(4u, magic) || magic[0] != 'S' || magic[1] != 'G' || magic[2] != 'R' || magic[3] != '1')
    {
        if (outError)
            *outError = "Invalid SplatRegionTable header (expected SGR1)";
        return false;
    }

    uint32 version = 0u;
    uint32 regionCount = 0u;
    uint32 splatIdCount = 0u;
    if (!reader.Read(version) || !reader.Read(regionCount) || !reader.Read(splatIdCount))
    {
        if (outError)
            *outError = "Truncated SplatRegionTable header";
        return false;
    }
    if (version != 1u)
    {
        if (outError)
            *outError = "Unsupported SplatRegionTable version";
        return false;
    }

    constexpr uint32 kMaxRegions = 1u << 20u;
    constexpr uint32 kMaxSplatIds = 1u << 25u;
    if (regionCount == 0u || regionCount > kMaxRegions || splatIdCount > kMaxSplatIds)
    {
        if (outError)
            *outError = "Invalid SplatRegionTable counts";
        return false;
    }

    SplatRegionTable loaded;
    loaded.Regions.resize(regionCount);
    for (uint32 i = 0u; i < regionCount; ++i)
    {
        SplatRegionTransform& reg = loaded.Regions[i];
        float32 qw = 1.0f, qx = 0.0f, qy = 0.0f, qz = 0.0f;
        uint8 vis = 1u;
        if (!reader.ReadFloat32(reg.Translation.x) || !reader.ReadFloat32(reg.Translation.y) ||
            !reader.ReadFloat32(reg.Translation.z) || !reader.ReadFloat32(qw) ||
            !reader.ReadFloat32(qx) || !reader.ReadFloat32(qy) || !reader.ReadFloat32(qz) ||
            !reader.ReadFloat32(reg.Scale.x) || !reader.ReadFloat32(reg.Scale.y) ||
            !reader.ReadFloat32(reg.Scale.z) || !reader.ReadFloat32(reg.Pivot.x) ||
            !reader.ReadFloat32(reg.Pivot.y) || !reader.ReadFloat32(reg.Pivot.z) ||
            !reader.ReadFloat32(reg.OpacityScale) || !reader.Read(vis))
        {
            if (outError)
                *outError = "Truncated SplatRegionTable region entry";
            return false;
        }
        reg.Rotation = Mathematics::Quaternion(glm::quat(qw, qx, qy, qz));
        reg.Visible = (vis != 0u);
    }

    loaded.SplatRegionIds.resize(splatIdCount);
    for (uint32 i = 0u; i < splatIdCount; ++i)
    {
        uint32 id = 0u;
        if (!reader.Read(id))
        {
            if (outError)
                *outError = "Truncated SplatRegionTable splat id list";
            return false;
        }
        loaded.SplatRegionIds[i] = (id < regionCount) ? id : 0u;
    }

    outTable = std::move(loaded);
    return true;
}

SplatCloud BuildDemoSplatScene()
{
    SplatCloud cloud;
    cloud.ShDegree = 0u;
    cloud.Splats.reserve(3200u);

    const Mathematics::Vector3 sunDir = Mathematics::Vector3{0.55f, 0.72f, -0.42f}.Normalize();
    auto srgbToLinear = [](float32 c)
    {
        return std::pow(Math::Clamp01(c), 2.2f);
    };

    auto linearToShDc = [](float32 r, float32 g, float32 b)
    {
        return Mathematics::Vector3{
            (r - 0.5f) / kShC0,
            (g - 0.5f) / kShC0,
            (b - 0.5f) / kShC0};
    };

    auto addSplat = [&](const Mathematics::Vector3& pos,
                        const Mathematics::Vector3& scale,
                        float32 r,
                        float32 g,
                        float32 b,
                        const Mathematics::Vector3& normal,
                        float32 opacity = 0.96f)
    {
        const float32 ndl = std::max(0.0f, Mathematics::Vector3::Dot(normal.NormalizeOr({0.0f, 1.0f, 0.0f}), sunDir));
        const float32 lit = 0.52f + 0.58f * ndl;
        // Scale sRGB-authored colors into calibrated linear radiance so splats stay crisp
        // below the default bloom threshold instead of washing out into pastel haze.
        constexpr float32 kRadianceScale = 0.48f;
        const float32 lr = srgbToLinear(r) * kRadianceScale * lit;
        const float32 lg = srgbToLinear(g) * kRadianceScale * lit;
        const float32 lb = srgbToLinear(b) * kRadianceScale * lit;

        SplatGaussian s{};
        s.Position = pos;
        s.Scale = scale;
        s.Rotation = Mathematics::Quaternion::Identity();
        s.Opacity = opacity;
        s.ShDc = linearToShDc(lr, lg, lb);
        cloud.Splats.push_back(s);
    };

    constexpr float32 kTwoPi = 2.0f * std::numbers::pi_v<float32>;

    // 1. Grassy meadow ground plane (y = 0.0)
    for (int gz = -20; gz <= 20; ++gz)
    {
        for (int gx = -20; gx <= 20; ++gx)
        {
            const float32 x = static_cast<float32>(gx) * 0.25f;
            const float32 z = static_cast<float32>(gz) * 0.25f;
            const float32 wave = 0.035f * std::sin(x * 0.9f) * std::cos(z * 0.9f);
            addSplat({x, 0.0f, z}, {0.21f, 0.035f, 0.21f},
                     0.20f + wave, 0.42f + wave, 0.16f + wave * 0.5f,
                     {0.0f, 1.0f, 0.0f}, 0.95f);
        }
    }

    // 2. Sandstone watchtower at (-1.6, 0, 0.0) with terracotta conical roof
    const Mathematics::Vector3 towerCenter{-1.6f, 0.0f, 0.0f};
    for (int iy = 0; iy < 18; ++iy)
    {
        const float32 y = 0.28f + static_cast<float32>(iy) * 0.18f;
        const float32 r = (iy >= 15) ? 0.84f : 0.72f;
        const int ringCount = 22;
        for (int k = 0; k < ringCount; ++k)
        {
            const float32 a = kTwoPi * (static_cast<float32>(k) + 0.5f * (iy & 1)) /
                              static_cast<float32>(ringCount);
            const float32 ca = std::cos(a);
            const float32 sa = std::sin(a);
            const float32 shade = ((iy + k) & 1) ? 0.05f : -0.05f;
            addSplat({towerCenter.x + ca * r, y, towerCenter.z + sa * r},
                     {0.13f, 0.13f, 0.13f},
                     0.78f + shade, 0.68f + shade, 0.52f + shade,
                     {ca, 0.12f, sa}, 0.98f);
        }
    }
    // Conical roof cap matching warm sandstone/terracotta tone so BFS keeps tower+roof together
    for (int iy = 0; iy < 6; ++iy)
    {
        const float32 t = static_cast<float32>(iy) / 5.0f;
        const float32 y = 3.44f + t * 0.90f;
        const float32 r = 0.88f * (1.0f - t) + 0.08f;
        const int ringCount = std::max(5, static_cast<int>(22.0f * (1.0f - t * 0.75f)));
        for (int k = 0; k < ringCount; ++k)
        {
            const float32 a = kTwoPi * static_cast<float32>(k) / static_cast<float32>(ringCount);
            const float32 ca = std::cos(a);
            const float32 sa = std::sin(a);
            addSplat({towerCenter.x + ca * r, y, towerCenter.z + sa * r},
                     {0.13f, 0.12f, 0.13f},
                     0.74f, 0.40f, 0.28f,
                     {ca * 0.75f, 0.66f, sa * 0.75f}, 0.98f);
        }
    }

    // 3. Two lush pine trees on the right side
    const Mathematics::Vector3 treeBases[] = {{2.1f, 0.0f, -1.2f}, {2.3f, 0.0f, 1.5f}};
    for (const auto& base : treeBases)
    {
        for (int iy = 0; iy < 6; ++iy)
        {
            const float32 y = 0.28f + static_cast<float32>(iy) * 0.18f;
            for (int k = 0; k < 6; ++k)
            {
                const float32 a = kTwoPi * static_cast<float32>(k) / 6.0f;
                const float32 ca = std::cos(a);
                const float32 sa = std::sin(a);
                addSplat({base.x + ca * 0.16f, y, base.z + sa * 0.16f},
                         {0.09f, 0.12f, 0.09f}, 0.36f, 0.22f, 0.13f,
                         {ca, 0.08f, sa}, 0.98f);
            }
        }
        for (int tier = 0; tier < 3; ++tier)
        {
            const float32 baseY = 1.05f + static_cast<float32>(tier) * 0.65f;
            const float32 baseR = 0.95f - static_cast<float32>(tier) * 0.22f;
            for (int iy = 0; iy < 5; ++iy)
            {
                const float32 t = static_cast<float32>(iy) / 4.0f;
                const float32 r = baseR * (1.0f - t * 0.78f);
                const float32 y = baseY + t * 0.68f;
                const int ringCount = std::max(5, static_cast<int>(18.0f * (1.0f - t * 0.6f)));
                for (int k = 0; k < ringCount; ++k)
                {
                    const float32 a = kTwoPi * (static_cast<float32>(k) + 0.5f * (iy & 1)) /
                                      static_cast<float32>(ringCount);
                    const float32 ca = std::cos(a);
                    const float32 sa = std::sin(a);
                    addSplat({base.x + ca * r, y, base.z + sa * r},
                             {0.14f, 0.12f, 0.14f},
                             0.11f + 0.03f * t, 0.44f + 0.07f * t, 0.16f,
                             {ca * 0.72f, 0.69f, sa * 0.72f}, 0.97f);
                }
            }
        }
    }

    // 4. Terracotta monolith near foreground center-right
    const Mathematics::Vector3 monoCenter{0.4f, 0.0f, 2.0f};
    for (int iy = 0; iy < 11; ++iy)
    {
        const float32 y = 0.28f + static_cast<float32>(iy) * 0.17f;
        for (int ix = -1; ix <= 1; ++ix)
        {
            for (int iz = -1; iz <= 1; ++iz)
            {
                if (ix == 0 && iz == 0)
                    continue;
                addSplat({monoCenter.x + ix * 0.22f, y, monoCenter.z + iz * 0.22f},
                         {0.12f, 0.12f, 0.12f}, 0.74f, 0.30f, 0.22f,
                         {static_cast<float32>(ix), (iy == 10) ? 0.8f : 0.15f, static_cast<float32>(iz)},
                         0.98f);
            }
        }
    }

    cloud.RecomputeBounds();
    return cloud;
}

} // namespace GameEngine::GaussianSplatting
