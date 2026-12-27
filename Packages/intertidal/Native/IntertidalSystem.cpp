#include "IntertidalSystem.h"

#include "IntertidalCamera.h"
#include "IntertidalComponent.h"
#include "IntertidalRenderFeature.h"
#include "IntertidalRockVolume.h"

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/Name.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LightPhotometry.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SkyEnvironment.h"
#include "Components/Rendering/SkySunIlluminance.h"
#include "Components/SceneViewHidden.h"
#include "Components/SceneWind.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/Components.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Logger/Logger.h"
#include "TerrainECS/SurfaceHeightQuery.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace GameEngine::Intertidal
{
namespace
{

constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;
constexpr std::size_t kMaxMeshTrisPerObject = 512u;
constexpr std::size_t kMaxSceneMeshTris = 2048u;

struct StirKey
{
    std::uint64_t WorldId = 0u;
    std::uint64_t EntityKey = 0u;
    bool operator==(const StirKey& o) const noexcept
    {
        return WorldId == o.WorldId && EntityKey == o.EntityKey;
    }
};

struct StirKeyHash
{
    std::size_t operator()(const StirKey& k) const noexcept
    {
        return std::hash<std::uint64_t>{}(k.WorldId * 0x9E3779B97F4A7C15ULL ^ k.EntityKey);
    }
};

std::mutex g_InteractiveStirMutex;
std::unordered_map<StirKey, IntertidalStirCommand, StirKeyHash> g_InteractiveStirs;

bool IsBuiltInPrimitiveGuid(const GUID& guid) noexcept
{
    if (guid.IsNull())
        return false;
    return guid == Engine::Renderer::PrimitiveGenerator::CubeGuid() ||
           guid == Engine::Renderer::PrimitiveGenerator::SphereGuid() ||
           guid == Engine::Renderer::PrimitiveGenerator::CapsuleGuid();
}

bool TryExtractCustomMeshTriangles(const Components::MeshRenderer& mr,
                                   const Mathematics::Vector3& obsPos,
                                   const Mathematics::Quaternion& obsRot,
                                   const Mathematics::Vector3& obsScale,
                                   const Mathematics::Vector3& waterPos,
                                   const Mathematics::Quaternion& invWaterRot,
                                   float waterScale,
                                   std::size_t maxRemainingTris,
                                   IntertidalSceneMeshRange& outRange,
                                   std::vector<IntertidalSceneTriangle>& outTris)
{
    if (maxRemainingTris == 0u)
        return false;
    const GUID meshGuid = mr.modelAssetGuid.ToGuid();
    if (meshGuid.IsNull() || IsBuiltInPrimitiveGuid(meshGuid))
        return false;

    AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager();
    if (!assets)
        return false;
    auto asset = assets->GetAsset(meshGuid);
    const auto* model = dynamic_cast<const ModelAsset*>(asset.get());
    if (!model || mr.meshId >= model->GetMeshCount())
        return false;

    const Mesh& mesh = model->GetMesh(mr.meshId);
    if (mesh.PrimitiveTopology != MeshPrimitiveTopology::Triangles ||
        mesh.Vertices.empty() || mesh.Indices.size() < 3u)
    {
        return false;
    }

    auto toIntertidal = [&](const float p[3]) -> Mathematics::Vector3 {
        const Mathematics::Vector3 localScaled{p[0] * obsScale.x, p[1] * obsScale.y, p[2] * obsScale.z};
        const Mathematics::Vector3 rotated = obsRot.Rotate(localScaled);
        const Mathematics::Vector3 worldRel{
            obsPos.x + rotated.x - waterPos.x,
            obsPos.y + rotated.y - waterPos.y,
            obsPos.z + rotated.z - waterPos.z,
        };
        const Mathematics::Vector3 waterLocal = invWaterRot.Rotate(worldRel);
        return {
            kIntertidalSceneCenter.x + waterLocal.x / waterScale,
            kIntertidalSceneCenter.y + waterLocal.z / waterScale,
            kIntertidalSceneCenter.z + waterLocal.y / waterScale,
        };
    };

    std::vector<IntertidalSceneTriangle> candidateTris;
    const std::size_t totalTris = mesh.Indices.size() / 3u;
    candidateTris.reserve(std::min(totalTris, kMaxMeshTrisPerObject));

    for (std::size_t t = 0u; t < totalTris; ++t)
    {
        const std::uint32_t i0 = mesh.Indices[t * 3u + 0u];
        const std::uint32_t i1 = mesh.Indices[t * 3u + 1u];
        const std::uint32_t i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Vertices.size() || i1 >= mesh.Vertices.size() || i2 >= mesh.Vertices.size())
            continue;
        const auto v0 = toIntertidal(mesh.Vertices[i0].Position);
        const auto v1 = toIntertidal(mesh.Vertices[i1].Position);
        const auto v2 = toIntertidal(mesh.Vertices[i2].Position);

        const float minX = std::min({v0.x, v1.x, v2.x});
        const float maxX = std::max({v0.x, v1.x, v2.x});
        const float minY = std::min({v0.y, v1.y, v2.y});
        const float maxY = std::max({v0.y, v1.y, v2.y});
        const float minZ = std::min({v0.z, v1.z, v2.z});
        const float maxZ = std::max({v0.z, v1.z, v2.z});

        // Clip against the 3D rock SDF volume [-0.92, 2.92] x [-0.30, 3.30] x [0.0, 0.96].
        if (maxX < -0.92f || minX > 2.92f ||
            maxY < -0.30f || minY > 3.30f ||
            maxZ < 0.0f || minZ > 0.96f)
        {
            continue;
        }
        IntertidalSceneTriangle tri{};
        tri.V0 = {v0.x, v0.y, v0.z, 0.0f};
        tri.V1 = {v1.x, v1.y, v1.z, 0.0f};
        tri.V2 = {v2.x, v2.y, v2.z, 0.0f};
        candidateTris.push_back(tri);
    }

    if (candidateTris.empty())
        return false;

    const std::size_t budget = std::min(kMaxMeshTrisPerObject, maxRemainingTris);
    const std::size_t startIdx = outTris.size();
    Mathematics::Vector3 aabbMin{1e9f, 1e9f, 1e9f};
    Mathematics::Vector3 aabbMax{-1e9f, -1e9f, -1e9f};

    auto pushTri = [&](const IntertidalSceneTriangle& tri) {
        for (const auto* v : {&tri.V0, &tri.V1, &tri.V2})
        {
            aabbMin.x = std::min(aabbMin.x, (*v)[0]);
            aabbMin.y = std::min(aabbMin.y, (*v)[1]);
            aabbMin.z = std::min(aabbMin.z, (*v)[2]);
            aabbMax.x = std::max(aabbMax.x, (*v)[0]);
            aabbMax.y = std::max(aabbMax.y, (*v)[1]);
            aabbMax.z = std::max(aabbMax.z, (*v)[2]);
        }
        outTris.push_back(tri);
    };

    if (candidateTris.size() <= budget)
    {
        for (const auto& tri : candidateTris)
            pushTri(tri);
    }
    else
    {
        const double step = static_cast<double>(candidateTris.size()) / static_cast<double>(budget);
        for (std::size_t i = 0u; i < budget; ++i)
        {
            const std::size_t idx = std::min(
                candidateTris.size() - 1u, static_cast<std::size_t>(std::floor(static_cast<double>(i) * step)));
            pushTri(candidateTris[idx]);
        }
    }

    const std::size_t count = outTris.size() - startIdx;
    outRange.AabbMinStart = {aabbMin.x, aabbMin.y, aabbMin.z, static_cast<float>(startIdx)};
    outRange.AabbMaxCount = {aabbMax.x, aabbMax.y, aabbMax.z, static_cast<float>(count)};
    return count > 0u;
}

void HashBytes(std::uint64_t& h, const void* data, std::size_t bytes) noexcept
{
    const auto* p = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0; i < bytes; ++i)
    {
        h ^= static_cast<std::uint64_t>(p[i]);
        h *= kFnvPrime;
    }
}

