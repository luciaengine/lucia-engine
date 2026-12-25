// SPDX-License-Identifier: MIT
// Clean-room implementation inspired by https://blueprintbin.com/ground-deformation (MIT).

#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <span>
#include <type_traits>

namespace GameEngine::TerrainECS
{

// Configuration for a focus-centered scrolling toroidal ground deformation buffer.
struct GroundDeformationBufferConfig
{
    // Texels per side of the square toroidal grid (sanitized to >= 2).
    uint32 Resolution = 128u;
    // World-space spacing between adjacent texels in meters (sanitized to > 0).
    float32 TexelSize = 0.25f;
    // Maximum compression magnitude; texel Depth is clamped to [-MaxDepth, 0].
    float32 MaxDepth = 0.75f;
    // Maximum displaced rim ridge height; texel Rim is clamped to [0, MaxRimHeight].
    float32 MaxRimHeight = 0.5f;
    // Fraction of displaced volume redistributed proportionally onto the imprint perimeter [0, 1].
    float32 RimVolumeFraction = 0.85f;
    // Attenuation strength [0, 1] by which full compaction resists subsequent shallow passes.
    float32 CompactionResistance = 0.75f;
    // Default wind/snow refill rate in height units per second (0 disables automatic refill).
    float32 DefaultRecoveryRate = 0.0f;
    // Multiplier controlling how fast compaction relaxes relative to height refill (>= 0).
    float32 CompactionRecoveryScale = 0.25f;
    // Texel shift magnitude that triggers a full reset instead of strip clearing (0 = Resolution).
    uint32 TeleportResetThresholdTexels = 0u;
};

// Dual-channel heightfield texel with optional compaction and recovery state.
// Layout matches RGBA32F directly for straightforward GPU texture upload.
struct GroundDeformationTexel
{
    // Negative vertical compression into snow, sand, or mud: [-MaxDepth, 0].
    float32 Depth = 0.0f;
    // Displaced pushed-up material ridge along imprint perimeters: [0, MaxRimHeight].
    float32 Rim = 0.0f;
    // Surface hardness [0, 1]; resists subsequent shallow stamping passes.
    float32 Compaction = 0.0f;
    // Per-texel refill rate in height units per second (>= 0; 0 falls back to DefaultRecoveryRate).
    float32 RecoveryRate = 0.0f;

    float32 TotalHeight() const { return Depth + Rim; }
};

static_assert(std::is_standard_layout_v<GroundDeformationTexel>);
static_assert(sizeof(GroundDeformationTexel) == 4u * sizeof(float32));

// Half-open rectangle [MinGlobalX, MaxGlobalX) x [MinGlobalZ, MaxGlobalZ) in global integer texel space.
struct GroundDeformationDirtyRect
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
    void ExpandToInclude(const GroundDeformationDirtyRect& other);
};

// Half-open rectangle [MinSlotX, MaxSlotX) x [MinSlotZ, MaxSlotZ) in wrapped physical atlas space
// inside [0, Resolution) x [0, Resolution) for partial GPU texture uploads.
struct GroundDeformationUploadRect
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

// Summary of focus snapping and cleared border strips produced by UpdateFocus or Reset.
struct GroundDeformationScrollReport
{
    bool Initialized = false;
    bool FullReset = false;
    int64 DeltaTexelX = 0;
    int64 DeltaTexelZ = 0;
    uint64 ClearedTexelCount = 0u;
    uint32 ClearedRectCount = 0u;
    // At most 2 non-overlapping newly entered edge strips on a diagonal shift, or 1 on full reset.
    std::array<GroundDeformationDirtyRect, 2> ClearedRects{};
};

// Result returned by stamping methods reporting volume conservation and dirty bounds.
struct GroundDeformationStampResult
{
    bool Applied = false;
    uint64 ModifiedTexelCount = 0u;
    // Displaced height sum multiplied by texel area (cubic meters).
    float64 DisplacedVolume = 0.0;
    // Actual rim height sum added multiplied by texel area (cubic meters).
    float64 RimVolumeAdded = 0.0;
    GroundDeformationDirtyRect DirtyRect{};
};

// Result of sampling height channels and perturbed normal at a world XZ coordinate.
struct GroundDeformationSample
{
    float32 Depth = 0.0f;
    float32 Rim = 0.0f;
    float32 Height = 0.0f;
    float32 Compaction = 0.0f;
    Mathematics::Vector3 Normal{ 0.0f, 1.0f, 0.0f };
    bool InBounds = false;
};

// Supported oriented footprint stamp shapes.
enum class FootprintShape : uint8
{
    Capsule,
    Box,
    Ellipse
};

