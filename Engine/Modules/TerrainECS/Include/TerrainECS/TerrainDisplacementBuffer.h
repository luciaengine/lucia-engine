// SPDX-License-Identifier: MIT

#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <functional>
#include <limits>
#include <span>

namespace GameEngine::TerrainECS
{

// Configuration for a target-centered multi-density toroidal displacement clipmap.
struct TerrainDisplacementBufferConfig
{
    // Texels per side for each concentric density ring (must be >= 2).
    uint32 RingResolution = 64u;
    // Number of concentric density rings ordered from finest (0) to coarsest (RingCount - 1).
    uint32 RingCount = 4u;
    // World-space spacing between adjacent texels in ring 0.
    float32 FinestTexelSize = 0.25f;
    // Multiplicative spacing factor between consecutive rings.
    float32 RingScaleFactor = 2.0f;
    // Texel shift magnitude that triggers a full ring reset instead of strip scrolling.
    // 0 defaults to RingResolution.
    uint32 TeleportResetThresholdTexels = 0u;
};

// Half-open rectangle [MinGlobalX, MaxGlobalX) x [MinGlobalZ, MaxGlobalZ) in a ring's
// global integer texel space that needs rebaking after a recenter.
struct TerrainDisplacementDirtyRect
{
    uint32 RingIndex = 0u;
    int64 MinGlobalX = 0;
    int64 MinGlobalZ = 0;
    int64 MaxGlobalX = 0;
    int64 MaxGlobalZ = 0;

    bool IsEmpty() const { return MaxGlobalX <= MinGlobalX || MaxGlobalZ <= MinGlobalZ; }

    uint64 TexelCount() const
    {
        if (IsEmpty())
            return 0u;
        return static_cast<uint64>(MaxGlobalX - MinGlobalX) *
               static_cast<uint64>(MaxGlobalZ - MinGlobalZ);
    }
};

// Per-ring summary of invalidated regions produced by a recenter or update call.
struct TerrainDisplacementRingUpdate
{
    uint32 RingIndex = 0u;
    bool FullReset = false;
    int64 DeltaTexelX = 0;
    int64 DeltaTexelZ = 0;
    uint64 DirtyTexelCount = 0u;
    uint32 DirtyRectCount = 0u;
    // At most 2 non-overlapping border strips on a partial diagonal shift, or 1 rect on full reset.
    std::array<TerrainDisplacementDirtyRect, 2> DirtyRects{};
};

// Aggregate report across all rings returned by Recenter/Update/Reset.
struct TerrainDisplacementUpdateReport
{
    Vector<TerrainDisplacementRingUpdate> Rings;
    uint64 TotalDirtyTexels = 0u;
    uint32 FullResetRingCount = 0u;
    uint32 ShiftedRingCount = 0u;
};

// Result of sampling the clipmap at a world position and vertex grid step size.
struct TerrainDisplacementSample
{
    Mathematics::Vector3 Displacement{ 0.0f, 0.0f, 0.0f };
    uint32 RingIndex = std::numeric_limits<uint32>::max();
    bool Found = false;
};

// Callback invoked for each newly exposed or invalidated texel during Update/Reset.
// Parameters: ringIndex, worldXZ coordinate of the texel, and that ring's texel spacing.
using TerrainDisplacementBakeFn =
    std::function<Mathematics::Vector3(uint32 ringIndex,
                                       const Mathematics::Vector2& worldXZ,
                                       float32 texelSize)>;

// Target-centered multi-density toroidal clipmap storing normal-directed XYZ displacement offsets.
// When the tracked target shifts across texel boundaries, existing interior texels remain in place
// at their toroidal slots and only newly exposed border strips are marked dirty and rebaked.
class TerrainDisplacementBuffer
{
public:
    static constexpr uint32 kInvalidRing = std::numeric_limits<uint32>::max();

    explicit TerrainDisplacementBuffer(const TerrainDisplacementBufferConfig& config = {});

    // Converts a scalar displacement magnitude and surface normal into a world-space XYZ offset.
    static Mathematics::Vector3 MakeNormalDisplacement(const Mathematics::Vector3& surfaceNormal,
                                                       float32 scalarDisplacement);

