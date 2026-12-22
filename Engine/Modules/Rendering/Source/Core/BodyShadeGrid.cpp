#include "Rendering/Core/BodyShadeGrid.h"

#include "Mathematics/Interpolation.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

// Adapted from RaySynapse engine/render/body-shade.hpp
// (MIT License, Copyright (c) 2026 georgevibing and contributors,
//  https://github.com/georgevibing/raysynapse/tree/d1572622bc64f60a27dc20725aca8b873c279552).

namespace GameEngine
{
namespace Rendering
{
namespace
{

constexpr uint32 kHeaderWords = 16u;
constexpr uint32 kBodyWords = 16u;
constexpr uint32 kCapsuleWords = 8u;
constexpr float kMinRadius = 1e-3f;

glm::vec3 ReadVec3(const std::vector<uint32>& words, size_t offset)
{
    return glm::vec3(
        std::bit_cast<float>(words[offset]),
        std::bit_cast<float>(words[offset + 1u]),
        std::bit_cast<float>(words[offset + 2u]));
}

float SegmentDistance(const glm::vec3& a, const glm::vec3& b, const glm::vec3& p)
{
    const glm::vec3 axis = b - a;
    const float aa = glm::dot(axis, axis);
    const float t = aa > 1e-8f ? Math::Clamp01(glm::dot(p - a, axis) / aa) : 0.0f;
    return glm::length(p - (a + axis * t));
}

float HiddenSkyFactor(const glm::vec3& a, const glm::vec3& b, float radius, const glm::vec3& p, const glm::vec3& n)
{
    const glm::vec3 axis = b - a;
    const glm::vec3 d = a - p;
    const float len = glm::length(axis);
    const glm::vec3 u = len > 1e-4f ? axis / len : glm::vec3(0.0f);
    const float along = glm::dot(d, u);
    const glm::vec3 nearest = d + u * std::clamp(-along, 0.0f, len);
    const float dist = std::max(glm::length(nearest), 1e-4f);
    const float ball = std::max(0.0f, glm::dot(n, nearest) / dist) * std::min(1.0f, (radius * radius) / (dist * dist));
    if (len <= 1e-4f)
        return ball;

    const glm::vec3 across = d - along * u;
    const float h = std::max(glm::length(across), radius);
    const float A = glm::dot(n, across);
    const float B = glm::dot(n, u);
    float low = along - 0.5f * radius;
    float high = along + len + 0.5f * radius;
    if (B > 1e-4f)
        low = std::max(low, -A / B);
    else if (B < -1e-4f)
        high = std::min(high, -A / B);
    else if (A <= 0.0f)
        return ball;
    if (high <= low)
        return ball;

    const float h2 = h * h;
    const float ql = h2 + low * low;
    const float qh = h2 + high * high;
    const float slab =
        (A * ((high / qh - low / ql) + (std::atan(high / h) - std::atan(low / h)) / h) / h2 +
         B * (1.0f / ql - 1.0f / qh)) *
        radius * h * std::numbers::inv_pi_v<float>;
    return Math::Clamp01(std::max(slab, ball));
}

struct BodySummary
{
    uint32 BodyId = 0;
    uint32 FirstCapsule = 0;
    uint32 CapsuleCount = 0;
    glm::vec3 EndA{0.0f};
    glm::vec3 EndB{0.0f};
    float TightRadius = kMinRadius;
    float ThickRadius = kMinRadius;
    float FarStart = 1.0f;
};

void WriteUint(std::vector<uint32>& words, size_t at, uint32 v)
{
    words[at] = v;
}

void WriteFloat(std::vector<uint32>& words, size_t at, float v)
{
    words[at] = std::bit_cast<uint32>(v);
}

} // namespace

BodyShadeGridData BuildBodyShadeGrid(
    std::span<const BodyShadeCapsule> capsules,
    const BodyShadeGridConfig& config)
{
    BodyShadeGridData result{};
    const float reach = std::max(config.MaxReachMeters, 0.1f);
    const float strength = Math::Clamp01(config.Strength);
    const float minCell = std::max(config.CellSizeMeters, 0.1f);
    const uint32 maxAxis = std::max(config.MaxGridAxisCells, 1u);

    result.ReachMeters = reach;
    result.Strength = strength;

    if (capsules.empty() || strength <= 0.0f)
        return result;

    std::vector<BodyShadeCapsule> accepted;
    accepted.reserve(std::min<size_t>(capsules.size(), kBodyShadeMaxBodies * kBodyShadeMaxCapsulesPerBody));
    std::vector<BodySummary> bodies;
    bodies.reserve(std::min<size_t>(capsules.size(), kBodyShadeMaxBodies));

    for (size_t i = 0; i < capsules.size() && bodies.size() < kBodyShadeMaxBodies;)
    {
        const uint32 bodyId = capsules[i].BodyId;
        const uint32 first = static_cast<uint32>(accepted.size());
        uint32 added = 0;
        glm::vec3 mean(0.0f);

        while (i < capsules.size() && capsules[i].BodyId == bodyId)
        {
            const BodyShadeCapsule& c = capsules[i++];
            const glm::vec3 a = static_cast<glm::vec3>(c.EndA);
            const glm::vec3 b = static_cast<glm::vec3>(c.EndB);
            if (!std::isfinite(glm::dot(a, a)) || !std::isfinite(glm::dot(b, b)) || !std::isfinite(c.Radius))
                continue;
            if (added < kBodyShadeMaxCapsulesPerBody)
            {
                BodyShadeCapsule sanitized = c;
                sanitized.Radius = std::max(c.Radius, kMinRadius);
                accepted.push_back(sanitized);
                mean += a + b;
                ++added;
            }
        }
        if (added == 0)
            continue;

        mean /= static_cast<float>(added) * 2.0f;
        const std::span<const BodyShadeCapsule> parts(accepted.data() + first, added);

        glm::mat3 spread(0.0f);
        for (const BodyShadeCapsule& c : parts)
        {
            const glm::vec3 da = static_cast<glm::vec3>(c.EndA) - mean;
            const glm::vec3 db = static_cast<glm::vec3>(c.EndB) - mean;
            spread += glm::outerProduct(da, da) + glm::outerProduct(db, db);
        }
        glm::vec3 axis(0.0f, 1.0f, 0.0f);
        if (spread[0][0] > spread[1][1] && spread[0][0] > spread[2][2])
            axis = glm::vec3(1.0f, 0.0f, 0.0f);
        else if (spread[2][2] > spread[1][1])
            axis = glm::vec3(0.0f, 0.0f, 1.0f);
        for (int iter = 0; iter < 16; ++iter)
        {
            const glm::vec3 next = spread * axis;
            if (glm::dot(next, next) > 1e-16f)
                axis = glm::normalize(next);
        }

        float bottom = std::numeric_limits<float>::max();
        float top = -bottom;
        float wide = 0.0f;
        for (const BodyShadeCapsule& c : parts)
        {
            for (const glm::vec3 p : {static_cast<glm::vec3>(c.EndA), static_cast<glm::vec3>(c.EndB)})
            {
                const float along = glm::dot(p - mean, axis);
                bottom = std::min(bottom, along - c.Radius);
                top = std::max(top, along + c.Radius);
                wide = std::max(wide, glm::length(p - mean - along * axis) + c.Radius);
            }
        }
        const float half = std::max(0.0f, 0.5f * (top - bottom) - wide);
        const float middle = 0.5f * (top + bottom);

        BodySummary body{};
        body.BodyId = bodyId;
        body.FirstCapsule = first;
        body.CapsuleCount = added;
        body.EndA = mean + axis * (middle - half);
        body.EndB = mean + axis * (middle + half);
        for (const BodyShadeCapsule& c : parts)
        {
            body.TightRadius = std::max(
                body.TightRadius,
                c.Radius + std::max(SegmentDistance(body.EndA, body.EndB, static_cast<glm::vec3>(c.EndA)),
                                    SegmentDistance(body.EndA, body.EndB, static_cast<glm::vec3>(c.EndB))));
        }
        body.FarStart = std::max(1.5f * (half + body.TightRadius), 0.1f);

        const glm::vec3 ref = std::abs(axis.x) < 0.7f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec3 side = glm::normalize(glm::cross(axis, ref));
        const glm::vec3 ortho = glm::cross(axis, side);
        float sumAll = 0.0f;
        float sumOne = 0.0f;
        const glm::vec3 mid = 0.5f * (body.EndA + body.EndB);
        for (const glm::vec3 dir : {side, -side, ortho, -ortho})
        {
            const glm::vec3 samplePos = mid + dir * (1.25f * body.FarStart);
            float open = 1.0f;
            for (const BodyShadeCapsule& c : parts)
                open *= 1.0f - HiddenSkyFactor(static_cast<glm::vec3>(c.EndA), static_cast<glm::vec3>(c.EndB), c.Radius, samplePos, -dir);
            sumAll += 1.0f - open;
            sumOne += HiddenSkyFactor(body.EndA, body.EndB, body.TightRadius, samplePos, -dir);
        }
        body.ThickRadius = body.TightRadius * std::clamp(sumAll / std::max(sumOne, 1e-6f), 0.05f, 1.0f);
        bodies.push_back(body);
    }

    if (bodies.empty())
        return result;

    glm::vec2 low(std::numeric_limits<float>::max());
    glm::vec2 high(-low);
    for (const BodySummary& b : bodies)
    {
        const float pad = b.TightRadius + reach + 0.01f;
        const glm::vec2 a(b.EndA.x, b.EndA.z);
        const glm::vec2 e(b.EndB.x, b.EndB.z);
        low = glm::min(low, glm::min(a, e) - pad);
        high = glm::max(high, glm::max(a, e) + pad);
    }

    const float cellSize = std::max({minCell, (high.x - low.x) / static_cast<float>(maxAxis),
                                     (high.y - low.y) / static_cast<float>(maxAxis)});
    const uint32 gridW = std::clamp(static_cast<uint32>(std::ceil((high.x - low.x) / cellSize)), 1u, maxAxis);
    const uint32 gridH = std::clamp(static_cast<uint32>(std::ceil((high.y - low.y) / cellSize)), 1u, maxAxis);
    const uint32 bodyCount = static_cast<uint32>(bodies.size());
    const uint32 capsuleCount = static_cast<uint32>(accepted.size());
    const uint32 strideWords = (bodyCount + 31u) / 32u;

    const uint32 capsulesOffset = kHeaderWords + bodyCount * kBodyWords;
    const uint32 gridOffset = capsulesOffset + capsuleCount * kCapsuleWords;
    const size_t totalWords = static_cast<size_t>(gridOffset) + static_cast<size_t>(gridW) * gridH * strideWords;

    result.Words.assign(totalWords, 0u);
    result.BodyCount = bodyCount;
    result.CapsuleCount = capsuleCount;
    result.GridWidth = gridW;
    result.GridHeight = gridH;
    result.BitmaskStrideWords = strideWords;
    result.OriginX = low.x;
    result.OriginZ = low.y;
    result.InvCellSize = 1.0f / cellSize;

    WriteUint(result.Words, 0, bodyCount);
    WriteUint(result.Words, 1, strideWords);
    WriteUint(result.Words, 2, gridW);
    WriteUint(result.Words, 3, gridH);
    WriteFloat(result.Words, 4, low.x);
    WriteUint(result.Words, 5, gridOffset);
    WriteFloat(result.Words, 6, strength);
    WriteFloat(result.Words, 7, 1.0f / reach);
    WriteFloat(result.Words, 8, low.y);
    WriteFloat(result.Words, 9, 1.0f / cellSize);
    WriteUint(result.Words, 10, capsulesOffset);
    WriteUint(result.Words, 11, capsuleCount);

    for (uint32 i = 0; i < bodyCount; ++i)
    {
        const BodySummary& b = bodies[i];
        const size_t off = kHeaderWords + static_cast<size_t>(i) * kBodyWords;
        WriteFloat(result.Words, off + 0, b.EndA.x);
        WriteFloat(result.Words, off + 1, b.EndA.y);
        WriteFloat(result.Words, off + 2, b.EndA.z);
        WriteFloat(result.Words, off + 3, b.TightRadius);
        WriteFloat(result.Words, off + 4, b.EndB.x);
        WriteFloat(result.Words, off + 5, b.EndB.y);
        WriteFloat(result.Words, off + 6, b.EndB.z);
        WriteFloat(result.Words, off + 7, b.ThickRadius);
        WriteUint(result.Words, off + 8, capsulesOffset + b.FirstCapsule * kCapsuleWords);
        WriteUint(result.Words, off + 9, capsulesOffset + (b.FirstCapsule + b.CapsuleCount) * kCapsuleWords);
        WriteFloat(result.Words, off + 10, b.FarStart);
        WriteFloat(result.Words, off + 11, 2.0f / b.FarStart);
        WriteUint(result.Words, off + 12, b.BodyId);

        const glm::vec2 from(b.EndA.x, b.EndA.z);
        const glm::vec2 axisXZ = glm::vec2(b.EndB.x, b.EndB.z) - from;
        const float aa = glm::dot(axisXZ, axisXZ);
        const float pad = b.TightRadius + reach + 0.01f;
        const float limit = pad + 0.7072f * cellSize;
        const float limitSq = limit * limit;
        const glm::vec2 minXZ = glm::min(from, from + axisXZ) - pad;
        const glm::vec2 maxXZ = glm::max(from, from + axisXZ) + pad;
        const uint32 minX = static_cast<uint32>(std::clamp((minXZ.x - low.x) / cellSize, 0.0f, static_cast<float>(gridW - 1u)));
        const uint32 maxX = static_cast<uint32>(std::clamp((maxXZ.x - low.x) / cellSize, 0.0f, static_cast<float>(gridW - 1u)));
        const uint32 minZ = static_cast<uint32>(std::clamp((minXZ.y - low.y) / cellSize, 0.0f, static_cast<float>(gridH - 1u)));
        const uint32 maxZ = static_cast<uint32>(std::clamp((maxXZ.y - low.y) / cellSize, 0.0f, static_cast<float>(gridH - 1u)));

        for (uint32 z = minZ; z <= maxZ; ++z)
        {
            for (uint32 x = minX; x <= maxX; ++x)
            {
                const glm::vec2 cellCenter = low + (glm::vec2(static_cast<float>(x), static_cast<float>(z)) + 0.5f) * cellSize;
                const glm::vec2 d = cellCenter - from;
                const float t = aa > 1e-8f ? Math::Clamp01(glm::dot(d, axisXZ) / aa) : 0.0f;
                const glm::vec2 offXZ = d - axisXZ * t;
                if (glm::dot(offXZ, offXZ) <= limitSq)
                {
                    const size_t wordIndex =
                        static_cast<size_t>(gridOffset) + (static_cast<size_t>(x) + static_cast<size_t>(z) * gridW) * strideWords + (i / 32u);
                    result.Words[wordIndex] |= (1u << (i % 32u));
                }
            }
        }
    }

    for (uint32 i = 0; i < capsuleCount; ++i)
    {
        const BodyShadeCapsule& c = accepted[i];
        const size_t off = capsulesOffset + static_cast<size_t>(i) * kCapsuleWords;
        WriteFloat(result.Words, off + 0, c.EndA.x);
        WriteFloat(result.Words, off + 1, c.EndA.y);
        WriteFloat(result.Words, off + 2, c.EndA.z);
        WriteFloat(result.Words, off + 3, c.Radius);
        WriteFloat(result.Words, off + 4, c.EndB.x);
        WriteFloat(result.Words, off + 5, c.EndB.y);
        WriteFloat(result.Words, off + 6, c.EndB.z);
        WriteUint(result.Words, off + 7, c.BodyId);
    }

    return result;
}

float32 EvaluateBodyShadeCpu(
    const BodyShadeGridData& grid,
    const Mathematics::Vector3& worldPos,
    const Mathematics::Vector3& worldNormal,
    uint32 excludeBodyId)
{
    if (grid.Words.size() < kHeaderWords || grid.BodyCount == 0u || grid.Strength <= 0.0f)
        return 1.0f;

    const glm::vec3 p = static_cast<glm::vec3>(worldPos);
    const glm::vec3 n = glm::normalize(static_cast<glm::vec3>(worldNormal));
    const float gx = (p.x - grid.OriginX) * grid.InvCellSize;
    const float gz = (p.z - grid.OriginZ) * grid.InvCellSize;
    if (gx < 0.0f || gz < 0.0f || gx >= static_cast<float>(grid.GridWidth) || gz >= static_cast<float>(grid.GridHeight))
        return 1.0f;

    const uint32 cellX = static_cast<uint32>(gx);
    const uint32 cellZ = static_cast<uint32>(gz);
    const uint32 gridOffset = grid.Words[5];
    const float invReach = std::bit_cast<float>(grid.Words[7]);
    const size_t cellBase =
        static_cast<size_t>(gridOffset) + (static_cast<size_t>(cellX) + static_cast<size_t>(cellZ) * grid.GridWidth) * grid.BitmaskStrideWords;

    float open = 1.0f;
    for (uint32 wordIdx = 0; wordIdx < grid.BitmaskStrideWords; ++wordIdx)
    {
        uint32 bits = grid.Words[cellBase + wordIdx];
        while (bits != 0u)
        {
            const uint32 bit = static_cast<uint32>(std::countr_zero(bits));
            bits &= bits - 1u;
            const uint32 bodyIdx = wordIdx * 32u + bit;
            const size_t bodyOff = kHeaderWords + static_cast<size_t>(bodyIdx) * kBodyWords;
            const uint32 bodyId = grid.Words[bodyOff + 12];
            if (bodyId == excludeBodyId)
                continue;

            const glm::vec3 a = ReadVec3(grid.Words, bodyOff + 0);
            const float tight = std::bit_cast<float>(grid.Words[bodyOff + 3]);
            const glm::vec3 b = ReadVec3(grid.Words, bodyOff + 4);
            const float thick = std::bit_cast<float>(grid.Words[bodyOff + 7]);
            const uint32 firstPart = grid.Words[bodyOff + 8];
            const uint32 endPart = grid.Words[bodyOff + 9];
            const float farStart = std::bit_cast<float>(grid.Words[bodyOff + 10]);
            const float farInvSpan = std::bit_cast<float>(grid.Words[bodyOff + 11]);

            const float away = SegmentDistance(a, b, p);
            const float x = Math::Clamp01((away - tight) * invReach);
            if (x >= 1.0f)
                continue;
            const float fade = (1.0f - x * x) * (1.0f - x * x);
            const float weight = grid.Strength * fade;
            const float farBlend = Math::Clamp01((away - farStart) * farInvSpan);

            float partsOpen = 1.0f;
            if (farBlend < 1.0f)
            {
                for (uint32 part = firstPart; part < endPart; part += kCapsuleWords)
                {
                    const glm::vec3 pa = ReadVec3(grid.Words, part + 0);
                    const float pr = std::bit_cast<float>(grid.Words[part + 3]);
                    const glm::vec3 pb = ReadVec3(grid.Words, part + 4);
                    partsOpen *= 1.0f - weight * HiddenSkyFactor(pa, pb, pr, p, n);
                }
            }
            if (farBlend > 0.0f)
            {
                const float proxyOpen = 1.0f - weight * HiddenSkyFactor(a, b, thick, p, n);
                partsOpen = Math::Lerp(partsOpen, proxyOpen, farBlend);
            }
            open *= partsOpen;
        }
    }
    return open;
}

} // namespace Rendering
} // namespace GameEngine
