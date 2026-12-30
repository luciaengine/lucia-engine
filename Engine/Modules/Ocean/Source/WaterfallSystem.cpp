#include "Ocean/WaterfallSystem.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Ocean
{
namespace
{

using Mathematics::Vector2;
using Mathematics::Vector3;

float32 WrapUnitPhase(float32 phase) noexcept
{
    const float32 wrapped = std::fmod(phase, 1.0f);
    return wrapped < 0.0f ? wrapped + 1.0f : wrapped;
}

} // namespace

WaterfallMeshData BuildWaterfallGeometry(const WaterfallDescriptor& desc)
{
    WaterfallMeshData out{};
    const uint32 cols = std::max(1u, desc.SegmentsWidth);
    const uint32 rows = std::max(1u, desc.SegmentsDrop);
    const float32 g = std::max(0.1f, desc.Gravity);
    const float32 drop = std::max(0.1f, desc.DropHeightMeters);
    const float32 speed = std::max(0.0f, desc.FlowSpeedMetersPerSec);

    const Vector3 crestSpan = desc.CrestEnd - desc.CrestStart;
    const float32 crestWidth = std::max(0.01f, crestSpan.Length());
    const Vector3 tangentWidth = crestSpan * (1.0f / crestWidth);

    const Vector3 horizOutflow = Vector3(desc.OutflowDirection.x, 0.0f, desc.OutflowDirection.z);
    const Vector3 outflow = horizOutflow.LengthSquared() > 1e-6f
                                ? horizOutflow.Normalize()
                                : Vector3(0.0f, 0.0f, 1.0f);

    const float32 fallTime = std::sqrt((2.0f * drop) / g);
    out.TotalFallTimeSec = fallTime;
    out.PlungeSpeedMetersPerSec = std::sqrt(speed * speed + (g * fallTime) * (g * fallTime));

    out.Vertices.resize(static_cast<std::size_t>(cols + 1u) * (rows + 1u));
    out.Indices.reserve(static_cast<std::size_t>(cols) * rows * 6u);

    std::vector<float32> rowArcLength(rows + 1u, 0.0f);
    Vector3 prevProfile(0.0f, 0.0f, 0.0f);
    for (uint32 r = 0u; r <= rows; ++r)
    {
        const float32 frac = static_cast<float32>(r) / static_cast<float32>(rows);
        const float32 t = frac * fallTime;
        const Vector3 profile = outflow * (speed * t) + Vector3(0.0f, -0.5f * g * t * t, 0.0f);
        if (r > 0u)
        {
            rowArcLength[r] = rowArcLength[r - 1u] + (profile - prevProfile).Length();
        }
        prevProfile = profile;
    }

    for (uint32 r = 0u; r <= rows; ++r)
    {
        const float32 frac = static_cast<float32>(r) / static_cast<float32>(rows);
        const float32 t = frac * fallTime;
        const Vector3 profile = outflow * (speed * t) + Vector3(0.0f, -0.5f * g * t * t, 0.0f);
        const Vector3 velocity = outflow * speed + Vector3(0.0f, -g * t, 0.0f);
        const float32 vMag = velocity.Length();
        const Vector3 tangentDown = vMag > 1e-6f ? velocity * (1.0f / vMag) : Vector3(0.0f, -1.0f, 0.0f);
        Vector3 normal = Vector3::Cross(tangentDown, tangentWidth);
        if (Vector3::Dot(normal, outflow) < 0.0f)
            normal = normal * -1.0f;
        normal = normal.LengthSquared() > 1e-6f ? normal.Normalize() : outflow;

        // Foam peaks at crest lip and plunge pool impact.
        const float32 lipFoam = 1.0f - Math::SmoothStep(0.0f, 0.18f, frac);
        const float32 plungeFoam = Math::SmoothStep(0.75f, 1.0f, frac);
        const float32 foamWeight = Math::Clamp01(std::max(lipFoam * 0.85f, plungeFoam));

        for (uint32 c = 0u; c <= cols; ++c)
        {
            const float32 u = static_cast<float32>(c) / static_cast<float32>(cols);
            const Vector3 crestPos = desc.CrestStart + crestSpan * u;
            WaterfallVertex v{};
            v.Position = crestPos + profile;
            v.Normal = normal;
            v.Uv = Vector2(u, rowArcLength[r]);
            v.FoamWeight = foamWeight;
            v.VelocityMagnitude = vMag;
            out.Vertices[static_cast<std::size_t>(r) * (cols + 1u) + c] = v;
        }
    }

    for (uint32 r = 0u; r < rows; ++r)
    {
        for (uint32 c = 0u; c < cols; ++c)
        {
            const uint32 i00 = r * (cols + 1u) + c;
            const uint32 i10 = i00 + 1u;
            const uint32 i01 = i00 + (cols + 1u);
            const uint32 i11 = i01 + 1u;
            out.Indices.push_back(i00);
            out.Indices.push_back(i01);
            out.Indices.push_back(i10);
            out.Indices.push_back(i10);
            out.Indices.push_back(i01);
            out.Indices.push_back(i11);
        }
    }

    // Place mist emitters along the plunge pool line.
    const uint32 emitterCount = std::max(2u, cols / 2u);
    out.MistEmitters.reserve(emitterCount);
    const Vector3 plungeOffset = outflow * (speed * fallTime) + Vector3(0.0f, -drop, 0.0f);
    for (uint32 e = 0u; e < emitterCount; ++e)
    {
        const float32 u = (static_cast<float32>(e) + 0.5f) / static_cast<float32>(emitterCount);
        WaterfallMistEmitter emitter{};
        emitter.Position = desc.CrestStart + crestSpan * u + plungeOffset;
        emitter.DriftDirection = (outflow * 0.45f + Vector3(0.0f, 1.0f, 0.0f)).Normalize();
        emitter.Radius = std::max(0.75f, crestWidth / static_cast<float32>(emitterCount) * 0.8f);
        emitter.Intensity = Math::Clamp01(out.PlungeSpeedMetersPerSec / 16.0f);
        out.MistEmitters.push_back(emitter);
    }

    return out;
}

void AdvanceWaterfallAnimation(WaterfallGpuParams& params, float32 dt, float32 flowSpeed)
{
    if (!std::isfinite(dt) || dt <= 0.0f)
        return;
    const float32 clampedSpeed = std::max(0.0f, flowSpeed);
    params.SheetPhase = WrapUnitPhase(params.SheetPhase + dt * clampedSpeed * 0.35f);
    params.FoamPhase = WrapUnitPhase(params.FoamPhase + dt * clampedSpeed * 0.62f);
    params.MistPhase = WrapUnitPhase(params.MistPhase + dt * (0.25f + clampedSpeed * 0.12f));
}

} // namespace GameEngine::Ocean
