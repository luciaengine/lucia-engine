#include "Engine/World/ProceduralGraphSystem.h"

#include "AssetCore/Asset.h"
#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/GeneratedEntity.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/ProceduralGraphRef.h"
#include "Components/Rendering/ForestStand.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Terrain/Terrain.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/LevelDesign/LevelMeshConversion.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "LevelDesign/ProceduralGeometryGraph.h"
#include "TerrainECS/SurfaceHeightQuery.h"
#include "TerrainECS/TerrainService.h"
#include "Types/Fnv1a.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_set>

namespace GameEngine::Engine::WorldSystems
{
namespace
{

struct SharedState
{
    std::mutex Mutex;
    std::unordered_set<uint64> DirtyOwners;
    std::unordered_set<std::string> DirtyGraphs;
    FlatMap<uint64, ProceduralGraphStats> Stats;
};

SharedState& GetSharedState()
{
    static SharedState s_State;
    return s_State;
}

uint64 CombineOwnerKey(uint64 worldId, ECS::EntityHandle entity)
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, worldId);
    h = Hashing::Fnv1a64Value(h, entity.Bits());
    return h;
}

uint64 HashFloat(uint64 h, float32 v)
{
    uint32 bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::Fnv1a64Value(h, bits);
}

uint64 HashString(uint64 h, std::string_view s)
{
    for (unsigned char c : s)
        h = Hashing::Fnv1a64Value(h, c);
    return h;
}

GUID CustomPrimitiveGuid(std::string_view name)
{
    // Deterministic GUIDs for Cylinder and Cone (which PrimitiveGenerator generates on demand).
    if (name == "cylinder")
        return GUID("00000000-0000-0000-0000-706367000001");
    if (name == "cone")
        return GUID("00000000-0000-0000-0000-706367000002");
    return GUID::Null();
}

bool LooksLikeTree(std::string_view name)
{
    const std::string lower = ToLowerAscii(name);
    static constexpr std::string_view kTreeTokens[] = {
        "tree", "oak", "pine", "birch", "spruce", "fir", "palm", "canopy",
        "maple", "cedar", "willow", "elm", "ash", "beech", "redwood", "cypress",
    };
    for (std::string_view tok : kTreeTokens)
    {
        if (lower.find(tok) != std::string_view::npos)
            return true;
    }
    return false;
}

bool ResolveGraphFile(const GUID& guid, std::filesystem::path& outPath, uint64& outStamp)
{
    outPath.clear();
    outStamp = 0u;
    if (guid.IsNull())
        return false;

    if (AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager())
    {
        AssetMetadata meta{};
        if (assets->GetRegistry().TryGetAssetMetadata(guid, meta) && !meta.Path.empty())
        {
            outPath = assets->ResolveAssetPath(meta.Path);
            if (outPath.empty())
            {
                const std::filesystem::path root = EngineCore::GetInstance().GetResolvedAssetRoot();
                outPath = meta.Path.is_relative() ? (root / meta.Path) : meta.Path;
            }
        }
    }

    if (outPath.empty() || !std::filesystem::is_regular_file(outPath))
        return false;

    std::error_code ec;
    const auto ftime = std::filesystem::last_write_time(outPath, ec);
    const auto fsize = std::filesystem::file_size(outPath, ec);
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, static_cast<uint64>(ftime.time_since_epoch().count()));
    h = Hashing::Fnv1a64Value(h, static_cast<uint64>(fsize));
    outStamp = h;
    return true;
}

bool ReadTextFile(const std::filesystem::path& path, std::string& outText)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    outText = ss.str();
    return true;
}

uint64 ComputeTerrainDigest(ECS::World& world)
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    auto* service = TerrainECS::TerrainService::TryGet();
    world.Query<ECS::Read<Components::Terrain>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::Terrain& terrain,
                  const Components::WorldTransform& wt)
              {
                  h = Hashing::Fnv1a64Value(h, entity.Bits());
                  h = Hashing::Fnv1a64Value(h, static_cast<uint64>(terrain.TerrainDataHandle));
                  h = Hashing::Fnv1a64Value(h, static_cast<uint64>(terrain.TerrainDataGeneration));
                  h = HashFloat(h, terrain.SizeX);
                  h = HashFloat(h, terrain.SizeZ);
                  h = HashFloat(h, terrain.HeightScale);
                  h = HashFloat(h, static_cast<float32>(wt.Position.Y));
                  if (service)
                  {
                      const TerrainECS::TerrainHandle th{terrain.TerrainDataHandle, terrain.TerrainDataGeneration};
                      if (const auto* data = service->GetTerrainData(th))
                          h = Hashing::Fnv1a64Value(h, data->HeightfieldVersion);
                  }
              });
    return h;
}

