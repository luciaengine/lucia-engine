#include "ECSModules/Rendering/Systems/SurfaceAgingSystem.h"

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/GeneratedEntity.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/InstanceColor.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SurfaceAging.h"
#include "Components/Terrain/Terrain.h"
#include "Components/Transform.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "SurfaceAging/MicroScatterGenerator.h"
#include "SurfaceAging/MossPlacementGenerator.h"
#include "SurfaceAging/PaintPeelGenerator.h"
#include "SurfaceAging/SurfaceAgingPresets.h"
#include "SurfaceAging/SurfaceMaskEvaluator.h"
#include "TerrainECS/TerrainService.h"
#include "Types/Fnv1a.h"
#include "Types/StringId.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numbers>
#include <string>

namespace GameEngine::Engine::Renderer
{
namespace
{

using AgingComponent = Components::SurfaceAging;
using Components::SurfaceAgingBrushMask;
using Components::SurfaceAgingOverride;
using Mathematics::Matrix4x4;
using Mathematics::Vector3;

GUID DeriveEntityGuid(std::string_view tag, ECS::EntityHandle entity)
{
    const std::string key =
        std::string("engine/surface_aging/") + std::string(tag) + "/" +
        std::to_string(entity.Index) + "_" + std::to_string(entity.Version);
    return GUID::Derive(GUID::Null(), key);
}

uint64 HashShaderParams(const AgingComponent& cfg)
{
    return Hashing::Fnv1a64(&cfg, sizeof(AgingComponent), Hashing::kFnv1a64OffsetBasis);
}

uint64 HashBrushMask(const SurfaceAgingBrushMask* mask)
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    if (mask)
    {
        h = Hashing::Fnv1a64Value(h, mask->StrokeCount);
        h = Hashing::Fnv1a64Value(h, mask->Revision);
    }
    return h;
}

uint64 HashAnalysisInputs(const AgingComponent& cfg, const GUID& modelGuid, uint32 submesh)
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, modelGuid);
    h = Hashing::Fnv1a64Value(h, submesh);
    h = Hashing::Fnv1a64Value(h, cfg.Curvature.RadiusMeters);
    h = Hashing::Fnv1a64Value(h, cfg.Height.GroundHeight);
    h = Hashing::Fnv1a64Value(h, cfg.Dirt.GroundFadeHeight);
    h = Hashing::Fnv1a64Value(h, cfg.Orientation.UpDirection);
    return h;
}

uint64 HashGeometryInputs(const AgingComponent& cfg, const SurfaceAgingBrushMask* mask,
                          const GUID& modelGuid, uint32 submesh)
{
    uint64 h = HashAnalysisInputs(cfg, modelGuid, submesh);
    h = Hashing::Fnv1a64Value(h, HashBrushMask(mask));
    h = Hashing::Fnv1a64Value(h, cfg.Enabled);
    h = Hashing::Fnv1a64Value(h, cfg.Seed);
    h = Hashing::Fnv1a64Value(h, cfg.GlobalIntensity);
    h = Hashing::Fnv1a64Value(h, cfg.DetailScale);
    h = Hashing::Fnv1a64Value(h, cfg.Curvature);
    h = Hashing::Fnv1a64Value(h, cfg.Orientation);
    h = Hashing::Fnv1a64Value(h, cfg.Height);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.Enabled);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.Generate3DPeels);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.Coverage);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.DecayAmount);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.CrackScale);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.FlakeScale);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.PeelDensity);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.PeelScale);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.PeelCurlAngleDeg);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.PeelLiftMeters);
    h = Hashing::Fnv1a64Value(h, cfg.DecayingPaint.PeelMaxFlakes);
    h = Hashing::Fnv1a64Value(h, cfg.Moss);
    h = Hashing::Fnv1a64Value(h, cfg.MicroScatter);
    return h;
}

GUID EnsureProjectAssetFromInstall(std::string_view relativePath)
{
    auto* assets = EngineCore::GetInstance().TryGetAssetManager();
    if (!assets)
        return {};
    const auto target = EngineCore::GetInstance().GetResolvedAssetRoot() / relativePath;
    std::error_code ec;
    if (!std::filesystem::exists(target, ec))
    {
        const auto installPath = ApplicationPaths::GetInstallAssetsRoot() / relativePath;
        if (std::filesystem::exists(installPath, ec))
        {
            std::filesystem::create_directories(target.parent_path(), ec);
            std::filesystem::copy_file(installPath, target,
                                       std::filesystem::copy_options::skip_existing, ec);
        }
    }
    if (!std::filesystem::exists(target, ec))
        return {};
    const auto registered = assets->GetRegistry().RegisterAssetByPath(target);
    return registered.IsOk() ? registered.Value() : GUID{};
}

const Mesh* ResolveSourceMesh(const Components::MeshRenderer& mr, uint32& outSubmesh)
{
    const GUID guid = mr.modelAssetGuid.ToGuid();
    outSubmesh = mr.meshId;
    if (guid.IsNull())
        return nullptr;

    if (const Mesh* prim = PrimitiveGenerator::CachedMeshByGuid(guid))
        return prim;

    auto* assets = EngineCore::GetInstance().TryGetAssetManager();
    if (!assets)
        return nullptr;
    const auto asset = assets->GetAsset(guid);
    const auto* model = dynamic_cast<const ModelAsset*>(asset.get());
    if (!model || !model->IsLoaded())
        return nullptr;

    outSubmesh = ResolveSubmeshIndex(guid, *model, mr);
    if (outSubmesh < model->GetMeshCount())
        return &model->GetMesh(outSubmesh);
    return nullptr;
}

