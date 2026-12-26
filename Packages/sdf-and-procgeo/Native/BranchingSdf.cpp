#include "BranchingSdf.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

constexpr std::uint32_t kNoParent = 0xFFFFFFFFu;
constexpr std::uint32_t kMaxBranchStack = 64u;
constexpr float kExpCutoffFactor = 14.0f;

float EffectiveFadeWidth(const BranchingSdfSettings& s)
{
    const float k = std::max(s.SmoothBlend, 0.0f);
    return std::max(s.FadeWidth, k * kExpCutoffFactor);
}

struct TaperedCapsuleSample
{
    float Distance = 1.0e6f;
    float Param = 0.0f;
};

TaperedCapsuleSample EvaluateTaperedCapsule(const BranchSegment& seg, const Mathematics::Vector3& p)
{
    const Mathematics::Vector3 pa = p - seg.Start;
    const Mathematics::Vector3 ba = seg.End - seg.Start;
    const float baLenSq = ba.LengthSquared();
    const float t = (baLenSq > 1.0e-8f) ? std::clamp(Mathematics::Vector3::Dot(pa, ba) / baLenSq, 0.0f, 1.0f) : 0.0f;
    const float radius = seg.RadiusStart + (seg.RadiusEnd - seg.RadiusStart) * t;
    const Mathematics::Vector3 closest = seg.Start + ba * t;
    return {(p - closest).Length() - radius, t};
}