void HashFloat(std::uint64_t& h, float v) noexcept
{
    // Quantize to 0.1 mm so tiny floating-point noise never triggers needless rebakes.
    const auto q = static_cast<std::int64_t>(std::llround(static_cast<double>(v) * 10000.0));
    HashBytes(h, &q, sizeof(q));
}

bool ContainsCaseInsensitive(std::string_view haystack, std::string_view needle) noexcept
{
    if (needle.empty() || haystack.size() < needle.size())
        return false;
    for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i)
    {
        bool match = true;
        for (std::size_t j = 0; j < needle.size(); ++j)
        {
            const auto a = static_cast<unsigned char>(haystack[i + j]);
            const auto b = static_cast<unsigned char>(needle[j]);
            if (std::tolower(a) != std::tolower(b))
            {
                match = false;
                break;
            }
        }
        if (match)
            return true;
    }
    return false;
}

float InferObstacleShape(const ECS::World& world,
                         ECS::EntityHandle entity,
                         const Components::MeshRenderer& mr) noexcept
{
    const GUID meshGuid = mr.modelAssetGuid.ToGuid();
    if (!meshGuid.IsNull())
    {
        if (meshGuid == Engine::Renderer::PrimitiveGenerator::SphereGuid())
            return 1.0f; // ellipsoid
        if (meshGuid == Engine::Renderer::PrimitiveGenerator::CapsuleGuid())
            return 3.0f; // vertical capsule
        if (meshGuid == Engine::Renderer::PrimitiveGenerator::CubeGuid())
            return 0.0f; // rounded OBB
    }

    const auto* name = world.GetComponent<Components::Name>(entity);
    if (!name)
        return 0.0f;
    const std::string_view sv = name->View();
    if (ContainsCaseInsensitive(sv, "sphere") || ContainsCaseInsensitive(sv, "boulder") ||
        ContainsCaseInsensitive(sv, "rock") || ContainsCaseInsensitive(sv, "stack"))
    {
        return 1.0f; // ellipsoid
    }
    if (ContainsCaseInsensitive(sv, "capsule"))
        return 3.0f; // vertical capsule
    if (ContainsCaseInsensitive(sv, "cylinder") || ContainsCaseInsensitive(sv, "pillar") ||
        ContainsCaseInsensitive(sv, "piling") || ContainsCaseInsensitive(sv, "post"))
    {
        return 2.0f; // vertical cylinder
    }
    return 0.0f; // rounded OBB
}

