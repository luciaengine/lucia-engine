#pragma once

#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/Vector3Int.h"
#include "VoxImporter.h"
#include "VoxelChunk.h"
#include "VoxelDestruction.h"
#include "VoxelIslandSplitter.h"
#include "VoxelRemesh.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <type_traits>
#include <vector>

namespace GameEngine::Components
{

struct VoxelDestructionComponent
{
    std::uint32_t MaxRemeshChunksPerTick = 4u;
    std::uint32_t MaxRemeshTimeMicros = 0u;
    std::int32_t GroundY = 0;
    std::uint32_t MaxSplitVisitedVoxels = 65536u;
    bool SplitFloatingIslandsOnCarve = false;
    bool DetachFloatingIslands = true;
    bool TreatRegionBoundaryAsAnchored = false;
    std::uint8_t Reserved = 0u;

    bool operator==(const VoxelDestructionComponent&) const = default;
};

static_assert(std::is_trivially_copyable_v<VoxelDestructionComponent>,
              "VoxelDestructionComponent must remain trivially copyable for ECS snapshots.");
static_assert(sizeof(VoxelDestructionComponent) <= 64u,
              "VoxelDestructionComponent must remain compact POD (<= 64 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::VoxelWorld
{

using VoxelDebrisCallback = std::function<void(const VoxelIslandDescriptor&)>;

struct VoxelDestructionConfig
{
    RemeshBudget Budget{};
    std::int32_t GroundY = 0;
    std::size_t MaxSplitVisitedVoxels = 65536u;
    bool SplitFloatingIslandsOnCarve = false;
    bool DetachFloatingIslands = true;
    bool TreatRegionBoundaryAsAnchored = false;
    std::function<float(VoxelMaterialId)> DensityForMaterial;
    std::function<bool(const Mathematics::Vector3Int&, VoxelMaterialId)> IsAnchored;
};

struct VoxelDestructionCarveRequest
{
    VoxelPrimitive Primitive{};
    std::int32_t IslandScanPadding = 1;
    bool SplitFloatingIslands = false;
    bool HasIslandScanBoundsOverride = false;
    Mathematics::Vector3Int IslandScanMin{};
    Mathematics::Vector3Int IslandScanMax{};
};

struct VoxelDestructionTickResult
{
    std::size_t CarvesProcessed = 0u;
    std::size_t TotalCarvedVoxels = 0u;
    std::size_t EmissiveRemovedCount = 0u;
    std::size_t FloatingIslandsEmitted = 0u;
    bool SplitHitVisitCap = false;
    RemeshTickResult Remesh{};
    std::vector<VoxelChunkCoord> DirtyChunks;
};

/// Owns a world-bound VoxelDestructionVolume and processes optional .vox imports,
/// queued primitive carve requests, hitch-budgeted remeshing, and floating-island debris callbacks.
class VoxelDestructionSystem : public ECS::ISystem
{
public:
    explicit VoxelDestructionSystem(const VoxelDestructionConfig& config = {});
    ~VoxelDestructionSystem() override = default;

    const char* GetName() const override { return "VoxelDestructionSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    void BindWorld(std::uint64_t worldId, const Mathematics::Vector3& worldOrigin = {});
    std::uint64_t GetBoundWorldId() const noexcept { return m_BoundWorldId; }
    const Mathematics::Vector3& GetWorldOrigin() const noexcept { return m_WorldOrigin; }

    void Configure(const VoxelDestructionConfig& config);
    const VoxelDestructionConfig& GetConfig() const noexcept { return m_Config; }

    void SetDebrisCallback(VoxelDebrisCallback callback);

    VoxImportResult ImportVoxFile(const std::filesystem::path& path,
                                  const VoxChunkImportOptions& options = {},
                                  bool markDirty = true);

    void QueueCarve(const VoxelDestructionCarveRequest& request);
    void QueueCarveSphere(const Mathematics::Vector3& worldCenter,
                          float radius,
                          bool splitFloatingIslands = false);
    void QueueCarveBox(const Mathematics::Vector3& worldCenter,
                       const Mathematics::Vector3& halfExtents,
                       bool splitFloatingIslands = false);
    void QueueCarveCapsule(const Mathematics::Vector3& worldStart,
                           const Mathematics::Vector3& worldEnd,
                           float radius,
                           bool splitFloatingIslands = false);

    std::size_t PendingCarveCount() const noexcept { return m_PendingCarves.size(); }
    void ClearPendingCarves();

    VoxelDestructionTickResult Tick(float deltaTime);

    VoxelDestructionVolume& GetVolume() noexcept { return m_Volume; }
    const VoxelDestructionVolume& GetVolume() const noexcept { return m_Volume; }

    void Clear();

private:
    VoxelDestructionConfig m_Config{};
    VoxelDestructionVolume m_Volume;
    VoxelDebrisCallback m_DebrisCallback;
    std::vector<VoxelDestructionCarveRequest> m_PendingCarves;
    std::uint64_t m_BoundWorldId = 0u;
    Mathematics::Vector3 m_WorldOrigin{};
};

} // namespace GameEngine::VoxelWorld
