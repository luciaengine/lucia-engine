#pragma once

// Persistent 2D snow track height/compaction/loose-rim field and 3D tileable Worley powder
// billow slice generator. Adapted from dxu/wobble-fx (snow/docs/snow/tracks.mjs and
// snow/docs/powder/billows.mjs, MIT License, Copyright (c) 2026 dxu); PCG3D integer hash
// adapted from markjarzynski/PCG3D (MIT License, Copyright 2020 Mark Jarzynski & Marc Olano).
// See THIRD_PARTY_NOTICES.md.

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Engine
{

/// @brief Per-texel state for a persistent snow track field.
struct SnowTrackCell
{
    float32 HeightDelta = 0.0f; ///< Vertical displacement from untouched snow (meters).
    float32 Compaction = 0.0f;  ///< Packing factor [0, 1] resisting slump.
    float32 LooseRim = 0.0f;    ///< Displaced loose snow fraction [0, 1] slumping at repose angle.
};

/// @brief Persistent 2D snow displacement field supporting boot prints, swept spheres,
///        cohesion-aware repose slumping, and wind-sheltered snow burial.
///        Not thread-safe; synchronize external access across threads.
class SnowTrackField
{
public:
    SnowTrackField(uint32 resolution, float32 worldSizeMeters, const Mathematics::Vector2& center = {});

    /// @brief Resets all cells to untouched snow.
    void Clear();

    /// @brief Signed distance to a boot sole silhouette in sole-local meters (negative inside).
    static float32 BootSoleSdf(const Mathematics::Vector2& localSolePoint);

    /// @brief Presses a boot sole into the snow with ragged edges, tread relief, and forward-plowed rim.
    void PressBoot(const Mathematics::Vector3& worldFoot, float32 soleElevation, float32 headingRadians,
                   bool leftFoot, float32 baseSnowHeight = 0.12f);

    /// @brief Sweeps a sphere from @p fromWorld to @p toWorld, carving a compacted trench and side rims.
    void PressSphere(const Mathematics::Vector3& fromWorld, const Mathematics::Vector3& toWorld,
                     float32 radiusMeters, float32 baseSnowHeight = 0.12f);

    /// @brief Relaxes steep slopes across 8 neighbors according to packed cohesion and loose repose angle.
    void StepSlump(uint32 iterations = 1u, float32 baseSnowHeight = 0.12f);

    /// @brief Fills hollows and softens rims with fresh wind-blown snow, faster in upwind-sheltered lee cells.
    void StepBury(float32 amount, const Mathematics::Vector2& windDirection = {0.93f, 0.37f});

    const SnowTrackCell& SampleCell(uint32 x, uint32 z) const;
    SnowTrackCell SampleWorld(float32 worldX, float32 worldZ) const;

    uint32 GetResolution() const { return m_Resolution; }
    float32 GetWorldSize() const { return m_WorldSize; }
    float32 GetCellSize() const { return m_CellSize; }
    Mathematics::Vector2 GetCenter() const { return m_Center; }
    std::span<const SnowTrackCell> GetCells() const { return m_Cells; }

private:
    uint32 CellIndex(uint32 x, uint32 z) const { return z * m_Resolution + x; }
    Mathematics::Vector2 CellToWorld(uint32 x, uint32 z) const;
    void EnsureScratch();

    uint32 m_Resolution = 1u;
    float32 m_WorldSize = 1.0f;
    float32 m_CellSize = 1.0f;
    Mathematics::Vector2 m_Center{};
    std::vector<SnowTrackCell> m_Cells;
    std::vector<SnowTrackCell> m_Scratch;
    bool m_HasMarked = false;
};

/// @brief Generates one Z slice of a 3D tileable Worley powder billow texture.
/// @param volumeSize Edge length in texels along X, Y, and Z.
/// @param sliceIndex Z slice index in [0, volumeSize).
/// @param outSlice Destination span of size volumeSize * volumeSize; .x = coarse (4/8/16), .y = fine (8/16/32).
void GeneratePowderBillowSlice(uint32 volumeSize, uint32 sliceIndex, std::span<Mathematics::Vector2> outSlice);

} // namespace GameEngine::Engine
