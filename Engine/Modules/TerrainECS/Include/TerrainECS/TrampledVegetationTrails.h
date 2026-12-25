// SPDX-License-Identifier: MIT
// Clean-room C++20 implementation inspired by the design concept of toroidal
// camera-centered trampled vegetation trail maps (design reference: /trampled-vegetation-trails).
// No external code, shaders, or assets were copied.

#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Types.h"

#include <array>
#include <span>
#include <type_traits>

namespace GameEngine::TerrainECS
{

// Configuration for a camera-centered toroidal wrapping vegetation trail map.
struct TrampledVegetationTrailsConfig
{
    // Texels per side of the square toroidal grid (sanitized to >= 2).
    uint32 Resolution = 128u;
    // World-space spacing between adjacent texels in meters (sanitized to > 0).
    float32 TexelSize = 0.25f;
    // Exponential elastic recovery rate per second for trampling strength (0 disables recovery).
    float32 StrengthRecoveryRate = 0.25f;
    // Exponential recovery rate per second for foliage lean vector toward upright.
    float32 LeanRecoveryRate = 0.35f;
    // Exponential recovery rate per second for bruised/pale discoloration factor.
    float32 PaleRecoveryRate = 0.10f;
    // Texel shift magnitude that triggers a full reset instead of edge-strip clearing (0 = Resolution).
    uint32 TeleportResetThresholdTexels = 0u;
    // Maximum allowed blend strength clamped per texel [0, 1].
    float32 MaxStrength = 1.0f;
    // Maximum allowed pale discoloration clamped per texel [0, 1].
    float32 MaxPaleAmount = 1.0f;
};

// Per-texel trampled vegetation state matching RGBA32F layout directly for GPU upload.
struct TrampledVegetationTexel
{
    // Trample compression/flattening intensity in [0, 1].
    float32 Strength = 0.0f;
    // Horizontal lean direction X component in world XZ space (length <= 1).
    float32 LeanX = 0.0f;
    // Horizontal lean direction Z component (stored as Y in RG texture channels) in world XZ space (length <= 1).
    float32 LeanY = 0.0f;
    // Foliage bruising / pale desiccation factor in [0, 1].
    float32 PaleAmount = 0.0f;

    Mathematics::Vector2 GetLeanVector() const { return Mathematics::Vector2(LeanX, LeanY); }
};

static_assert(std::is_standard_layout_v<TrampledVegetationTexel>);
static_assert(sizeof(TrampledVegetationTexel) == 4u * sizeof(float32));

// Half-open rectangle [MinGlobalX, MaxGlobalX) x [MinGlobalZ, MaxGlobalZ) in global integer texel space.
struct VegetationTrailDirtyRect
{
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

    bool Contains(int64 globalX, int64 globalZ) const
    {
        return !IsEmpty() &&
               globalX >= MinGlobalX && globalX < MaxGlobalX &&
               globalZ >= MinGlobalZ && globalZ < MaxGlobalZ;
    }

    void ExpandToInclude(int64 globalX, int64 globalZ);
    void ExpandToInclude(const VegetationTrailDirtyRect& other);
};

// Half-open rectangle [MinSlotX, MaxSlotX) x [MinSlotZ, MaxSlotZ) inside wrapped atlas space
// [0, Resolution) x [0, Resolution) for compact partial GPU texture uploads.
struct VegetationTrailUploadRect
{
    uint32 MinSlotX = 0u;
    uint32 MinSlotZ = 0u;
    uint32 MaxSlotX = 0u;
    uint32 MaxSlotZ = 0u;

    bool IsEmpty() const { return MaxSlotX <= MinSlotX || MaxSlotZ <= MinSlotZ; }

    uint64 TexelCount() const
    {
        if (IsEmpty())
            return 0u;
        return static_cast<uint64>(MaxSlotX - MinSlotX) *
               static_cast<uint64>(MaxSlotZ - MinSlotZ);
    }
};

// Summary of focus snapping and cleared newly entered border strips produced by UpdateFocus or Reset.
struct VegetationTrailScrollReport
{
    bool Initialized = false;
    bool FullReset = false;
    int64 DeltaTexelX = 0;
    int64 DeltaTexelZ = 0;
    uint64 ClearedTexelCount = 0u;
    uint32 ClearedRectCount = 0u;
    std::array<VegetationTrailDirtyRect, 2> ClearedRects{};
};

// Result returned by vegetation stamping operations.
struct VegetationTrailStampResult
{
    bool Applied = false;
    uint64 ModifiedTexelCount = 0u;
    VegetationTrailDirtyRect DirtyRect{};
};

// Radial footstep imprint flattening and parting foliage outward from CenterWorldXZ.
struct VegetationFootstepStamp
{
    Mathematics::Vector2 CenterWorldXZ{ 0.0f, 0.0f };
    float32 Radius = 0.35f;
    // Peak flattening strength in [0, 1].
    float32 Strength = 0.85f;
    // Radial outward lean multiplier in [0, 1].
    float32 LeanAmount = 0.9f;
    // Peak bruised/pale amount in [0, 1].
    float32 PaleAmount = 0.4f;
    // Optional travel direction bias blended with radial parting.
    Mathematics::Vector2 TravelDirectionXZ{ 0.0f, 0.0f };
    // Fraction [0, 1] blending travel direction over radial outward push.
    float32 TravelDirectionBias = 0.0f;
};

// Continuous swept body parting segment pushing foliage laterally away from the capsule path.
struct VegetationBodyPartingStamp
{
    Mathematics::Vector2 StartWorldXZ{ 0.0f, 0.0f };
    Mathematics::Vector2 EndWorldXZ{ 0.0f, 0.0f };
    float32 Radius = 0.6f;
    // Peak trampling strength along the centerline in [0, 1].
    float32 Strength = 0.9f;
    // Peak lateral parting lean factor in [0, 1].
    float32 LeanAmount = 1.0f;
    // Peak pale/bruised factor along the path in [0, 1].
    float32 PaleAmount = 0.5f;
    // Fraction [0, 1] biasing parting lean toward the forward movement direction.
    float32 ForwardDragBias = 0.2f;
};

// Bilinear query result at a world XZ position.
struct VegetationTrailSample
{
    float32 Strength = 0.0f;
    Mathematics::Vector2 Lean{ 0.0f, 0.0f };
    float32 PaleAmount = 0.0f;
    bool InBounds = false;
};

// Camera-centered toroidal wrapping trail texture storing (strength, leanX, leanY, paleAmount).
// Focus moves snap strictly to whole world-space texels so stationary trails stay locked in
// world space with zero resampling blur or swimming; only newly entered edge strips are cleared.
// Call UpdateFocus or Reset before stamping; uninitialized calls safely no-op.
class TrampledVegetationTrails
{
public:
    explicit TrampledVegetationTrails(const TrampledVegetationTrailsConfig& config = {});