void ResolveWorldPose(const ECS::World& world,
                      ECS::EntityHandle entity,
                      const Components::Transform& localXf,
                      Mathematics::Vector3& outPos,
                      Mathematics::Quaternion& outRot,
                      Mathematics::Vector3& outScale) noexcept
{
    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
        worldXf && worldXf->HoldsPose(true))
    {
        outPos = {
            static_cast<float>(worldXf->Position.X),
            static_cast<float>(worldXf->Position.Y),
            static_cast<float>(worldXf->Position.Z),
        };
        const glm::mat3& m = worldXf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        outScale = {
            sx > 1e-6f ? sx : 1.0f,
            sy > 1e-6f ? sy : 1.0f,
            sz > 1e-6f ? sz : 1.0f,
        };
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
        {
            const glm::mat3 rotMat(m[0] / sx, m[1] / sy, m[2] / sz);
            const glm::quat q = glm::normalize(glm::quat_cast(rotMat));
            outRot = Mathematics::Quaternion(q);
        }
        else
        {
            outRot = localXf.GetRotation().Normalized();
        }
        return;
    }

    outPos = {
        static_cast<float>(localXf.Position.X),
        static_cast<float>(localXf.Position.Y),
        static_cast<float>(localXf.Position.Z),
    };
    outRot = localXf.GetRotation().Normalized();
    outScale = localXf.GetScale();
}

void ApplySceneWind(ECS::World& world, IntertidalSettings& settings)
{
    float windSpeed = 8.0f;
    bool found = false;
    world.Query<ECS::Read<Components::SceneWind>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::SceneWind& wind) {
            if (found)
                return;
            if (!ECS::Entity(&world, entity).IsEnabled<Components::SceneWind>())
                return;
            windSpeed = std::max(0.0f, wind.Speed);
            found = true;
        });

    const float windFactor = std::clamp(windSpeed / 8.0f, 0.15f, 2.0f);
    settings.MotionWaves *= windFactor;
    settings.SprayAmount *= std::clamp(0.5f + 0.5f * windFactor, 0.25f, 2.0f);
}

} // namespace

void SetInteractiveStir(std::uint64_t worldId,
                        std::uint64_t entityKey,
                        const IntertidalStirCommand& stir)
{
    std::lock_guard<std::mutex> lock(g_InteractiveStirMutex);
    g_InteractiveStirs[{worldId, entityKey}] = stir;
}

void ClearInteractiveStir(std::uint64_t worldId,
                          std::uint64_t entityKey)
{
    std::lock_guard<std::mutex> lock(g_InteractiveStirMutex);
    g_InteractiveStirs.erase({worldId, entityKey});
}

