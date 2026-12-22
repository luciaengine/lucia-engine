#include "Animation/LimbCapsuleFitter.h"

#include "Animation/Skeleton/SkeletonData.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

// Adapted from RaySynapse engine/animation/limbs.cpp
// (MIT License, Copyright (c) 2026 georgevibing and contributors,
//  https://github.com/georgevibing/raysynapse/tree/d1572622bc64f60a27dc20725aca8b873c279552).

namespace GameEngine
{
namespace Animation
{
namespace
{

constexpr float kMinCapsuleRadius = 1e-3f;
constexpr float kMinAxisLengthSq = 1e-12f;
constexpr float kMinCellSize = 1e-5f;

struct CapsuleFit
{
    glm::vec3 EndA{0.0f};
    glm::vec3 EndB{0.0f};
    float Radius = kMinCapsuleRadius;
    float SquaredMiss = 0.0f;
};

Mathematics::Vector3 FromGlm(const glm::vec3& v)
{
    return Mathematics::Vector3(v.x, v.y, v.z);
}

void SetError(std::string* outError, const char* message)
{
    if (outError)
        *outError = message;
}

template <typename Fn>
void ForEachPoint(std::span<const glm::vec3> one, std::span<const glm::vec3> two, Fn&& fn)
{
    for (const glm::vec3& p : one)
        fn(p);
    for (const glm::vec3& p : two)
        fn(p);
}

CapsuleFit FitCapsuleToPoints(std::span<const glm::vec3> one, std::span<const glm::vec3> two = {})
{
    const size_t totalCount = one.size() + two.size();
    CapsuleFit out{};
    if (totalCount == 0)
        return out;

    const float invCount = 1.0f / static_cast<float>(totalCount);
    glm::vec3 center(0.0f);
    ForEachPoint(one, two, [&](const glm::vec3& p) { center += p * invCount; });

    glm::mat3 covariance(0.0f);
    ForEachPoint(one, two, [&](const glm::vec3& p) {
        const glm::vec3 d = p - center;
        covariance += glm::outerProduct(d, d);
    });

    glm::vec3 axis(0.0f, 1.0f, 0.0f);
    float widest = -1.0f;
    for (int i = 0; i < 3; ++i)
    {
        if (covariance[i][i] > widest)
        {
            widest = covariance[i][i];
            axis = glm::vec3(0.0f);
            axis[i] = 1.0f;
        }
    }
    for (int i = 0; i < 24; ++i)
    {
        const glm::vec3 next = covariance * axis;
        const float lenSq = glm::dot(next, next);
        if (!(lenSq > kMinAxisLengthSq))
            break;
        axis = next / std::sqrt(lenSq);
    }

    std::vector<float> radialDistances;
    radialDistances.reserve(totalCount);
    float minAlong = std::numeric_limits<float>::max();
    float maxAlong = -minAlong;
    ForEachPoint(one, two, [&](const glm::vec3& p) {
        const glm::vec3 d = p - center;
        const float along = glm::dot(d, axis);
        minAlong = std::min(minAlong, along);
        maxAlong = std::max(maxAlong, along);
        radialDistances.push_back(glm::length(d - along * axis));
    });

    const auto midIt = radialDistances.begin() + static_cast<std::ptrdiff_t>(radialDistances.size() / 2);
    std::nth_element(radialDistances.begin(), midIt, radialDistances.end());
    out.Radius = std::max(*midIt, kMinCapsuleRadius);

    const float start = minAlong + out.Radius;
    const float end = maxAlong - out.Radius;
    const float midpoint = 0.5f * (minAlong + maxAlong);
    out.EndA = center + axis * (start < end ? start : midpoint);
    out.EndB = center + axis * (start < end ? end : midpoint);

    ForEachPoint(one, two, [&](const glm::vec3& p) {
        const float along = glm::dot(p - center, axis);
        const glm::vec3 nearest = center + axis * (start < end ? std::clamp(along, start, end) : midpoint);
        const float gap = glm::length(p - nearest) - out.Radius;
        out.SquaredMiss += gap * gap;
    });
    return out;
}

glm::mat4 LoadColumnMajorMat4(const std::vector<float>& buffer, uint32 index)
{
    const size_t offset = static_cast<size_t>(index) * 16u;
    if (offset + 16u > buffer.size())
        return glm::mat4(1.0f);
    glm::mat4 m(1.0f);
    std::memcpy(&m[0][0], buffer.data() + offset, sizeof(float) * 16u);
    return m;
}

std::vector<glm::mat4> ComputeRestWorldMatrices(const SkeletonData& skeleton)
{
    const uint32 boneCount = skeleton.BoneCount;
    std::vector<glm::mat4> world(boneCount, glm::mat4(1.0f));
    const bool hasBind = skeleton.BindPose.size() >= static_cast<size_t>(boneCount) * 16u;
    const bool hasInvBind = skeleton.InverseBind.size() >= static_cast<size_t>(boneCount) * 16u;
    if (hasBind)
    {
        for (uint32 i = 0; i < boneCount; ++i)
            world[i] = LoadColumnMajorMat4(skeleton.BindPose, i);
        return world;
    }
    if (hasInvBind)
    {
        for (uint32 i = 0; i < boneCount; ++i)
            world[i] = glm::inverse(LoadColumnMajorMat4(skeleton.InverseBind, i));
        return world;
    }

    const bool hasLocal = skeleton.RestLocalMatrix.size() >= static_cast<size_t>(boneCount) * 16u;
    std::vector<uint8> built(boneCount, 0);
    auto buildBone = [&](auto&& self, uint32 i) -> const glm::mat4& {
        if (built[i])
            return world[i];
        const glm::mat4 local = hasLocal ? LoadColumnMajorMat4(skeleton.RestLocalMatrix, i) : glm::mat4(1.0f);
        const int32 parent = i < skeleton.Parent.size() ? skeleton.Parent[i] : -1;
        if (parent >= 0 && static_cast<uint32>(parent) < boneCount && static_cast<uint32>(parent) != i)
            world[i] = self(self, static_cast<uint32>(parent)) * local;
        else
            world[i] = local;
        built[i] = 1;
        return world[i];
    };
    for (uint32 i = 0; i < boneCount; ++i)
        buildBone(buildBone, i);
    return world;
}

uint32 DominantBone(const SkinnedVertexInfluence& inf, uint32 boneCount)
{
    uint32 bestSlot = 0;
    float bestWeight = inf.Weights[0];
    for (uint32 slot = 1; slot < 4u; ++slot)
    {
        if (inf.Weights[slot] > bestWeight)
        {
            bestWeight = inf.Weights[slot];
            bestSlot = slot;
        }
    }
    return inf.BoneIndices[bestSlot] < boneCount ? inf.BoneIndices[bestSlot] : 0u;
}

struct BoneGroup
{
    std::vector<glm::vec3> Points;
    CapsuleFit Fit;
    glm::vec3 Center{0.0f};
    uint32 OwnerBone = 0;
    size_t OwnerCount = 0;
    FlatSet<size_t> Links;
};

void SettleGroup(BoneGroup& group)
{
    group.Center = glm::vec3(0.0f);
    for (const glm::vec3& p : group.Points)
        group.Center += p;
    group.Center /= static_cast<float>(group.Points.size());
    group.Fit = FitCapsuleToPoints(group.Points);
}

float ComputeBendPenalty(const BoneGroup& a, const BoneGroup& b)
{
    const BoneGroup& smallGroup = a.Points.size() < b.Points.size() ? a : b;
    const BoneGroup& largeGroup = &smallGroup == &a ? b : a;
    const bool aIsCloser =
        glm::length(smallGroup.Fit.EndA - largeGroup.Center) <
        glm::length(smallGroup.Fit.EndB - largeGroup.Center);
    const glm::vec3 hinge = aIsCloser ? smallGroup.Fit.EndA : smallGroup.Fit.EndB;
    const glm::vec3 farEnd = aIsCloser ? smallGroup.Fit.EndB : smallGroup.Fit.EndA;
    const glm::vec3 along = farEnd - hinge;
    const float length = glm::length(along);
    if (length <= 1e-6f)
        return 0.0f;
    const glm::vec3 dir = along / length;
    float sum = 0.0f;
    for (const glm::vec3& p : smallGroup.Points)
    {
        const float out = glm::dot(p - hinge, dir);
        if (out > 0.0f)
            sum += 0.23f * out * out;
    }
    return sum;
}

void UnlinkGroup(std::vector<BoneGroup>& groups, size_t index, FlatSet<size_t>& outLinks)
{
    outLinks = std::exchange(groups[index].Links, {});
    for (size_t other : outLinks)
        groups[other].Links.Erase(index);
}

void LinkGroups(std::vector<BoneGroup>& groups, size_t a, size_t b)
{
    if (a == b)
        return;
    groups[a].Links.Insert(b);
    groups[b].Links.Insert(a);
}

void BridgeGroups(std::vector<BoneGroup>& groups, FlatSet<size_t> open)
{
    if (open.Empty())
        return;
    std::vector<size_t> connected;
    const size_t seed = *open.begin();
    connected.push_back(seed);
    open.Erase(seed);
    while (!open.Empty())
    {
        float bestDist = std::numeric_limits<float>::max();
        size_t from = connected[0];
        size_t to = *open.begin();
        for (size_t a : connected)
        {
            for (size_t b : open)
            {
                const float dist = glm::length(groups[a].Center - groups[b].Center);
                if (dist < bestDist)
                {
                    bestDist = dist;
                    from = a;
                    to = b;
                }
            }
        }
        LinkGroups(groups, from, to);
        connected.push_back(to);
        open.Erase(to);
    }
}

void JoinGroups(std::vector<BoneGroup>& groups, size_t to, size_t from, size_t& activeCount)
{
    BoneGroup& dst = groups[to];
    BoneGroup& src = groups[from];
    dst.Points.insert(dst.Points.end(), src.Points.begin(), src.Points.end());
    if (src.OwnerCount > dst.OwnerCount)
    {
        dst.OwnerCount = src.OwnerCount;
        dst.OwnerBone = src.OwnerBone;
    }
    src.Points.clear();
    FlatSet<size_t> srcLinks;
    UnlinkGroup(groups, from, srcLinks);
    for (size_t other : srcLinks)
    {
        if (other != to)
            LinkGroups(groups, to, other);
    }
    SettleGroup(dst);
    --activeCount;
}

struct VoxelSample
{
    uint32 Owner = 0;
    int X = 0;
    int Y = 0;
    int Z = 0;
    glm::vec3 Position{0.0f};
};

bool VoxelSampleLess(const VoxelSample& a, const VoxelSample& b)
{
    if (a.Owner != b.Owner) return a.Owner < b.Owner;
    if (a.X != b.X) return a.X < b.X;
    if (a.Y != b.Y) return a.Y < b.Y;
    return a.Z < b.Z;
}

bool VoxelSampleSameCell(const VoxelSample& a, const VoxelSample& b)
{
    return a.Owner == b.Owner && a.X == b.X && a.Y == b.Y && a.Z == b.Z;
}

} // namespace

bool FitLimbCapsules(
    const SkeletonData& skeleton,
    std::span<const Mathematics::Vector3> restPositions,
    std::span<const SkinnedVertexInfluence> influences,
    std::span<const uint32> triangleIndices,
    uint32 maxCapsules,
    std::vector<FittedLimbCapsule>& outLimbs,
    std::string* outError)
{
    outLimbs.clear();
    if (maxCapsules < 1u || maxCapsules > kMaxLimbCapsules)
    {
        SetError(outError, "maxCapsules must be between 1 and 16");
        return false;
    }
    if (skeleton.BoneCount == 0u || restPositions.empty() || influences.size() != restPositions.size())
    {
        SetError(outError, "Fitting limb capsules requires a non-empty skeleton and matching vertex influences");
        return false;
    }
    if (triangleIndices.empty() || (triangleIndices.size() % 3u) != 0u)
    {
        SetError(outError, "Triangle index count must be a non-zero multiple of 3");
        return false;
    }
    for (uint32 idx : triangleIndices)
    {
        if (idx >= restPositions.size())
        {
            SetError(outError, "Triangle index exceeds vertex buffer size");
            return false;
        }
    }

    const uint32 boneCount = skeleton.BoneCount;
    const std::vector<glm::mat4> boneWorld = ComputeRestWorldMatrices(skeleton);

    glm::vec3 boundsMin(std::numeric_limits<float>::max());
    glm::vec3 boundsMax(-boundsMin);
    std::vector<std::pair<uint32, glm::vec3>> vertices;
    vertices.reserve(restPositions.size());
    for (size_t i = 0; i < restPositions.size(); ++i)
    {
        const glm::vec3 p = static_cast<glm::vec3>(restPositions[i]);
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
        {
            SetError(outError, "Vertex positions must be finite");
            return false;
        }
        boundsMin = glm::min(boundsMin, p);
        boundsMax = glm::max(boundsMax, p);
        vertices.push_back({DominantBone(influences[i], boneCount), p});
    }

    const float diag = glm::length(boundsMax - boundsMin);
    const float cellSize = std::max(diag / 100.0f, kMinCellSize);
    std::vector<std::vector<glm::vec3>> bonePoints(boneCount);
    std::vector<VoxelSample> samples;

    for (size_t i = 0; i < triangleIndices.size(); i += 3u)
    {
        const auto& a = vertices[triangleIndices[i]];
        const auto& b = vertices[triangleIndices[i + 1u]];
        const auto& c = vertices[triangleIndices[i + 2u]];
        const float longestEdge = std::max({
            glm::length(a.second - b.second),
            glm::length(b.second - c.second),
            glm::length(c.second - a.second)
        });
        const int steps = std::clamp(static_cast<int>(std::ceil(longestEdge / cellSize)), 1, 100);
        for (int u = 0; u < steps; ++u)
        {
            for (int v = 0; v < steps - u; ++v)
            {
                const float bx = (static_cast<float>(u) + (1.0f / 3.0f)) / static_cast<float>(steps);
                const float by = (static_cast<float>(v) + (1.0f / 3.0f)) / static_cast<float>(steps);
                const float bz = 1.0f - bx - by;
                const glm::vec3 p = bx * a.second + by * b.second + bz * c.second;
                const uint32 owner = (bx >= by && bx >= bz) ? a.first : (by >= bz ? b.first : c.first);
                const glm::ivec3 cell((p - boundsMin) / cellSize);
                samples.push_back(VoxelSample{owner, cell.x, cell.y, cell.z, p});
            }
        }
    }
    std::sort(samples.begin(), samples.end(), VoxelSampleLess);
    const auto uniqueEnd = std::unique(samples.begin(), samples.end(), VoxelSampleSameCell);
    for (auto it = samples.begin(); it != uniqueEnd; ++it)
        bonePoints[it->Owner].push_back(it->Position);

    // Merge leaf joints (such as twist or correction bones) into their parent when one capsule fits.
    {
        std::vector<int> childCounts(boneCount, 0);
        for (uint32 i = 0; i < boneCount; ++i)
        {
            const int32 parent = i < skeleton.Parent.size() ? skeleton.Parent[i] : -1;
            if (parent >= 0 && static_cast<uint32>(parent) < boneCount && static_cast<uint32>(parent) != i)
                ++childCounts[static_cast<size_t>(parent)];
        }
        const float slack = 0.01f * diag;
        const float slackSq = slack * slack;
        for (uint32 i = boneCount; i-- > 0;)
        {
            const int32 parent = i < skeleton.Parent.size() ? skeleton.Parent[i] : -1;
            if (childCounts[i] != 0 || parent < 0 || static_cast<uint32>(parent) >= boneCount || static_cast<uint32>(parent) == i)
                continue;
            auto& from = bonePoints[i];
            if (from.empty())
                continue;
            auto& to = bonePoints[static_cast<size_t>(parent)];
            const float loss = to.empty()
                ? 0.0f
                : FitCapsuleToPoints(from, to).SquaredMiss - FitCapsuleToPoints(from).SquaredMiss - FitCapsuleToPoints(to).SquaredMiss;
            if (loss > slackSq * static_cast<float>(from.size()))
                continue;
            to.insert(to.end(), from.begin(), from.end());
            from.clear();
        }
    }

    std::vector<BoneGroup> groups(boneCount);
    size_t activeCount = 0;
    size_t totalPoints = 0;
    for (uint32 i = 0; i < boneCount; ++i)
    {
        BoneGroup& g = groups[i];
        g.Points = std::move(bonePoints[i]);
        g.OwnerBone = i;
        g.OwnerCount = g.Points.size();
        totalPoints += g.Points.size();
        if (!g.Points.empty())
        {
            SettleGroup(g);
            ++activeCount;
        }
        const int32 parent = i < skeleton.Parent.size() ? skeleton.Parent[i] : -1;
        if (parent >= 0 && static_cast<uint32>(parent) < boneCount && static_cast<uint32>(parent) != i)
            LinkGroups(groups, i, static_cast<size_t>(parent));
    }

    if (activeCount == 0)
    {
        SetError(outError, "No surface samples were generated for the mesh");
        return false;
    }

    // Remove empty bones and bridge their remaining neighbors.
    for (size_t i = 0; i < groups.size(); ++i)
    {
        if (!groups[i].Points.empty())
            continue;
        FlatSet<size_t> links;
        UnlinkGroup(groups, i, links);
        auto emptyNeighbor = std::find_if(links.begin(), links.end(), [&](size_t idx) { return groups[idx].Points.empty(); });
        if (emptyNeighbor == links.end())
        {
            BridgeGroups(groups, std::move(links));
        }
        else
        {
            for (size_t other : links)
            {
                if (other != *emptyNeighbor)
                    LinkGroups(groups, other, *emptyNeighbor);
            }
        }
    }

    // Connect disconnected skeleton roots so merging always reaches maxCapsules.
    std::vector<size_t> components;
    std::vector<uint8> visited(groups.size(), 0);
    for (size_t i = 0; i < groups.size(); ++i)
    {
        if (groups[i].Points.empty() || visited[i])
            continue;
        components.push_back(i);
        std::vector<size_t> stack{i};
        while (!stack.empty())
        {
            const size_t at = stack.back();
            stack.pop_back();
            if (visited[at])
                continue;
            visited[at] = 1;
            for (size_t next : groups[at].Links)
                stack.push_back(next);
        }
    }
    for (size_t i = 1; i < components.size(); ++i)
        LinkGroups(groups, components[0], components[i]);

    // Merge tiny specks (< 0.5% of samples) into their nearest neighbor first.
    while (activeCount > maxCapsules)
    {
        size_t smallest = groups.size();
        for (size_t i = 0; i < groups.size(); ++i)
        {
            if (!groups[i].Points.empty() && groups[i].Points.size() * 200u < totalPoints &&
                !groups[i].Links.Empty() &&
                (smallest == groups.size() || groups[i].Points.size() < groups[smallest].Points.size()))
            {
                smallest = i;
            }
        }
        if (smallest == groups.size())
            break;
        const auto& links = groups[smallest].Links;
        const size_t nearest = *std::min_element(links.begin(), links.end(), [&](size_t a, size_t b) {
            return glm::length(groups[a].Center - groups[smallest].Center) <
                   glm::length(groups[b].Center - groups[smallest].Center);
        });
        JoinGroups(groups, nearest, smallest, activeCount);
    }

    // Greedily merge the adjacent pair with the lowest normalized fit + bend error.
    FlatMap<std::pair<size_t, size_t>, float> pairCost;
    std::vector<std::pair<size_t, size_t>> stalePairs;
    while (activeCount > maxCapsules)
    {
        float bestCost = std::numeric_limits<float>::max();
        std::pair<size_t, size_t> bestPair{0, 0};
        bool foundPair = false;
        for (size_t i = 0; i < groups.size(); ++i)
        {
            if (groups[i].Points.empty())
                continue;
            for (size_t other : groups[i].Links)
            {
                if (other <= i || groups[other].Points.empty())
                    continue;
                const std::pair<size_t, size_t> key{i, other};
                float* existing = pairCost.Find(key);
                float cost = 0.0f;
                if (existing != nullptr)
                {
                    cost = *existing;
                }
                else
                {
                    const float combinedMiss = FitCapsuleToPoints(groups[i].Points, groups[other].Points).SquaredMiss;
                    const float delta = combinedMiss - groups[i].Fit.SquaredMiss - groups[other].Fit.SquaredMiss;
                    const float smallerRadius = std::min(groups[i].Fit.Radius, groups[other].Fit.Radius);
                    const float minRadius = std::max(smallerRadius, kMinCapsuleRadius);
                    cost = (delta + ComputeBendPenalty(groups[i], groups[other])) / minRadius;
                    pairCost.InsertOrAssign(key, cost);
                }
                if (!foundPair || cost < bestCost)
                {
                    bestCost = cost;
                    bestPair = key;
                    foundPair = true;
                }
            }
        }
        if (!foundPair)
            break;
        JoinGroups(groups, bestPair.first, bestPair.second, activeCount);
        stalePairs.clear();
        for (const auto& entry : pairCost)
        {
            const auto [a, b] = entry.first;
            if (a == bestPair.first || b == bestPair.first || a == bestPair.second || b == bestPair.second)
                stalePairs.push_back(entry.first);
        }
        for (const auto& key : stalePairs)
            pairCost.Erase(key);
    }

    for (const BoneGroup& g : groups)
    {
        if (g.Points.empty())
            continue;
        const glm::mat4 invBoneWorld = glm::inverse(boneWorld[g.OwnerBone]);
        FittedLimbCapsule limb{};
        limb.BoneIndex = g.OwnerBone;
        limb.EndA = FromGlm(glm::vec3(invBoneWorld * glm::vec4(g.Fit.EndA, 1.0f)));
        limb.EndB = FromGlm(glm::vec3(invBoneWorld * glm::vec4(g.Fit.EndB, 1.0f)));
        limb.Radius = g.Fit.Radius;
        outLimbs.push_back(limb);
    }
    return true;
}

bool AppendPosedLimbCapsules(
    std::span<const FittedLimbCapsule> limbs,
    std::span<const Mathematics::Matrix4x4> boneWorldMatrices,
    const Mathematics::Matrix4x4& modelMatrix,
    uint32 bodyId,
    std::vector<WorldLimbCapsule>& outCapsules)
{
    for (const FittedLimbCapsule& limb : limbs)
    {
        if (limb.BoneIndex >= boneWorldMatrices.size())
            return false;
    }

    const glm::mat4 modelGlm = modelMatrix.GetGLM();
    const float modelScale = std::cbrt(std::abs(glm::determinant(glm::mat3(modelGlm))));
    const float clampedScale = std::isfinite(modelScale) && modelScale > 0.0f ? modelScale : 1.0f;

    outCapsules.reserve(outCapsules.size() + limbs.size());
    for (const FittedLimbCapsule& limb : limbs)
    {
        const glm::mat4 world = modelGlm * boneWorldMatrices[limb.BoneIndex].GetGLM();
        WorldLimbCapsule cap{};
        cap.EndA = FromGlm(glm::vec3(world * glm::vec4(static_cast<glm::vec3>(limb.EndA), 1.0f)));
        cap.EndB = FromGlm(glm::vec3(world * glm::vec4(static_cast<glm::vec3>(limb.EndB), 1.0f)));
        cap.Radius = std::max(limb.Radius * clampedScale, kMinCapsuleRadius);
        cap.BodyId = bodyId;
        outCapsules.push_back(cap);
    }
    return true;
}

} // namespace Animation
} // namespace GameEngine