void CopyBaseMaterialTexturesToOverlay(Material& overlay, const Material* baseMat,
                                       TextureService& textures, const GUID& mossTexGuid)
{
    if (baseMat)
    {
        const auto copySlot = [&](TextureSlot slot, StringId name)
        {
            const auto tex = baseMat->GetTextureForSlot(static_cast<uint32>(slot));
            if (tex.IsValid())
                textures.BindMaterialTexture(&overlay, name, tex);
        };
        copySlot(TextureSlot::kAlbedo, "albedoMap"_sid);
        copySlot(TextureSlot::kNormal, "normalMap"_sid);
        copySlot(TextureSlot::kMetalRough, "metallicRoughnessMap"_sid);
        copySlot(TextureSlot::kAO, "aoMap"_sid);
    }
    if (!mossTexGuid.IsNull())
    {
        const auto mossTex = textures.GetOrRequestTexture(mossTexGuid);
        if (mossTex.IsValid())
            textures.BindMaterialTexture(&overlay, "mossAlbedoMap"_sid, mossTex);
    }
}

void PushAgingParamsToMaterial(Material& mat, const AgingComponent& cfg, const Material* baseMat)
{
    float baseTint[4] = {0.72f, 0.72f, 0.72f, 1.0f};
    float baseMetal = 0.0f;
    float baseRough = 0.55f;
    if (baseMat)
    {
        baseMat->GetVector("baseColor"_sid, baseTint, 4u);
        baseMetal = baseMat->GetFloat("metallic"_sid, baseMetal);
        baseRough = baseMat->GetFloat("roughness"_sid, baseRough);
    }

    const auto setV4 = [&](StringId name, float x, float y, float z, float w)
    {
        const float v[4] = {x, y, z, w};
        mat.SetVector(name, v, 4u);
    };

    mat.SetVector("baseTint"_sid, baseTint, 4u);
    setV4("basePbr"_sid, baseMetal, baseRough, cfg.GlobalIntensity, cfg.PbrReliefStrength);
    setV4("controlParams"_sid, cfg.DetailScale, static_cast<float>(cfg.Seed % 65536u),
          static_cast<float>(static_cast<uint8>(cfg.DebugView)), cfg.Height.GroundHeight);
    setV4("curvatureParams"_sid, static_cast<float>(static_cast<uint8>(cfg.Curvature.Mode)),
          cfg.Curvature.Threshold, cfg.Curvature.Falloff, cfg.Curvature.BandMin);
    setV4("curvatureBand"_sid, cfg.Curvature.BandMax, cfg.EdgeWear.CurvatureThreshold,
          cfg.Cavities.DepthThreshold, cfg.DecayingPaint.UseHeightMask ? 1.0f : 0.0f);

    setV4("orientUp"_sid, cfg.Orientation.UpDirection.x, cfg.Orientation.UpDirection.y,
          cfg.Orientation.UpDirection.z, cfg.Orientation.UseWorldSpaceUp ? 1.0f : 0.0f);

    const float degToRad = std::numbers::pi_v<float> / 180.0f;
    const float topCos = std::cos(std::clamp(cfg.Orientation.TopAngleDeg, 5.0f, 85.0f) * degToRad);
    const float sideSin = std::sin(std::clamp(cfg.Orientation.SideAngleDeg, 5.0f, 85.0f) * degToRad);
    const float orientSoft = std::clamp(1.0f - cfg.Orientation.Contrast, 0.02f, 0.98f) * 0.45f;
    setV4("orientAngles"_sid, topCos, sideSin, orientSoft, cfg.Orientation.NoiseBreakup);
    setV4("orientStrengths"_sid, cfg.Orientation.TopStrength, cfg.Orientation.SideStrength,
          cfg.Orientation.UndersideStrength, static_cast<float>(static_cast<uint8>(cfg.Orientation.Target)));

    setV4("heightParams"_sid, static_cast<float>(static_cast<uint8>(cfg.Height.Mode)),
          cfg.Height.MinHeight, cfg.Height.MaxHeight, cfg.Height.Falloff);
    setV4("heightExtra"_sid, cfg.Height.NoiseBreakup, cfg.Height.Invert ? 1.0f : 0.0f,
          cfg.Orientation.CustomMinDot, cfg.Orientation.CustomMaxDot);

    setV4("edgeWearColor"_sid, cfg.EdgeWear.ExposedColor.r, cfg.EdgeWear.ExposedColor.g,
          cfg.EdgeWear.ExposedColor.b, cfg.EdgeWear.Enabled ? cfg.EdgeWear.Intensity : 0.0f);
    setV4("edgeWearPbr"_sid, cfg.EdgeWear.Roughness, cfg.EdgeWear.Metallic,
          cfg.EdgeWear.ChippingScale, cfg.EdgeWear.BreakupNoise);
    setV4("edgeWearExtra"_sid, cfg.EdgeWear.NormalStrength, cfg.EdgeWear.AoStrength,
          static_cast<float>(static_cast<uint8>(cfg.EdgeWear.OrientationTarget)),
          cfg.EdgeWear.UseHeightMask ? 1.0f : 0.0f);

    setV4("wearTearColor"_sid, cfg.WearTear.Color.r, cfg.WearTear.Color.g, cfg.WearTear.Color.b,
          cfg.WearTear.Enabled ? cfg.WearTear.Intensity : 0.0f);
    setV4("wearTearPbr"_sid, cfg.WearTear.ScratchDensity, cfg.WearTear.ScratchLength,
          cfg.WearTear.ScuffIntensity, cfg.WearTear.AbrasionScale);
    setV4("wearTearExtra"_sid, cfg.WearTear.RoughnessShift, cfg.WearTear.MetallicShift,
          cfg.WearTear.NormalStrength, cfg.WearTear.AoDarken);

    setV4("cavityColor"_sid, cfg.Cavities.Color.r, cfg.Cavities.Color.g, cfg.Cavities.Color.b,
          cfg.Cavities.Enabled ? cfg.Cavities.Intensity : 0.0f);
    setV4("cavityPbr"_sid, cfg.Cavities.Roughness, cfg.Cavities.AoDarken,
          cfg.Cavities.GrimeScale, cfg.Cavities.PittingStrength);

    setV4("dirtTopColor"_sid, cfg.Dirt.TopDustColor.r, cfg.Dirt.TopDustColor.g, cfg.Dirt.TopDustColor.b,
          cfg.Dirt.Enabled ? cfg.Dirt.Intensity : 0.0f);
    setV4("dirtSideColor"_sid, cfg.Dirt.SideMudColor.r, cfg.Dirt.SideMudColor.g, cfg.Dirt.SideMudColor.b,
          cfg.Dirt.GroundSplashStrength);
    setV4("dirtParams"_sid, cfg.Dirt.GroundFadeHeight, cfg.Dirt.TopDustStrength,
          cfg.Dirt.SideStreakStrength, cfg.Dirt.StreakLength);
    setV4("dirtPbr"_sid, cfg.Dirt.CreviceFill, cfg.Dirt.Roughness,
          cfg.Dirt.NormalStrength, cfg.Dirt.AoStrength);

    setV4("paintColor"_sid, cfg.DecayingPaint.PaintColor.r, cfg.DecayingPaint.PaintColor.g,
          cfg.DecayingPaint.PaintColor.b, cfg.DecayingPaint.Enabled ? cfg.DecayingPaint.Coverage : 0.0f);
    setV4("substrateColor"_sid, cfg.DecayingPaint.SubstrateColor.r, cfg.DecayingPaint.SubstrateColor.g,
          cfg.DecayingPaint.SubstrateColor.b, cfg.DecayingPaint.DecayAmount);
    setV4("primerColor"_sid, cfg.DecayingPaint.PrimerColor.r, cfg.DecayingPaint.PrimerColor.g,
          cfg.DecayingPaint.PrimerColor.b, cfg.DecayingPaint.BlisterStrength);
    setV4("paintPbr"_sid, cfg.DecayingPaint.PaintRoughness, cfg.DecayingPaint.PaintMetallic,
          cfg.DecayingPaint.SubstrateRoughness, cfg.DecayingPaint.SubstrateMetallic);
    setV4("paintDetail"_sid, cfg.DecayingPaint.CrackScale, cfg.DecayingPaint.FlakeScale,
          cfg.DecayingPaint.EdgeCurlRelief, cfg.DecayingPaint.ParallaxDepth);

    setV4("mossColor"_sid, cfg.Moss.ColorTint.r, cfg.Moss.ColorTint.g, cfg.Moss.ColorTint.b,
          cfg.Moss.Enabled ? cfg.Moss.Intensity : 0.0f);
    setV4("mossParams"_sid, cfg.Moss.TopBias, cfg.Moss.CavityBias,
          cfg.Moss.CurvatureBias, cfg.Moss.HeightMoistureBias);
}

