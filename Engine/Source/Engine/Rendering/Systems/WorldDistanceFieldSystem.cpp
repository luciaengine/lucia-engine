#include "ECSModules/Rendering/Systems/WorldDistanceFieldSystem.h"

#include "Assets/AssetManager.h"
#include "Assets/MeshGeometryUtils.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/PostProcessEffects/ShadowSettingsEffect.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"
#include "GaussianSplatting/SplatCloud.h"
#include "GaussianSplatting/SplatRegionEditor.h"
#include "Mathematics/Quaternion.h"
#include "Types/Fnv1a.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace GameEngine::Engine::Renderer
{
namespace
{

struct ExtractedTransform
{
    Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Scale{1.0f, 1.0f, 1.0f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    glm::mat3 RotMat{1.0f};
};

ExtractedTransform DecomposeTransform(const Components::WorldTransform& wt)
{
    ExtractedTransform out{};
    out.Position = {
        static_cast<float>(wt.Position.X),
        static_cast<float>(wt.Position.Y),
        static_cast<float>(wt.Position.Z)};

    const glm::mat3& m = wt.Basis.GetGLM();
    const float sx = glm::length(m[0]);
    const float sy = glm::length(m[1]);
    const float sz = glm::length(m[2]);
    out.Scale = {sx > 1e-6f ? sx : 1.0f, sy > 1e-6f ? sy : 1.0f, sz > 1e-6f ? sz : 1.0f};

    out.RotMat[0] = (sx > 1e-6f) ? (m[0] / sx) : glm::vec3(1.0f, 0.0f, 0.0f);
    out.RotMat[1] = (sy > 1e-6f) ? (m[1] / sy) : glm::vec3(0.0f, 1.0f, 0.0f);
    out.RotMat[2] = (sz > 1e-6f) ? (m[2] / sz) : glm::vec3(0.0f, 0.0f, 1.0f);
    // Preserve right-handed basis when mirrored so quat_cast remains valid.
    if (glm::determinant(out.RotMat) < 0.0f)
        out.RotMat[0] = -out.RotMat[0];
    out.Rotation = Mathematics::Quaternion(glm::normalize(glm::quat_cast(out.RotMat)));
    return out;
}

Mathematics::Vector3 TransformPoint(const ExtractedTransform& t, const Mathematics::Vector3& localPt)
{
    const glm::vec3 scaled{localPt.x * t.Scale.x, localPt.y * t.Scale.y, localPt.z * t.Scale.z};
    const glm::vec3 r = t.RotMat * scaled;
    return {t.Position.x + r.x, t.Position.y + r.y, t.Position.z + r.z};
}

bool WorldWantsDistanceField(ECS::World& world, RenderServices* services)
{
    if (services)
    {
        const auto& ws = services->GetWorldShadowSettings(world.GetWorldId());
        if (ws.DistanceFieldShadows || ws.DistanceFieldAO || ws.DistanceFieldLocalShadows)
            return true;
    }
    bool wanted = false;
    world.Query<ECS::Read<Components::ShadowSettingsEffect>>()
        .Without<ECS::Disabled>()
        .Each([&wanted](ECS::EntityHandle, const Components::ShadowSettingsEffect& fx)
        {
            if (fx.Enabled && (fx.DistanceFieldShadows || fx.DistanceFieldAO || fx.DistanceFieldLocalShadows))
                wanted = true;
        });
    return wanted;
}

std::vector<WdfPrimitiveGPU> BuildLocalSplatPrimitives(
    const GaussianSplatting::SplatCloud& cloud,
    const std::shared_ptr<const GaussianSplatting::SplatRegionTable>& regions)
{
    std::vector<WdfPrimitiveGPU> out;
    if (cloud.Empty())
        return out;

    constexpr float kVoxelSize = 0.30f;
    const GaussianSplatting::SplatCloud effectiveCloud =
        regions ? regions->BakeTransformedCloud(cloud) : cloud;
    const GaussianSplatting::SplatOccupancyGrid grid =
        GaussianSplatting::SplatOccupancyGrid::Build(effectiveCloud, kVoxelSize, 0.05f);
    const std::vector<Mathematics::AABB> boxes = grid.ExtractCollisionBoxes(48u);

    out.reserve(boxes.size());
    for (const Mathematics::AABB& b : boxes)
    {
        if (b.IsEmpty() || b.max.y <= kVoxelSize + 0.02f)
            continue;
        const float minY = std::max(b.min.y, 0.0f);
        const float height = b.max.y - minY;
        if (height <= 0.05f)
            continue;

        const float sx = std::max(b.max.x - b.min.x, 0.05f);
        const float sy = std::max(height, 0.05f);
        const float sz = std::max(b.max.z - b.min.z, 0.05f);
        const Mathematics::Vector3 center{
            0.5f * (b.min.x + b.max.x),
            0.5f * (minY + b.max.y),
            0.5f * (b.min.z + b.max.z)};
        const float maxHoriz = std::max(sx, sz);
        if (sy <= 0.45f && maxHoriz > 3.0f * sy && maxHoriz > 1.5f)
            continue;
        const float maxDim = std::max(maxHoriz, sy);
        const float minDim = std::clamp(std::min({sx, sy, sz}), 1e-4f, std::max(maxDim, 1e-4f));

        if (sy > 1.25f * maxHoriz)
        {
            const float radius = std::max(0.25f * (sx + sz), 0.05f);
            const float halfH = std::max(0.5f * sy - radius, 0.0f);
            out.push_back(MakeWdfCapsule(center, radius, halfH, Mathematics::Quaternion::Identity(), 0.25f));
        }
        else if (maxDim / minDim < 1.5f)
        {
            const float radius = std::max(0.5f * std::cbrt(sx * sy * sz), 0.05f);
            out.push_back(MakeWdfSphere(center, radius, 0.25f));
        }
        else
        {
            out.push_back(MakeWdfBox(center, {0.45f * sx, 0.45f * sy, 0.45f * sz},
                                     Mathematics::Quaternion::Identity(), 0.20f));
        }
    }
    return out;
}

WdfPrimitiveGPU TransformLocalPrimitive(const WdfPrimitiveGPU& local, const ExtractedTransform& t)
{
    uint32 typeRaw = 0u;
    std::memcpy(&typeRaw, &local.centerAndType.w, sizeof(typeRaw));
    const auto ptype = static_cast<WdfPrimitiveType>(typeRaw);
    const Mathematics::Vector3 worldCenter =
        TransformPoint(t, {local.centerAndType.x, local.centerAndType.y, local.centerAndType.z});
    const float smoothK = local.blendAndFlags.x;

    if (ptype == WdfPrimitiveType::Sphere)
    {
        const float avgScale = std::max(std::cbrt(t.Scale.x * t.Scale.y * t.Scale.z), 0.01f);
        return MakeWdfSphere(worldCenter, local.extentAndParam.x * avgScale, smoothK);
    }
    if (ptype == WdfPrimitiveType::Capsule)
    {
        const float radScale = std::max(0.5f * (t.Scale.x + t.Scale.z), 0.01f);
        const float yScale = std::max(t.Scale.y, 0.01f);
        return MakeWdfCapsule(worldCenter, local.extentAndParam.x * radScale, local.extentAndParam.y * yScale,
                              t.Rotation, smoothK);
    }
    const Mathematics::Vector3 worldHalf{
        local.extentAndParam.x * t.Scale.x,
        local.extentAndParam.y * t.Scale.y,
        local.extentAndParam.z * t.Scale.z};
    return MakeWdfBox(worldCenter, worldHalf, t.Rotation, smoothK);
}

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // WdfPrimitiveGPU is 16-byte aligned for GPU upload
#endif
struct CandidatePrimitive
{
    uint64_t EntityBits = 0u;
    float DistanceSq = 0.0f;
    WdfPrimitiveGPU Primitive{};
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

void AppendWorldPrimitives(
    ECS::World& world,
    const Mathematics::Vector3* cameraPos,
    size_t maxPrimitives,
    const auto& getLocalSplatPrims,
    const auto& tryBakeMeshSdf,
    std::vector<WdfPrimitiveGPU>& outPrimitives,
    std::vector<float>* outMeshAtlas)
{
    outPrimitives.clear();
    if (outMeshAtlas)
        outMeshAtlas->clear();
    if (maxPrimitives == 0u)
        return;

    std::vector<CandidatePrimitive> candidates;
    auto pushCandidate = [&](uint64_t entityBits, const WdfPrimitiveGPU& prim)
    {
        float distSq = 0.0f;
        if (cameraPos)
        {
            const float dx = prim.centerAndType.x - cameraPos->x;
            const float dy = prim.centerAndType.y - cameraPos->y;
            const float dz = prim.centerAndType.z - cameraPos->z;
            distSq = dx * dx + dy * dy + dz * dz;
        }
        candidates.push_back({entityBits, distSq, prim});
    };

    world.Query<ECS::Read<Components::GaussianSplatRenderer>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::GaussianSplatRenderer& splat,
                  const Components::WorldTransform& wt)
        {
            if (!splat.Visible)
                return;
            std::shared_ptr<const GaussianSplatting::SplatCloud> cloud =
                GaussianSplatExtractionSystem::GetEntityCloudOverride(world.GetWorldId(), entity.Bits());
            if (!cloud && splat.AssetPath[0] != '\0')
                cloud = GaussianSplatExtractionSystem::LoadSplatCloudFromAssetPath(splat.AssetPath);
            if (!cloud || cloud->Empty())
                return;

            const auto regions =
                GaussianSplatExtractionSystem::GetEntityRegionTable(world.GetWorldId(), entity.Bits());
            const std::vector<WdfPrimitiveGPU>& localPrims =
                getLocalSplatPrims(entity.Bits(), cloud, regions);
            const ExtractedTransform xform = DecomposeTransform(wt);
            for (const WdfPrimitiveGPU& local : localPrims)
                pushCandidate(entity.Bits(), TransformLocalPrimitive(local, xform));
        });

    world.Query<ECS::Read<Components::MeshRenderer>,
                ECS::Read<Components::LocalBounds>,
                ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::MeshRenderer& mr,
                  const Components::LocalBounds& bounds,
                  const Components::WorldTransform& wt)
        {
            // Skip Off and ShadowsOnly proxy boxes so splat SDF shapes aren't replaced by blocky cubes.
            if (mr.shadowCasting != Components::ShadowCasting::On || !bounds.CastShadows)
                return;
            const Mathematics::Vector3& lh = bounds.Box.halfExtents;
            if (!std::isfinite(lh.x) || !std::isfinite(lh.y) || !std::isfinite(lh.z) ||
                lh.x <= 1e-4f || lh.y <= 1e-4f || lh.z <= 1e-4f)
                return;

            const ExtractedTransform xform = DecomposeTransform(wt);
            const Mathematics::Vector3 worldHalf{
                std::abs(lh.x * xform.Scale.x),
                std::abs(lh.y * xform.Scale.y),
                std::abs(lh.z * xform.Scale.z)};
            // Skip large flat ground sheets/floors so they never self-shadow.
            if (worldHalf.y < 0.08f && std::max(worldHalf.x, worldHalf.z) > 10.0f)
                return;

            const Mathematics::Vector3 worldCenter = TransformPoint(xform, bounds.Box.center);
            WdfPrimitiveGPU prim{};
            if (outMeshAtlas && tryBakeMeshSdf(mr, xform, worldCenter, prim))
                pushCandidate(entity.Bits(), prim);
            else
                pushCandidate(entity.Bits(), MakeWdfBox(worldCenter, worldHalf, xform.Rotation, 0.0f));
        });

    std::sort(candidates.begin(), candidates.end(),
              [cameraPos](const CandidatePrimitive& a, const CandidatePrimitive& b)
              {
                  if (cameraPos && a.DistanceSq != b.DistanceSq)
                      return a.DistanceSq < b.DistanceSq;
                  return a.EntityBits < b.EntityBits;
              });

    const size_t count = std::min(candidates.size(), maxPrimitives);
    outPrimitives.reserve(count);
    for (size_t i = 0u; i < count; ++i)
        outPrimitives.push_back(candidates[i].Primitive);
}

} // namespace