float ApplyCupBudModulation(const BranchSegment& seg,
                            const BranchingSdfSettings& settings,
                            const Mathematics::Vector3& p,
                            float baseDistance,
                            float t)
{
    if (!seg.HasBud)
        return baseDistance;

    // Localized terminal bud swell + shallow axial cup recess near the branch tip.
    const float tipWeight = SmoothStep(0.62f, 1.0f, t);
    if (tipWeight <= 1.0e-5f)
        return baseDistance;

    const float budRadius = std::max(seg.RadiusEnd * settings.BudScale, 0.01f);
    const Mathematics::Vector3 dir = SafeNormalize(seg.End - seg.Start, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 budCenter = seg.End + dir * (budRadius * 0.25f);
    const float budSphere = (p - budCenter).Length() - budRadius;

    float modulated = SmoothMinPoly(baseDistance, budSphere, std::max(settings.SmoothBlend * 0.65f, 0.01f));

    if (settings.CupDepth > 1.0e-4f)
    {
        const Mathematics::Vector3 cupCenter = budCenter + dir * (budRadius * 0.72f);
        const float cupRadius = budRadius * 0.62f;
        const float cupCarve = (p - cupCenter).Length() - cupRadius;
        const float carved = SmoothMaxPoly(modulated, -cupCarve, budRadius * 0.12f);
        const float blend = std::clamp(settings.CupDepth, 0.0f, 1.0f) * tipWeight;
        modulated = modulated + (carved - modulated) * blend;
    }

    return modulated;
}

void MergeSpheres(const Mathematics::Vector3& cA, float rA,
                  const Mathematics::Vector3& cB, float rB,
                  Mathematics::Vector3& outCenter, float& outRadius)
{
    const Mathematics::Vector3 diff = cB - cA;
    const float dist = diff.Length();
    if (dist + rB <= rA)
    {
        outCenter = cA;
        outRadius = rA;
        return;
    }
    if (dist + rA <= rB)
    {
        outCenter = cB;
        outRadius = rB;
        return;
    }
    const float newRadius = 0.5f * (dist + rA + rB);
    const float shift = (dist > 1.0e-6f) ? ((newRadius - rA) / dist) : 0.0f;
    outCenter = cA + diff * shift;
    outRadius = newRadius;
}

void ComputeOrthonormalBasis(const Mathematics::Vector3& forward,
                             Mathematics::Vector3& outRight,
                             Mathematics::Vector3& outUp)
{
    const Mathematics::Vector3 ref = (std::abs(forward.y) < 0.92f)
        ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
        : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    outRight = SafeNormalize(Mathematics::Vector3::Cross(ref, forward), Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    outUp = SafeNormalize(Mathematics::Vector3::Cross(forward, outRight), Mathematics::Vector3(0.0f, 0.0f, 1.0f));
}

void AccumulateSmoothMin(float d,
                         float t,
                         std::uint32_t segIdx,
                         float smoothK,
                         float fadeWidth,
                         float& minD,
                         float& expSum,
                         std::uint32_t& nearestIdx,
                         float& nearestT)
{
    if (smoothK <= 1.0e-6f)
    {
        if (d < minD)
        {
            minD = d;
            nearestIdx = segIdx;
            nearestT = t;
        }
        return;
    }

    if (nearestIdx == kNoParent)
    {
        minD = d;
        expSum = 1.0f;
        nearestIdx = segIdx;
        nearestT = t;
        return;
    }

    if (d < minD)
    {
        const float delta = minD - d;
        const float scale = (delta < fadeWidth) ? std::exp(-delta / smoothK) : 0.0f;
        expSum = expSum * scale + 1.0f;
        minD = d;
        nearestIdx = segIdx;
        nearestT = t;
    }
    else
    {
        const float delta = d - minD;
        if (delta < fadeWidth)
            expSum += std::exp(-delta / smoothK);
    }
}

BranchEvalResult FinalizeResult(const BranchSkeleton& skeleton,
                                const Mathematics::Vector3& point,
                                float minD,
                                float expSum,
                                std::uint32_t nearestIdx,
                                float nearestT)
{
    BranchEvalResult result;
    if (nearestIdx == kNoParent || nearestIdx >= skeleton.Segments.size())
        return result;

    const float k = std::max(skeleton.Settings.SmoothBlend, 0.0f);
    float combined = minD;
    if (k > 1.0e-6f && expSum > 0.0f)
        combined = minD - k * std::log(expSum);

    const BranchSegment& nearestSeg = skeleton.Segments[nearestIdx];
    result.Distance = ApplyCupBudModulation(nearestSeg, skeleton.Settings, point, combined, nearestT);
    result.NearestSegmentIndex = nearestIdx;
    result.NearestParam = nearestT;
    result.NearestKind = nearestSeg.Kind;
    return result;
}

} // namespace

void BranchingSdfSettings::Sanitize()
{
    MaxDepth = std::clamp(MaxDepth, 1u, 5u);
    LateralsPerNode = std::clamp(LateralsPerNode, 1u, 4u);
    TrunkLength = ClampFloat(TrunkLength, 0.4f, 6.0f);
    TrunkRadius = ClampFloat(TrunkRadius, 0.04f, 0.8f);
    LengthDecay = ClampFloat(LengthDecay, 0.4f, 0.92f);
    RadiusDecay = ClampFloat(RadiusDecay, 0.4f, 0.92f);
    BranchAngleDeg = ClampFloat(BranchAngleDeg, 10.0f, 80.0f);
    SmoothBlend = ClampFloat(SmoothBlend, 0.0f, 0.4f);
    FadeWidth = ClampFloat(FadeWidth, 0.05f, 3.0f);
    CupDepth = ClampFloat(CupDepth, 0.0f, 1.0f);
    BudScale = ClampFloat(BudScale, 1.0f, 3.0f);
}

BranchSkeleton BuildBranchSkeleton(const BranchingSdfSettings& rawSettings)
{
    BranchSkeleton skeleton;
    skeleton.Settings = rawSettings;
    skeleton.Settings.Sanitize();

    const BranchingSdfSettings& s = skeleton.Settings;
    DeterministicRng rng(static_cast<std::uint64_t>(s.Seed) * 11400714819323198485ULL + 31ULL);

    // Build breadth-first so every parent's children occupy a contiguous index range [FirstChildIndex, FirstChildIndex + ChildCount).
    BranchSegment root;
    root.Start = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    root.End = Mathematics::Vector3(0.0f, s.TrunkLength, 0.0f);
    root.RadiusStart = s.TrunkRadius;
    root.RadiusEnd = s.TrunkRadius * s.RadiusDecay;
    root.Depth = 0;
    root.Kind = BranchNodeKind::Stem;
    root.HasBud = (s.MaxDepth == 1u);
    root.ParentIndex = kNoParent;
    skeleton.Segments.push_back(root);

    std::size_t cursor = 0;
    constexpr std::size_t kMaxSegments = 256u;

    while (cursor < skeleton.Segments.size() && skeleton.Segments.size() < kMaxSegments)
    {
        const BranchSegment parent = skeleton.Segments[cursor];
        if (parent.Depth + 1u >= s.MaxDepth)
        {
            skeleton.Segments[cursor].HasBud = true;
            ++cursor;
            continue;
        }

        const Mathematics::Vector3 dir = SafeNormalize(parent.End - parent.Start, Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        Mathematics::Vector3 right;
        Mathematics::Vector3 up;
        ComputeOrthonormalBasis(dir, right, up);

        const float childLen = (parent.End - parent.Start).Length() * s.LengthDecay;
        const float childRadStart = parent.RadiusEnd;
        const float childRadEnd = childRadStart * s.RadiusDecay;
        const float baseAzimuth = rng.NextFloat01() * kTwoPi;

        const std::uint32_t firstChild = static_cast<std::uint32_t>(skeleton.Segments.size());
        std::uint32_t spawned = 0;

        // Spawn one continuing stem leader slightly offset plus lateral branches.
        const std::uint32_t totalChildren = s.LateralsPerNode + 1u;
        for (std::uint32_t c = 0; c < totalChildren && skeleton.Segments.size() < kMaxSegments; ++c)
        {
            BranchSegment child;
            child.ParentIndex = static_cast<std::uint32_t>(cursor);
            child.Depth = static_cast<std::uint8_t>(parent.Depth + 1u);
            const bool isLeader = (c == 0u);
            const bool isTerminal = (child.Depth + 1u >= s.MaxDepth);

            float tiltDeg = isLeader ? rng.NextRange(4.0f, 12.0f)
                                     : (s.BranchAngleDeg + rng.NextRange(-10.0f, 12.0f));
            float azimuth = isLeader
                ? (baseAzimuth + rng.NextRange(-0.4f, 0.4f))
                : (baseAzimuth + (static_cast<float>(c - 1u) /
                                  static_cast<float>(std::max(s.LateralsPerNode, 1u))) * kTwoPi +
                   rng.NextRange(-0.35f, 0.35f));

            const float tiltRad = tiltDeg * kDegToRad;
            const Mathematics::Vector3 radial = right * std::cos(azimuth) + up * std::sin(azimuth);
            const Mathematics::Vector3 childDir = SafeNormalize(
                dir * std::cos(tiltRad) + radial * std::sin(tiltRad), dir);

            const float attachT = isLeader ? 1.0f : rng.NextRange(0.55f, 0.92f);
            child.Start = LerpVec3(parent.Start, parent.End, attachT);
            const float segLen = childLen * (isLeader ? 1.05f : rng.NextRange(0.75f, 1.05f));
            child.End = child.Start + childDir * segLen;
            child.RadiusStart = childRadStart * (isLeader ? 1.0f : 0.85f);
            child.RadiusEnd = childRadEnd * (isLeader ? 1.0f : 0.82f);
            child.Kind = isTerminal ? BranchNodeKind::Bud : (isLeader ? BranchNodeKind::Stem : BranchNodeKind::Lateral);
            child.HasBud = isTerminal;

            skeleton.Segments.push_back(child);
            ++spawned;
        }

        skeleton.Segments[cursor].FirstChildIndex = firstChild;
        skeleton.Segments[cursor].ChildCount = spawned;
        ++cursor;
    }

    // Bottom-up pass: compute strictly conservative per-subtree bounding spheres.
    const float margin = EffectiveFadeWidth(s) + std::max(s.SmoothBlend, 0.0f);
    for (std::size_t idx = skeleton.Segments.size(); idx-- > 0u;)
    {
        BranchSegment& seg = skeleton.Segments[idx];
        const Mathematics::Vector3 mid = (seg.Start + seg.End) * 0.5f;
        const float halfLen = (seg.End - seg.Start).Length() * 0.5f;
        const float maxRad = std::max(seg.RadiusStart, seg.RadiusEnd);
        const float budExtra = seg.HasBud ? (seg.RadiusEnd * s.BudScale * 1.4f) : 0.0f;

        Mathematics::Vector3 center = mid;
        float radius = halfLen + maxRad + budExtra + margin;

        for (std::uint32_t c = 0; c < seg.ChildCount; ++c)
        {
            const std::uint32_t childIdx = seg.FirstChildIndex + c;
            if (childIdx >= skeleton.Segments.size())
                continue;
            const BranchSegment& child = skeleton.Segments[childIdx];
            MergeSpheres(center, radius,
                         child.SubtreeBoundCenter, child.SubtreeBoundRadius,
                         center, radius);
        }

        seg.SubtreeBoundCenter = center;
        seg.SubtreeBoundRadius = radius;
    }

    // Compute tight geometry bounds (without culling margin).
    if (!skeleton.Segments.empty())
    {
        const BranchSegment& first = skeleton.Segments[0];
        skeleton.Bounds.Valid = true;
        skeleton.Bounds.Min = MinVec3(first.Start, first.End);
        skeleton.Bounds.Max = MaxVec3(first.Start, first.End);
        for (const BranchSegment& seg : skeleton.Segments)
        {
            const float r = std::max(seg.RadiusStart, seg.RadiusEnd) + (seg.HasBud ? seg.RadiusEnd * s.BudScale : 0.0f);
            const Mathematics::Vector3 rv(r, r, r);
            skeleton.Bounds.Min = MinVec3(skeleton.Bounds.Min, MinVec3(seg.Start, seg.End) - rv);
            skeleton.Bounds.Max = MaxVec3(skeleton.Bounds.Max, MaxVec3(seg.Start, seg.End) + rv);
        }
    }

    return skeleton;
}

BranchEvalResult EvaluateBranchingSdfBruteForce(const BranchSkeleton& skeleton,
                                                const Mathematics::Vector3& point,
                                                BranchEvalStats* outStats)
{
    BranchEvalStats stats;
    if (skeleton.Segments.empty())
    {
        if (outStats)
            *outStats = stats;
        return {};
    }

    const float smoothK = std::max(skeleton.Settings.SmoothBlend, 0.0f);
    const float fadeWidth = EffectiveFadeWidth(skeleton.Settings);
    float minD = std::numeric_limits<float>::max();
    float expSum = 0.0f;
    std::uint32_t nearestIdx = kNoParent;
    float nearestT = 0.0f;

    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(skeleton.Segments.size()); ++i)
    {
        const TaperedCapsuleSample sample = EvaluateTaperedCapsule(skeleton.Segments[i], point);
        ++stats.VisitedSegments;
        AccumulateSmoothMin(sample.Distance, sample.Param, i, smoothK, fadeWidth,
                            minD, expSum, nearestIdx, nearestT);
    }

    stats.NearestSegmentIndex = nearestIdx;
    if (outStats)
        *outStats = stats;
    return FinalizeResult(skeleton, point, minD, expSum, nearestIdx, nearestT);
}

BranchEvalResult EvaluateBranchingSdfCulled(const BranchSkeleton& skeleton,
                                            const Mathematics::Vector3& point,
                                            BranchEvalStats* outStats)
{
    BranchEvalStats stats;
    if (skeleton.Segments.empty())
    {
        if (outStats)
            *outStats = stats;
        return {};
    }

    const float smoothK = std::max(skeleton.Settings.SmoothBlend, 0.0f);
    const float fadeWidth = EffectiveFadeWidth(skeleton.Settings);
    float minD = std::numeric_limits<float>::max();
    float expSum = 0.0f;
    std::uint32_t nearestIdx = kNoParent;
    float nearestT = 0.0f;

    std::uint32_t stack[kMaxBranchStack];
    std::uint32_t stackSize = 0;
    stack[stackSize++] = 0u;

    while (stackSize > 0u)
    {
        const std::uint32_t segIdx = stack[--stackSize];
        if (segIdx >= skeleton.Segments.size())
            continue;
        const BranchSegment& seg = skeleton.Segments[segIdx];

        // SubtreeBoundRadius already encloses all descendants, bud protrusion, smooth blend, and fade width.
        // If we already have a candidate closer than this entire subtree's conservative lower bound, skip it safely.
        if (nearestIdx != kNoParent)
        {
            const float boundLower = (point - seg.SubtreeBoundCenter).Length() - seg.SubtreeBoundRadius;
            if (boundLower > minD)
            {
                ++stats.CulledSubtrees;
                continue;
            }
        }

        const TaperedCapsuleSample sample = EvaluateTaperedCapsule(seg, point);
        ++stats.VisitedSegments;
        AccumulateSmoothMin(sample.Distance, sample.Param, segIdx, smoothK, fadeWidth,
                            minD, expSum, nearestIdx, nearestT);

        // Push children in descending lower-bound order so the nearest subtree is popped first.
        std::uint32_t childOrder[8];
        float childDist[8];
        std::uint32_t count = std::min(seg.ChildCount, 8u);
        for (std::uint32_t c = 0; c < count; ++c)
        {
            const std::uint32_t childIdx = seg.FirstChildIndex + c;
            childOrder[c] = childIdx;
            if (childIdx < skeleton.Segments.size())
            {
                const BranchSegment& child = skeleton.Segments[childIdx];
                childDist[c] = (point - child.SubtreeBoundCenter).Length() - child.SubtreeBoundRadius;
            }
            else
            {
                childDist[c] = std::numeric_limits<float>::max();
            }
        }
        // Simple insertion sort ascending, then push in reverse so smallest pops first.
        for (std::uint32_t a = 1; a < count; ++a)
        {
            const std::uint32_t keyIdx = childOrder[a];
            const float keyDist = childDist[a];
            std::uint32_t b = a;
            while (b > 0u && childDist[b - 1u] > keyDist)
            {
                childOrder[b] = childOrder[b - 1u];
                childDist[b] = childDist[b - 1u];
                --b;
            }
            childOrder[b] = keyIdx;
            childDist[b] = keyDist;
        }
        for (std::uint32_t c = count; c-- > 0u;)
        {
            if (stackSize < kMaxBranchStack)
                stack[stackSize++] = childOrder[c];
        }
    }

    stats.NearestSegmentIndex = nearestIdx;
    if (outStats)
        *outStats = stats;
    return FinalizeResult(skeleton, point, minD, expSum, nearestIdx, nearestT);
}

} // namespace GameEngine::SdfAndProcgeo