// Continuous swept wheel/tire track segment.
struct WheelTrackStamp
{
    Mathematics::Vector2 StartWorldXZ{ 0.0f, 0.0f };
    Mathematics::Vector2 EndWorldXZ{ 0.0f, 0.0f };
    float32 HalfWidth = 0.2f;
    float32 Depth = 0.15f;
    float32 RimScale = 1.0f;
    // Rim ridge width in meters outside the tire edge (0 chooses an automatic width from TexelSize/HalfWidth).
    float32 RimWidth = 0.0f;
    float32 Compaction = 0.6f;
    // Optional periodic tread groove amplitude [0, 0.5] along stroke length.
    float32 TreadAmplitude = 0.0f;
    // Optional tread pattern frequency in cycles per meter.
    float32 TreadFrequency = 0.0f;
    // Per-texel refill rate in units/second (< 0 inherits config DefaultRecoveryRate).
    float32 RecoveryRate = -1.0f;
    // When false, takes a resistance-attenuated deepening toward target depth; when true, accumulates depth.
    bool Additive = false;
};

// Oriented single footprint stamp supporting capsule, rounded box, or ellipse geometry.
struct FootprintStamp
{
    Mathematics::Vector2 CenterWorldXZ{ 0.0f, 0.0f };
    // Rotation around +Y in radians; yaw 0 aligns local length axis with +X.
    float32 YawRadians = 0.0f;
    // Half-extent along the lateral (right) axis.
    float32 HalfWidth = 0.14f;
    // Half-extent along the longitudinal (forward) axis.
    float32 HalfLength = 0.26f;
    float32 Depth = 0.12f;
    float32 RimScale = 1.0f;
    // Rim ridge width in meters outside the footprint perimeter (0 chooses an automatic width).
    float32 RimWidth = 0.0f;
    float32 Compaction = 0.65f;
    // Fraction [0, 1] of inner footprint radius that smoothly slopes toward the perimeter.
    float32 EdgeSoftness = 0.25f;
    // Rounded corner radius for FootprintShape::Box (clamped to min(HalfWidth, HalfLength)).
    float32 CornerRadius = 0.02f;
    float32 RecoveryRate = -1.0f;
    FootprintShape Shape = FootprintShape::Ellipse;
    bool Additive = false;
};

// Swept spherical body drag imprint with true spherical chord cross-section.
struct SphereDragStamp
{
    Mathematics::Vector2 StartWorldXZ{ 0.0f, 0.0f };
    Mathematics::Vector2 EndWorldXZ{ 0.0f, 0.0f };
    float32 Radius = 0.5f;
    // Bottom penetration depth below undisturbed ground (clamped to Radius).
    float32 PenetrationDepth = 0.2f;
    float32 RimScale = 1.0f;
    float32 RimWidth = 0.0f;
    float32 Compaction = 0.55f;
    float32 RecoveryRate = -1.0f;
    bool Additive = false;
};

// Radial parabolic impact crater with displaced perimeter rim.
struct ImpactCraterStamp
{
    Mathematics::Vector2 CenterWorldXZ{ 0.0f, 0.0f };
    float32 Radius = 0.9f;
    float32 Depth = 0.35f;
    float32 RimScale = 1.0f;
    float32 RimWidth = 0.0f;
    // Deterministic angular variation [0, 0.5] applied to the displaced rim height.
    float32 EjectaRoughness = 0.0f;
    float32 Compaction = 0.8f;
    float32 RecoveryRate = -1.0f;
    bool Additive = false;
};

// Focus-centered scrolling toroidal ground deformation stamp buffer.
//
// Texels live at snapped global integer coordinates (gx, gz) mapped toroidally to a fixed
// Resolution x Resolution backing array. Shifting the focus snaps to whole texels so stationary
// tracks remain anchored at exact world positions with zero resampling blur or seams; only newly
// entered border strips are cleared and flagged dirty.
//
// Call UpdateFocus (or Reset) before stamping; uninitialized calls safely no-op.
class GroundDeformationBuffer
{
public:
    explicit GroundDeformationBuffer(const GroundDeformationBufferConfig& config = {});

    // Snaps the active window to focusWorldXZ, clearing only newly entered border strips.
    // Performs a full reset on first initialization or shifts >= TeleportResetThresholdTexels.
    GroundDeformationScrollReport UpdateFocus(const Mathematics::Vector2& focusWorldXZ);

    // Forces a full clear and recenters the buffer around focusWorldXZ.
    GroundDeformationScrollReport Reset(const Mathematics::Vector2& focusWorldXZ);

    // Clears all texels to zero while keeping the current window origin and marks the active window dirty.
    void ClearAll();

    // Stamps a continuous wheel/tire track segment with volume-aware perimeter rim displacement.
    GroundDeformationStampResult StampWheelTrack(const WheelTrackStamp& stamp);

    // Stamps an oriented capsule, rounded box, or ellipse footprint with volume-aware rim displacement.
    GroundDeformationStampResult StampFootprint(const FootprintStamp& stamp);

    // Stamps a swept spherical body drag trough using spherical chord depth profile.
    GroundDeformationStampResult StampSphereDrag(const SphereDragStamp& stamp);

    // Stamps a radial parabolic impact crater with displaced perimeter rim.
    GroundDeformationStampResult StampImpactCrater(const ImpactCraterStamp& stamp);

