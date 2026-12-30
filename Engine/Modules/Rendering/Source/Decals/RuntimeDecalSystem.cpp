#include "Rendering/Decals/RuntimeDecalSystem.h"

#include "Mathematics/Geometry.h"
#include "Mathematics/Interpolation.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Rendering
{
namespace
{

constexpr float32 kPi = 3.14159265358979323846f;

} // namespace

RuntimeDecalSystem::RuntimeDecalSystem(uint32 maxDecals)
    : m_MaxDecals(std::max(1u, maxDecals))
{
}

void RuntimeDecalSystem::SetMaxDecals(uint32 maxDecals)
{
    m_MaxDecals = std::max(1u, maxDecals);
    while (m_Decals.size() > m_MaxDecals)
        m_Decals.erase(m_Decals.begin());
}

std::vector<Mathematics::Vector3> RuntimeDecalSystem::ClipPolygonToPlane(
    const std::vector<Mathematics::Vector3>& poly,
    const Mathematics::Vector3& normal,
    float32 offset)
{
    std::vector<Mathematics::Vector3> out;
    if (poly.empty())
        return out;

    auto dist = [&](const Mathematics::Vector3& p) {
        return Mathematics::Vector3::Dot(normal, p) - offset;
    };

    Mathematics::Vector3 prev = poly.back();
    float32 prevD = dist(prev);
    bool prevIn = (prevD >= 0.0f);

    for (const auto& cur : poly)
    {
        const float32 curD = dist(cur);
        const bool curIn = (curD >= 0.0f);
        if (curIn != prevIn)
        {
            const float32 t = prevD / (prevD - curD);
            out.push_back(Mathematics::Lerp(prev, cur, t));
        }
        if (curIn)
            out.push_back(cur);
        prev = cur;
        prevD = curD;
        prevIn = curIn;
    }
    return out;
}

uint64 RuntimeDecalSystem::SpawnDecal(const DecalProjectionDesc& desc,
                                      const std::vector<DecalTriangle>& receiverTriangles)
{
    if (receiverTriangles.empty())
        return 0;

    // Optional overlap replacement removes older overlapping decals of the same material.
    if (desc.OverlapReplaceRadius > 0.0f)
    {
        const float32 rSq = desc.OverlapReplaceRadius * desc.OverlapReplaceRadius;
        std::erase_if(m_Decals, [&](const ActiveDecal& d) {
            return d.MaterialId == desc.MaterialId &&
                   (d.Center - desc.Center).LengthSquared() <= rSq;
        });
    }

    const Mathematics::Quaternion invRot = desc.Rotation.Conjugated();
    const float32 minNormalDot = std::cos(std::clamp(desc.MaxAngleDegrees, 1.0f, 89.9f) * (kPi / 180.0f));
    const Mathematics::Vector3 projDir = desc.Rotation.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f)).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const Mathematics::Vector3 hx = desc.HalfExtents;

    ActiveDecal decal{};
    decal.Id = m_NextId++;
    decal.MaterialId = desc.MaterialId;
    decal.Center = desc.Center;
    decal.LifetimeSeconds = desc.LifetimeSeconds;
    decal.FadeOutSeconds = std::max(0.0f, desc.FadeOutSeconds);
    decal.CurrentAlpha = Math::Clamp01(desc.Tint.a);

    for (const auto& tri : receiverTriangles)
    {
        const Mathematics::Vector3 faceN = tri.Normal.LengthSquared() > 1e-6f
                                               ? tri.Normal.Normalize()
                                               : Mathematics::Vector3::Cross(tri.V1 - tri.V0, tri.V2 - tri.V0).NormalizeOrZero();
        if (faceN.LengthSquared() <= 1e-6f)
            continue;
        // Decal projects along +Z (left-handed); keep faces turned toward the projector.
        if (Mathematics::Vector3::Dot(faceN, projDir * -1.0f) < minNormalDot)
            continue;

        // Transform triangle into decal local OBB space.
        std::vector<Mathematics::Vector3> poly = {
            invRot.Rotate(tri.V0 - desc.Center),
            invRot.Rotate(tri.V1 - desc.Center),
            invRot.Rotate(tri.V2 - desc.Center),
        };

        poly = ClipPolygonToPlane(poly, Mathematics::Vector3(1, 0, 0), -hx.x);
        poly = ClipPolygonToPlane(poly, Mathematics::Vector3(-1, 0, 0), -hx.x);
        poly = ClipPolygonToPlane(poly, Mathematics::Vector3(0, 1, 0), -hx.y);
        poly = ClipPolygonToPlane(poly, Mathematics::Vector3(0, -1, 0), -hx.y);
        poly = ClipPolygonToPlane(poly, Mathematics::Vector3(0, 0, 1), -hx.z);
        poly = ClipPolygonToPlane(poly, Mathematics::Vector3(0, 0, -1), -hx.z);

        if (poly.size() < 3)
            continue;

        const uint32 baseIdx = static_cast<uint32>(decal.Vertices.size());
        for (const auto& lp : poly)
        {
            const float32 u = (lp.x / std::max(1e-5f, hx.x)) * 0.5f + 0.5f;
            const float32 v = (lp.y / std::max(1e-5f, hx.y)) * 0.5f + 0.5f;
            const Mathematics::Vector3 wp = desc.Center + desc.Rotation.Rotate(lp) + faceN * desc.SurfaceOffset;
            decal.Vertices.push_back(DecalVertex{
                wp,
                faceN,
                Mathematics::Vector2(Math::Clamp01(u), Math::Clamp01(v)),
                decal.CurrentAlpha,
            });
        }
        for (uint32 i = 1; i + 1 < static_cast<uint32>(poly.size()); ++i)
        {
            decal.Indices.push_back(baseIdx);
            decal.Indices.push_back(baseIdx + i);
            decal.Indices.push_back(baseIdx + i + 1);
        }
    }

    if (decal.Indices.empty())
        return 0;

    // Recycle oldest decal if the pool is full.
    while (m_Decals.size() >= m_MaxDecals)
        m_Decals.erase(m_Decals.begin());

    const uint64 id = decal.Id;
    m_Decals.push_back(std::move(decal));
    return id;
}

