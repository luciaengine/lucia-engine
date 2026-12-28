#include "VoxelIslandSplitter.h"

#include "Types/Types.h"

#include <algorithm>
#include <array>

namespace GameEngine::VoxelWorld
{
namespace
{

struct VoxelPositionHash
{
    std::size_t operator()(const Mathematics::Vector3Int& position) const noexcept
    {
        const std::uint64_t hashX = static_cast<std::uint64_t>(static_cast<std::uint32_t>(position.X)) * 0x9E3779B97F4A7C15ULL;
        const std::uint64_t hashY = static_cast<std::uint64_t>(static_cast<std::uint32_t>(position.Y)) * 0xBF58476D1CE4E5B9ULL;
        const std::uint64_t hashZ = static_cast<std::uint64_t>(static_cast<std::uint32_t>(position.Z)) * 0x94D049BB133111EBULL;
        std::uint64_t combined = hashX ^ hashY ^ hashZ;
        combined ^= combined >> 30;
        combined *= 0xBF58476D1CE4E5B9ULL;
        combined ^= combined >> 27;
        combined *= 0x94D049BB133111EBULL;
        combined ^= combined >> 31;
        return static_cast<std::size_t>(combined);
    }
};

constexpr std::array<Mathematics::Vector3Int, 6> kCardinalOffsets = {{
    {1, 0, 0},
    {-1, 0, 0},
    {0, 1, 0},
    {0, -1, 0},
    {0, 0, 1},
    {0, 0, -1}
}};

bool IsInsideRegion(const Mathematics::Vector3Int& position,
                    const Mathematics::Vector3Int& regionMin,
                    const Mathematics::Vector3Int& regionMax) noexcept
{
    return position.X >= regionMin.X && position.X <= regionMax.X &&
           position.Y >= regionMin.Y && position.Y <= regionMax.Y &&
           position.Z >= regionMin.Z && position.Z <= regionMax.Z;
}

} // namespace

IslandSplitResult SplitFloatingIslands(VoxelDestructionVolume& volume,
                                       const IslandSplitOptions& options)
{
    IslandSplitResult result;
    if (options.RegionMin.X > options.RegionMax.X ||
        options.RegionMin.Y > options.RegionMax.Y ||
        options.RegionMin.Z > options.RegionMax.Z)
    {
        return result;
    }

    FastHashSet<Mathematics::Vector3Int, VoxelPositionHash> visited;
    std::vector<Mathematics::Vector3Int> queue;
    std::vector<IslandVoxel> componentVoxels;

    for (std::int32_t z = options.RegionMin.Z; z <= options.RegionMax.Z; ++z)
    {
        for (std::int32_t y = options.RegionMin.Y; y <= options.RegionMax.Y; ++y)
        {
            for (std::int32_t x = options.RegionMin.X; x <= options.RegionMax.X; ++x)
            {
                const Mathematics::Vector3Int seedPos(x, y, z);
                if (visited.contains(seedPos))
                    continue;
                if (volume.GetVoxel(seedPos) == kMaterialAir)
                    continue;

                if (result.VisitedVoxelCount >= options.MaxVisitedVoxels)
                {
                    result.HitVisitCap = true;
                    return result;
                }

                visited.insert(seedPos);
                queue.clear();
                componentVoxels.clear();
                queue.push_back(seedPos);

                bool anchored = false;
                double weightedX = 0.0;
                double weightedY = 0.0;
                double weightedZ = 0.0;
                double totalMass = 0.0;
                Mathematics::AABB worldBounds = Mathematics::AABB::Empty();

                std::size_t queueHead = 0;
                while (queueHead < queue.size())
                {
                    const Mathematics::Vector3Int currentPos = queue[queueHead++];
                    const VoxelMaterialId material = volume.GetVoxel(currentPos);
                    if (material == kMaterialAir)
                        continue;

                    ++result.VisitedVoxelCount;
                    componentVoxels.push_back(IslandVoxel{currentPos, material});

                    const float density = options.DensityForMaterial
                        ? std::max(0.0f, options.DensityForMaterial(material))
                        : 1.0f;
                    const double mass = static_cast<double>(density);
                    totalMass += mass;
                    weightedX += (static_cast<double>(currentPos.X) + 0.5) * mass;
                    weightedY += (static_cast<double>(currentPos.Y) + 0.5) * mass;
                    weightedZ += (static_cast<double>(currentPos.Z) + 0.5) * mass;

                    worldBounds.Expand(Mathematics::Vector3(
                        static_cast<float>(currentPos.X),
                        static_cast<float>(currentPos.Y),
                        static_cast<float>(currentPos.Z)));
                    worldBounds.Expand(Mathematics::Vector3(
                        static_cast<float>(currentPos.X + 1),
                        static_cast<float>(currentPos.Y + 1),
                        static_cast<float>(currentPos.Z + 1)));

                    if (currentPos.Y <= options.GroundY)
                        anchored = true;
                    if (!anchored && options.IsAnchored && options.IsAnchored(currentPos, material))
                        anchored = true;

                    for (const Mathematics::Vector3Int& offset : kCardinalOffsets)
                    {
                        const Mathematics::Vector3Int neighborPos = currentPos + offset;
                        if (!IsInsideRegion(neighborPos, options.RegionMin, options.RegionMax))
                        {
                            if (options.TreatRegionBoundaryAsAnchored &&
                                volume.GetVoxel(neighborPos) != kMaterialAir)
                            {
                                anchored = true;
                            }
                            continue;
                        }

                        if (visited.contains(neighborPos))
                            continue;
                        if (volume.GetVoxel(neighborPos) == kMaterialAir)
                            continue;

                        if (result.VisitedVoxelCount + (queue.size() - queueHead) >= options.MaxVisitedVoxels)
                        {
                            result.HitVisitCap = true;
                            anchored = true;
                            break;
                        }

                        visited.insert(neighborPos);
                        queue.push_back(neighborPos);
                    }
                }

                if (componentVoxels.empty())
                    continue;

                if (anchored)
                {
                    ++result.AnchoredComponentCount;
                    continue;
                }

                VoxelIslandDescriptor descriptor;
                descriptor.Voxels = std::move(componentVoxels);
                descriptor.TotalMass = static_cast<float>(totalMass);
                descriptor.WorldBounds = worldBounds;

                if (totalMass > 0.0)
                {
                    descriptor.CenterOfMass = Mathematics::Vector3(
                        static_cast<float>(weightedX / totalMass),
                        static_cast<float>(weightedY / totalMass),
                        static_cast<float>(weightedZ / totalMass));
                }
                else
                {
                    descriptor.CenterOfMass = (worldBounds.min + worldBounds.max) * 0.5f;
                }

                descriptor.LocalBounds = Mathematics::AABB{
                    worldBounds.min - descriptor.CenterOfMass,
                    worldBounds.max - descriptor.CenterOfMass
                };

                result.FloatingIslands.push_back(std::move(descriptor));
            }
        }
    }

    if (options.DetachFromVolume)
    {
        for (const VoxelIslandDescriptor& island : result.FloatingIslands)
        {
            for (const IslandVoxel& voxel : island.Voxels)
                volume.SetVoxel(voxel.WorldPosition, kMaterialAir, false, &result.DirtyChunks);
        }
    }

    return result;
}

} // namespace GameEngine::VoxelWorld
