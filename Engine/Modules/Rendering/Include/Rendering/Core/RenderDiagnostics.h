#pragma once

#include "Mathematics/Vector3.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Rendering
{

// ---------------------------------------------------------------------------
// GPU shader feature-ablation trials (GE_GPU_TRIALS)
// ---------------------------------------------------------------------------

enum class RenderShaderTrial : uint32_t
{
    Normal = 0,
    FlatGround,
    PlainLighting,
    NoSunShadows,
    NoCloudShadows,
    NoAtmosphere,
    NoDecals,
    NoLocalLights,
    NoReflections,
    NoGlobalIllumination,
    NoLightShafts,
    NoWeathering,
    NoReliefParallax,
    UncachedGround,
    Count
};

/// Canonical name for a shader ablation trial.
const char* RenderShaderTrialName(RenderShaderTrial trial) noexcept;

/// Parse a trial name or decimal index. Returns false if unrecognized.
bool ParseRenderShaderTrial(std::string_view token, RenderShaderTrial& outTrial) noexcept;

struct RenderShaderTrialStats
{
    RenderShaderTrial Trial = RenderShaderTrial::Normal;
    uint32_t SampleCount = 0;
    double MeanMs = 0.0;
    double MedianMs = 0.0;
    double DeltaVsNormalMs = 0.0;
};

/// Cycles through selected shader ablation trials on a fixed frame batch size
/// and records mean/median GPU cost deltas relative to Normal.
class RenderShaderTrialController
{
public:
    static constexpr uint32_t kDefaultFramesPerTrial = 60u;

    RenderShaderTrialController() = default;

    /// Construct a controller from a comma-separated list ("all", names, or indices).
    /// Returns false and records @p outError if any token is invalid.
    static bool ParseList(std::string_view spec,
                          uint32_t framesPerTrial,
                          RenderShaderTrialController& outController,
                          std::string* outError = nullptr);

    /// Read GE_GPU_TRIALS and GE_GPU_TRIAL_FRAMES from the process environment.
    static RenderShaderTrialController FromEnvironment();

    bool IsActive() const noexcept { return !m_Schedule.empty(); }
    uint32_t FramesPerTrial() const noexcept { return m_FramesPerTrial; }
    RenderShaderTrial CurrentTrial() const noexcept;
    uint32_t CurrentTrialMask() const noexcept;
    std::size_t CompletedTrialCount() const noexcept { return m_CompletedStats.size(); }
    const std::vector<RenderShaderTrialStats>& CompletedStats() const noexcept { return m_CompletedStats; }

    /// Record one frame's GPU time in milliseconds for the active trial.
    /// Returns true when the batch finishes and advances to the next trial.
    bool RecordFrameGpuMs(double gpuMs);

    /// Format a summary table of completed trial measurements.
    std::string FormatSummaryReport() const;

    /// Toggle the GE_SHADER_TRIALS compile-time switch inside shader source text
    /// so normal runs pay zero branch or register overhead.
    static std::string ApplyShaderTrialSwitch(std::string_view shaderSource, bool enabled);

private:
    std::vector<RenderShaderTrial> m_Schedule;
    uint32_t m_FramesPerTrial = kDefaultFramesPerTrial;
    std::size_t m_ScheduleIndex = 0;
    std::vector<double> m_CurrentSamples;
    std::vector<RenderShaderTrialStats> m_CompletedStats;
    double m_NormalMedianMs = 0.0;
    bool m_HasNormalMedian = false;
};

// ---------------------------------------------------------------------------
// Steady-frame renderer table rebuild meter
// ---------------------------------------------------------------------------

enum class RendererTableKind : uint32_t
{
    DrawSources = 0,
    ShadowCasterRows,
    InstancedBatchLayout,
    MaterialTable,
    AccelerationStructure,
    ClusterLightGrid,
    RenderGraphCompile,
    DescriptorSetLayout,
    Count
};

const char* RendererTableKindName(RendererTableKind kind) noexcept;

/// Tracks per-frame rebuild counts for cached renderer tables across a fixed
/// steady-state ring window to detect unintended per-frame rebuild regressions.
class FrameRebuildMeter
{
public:
    static constexpr std::size_t kTableCount = static_cast<std::size_t>(RendererTableKind::Count);
    static constexpr std::size_t kSteadyWindowFrames = 60u;

    FrameRebuildMeter() = default;

    /// Thread-safe record that @p kind was rebuilt during the current frame.
    void NoteRebuild(RendererTableKind kind) noexcept;

    /// Finalize the current frame and advance the steady-state ring buffer.
    void EndFrame() noexcept;

    /// Reset all totals and ring history.
    void Reset() noexcept;

    uint64_t GetTotalRebuilds(RendererTableKind kind) const noexcept;
    uint32_t GetSteadyWindowRebuildFrames(RendererTableKind kind) const noexcept;
    bool HasSteadyStateRegression(RendererTableKind kind, uint32_t maxAllowedFrames = 1u) const noexcept;
    std::string FormatSummary() const;

private:
    std::array<std::atomic<uint64_t>, kTableCount> m_Totals{};
    std::array<std::atomic<uint32_t>, kTableCount> m_CurrentFrameCounts{};
    std::array<uint32_t, kSteadyWindowFrames> m_FrameMaskRing{};
    std::size_t m_RingCursor = 0;
    std::size_t m_FramesRecorded = 0;
};

/// Process-wide rebuild meter shared across renderer subsystems.
FrameRebuildMeter& GetGlobalFrameRebuildMeter() noexcept;

// ---------------------------------------------------------------------------
// CPU-vs-GPU scene mirror audit
// ---------------------------------------------------------------------------

struct AuditDrawableRecord
{
    uint64_t EntityId = 0;
    uint32_t VertexCount = 0;
    uint32_t IndexCount = 0;
    uint32_t MaterialId = 0;
    Mathematics::Vector3 Position{};
};

struct MirrorAuditReport
{
    std::vector<uint64_t> MissingInGpu;
    std::vector<uint64_t> OrphanInGpu;
    std::vector<uint64_t> GeometryMismatch;
    std::vector<uint64_t> MaterialMismatch;
    std::vector<uint64_t> TransformDrift;

    bool IsClean() const noexcept
    {
        return MissingInGpu.empty() && OrphanInGpu.empty() &&
               GeometryMismatch.empty() && MaterialMismatch.empty() &&
               TransformDrift.empty();
    }

    std::string FormatReport() const;
};

/// Compare the expected world drawables against the GPU mirror records.
MirrorAuditReport AuditSceneMirror(std::span<const AuditDrawableRecord> expectedWorld,
                                   std::span<const AuditDrawableRecord> actualGpu,
                                   float positionTolerance = 1e-3f);

// ---------------------------------------------------------------------------
// Resource census leak tracker
// ---------------------------------------------------------------------------

struct ResourceCensusSnapshot
{
    uint64_t FrameIndex = 0;
    uint32_t Buffers = 0;
    uint32_t Textures = 0;
    uint32_t Pipelines = 0;
    uint32_t Meshes = 0;
    uint32_t Materials = 0;
    uint64_t GpuBytes = 0;
};

/// Tracks periodic resource counts and flags categories that grow strictly
/// monotonically across a trailing window of snapshots.
class ResourceCensusTracker
{
public:
    explicit ResourceCensusTracker(std::size_t maxSnapshots = 128u);

    void Record(const ResourceCensusSnapshot& snapshot);
    void Clear() noexcept;
    std::size_t SampleCount() const noexcept { return m_Snapshots.size(); }

    /// Return category names whose counts strictly increased between every
    /// consecutive pair across the last @p minConsecutiveIncreases + 1 samples.
    std::vector<std::string> DetectMonotonicLeaks(std::size_t minConsecutiveIncreases = 5u) const;

private:
    std::size_t m_MaxSnapshots = 128u;
    std::vector<ResourceCensusSnapshot> m_Snapshots;
};

} // namespace GameEngine::Rendering