    // Advances gradual wind/snow refill and compaction relaxation toward zero.
    // If rateOverride >= 0, it overrides both per-texel RecoveryRate and config DefaultRecoveryRate.
    // Returns the tight global dirty rectangle of texels modified during this step.
    GroundDeformationDirtyRect StepRecovery(float32 deltaSeconds, float32 rateOverride = -1.0f);

    // Bilinearly samples depth, rim, total height, compaction, and central-difference normal.
    GroundDeformationSample Sample(const Mathematics::Vector2& worldXZ,
                                   float32 normalStrength = 1.0f) const;

    // Bilinearly samples combined vertical height offset (Depth + Rim) at worldXZ.
    float32 SampleHeightBilinear(const Mathematics::Vector2& worldXZ) const;

    // Computes a unit-length perturbed surface normal via central differences in world space.
    Mathematics::Vector3 SampleNormal(const Mathematics::Vector2& worldXZ,
                                      float32 normalStrength = 1.0f) const;

    // Direct texel access in global integer texel coordinates (toroidally wrapped).
    // Values written via SetTexel are sanitized and clamped to configured bounds.
    void SetTexel(int64 globalTexelX, int64 globalTexelZ, const GroundDeformationTexel& value);
    GroundDeformationTexel GetTexel(int64 globalTexelX, int64 globalTexelZ) const;

    // Coordinate conversions and bounds queries.
    Mathematics::Vector2 GlobalTexelToWorldXZ(int64 globalTexelX, int64 globalTexelZ) const;
    uint32 GlobalTexelToSlotIndex(int64 globalTexelX, int64 globalTexelZ) const;
    bool IsGlobalTexelInBounds(int64 globalTexelX, int64 globalTexelZ) const;
    bool IsWorldPositionInBounds(const Mathematics::Vector2& worldXZ) const;

    // Dirty-region tracking for compact partial GPU texture uploads.
    GroundDeformationDirtyRect GetPendingDirtyRect() const { return m_PendingDirtyBounds; }
    GroundDeformationDirtyRect ConsumeDirtyRect();
    void ClearDirtyRect();

    // Splits the pending global dirty rect across toroidal wrap seams into 1..4 non-overlapping
    // physical atlas upload rectangles. Returns the number of rects written to outRects.
    uint32 GetPendingUploadRects(std::array<GroundDeformationUploadRect, 4>& outRects) const;

    // Splits an arbitrary global dirty rect (clamped to the active window) into 1..4 upload rects.
    uint32 SplitDirtyRectToUploadRects(const GroundDeformationDirtyRect& rect,
                                       std::array<GroundDeformationUploadRect, 4>& outRects) const;

    // Read-only configuration and backing storage accessors.
    const GroundDeformationBufferConfig& GetConfig() const { return m_Config; }
    uint32 GetResolution() const { return m_Config.Resolution; }
    float32 GetTexelSize() const { return m_Config.TexelSize; }
    float32 GetWorldExtent() const;
    int64 GetOriginTexelX() const { return m_OriginTexelX; }
    int64 GetOriginTexelZ() const { return m_OriginTexelZ; }
    bool IsInitialized() const { return m_Initialized; }
    std::span<const GroundDeformationTexel> GetTexels() const { return m_Texels; }

private:
    struct RimSample
    {
        int64 GlobalX = 0;
        int64 GlobalZ = 0;
        float32 Weight = 0.0f;
    };

    struct StampEvaluation
    {
        float32 SignedDistance = 1.0f;
        float32 DesiredDepth = 0.0f;
        float32 ImprintWeight = 0.0f;
        float32 RimModulation = 1.0f;
    };

    static uint32 PositiveMod(int64 value, uint32 modulus);
    GroundDeformationTexel SanitizeTexel(const GroundDeformationTexel& value) const;
    GroundDeformationDirtyRect ClampToActiveWindow(const GroundDeformationDirtyRect& rect) const;
    void ClearGlobalRect(const GroundDeformationDirtyRect& rect);
    void RecordDirtyTexel(int64 globalX, int64 globalZ);
    void RecordDirtyRect(const GroundDeformationDirtyRect& rect);
    float32 SampleTotalHeightClamped(float64 worldX, float64 worldZ) const;

    template<typename EvaluatorFn>
    GroundDeformationStampResult ApplyStamp(float64 worldMinX,
                                            float64 worldMinZ,
                                            float64 worldMaxX,
                                            float64 worldMaxZ,
                                            float32 rimWidth,
                                            float32 rimScale,
                                            float32 compaction,
                                            float32 recoveryRate,
                                            bool additive,
                                            EvaluatorFn&& evaluator);

    GroundDeformationBufferConfig m_Config{};
    Vector<GroundDeformationTexel> m_Texels;
    Vector<RimSample> m_RimScratch;
    int64 m_OriginTexelX = 0;
    int64 m_OriginTexelZ = 0;
    GroundDeformationDirtyRect m_PendingDirtyBounds{};
    bool m_Initialized = false;
};

} // namespace GameEngine::TerrainECS