void RuntimeDecalSystem::Update(float32 deltaSeconds)
{
    if (deltaSeconds <= 0.0f)
        return;
    for (auto& d : m_Decals)
    {
        d.AgeSeconds += deltaSeconds;
        if (d.LifetimeSeconds > 0.0f && d.FadeOutSeconds > 0.0f)
        {
            const float32 remaining = d.LifetimeSeconds - d.AgeSeconds;
            d.CurrentAlpha = Math::Clamp01(remaining / d.FadeOutSeconds);
        }
    }
    std::erase_if(m_Decals, [](const ActiveDecal& d) {
        return d.LifetimeSeconds > 0.0f && d.AgeSeconds >= d.LifetimeSeconds;
    });
}

bool RuntimeDecalSystem::RemoveDecal(uint64 decalId)
{
    const size_t before = m_Decals.size();
    std::erase_if(m_Decals, [decalId](const ActiveDecal& d) { return d.Id == decalId; });
    return m_Decals.size() != before;
}

void RuntimeDecalSystem::Clear()
{
    m_Decals.clear();
}

std::vector<DecalMeshBatch> RuntimeDecalSystem::BuildBatches() const
{
    FlatMap<uint32, size_t> matToIdx;
    std::vector<DecalMeshBatch> batches;
    for (const auto& d : m_Decals)
    {
        size_t batchIdx = 0;
        if (const size_t* found = matToIdx.Find(d.MaterialId))
        {
            batchIdx = *found;
        }
        else
        {
            batchIdx = batches.size();
            matToIdx.InsertOrAssign(d.MaterialId, batchIdx);
            DecalMeshBatch b{};
            b.MaterialId = d.MaterialId;
            batches.push_back(std::move(b));
        }

        DecalMeshBatch& batch = batches[batchIdx];
        const uint32 vOffset = static_cast<uint32>(batch.Vertices.size());
        for (const auto& v : d.Vertices)
        {
            DecalVertex outV = v;
            outV.Alpha = d.CurrentAlpha;
            batch.Vertices.push_back(outV);
        }
        for (uint32 i : d.Indices)
            batch.Indices.push_back(vOffset + i);
    }
    return batches;
}

} // namespace GameEngine::Rendering