bool ComputeMovingObstacleStir(
    const std::unordered_map<std::uint64_t, Mathematics::Vector3>& prevPositions,
    const std::vector<std::pair<std::uint64_t, IntertidalSceneObstacle>>& currentObstacles,
    float dtSeconds,
    IntertidalStirCommand& outStir)
{
    const float dt = std::clamp(dtSeconds, 1.0f / 240.0f, 0.1f);
    float bestScore = 0.0f;
    bool found = false;

    for (const auto& [key, ob] : currentObstacles)
    {
        const auto it = prevPositions.find(key);
        if (it == prevPositions.end())
            continue;
        const float cx = ob.CenterShape[0];
        const float cy = ob.CenterShape[1];
        const float cz = ob.CenterShape[2];
        const float heX = ob.HalfExtentsRadius[0];
        const float heY = ob.HalfExtentsRadius[1];
        const float heZ = ob.HalfExtentsRadius[2];
        if (cz - heZ > 0.55f || cz + heZ < 0.0f)
            continue;

        const Mathematics::Vector3 vel{
            (cx - it->second.x) / dt,
            (cy - it->second.y) / dt,
            (cz - it->second.z) / dt,
        };
        const float speed = std::sqrt(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
        if (speed < 0.04f || speed > 12.0f)
            continue;

        const float radius = std::clamp(std::max(heX, heY) * 0.95f, 0.07f, 0.35f);
        const float score = speed * radius;
        if (score > bestScore)
        {
            bestScore = score;
            const float clampedSpeed = std::min(speed, 3.0f);
            const float scale = clampedSpeed / speed;
            outStir.PositionZUp = {cx, cy, std::clamp(cz, 0.18f, 0.40f)};
            outStir.VelocityZUp = {vel.x * scale, vel.y * scale, vel.z * scale * 0.5f};
            outStir.Radius = radius;
            outStir.Strength = std::clamp(speed * 0.35f, 0.0f, 0.85f);
            outStir.TtlSeconds = 0.0f;
            found = true;
        }
    }
    return found;
}

IntertidalSceneSdfInput BuildSceneSdfInput(ECS::World& world,
                                           const Rendering::MeshGPURegistry* meshRegistry,
                                           ECS::EntityHandle waterEntity,
                                           const Components::Transform& waterXf,
                                           const Components::IntertidalWater& comp)
{
    IntertidalSceneSdfInput out{};
    out.SeabedZ = std::clamp(kSeaLevelMeters - std::max(0.02f, comp.SeabedDepth), 0.01f, kSeaLevelMeters - 0.02f);
    out.ObstaclePadding = std::clamp(comp.ObstaclePadding, -0.05f, 0.25f);

    Mathematics::Vector3 waterPos{};
    Mathematics::Quaternion waterRot = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 waterScaleVec{1.0f, 1.0f, 1.0f};
    ResolveWorldPose(world, waterEntity, waterXf, waterPos, waterRot, waterScaleVec);
    const Mathematics::Quaternion invWaterRot = waterRot.Conjugated();
    const float waterScale = std::max(
        0.01f, (std::abs(waterScaleVec.x) + std::abs(waterScaleVec.y) + std::abs(waterScaleVec.z)) / 3.0f);

    const Mathematics::WorldPosition waterWp{waterPos.x, waterPos.y, waterPos.z};
    // Optional terrain heightfield sampling over [0, 2.076] x [0, 1.74].
    const auto terrainQuery = TerrainECS::ResolveSurfaceHeightQuery(world, waterWp);
    if (terrainQuery.IsValid() && !terrainQuery.IsSpherical())
    {
        bool anyHit = false;
        constexpr std::uint32_t kG = IntertidalSceneSdfInput::kTerrainGrid;
        for (std::uint32_t iy = 0; iy < kG; ++iy)
        {
            const float localZ = (static_cast<float>(iy) / static_cast<float>(kG - 1u)) * kDomainSizeMeters[1] -
                                 kIntertidalSceneCenter.y;
            for (std::uint32_t ix = 0; ix < kG; ++ix)
            {
                const float localX = (static_cast<float>(ix) / static_cast<float>(kG - 1u)) * kDomainSizeMeters[0] -
                                     kIntertidalSceneCenter.x;
                const Mathematics::Vector3 offsetW = waterRot.Rotate({localX * waterScale, 0.0f, localZ * waterScale});
                const Mathematics::WorldPosition sampleWp{
                    waterWp.X + offsetW.x,
                    waterWp.Y + offsetW.y,
                    waterWp.Z + offsetW.z,
                };
                TerrainECS::SurfaceHeightSample sample{};
                if (terrainQuery.SampleHeight(sampleWp, TerrainECS::SurfaceHeightPolicy::AcceptCoarse, sample))
                {
                    out.TerrainHeightsZ[iy * kG + ix] =
                        kIntertidalSceneCenter.z + (sample.Height - waterPos.y) / waterScale;
                    anyHit = true;
                }
                else
                {
                    out.TerrainHeightsZ[iy * kG + ix] = out.SeabedZ;
                }
            }
        }
        out.HasTerrainHeights = anyHit;
    }

    struct ObstacleCandidate
    {
        std::uint64_t EntityKey = 0u;
        float DistSq = 0.0f;
        IntertidalSceneObstacle Obstacle{};
        bool IsCustomMesh = false;
        Components::MeshRenderer MeshRef{};
        Mathematics::Vector3 ObsPos{};
        Mathematics::Quaternion ObsRot{};
        Mathematics::Vector3 ObsScale{1.0f, 1.0f, 1.0f};
    };
    std::vector<ObstacleCandidate> candidates;
    const std::uint64_t waterKey = waterEntity.Bits();

    world.Query<ECS::Read<Components::Transform>, ECS::Read<Components::MeshRenderer>>()
        .Without<ECS::Disabled, ECS::DisabledInHierarchy>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::Transform& xf,
                  const Components::MeshRenderer& mr) {
            if (entity.Bits() == waterKey)
                return;
            if (world.HasComponent<Components::SceneViewHidden>(entity))
                return;
            if (!ECS::Entity(&world, entity).IsEnabled<Components::MeshRenderer>())
                return;

            Mathematics::BoundingBox localBounds{};
            if (const auto* lb = world.GetComponent<Components::LocalBounds>(entity))
            {
                localBounds = lb->Box;
            }
            else if (meshRegistry && mr.meshGpuHandleId != 0u)
            {
                if (const auto* entry = meshRegistry->Find(Rendering::MeshGPUHandle{mr.meshGpuHandleId}))
                    localBounds = entry->bounds;
                else
                    return;
            }
            else
            {
                return;
            }

            Mathematics::Vector3 obsPos{};
            Mathematics::Quaternion obsRot = Mathematics::Quaternion::Identity();
            Mathematics::Vector3 obsScale{1.0f, 1.0f, 1.0f};
            ResolveWorldPose(world, entity, xf, obsPos, obsRot, obsScale);

            const Mathematics::Vector3 scaledLocalCenter{
                localBounds.center.x * obsScale.x,
                localBounds.center.y * obsScale.y,
                localBounds.center.z * obsScale.z,
            };
            const Mathematics::Vector3 rotOffset = obsRot.Rotate(scaledLocalCenter);
            const Mathematics::Vector3 obsCenterW{
                obsPos.x + rotOffset.x,
                obsPos.y + rotOffset.y,
                obsPos.z + rotOffset.z,
            };

            const float rawHeX_W = std::abs(localBounds.halfExtents.x * obsScale.x);
            const float rawHeY_W = std::abs(localBounds.halfExtents.y * obsScale.y);
            const float rawHeZ_W = std::abs(localBounds.halfExtents.z * obsScale.z);

            const Mathematics::Vector3 rotX = obsRot.Rotate({1.0f, 0.0f, 0.0f});
            const Mathematics::Vector3 rotY = obsRot.Rotate({0.0f, 1.0f, 0.0f});
            const Mathematics::Vector3 rotZ = obsRot.Rotate({0.0f, 0.0f, 1.0f});

            // Skip thin horizontal planes near or below sea level (such as a surrounding ocean backdrop plane).
            const float worldRawHalfY = std::abs(rotX.y) * rawHeX_W + std::abs(rotY.y) * rawHeY_W + std::abs(rotZ.y) * rawHeZ_W;
            if (worldRawHalfY * 2.0f < 0.08f * waterScale && obsCenterW.y <= waterPos.y + 0.35f * waterScale)
                return;
            // Skip giant horizontal floor/ocean slabs that span wider than the entire simulation box.
            if (rawHeX_W / waterScale > kDomainSizeMeters[0] && rawHeZ_W / waterScale > kDomainSizeMeters[1] &&
                worldRawHalfY * 2.0f < 0.30f * waterScale)
            {
                return;
            }

            const float heX_W = std::max(0.01f, rawHeX_W);
            const float heY_W = std::max(0.01f, rawHeY_W);
            const float heZ_W = std::max(0.01f, rawHeZ_W);

            const Mathematics::Vector3 localCenterW = invWaterRot.Rotate({
                obsCenterW.x - waterPos.x,
                obsCenterW.y - waterPos.y,
                obsCenterW.z - waterPos.z,
            });
            const Mathematics::Vector3 centerI{
                kIntertidalSceneCenter.x + localCenterW.x / waterScale,
                kIntertidalSceneCenter.y + localCenterW.z / waterScale,
                kIntertidalSceneCenter.z + localCenterW.y / waterScale,
            };

            const float heX_I = heX_W / waterScale;
            const float heY_I = heZ_W / waterScale;
            const float heZ_I = heY_W / waterScale;
            const float maxR = std::max({heX_I, heY_I, heZ_I});

            // Broad-phase check against the rock/SDF box with a generous margin before capping at 64.
            if (centerI.x + maxR < -1.42f || centerI.x - maxR > 3.42f ||
                centerI.y + maxR < -0.80f || centerI.y - maxR > 3.80f ||
                centerI.z + maxR < -0.50f || centerI.z - maxR > 1.46f)
            {
                return;
            }

            const Mathematics::Vector3 axisX_I =
                IntertidalCamera::FromLuciaYUp(invWaterRot.Rotate(rotX)).NormalizeOr({1.0f, 0.0f, 0.0f});
            const Mathematics::Vector3 axisY_I =
                IntertidalCamera::FromLuciaYUp(invWaterRot.Rotate(rotZ)).NormalizeOr({0.0f, 1.0f, 0.0f});
            const Mathematics::Vector3 axisZ_I =
                IntertidalCamera::FromLuciaYUp(invWaterRot.Rotate(rotY)).NormalizeOr({0.0f, 0.0f, 1.0f});

            const float shape = InferObstacleShape(world, entity, mr);
            const float bevel = (shape < 0.5f) ? std::min(0.03f, std::min({heX_I, heY_I, heZ_I}) * 0.08f) : 0.0f;

            IntertidalSceneObstacle ob{};
            ob.CenterShape = {centerI.x, centerI.y, centerI.z, shape};
            ob.HalfExtentsRadius = {heX_I, heY_I, heZ_I, bevel};
            ob.AxisX = {axisX_I.x, axisX_I.y, axisX_I.z, 0.0f};
            ob.AxisY = {axisY_I.x, axisY_I.y, axisY_I.z, 0.0f};
            ob.AxisZ = {axisZ_I.x, axisZ_I.y, axisZ_I.z, 0.0f};

            const float dx = centerI.x - kIntertidalSceneCenter.x;
            const float dy = centerI.y - kIntertidalSceneCenter.y;
            const float dz = centerI.z - kIntertidalSceneCenter.z;
            const bool isCustom =
                !mr.modelAssetGuid.ToGuid().IsNull() && !IsBuiltInPrimitiveGuid(mr.modelAssetGuid.ToGuid());
            candidates.push_back({
                entity.Bits(),
                dx * dx + dy * dy + dz * dz,
                ob,
                isCustom,
                mr,
                obsPos,
                obsRot,
                obsScale,
            });
        });

    constexpr std::size_t kMaxObstacles = 64u;
    if (candidates.size() > kMaxObstacles)
    {
        std::partial_sort(candidates.begin(),
                          candidates.begin() + kMaxObstacles,
                          candidates.end(),
                          [](const ObstacleCandidate& a, const ObstacleCandidate& b) {
                              if (a.DistSq != b.DistSq)
                                  return a.DistSq < b.DistSq;
                              return a.EntityKey < b.EntityKey;
                          });
        candidates.resize(kMaxObstacles);
    }
    // Keep obstacle order independent of ECS archetype iteration order so ContentHash never churns.
    std::sort(candidates.begin(), candidates.end(),
              [](const ObstacleCandidate& a, const ObstacleCandidate& b) {
                  return a.EntityKey < b.EntityKey;
              });

    out.Obstacles.reserve(candidates.size());
    out.ObstacleEntityKeys.reserve(candidates.size());
    for (const auto& c : candidates)
    {
        if (c.IsCustomMesh)
        {
            IntertidalSceneMeshRange range{};
            const std::size_t remaining =
                (out.Triangles.size() < kMaxSceneMeshTris) ? (kMaxSceneMeshTris - out.Triangles.size()) : 0u;
            if (TryExtractCustomMeshTriangles(
                    c.MeshRef, c.ObsPos, c.ObsRot, c.ObsScale,
                    waterPos, invWaterRot, waterScale, remaining, range, out.Triangles))
            {
                out.MeshRanges.push_back(range);
                continue;
            }
        }
        out.ObstacleEntityKeys.push_back(c.EntityKey);
        out.Obstacles.push_back(c.Obstacle);
    }

    std::uint64_t h = kFnvOffset;
    HashFloat(h, out.SeabedZ);
    HashFloat(h, out.ObstaclePadding);
    const std::uint8_t hasTerr = out.HasTerrainHeights ? 1u : 0u;
    HashBytes(h, &hasTerr, sizeof(hasTerr));
    if (out.HasTerrainHeights)
    {
        for (float z : out.TerrainHeightsZ)
            HashFloat(h, z);
    }
    const std::uint32_t obsCount = static_cast<std::uint32_t>(out.Obstacles.size());
    HashBytes(h, &obsCount, sizeof(obsCount));
    for (const auto& ob : out.Obstacles)
    {
        for (float v : ob.CenterShape) HashFloat(h, v);
        for (float v : ob.HalfExtentsRadius) HashFloat(h, v);
        for (float v : ob.AxisX) HashFloat(h, v);
        for (float v : ob.AxisY) HashFloat(h, v);
        for (float v : ob.AxisZ) HashFloat(h, v);
    }
    const std::uint32_t meshCount = static_cast<std::uint32_t>(out.MeshRanges.size());
    HashBytes(h, &meshCount, sizeof(meshCount));
    for (const auto& mr : out.MeshRanges)
    {
        for (float v : mr.AabbMinStart) HashFloat(h, v);
        for (float v : mr.AabbMaxCount) HashFloat(h, v);
    }
    const std::uint32_t triCount = static_cast<std::uint32_t>(out.Triangles.size());
    HashBytes(h, &triCount, sizeof(triCount));
    for (const auto& tri : out.Triangles)
    {
        for (float v : tri.V0) HashFloat(h, v);
        for (float v : tri.V1) HashFloat(h, v);
        for (float v : tri.V2) HashFloat(h, v);
    }
    out.ContentHash = h;
    return out;
}