std::vector<LevelDesign::ProceduralSceneFootprint> GatherSceneFootprints(
    ECS::World& world, ECS::EntityHandle excludeOwner, uint64& outHash)
{
    std::vector<LevelDesign::ProceduralSceneFootprint> footprints;
    uint64 h = Hashing::kFnv1a64OffsetBasis;

    world.Query<ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled, Components::GeneratedEntity>()
        .Each([&](ECS::EntityHandle entity, const Components::WorldTransform& wt)
              {
                  if (entity == excludeOwner)
                      return;
                  if (world.HasComponent<Components::Terrain>(entity) ||
                      world.HasComponent<Components::ProceduralGraphRef>(entity))
                      return;

                  const bool hasMesh = world.HasComponent<Components::MeshRenderer>(entity);
                  const bool hasBounds = world.HasComponent<Components::LocalBounds>(entity);
                  const bool hasForest = world.HasComponent<Components::ForestStand>(entity);
                  if (!hasMesh && !hasBounds && !hasForest)
                      return;

                  LevelDesign::ProceduralSceneFootprint fp{};
                  if (const auto* name = world.GetComponent<Components::Name>(entity))
                      fp.Name = name->value;
                  fp.Position = {static_cast<float32>(wt.Position.X),
                                 static_cast<float32>(wt.Position.Y),
                                 static_cast<float32>(wt.Position.Z)};

                  const glm::mat3& m = wt.Basis.GetGLM();
                  const float32 sx = std::max(glm::length(m[0]), 0.01f);
                  const float32 sy = std::max(glm::length(m[1]), 0.01f);
                  const float32 sz = std::max(glm::length(m[2]), 0.01f);
                  float32 radiusXZ = 0.5f * std::max(sx, sz);
                  float32 height = sy;
                  if (const auto* bounds = world.GetComponent<Components::LocalBounds>(entity))
                  {
                      const Mathematics::Vector3 half = bounds->Box.halfExtents;
                      radiusXZ = std::max(0.25f, std::max(half.x * sx, half.z * sz));
                      height = std::max(0.5f, half.y * 2.0f * sy);
                  }

                  const bool isTree = hasForest || LooksLikeTree(fp.Name);
                  fp.Category = isTree ? "tree" : "entity";
                  fp.Radius = isTree ? std::max(0.25f, radiusXZ * 0.25f) : radiusXZ;
                  fp.CanopyRadius = isTree ? std::max(1.5f, radiusXZ * 1.15f) : radiusXZ;
                  fp.Height = height;

                  h = Hashing::Fnv1a64Value(h, entity.Bits());
                  h = HashString(h, fp.Name);
                  h = HashFloat(h, fp.Position.x);
                  h = HashFloat(h, fp.Position.y);
                  h = HashFloat(h, fp.Position.z);
                  h = HashFloat(h, fp.CanopyRadius);
                  footprints.push_back(std::move(fp));
              });

    outHash = h;
    return footprints;
}