void PushFlakeParamsToMaterial(Material& mat, const AgingComponent& cfg)
{
    const float paint[4] = {cfg.DecayingPaint.PaintColor.r, cfg.DecayingPaint.PaintColor.g,
                            cfg.DecayingPaint.PaintColor.b, 1.0f};
    const float primer[4] = {cfg.DecayingPaint.PrimerColor.r, cfg.DecayingPaint.PrimerColor.g,
                             cfg.DecayingPaint.PrimerColor.b, 1.0f};
    const float pbr[4] = {cfg.DecayingPaint.PaintRoughness, cfg.DecayingPaint.PaintMetallic,
                          cfg.DecayingPaint.PeelFadeStartMeters, cfg.DecayingPaint.PeelFadeEndMeters};
    mat.SetVector("paintColor"_sid, paint, 4u);
    mat.SetVector("primerColor"_sid, primer, 4u);
    mat.SetVector("flakePbr"_sid, pbr, 4u);
    mat.SetFloat("alphaCutoff"_sid, 0.5f);
}

Matrix4x4 BuildLocalToWorld(const Components::WorldTransform* wt)
{
    if (!wt)
        return Matrix4x4::Identity();
    return Matrix4x4::FromBasis(
        wt->Basis,
        Vector3(static_cast<float>(wt->Position.X),
                static_cast<float>(wt->Position.Y),
                static_cast<float>(wt->Position.Z)));
}

