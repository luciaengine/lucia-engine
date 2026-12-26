#include "ECSModules/Rendering/Systems/SurfaceBlendBridgeSystem.h"

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/GeneratedEntity.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SurfaceBlend.h"
#include "Components/Rendering/SurfaceBlendBridge.h"
#include "Components/Terrain/Terrain.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Logger/Logger.h"
#include "TerrainECS/SurfaceHeightQuery.h"
#include "TerrainECS/TerrainService.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{

std::atomic<uint64_t> g_BridgeRebuildEpoch{0u};

inline uint64_t HashCombine64(uint64_t h, uint64_t v)
{
    v += 0x9E3779B97F4A7C15ull;
    v = (v ^ (v >> 30u)) * 0xBF58476D1CE4E5B9ull;
    v = (v ^ (v >> 27u)) * 0x94D049BB133111EBull;
    v ^= (v >> 31u);
    return h ^ (v + 0x9E3779B97F4A7C15ull + (h << 6u) + (h >> 2u));
}

inline uint64_t HashFloatBits(float f)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &f, sizeof(bits));
    return static_cast<uint64_t>(bits);
}

inline uint64_t HashDoubleBits(double d)
{
    uint64_t bits = 0u;
    std::memcpy(&bits, &d, sizeof(bits));
    return bits;
}

GUID DeriveBridgeRuntimeGuid(uint64_t worldId, ECS::EntityHandle hostEntity, uint64_t revision)
{
    static constexpr uint8 kNsBytes[GUID::kSize] = {0xa4, 0xd7, 0xc1, 0xe2, 0x8f, 0x30, 0x4b, 0x2d,
                                                    0x9c, 0x51, 0x7e, 0x3a, 0x2f, 0x84, 0xd6, 0x01};
    static const GUID kBridgeNamespace = GUID::FromBytes(kNsBytes);
    return GUID::Derive(kBridgeNamespace,
                        "surface-blend-bridge/" + std::to_string(worldId) + "/" + hostEntity.ToString() + "/" +
                            std::to_string(revision));
}

inline uint64_t HashGuid(uint64_t h, const GUID& guid)
{
    uint8 bytes[GUID::kSize]{};
    guid.WriteBytes(bytes);
    uint64_t lo = 0u, hi = 0u;
    std::memcpy(&lo, bytes, 8);
    std::memcpy(&hi, bytes + 8, 8);
    h = HashCombine64(h, lo);
    return HashCombine64(h, hi);
}

uint64_t ComputeBridgeSignature(const Components::SurfaceBlendBridge& cfg,
                                const Components::WorldTransform& wt,
                                const Components::MeshRenderer* mr,
                                const Components::SurfaceBlend* sb,
                                uint64_t terrainStamp)
{
    uint64_t h = 0x5B1E0D9A3C7F1123ull;
    h = HashCombine64(h, terrainStamp);
    h = HashCombine64(h, cfg.Enabled ? 1u : 0u);
    h = HashCombine64(h, static_cast<uint64_t>(cfg.Profile));
    h = HashCombine64(h, HashFloatBits(cfg.Width));
    h = HashCombine64(h, HashFloatBits(cfg.RiseHeight));
    h = HashCombine64(h, HashFloatBits(cfg.FilletCurve));
    h = HashCombine64(h, static_cast<uint64_t>(cfg.RadialSegments));
    h = HashCombine64(h, static_cast<uint64_t>(cfg.ProfileRings));
    h = HashCombine64(h, HashFloatBits(cfg.NoiseAmplitude));
    h = HashCombine64(h, HashFloatBits(cfg.NoiseScale));
    h = HashCombine64(h, static_cast<uint64_t>(cfg.ClumpLobes));
    h = HashCombine64(h, HashFloatBits(cfg.TerrainSink));
    h = HashCombine64(h, HashFloatBits(cfg.MeshInset));
    h = HashCombine64(h, HashFloatBits(cfg.UvTiling));
    h = HashCombine64(h, cfg.InheritSurfaceBlend ? 1u : 0u);
    h = HashCombine64(h, cfg.CastShadows ? 1u : 0u);
    h = HashCombine64(h, cfg.ReceiveShadows ? 1u : 0u);
    h = HashGuid(h, cfg.MaterialOverride.Guid);

    h = HashCombine64(h, HashDoubleBits(wt.Position.X));
    h = HashCombine64(h, HashDoubleBits(wt.Position.Y));
    h = HashCombine64(h, HashDoubleBits(wt.Position.Z));
    const glm::mat3& b = wt.Basis.GetGLM();
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 3; ++row)
            h = HashCombine64(h, HashFloatBits(b[col][row]));

    if (mr)
    {
        h = HashCombine64(h, mr->meshId);
        h = HashCombine64(h, mr->meshGpuHandleId);
        h = HashGuid(h, mr->modelAssetGuid.Guid);
        h = HashGuid(h, mr->materialAssetGuid.Guid);
    }
    if (sb)
    {
        h = HashCombine64(h, sb->Enabled ? 1u : 0u);
        h = HashCombine64(h, static_cast<uint64_t>(sb->Preset));
        h = HashCombine64(h, HashFloatBits(sb->CustomRadius));
        h = HashCombine64(h, sb->BlendGroupMask);
        h = HashCombine64(h, sb->ExcludeGroupMask);
    }
    return h;
}