void SampleSceneLighting(ECS::World& world,
                         const Components::Transform& waterXf,
                         IntertidalSettings& settings)
{
    const Mathematics::Quaternion invWaterRot = waterXf.GetRotation().Normalized().Conjugated();

    const ECS::EntityHandle skyEntity = Components::SkySunIlluminance::RenderedSky(world);
    const Components::SkyEnvironment* sky = nullptr;
    if (skyEntity.IsValid() && world.IsValid(skyEntity) &&
        !world.HasComponent<ECS::Disabled>(skyEntity) &&
        ECS::Entity(&world, skyEntity).IsEnabled<Components::SkyEnvironment>())
    {
        sky = world.GetComponent<Components::SkyEnvironment>(skyEntity);
    }

    ECS::EntityHandle sunEntity{};
    if (sky)
        sunEntity = Components::SkySunIlluminance::ResolvedSunLight(world, *sky);

    if (!sunEntity.IsValid())
    {
        float bestIntensity = -1.0f;
        world.Query<ECS::Read<Components::Light>, ECS::Read<Components::Transform>>()
            .Without<ECS::Disabled>()
            .Each([&](ECS::EntityHandle entity,
                      const Components::Light& light,
                      const Components::Transform& /*xf*/) {
                if (light.Type != Components::LightType::Directional || !light.CastsLight ||
                    light.Intensity <= 0.0f ||
                    !ECS::Entity(&world, entity).IsEnabled<Components::Light>())
                {
                    return;
                }
                float rgb[3]{};
                float resolved = 0.0f;
                Components::ResolveLightColorIntensity(light, rgb, resolved);
                const float lum =
                    resolved * (0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2]);
                if (lum > bestIntensity)
                {
                    bestIntensity = lum;
                    sunEntity = entity;
                }
            });
    }

    if (sunEntity.IsValid() && world.IsValid(sunEntity) &&
        !world.HasComponent<ECS::Disabled>(sunEntity) &&
        ECS::Entity(&world, sunEntity).IsEnabled<Components::Light>())
    {
        const auto* light = world.GetComponent<Components::Light>(sunEntity);
        const auto* lightXf = world.GetComponent<Components::Transform>(sunEntity);
        const auto* worldXf = world.GetComponent<Components::WorldTransform>(sunEntity);
        if (light && lightXf && light->CastsLight)
        {
            Mathematics::Vector3 forwardW{0.0f, 0.0f, 1.0f};
            if (worldXf && worldXf->HoldsPose(true))
                forwardW = {worldXf->Basis[2][0], worldXf->Basis[2][1], worldXf->Basis[2][2]};
            else
                forwardW = lightXf->GetRotation().Normalized().Rotate({0.0f, 0.0f, 1.0f});

            const Mathematics::Vector3 toSunW =
                Mathematics::Vector3{-forwardW.x, -forwardW.y, -forwardW.z}.NormalizeOr(
                    {0.0f, 0.78f, -0.625f});
            settings.SceneSunDirectionZUp =
                IntertidalCamera::FromLuciaYUp(invWaterRot.Rotate(toSunW)).NormalizeOr(
                    {0.0f, 0.625f, 0.780f});

            float color[3]{1.0f, 1.0f, 1.0f};
            float intensity = 0.0f;
            Components::ResolveLightColorIntensity(*light, color, intensity);
            const float peak = std::max({color[0], color[1], color[2], 1e-4f});
            settings.SceneSunTint = {color[0] / peak, color[1] / peak, color[2] / peak};

            // ResolveLightColorIntensity already converts Lux into unitless radiance (1/203).
            const float kReferenceSunUnitless =
                Components::LightIntensityToUnitless(70000.0f, Components::LightUnit::Lux);
            const float rawScale = (light->IntensityUnit == Components::LightUnit::Lux)
                                       ? (intensity / std::max(kReferenceSunUnitless, 1e-4f))
                                       : intensity;
            settings.SceneSunScale = std::clamp(rawScale * peak, 0.0f, 3.0f);
        }
        else
        {
            settings.SceneSunScale = 0.0f;
        }
    }
    else
    {
        settings.SceneSunScale = 0.0f;
    }

    if (sky)
    {
        settings.SceneSkyScale = std::clamp(sky->IblIntensity, 0.0f, 2.5f);
        if (sky->Mode == Components::SkyMode::Gradient)
        {
            const float r = (0.45f * sky->GradientSkyTopColor.r + 0.55f * sky->GradientSkyHorizonColor.r) *
                            sky->AmbientTintSky.r;
            const float g = (0.45f * sky->GradientSkyTopColor.g + 0.55f * sky->GradientSkyHorizonColor.g) *
                            sky->AmbientTintSky.g;
            const float b = (0.45f * sky->GradientSkyTopColor.b + 0.55f * sky->GradientSkyHorizonColor.b) *
                            sky->AmbientTintSky.b;
            const float mean = (r + g + b) / 3.0f;
            if (mean > 1e-4f)
            {
                settings.SceneSkyTint = {
                    std::clamp(r / mean, 0.25f, 2.0f),
                    std::clamp(g / mean, 0.25f, 2.0f),
                    std::clamp(b / mean, 0.25f, 2.0f),
                };
            }
            else
            {
                settings.SceneSkyTint = {1.0f, 1.0f, 1.0f};
            }
        }
        else
        {
            settings.SceneSkyTint = {
                std::max(0.0f, sky->AmbientTintSky.r),
                std::max(0.0f, sky->AmbientTintSky.g),
                std::max(0.0f, sky->AmbientTintSky.b),
            };
        }
    }
    else
    {
        settings.SceneSkyTint = {1.0f, 1.0f, 1.0f};
        settings.SceneSkyScale = 1.0f;
    }
}

