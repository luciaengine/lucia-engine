#pragma once

// Compact 3D Eulerian air-advection snow powder plume simulation with precomputed
// sun/sky transmittance. Adapted from dxu/wobble-fx (snow/docs/powder/{flow,cloud,grid}.mjs,
// MIT License, Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Engine
{

/// @brief Compact 3D snow powder dust volume (32 x 16 x 32 cells) supporting
///        impulse injection, semi-Lagrangian advection, heavy-dust sinking,
///        vorticity swirl, dissipation, and precomputed sun/sky transmittance.
///        Not thread-safe; synchronize external access across threads.
class SnowPowderSim
{
public:
    static constexpr uint32 kWidth = 32u;
    static constexpr uint32 kHeight = 16u;
    static constexpr uint32 kDepth = 32u;
    static constexpr float32 kDefaultCellSize = 0.25f;
    static constexpr float32 kMaxDensity = 4.0f;

    SnowPowderSim() = default;
    explicit SnowPowderSim(float32 cellSizeMeters);

    /// @brief Clears velocity, density, and transmittance back to idle.
    void Clear();

    /// @brief Injects a spherical plume impulse and velocity burst into the volume.
    void Push(const Mathematics::Vector3& worldPosition, float32 radiusMeters,
              const Mathematics::Vector3& velocity, float32 outwardSpeed, float32 amount);

    /// @brief Shifts the air volume corner snapped to whole cells, preserving active dust.
    void CenterAround(const Mathematics::Vector3& focusWorld, float32 groundY);

    /// @brief Advances advection, swirl, dissipation, and sun/sky transmittance when busy.
    void Step(float32 deltaSeconds, const Mathematics::Vector3& windVelocity,
              const Mathematics::Vector3& toSunDirection, float32 groundY, bool allowWindPickup);

    bool IsBusy() const { return m_Busy; }
    uint64 GetRevision() const { return m_Revision; }
    float32 GetCellSize() const { return m_CellSize; }
    float32 GetAgeSeconds() const { return m_AgeSeconds; }
    Mathematics::Vector3 GetCorner() const { return m_Corner; }
    Mathematics::Vector3 GetSize() const
    {
        return {static_cast<float32>(kWidth) * m_CellSize,
                static_cast<float32>(kHeight) * m_CellSize,
                static_cast<float32>(kDepth) * m_CellSize};
    }

    float32 SampleDensity(float32 worldX, float32 worldY, float32 worldZ) const;
    /// @brief Packed RGBA8 3D volume: R = density/4, G = sunTransmittance, B = skyTransmittance, A = 255.
    std::span<const uint8> GetPackedVolumeRgba8() const { return m_PackedRgba8; }

private:
    struct Impulse
    {
        Mathematics::Vector3 Position{};
        float32 Radius = 0.25f;
        Mathematics::Vector3 Velocity{};
        float32 OutwardSpeed = 0.0f;
        float32 Amount = 0.0f;
    };

    static constexpr size_t kCellCount = static_cast<size_t>(kWidth) * kHeight * kDepth;
    static size_t CellIndex(uint32 x, uint32 y, uint32 z)
    {
        return (static_cast<size_t>(z) * kHeight + y) * kWidth + x;
    }

    void EnsureAllocated();
    Mathematics::Vector3 SampleVelocityClamped(float32 gx, float32 gy, float32 gz) const;
    float32 SampleDensityClamped(float32 gx, float32 gy, float32 gz) const;
    float32 TraceOpticalDepth(const Mathematics::Vector3& startCell, const Mathematics::Vector3& dir,
                              float32 maxMeters, uint32 maxSteps, float32 strideGrowth) const;

    float32 m_CellSize = kDefaultCellSize;
    Mathematics::Vector3 m_Corner{-4.0f, -0.5f, -4.0f};
    std::vector<Impulse> m_PendingImpulses;
    std::vector<Mathematics::Vector3> m_Velocity;
    std::vector<Mathematics::Vector3> m_ScratchVelocity;
    std::vector<float32> m_Density;
    std::vector<float32> m_ScratchDensity;
    std::vector<uint8> m_PackedRgba8;
    float32 m_QuietSeconds = 100.0f;
    float32 m_AgeSeconds = 0.0f;
    uint64 m_Revision = 0u;
    bool m_Busy = false;
};

} // namespace GameEngine::Engine