bool EnsurePrimitiveMesh(Renderer::RenderServices* rs, std::string_view lowerPrim,
                         GUID& outMeshGuid, Rendering::MeshGPUHandle& outHandle,
                         Components::LocalBounds& outBounds)
{
    outMeshGuid = Renderer::PrimitiveGenerator::GuidFromName(
        lowerPrim == "sphere" ? "Sphere" :
        lowerPrim == "cube" ? "Cube" :
        lowerPrim == "capsule" ? "Capsule" :
        lowerPrim == "plane" ? "Plane" :
        lowerPrim == "ground" ? "Ground" : "");

    if (!outMeshGuid.IsNull())
    {
        if (rs)
        {
            const auto found = rs->GetMeshGPURegistry().FindHandle({outMeshGuid, 0u});
            if (found.IsValid())
                outHandle = found;
        }
        outBounds = Renderer::PrimitiveGenerator::MakePrimitiveLocalBounds(rs, outMeshGuid);
        return true;
    }

    const GUID customGuid = CustomPrimitiveGuid(lowerPrim);
    if (customGuid.IsNull() || !rs)
        return false;

    outMeshGuid = customGuid;
    Rendering::MeshGPUHandle existing = rs->GetMeshGPURegistry().FindHandle({customGuid, 0u});
    if (!existing.IsValid())
    {
        Mesh mesh = (lowerPrim == "cylinder")
            ? Renderer::PrimitiveGenerator::GenerateCylinder(0.45f, 0.5f, 1.0f, 16u, 1u, false)
            : Renderer::PrimitiveGenerator::GenerateCone(0.5f, 1.0f, 16u, 1u, false);
        mesh.Name = std::string(lowerPrim);
        existing = rs->GetMeshGPURegistry().RegisterSubmesh({customGuid, 0u}, mesh, /*retainCpuMesh=*/true);
    }
    outHandle = existing;
    outBounds.Box = Mathematics::BoundingBox::FromMinMax({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
    outBounds.CastShadows = true;
    outBounds.DynamicObject = false;
    return true;
}

Components::MeshRenderer ResolveInstanceRenderer(Renderer::RenderServices* rs,
                                                 const LevelDesign::ProceduralInstance& inst,
                                                 Components::LocalBounds& outBounds)
{
    Components::MeshRenderer mr{};
    GUID matGuid = Renderer::PrimitiveGenerator::DefaultMaterialGuid();
    if (!inst.MaterialPath.empty())
    {
        if (AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager())
        {
            const GUID resolvedMat = assets->ResolveAssetGuid(inst.MaterialPath);
            if (!resolvedMat.IsNull())
                matGuid = resolvedMat;
        }
    }

    constexpr std::string_view kPrimPrefix = "primitive:";
    const std::string lowerMesh = ToLowerAscii(inst.MeshPath);
    if (lowerMesh.size() > kPrimPrefix.size() && lowerMesh.substr(0, kPrimPrefix.size()) == kPrimPrefix)
    {
        const std::string_view primName = std::string_view(lowerMesh).substr(kPrimPrefix.size());
        GUID meshGuid{};
        Rendering::MeshGPUHandle gpuHandle{};
        if (EnsurePrimitiveMesh(rs, primName, meshGuid, gpuHandle, outBounds))
        {
            mr = Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(rs, meshGuid, matGuid);
            if (gpuHandle.IsValid())
                mr.meshGpuHandleId = static_cast<uint64>(gpuHandle);
            return mr;
        }
    }

    if (!inst.MeshPath.empty())
    {
        if (AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager())
        {
            const GUID modelGuid = assets->ResolveAssetGuid(inst.MeshPath);
            if (!modelGuid.IsNull())
            {
                mr.modelAssetGuid.Set(modelGuid);
                mr.materialAssetGuid.Set(matGuid);
                outBounds.Box = Mathematics::BoundingBox::FromMinMax({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
                outBounds.CastShadows = true;
                outBounds.DynamicObject = false;
                return mr;
            }
        }
    }

    mr = Renderer::PrimitiveGenerator::MakePrimitiveMeshRenderer(
        rs, Renderer::PrimitiveGenerator::SphereGuid(), matGuid);
    outBounds = Renderer::PrimitiveGenerator::MakePrimitiveLocalBounds(
        rs, Renderer::PrimitiveGenerator::SphereGuid());
    return mr;
}

} // namespace

ProceduralGraphSystem::ProceduralGraphSystem(Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

ProceduralGraphSystem::~ProceduralGraphSystem() = default;

void ProceduralGraphSystem::RequestRebuild(uint64 worldId, ECS::EntityHandle entity)
{
    auto& shared = GetSharedState();
    std::lock_guard lock(shared.Mutex);
    shared.DirtyOwners.insert(CombineOwnerKey(worldId, entity));
}

void ProceduralGraphSystem::RequestRebuildForGraph(const GUID& graphGuid)
{
    if (graphGuid.IsNull())
        return;
    auto& shared = GetSharedState();
    std::lock_guard lock(shared.Mutex);
    shared.DirtyGraphs.insert(graphGuid.ToString());
}

ProceduralGraphStats ProceduralGraphSystem::GetEntityStats(uint64 worldId, ECS::EntityHandle entity)
{
    auto& shared = GetSharedState();
    std::lock_guard lock(shared.Mutex);
    if (const auto* found = shared.Stats.Find(CombineOwnerKey(worldId, entity)))
        return *found;
    return ProceduralGraphStats{};
}

void ProceduralGraphSystem::DestroyOwnerOutputs(ECS::World& world, OwnerState& state)
{
    for (ECS::EntityHandle child : state.SpawnedEntities)
    {
        if (world.IsValid(child))
            world.DestroyEntity(child);
    }
    state.SpawnedEntities.clear();

    if (m_RenderServices && !state.RegisteredMeshKeys.empty())
    {
        for (const Rendering::MeshGPUKey& key : state.RegisteredMeshKeys)
            m_RenderServices->GetMeshGPURegistry().UnregisterSubmesh(key);
    }
    state.RegisteredMeshKeys.clear();
}

void ProceduralGraphSystem::RebuildOwner(ECS::World& world, ECS::EntityHandle owner,
                                         const std::string& jsonText, const std::string& resolvedPath,
                                         const GUID& graphGuid, uint32 seed,
                                         const Mathematics::Vector3& boundsExtent, OwnerState& state)
{
    const auto t0 = std::chrono::steady_clock::now();
    DestroyOwnerOutputs(world, state);

    Mathematics::Vector3 ownerOrigin{0.0f, 0.0f, 0.0f};
    if (const auto* wt = world.GetComponent<Components::WorldTransform>(owner))
    {
        ownerOrigin = {static_cast<float32>(wt->Position.X),
                       static_cast<float32>(wt->Position.Y),
                       static_cast<float32>(wt->Position.Z)};
    }

    uint64 fpHash = 0u;
    LevelDesign::ProceduralEvalContext ctx{};
    ctx.Seed = seed;
    ctx.BoundsOrigin = ownerOrigin;
    ctx.BoundsExtent = boundsExtent;
    ctx.SceneFootprints = GatherSceneFootprints(world, owner, fpHash);
    ctx.SampleSurface = [&world, ownerOrigin](float32 x, float32 z) -> LevelDesign::ProceduralSurfaceSample
    {
        TerrainECS::TerrainSurfaceSample ts{};
        LevelDesign::ProceduralSurfaceSample out{};
        if (TerrainECS::SampleTerrainSurface(world, {static_cast<float64>(x), ownerOrigin.y, static_cast<float64>(z)},
                                             TerrainECS::SurfaceHeightPolicy::AcceptCoarse, ts))
        {
            out.Height = ts.Height;
            out.Normal = ts.Normal;
            out.SlopeDegrees = ts.SlopeDegrees;
            out.Curvature = ts.Curvature;
            out.SplatWeights = ts.SplatWeights;
            out.DominantMaterialSlot = ts.DominantMaterialSlot;
            out.Valid = true;
            return out;
        }
        out.Height = ownerOrigin.y;
        out.Valid = true;
        return out;
    };

    const LevelDesign::ProceduralEvalResult eval = LevelDesign::EvaluateProceduralGeometryGraphJson(jsonText, ctx);

    // Spawn generated PolyMesh parts (if any).
    if (m_RenderServices)
    {
        const GUID keySpace = graphGuid.IsNull() ? GUID("00000000-0000-0000-0000-706367000100") : graphGuid;
        uint32 meshIdx = 0u;
        for (const LevelDesign::ProceduralMeshPart& part : eval.Meshes)
        {
            const LevelDesign::BuiltLevelMesh built = LevelDesign::BuildLevelMesh(part.Mesh);
            if (built.Vertices.empty() || built.Indices.empty())
                continue;
            const Mesh engineMesh = LevelDesign::ConvertBuiltLevelMeshToEngineMesh(built, part.Name);
            const Rendering::MeshGPUKey gpuKey{keySpace, static_cast<uint32>(owner.Index * 64u + meshIdx++)};
            const Rendering::MeshGPUHandle gpuHandle =
                m_RenderServices->GetMeshGPURegistry().RegisterSubmesh(gpuKey, engineMesh, /*retainCpuMesh=*/true);
            state.RegisteredMeshKeys.push_back(gpuKey);

            Components::MeshRenderer mr{};
            mr.meshGpuHandleId = static_cast<uint64>(gpuHandle);
            mr.materialAssetGuid.Set(Renderer::PrimitiveGenerator::DefaultMaterialGuid());
            if (!part.MaterialPath.empty())
            {
                if (AssetManager* assets = EngineCore::GetInstance().TryGetAssetManager())
                {
                    const GUID matGuid = assets->ResolveAssetGuid(part.MaterialPath);
                    if (!matGuid.IsNull())
                        mr.materialAssetGuid.Set(matGuid);
                }
            }

            Components::LocalBounds bounds{};
            bounds.Box = Mathematics::BoundingBox::FromMinMax(
                {engineMesh.MinBounds[0], engineMesh.MinBounds[1], engineMesh.MinBounds[2]},
                {engineMesh.MaxBounds[0], engineMesh.MaxBounds[1], engineMesh.MaxBounds[2]});
            bounds.CastShadows = true;
            bounds.DynamicObject = false;

            ECS::Entity child = world.Create();
            child.Set(Components::MakeName(part.Name.empty() ? "Procedural Mesh" : part.Name));
            child.Set(Components::GeneratedEntity{true});
            child.Set(Components::Transform{});
            Components::WorldTransform wt{};
            wt.Position = {0.0, 0.0, 0.0};
            wt.Basis = Mathematics::Matrix3x3::Identity();
            wt.Version = 1u;
            child.Set(wt);
            child.Set(mr);
            child.Set(bounds);
            state.SpawnedEntities.push_back(child.GetHandle());
        }
    }

    // Spawn generated mesh instances.
    state.SpawnedEntities.reserve(state.SpawnedEntities.size() + eval.Instances.size());
    for (size_t i = 0; i < eval.Instances.size(); ++i)
    {
        const LevelDesign::ProceduralInstance& inst = eval.Instances[i];
        Components::LocalBounds bounds{};
        const Components::MeshRenderer mr = ResolveInstanceRenderer(m_RenderServices, inst, bounds);

        const glm::mat3 rotMat = glm::mat3_cast(inst.Rotation.GetGLM());
        const Mathematics::Matrix3x3 basis(rotMat * glm::mat3(inst.Scale.x, 0.0f, 0.0f,
                                                              0.0f, inst.Scale.y, 0.0f,
                                                              0.0f, 0.0f, inst.Scale.z));

        Components::Transform xf{};
        xf.Position = {static_cast<float64>(inst.Position.x),
                       static_cast<float64>(inst.Position.y),
                       static_cast<float64>(inst.Position.z)};
        xf.Basis = basis;

        Components::WorldTransform wt{};
        wt.Position = xf.Position;
        wt.Basis = basis;
        wt.Version = 1u;

        ECS::Entity child = world.Create();
        child.Set(Components::GeneratedEntity{true});
        child.Set(xf);
        child.Set(wt);
        child.Set(mr);
        child.Set(bounds);
        state.SpawnedEntities.push_back(child.GetHandle());
    }

    const auto t1 = std::chrono::steady_clock::now();
    ProceduralGraphStats stats{};
    stats.HasRun = true;
    stats.Success = eval.Success;
    stats.InstanceCount = static_cast<uint32>(eval.Instances.size());
    stats.MeshPartCount = static_cast<uint32>(eval.Meshes.size());
    stats.LastEvalMs = std::chrono::duration<float32, std::milli>(t1 - t0).count();
    stats.ResolvedPath = resolvedPath;
    stats.Diagnostics = eval.Diagnostics;

    Logger::Log::Info("ProceduralGraphSystem: rebuilt entity {} (idx={}) from '{}' (success={}, instances={}, meshes={}, {:.2f} ms)",
                      owner.Bits(), owner.Index, resolvedPath, eval.Success,
                      stats.InstanceCount, stats.MeshPartCount, stats.LastEvalMs);

    auto& shared = GetSharedState();
    std::lock_guard lock(shared.Mutex);
    shared.Stats.InsertOrAssign(CombineOwnerKey(world.GetWorldId(), owner), std::move(stats));
}

void ProceduralGraphSystem::Update(ECS::World& world, float32)
{
    std::unordered_set<uint64> dirtyOwners;
    std::unordered_set<std::string> dirtyGraphs;
    {
        auto& shared = GetSharedState();
        std::lock_guard lock(shared.Mutex);
        dirtyOwners.swap(shared.DirtyOwners);
        dirtyGraphs.swap(shared.DirtyGraphs);
    }

    const uint64 worldId = world.GetWorldId();
    const uint64 terrainDigest = ComputeTerrainDigest(world);
    std::unordered_set<uint64> activeOwners;

    struct PendingOwner
    {
        ECS::EntityHandle Entity;
        Components::ProceduralGraphRef Ref;
        Mathematics::WorldPosition Position;
    };
    std::vector<PendingOwner> owners;
    world.Query<ECS::Read<Components::ProceduralGraphRef>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::ProceduralGraphRef& ref,
                  const Components::WorldTransform& wt)
              {
                  owners.push_back({entity, ref, wt.Position});
                  activeOwners.insert(entity.Bits());
              });

    for (const PendingOwner& entry : owners)
    {
        const uint64 ownerKey = entry.Entity.Bits();
        const uint64 sharedKey = CombineOwnerKey(worldId, entry.Entity);
        const GUID guid = entry.Ref.graphGuid.ToGuid();

        std::filesystem::path graphPath;
        uint64 fileStamp = 0u;
        const bool haveFile = ResolveGraphFile(guid, graphPath, fileStamp);

        uint64 fpHash = 0u;
        (void)GatherSceneFootprints(world, entry.Entity, fpHash);

        uint64 digest = Hashing::kFnv1a64OffsetBasis;
        digest = HashString(digest, guid.ToString());
        digest = Hashing::Fnv1a64Value(digest, fileStamp);
        digest = Hashing::Fnv1a64Value(digest, static_cast<uint64>(entry.Ref.seed));
        digest = HashFloat(digest, entry.Ref.boundsExtent.x);
        digest = HashFloat(digest, entry.Ref.boundsExtent.y);
        digest = HashFloat(digest, entry.Ref.boundsExtent.z);
        digest = HashFloat(digest, static_cast<float32>(entry.Position.X));
        digest = HashFloat(digest, static_cast<float32>(entry.Position.Y));
        digest = HashFloat(digest, static_cast<float32>(entry.Position.Z));
        digest = Hashing::Fnv1a64Value(digest, terrainDigest);
        digest = Hashing::Fnv1a64Value(digest, fpHash);

        OwnerState& state = m_Owners.GetOrInsert(ownerKey);
        const bool forced = dirtyOwners.contains(sharedKey) || dirtyGraphs.contains(guid.ToString());
        const bool needsBuild = forced || (entry.Ref.autoRebuild && state.Digest != digest);
        if (!needsBuild)
            continue;

        state.Digest = digest;
        state.GraphGuid = guid;

        if (!haveFile)
        {
            if (!guid.IsNull())
                Logger::Log::Warning("ProceduralGraphSystem: graph GUID {} for entity {} (idx={}) could not be resolved to a file",
                                     guid.ToString(), entry.Entity.Bits(), entry.Entity.Index);
            DestroyOwnerOutputs(world, state);
            continue;
        }

        std::string jsonText;
        if (!ReadTextFile(graphPath, jsonText))
        {
            DestroyOwnerOutputs(world, state);
            continue;
        }

        RebuildOwner(world, entry.Entity, jsonText, graphPath.string(), guid,
                     entry.Ref.seed, entry.Ref.boundsExtent, state);
    }

    m_Owners.EraseIf([&](uint64 ownerBits, OwnerState& state)
                     {
                         if (activeOwners.contains(ownerBits))
                             return false;
                         DestroyOwnerOutputs(world, state);
                         return true;
                     });
}

} // namespace GameEngine::Engine::WorldSystems