struct TerrainSurfaceEntry
{
    TerrainECS::SurfaceHeightQuery Query;
    float SamplesPerMeter = 1.0f;
};

struct FallbackFloorPlane
{
    float MinX = 0.0f;
    float MaxX = 0.0f;
    float MinZ = 0.0f;
    float MaxZ = 0.0f;
    float TopY = 0.0f;
};

} // namespace

SurfaceBlendBridgeSystem::SurfaceBlendBridgeSystem(RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

SurfaceBlendBridgeSystem::~SurfaceBlendBridgeSystem() = default;

void SurfaceBlendBridgeSystem::RequestRebuild(ECS::EntityHandle /*entity*/)
{
    g_BridgeRebuildEpoch.fetch_add(1u, std::memory_order_relaxed);
}

SurfaceBlendBridgeHeightSampler SurfaceBlendBridgeSystem::BuildSurfaceSampler(
    ECS::World& world, ECS::EntityHandle excludeEntity, uint64_t* outTerrainStamp)
{
    auto terrains = std::make_shared<std::vector<TerrainSurfaceEntry>>();
    uint64_t stamp = 0x13579BDF2468ACE0ull;

    if (auto* terrainSvc = TerrainECS::TerrainService::TryGet())
    {
        world.Query<ECS::Read<Components::Terrain>, ECS::Read<Components::WorldTransform>>()
            .Without<ECS::Disabled>()
            .Each([&](ECS::EntityHandle entity, const Components::Terrain& terrain,
                      const Components::WorldTransform& wt) {
                TerrainECS::SurfaceHeightQuery q = terrainSvc->SurfaceQuery(terrain, wt);
                if (!q.IsValid())
                    return;
                stamp = HashCombine64(stamp, entity.Bits());
                stamp = HashCombine64(stamp, q.WholeMapIdentity());
                stamp = HashCombine64(stamp, q.Edits().Source);
                stamp = HashCombine64(stamp, q.Edits().OverlayVersion);
                stamp = HashCombine64(stamp, q.PageStamp().Epoch);
                stamp = HashCombine64(stamp, HashDoubleBits(wt.Position.X));
                stamp = HashCombine64(stamp, HashDoubleBits(wt.Position.Y));
                stamp = HashCombine64(stamp, HashDoubleBits(wt.Position.Z));
                terrains->push_back(TerrainSurfaceEntry{std::move(q), std::max(terrain.SamplesPerMeter, 0.25f)});
            });
    }

    // Fallback support for mesh-to-mesh / flat floor blending when no Terrain exists in the scene.
    auto fallbackPlanes = std::make_shared<std::vector<FallbackFloorPlane>>();
    if (terrains->empty())
    {
        world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::WorldTransform>>()
            .Without<ECS::Disabled, Components::GeneratedEntity>()
            .Each([&](ECS::EntityHandle entity, const Components::MeshRenderer&,
                      const Components::WorldTransform& wt) {
                if (entity == excludeEntity)
                    return;
                const auto* bounds = world.GetComponent<Components::LocalBounds>(entity);
                const glm::mat3& b = wt.Basis.GetGLM();
                const float sx = glm::length(b[0]);
                const float sy = glm::length(b[1]);
                const float sz = glm::length(b[2]);
                const float halfX = (bounds ? std::max(bounds->Box.halfExtents.x, 0.5f) : 0.5f) * sx;
                const float halfY = (bounds ? std::max(bounds->Box.halfExtents.y, 0.0f) : 0.5f) * sy;
                const float halfZ = (bounds ? std::max(bounds->Box.halfExtents.z, 0.5f) : 0.5f) * sz;
                // Consider wide ground-like meshes (planes/floors) as fallback surfaces.
                if (halfX >= 4.0f && halfZ >= 4.0f)
                {
                    FallbackFloorPlane p{};
                    p.MinX = static_cast<float>(wt.Position.X) - halfX;
                    p.MaxX = static_cast<float>(wt.Position.X) + halfX;
                    p.MinZ = static_cast<float>(wt.Position.Z) - halfZ;
                    p.MaxZ = static_cast<float>(wt.Position.Z) + halfZ;
                    p.TopY = static_cast<float>(wt.Position.Y) + halfY;
                    fallbackPlanes->push_back(p);
                    stamp = HashCombine64(stamp, entity.Bits());
                    stamp = HashCombine64(stamp, HashFloatBits(p.TopY));
                }
            });
    }

    if (outTerrainStamp)
        *outTerrainStamp = stamp;

    if (terrains->empty() && fallbackPlanes->empty())
        return {};

    return [terrains, fallbackPlanes](float wx, float wz) -> SurfaceBlendBridgeHeightSample {
        SurfaceBlendBridgeHeightSample best{};
        if (!terrains->empty())
        {
            const Mathematics::WorldPosition wp(static_cast<double>(wx), 0.0, static_cast<double>(wz));
            for (const auto& entry : *terrains)
            {
                if (!entry.Query.ContainsXZ(wp))
                    continue;
                TerrainECS::SurfaceHeightSample s{};
                if (!entry.Query.SampleHeight(wp, TerrainECS::SurfaceHeightPolicy::AcceptCoarse, s))
                    continue;
                if (!best.Valid || s.Height > best.Height)
                {
                    best.Height = s.Height;
                    best.Valid = true;
                    // Finite-difference surface normal aligned with terrain lattice spacing.
                    const float eps = std::clamp(0.5f / entry.SamplesPerMeter, 0.15f, 1.0f);
                    TerrainECS::SurfaceHeightSample sL{}, sR{}, sD{}, sU{};
                    const bool okL = entry.Query.SampleHeight(
                        Mathematics::WorldPosition(static_cast<double>(wx - eps), 0.0, static_cast<double>(wz)),
                        TerrainECS::SurfaceHeightPolicy::AcceptCoarse, sL);
                    const bool okR = entry.Query.SampleHeight(
                        Mathematics::WorldPosition(static_cast<double>(wx + eps), 0.0, static_cast<double>(wz)),
                        TerrainECS::SurfaceHeightPolicy::AcceptCoarse, sR);
                    const bool okD = entry.Query.SampleHeight(
                        Mathematics::WorldPosition(static_cast<double>(wx), 0.0, static_cast<double>(wz - eps)),
                        TerrainECS::SurfaceHeightPolicy::AcceptCoarse, sD);
                    const bool okU = entry.Query.SampleHeight(
                        Mathematics::WorldPosition(static_cast<double>(wx), 0.0, static_cast<double>(wz + eps)),
                        TerrainECS::SurfaceHeightPolicy::AcceptCoarse, sU);
                    const float dhdx = (okL && okR) ? ((sR.Height - sL.Height) / (2.0f * eps)) : 0.0f;
                    const float dhdz = (okD && okU) ? ((sU.Height - sD.Height) / (2.0f * eps)) : 0.0f;
                    const float nx = -dhdx;
                    const float ny = 1.0f;
                    const float nz = -dhdz;
                    const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                    best.Normal = (len > 1e-6f) ? Mathematics::Vector3(nx / len, ny / len, nz / len)
                                                : Mathematics::Vector3(0.0f, 1.0f, 0.0f);
                }
            }
            if (best.Valid)
                return best;
        }

        for (const auto& plane : *fallbackPlanes)
        {
            if (wx >= plane.MinX && wx <= plane.MaxX && wz >= plane.MinZ && wz <= plane.MaxZ)
            {
                if (!best.Valid || plane.TopY > best.Height)
                {
                    best.Height = plane.TopY;
                    best.Normal = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
                    best.Valid = true;
                }
            }
        }
        return best;
    };
}

SurfaceBlendBridgeResult SurfaceBlendBridgeSystem::GenerateBridgeForEntity(
    ECS::World& world, ECS::EntityHandle entity, const SurfaceBlendBridgeHeightSampler* customSampler)
{
    if (!entity.IsValid() || !world.IsValid(entity))
        return {};
    const auto* cfg = world.GetComponent<Components::SurfaceBlendBridge>(entity);
    const auto* wt = world.GetComponent<Components::WorldTransform>(entity);
    if (!cfg || !wt)
        return {};

    SurfaceBlendBridgeHeightSampler ownedSampler;
    const SurfaceBlendBridgeHeightSampler* sampler = customSampler;
    if (!sampler || !(*sampler))
    {
        ownedSampler = BuildSurfaceSampler(world, entity, nullptr);
        sampler = &ownedSampler;
    }
    if (!sampler || !(*sampler))
        return {};

    SurfaceBlendBridgeInput input{};
    input.Settings = *cfg;
    input.HostWorldMatrix = Mathematics::Matrix4x4::FromBasis(
        wt->Basis, Mathematics::Vector3(static_cast<float>(wt->Position.X),
                                        static_cast<float>(wt->Position.Y),
                                        static_cast<float>(wt->Position.Z)));
    input.ContourSeedWorld = Mathematics::Vector3(static_cast<float>(wt->Position.X),
                                                  static_cast<float>(wt->Position.Y),
                                                  static_cast<float>(wt->Position.Z));
    input.Seed = static_cast<uint32_t>(entity.Bits() ^ (entity.Bits() >> 32u));
    input.SampleSurface = *sampler;

    if (const auto* bounds = world.GetComponent<Components::LocalBounds>(entity))
    {
        input.LocalBoundsMin = bounds->Box.center - bounds->Box.halfExtents;
        input.LocalBoundsMax = bounds->Box.center + bounds->Box.halfExtents;
    }

    // Read source ModelAsset CPU triangles if loaded so contour tracing conforms to the exact 3D mesh shape.
    std::shared_ptr<Asset> assetKeepAlive;
    if (const auto* mr = world.GetComponent<Components::MeshRenderer>(entity))
    {
        if (!mr->modelAssetGuid.Guid.IsNull())
        {
            if (auto* assets = EngineCore::GetInstance().TryGetAssetManager())
            {
                assetKeepAlive = assets->GetAsset(mr->modelAssetGuid.Guid);
                if (auto* model = assetKeepAlive ? dynamic_cast<ModelAsset*>(assetKeepAlive.get()) : nullptr)
                {
                    if (model->IsLoaded() && model->GetMeshCount() > 0u)
                    {
                        const uint32 idx = (mr->meshId < model->GetMeshCount()) ? mr->meshId : 0u;
                        const Mesh& srcMesh = model->GetMesh(idx);
                        if (!srcMesh.Vertices.empty())
                            input.SourceMesh = &srcMesh;
                    }
                }
            }
        }
    }
    if (!input.SourceMesh)
    {
        ExternalProceduralMeshInfo extInfo{};
        if (ResolveExternalCpuMesh(world, entity, extInfo) && extInfo.CpuMesh && !extInfo.CpuMesh->Vertices.empty())
            input.SourceMesh = extInfo.CpuMesh.get();
    }

    return GenerateSurfaceBlendBridgeMesh(input);
}

bool SurfaceBlendBridgeSystem::BakeBridgeForEntityToGlb(ECS::World& world, ECS::EntityHandle entity,
                                                        const std::filesystem::path& outputPath, std::string* outError)
{
    const SurfaceBlendBridgeResult res = GenerateBridgeForEntity(world, entity);
    if (!res.Valid)
    {
        if (outError)
            *outError = "No valid SurfaceBlendBridge geometry could be generated for this entity.";
        return false;
    }
    return ExportSurfaceBlendBridgeToGlb(res.GeneratedMesh, outputPath, outError);
}

bool SurfaceBlendBridgeSystem::BakeBridgeForEntityToObj(ECS::World& world, ECS::EntityHandle entity,
                                                        const std::filesystem::path& outputPath, std::string* outError)
{
    const SurfaceBlendBridgeResult res = GenerateBridgeForEntity(world, entity);
    if (!res.Valid)
    {
        if (outError)
            *outError = "No valid SurfaceBlendBridge geometry could be generated for this entity.";
        return false;
    }
    return ExportSurfaceBlendBridgeToObj(res.GeneratedMesh, outputPath, outError);
}

void SurfaceBlendBridgeSystem::DestroyRecord(ECS::World& world, const BridgeRecord& rec)
{
    if (m_RenderServices && !rec.RuntimeModelGuid.IsNull())
        m_RenderServices->GetMeshGPURegistry().UnregisterSubmesh({rec.RuntimeModelGuid, 0u});
    if (rec.GeneratedEntity.IsValid() && world.IsValid(rec.GeneratedEntity))
        world.DestroyEntity(rec.GeneratedEntity);
}

void SurfaceBlendBridgeSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    if (!m_RenderServices)
        return;

    // Fast path: if no entity has SurfaceBlendBridge and no stale records exist, exit immediately.
    bool anyBridge = false;
    world.Query<ECS::Read<Components::SurfaceBlendBridge>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle, const Components::SurfaceBlendBridge& cfg) {
            if (cfg.Enabled)
                anyBridge = true;
        });

    if (!anyBridge && m_Records.Empty())
        return;

    const uint64_t rebuildEpoch = g_BridgeRebuildEpoch.load(std::memory_order_relaxed);
    const bool forceRebuild = (rebuildEpoch != m_LastRebuildEpoch);
    m_LastRebuildEpoch = rebuildEpoch;

    uint64_t terrainStamp = 0u;
    const SurfaceBlendBridgeHeightSampler sharedTerrainSampler =
        anyBridge ? BuildSurfaceSampler(world, {}, &terrainStamp) : SurfaceBlendBridgeHeightSampler{};

    m_SeenHosts.clear();

    if (anyBridge && sharedTerrainSampler)
    {
        auto& meshReg = m_RenderServices->GetMeshGPURegistry();
        const uint64_t worldId = world.GetWorldId();

        // Collect active host entities before mutating archetypes (Create / AddComponentImmediate).
        std::vector<ECS::EntityHandle> pendingHosts;
        world.Query<ECS::Read<Components::SurfaceBlendBridge>, ECS::Read<Components::WorldTransform>>()
            .Without<ECS::Disabled, Components::GeneratedEntity>()
            .Each([&](ECS::EntityHandle host, const Components::SurfaceBlendBridge& cfg,
                      const Components::WorldTransform&) {
                if (cfg.Enabled)
                    pendingHosts.push_back(host);
            });

        for (ECS::EntityHandle host : pendingHosts)
        {
            const auto* cfgPtr = world.GetComponent<Components::SurfaceBlendBridge>(host);
            const auto* wtPtr = world.GetComponent<Components::WorldTransform>(host);
            if (!cfgPtr || !wtPtr || !cfgPtr->Enabled)
                continue;
            const Components::SurfaceBlendBridge& cfg = *cfgPtr;
            const Components::WorldTransform& wt = *wtPtr;
            const auto* hostMr = world.GetComponent<Components::MeshRenderer>(host);
            const auto* hostSb = world.GetComponent<Components::SurfaceBlend>(host);
            const auto* hostName = world.GetComponent<Components::Name>(host);

            m_SeenHosts.push_back(host);

            const uint64_t sig = ComputeBridgeSignature(cfg, wt, hostMr, hostSb, terrainStamp);
            BridgeRecord* existing = m_Records.Find(host);
            const bool childAlive =
                existing && existing->GeneratedEntity.IsValid() && world.IsValid(existing->GeneratedEntity);
            if (!forceRebuild && existing && childAlive && existing->Signature == sig)
                continue;

            SurfaceBlendBridgeResult gen = GenerateBridgeForEntity(world, host, &sharedTerrainSampler);
            if (!gen.Valid)
            {
                if (existing)
                {
                    DestroyRecord(world, *existing);
                    m_Records.Erase(host);
                }
                continue;
            }

            if (existing && !existing->RuntimeModelGuid.IsNull())
                meshReg.UnregisterSubmesh({existing->RuntimeModelGuid, 0u});

            const GUID runtimeGuid = DeriveBridgeRuntimeGuid(worldId, host, sig ^ rebuildEpoch);
            const Rendering::MeshGPUHandle gpuHandle = meshReg.RegisterSubmesh({runtimeGuid, 0u}, gen.GeneratedMesh);
            if (!gpuHandle.IsValid())
            {
                Logger::Log::Warning("SurfaceBlendBridgeSystem: failed to upload bridge mesh for entity {}",
                                     host.ToString());
                continue;
            }

            Mathematics::Vector3 bMin(1e30f, 1e30f, 1e30f);
            Mathematics::Vector3 bMax(-1e30f, -1e30f, -1e30f);
            for (const Vertex& v : gen.GeneratedMesh.Vertices)
            {
                bMin.x = std::min(bMin.x, v.Position[0]);
                bMin.y = std::min(bMin.y, v.Position[1]);
                bMin.z = std::min(bMin.z, v.Position[2]);
                bMax.x = std::max(bMax.x, v.Position[0]);
                bMax.y = std::max(bMax.y, v.Position[1]);
                bMax.z = std::max(bMax.z, v.Position[2]);
            }

            Components::MeshRenderer bridgeMr{};
            bridgeMr.meshId = 0u;
            bridgeMr.meshGpuHandleId = static_cast<uint64>(gpuHandle);
            bridgeMr.shadowCasting = cfg.CastShadows ? Components::ShadowCasting::On : Components::ShadowCasting::Off;
            bridgeMr.receiveShadows = cfg.ReceiveShadows;
            if (hostMr)
                bridgeMr.RenderLayers = hostMr->RenderLayers;
            if (!cfg.MaterialOverride.Guid.IsNull())
                bridgeMr.materialAssetGuid = cfg.MaterialOverride;
            else if (hostMr && !hostMr->materialAssetGuid.Guid.IsNull())
                bridgeMr.materialAssetGuid = hostMr->materialAssetGuid;

            const Mathematics::WorldPosition bridgePos(static_cast<double>(gen.OriginWorld.x),
                                                       static_cast<double>(gen.OriginWorld.y),
                                                       static_cast<double>(gen.OriginWorld.z));
            Components::Transform bridgeTr = Components::Transform::FromTRS(
                bridgePos, Mathematics::Quaternion::Identity(), Mathematics::Vector3(1.0f, 1.0f, 1.0f));
            Components::WorldTransform bridgeWt{};
            bridgeWt.Position = bridgePos;
            bridgeWt.Basis = Mathematics::Matrix3x3::Identity();

            Components::LocalBounds bridgeBounds{};
            bridgeBounds.Box.center = (bMin + bMax) * 0.5f;
            bridgeBounds.Box.halfExtents = (bMax - bMin) * 0.5f;
            bridgeBounds.CastShadows = cfg.CastShadows;
            bridgeBounds.DynamicObject = true;

            ECS::EntityHandle bridgeEntity = childAlive ? existing->GeneratedEntity : ECS::EntityHandle{};
            if (!bridgeEntity.IsValid())
            {
                const std::string bridgeName =
                    (hostName && !hostName->View().empty())
                        ? (std::string(hostName->View()) + " [Blend Bridge]")
                        : std::string("Surface Blend Bridge");
                bridgeEntity = world.Create(Components::MakeName(bridgeName), Components::GeneratedEntity{}, bridgeTr,
                                            bridgeWt, bridgeMr, bridgeBounds)
                                   .GetHandle();
            }
            else
            {
                world.AddComponentImmediate(bridgeEntity, bridgeTr);
                world.AddComponentImmediate(bridgeEntity, bridgeWt);
                world.AddComponentImmediate(bridgeEntity, bridgeMr);
                world.AddComponentImmediate(bridgeEntity, bridgeBounds);
            }

            if (cfg.InheritSurfaceBlend)
            {
                Components::SurfaceBlend bridgeSb{};
                if (hostSb)
                {
                    bridgeSb = *hostSb;
                }
                else
                {
                    bridgeSb.Enabled = true;
                    bridgeSb.Preset = Components::SurfaceBlendPreset::Medium;
                    bridgeSb.BlendGroupMask = Components::SurfaceBlend::kDefaultGroupMask;
                }
                world.AddComponentImmediate(bridgeEntity, bridgeSb);
            }
            else if (world.HasComponent<Components::SurfaceBlend>(bridgeEntity))
            {
                world.RemoveComponentImmediate<Components::SurfaceBlend>(bridgeEntity);
            }

            m_Records.InsertOrAssign(host, BridgeRecord{bridgeEntity, runtimeGuid, sig});
        }
    }

    // Clean up any host whose SurfaceBlendBridge was disabled, removed, or destroyed.
    if (!m_Records.Empty())
    {
        std::sort(m_SeenHosts.begin(), m_SeenHosts.end(),
                  [](ECS::EntityHandle a, ECS::EntityHandle b) { return a.Bits() < b.Bits(); });
        std::vector<ECS::EntityHandle> toRemove;
        m_Records.ForEach([&](ECS::EntityHandle host, const BridgeRecord& rec) {
            const bool seen = std::binary_search(
                m_SeenHosts.begin(), m_SeenHosts.end(), host,
                [](ECS::EntityHandle a, ECS::EntityHandle b) { return a.Bits() < b.Bits(); });
            if (!seen)
            {
                DestroyRecord(world, rec);
                toRemove.push_back(host);
            }
        });
        for (ECS::EntityHandle h : toRemove)
            m_Records.Erase(h);
    }
}

} // namespace GameEngine::Engine::Renderer