    // Recenters rings around targetWorldXZ without invoking a bake callback.
    // Callers can inspect the returned dirty rectangles to schedule external GPU/CPU bakes.
    TerrainDisplacementUpdateReport Recenter(const Mathematics::Vector2& targetWorldXZ);

    // Recenters rings around targetWorldXZ and invokes bakeFn solely for dirty texels.
    TerrainDisplacementUpdateReport Update(const Mathematics::Vector2& targetWorldXZ,
                                           const TerrainDisplacementBakeFn& bakeFn);

    // Forces a full reset and rebake of every ring centered on targetWorldXZ.
    TerrainDisplacementUpdateReport Reset(const Mathematics::Vector2& targetWorldXZ,
                                          const TerrainDisplacementBakeFn& bakeFn);

    // Marks all rings uninitialized so the next Recenter/Update performs a full reset.
    void InvalidateAll();

    // Selects the finest covering ring appropriate for the queried world position and vertex step size.
    uint32 SelectRing(const Mathematics::Vector2& worldXZ, float32 vertexStepSize) const;

    // Bilinearly samples the ring best matching worldXZ and vertexStepSize.
    TerrainDisplacementSample Sample(const Mathematics::Vector2& worldXZ,
                                     float32 vertexStepSize) const;

    // Bilinearly samples a specific ring directly (clamped to that ring's covered region).
    Mathematics::Vector3 SampleRingBilinear(uint32 ringIndex,
                                            const Mathematics::Vector2& worldXZ) const;

    // Direct texel read/write in global integer texel coordinates (mapped toroidally to atlas slots).
    void SetTexel(uint32 ringIndex,
                  int64 globalTexelX,
                  int64 globalTexelZ,
                  const Mathematics::Vector3& displacement);
    Mathematics::Vector3 GetTexel(uint32 ringIndex,
                                  int64 globalTexelX,
                                  int64 globalTexelZ) const;

    // Converts a global integer texel coordinate in ringIndex to its world-space XZ coordinate.
    Mathematics::Vector2 GlobalTexelToWorldXZ(uint32 ringIndex,
                                              int64 globalTexelX,
                                              int64 globalTexelZ) const;

    // Converts a global integer texel coordinate to its physical toroidal atlas slot index.
    uint32 GlobalTexelToSlotIndex(uint32 ringIndex,
                                  int64 globalTexelX,
                                  int64 globalTexelZ) const;

    const TerrainDisplacementBufferConfig& GetConfig() const { return m_Config; }
    uint32 GetRingCount() const { return static_cast<uint32>(m_Rings.size()); }
    uint32 GetRingResolution() const { return m_Config.RingResolution; }
    float32 GetRingTexelSize(uint32 ringIndex) const;
    float32 GetRingWorldExtent(uint32 ringIndex) const;
    int64 GetRingOriginTexelX(uint32 ringIndex) const;
    int64 GetRingOriginTexelZ(uint32 ringIndex) const;
    bool IsRingInitialized(uint32 ringIndex) const;
    bool IsInsideRingBounds(uint32 ringIndex, const Mathematics::Vector2& worldXZ) const;

    std::span<const Mathematics::Vector3> GetAtlasData() const { return m_Atlas; }
    std::span<const Mathematics::Vector3> GetRingAtlasSlice(uint32 ringIndex) const;

private:
    struct RingState
    {
        float32 TexelSize = 1.0f;
        int64 OriginTexelX = 0;
        int64 OriginTexelZ = 0;
        size_t AtlasOffset = 0u;
        bool Initialized = false;
    };

    static uint32 PositiveMod(int64 value, uint32 modulus);
    TerrainDisplacementRingUpdate RecenterRing(uint32 ringIndex,
                                               const Mathematics::Vector2& targetWorldXZ);
    void BakeDirtyRect(const TerrainDisplacementDirtyRect& rect,
                       const TerrainDisplacementBakeFn& bakeFn);
    void ClearRing(uint32 ringIndex);

    TerrainDisplacementBufferConfig m_Config{};
    Vector<RingState> m_Rings;
    Vector<Mathematics::Vector3> m_Atlas;
};

} // namespace GameEngine::TerrainECS