std::vector<WdfPrimitiveGPU> WorldDistanceFieldSystem::ExtractWorldPrimitives(
    ECS::World& world,
    const Mathematics::Vector3* cameraPos,
    const size_t maxPrimitives,
    std::vector<float>* outMeshAtlas)
{
    std::vector<WdfPrimitiveGPU> scratch;
    std::vector<WdfPrimitiveGPU> result;
    AppendWorldPrimitives(
        world, cameraPos, maxPrimitives,
        [&scratch](uint64_t,
                   const std::shared_ptr<const GaussianSplatting::SplatCloud>& cloud,
                   const std::shared_ptr<const GaussianSplatting::SplatRegionTable>& regions)
            -> const std::vector<WdfPrimitiveGPU>&
        {
            scratch = BuildLocalSplatPrimitives(*cloud, regions);
            return scratch;
        },
        [](const Components::MeshRenderer&, const ExtractedTransform&, const Mathematics::Vector3&, WdfPrimitiveGPU&)
        {
            return false;
        },
        result, outMeshAtlas);
    return result;
}

void WorldDistanceFieldSystem::Update(ECS::World& world, float32)
{
    if (!m_Services)
        return;

    const uint64_t worldId = world.GetWorldId();
    if (!WorldWantsDistanceField(world, m_Services))
    {
        if (m_ManagedWorlds.Contains(worldId))
        {
            if (auto* wdf = m_Services->GetFeature<WorldDistanceFieldFeature>())
                wdf->ClearWorld(worldId);
            m_ManagedWorlds.Erase(worldId);
            m_SplatCache.Clear();
        }
        return;
    }

    std::vector<WdfPrimitiveGPU> primitives;
    std::vector<float> meshAtlas;
    FlatMap<uint64_t, uint32> brickOffsets;
    auto* assetManager = EngineCore::GetInstance().TryGetAssetManager();

    AppendWorldPrimitives(
        world, nullptr, kMaxWorldPrimitives,
        [this, worldId](uint64_t entityBits,
                        const std::shared_ptr<const GaussianSplatting::SplatCloud>& cloud,
                        const std::shared_ptr<const GaussianSplatting::SplatRegionTable>& regions)
            -> const std::vector<WdfPrimitiveGPU>&
        {
            uint64_t key = Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, worldId);
            key = Hashing::Fnv1a64Value(key, entityBits);
            CachedSplatPrimitives& entry = m_SplatCache.GetOrInsert(key);
            const auto cachedCloud = entry.Cloud.lock();
            const auto cachedRegions = entry.Regions.lock();
            if (cachedCloud.get() != cloud.get() || cachedRegions.get() != regions.get())
            {
                entry.Cloud = cloud;
                entry.Regions = regions;
                entry.LocalPrimitives = BuildLocalSplatPrimitives(*cloud, regions);
            }
            return entry.LocalPrimitives;
        },
        [this, assetManager, &meshAtlas, &brickOffsets](
            const Components::MeshRenderer& mr,
            const ExtractedTransform& xform,
            const Mathematics::Vector3& /*worldCenter*/,
            WdfPrimitiveGPU& outPrim) -> bool
        {
            if (!assetManager || mr.modelAssetGuid.IsNull())
                return false;
            const GUID modelGuid = mr.modelAssetGuid.Guid;
            const uint64_t key = Hashing::Fnv1a64Value(Hashing::Fnv1a64(&modelGuid, sizeof(GUID)), mr.meshId);
            CachedMeshSdfBrick* brick = m_MeshSdfCache.Find(key);
            if (!brick)
            {
                const auto asset = assetManager->GetAsset(modelGuid);
                const auto* model = dynamic_cast<const ModelAsset*>(asset.get());
                if (!model || mr.meshId >= model->GetMeshCount())
                    return false;
                const Mesh& mesh = model->GetMesh(mr.meshId);
                if (mesh.Indices.size() < 3u || mesh.Indices.size() > 36000u)
                    return false;
                if (m_MeshSdfCache.Size() >= kMaxMeshSdfBricks)
                    return false;
                const MeshDistanceFieldGrid grid =
                    MeshGeometryUtils::BakeMeshDistanceField(mesh, kMeshSdfResolution, 0.12f);
                if (grid.Distances.empty() || grid.DimX < 2u)
                    return false;
                CachedMeshSdfBrick created{};
                created.MinBounds = grid.MinBounds;
                created.MaxBounds = grid.MaxBounds;
                created.Resolution = grid.DimX;
                created.Distances = grid.Distances;
                brick = &m_MeshSdfCache.InsertOrAssign(key, std::move(created));
            }
            if (!brick || brick->Distances.empty())
                return false;

            uint32* existingOff = brickOffsets.Find(key);
            uint32 atlasOffset = 0u;
            if (existingOff)
            {
                atlasOffset = *existingOff;
            }
            else
            {
                if (brickOffsets.Size() >= kMaxMeshSdfBricks)
                    return false;
                atlasOffset = static_cast<uint32>(meshAtlas.size());
                meshAtlas.insert(meshAtlas.end(), brick->Distances.begin(), brick->Distances.end());
                brickOffsets.InsertOrAssign(key, atlasOffset);
            }

            const Mathematics::Vector3 localCenter = (brick->MinBounds + brick->MaxBounds) * 0.5f;
            const Mathematics::Vector3 localHalf = (brick->MaxBounds - brick->MinBounds) * 0.5f;
            const Mathematics::Vector3 worldHalf{
                std::abs(localHalf.x * xform.Scale.x),
                std::abs(localHalf.y * xform.Scale.y),
                std::abs(localHalf.z * xform.Scale.z)};
            if (worldHalf.y < 0.08f && std::max(worldHalf.x, worldHalf.z) > 10.0f)
                return false;
            const float minScale = std::clamp(
                std::min({std::abs(xform.Scale.x), std::abs(xform.Scale.y), std::abs(xform.Scale.z)}), 1e-4f, 1e6f);
            outPrim = MakeWdfMeshSdf(TransformPoint(xform, localCenter), worldHalf, xform.Rotation,
                                     atlasOffset, brick->Resolution, minScale, 0.0f);
            return true;
        },
        primitives, &meshAtlas);

    WorldDistanceFieldConfig cfg{};
    cfg.resolution = 48u;
    cfg.cascadeCount = kWdfMaxCascades;
    cfg.baseVoxelSize = 0.0f; // auto-fit to DistanceFieldShadowMaxDistance in DeclareSunShadowMask
    cfg.maxDistance = 24.0f;
    cfg.traceSunShadow = false; // traced via DeclareSunShadowMask

    auto& wdf = m_Services->EnsureFeature<WorldDistanceFieldFeature>();
    wdf.SetWorldPrimitives(worldId, std::move(primitives), cfg, std::move(meshAtlas));
    m_ManagedWorlds.Insert(worldId);
}

} // namespace GameEngine::Engine::Renderer