Components::Transform MakeLocalTransform(const Vector3& pos, const Mathematics::Quaternion& rot, const Vector3& scale)
{
    Components::Transform t{};
    t.Position = {static_cast<double>(pos.x), static_cast<double>(pos.y), static_cast<double>(pos.z)};
    const glm::mat3 rotMat = glm::mat3_cast(rot.GetGLM());
    glm::mat3 basis(rotMat[0] * scale.x, rotMat[1] * scale.y, rotMat[2] * scale.z);
    t.Basis.GetGLM() = basis;
    return t;
}

} // namespace

SurfaceAgingSystem::SurfaceAgingSystem(RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

void SurfaceAgingSystem::EnsureSharedScatterArchetypes()
{
    if (m_ArchetypesReady || !m_RenderServices)
        return;

    auto& meshReg = m_RenderServices->GetMeshGPURegistry();
    static constexpr const char* kNames[5] = {
        "dirt_clump", "debris_chip", "fallen_flake", "pebble", "surface_speck",
    };
    for (uint32 i = 0u; i < 5u; ++i)
    {
        m_ScatterMeshGuids[i] = GUID::Derive(GUID::Null(), std::string("engine/surface_aging/scatter/") + kNames[i]);
        const Mesh mesh = SurfaceAging::BuildMicroScatterArchetypeMesh(static_cast<SurfaceAging::MicroScatterKind>(i), 13u + i * 7u);
        meshReg.RegisterSubmesh({m_ScatterMeshGuids[i], 0u}, mesh);
    }

    m_ScatterMaterialGuid = GUID::Derive(GUID::Null(), "engine/surface_aging/scatter/material");
    MaterialDocument scatterDoc = MaterialDocument::CreateDefaultPBR("SurfaceAgingMicroScatter");
    scatterDoc.doubleSided = true;
    scatterDoc.properties["roughness"] = 0.84f;
    scatterDoc.properties["metallic"] = 0.04f;
    m_RenderServices->Materials().RegisterMaterialFromDocument(m_ScatterMaterialGuid, scatterDoc);

    // Lazily register Lucia's bundled moss species models & textures.
    static constexpr Components::SurfaceMossSpecies kSpecies[5] = {
        Components::SurfaceMossSpecies::Cushion,
        Components::SurfaceMossSpecies::Feather,
        Components::SurfaceMossSpecies::Gold,
        Components::SurfaceMossSpecies::Silver,
        Components::SurfaceMossSpecies::Star,
    };
    for (uint32 i = 0u; i < 5u; ++i)
    {
        m_MossModelGuids[i] = EnsureProjectAssetFromInstall(SurfaceAging::MossSpeciesModelRelativePath(kSpecies[i], i));
        m_MossTextureGuids[i] = EnsureProjectAssetFromInstall(SurfaceAging::MossSpeciesTextureRelativePath(kSpecies[i]));
    }

    m_ArchetypesReady = true;
}

void SurfaceAgingSystem::DestroyGeneratedChildren(ECS::World& world, EntityAgingState& state)
{
    for (const ECS::EntityHandle child : state.GeneratedChildren)
    {
        if (world.IsValid(child))
            world.DestroyEntityImmediate(child);
    }
    state.GeneratedChildren.clear();
}

void SurfaceAgingSystem::CleanupEntity(ECS::World& world, ECS::EntityHandle host, EntityAgingState& state)
{
    DestroyGeneratedChildren(world, state);
    if (world.IsValid(host) && world.HasComponent<SurfaceAgingOverride>(host))
        world.RemoveComponentImmediate<SurfaceAgingOverride>(host);
}

void SurfaceAgingSystem::Update(ECS::World& world, float deltaTime)
{
    if (!m_RenderServices)
        return;

    // Collect currently active hosts with SurfaceAging.
    std::vector<ECS::EntityHandle> activeHosts;
    world.Query<ECS::Read<AgingComponent>>().Each([&](ECS::EntityHandle entity, const AgingComponent&)
                                                  { activeHosts.push_back(entity); });

    // Reap stale states whose host was destroyed, had SurfaceAging removed, or had it disabled.
    std::vector<ECS::EntityHandle> stale;
    for (const auto& [host, state] : m_States)
    {
        if (!world.IsValid(host) || !world.HasComponent<AgingComponent>(host) ||
            world.HasComponent<ECS::ComponentDisabled<AgingComponent>>(host) ||
            world.HasComponent<ECS::Disabled>(host) ||
            world.HasComponent<ECS::DisabledInHierarchy>(host))
        {
            stale.push_back(host);
        }
    }
    for (const ECS::EntityHandle host : stale)
    {
        if (auto* state = m_States.Find(host))
            CleanupEntity(world, host, *state);
        m_States.Erase(host);
    }

    if (activeHosts.empty())
        return;

    EnsureSharedScatterArchetypes();
    auto& meshReg = m_RenderServices->GetMeshGPURegistry();
    auto& matSys = m_RenderServices->Materials();
    auto& matReg = matSys.Registry();
    auto& texSvc = m_RenderServices->Textures();

    for (const ECS::EntityHandle host : activeHosts)
    {
        const auto* cfg = world.GetComponent<AgingComponent>(host);
        if (!cfg)
            continue;

        auto& state = m_States.GetOrInsert(host);
        state.TimeSinceGeometryRebuild = std::min(10.0f, state.TimeSinceGeometryRebuild + std::max(0.0f, deltaTime));
        if (!cfg->Enabled)
        {
            CleanupEntity(world, host, state);
            state.ShaderHash = 0u;
            state.BrushMaskHash = 0u;
            state.GeometryHash = 0u;
            state.TimeSinceGeometryRebuild = 10.0f;
            continue;
        }

        const auto* brushMask = world.GetComponent<SurfaceAgingBrushMask>(host);
        const auto* wt = world.GetComponent<Components::WorldTransform>(host);
        const auto* mr = world.GetComponent<Components::MeshRenderer>(host);
        const auto* terrain = world.GetComponent<Components::Terrain>(host);

        // --- Branch A: MeshRenderer or ExternalProceduralMesh host ---
        ExternalProceduralMeshInfo extMesh{};
        const bool isExternalMesh = !mr && ResolveExternalCpuMesh(world, host, extMesh) && extMesh.CpuMesh != nullptr;
        if (mr || isExternalMesh)
        {
            uint32 submeshIdx = 0u;
            const Mesh* sourceMesh = mr ? ResolveSourceMesh(*mr, submeshIdx) : extMesh.CpuMesh.get();
            if (!sourceMesh || sourceMesh->Vertices.empty() || sourceMesh->Indices.size() < 3u)
                continue;

            const GUID modelGuid = mr ? mr->modelAssetGuid.ToGuid() : extMesh.MeshGuid;
            if (!mr)
                submeshIdx = static_cast<uint32>(extMesh.GeometryRevision & 0xFFFFFFFFu);
            const uint64 analysisHash = HashAnalysisInputs(*cfg, modelGuid, submeshIdx);
            const uint64 brushMaskHash = HashBrushMask(brushMask);
            const uint64 shaderHash = HashShaderParams(*cfg);
            const uint64 geometryHash = HashGeometryInputs(*cfg, brushMask, modelGuid, submeshIdx);

            // Resolve original host material (read-only) to inherit its PBR textures & scalars.
            const Material* baseMat = nullptr;
            if (mr)
            {
                if (!mr->materialAssetGuid.IsNull())
                    baseMat = matReg.Find(mr->materialAssetGuid.ToGuid());
                else if (mr->meshGpuHandleId != 0u)
                {
                    if (const auto* entry = meshReg.Find(MeshGPUHandle(mr->meshGpuHandleId)))
                    {
                        if (!entry->FollowMaterial.IsNull())
                            baseMat = matReg.Find(entry->FollowMaterial);
                    }
                }
            }
            const uint64 baseMatRev = baseMat ? baseMat->GetContentRevision() : 0u;

            if (state.OverlayMeshGuid.IsNull())
                state.OverlayMeshGuid = DeriveEntityGuid("overlay_mesh", host);
            if (state.OverlayMaterialGuid.IsNull())
                state.OverlayMaterialGuid = DeriveEntityGuid("overlay_mat", host);
            if (state.PeelMeshGuid.IsNull())
                state.PeelMeshGuid = DeriveEntityGuid("peel_mesh", host);
            if (state.PeelMaterialGuid.IsNull())
                state.PeelMaterialGuid = DeriveEntityGuid("peel_mat", host);

            bool overrideChanged = false;
            MeshGPUHandle overlayMeshHandle{};

            if (state.AnalysisHash != analysisHash || state.CachedAttributes.Empty() ||
                state.CachedOverlayMesh.Vertices.size() != sourceMesh->Vertices.size())
            {
                SurfaceAging::SurfaceGeometryAnalysisOptions opts;
                opts.Up = cfg->Orientation.UpDirection;
                opts.CurvatureRadiusMeters = cfg->Curvature.RadiusMeters;
                opts.GroundHeight = cfg->Height.GroundHeight;
                opts.GroundFadeDistance = cfg->Dirt.GroundFadeHeight;
                state.CachedAttributes = SurfaceAging::AnalyzeMeshSurface(*sourceMesh, opts);

                state.CachedOverlayMesh =
                    SurfaceAging::BuildAnalyzedOverlayMesh(*sourceMesh, state.CachedAttributes, brushMask);
                overlayMeshHandle = meshReg.RegisterSubmesh({state.OverlayMeshGuid, 0u}, state.CachedOverlayMesh);
                state.AnalysisHash = analysisHash;
                state.BrushMaskHash = brushMaskHash;
                state.SourceModelGuid = modelGuid;
                state.SourceSubmeshIndex = submeshIdx;
                overrideChanged = true;
            }
            else if (state.BrushMaskHash != brushMaskHash)
            {
                // Fast brush-mask update: reuse cached curvature analysis and overlay mesh geometry,
                // updating only Color0.a without re-running PolyMesh curvature or cloning the mesh.
                const size_t n = state.CachedOverlayMesh.Vertices.size();
                if (state.CachedOverlayMesh.Color0.size() == n * 4u)
                {
                    for (size_t i = 0u; i < n; ++i)
                    {
                        float32 brush01 = 0.5f;
                        if (brushMask && brushMask->StrokeCount > 0u)
                        {
                            const Vertex& v = state.CachedOverlayMesh.Vertices[i];
                            const Vector3 localPos(v.Position[0], v.Position[1], v.Position[2]);
                            const float32 delta = SurfaceAging::EvaluateLocalBrushDelta(
                                localPos, brushMask, Components::SurfaceAgingMaskLayer::Global);
                            brush01 = Math::Clamp01(0.5f + 0.5f * delta);
                        }
                        state.CachedOverlayMesh.Color0[i * 4u + 3u] = brush01;
                    }
                    overlayMeshHandle = meshReg.RegisterSubmesh({state.OverlayMeshGuid, 0u}, state.CachedOverlayMesh);
                    overrideChanged = true;
                }
                else
                {
                    overlayMeshHandle = meshReg.FindHandle({state.OverlayMeshGuid, 0u});
                }
                state.BrushMaskHash = brushMaskHash;
            }
            else
            {
                overlayMeshHandle = meshReg.FindHandle({state.OverlayMeshGuid, 0u});
            }

            Material* overlayMat = matReg.Find(state.OverlayMaterialGuid);
            if (!overlayMat)
            {
                MaterialDocument doc = MaterialDocument::CreateDefaultPBR("SurfaceAgingOverlay");
                doc.surfaceShader = "Surfaces/surface_aging.glsl";
                doc.textures["albedoMap"] = "";
                doc.textures["normalMap"] = "";
                doc.textures["metallicRoughnessMap"] = "";
                doc.textures["aoMap"] = "";
                doc.textures["mossAlbedoMap"] = "";
                overlayMat = matSys.RegisterMaterialFromDocument(state.OverlayMaterialGuid, doc);
                overrideChanged = true;
                state.ShaderHash = 0u;
            }

            if (overlayMat && (state.ShaderHash != shaderHash || state.BaseMaterialRevision != baseMatRev))
            {
                const uint32 speciesIdx =
                    static_cast<uint32>(cfg->Moss.Species) < 5u ? static_cast<uint32>(cfg->Moss.Species) : 0u;
                CopyBaseMaterialTexturesToOverlay(*overlayMat, baseMat, texSvc, m_MossTextureGuids[speciesIdx]);
                PushAgingParamsToMaterial(*overlayMat, *cfg, baseMat);
                state.ShaderHash = shaderHash;
                state.BaseMaterialRevision = baseMatRev;
            }

            // Update 3D peel flake material params on any paint change.
            if (Material* flakeMat = matReg.Find(state.PeelMaterialGuid))
                PushFlakeParamsToMaterial(*flakeMat, *cfg);

            uint32 peelCount = 0u;
            uint32 mossCount = 0u;
            uint32 scatterCount = 0u;

            if (state.GeometryHash != geometryHash &&
                (state.GeometryHash == 0u || state.TimeSinceGeometryRebuild >= 0.20f))
            {
                state.TimeSinceGeometryRebuild = 0.0f;
                DestroyGeneratedChildren(world, state);
                const Matrix4x4 localToWorld = BuildLocalToWorld(wt);

                // 1) 3D Curled Paint-Peel Flakes (double-sided, casts & receives shadows)
                const auto peels = SurfaceAging::GeneratePaintPeelGeometry(
                    *sourceMesh, state.CachedAttributes, *cfg, localToWorld,
                    cfg->Height.GroundHeight, brushMask);
                peelCount = peels.FlakeCount;
                if (!peels.Empty())
                {
                    const MeshGPUHandle peelHandle = meshReg.RegisterSubmesh({state.PeelMeshGuid, 0u}, peels.FlakeMesh);
                    Material* flakeMat = matReg.Find(state.PeelMaterialGuid);
                    if (!flakeMat)
                    {
                        MaterialDocument flakeDoc = MaterialDocument::CreateDefaultPBR("SurfaceAgingPaintPeels");
                        flakeDoc.surfaceShader = "Surfaces/surface_aging_flake.glsl";
                        flakeDoc.doubleSided = true;
                        flakeDoc.alphaMode = MaterialAlphaMode::Mask;
                        flakeMat = matSys.RegisterMaterialFromDocument(state.PeelMaterialGuid, flakeDoc);
                    }
                    if (flakeMat)
                        PushFlakeParamsToMaterial(*flakeMat, *cfg);

                    const ECS::EntityHandle peelEntity = world.CreateEntity();
                    world.AddComponentImmediate(peelEntity, Components::MakeName("SurfaceAging Paint Peels"));
                    world.AddComponentImmediate(peelEntity, Components::GeneratedEntity{});
                    world.AddComponentImmediate(peelEntity, Components::Parent{host});
                    world.AddComponentImmediate(peelEntity, Components::Transform{});
                    Components::MeshRenderer peelMr{};
                    peelMr.modelAssetGuid.Set(state.PeelMeshGuid);
                    peelMr.meshGpuHandleId = peelHandle.id;
                    peelMr.materialAssetGuid.Set(state.PeelMaterialGuid);
                    peelMr.shadowCasting = Components::ShadowCasting::On;
                    peelMr.receiveShadows = true;
                    peelMr.RenderLayers = mr->RenderLayers;
                    world.AddComponentImmediate(peelEntity, peelMr);
                    state.GeneratedChildren.push_back(peelEntity);
                }

                // 2) 3D Procedural Moss Tufts (reusing Lucia's bundled Models/Moss/*.glb)
                const auto tufts = SurfaceAging::GenerateMeshMossTufts(
                    *sourceMesh, state.CachedAttributes, *cfg, localToWorld,
                    cfg->Height.GroundHeight, brushMask);
                mossCount = static_cast<uint32>(tufts.size());
                for (const auto& tuft : tufts)
                {
                    const uint32 spIdx =
                        static_cast<uint32>(tuft.Species) < 5u ? static_cast<uint32>(tuft.Species) : 0u;
                    const GUID mossModel = m_MossModelGuids[spIdx];
                    if (mossModel.IsNull())
                        continue;
                    const ECS::EntityHandle tuftEntity = world.CreateEntity();
                    world.AddComponentImmediate(tuftEntity, Components::MakeName("SurfaceAging Moss Tuft"));
                    world.AddComponentImmediate(tuftEntity, Components::GeneratedEntity{});
                    world.AddComponentImmediate(tuftEntity, Components::Parent{host});
                    world.AddComponentImmediate(tuftEntity, MakeLocalTransform(tuft.LocalPosition, tuft.LocalRotation, tuft.Scale));
                    world.AddComponentImmediate(tuftEntity, Components::InstanceColor{tuft.Tint});
                    Components::MeshRenderer tuftMr{};
                    tuftMr.modelAssetGuid.Set(mossModel);
                    tuftMr.shadowCasting = Components::ShadowCasting::Off;
                    tuftMr.receiveShadows = true;
                    tuftMr.RenderLayers = mr->RenderLayers;
                    world.AddComponentImmediate(tuftEntity, tuftMr);
                    state.GeneratedChildren.push_back(tuftEntity);
                }

                // 3) Automated 3D Micro-Scatter (instanced by shared archetype mesh + material)
                const auto scatter = SurfaceAging::GenerateMeshMicroScatter(
                    *sourceMesh, state.CachedAttributes, *cfg, localToWorld,
                    cfg->Height.GroundHeight, peels.Anchors, brushMask);
                scatterCount = static_cast<uint32>(scatter.size());
                for (const auto& inst : scatter)
                {
                    const uint32 kindIdx = static_cast<uint32>(inst.Kind);
                    if (kindIdx >= 5u)
                        continue;
                    const MeshGPUHandle archetypeHandle = meshReg.FindHandle({m_ScatterMeshGuids[kindIdx], 0u});
                    if (!archetypeHandle.IsValid())
                        continue;
                    const ECS::EntityHandle sEntity = world.CreateEntity();
                    world.AddComponentImmediate(sEntity, Components::MakeName("SurfaceAging Micro Detail"));
                    world.AddComponentImmediate(sEntity, Components::GeneratedEntity{});
                    world.AddComponentImmediate(sEntity, Components::Parent{host});
                    world.AddComponentImmediate(sEntity, MakeLocalTransform(inst.LocalPosition, inst.LocalRotation, inst.Scale));
                    world.AddComponentImmediate(sEntity, Components::InstanceColor{inst.Tint});
                    Components::MeshRenderer sMr{};
                    sMr.modelAssetGuid.Set(m_ScatterMeshGuids[kindIdx]);
                    sMr.meshGpuHandleId = archetypeHandle.id;
                    sMr.materialAssetGuid.Set(m_ScatterMaterialGuid);
                    sMr.shadowCasting = Components::ShadowCasting::On;
                    sMr.receiveShadows = true;
                    sMr.RenderLayers = mr->RenderLayers;
                    world.AddComponentImmediate(sEntity, sMr);
                    state.GeneratedChildren.push_back(sEntity);
                }

                state.GeometryHash = geometryHash;
                overrideChanged = true;
            }
            else if (const auto* existingOv = world.GetComponent<SurfaceAgingOverride>(host))
            {
                peelCount = existingOv->GeneratedPeelCount;
                mossCount = existingOv->GeneratedMossTuftCount;
                scatterCount = existingOv->GeneratedMicroScatterCount;
            }

            if (overrideChanged || !world.HasComponent<SurfaceAgingOverride>(host))
            {
                SurfaceAgingOverride ov{};
                ov.OverlayMeshGpuHandleId = overlayMeshHandle.id;
                ov.OverlayMaterialGuid = state.OverlayMaterialGuid;
                ov.GeneratedPeelCount = peelCount;
                ov.GeneratedMossTuftCount = mossCount;
                ov.GeneratedMicroScatterCount = scatterCount;
                ov.Active = overlayMeshHandle.IsValid() && overlayMat != nullptr;
                if (auto* writeOv = world.GetComponentForWrite<SurfaceAgingOverride>(host))
                    *writeOv = ov;
                else
                    world.AddComponentImmediate(host, ov);
            }
            continue;
        }

        // --- Branch B: Terrain host (curvature + orientation + height driven 3D moss & micro-scatter) ---
        if (terrain)
        {
            auto* terrainSvc = TerrainECS::TerrainService::TryGet();
            if (!terrainSvc || terrain->TerrainDataHandle == 0u)
                continue;
            const TerrainECS::TerrainHandle handle{terrain->TerrainDataHandle, terrain->TerrainDataGeneration};
            const auto* tData = terrainSvc->GetTerrainData(handle);
            if (!tData || tData->Heightfield.IsEmpty())
                continue;

            const uint64 geometryHash = HashGeometryInputs(*cfg, brushMask, GUID::Null(), terrain->TerrainDataHandle);
            if (state.GeometryHash == geometryHash ||
                (state.GeometryHash != 0u && state.TimeSinceGeometryRebuild < 0.20f))
                continue;
            state.TimeSinceGeometryRebuild = 0.0f;

            DestroyGeneratedChildren(world, state);

            SurfaceAging::TerrainHeightfieldFrame frame{};
            if (wt)
            {
                frame.Origin = Vector3(static_cast<float>(wt->Position.X),
                                       static_cast<float>(wt->Position.Y),
                                       static_cast<float>(wt->Position.Z));
            }
            frame.SizeX = terrain->SizeX;
            frame.SizeZ = terrain->SizeZ;
            frame.HeightScale = terrain->HeightScale;

            const Vector3 centerWorld(frame.Origin.x + frame.SizeX * 0.5f,
                                      frame.Origin.y,
                                      frame.Origin.z + frame.SizeZ * 0.5f);
            const float32 radius = std::min(std::min(frame.SizeX, frame.SizeZ) * 0.5f,
                                            std::max(cfg->MicroScatter.CullDistanceMeters, 40.0f));

            const auto tufts = SurfaceAging::GenerateTerrainMossTufts(
                tData->Heightfield, frame, *cfg, centerWorld, radius, brushMask);
            for (const auto& tuft : tufts)
            {
                const uint32 spIdx = static_cast<uint32>(tuft.Species) < 5u ? static_cast<uint32>(tuft.Species) : 0u;
                const GUID mossModel = m_MossModelGuids[spIdx];
                if (mossModel.IsNull())
                    continue;
                const ECS::EntityHandle tuftEntity = world.CreateEntity();
                world.AddComponentImmediate(tuftEntity, Components::MakeName("Terrain Moss Tuft"));
                world.AddComponentImmediate(tuftEntity, Components::GeneratedEntity{});
                world.AddComponentImmediate(tuftEntity, Components::Parent{host});
                world.AddComponentImmediate(tuftEntity, MakeLocalTransform(tuft.LocalPosition, tuft.LocalRotation, tuft.Scale));
                world.AddComponentImmediate(tuftEntity, Components::InstanceColor{tuft.Tint});
                Components::MeshRenderer tuftMr{};
                tuftMr.modelAssetGuid.Set(mossModel);
                tuftMr.shadowCasting = Components::ShadowCasting::Off;
                tuftMr.receiveShadows = true;
                tuftMr.RenderLayers = terrain->RenderLayers;
                world.AddComponentImmediate(tuftEntity, tuftMr);
                state.GeneratedChildren.push_back(tuftEntity);
            }

            const auto scatter = SurfaceAging::GenerateTerrainMicroScatter(
                tData->Heightfield, frame, *cfg, centerWorld, radius, brushMask);
            for (const auto& inst : scatter)
            {
                const uint32 kindIdx = static_cast<uint32>(inst.Kind);
                if (kindIdx >= 5u)
                    continue;
                const MeshGPUHandle archetypeHandle = meshReg.FindHandle({m_ScatterMeshGuids[kindIdx], 0u});
                if (!archetypeHandle.IsValid())
                    continue;
                const ECS::EntityHandle sEntity = world.CreateEntity();
                world.AddComponentImmediate(sEntity, Components::MakeName("Terrain Micro Detail"));
                world.AddComponentImmediate(sEntity, Components::GeneratedEntity{});
                world.AddComponentImmediate(sEntity, Components::Parent{host});
                world.AddComponentImmediate(sEntity, MakeLocalTransform(inst.LocalPosition, inst.LocalRotation, inst.Scale));
                world.AddComponentImmediate(sEntity, Components::InstanceColor{inst.Tint});
                Components::MeshRenderer sMr{};
                sMr.modelAssetGuid.Set(m_ScatterMeshGuids[kindIdx]);
                sMr.meshGpuHandleId = archetypeHandle.id;
                sMr.materialAssetGuid.Set(m_ScatterMaterialGuid);
                sMr.shadowCasting = Components::ShadowCasting::On;
                sMr.receiveShadows = true;
                sMr.RenderLayers = terrain->RenderLayers;
                world.AddComponentImmediate(sEntity, sMr);
                state.GeneratedChildren.push_back(sEntity);
            }

            SurfaceAgingOverride ov{};
            ov.GeneratedMossTuftCount = static_cast<uint32>(tufts.size());
            ov.GeneratedMicroScatterCount = static_cast<uint32>(scatter.size());
            ov.Active = true;
            if (auto* writeOv = world.GetComponentForWrite<SurfaceAgingOverride>(host))
                *writeOv = ov;
            else
                world.AddComponentImmediate(host, ov);
            state.GeometryHash = geometryHash;
        }
    }
}

} // namespace GameEngine::Engine::Renderer
