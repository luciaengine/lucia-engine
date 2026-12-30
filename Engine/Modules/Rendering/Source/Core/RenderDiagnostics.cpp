#include "Rendering/Core/RenderDiagnostics.h"

#include "Platform/Environment.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <unordered_map>

namespace GameEngine::Rendering
{
namespace
{

constexpr std::array<const char*, static_cast<std::size_t>(RenderShaderTrial::Count)> kTrialNames = {
    "normal",
    "flat_ground",
    "plain_lighting",
    "no_sun_shadows",
    "no_cloud_shadows",
    "no_atmosphere",
    "no_decals",
    "no_local_lights",
    "no_reflections",
    "no_gi",
    "no_light_shafts",
    "no_weathering",
    "no_relief_parallax",
    "uncached_ground",
};

constexpr std::array<const char*, static_cast<std::size_t>(RendererTableKind::Count)> kTableNames = {
    "draw_sources",
    "shadow_caster_rows",
    "instanced_batch_layout",
    "material_table",
    "acceleration_structure",
    "cluster_light_grid",
    "render_graph_compile",
    "descriptor_set_layout",
};

std::string_view Trim(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

bool EqualIgnoreCase(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

double ComputeMedian(std::vector<double> values)
{
    if (values.empty())
        return 0.0;
    std::sort(values.begin(), values.end());
    const std::size_t mid = values.size() / 2u;
    if (values.size() % 2u == 1u)
        return values[mid];
    return 0.5 * (values[mid - 1u] + values[mid]);
}

bool IsStrictlyIncreasing(const std::vector<ResourceCensusSnapshot>& snaps,
                          std::size_t startIndex,
                          auto extractor)
{
    for (std::size_t i = startIndex + 1u; i < snaps.size(); ++i)
    {
        if (extractor(snaps[i]) <= extractor(snaps[i - 1u]))
            return false;
    }
    return true;
}

} // namespace

const char* RenderShaderTrialName(RenderShaderTrial trial) noexcept
{
    const auto idx = static_cast<std::size_t>(trial);
    if (idx < kTrialNames.size())
        return kTrialNames[idx];
    return "unknown";
}

bool ParseRenderShaderTrial(std::string_view token, RenderShaderTrial& outTrial) noexcept
{
    token = Trim(token);
    if (token.empty())
        return false;

    bool allDigits = true;
    uint32_t numeric = 0;
    for (char ch : token)
    {
        if (ch < '0' || ch > '9')
        {
            allDigits = false;
            break;
        }
        numeric = numeric * 10u + static_cast<uint32_t>(ch - '0');
    }
    if (allDigits)
    {
        if (numeric < static_cast<uint32_t>(RenderShaderTrial::Count))
        {
            outTrial = static_cast<RenderShaderTrial>(numeric);
            return true;
        }
        return false;
    }

    for (std::size_t i = 0; i < kTrialNames.size(); ++i)
    {
        if (EqualIgnoreCase(token, kTrialNames[i]))
        {
            outTrial = static_cast<RenderShaderTrial>(i);
            return true;
        }
    }
    return false;
}

bool RenderShaderTrialController::ParseList(std::string_view spec,
                                            uint32_t framesPerTrial,
                                            RenderShaderTrialController& outController,
                                            std::string* outError)
{
    outController = RenderShaderTrialController{};
    outController.m_FramesPerTrial = std::max(1u, framesPerTrial);

    spec = Trim(spec);
    if (spec.empty())
        return true;

    if (EqualIgnoreCase(spec, "all"))
    {
        outController.m_Schedule.reserve(static_cast<std::size_t>(RenderShaderTrial::Count));
        for (uint32_t i = 0; i < static_cast<uint32_t>(RenderShaderTrial::Count); ++i)
            outController.m_Schedule.push_back(static_cast<RenderShaderTrial>(i));
        return true;
    }

    std::size_t start = 0;
    while (start <= spec.size())
    {
        const std::size_t comma = spec.find(',', start);
        const std::string_view rawToken =
            (comma == std::string_view::npos) ? spec.substr(start) : spec.substr(start, comma - start);
        const std::string_view token = Trim(rawToken);
        RenderShaderTrial parsed = RenderShaderTrial::Normal;
        if (!ParseRenderShaderTrial(token, parsed))
        {
            if (outError != nullptr)
            {
                *outError = "Unrecognized shader trial token: '" + std::string(token) + "'";
            }
            outController.m_Schedule.clear();
            return false;
        }
        outController.m_Schedule.push_back(parsed);
        if (comma == std::string_view::npos)
            break;
        start = comma + 1u;
    }
    return true;
}

RenderShaderTrialController RenderShaderTrialController::FromEnvironment()
{
    RenderShaderTrialController controller;
    const char* rawSpec = std::getenv("GE_GPU_TRIALS");
    if (rawSpec == nullptr || rawSpec[0] == '\0')
        return controller;

    const int rawFrames = Platform::EnvironmentIntOr(
        "GE_GPU_TRIAL_FRAMES",
        static_cast<int>(kDefaultFramesPerTrial));
    const uint32_t frames = rawFrames > 0 ? static_cast<uint32_t>(rawFrames) : kDefaultFramesPerTrial;

    std::string error;
    if (!ParseList(rawSpec, frames, controller, &error))
    {
        controller = RenderShaderTrialController{};
    }
    return controller;
}

RenderShaderTrial RenderShaderTrialController::CurrentTrial() const noexcept
{
    if (m_Schedule.empty())
        return RenderShaderTrial::Normal;
    return m_Schedule[m_ScheduleIndex % m_Schedule.size()];
}

uint32_t RenderShaderTrialController::CurrentTrialMask() const noexcept
{
    const RenderShaderTrial trial = CurrentTrial();
    if (trial == RenderShaderTrial::Normal)
        return 0u;
    return 1u << static_cast<uint32_t>(trial);
}

bool RenderShaderTrialController::RecordFrameGpuMs(double gpuMs)
{
    if (m_Schedule.empty())
        return false;

    m_CurrentSamples.push_back(gpuMs);
    if (m_CurrentSamples.size() < m_FramesPerTrial)
        return false;

    double sum = 0.0;
    for (double s : m_CurrentSamples)
        sum += s;

    RenderShaderTrialStats stats{};
    stats.Trial = CurrentTrial();
    stats.SampleCount = static_cast<uint32_t>(m_CurrentSamples.size());
    stats.MeanMs = sum / static_cast<double>(stats.SampleCount);
    stats.MedianMs = ComputeMedian(m_CurrentSamples);

    if (stats.Trial == RenderShaderTrial::Normal)
    {
        m_NormalMedianMs = stats.MedianMs;
        m_HasNormalMedian = true;
        stats.DeltaVsNormalMs = 0.0;
    }
    else if (m_HasNormalMedian)
    {
        stats.DeltaVsNormalMs = stats.MedianMs - m_NormalMedianMs;
    }

    m_CompletedStats.push_back(stats);
    m_CurrentSamples.clear();
    m_ScheduleIndex = (m_ScheduleIndex + 1u) % m_Schedule.size();
    return true;
}

std::string RenderShaderTrialController::FormatSummaryReport() const
{
    if (m_CompletedStats.empty())
        return "GPU shader trials: <no completed trial batches>";

    std::ostringstream oss;
    oss << "GPU shader trials (" << m_CompletedStats.size() << " batch(es)):\n";
    for (const RenderShaderTrialStats& s : m_CompletedStats)
    {
        char line[160];
        std::snprintf(line, sizeof(line),
                      "  %-20s n=%u mean=%.3fms median=%.3fms delta=%.3fms\n",
                      RenderShaderTrialName(s.Trial),
                      s.SampleCount,
                      s.MeanMs,
                      s.MedianMs,
                      s.DeltaVsNormalMs);
        oss << line;
    }
    return oss.str();
}

std::string RenderShaderTrialController::ApplyShaderTrialSwitch(std::string_view shaderSource, bool enabled)
{
    constexpr std::string_view kOffDirective = "#define GE_SHADER_TRIALS 0";
    constexpr std::string_view kOnDirective = "#define GE_SHADER_TRIALS 1";
    std::string out(shaderSource);
    const std::string_view from = enabled ? kOffDirective : kOnDirective;
    const std::string_view to = enabled ? kOnDirective : kOffDirective;
    const std::size_t pos = out.find(from);
    if (pos != std::string::npos)
    {
        out.replace(pos, from.size(), to);
    }
    else if (enabled && out.find(kOnDirective) == std::string::npos)
    {
        out.insert(0, "#define GE_SHADER_TRIALS 1\n");
    }
    return out;
}

const char* RendererTableKindName(RendererTableKind kind) noexcept
{
    const auto idx = static_cast<std::size_t>(kind);
    if (idx < kTableNames.size())
        return kTableNames[idx];
    return "unknown";
}

void FrameRebuildMeter::NoteRebuild(RendererTableKind kind) noexcept
{
    const auto idx = static_cast<std::size_t>(kind);
    if (idx >= kTableCount)
        return;
    m_Totals[idx].fetch_add(1u, std::memory_order_relaxed);
    m_CurrentFrameCounts[idx].fetch_add(1u, std::memory_order_relaxed);
}

void FrameRebuildMeter::EndFrame() noexcept
{
    uint32_t mask = 0u;
    for (std::size_t i = 0; i < kTableCount; ++i)
    {
        if (m_CurrentFrameCounts[i].exchange(0u, std::memory_order_relaxed) > 0u)
        {
            mask |= (1u << static_cast<uint32_t>(i));
        }
    }
    m_FrameMaskRing[m_RingCursor] = mask;
    m_RingCursor = (m_RingCursor + 1u) % kSteadyWindowFrames;
    if (m_FramesRecorded < kSteadyWindowFrames)
        ++m_FramesRecorded;
}

void FrameRebuildMeter::Reset() noexcept
{
    for (std::size_t i = 0; i < kTableCount; ++i)
    {
        m_Totals[i].store(0u, std::memory_order_relaxed);
        m_CurrentFrameCounts[i].store(0u, std::memory_order_relaxed);
    }
    m_FrameMaskRing.fill(0u);
    m_RingCursor = 0;
    m_FramesRecorded = 0;
}

uint64_t FrameRebuildMeter::GetTotalRebuilds(RendererTableKind kind) const noexcept
{
    const auto idx = static_cast<std::size_t>(kind);
    if (idx >= kTableCount)
        return 0u;
    return m_Totals[idx].load(std::memory_order_relaxed);
}

uint32_t FrameRebuildMeter::GetSteadyWindowRebuildFrames(RendererTableKind kind) const noexcept
{
    const auto idx = static_cast<std::size_t>(kind);
    if (idx >= kTableCount)
        return 0u;
    const uint32_t bit = 1u << static_cast<uint32_t>(idx);
    uint32_t frames = 0u;
    for (std::size_t i = 0; i < m_FramesRecorded; ++i)
    {
        if ((m_FrameMaskRing[i] & bit) != 0u)
            ++frames;
    }
    return frames;
}

bool FrameRebuildMeter::HasSteadyStateRegression(RendererTableKind kind, uint32_t maxAllowedFrames) const noexcept
{
    return GetSteadyWindowRebuildFrames(kind) > maxAllowedFrames;
}

std::string FrameRebuildMeter::FormatSummary() const
{
    std::ostringstream oss;
    oss << "FrameRebuildMeter (window=" << m_FramesRecorded << "/" << kSteadyWindowFrames << "):";
    bool any = false;
    for (std::size_t i = 0; i < kTableCount; ++i)
    {
        const auto kind = static_cast<RendererTableKind>(i);
        const uint64_t total = GetTotalRebuilds(kind);
        const uint32_t windowFrames = GetSteadyWindowRebuildFrames(kind);
        if (total == 0u && windowFrames == 0u)
            continue;
        any = true;
        oss << ' ' << RendererTableKindName(kind) << '=' << windowFrames << "f(total=" << total << ')';
    }
    if (!any)
        oss << " clean";
    return oss.str();
}

FrameRebuildMeter& GetGlobalFrameRebuildMeter() noexcept
{
    static FrameRebuildMeter gMeter;
    return gMeter;
}

std::string MirrorAuditReport::FormatReport() const
{
    if (IsClean())
        return "MirrorAudit: clean";

    std::ostringstream oss;
    oss << "MirrorAudit mismatches:"
        << " missing=" << MissingInGpu.size()
        << " orphan=" << OrphanInGpu.size()
        << " geometry=" << GeometryMismatch.size()
        << " material=" << MaterialMismatch.size()
        << " transform=" << TransformDrift.size();
    return oss.str();
}

MirrorAuditReport AuditSceneMirror(std::span<const AuditDrawableRecord> expectedWorld,
                                   std::span<const AuditDrawableRecord> actualGpu,
                                   float positionTolerance)
{
    MirrorAuditReport report;
    std::unordered_map<uint64_t, const AuditDrawableRecord*> actualByEntity;
    actualByEntity.reserve(actualGpu.size());
    for (const AuditDrawableRecord& rec : actualGpu)
    {
        actualByEntity.emplace(rec.EntityId, &rec);
    }

    const float tolSq = positionTolerance * positionTolerance;
    std::unordered_map<uint64_t, bool> seenInWorld;
    seenInWorld.reserve(expectedWorld.size());

    for (const AuditDrawableRecord& exp : expectedWorld)
    {
        seenInWorld.emplace(exp.EntityId, true);
        const auto it = actualByEntity.find(exp.EntityId);
        if (it == actualByEntity.end())
        {
            report.MissingInGpu.push_back(exp.EntityId);
            continue;
        }
        const AuditDrawableRecord& act = *it->second;
        if (exp.VertexCount != act.VertexCount || exp.IndexCount != act.IndexCount)
        {
            report.GeometryMismatch.push_back(exp.EntityId);
        }
        if (exp.MaterialId != act.MaterialId)
        {
            report.MaterialMismatch.push_back(exp.EntityId);
        }
        const float dx = exp.Position[0] - act.Position[0];
        const float dy = exp.Position[1] - act.Position[1];
        const float dz = exp.Position[2] - act.Position[2];
        if ((dx * dx + dy * dy + dz * dz) > tolSq)
        {
            report.TransformDrift.push_back(exp.EntityId);
        }
    }

    for (const AuditDrawableRecord& act : actualGpu)
    {
        if (!seenInWorld.contains(act.EntityId))
        {
            report.OrphanInGpu.push_back(act.EntityId);
        }
    }

    std::sort(report.MissingInGpu.begin(), report.MissingInGpu.end());
    std::sort(report.OrphanInGpu.begin(), report.OrphanInGpu.end());
    std::sort(report.GeometryMismatch.begin(), report.GeometryMismatch.end());
    std::sort(report.MaterialMismatch.begin(), report.MaterialMismatch.end());
    std::sort(report.TransformDrift.begin(), report.TransformDrift.end());
    return report;
}

ResourceCensusTracker::ResourceCensusTracker(std::size_t maxSnapshots)
    : m_MaxSnapshots(std::max<std::size_t>(2u, maxSnapshots))
{
}

void ResourceCensusTracker::Record(const ResourceCensusSnapshot& snapshot)
{
    if (m_Snapshots.size() >= m_MaxSnapshots)
    {
        m_Snapshots.erase(m_Snapshots.begin());
    }
    m_Snapshots.push_back(snapshot);
}

void ResourceCensusTracker::Clear() noexcept
{
    m_Snapshots.clear();
}

std::vector<std::string> ResourceCensusTracker::DetectMonotonicLeaks(std::size_t minConsecutiveIncreases) const
{
    std::vector<std::string> leaks;
    if (minConsecutiveIncreases == 0u || m_Snapshots.size() < minConsecutiveIncreases + 1u)
        return leaks;

    const std::size_t start = m_Snapshots.size() - (minConsecutiveIncreases + 1u);
    if (IsStrictlyIncreasing(m_Snapshots, start, [](const ResourceCensusSnapshot& s) { return s.Buffers; }))
        leaks.emplace_back("buffers");
    if (IsStrictlyIncreasing(m_Snapshots, start, [](const ResourceCensusSnapshot& s) { return s.Textures; }))
        leaks.emplace_back("textures");
    if (IsStrictlyIncreasing(m_Snapshots, start, [](const ResourceCensusSnapshot& s) { return s.Pipelines; }))
        leaks.emplace_back("pipelines");
    if (IsStrictlyIncreasing(m_Snapshots, start, [](const ResourceCensusSnapshot& s) { return s.Meshes; }))
        leaks.emplace_back("meshes");
    if (IsStrictlyIncreasing(m_Snapshots, start, [](const ResourceCensusSnapshot& s) { return s.Materials; }))
        leaks.emplace_back("materials");
    if (IsStrictlyIncreasing(m_Snapshots, start, [](const ResourceCensusSnapshot& s) { return s.GpuBytes; }))
        leaks.emplace_back("gpu_bytes");
    return leaks;
}

} // namespace GameEngine::Rendering