    // Snaps the active toroidal window to focusWorldXZ, clearing only newly entered edge strips.
    VegetationTrailScrollReport UpdateFocus(const Mathematics::Vector2& focusWorldXZ);

    // Forces a full clear and recenters the trail window around focusWorldXZ.
    VegetationTrailScrollReport Reset(const Mathematics::Vector2& focusWorldXZ);

    // Clears all texels while preserving the current window origin and marks the active window dirty.
    void ClearAll();

    // Stamps a radial footstep imprint blending outward lean direction, strength, and pale amount.
    VegetationTrailStampResult StampFootstep(const VegetationFootstepStamp& stamp);

    // Stamps a continuous swept body-parting segment pushing foliage laterally and forward.
    VegetationTrailStampResult StampBodyParting(const VegetationBodyPartingStamp& stamp);

    // Advances elastic recovery toward upright (zero strength, zero lean, zero pale amount).
    // Optional rate overrides (< 0 inherits configured rate). Returns tight dirty rect of modified texels.
    VegetationTrailDirtyRect StepRecovery(float32 deltaSeconds,
                                          float32 strengthRateOverride = -1.0f,
                                          float32 leanRateOverride = -1.0f,
                                          float32 paleRateOverride = -1.0f);

    // Bilinearly queries strength, lean vector, and pale amount at worldXZ.
    VegetationTrailSample Sample(const Mathematics::Vector2& worldXZ) const;

    // Direct texel access in global integer texel coordinates (values sanitized and clamped).
    void SetTexel(int64 globalTexelX, int64 globalTexelZ, const TrampledVegetationTexel& value);
    TrampledVegetationTexel GetTexel(int64 globalTexelX, int64 globalTexelZ) const;

    // Coordinate conversions and bounds queries.
    Mathematics::Vector2 GlobalTexelToWorldXZ(int64 globalTexelX, int64 globalTexelZ) const;
    uint32 GlobalTexelToSlotIndex(int64 globalTexelX, int64 globalTexelZ) const;
    bool IsGlobalTexelInBounds(int64 globalTexelX, int64 globalTexelZ) const;
    bool IsWorldPositionInBounds(const Mathematics::Vector2& worldXZ) const;

    // Dirty region tracking and toroidal upload splitting (1..4 physical atlas rects).
    VegetationTrailDirtyRect GetPendingDirtyRect() const { return m_PendingDirtyBounds; }
    VegetationTrailDirtyRect ConsumeDirtyRect();
    void ClearDirtyRect();
    uint32 GetPendingUploadRects(std::array<VegetationTrailUploadRect, 4>& outRects) const;
    uint32 SplitDirtyRectToUploadRects(const VegetationTrailDirtyRect& rect,
                                       std::array<VegetationTrailUploadRect, 4>& outRects) const;

    // Read-only configuration and backing storage accessors.
    const TrampledVegetationTrailsConfig& GetConfig() const { return m_Config; }
    uint32 GetResolution() const { return m_Config.Resolution; }
    float32 GetTexelSize() const { return m_Config.TexelSize; }
    float32 GetWorldExtent() const;
    int64 GetOriginTexelX() const { return m_OriginTexelX; }
    int64 GetOriginTexelZ() const { return m_OriginTexelZ; }
    bool IsInitialized() const { return m_Initialized; }
    std::span<const TrampledVegetationTexel> GetTexels() const { return m_Texels; }

private:
    static uint32 PositiveMod(int64 value, uint32 modulus);
    TrampledVegetationTexel SanitizeTexel(const TrampledVegetationTexel& value) const;
    TrampledVegetationTexel BlendTexel(const TrampledVegetationTexel& existing,
                                       float32 incomingStrength,
                                       const Mathematics::Vector2& incomingLean,
                                       float32 incomingPale) const;
    VegetationTrailDirtyRect ClampToActiveWindow(const VegetationTrailDirtyRect& rect) const;
    void ClearGlobalRect(const VegetationTrailDirtyRect& rect);
    void RecordDirtyTexel(int64 globalX, int64 globalZ);
    void RecordDirtyRect(const VegetationTrailDirtyRect& rect);

    TrampledVegetationTrailsConfig m_Config{};
    Vector<TrampledVegetationTexel> m_Texels;
    int64 m_OriginTexelX = 0;
    int64 m_OriginTexelZ = 0;
    VegetationTrailDirtyRect m_PendingDirtyBounds{};
    bool m_Initialized = false;
};

} // namespace GameEngine::TerrainECS
