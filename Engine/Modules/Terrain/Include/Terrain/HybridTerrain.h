#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Terrain
{

inline constexpr uint32 kHybridTerrainBrickCells = 16;

struct HybridTerrainConfig
{
    uint32 CellsX = 0;
    uint32 CellsY = 0;
    uint32 CellsZ = 0;
    float32 CellSize = 1.0f;
    float32 Bottom = 0.0f;
};

enum class HybridTerrainOperation : uint8
{
    Add,
    Subtract,
};

struct HybridTerrainEdit
{
    HybridTerrainOperation Operation = HybridTerrainOperation::Subtract;
    Mathematics::Vector3 Start{};
    Mathematics::Vector3 End{};
    float32 Radius = 0.0f;
};

struct HybridTerrainVertex
{
    Mathematics::Vector3 Position;
    Mathematics::Vector3 Normal;
};

/// One brick's surface for both rendering and collision. X, Y and Z are brick coordinates.
struct HybridTerrainBrick
{
    uint32 X = 0;
    uint32 Y = 0;
    uint32 Z = 0;
    uint64 Revision = 0;
    std::vector<HybridTerrainVertex> Vertices;
    std::vector<uint32> Indices;
};

/// An editable part of a heightfield on a shared, Y-up lattice in local space.
class HybridTerrain
{
public:
    /// Sets the base heights in Z-major order, with X contiguous. Heights are local Y in meters.
    /// X and Z start at zero. All heights must lie strictly inside the vertical bounds.
    /// A rejected input leaves the previous terrain intact.
    bool Initialize(const HybridTerrainConfig& config, std::span<const float32> heights);

    /// Queues a capsule edit in local meters. Applies edits in insertion order.
    bool AppendEdit(const HybridTerrainEdit& edit);

    /// Rebuilds the pending bricks and returns the number rebuilt.
    uint32 RebuildDirtyBricks();

    /// Returns rebuilt bricks. A queued edit or rebuild can invalidate the span.
    std::span<const HybridTerrainBrick> GetBricks() const { return m_Bricks; }

private:
    struct PendingBrick
    {
        uint32 Key = 0;
        std::vector<uint32> EditIndices;
        bool Dirty = false;
    };

    PendingBrick& FindOrAddBrick(uint32 x, uint32 y, uint32 z);
    void RebuildBrick(HybridTerrainBrick& brick, std::span<const uint32> editIndices) const;

    uint64 m_NextRevision = 1;
    HybridTerrainConfig m_Config;
    std::vector<float32> m_Heights;
    std::vector<HybridTerrainEdit> m_Edits;
    std::vector<PendingBrick> m_PendingBricks;
    std::vector<HybridTerrainBrick> m_Bricks;
    std::vector<uint32> m_DirtyKeys;
};

} // namespace GameEngine::Terrain