IntertidalSystem::IntertidalSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

IntertidalSystem::~IntertidalSystem()
{
    ClearAll();
}

void IntertidalSystem::ClearAll()
{
    if (m_RenderServices)
    {
        if (auto* feature = m_RenderServices->GetFeature<IntertidalRenderFeature>())
            feature->ClearAllEntities();
    }
    m_Entities.clear();
}

void IntertidalSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_RenderServices)
        return;

    std::unordered_set<std::uint64_t> seen;
    std::vector<IntertidalSceneEntity> active;

    world.Query<ECS::Read<Components::Transform>, ECS::Read<Components::IntertidalWater>>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::Transform& transform,
                  const Components::IntertidalWater& comp) {
            if (!comp.Enabled || !comp.RenderInSceneView)
                return;

            const std::uint64_t key = entity.Bits();
            seen.insert(key);

            auto& slot = m_Entities[key];
            if (!slot.Session)
            {
                slot.Session = std::make_shared<IntertidalSession>();
                slot.SessionMutex = std::make_shared<std::mutex>();
            }
            if (slot.InitFailed)
                return;

            IntertidalSceneSdfInput sdfInput{};
            if (comp.Mode == IntertidalMode::SceneIntersection)
            {
                sdfInput = BuildSceneSdfInput(
                    world, &m_RenderServices->GetMeshGPURegistry(), entity, transform, comp);
            }

            {
                std::lock_guard<std::mutex> lock(*slot.SessionMutex);
                if (!slot.Session->IsReady())
                {
                    slot.Session->SetMode(comp.Mode);
                    slot.Session->SetIntersectionLook(comp.BoundaryFeather, comp.IncludeFoamOnObstacles);
                    if (comp.Mode == IntertidalMode::SceneIntersection)
                        slot.Session->UpdateSceneObstacles(sdfInput);

                    std::string err;
                    if (!slot.Session->Initialize(comp.Quality, comp.Solver, {}, &err))
                    {
                        slot.InitFailed = true;
                        Logger::Log::Warning("[Intertidal] Scene entity init failed: {}", err);
                        return;
                    }
                    slot.Session->Warmup(kWarmupSeconds);
                    if (comp.Mode == IntertidalMode::SceneIntersection)
                    {
                        Logger::Log::Info(
                            "[Intertidal] SceneIntersection initialized: obstacles={} seabedZ={:.3f} hasTerrain={}",
                            sdfInput.Obstacles.size(), sdfInput.SeabedZ, sdfInput.HasTerrainHeights);
                    }
                    slot.SeenStepNonce = comp.StepRequestNonce;
                    slot.SeenRestartNonce = comp.RestartRequestNonce;
                }

                std::string changeErr;
                if (slot.Session->Mode() != comp.Mode)
                {
                    if (comp.Mode == IntertidalMode::SceneIntersection)
                        slot.Session->UpdateSceneObstacles(sdfInput);
                    slot.Session->SetMode(comp.Mode, &changeErr);
                }
                if (slot.Session->Quality() != comp.Quality)
                    slot.Session->SetQuality(comp.Quality, &changeErr);
                if (slot.Session->Solver() != comp.Solver)
                    slot.Session->SetSolver(comp.Solver, &changeErr);

                slot.Session->SetIntersectionLook(comp.BoundaryFeather, comp.IncludeFoamOnObstacles);
                if (comp.Mode == IntertidalMode::SceneIntersection)
                    slot.Session->UpdateSceneObstacles(sdfInput, &changeErr);

                Mathematics::Vector3 waterWorldPos{};
                Mathematics::Quaternion waterWorldRot = Mathematics::Quaternion::Identity();
                Mathematics::Vector3 waterWorldScale{1.0f, 1.0f, 1.0f};
                ResolveWorldPose(world, entity, transform, waterWorldPos, waterWorldRot, waterWorldScale);
                const Components::Transform waterWorldXf = Components::Transform::FromTRS(
                    Mathematics::WorldPosition{waterWorldPos.x, waterWorldPos.y, waterWorldPos.z},
                    waterWorldRot,
                    waterWorldScale);

                IntertidalSettings settings = comp.ToSettings();
                if (comp.UseSceneLighting)
                {
                    SampleSceneLighting(world, waterWorldXf, settings);
                    slot.Session->SetDayCycle(false);
                }
                else
                {
                    slot.Session->SetDayCycle(comp.DayCycle);
                }
                if (comp.UseSceneWind)
                    ApplySceneWind(world, settings);

                slot.Session->SetViewMode(comp.ViewMode);
                slot.Session->SetSplit(comp.SplitRatio);
                slot.Session->SetPaused(comp.Paused);
                slot.Session->SetPlaybackSpeed(comp.PlaybackSpeed);
                slot.Session->SetResolutionScale(comp.ResolutionScale > 0.0f ? comp.ResolutionScale : 1.0f);
                slot.Session->SetSettings(settings);

                if (comp.RestartRequestNonce != slot.SeenRestartNonce)
                {
                    slot.SeenRestartNonce = comp.RestartRequestNonce;
                    slot.Session->Restart(true);
                }
                if (comp.StepRequestNonce != slot.SeenStepNonce)
                {
                    slot.SeenStepNonce = comp.StepRequestNonce;
                    slot.Session->StepOnce();
                }

                // Resolve wake/stir impulse: interactive Scene View tool > scripted stir > moving-object wake.
                IntertidalStirCommand activeStir{};
                bool hasStir = false;
                {
                    std::lock_guard<std::mutex> stirLock(g_InteractiveStirMutex);
                    auto it = g_InteractiveStirs.find({world.GetWorldId(), key});
                    if (it != g_InteractiveStirs.end())
                    {
                        if (it->second.TtlSeconds > 0.0f && it->second.Strength > 0.0f)
                        {
                            activeStir = it->second;
                            hasStir = true;
                            it->second.TtlSeconds -= std::max(0.0f, deltaTime);
                        }
                        if (it->second.TtlSeconds <= 0.0f)
                            g_InteractiveStirs.erase(it);
                    }
                }

                if (!hasStir)
                {
                    if (comp.StirNonce != slot.SeenStirNonce)
                    {
                        slot.SeenStirNonce = comp.StirNonce;
                        slot.ScriptedStirTtl = (comp.StirStrength > 0.0f) ? 0.25f : 0.0f;
                    }
                    if (slot.ScriptedStirTtl > 0.0f && comp.StirStrength > 0.0f)
                    {
                        activeStir.PositionZUp = {comp.StirPosX, comp.StirPosY, comp.StirPosZ};
                        activeStir.VelocityZUp = {comp.StirVelX, comp.StirVelY, comp.StirVelZ};
                        activeStir.Radius = comp.StirRadius;
                        activeStir.Strength = std::clamp(comp.StirStrength, 0.0f, 1.0f);
                        hasStir = true;
                        slot.ScriptedStirTtl = std::max(0.0f, slot.ScriptedStirTtl - std::max(0.0f, deltaTime));
                    }
                }

                if (comp.Mode == IntertidalMode::SceneIntersection)
                {
                    std::vector<std::pair<std::uint64_t, IntertidalSceneObstacle>> tracked;
                    tracked.reserve(sdfInput.Obstacles.size() + sdfInput.MeshRanges.size());
                    for (std::size_t i = 0u; i < sdfInput.Obstacles.size(); ++i)
                    {
                        const std::uint64_t obsKey =
                            (i < sdfInput.ObstacleEntityKeys.size()) ? sdfInput.ObstacleEntityKeys[i] : static_cast<std::uint64_t>(i);
                        tracked.emplace_back(obsKey, sdfInput.Obstacles[i]);
                    }
                    if (!hasStir)
                        hasStir = ComputeMovingObstacleStir(slot.PrevObstaclePositions, tracked, deltaTime, activeStir);

                    slot.PrevObstaclePositions.clear();
                    for (const auto& [obsKey, ob] : tracked)
                    {
                        slot.PrevObstaclePositions.emplace(
                            obsKey, Mathematics::Vector3{ob.CenterShape[0], ob.CenterShape[1], ob.CenterShape[2]});
                    }
                }
                else
                {
                    slot.PrevObstaclePositions.clear();
                }

                if (hasStir)
                {
                    slot.Session->SetStir(activeStir.PositionZUp, activeStir.VelocityZUp,
                                          activeStir.Strength, activeStir.Radius);
                }
                else
                {
                    slot.Session->SetStir({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}, 0.0f);
                }

                slot.Session->StepSimulation(deltaTime);
            }

            Mathematics::Vector3 entryPos{};
            Mathematics::Quaternion entryRot = Mathematics::Quaternion::Identity();
            Mathematics::Vector3 entryScale{1.0f, 1.0f, 1.0f};
            ResolveWorldPose(world, entity, transform, entryPos, entryRot, entryScale);

            IntertidalSceneEntity entry{};
            entry.EntityKey = key;
            entry.WorldId = world.GetWorldId();
            entry.Position = entryPos;
            entry.Rotation = entryRot;
            entry.Scale = entryScale;
            entry.ViewMode = comp.ViewMode;
            entry.ResolutionScale = comp.ResolutionScale;
            entry.Session = slot.Session;
            entry.SessionMutex = slot.SessionMutex;
            active.push_back(std::move(entry));
        });

    for (auto it = m_Entities.begin(); it != m_Entities.end();)
    {
        if (seen.find(it->first) == seen.end())
            it = m_Entities.erase(it);
        else
            ++it;
    }

    auto& feature = m_RenderServices->EnsureFeature<IntertidalRenderFeature>(*m_RenderServices);
    feature.SetActiveEntities(world.GetWorldId(), std::move(active));
}

} // namespace GameEngine::Intertidal
