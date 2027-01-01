#include "ProcThreeTreeService.h"

#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/Entity.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Mathematics/Vector3.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "ProcThreeTreeNativeBackend.h"
#include "ProcThreeTreeRuntime.h"
#include "ProcThreeTreeRuntimeMaterials.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Utils/TextureUploadHelpers.h"
#include "Types/Fnv1a.h"
#include "Types/StringId.h"

#include <glm/geometric.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <string>
#include <vector>

namespace GameEngine::ProcThreeTree
{
namespace
{

constexpr StringId kAlbedoSlot = HashStringId("albedoMap");
constexpr StringId kNormalSlot = HashStringId("normalMap");
constexpr StringId kMetalRoughSlot = HashStringId("metallicRoughnessMap");

GUID VariantMeshKey(uint64_t hash)
{
    return GUID::Derive(GUID::Null(), "package/procthreetree/variant-mesh/" + std::to_string(hash));
}

GUID VariantMaterialKey(uint32_t slot, const char* part)
{
    return GUID::Derive(GUID::Null(), "package/procthreetree/variant-mat/" + std::to_string(slot) + "/" + part);
}

const char* LodProfileName(Components::ProcThreeTreeLodProfile profile)
{
    switch (profile)
    {
    case Components::ProcThreeTreeLodProfile::Game: return "game";
    case Components::ProcThreeTreeLodProfile::Mobile: return "mobile";
    case Components::ProcThreeTreeLodProfile::Balanced:
    default: return "balanced";
    }
}

/// Ensures a valid full mip chain down to 1x1 from upstream RGBA8 mips.
std::vector<GeneratedMip> BuildCompleteMipChain(const GeneratedTexture& tex)
{
    std::vector<GeneratedMip> chain = tex.Mips;
    if (chain.empty())
        return chain;

    // Generate any missing trailing mips down to 1x1 with a 2x2 box filter.
    while (chain.back().Width > 1u || chain.back().Height > 1u)
    {
        const GeneratedMip& prev = chain.back();
        const uint32_t nextW = std::max(1u, prev.Width / 2u);
        const uint32_t nextH = std::max(1u, prev.Height / 2u);
        GeneratedMip next{};
        next.Width = nextW;
        next.Height = nextH;
        next.Data.resize(static_cast<size_t>(nextW) * nextH * 4u);
        for (uint32_t y = 0; y < nextH; ++y)
        {
            for (uint32_t x = 0; x < nextW; ++x)
            {
                uint32_t sum[4] = {0, 0, 0, 0};
                uint32_t count = 0;
                for (uint32_t dy = 0; dy < 2; ++dy)
                {
                    const uint32_t sy = std::min(prev.Height - 1u, y * 2u + dy);
                    for (uint32_t dx = 0; dx < 2; ++dx)
                    {
                        const uint32_t sx = std::min(prev.Width - 1u, x * 2u + dx);
                        const size_t si = (static_cast<size_t>(sy) * prev.Width + sx) * 4u;
                        for (int c = 0; c < 4; ++c)
                            sum[c] += prev.Data[si + c];
                        ++count;
                    }
                }
                const size_t di = (static_cast<size_t>(y) * nextW + x) * 4u;
                for (int c = 0; c < 4; ++c)
                    next.Data[di + c] = static_cast<uint8_t>(sum[c] / std::max(1u, count));
            }
        }
        chain.push_back(std::move(next));
    }
    return chain;
}

Rendering::TextureHandle UploadGeneratedTexture(Engine::Renderer::RenderServices& renderServices,
                                                const GeneratedTexture& tex,
                                                const char* debugName, bool keepMipCount = false)
{
    if (tex.Mips.empty() || tex.Width == 0 || tex.Height == 0)
        return {};
    std::vector<GeneratedMip> chain;
    if (!keepMipCount)
        chain = BuildCompleteMipChain(tex);
    const auto& levels = keepMipCount ? tex.Mips : chain;
    std::vector<Rendering::TextureMipUploadEntry> entries;
    entries.reserve(levels.size());
    for (const GeneratedMip& mip : levels)
    {
        Rendering::TextureMipUploadEntry e{};
        e.Pixels = mip.Data.data();
        e.SizeBytes = mip.Data.size();
        e.Width = mip.Width;
        e.Height = mip.Height;
        entries.push_back(e);
    }
    const Rendering::TextureFormat fmt =
        tex.Srgb ? Rendering::TextureFormat::RGBA8_SRGB : Rendering::TextureFormat::RGBA8_UNORM;
    std::string refusal;
    Rendering::TextureHandle handle =
        renderServices.Textures().CreateTextureFromMips(fmt, entries, debugName, refusal);
    if (!handle.IsValid() && !refusal.empty())
        Logger::Log::Warning("[ProcThreeTree] Texture upload refused ({}): {}", debugName, refusal);
    return handle;
}

void ApplyWindToMaterial(Engine::Renderer::Material* mat,
                         const Mathematics::Vector3& windVec, float strengthScale,
                         float speed, float flutter, float height, float baseY,
                         bool useSceneWindVolumes)
{
    if (!mat)
        return;
    const float ws[4] = {windVec.x, windVec.y, windVec.z, strengthScale};
    const float wp[4] = {std::max(0.0f, speed), std::max(0.0f, flutter), std::max(0.25f, height), baseY};
    mat->SetVector(HashStringId("windStrength"), ws, 4u);
    mat->SetVector(HashStringId("windParams"), wp, 4u);
    mat->SetFloat(HashStringId("useSceneWindVolumes"), useSceneWindVolumes ? 1.0f : 0.0f);
}

void ApplyWindToDocument(MaterialDocument& doc,
                         const Mathematics::Vector3& windVec, float strengthScale,
                         float speed, float flutter, float height, float baseY,
                         bool useSceneWindVolumes, bool allowRootPin)
{
    doc.vertexModifier = "VertexModifiers/procthreetree_wind.glsl";
    doc.properties["windStrength"] = std::vector<float>{windVec.x, windVec.y, windVec.z, strengthScale};
    doc.properties["windParams"] = std::vector<float>{
        std::max(0.0f, speed),
        std::max(0.0f, flutter),
        std::max(0.25f, height),
        baseY};
    doc.properties["useSceneWindVolumes"] = useSceneWindVolumes ? 1.0f : 0.0f;
    doc.properties["allowRootPin"] = allowRootPin ? 1.0f : 0.0f;
}

void BindTextureSet(Engine::Renderer::RenderServices& rs,
                    Engine::Renderer::Material* mat,
                    Rendering::TextureHandle albedo,
                    Rendering::TextureHandle normal,
                    Rendering::TextureHandle orm,
                    bool coverageKept)
{
    if (!mat)
        return;
    if (albedo.IsValid())
    {
        rs.Textures().BindMaterialTexture(mat, kAlbedoSlot, albedo);
        mat->SetAlbedoCoverageKept(coverageKept);
    }
    if (normal.IsValid())
        rs.Textures().BindMaterialTexture(mat, kNormalSlot, normal);
    if (orm.IsValid())
        rs.Textures().BindMaterialTexture(mat, kMetalRoughSlot, orm);
}

void UnbindTextureSlot(Engine::Renderer::RenderServices& rs,
                       Engine::Renderer::Material* mat,
                       const GUID& matGuid,
                       StringId slot,
                       Rendering::TextureHandle handle)
{
    if (!handle.IsValid() || !mat)
        return;
    rs.Textures().RestoreMaterialTextureBinding(mat, matGuid, slot);
}

void CopyTextureHandlesFromSet(ProcThreeTreeVariant& dst, const ProcThreeTreeTextureSet& src)
{
    dst.BarkAlbedo = src.BarkAlbedo;
    dst.BarkNormal = src.BarkNormal;
    dst.BarkOrm = src.BarkOrm;
    dst.CutAlbedo = src.CutAlbedo;
    dst.CutNormal = src.CutNormal;
    dst.CutOrm = src.CutOrm;
    dst.LeafAlbedo = src.LeafAlbedo;
    dst.LeafNormal = src.LeafNormal;
    dst.LeafOrm = src.LeafOrm;
    dst.LeafCoverageKept = src.LeafCoverageKept;
}

void ClearBorrowedTextureHandles(ProcThreeTreeVariant& v)
{
    v.BarkAlbedo = {};
    v.BarkNormal = {};
    v.BarkOrm = {};
    v.CutAlbedo = {};
    v.CutNormal = {};
    v.CutOrm = {};
    v.LeafAlbedo = {};
    v.LeafNormal = {};
    v.LeafOrm = {};
    v.LeafCoverageKept = false;
}

uint64_t HashFloatBits(uint64_t h, float v)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

uint64_t ComputeMaterialPropsHash(const GeneratedAsset& asset, bool hasCutWood)
{
    uint64_t h = Hashing::Fnv1a64(asset.Species.data(), asset.Species.size());
    h = Hashing::HashCombine(h, Hashing::Fnv1a64(asset.Kind.data(), asset.Kind.size()));
    h = Hashing::HashCombine(h, hasCutWood ? 1ull : 0ull);
    h = HashFloatBits(h, asset.MatParams.BarkDepth);
    h = HashFloatBits(h, asset.MatParams.MineralClarity);
    h = HashFloatBits(h, asset.MatParams.MineralPages);
    h = HashFloatBits(h, asset.MatParams.MineralFacets);
    h = Hashing::HashCombine(h, asset.MatParams.HasVertexColorsWood ? 1ull : 0ull);
    h = Hashing::HashCombine(h, asset.MatParams.HasVertexColorsFoliage ? 1ull : 0ull);
    h = Hashing::HashCombine(h, asset.MatParams.IsCard ? 1ull : 0ull);
    h = Hashing::HashCombine(h, asset.MatParams.PixelArt ? 1ull : 0ull);
    h = Hashing::HashCombine(h, asset.MatParams.FixedBase ? 1ull : 0ull);
    h = Hashing::HashCombine(h, asset.MatParams.Unlit ? 1ull : 0ull);
    h = HashFloatBits(h, asset.MatParams.LeafOpacity);
    h = HashFloatBits(h, asset.MatParams.AlphaCutoff);
    h = HashFloatBits(h, asset.MatParams.LeafTransmission);
    h = HashFloatBits(h, asset.MatParams.UndersideMix);
    h = HashFloatBits(h, asset.MatParams.UnderColour[0]);
    h = HashFloatBits(h, asset.MatParams.UnderColour[1]);
    h = HashFloatBits(h, asset.MatParams.UnderColour[2]);
    h = HashFloatBits(h, asset.MatParams.PetalUvMode);
    h = Hashing::HashCombine(h, asset.MatParams.BothFaces ? 1ull : 0ull);
    h = Hashing::HashCombine(h, asset.MatParams.DisableLeafFlutter ? 1ull : 0ull);
    return h == 0 ? 1ull : h;
}

} // namespace

void ResetComponentRuntimeFields(Components::ProcThreeTree& comp)
{
    comp.RuntimeVariantHash = 0;
    comp.RuntimeMeshGuid.fill(0u);
    comp.RuntimeCombinedMeshHandleId = 0;
    comp.RuntimeWoodMeshHandleId = 0;
    comp.RuntimeCutWoodMeshHandleId = 0;
    comp.RuntimeFoliageMeshHandleId = 0;
    comp.RuntimeWoodInstanceIndex = Components::ProcThreeTree::kInvalidInstanceIndex;
    comp.RuntimeCutWoodInstanceIndex = Components::ProcThreeTree::kInvalidInstanceIndex;
    comp.RuntimeFoliageInstanceIndex = Components::ProcThreeTree::kInvalidInstanceIndex;
    comp.RuntimeVertexCount = 0;
    comp.RuntimeTriangleCount = 0;
    comp.RuntimeLeafCount = 0;
}

void SyncComponentRuntimeFields(Components::ProcThreeTree& comp,
                                const ProcThreeTreeRuntimeState& state,
                                const ProcThreeTreeVariant& variant)
{
    comp.RuntimeVariantHash = state.VariantHash;
    comp.RuntimeCombinedMeshHandleId = state.CombinedMeshHandleId;
    comp.RuntimeWoodMeshHandleId = state.WoodMeshHandleId;
    comp.RuntimeCutWoodMeshHandleId = state.CutWoodMeshHandleId;
    comp.RuntimeFoliageMeshHandleId = state.FoliageMeshHandleId;
    comp.RuntimeWoodInstanceIndex = state.WoodInstanceIndex;
    comp.RuntimeCutWoodInstanceIndex = state.CutWoodInstanceIndex;
    comp.RuntimeFoliageInstanceIndex = state.FoliageInstanceIndex;
    std::copy(state.MeshGuid.GetData().begin(), state.MeshGuid.GetData().end(), comp.RuntimeMeshGuid.begin());
    comp.RuntimeVertexCount = variant.VertexCount;
    comp.RuntimeTriangleCount = variant.TriangleCount;
    comp.RuntimeLeafCount = variant.LeafCount;
}

void SyncComponentRuntimeFields(Components::ProcThreeTree& comp,
                                const ProcThreeTreeRuntimeState& state,
                                const ProcThreeTreeRenderInfo& info)
{
    comp.RuntimeVariantHash = state.VariantHash;
    comp.RuntimeCombinedMeshHandleId = state.CombinedMeshHandleId;
    comp.RuntimeWoodMeshHandleId = state.WoodMeshHandleId;
    comp.RuntimeCutWoodMeshHandleId = state.CutWoodMeshHandleId;
    comp.RuntimeFoliageMeshHandleId = state.FoliageMeshHandleId;
    comp.RuntimeWoodInstanceIndex = state.WoodInstanceIndex;
    comp.RuntimeCutWoodInstanceIndex = state.CutWoodInstanceIndex;
    comp.RuntimeFoliageInstanceIndex = state.FoliageInstanceIndex;
    std::copy(state.MeshGuid.GetData().begin(), state.MeshGuid.GetData().end(), comp.RuntimeMeshGuid.begin());
    comp.RuntimeVertexCount = info.VertexCount;
    comp.RuntimeTriangleCount = info.TriangleCount;
    comp.RuntimeLeafCount = info.LeafCount;
}

uint64_t ComputeComponentSettingsHash(const Components::ProcThreeTree& comp)
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, comp.GenerateLODs ? 1ull : 0ull);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(comp.LodProfile));
    h = Hashing::HashCombine(h, comp.GenerateColliders ? 1ull : 0ull);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(comp.ColliderMode));
    h = Hashing::HashCombine(h, comp.WindEnabled ? 1ull : 0ull);
    h = Hashing::HashCombine(h, comp.UseSceneWindVolumes ? 1ull : 0ull);
    h = HashFloatBits(h, comp.WindStrength);
    h = HashFloatBits(h, comp.WindSpeed);
    h = HashFloatBits(h, comp.WindFlutter);
    h = HashFloatBits(h, comp.WindDirectionDeg);
    return h == 0 ? 1ull : h;
}

uint64_t ComputeGeometryHash(const Components::ProcThreeTree& comp, const std::string& recipeJson)
{
    uint64_t h = Hashing::Fnv1a64(recipeJson.data(), recipeJson.size());
    h = Hashing::HashCombine(h, comp.GenerateLODs ? 1ull : 0ull);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(comp.LodProfile));
    h = Hashing::HashCombine(h, comp.GenerateColliders ? 1ull : 0ull);
    h = Hashing::HashCombine(h, static_cast<uint64_t>(comp.ColliderMode));
    return h == 0 ? 1ull : h;
}

uint64_t ComputeTextureHash(const std::string& recipeJson)
{
    nlohmann::json parsed = nlohmann::json::parse(recipeJson, nullptr, false);
    if (!parsed.is_object())
    {
        const uint64_t raw = Hashing::Fnv1a64(recipeJson.data(), recipeJson.size());
        return raw == 0 ? 1ull : raw;
    }

    static constexpr const char* kNonTextureKeys[] = {
        // Pure geometry keys
        "height", "radius", "width", "depth", "lean", "bend", "spread", "lift",
        "twist", "droop", "curveRes", "ringRes", "trunkNoise", "trunkNoiseScale",
        "trunkSmooth", "flare", "surfaceRoots", "irregularity", "branches", "forks",
        "start", "tipRadius", "density", "leafSize", "stemCount", "stemThickness",
        "branchCount", "subBranches", "bladeCount", "bladeScale", "coastalExposure",
        "windAngle", "frondWidth", "frondArch", "unfurl", "planes", "prairieMesh",
        "sterile", "arching", "roundness", "fractures", "heightCap", "widthCap",
        "depthCap", "vigour", "heightMode", "branchSketch", "deadStubs", "epiphytes", "branchCollarWeld", "branchCollarWeldRadius", "rootSite",
        "cutAngle", "cutBranches", "leafLow", "leafHigh", "regrowthYears",
        "cardLeaves", "cardFan", "cardSplits", "cardThickness", "cardRelief",
        "cardAlignment", "cardVariation", "cardDistribution", "cardDroop",
        "amount", "size",
        // Pure material shader-uniform keys (never baked into generated textures)
        "transmission", "undersideMix", "underside", "leafOpacity",
    };
    // A sprite atlas includes the silhouette, so density and size also invalidate its paint.
    if (!parsed.contains("specimen"))
    {
        for (const char* key : kNonTextureKeys)
            parsed.erase(key);
    }

    if (auto it = parsed.find("cutHeight"); it != parsed.end())
    {
        const double cutVal = it->is_number() ? it->get<double>() : 0.0;
        parsed.erase(it);
        parsed["_hasCut"] = (cutVal > 0.001);
    }

    const std::string canonical = parsed.dump();
    const uint64_t h = Hashing::Fnv1a64(canonical.data(), canonical.size());
    return h == 0 ? 1ull : h;
}

uint64_t ComputeVariantHash(const Components::ProcThreeTree& comp, const std::string& recipeJson)
{
    uint64_t h = ComputeGeometryHash(comp, recipeJson);
    h = Hashing::HashCombine(h, comp.WindEnabled ? 1ull : 0ull);
    h = Hashing::HashCombine(h, comp.UseSceneWindVolumes ? 1ull : 0ull);
    uint32_t bits = 0;
    std::memcpy(&bits, &comp.WindStrength, sizeof(bits));
    h = Hashing::HashCombine(h, bits);
    std::memcpy(&bits, &comp.WindSpeed, sizeof(bits));
    h = Hashing::HashCombine(h, bits);
    std::memcpy(&bits, &comp.WindFlutter, sizeof(bits));
    h = Hashing::HashCombine(h, bits);
    std::memcpy(&bits, &comp.WindDirectionDeg, sizeof(bits));
    h = Hashing::HashCombine(h, bits);
    return h == 0 ? 1ull : h;
}

ProcThreeTreeService& ProcThreeTreeService::Get()
{
    static ProcThreeTreeService instance;
    return instance;
}

void ProcThreeTreeService::Initialize(Engine::Renderer::RenderServices* renderServices)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_RenderServices = renderServices;
    m_Initialized = true;
}

void ProcThreeTreeService::Shutdown()
{
    StopWorker();
    Engine::Renderer::RenderServices* rs = nullptr;
    FastHashMap<RuntimeKey, ProcThreeTreeRuntimeState, RuntimeKeyHash> remainingRuntimes;
    FlatMap<uint64_t, ProcThreeTreeVariant> remainingVariants;
    FastHashMap<RuntimeKey, ProcThreeTreeVariant, RuntimeKeyHash> remainingPreviews;
    FlatMap<uint64_t, ProcThreeTreeTextureSet> remainingTextureSets;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        rs = m_RenderServices;
        m_RenderServices = nullptr;
        m_Initialized = false;
        remainingRuntimes.swap(m_Runtimes);
        remainingVariants = std::move(m_Variants);
        remainingPreviews.swap(m_PreviewVariants);
        remainingTextureSets = std::move(m_TextureSets);
        m_Variants.Clear();
        m_Inputs.Clear();
        m_TextureSets.Clear();
        m_PreviewInputs.clear();
        m_InteractivePreviews.clear();
        m_InFlightHashes.clear();
        m_FreeSlots.clear();
        m_NextSlot = 0;
        m_SweepTick = 0;
        m_BuildCount = 0;
        m_TextureUploadCount = 0;
        m_DeviceRebuildGeneration = 0;
        m_PendingCasterChanges.Clear();
    }

    if (rs)
    {
        std::vector<Engine::Renderer::ShadowCasterChangeSphere> ignored;
        for (auto& [key, state] : remainingRuntimes)
            ReleasePartInstances(*rs, state, ignored);
        for (auto& [key, variant] : remainingPreviews)
            FreeVariantResources(rs, variant);
        for (auto& [hash, variant] : remainingVariants)
            FreeVariantResources(rs, variant);
        for (auto& [texHash, texSet] : remainingTextureSets)
            DiscardTextureSetResources(rs, texSet);
    }
}

void ProcThreeTreeService::EnsureWorkerStartedLocked()
{
    if (!m_WorkerThreads.empty())
        return;
    m_WorkerStop = false;
    const unsigned int hw = std::thread::hardware_concurrency();
    const std::size_t threadCount = std::clamp<std::size_t>(hw / 2u, 2u, 4u);
    m_WorkerThreads.reserve(threadCount);
    for (std::size_t i = 0; i < threadCount; ++i)
        m_WorkerThreads.emplace_back(&ProcThreeTreeService::WorkerLoop, this);
}

void ProcThreeTreeService::StopWorker()
{
    {
        std::lock_guard<std::mutex> wlock(m_WorkerMutex);
        m_WorkerStop = true;
        m_PendingAsyncBuilds.clear();
        m_LatestRequestedTags.clear();
        m_InFlightEntities.clear();
        m_CompletedAsyncBuilds.clear();
        m_PendingVariantBuilds.Clear();
        m_InFlightVariantHashes.Clear();
        m_CompletedVariantBuilds.Clear();
    }
    m_HasIdleResources.store(false, std::memory_order_relaxed);
    m_CompletedVariantBuildCount.store(0u, std::memory_order_release);
    m_WorkerCv.notify_all();
    for (std::thread& t : m_WorkerThreads)
    {
        if (t.joinable())
            t.join();
    }
    m_WorkerThreads.clear();
}

void ProcThreeTreeService::WorkerLoop()
{
    while (true)
    {
        bool isVariantBuild = false;
        RuntimeKey key{};
        AsyncBuildRequest req{};
        uint64_t reqTag = 0;
        {
            std::unique_lock<std::mutex> wlock(m_WorkerMutex);
            m_WorkerCv.wait(wlock, [this] {
                if (m_WorkerStop)
                    return true;
                for (const auto& [pendingKey, pendingReq] : m_PendingAsyncBuilds)
                {
                    (void)pendingReq;
                    if (!m_InFlightEntities.contains(pendingKey))
                        return true;
                }
                if (!m_PendingVariantBuilds.Empty())
                    return true;
                return false;
            });
            if (m_WorkerStop)
                return;
            auto chosen = m_PendingAsyncBuilds.end();
            for (auto it = m_PendingAsyncBuilds.begin(); it != m_PendingAsyncBuilds.end(); ++it)
            {
                if (!m_InFlightEntities.contains(it->first))
                {
                    chosen = it;
                    break;
                }
            }
            if (chosen != m_PendingAsyncBuilds.end())
            {
                key = chosen->first;
                req = std::move(chosen->second);
                m_PendingAsyncBuilds.erase(chosen);
                m_InFlightEntities.insert(key);
                if (auto tagIt = m_LatestRequestedTags.find(key); tagIt != m_LatestRequestedTags.end())
                    reqTag = tagIt->second;
            }
            else if (!m_PendingVariantBuilds.Empty())
            {
                isVariantBuild = true;
                auto vit = m_PendingVariantBuilds.begin();
                const uint64_t hash = vit->first;
                req = std::move(vit->second);
                m_PendingVariantBuilds.Erase(hash);
                m_InFlightVariantHashes.InsertOrAssign(hash, uint8_t{1});
            }
            else
            {
                continue;
            }
        }

        GenerationOptions opts{};
        opts.GenerateLODs = req.InteractivePreview ? false : req.Inputs.GenerateLODs;
        opts.LodProfile = LodProfileName(req.Inputs.LodProfile);
        opts.GenerateColliders = req.InteractivePreview ? false : req.Inputs.GenerateColliders;
        opts.ColliderMode = (req.Inputs.ColliderMode == Components::ProcThreeTreeColliderMode::Branches)
                                ? "branches"
                                : "trunk";
        opts.AnimatePlantCycle = true;
        opts.GenerateMaps = req.GenerateMaps;

        AsyncBuildResult result{};
        result.WorldId = req.WorldId;
        result.Entity = req.Entity;
        result.DesiredHash = req.DesiredHash;
        result.InteractivePreview = req.InteractivePreview;
        result.GeneratedMaps = req.GenerateMaps;

        std::string error;
        if (ProcThreeTreeRuntime::Get().GenerateAsset(req.Inputs.RecipeJson, opts, result.Asset, error))
        {
            result.Succeeded = true;
        }
        else
        {
            Logger::Log::Warning("[ProcThreeTree] Async generation failed: {}", error);
        }

        bool notifyNext = false;
        {
            std::lock_guard<std::mutex> wlock(m_WorkerMutex);
            if (isVariantBuild)
            {
                m_InFlightVariantHashes.Erase(req.DesiredHash);
                if (!m_WorkerStop && result.Succeeded)
                {
                    m_CompletedVariantBuilds.InsertOrAssign(req.DesiredHash, std::move(result));
                    m_CompletedVariantBuildCount.fetch_add(1u, std::memory_order_release);
                }
                notifyNext = !m_PendingAsyncBuilds.empty() || !m_PendingVariantBuilds.Empty();
            }
            else
            {
                m_InFlightEntities.erase(key);
                if (!m_WorkerStop)
                {
                    auto tagIt = m_LatestRequestedTags.find(key);
                    const bool stillLatest = (tagIt == m_LatestRequestedTags.end() || tagIt->second == reqTag);
                    if (stillLatest && !m_PendingAsyncBuilds.contains(key))
                        m_CompletedAsyncBuilds.insert_or_assign(key, std::move(result));
                    notifyNext = m_PendingAsyncBuilds.contains(key) || !m_PendingVariantBuilds.Empty();
                }
            }
        }
        if (notifyNext)
            m_WorkerCv.notify_one();
    }
}

void ProcThreeTreeService::SetInteractivePreview(uint64_t worldId, ECS::EntityHandle entity,
                                                 bool active, bool affectsTextures)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const RuntimeKey key{worldId, entity.Bits()};
    if (active)
        m_InteractivePreviews[key] = InteractivePreviewState{true, affectsTextures};
    else
        m_InteractivePreviews.erase(key);
}

bool ProcThreeTreeService::IsInteractivePreview(uint64_t worldId, ECS::EntityHandle entity,
                                                  bool* outAffectsTextures) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    auto it = m_InteractivePreviews.find(RuntimeKey{worldId, entity.Bits()});
    if (it == m_InteractivePreviews.end() || !it->second.Active)
    {
        if (outAffectsTextures)
            *outAffectsTextures = true;
        return false;
    }
    if (outAffectsTextures)
        *outAffectsTextures = it->second.AffectsTextures;
    return true;
}

bool ProcThreeTreeService::TryUpdateWindInPlace(uint64_t worldId, ECS::EntityHandle entity,
                                                ProcThreeTreeRuntimeState& state,
                                                uint64_t desiredHash,
                                                const Components::ProcThreeTree& comp,
                                                const std::string& recipeJson)
{
    if (state.VariantHash == 0)
        return false;

    std::lock_guard<std::mutex> lock(m_Mutex);
    const RuntimeKey key{worldId, entity.Bits()};
    ProcThreeTreeVariant* variant = nullptr;
    VariantBuildInputs* inputs = nullptr;

    if (state.IsPreview)
    {
        auto vit = m_PreviewVariants.find(key);
        auto iit = m_PreviewInputs.find(key);
        if (vit != m_PreviewVariants.end() && iit != m_PreviewInputs.end())
        {
            variant = &vit->second;
            inputs = &iit->second;
        }
    }
    else
    {
        ProcThreeTreeVariant* v = m_Variants.Find(state.VariantHash);
        VariantBuildInputs* inp = m_Inputs.Find(state.VariantHash);
        if (v && inp && v->RefCount == 1u && m_Variants.Find(desiredHash) == nullptr)
        {
            variant = v;
            inputs = inp;
        }
    }

    if (!variant || !inputs || !m_RenderServices)
        return false;

    // Only pure wind parameters may take the zero-rebuild uniform fast-path.
    if (inputs->RecipeJson != recipeJson ||
        inputs->GenerateLODs != comp.GenerateLODs ||
        inputs->LodProfile != comp.LodProfile ||
        inputs->GenerateColliders != comp.GenerateColliders ||
        inputs->ColliderMode != comp.ColliderMode)
        return false;

    auto* woodMat = m_RenderServices->Materials().Registry().Find(variant->WoodMaterialGuid);
    auto* cutMat = m_RenderServices->Materials().Registry().Find(variant->CutWoodMaterialGuid);
    auto* leafMat = m_RenderServices->Materials().Registry().Find(variant->FoliageMaterialGuid);
    if (!woodMat && !leafMat)
        return false;

    const float angleRad = comp.WindDirectionDeg * (std::numbers::pi_v<float> / 180.0f);
    const bool enableWind = comp.WindEnabled && !variant->IsRigid && comp.WindStrength > 0.0001f;
    const float scale = enableWind ? comp.WindStrength : 0.0f;
    const float woodWindScale = variant->IsGrassTile ? 0.0f : scale;
    const Mathematics::Vector3 windVec(std::cos(angleRad) * scale, 0.0f, -std::sin(angleRad) * scale);
    const Mathematics::Vector3 woodWindVec(
        std::cos(angleRad) * woodWindScale, 0.0f, -std::sin(angleRad) * woodWindScale);
    const float baseY = std::max(0.0f, variant->Bounds.center.y - variant->Bounds.halfExtents.y);
    const float topY = variant->Bounds.center.y + variant->Bounds.halfExtents.y;
    const float height = std::max(0.25f, topY - baseY);

    ApplyWindToMaterial(woodMat, woodWindVec, woodWindScale, comp.WindSpeed, 0.0f, height, baseY,
                        comp.UseSceneWindVolumes && !variant->IsGrassTile);
    ApplyWindToMaterial(cutMat, woodWindVec, woodWindScale, comp.WindSpeed, 0.0f, height, baseY,
                        comp.UseSceneWindVolumes && !variant->IsGrassTile);
    ApplyWindToMaterial(leafMat, windVec, scale, comp.WindSpeed,
                        variant->DisableLeafFlutter ? 0.0f : comp.WindFlutter, height, baseY,
                        comp.UseSceneWindVolumes);

    inputs->WindEnabled = comp.WindEnabled;
    inputs->UseSceneWindVolumes = comp.UseSceneWindVolumes;
    inputs->WindStrength = comp.WindStrength;
    inputs->WindSpeed = comp.WindSpeed;
    inputs->WindFlutter = comp.WindFlutter;
    inputs->WindDirectionDeg = comp.WindDirectionDeg;

    if (!state.IsPreview)
    {
        const uint64_t oldHash = state.VariantHash;
        ProcThreeTreeVariant movedVariant = *variant;
        VariantBuildInputs movedInputs = *inputs;
        movedVariant.Hash = desiredHash;
        m_Variants.Erase(oldHash);
        m_Inputs.Erase(oldHash);
        m_Variants.InsertOrAssign(desiredHash, movedVariant);
        m_Inputs.InsertOrAssign(desiredHash, std::move(movedInputs));
    }
    else
    {
        variant->Hash = desiredHash;
    }

    state.VariantHash = desiredHash;
    return true;
}

void ProcThreeTreeService::EnqueueAsyncBuild(uint64_t worldId, ECS::EntityHandle entity,
                                             uint64_t desiredHash,
                                             const Components::ProcThreeTree& comp,
                                             const std::string& recipeJson,
                                             bool interactivePreview, bool generateMaps)
{
    if (!interactivePreview)
    {
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (m_Variants.Find(desiredHash) != nullptr)
                return;
        }
        std::lock_guard<std::mutex> wlock(m_WorkerMutex);
        if (m_PendingVariantBuilds.Find(desiredHash) != nullptr ||
            m_InFlightVariantHashes.Find(desiredHash) != nullptr ||
            m_CompletedVariantBuilds.Find(desiredHash) != nullptr)
            return;
        AsyncBuildRequest req{};
        req.WorldId = worldId;
        req.Entity = entity;
        req.DesiredHash = desiredHash;
        req.InteractivePreview = false;
        req.GenerateMaps = generateMaps;
        req.Inputs.RecipeJson = recipeJson;
        req.Inputs.GenerateLODs = comp.GenerateLODs;
        req.Inputs.LodProfile = comp.LodProfile;
        req.Inputs.GenerateColliders = comp.GenerateColliders;
        req.Inputs.ColliderMode = comp.ColliderMode;
        req.Inputs.WindEnabled = comp.WindEnabled;
        req.Inputs.UseSceneWindVolumes = comp.UseSceneWindVolumes;
        req.Inputs.WindStrength = comp.WindStrength;
        req.Inputs.WindSpeed = comp.WindSpeed;
        req.Inputs.WindFlutter = comp.WindFlutter;
        req.Inputs.WindDirectionDeg = comp.WindDirectionDeg;
        EnsureWorkerStartedLocked();
        m_PendingVariantBuilds.InsertOrAssign(desiredHash, std::move(req));
        m_WorkerCv.notify_one();
        return;
    }

    const RuntimeKey key{worldId, entity.Bits()};
    const uint64_t tag = desiredHash ^ 0x1000000000000000ull
                                     ^ (generateMaps ? 0x2000000000000000ull : 0ull);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_InFlightHashes.find(key);
        if (it != m_InFlightHashes.end() && it->second == tag)
            return;
        m_InFlightHashes[key] = tag;
    }

    AsyncBuildRequest req{};
    req.WorldId = worldId;
    req.Entity = entity;
    req.DesiredHash = desiredHash;
    req.InteractivePreview = true;
    req.GenerateMaps = generateMaps;
    req.Inputs.RecipeJson = recipeJson;
    req.Inputs.GenerateLODs = comp.GenerateLODs;
    req.Inputs.LodProfile = comp.LodProfile;
    req.Inputs.GenerateColliders = comp.GenerateColliders;
    req.Inputs.ColliderMode = comp.ColliderMode;
    req.Inputs.WindEnabled = comp.WindEnabled;
    req.Inputs.UseSceneWindVolumes = comp.UseSceneWindVolumes;
    req.Inputs.WindStrength = comp.WindStrength;
    req.Inputs.WindSpeed = comp.WindSpeed;
    req.Inputs.WindFlutter = comp.WindFlutter;
    req.Inputs.WindDirectionDeg = comp.WindDirectionDeg;

    {
        std::lock_guard<std::mutex> wlock(m_WorkerMutex);
        EnsureWorkerStartedLocked();
        m_LatestRequestedTags[key] = tag;
        m_PendingAsyncBuilds.insert_or_assign(key, std::move(req));
    }
    m_WorkerCv.notify_one();
}

std::size_t ProcThreeTreeService::CommitCompletedVariantBuilds(std::size_t maxCount)
{
    std::vector<std::pair<uint64_t, AsyncBuildResult>> ready;
    // Keep the queue intact until startup selects a renderer or a headless runtime.
    // Hold that choice through publication. UploadVariantFromAsset skips only the GPU work.
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Initialized)
        return 0u;

    {
        std::lock_guard<std::mutex> wlock(m_WorkerMutex);
        if (m_CompletedVariantBuilds.Empty())
            return 0u;
        ready.reserve(maxCount > 0 ? std::min(maxCount, m_CompletedVariantBuilds.Size())
                                   : m_CompletedVariantBuilds.Size());
        for (auto& [hash, res] : m_CompletedVariantBuilds)
        {
            ready.emplace_back(hash, std::move(res));
            if (maxCount > 0 && ready.size() >= maxCount)
                break;
        }
        for (const auto& [hash, _] : ready)
            m_CompletedVariantBuilds.Erase(hash);
    }

    std::size_t committed = 0u;
    for (auto& [hash, res] : ready)
    {
        if (!res.Succeeded || m_Variants.Find(hash) != nullptr)
            continue;
        ProcThreeTreeVariant variant{};
        variant.Hash = hash;
        if (m_FreeSlots.empty())
            variant.Slot = m_NextSlot++;
        else
        {
            variant.Slot = m_FreeSlots.back();
            m_FreeSlots.pop_back();
        }
        variant.RefCount = 0u;
        variant.IdleSinceSweep = m_SweepTick;
        variant.MeshKey = VariantMeshKey(hash);
        variant.WoodMaterialGuid = VariantMaterialKey(variant.Slot, "wood");
        variant.CutWoodMaterialGuid = VariantMaterialKey(variant.Slot, "cutwood");
        variant.FoliageMaterialGuid = VariantMaterialKey(variant.Slot, "foliage");

        VariantBuildInputs inputs{};
        inputs.RecipeJson = res.Asset.RecipeJson;
        inputs.GenerateLODs = (res.Asset.Stats.LodCount > 1u);
        inputs.GenerateColliders = !res.Asset.Colliders.empty();

        UploadVariantFromAsset(variant, inputs, res.Asset, res.GeneratedMaps, nullptr);
        m_Inputs.InsertOrAssign(hash, std::move(inputs));
        m_Variants.InsertOrAssign(hash, variant);
        m_HasIdleResources.store(true, std::memory_order_relaxed);
        ++committed;
    }
    return committed;
}

std::vector<ProcThreeTreeService::AsyncBuildResult> ProcThreeTreeService::TakeCompletedAsyncBuilds(
    uint64_t worldId, std::size_t maxCount)
{
    std::vector<AsyncBuildResult> out;
    std::lock_guard<std::mutex> wlock(m_WorkerMutex);
    for (auto it = m_CompletedAsyncBuilds.begin(); it != m_CompletedAsyncBuilds.end();)
    {
        if (maxCount > 0 && out.size() >= maxCount)
            break;
        if (it->first.WorldId == worldId)
        {
            out.push_back(std::move(it->second));
            it = m_CompletedAsyncBuilds.erase(it);
        }
        else
        {
            ++it;
        }
    }
    return out;
}

ProcThreeTreeVariant ProcThreeTreeService::ApplyAsyncBuildResult(
    const AsyncBuildResult& result,
    ProcThreeTreeRuntimeState& state,
    const Components::ProcThreeTree& comp,
    const std::string& recipeJson)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const RuntimeKey key{result.WorldId, result.Entity.Bits()};
    if (!result.Succeeded || !m_RenderServices)
    {
        m_InFlightHashes.erase(key);
        return {};
    }

    VariantBuildInputs inputs{};
    inputs.RecipeJson = recipeJson;
    inputs.GenerateLODs = result.InteractivePreview ? false : comp.GenerateLODs;
    inputs.LodProfile = comp.LodProfile;
    inputs.GenerateColliders = result.InteractivePreview ? false : comp.GenerateColliders;
    inputs.ColliderMode = comp.ColliderMode;
    inputs.WindEnabled = comp.WindEnabled;
    inputs.UseSceneWindVolumes = comp.UseSceneWindVolumes;
    inputs.WindStrength = comp.WindStrength;
    inputs.WindSpeed = comp.WindSpeed;
    inputs.WindFlutter = comp.WindFlutter;
    inputs.WindDirectionDeg = comp.WindDirectionDeg;

    GeneratedAsset assetCopy = result.Asset;

    if (result.InteractivePreview)
    {
        ProcThreeTreeVariant* prevTexSource = nullptr;
        if (!result.GeneratedMaps)
        {
            if (auto pit = m_PreviewVariants.find(key); pit != m_PreviewVariants.end() &&
                (pit->second.BarkAlbedo.IsValid() || pit->second.LeafAlbedo.IsValid()))
                prevTexSource = &pit->second;
            else if (state.VariantHash != 0)
                prevTexSource = m_Variants.Find(state.VariantHash);
        }

        ProcThreeTreeVariant& preview = m_PreviewVariants[key];
        if (preview.MeshKey.IsNull())
        {
            preview.Slot = 0x80000000u + static_cast<uint32_t>(m_PreviewVariants.size());
            const std::string base = "package/procthreetree/preview/" +
                                     std::to_string(result.WorldId) + "/" +
                                     std::to_string(result.Entity.Bits());
            preview.MeshKey = GUID::Derive(GUID::Null(), base + "/mesh");
            preview.WoodMaterialGuid = GUID::Derive(GUID::Null(), base + "/wood");
            preview.CutWoodMaterialGuid = GUID::Derive(GUID::Null(), base + "/cutwood");
            preview.FoliageMaterialGuid = GUID::Derive(GUID::Null(), base + "/foliage");
        }
        preview.Hash = result.DesiredHash;
        preview.RefCount = 1u;
        UploadVariantFromAsset(preview, inputs, assetCopy, result.GeneratedMaps, prevTexSource);
        m_PreviewInputs[key] = std::move(inputs);

        state.VariantHash = result.DesiredHash;
        state.IsPreview = true;
        state.HasFullMaps = result.GeneratedMaps || (prevTexSource != nullptr);
        state.MeshGuid = preview.MeshKey;
        state.CombinedMeshHandleId = static_cast<uint64_t>(preview.Combined);
        state.WoodMeshHandleId = static_cast<uint64_t>(preview.Wood);
        state.CutWoodMeshHandleId = static_cast<uint64_t>(preview.CutWood);
        state.FoliageMeshHandleId = static_cast<uint64_t>(preview.Foliage);
        return preview;
    }

    // Full-quality result: commit into m_Variants while keeping the preview alive so shared
    // texture-set refcounts never drop to zero during the preview -> commit handoff.
    ProcThreeTreeVariant committed{};
    if (ProcThreeTreeVariant* existing = m_Variants.Find(result.DesiredHash))
    {
        ++existing->RefCount;
        existing->IdleSinceSweep = 0;
        if (!state.IsPreview && state.VariantHash != 0 && state.VariantHash != result.DesiredHash)
        {
            if (ProcThreeTreeVariant* oldV = m_Variants.Find(state.VariantHash); oldV && oldV->RefCount > 0)
            {
                if (--oldV->RefCount == 0)
                    oldV->IdleSinceSweep = m_SweepTick;
            }
        }
        committed = *existing;
    }
    else
    {
        if (!state.IsPreview && state.VariantHash != 0)
        {
            if (ProcThreeTreeVariant* oldV = m_Variants.Find(state.VariantHash); oldV && oldV->RefCount > 0)
            {
                if (--oldV->RefCount == 0)
                    oldV->IdleSinceSweep = m_SweepTick;
            }
        }

        ProcThreeTreeVariant variant{};
        variant.Hash = result.DesiredHash;
        if (m_FreeSlots.empty())
            variant.Slot = m_NextSlot++;
        else
        {
            variant.Slot = m_FreeSlots.back();
            m_FreeSlots.pop_back();
        }
        variant.RefCount = 1u;
        variant.MeshKey = VariantMeshKey(result.DesiredHash);
        variant.WoodMaterialGuid = VariantMaterialKey(variant.Slot, "wood");
        variant.CutWoodMaterialGuid = VariantMaterialKey(variant.Slot, "cutwood");
        variant.FoliageMaterialGuid = VariantMaterialKey(variant.Slot, "foliage");

        const ProcThreeTreeVariant* previewTexFallback = nullptr;
        if (auto pit = m_PreviewVariants.find(key); pit != m_PreviewVariants.end())
            previewTexFallback = &pit->second;
        UploadVariantFromAsset(variant, inputs, assetCopy, result.GeneratedMaps, previewTexFallback);
        m_Inputs.InsertOrAssign(result.DesiredHash, std::move(inputs));
        committed = m_Variants.InsertOrAssign(result.DesiredHash, variant);
    }

    if (auto pit = m_PreviewVariants.find(key); pit != m_PreviewVariants.end())
    {
        const uint64_t previewTexHash = pit->second.TextureHash;
        FreeVariantResources(m_RenderServices, pit->second);
        ReleaseTextureSetLocked(previewTexHash);
        m_PreviewVariants.erase(pit);
        m_PreviewInputs.erase(key);
    }

    m_InFlightHashes.erase(key);
    state.VariantHash = result.DesiredHash;
    state.IsPreview = false;
    state.HasFullMaps = true;
    state.MeshGuid = committed.MeshKey;
    state.CombinedMeshHandleId = static_cast<uint64_t>(committed.Combined);
    state.WoodMeshHandleId = static_cast<uint64_t>(committed.Wood);
    state.CutWoodMeshHandleId = static_cast<uint64_t>(committed.CutWood);
    state.FoliageMeshHandleId = static_cast<uint64_t>(committed.Foliage);
    return committed;
}

void ProcThreeTreeService::ReleasePreviewResources(uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const RuntimeKey key{worldId, entity.Bits()};
    m_InteractivePreviews.erase(key);
    m_InFlightHashes.erase(key);
    if (auto pit = m_PreviewVariants.find(key); pit != m_PreviewVariants.end())
    {
        const uint64_t previewTexHash = pit->second.TextureHash;
        FreeVariantResources(m_RenderServices, pit->second);
        ReleaseTextureSetLocked(previewTexHash);
        m_PreviewVariants.erase(pit);
        m_PreviewInputs.erase(key);
    }
}

ProcThreeTreeVariant ProcThreeTreeService::AcquireVariant(uint64_t hash,
                                                          const Components::ProcThreeTree& comp,
                                                          const std::string& recipeJson)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (ProcThreeTreeVariant* existing = m_Variants.Find(hash))
    {
        ++existing->RefCount;
        existing->IdleSinceSweep = 0;
        return *existing;
    }

    ProcThreeTreeVariant variant{};
    variant.Hash = hash;
    if (m_FreeSlots.empty())
    {
        variant.Slot = m_NextSlot++;
    }
    else
    {
        variant.Slot = m_FreeSlots.back();
        m_FreeSlots.pop_back();
    }
    variant.RefCount = 1;
    variant.MeshKey = VariantMeshKey(hash);
    variant.WoodMaterialGuid = VariantMaterialKey(variant.Slot, "wood");
    variant.CutWoodMaterialGuid = VariantMaterialKey(variant.Slot, "cutwood");
    variant.FoliageMaterialGuid = VariantMaterialKey(variant.Slot, "foliage");

    VariantBuildInputs inputs{};
    inputs.RecipeJson = recipeJson;
    inputs.GenerateLODs = comp.GenerateLODs;
    inputs.LodProfile = comp.LodProfile;
    inputs.GenerateColliders = comp.GenerateColliders;
    inputs.ColliderMode = comp.ColliderMode;
    inputs.WindEnabled = comp.WindEnabled;
    inputs.UseSceneWindVolumes = comp.UseSceneWindVolumes;
    inputs.WindStrength = comp.WindStrength;
    inputs.WindSpeed = comp.WindSpeed;
    inputs.WindFlutter = comp.WindFlutter;
    inputs.WindDirectionDeg = comp.WindDirectionDeg;

    BuildVariant(variant, inputs);
    m_Inputs.InsertOrAssign(hash, std::move(inputs));
    return m_Variants.InsertOrAssign(hash, variant);
}

ProcThreeTreeVariant ProcThreeTreeService::TryAcquireCachedVariant(uint64_t hash)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    ProcThreeTreeVariant* existing = m_Variants.Find(hash);
    if (!existing)
        return {};
    ++existing->RefCount;
    existing->IdleSinceSweep = 0;
    return *existing;
}

void ProcThreeTreeService::ReleaseVariant(uint64_t hash)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    ProcThreeTreeVariant* variant = m_Variants.Find(hash);
    if (!variant || variant->RefCount == 0)
        return;
    if (--variant->RefCount == 0)
    {
        variant->IdleSinceSweep = m_SweepTick;
        m_HasIdleResources.store(true, std::memory_order_relaxed);
    }
}

void ProcThreeTreeService::SweepUnusedVariants()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    ++m_SweepTick;
    constexpr uint64_t kMinCapAgeSweeps = 4u;

    std::vector<uint64_t> toEvict;
    std::vector<std::pair<uint64_t, uint64_t>> remainingIdle;
    for (const auto& [hash, variant] : m_Variants)
    {
        if (variant.RefCount != 0)
            continue;
        if ((m_SweepTick - variant.IdleSinceSweep) >= kZeroRefGraceSweeps)
            toEvict.push_back(hash);
        else
            remainingIdle.emplace_back(variant.IdleSinceSweep, hash);
    }

    if (remainingIdle.size() > kMaxIdleVariants)
    {
        std::sort(remainingIdle.begin(), remainingIdle.end());
        std::size_t remainingCount = remainingIdle.size();
        for (const auto& [idleSince, hash] : remainingIdle)
        {
            if (remainingCount <= kMaxIdleVariants)
                break;
            if ((m_SweepTick - idleSince) < kMinCapAgeSweeps)
                continue;
            toEvict.push_back(hash);
            --remainingCount;
        }
    }

    for (const uint64_t hash : toEvict)
    {
        if (ProcThreeTreeVariant* variant = m_Variants.Find(hash))
        {
            const uint64_t texHash = variant->TextureHash;
            FreeVariantResources(m_RenderServices, *variant);
            ReleaseTextureSetLocked(texHash);
            m_FreeSlots.push_back(variant->Slot);
            m_Variants.Erase(hash);
            m_Inputs.Erase(hash);
        }
    }

    std::vector<uint64_t> texToEvict;
    std::vector<std::pair<uint64_t, uint64_t>> remainingIdleTex;
    for (const auto& [texHash, texSet] : m_TextureSets)
    {
        if (texSet.RefCount != 0)
            continue;
        if ((m_SweepTick - texSet.IdleSinceSweep) >= kZeroRefTexGraceSweeps)
            texToEvict.push_back(texHash);
        else
            remainingIdleTex.emplace_back(texSet.IdleSinceSweep, texHash);
    }
    if (remainingIdleTex.size() > kMaxIdleTextureSets)
    {
        std::sort(remainingIdleTex.begin(), remainingIdleTex.end());
        std::size_t remainingCount = remainingIdleTex.size();
        for (const auto& [idleSince, texHash] : remainingIdleTex)
        {
            if (remainingCount <= kMaxIdleTextureSets)
                break;
            if ((m_SweepTick - idleSince) < kMinCapAgeSweeps)
                continue;
            texToEvict.push_back(texHash);
            --remainingCount;
        }
    }
    for (const uint64_t texHash : texToEvict)
    {
        if (ProcThreeTreeTextureSet* texSet = m_TextureSets.Find(texHash))
        {
            DiscardTextureSetResources(m_RenderServices, *texSet);
            m_TextureSets.Erase(texHash);
        }
    }

    bool anyIdle = false;
    for (const auto& [hash, variant] : m_Variants)
    {
        if (variant.RefCount == 0) { anyIdle = true; break; }
    }
    if (!anyIdle)
    {
        for (const auto& [texHash, texSet] : m_TextureSets)
        {
            if (texSet.RefCount == 0) { anyIdle = true; break; }
        }
    }
    m_HasIdleResources.store(anyIdle, std::memory_order_relaxed);
}

bool ProcThreeTreeService::HasTextureSetLocked(uint64_t textureHash) const
{
    if (textureHash == 0)
        return false;
    const ProcThreeTreeTextureSet* set = m_TextureSets.Find(textureHash);
    return set && (set->BarkAlbedo.IsValid() || set->LeafAlbedo.IsValid());
}

bool ProcThreeTreeService::HasTextureSet(uint64_t textureHash) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return HasTextureSetLocked(textureHash);
}

void ProcThreeTreeService::AcquireTextureSetLocked(uint64_t textureHash)
{
    if (textureHash == 0)
        return;
    if (ProcThreeTreeTextureSet* set = m_TextureSets.Find(textureHash))
    {
        ++set->RefCount;
        set->IdleSinceSweep = 0;
    }
}

void ProcThreeTreeService::ReleaseTextureSetLocked(uint64_t textureHash)
{
    if (textureHash == 0)
        return;
    ProcThreeTreeTextureSet* set = m_TextureSets.Find(textureHash);
    if (!set || set->RefCount == 0)
        return;
    if (--set->RefCount == 0)
    {
        set->IdleSinceSweep = m_SweepTick;
        m_HasIdleResources.store(true, std::memory_order_relaxed);
    }
}

void ProcThreeTreeService::DiscardTextureSetResources(Engine::Renderer::RenderServices* renderServices,
                                                      ProcThreeTreeTextureSet& texSet)
{
    if (renderServices)
    {
        for (Rendering::TextureHandle* handle : {
                 &texSet.BarkAlbedo, &texSet.BarkNormal, &texSet.BarkOrm,
                 &texSet.CutAlbedo, &texSet.CutNormal, &texSet.CutOrm,
                 &texSet.LeafAlbedo, &texSet.LeafNormal, &texSet.LeafOrm})
        {
            if (handle->IsValid())
            {
                renderServices->Textures().DiscardTextureDeferred(*handle);
                *handle = {};
            }
        }
    }
    texSet.LeafCoverageKept = false;
}

ProcThreeTreeVariant ProcThreeTreeService::FindVariant(uint64_t hash)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const ProcThreeTreeVariant* v = m_Variants.Find(hash);
    return v ? *v : ProcThreeTreeVariant{};
}

ProcThreeTreeVariant ProcThreeTreeService::FindRuntimeVariant(uint64_t worldId,
                                                              ECS::EntityHandle entity,
                                                              const ProcThreeTreeRuntimeState& state)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (state.IsPreview)
    {
        auto it = m_PreviewVariants.find(RuntimeKey{worldId, entity.Bits()});
        if (it != m_PreviewVariants.end())
            return it->second;
    }
    const ProcThreeTreeVariant* v = m_Variants.Find(state.VariantHash);
    return v ? *v : ProcThreeTreeVariant{};
}

bool ProcThreeTreeService::FindRuntimeRenderInfo(uint64_t worldId,
                                                 ECS::EntityHandle entity,
                                                 const ProcThreeTreeRuntimeState& state,
                                                 ProcThreeTreeRenderInfo& outInfo) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const ProcThreeTreeVariant* v = nullptr;
    if (state.IsPreview)
    {
        auto it = m_PreviewVariants.find(RuntimeKey{worldId, entity.Bits()});
        if (it != m_PreviewVariants.end())
            v = &it->second;
    }
    else
    {
        v = m_Variants.Find(state.VariantHash);
    }
    if (!v || v->Hash == 0)
        return false;
    outInfo.Hash = v->Hash;
    outInfo.MeshKey = v->MeshKey;
    outInfo.WoodMaterialGuid = v->WoodMaterialGuid;
    outInfo.CutWoodMaterialGuid = v->CutWoodMaterialGuid;
    outInfo.FoliageMaterialGuid = v->FoliageMaterialGuid;
    outInfo.Combined = v->Combined;
    outInfo.Wood = v->Wood;
    outInfo.CutWood = v->CutWood;
    outInfo.Foliage = v->Foliage;
    outInfo.GeometryHash = v->GeometryHash;
    outInfo.IsRigid = v->IsRigid;
    outInfo.IsGrassTile = v->IsGrassTile;
    outInfo.Cycle = v->Cycle;
    outInfo.HasColliders = !v->Colliders.empty();
    outInfo.Bounds = v->Bounds;
    outInfo.VertexCount = v->VertexCount;
    outInfo.TriangleCount = v->TriangleCount;
    outInfo.LeafCount = v->LeafCount;
    return true;
}

std::vector<CapsuleCollider> ProcThreeTreeService::FindRuntimeColliders(uint64_t worldId,
                                                                        ECS::EntityHandle entity,
                                                                        const ProcThreeTreeRuntimeState& state) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const ProcThreeTreeVariant* v = nullptr;
    if (state.IsPreview)
    {
        auto it = m_PreviewVariants.find(RuntimeKey{worldId, entity.Bits()});
        if (it != m_PreviewVariants.end())
            v = &it->second;
    }
    else
    {
        v = m_Variants.Find(state.VariantHash);
    }
    return v ? v->Colliders : std::vector<CapsuleCollider>{};
}

bool ProcThreeTreeService::HasIdleResources() const
{
    return m_HasIdleResources.load(std::memory_order_relaxed);
}

bool ProcThreeTreeService::HasWorkForWorld(uint64_t worldId) const
{
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_PendingCasterChanges.Find(worldId) != nullptr)
            return true;
        for (const auto& [key, _] : m_Runtimes)
        {
            if (key.WorldId == worldId)
                return true;
        }
    }
    if (m_HasIdleResources.load(std::memory_order_relaxed))
        return true;
    std::lock_guard<std::mutex> wlock(m_WorkerMutex);
    if (!m_PendingVariantBuilds.Empty() || !m_InFlightVariantHashes.Empty() || !m_CompletedVariantBuilds.Empty())
        return true;
    for (const auto& [key, _] : m_CompletedAsyncBuilds)
    {
        if (key.WorldId == worldId)
            return true;
    }
    for (const auto& [key, _] : m_PendingAsyncBuilds)
    {
        if (key.WorldId == worldId)
            return true;
    }
    return false;
}

ProcThreeTreeService::VariantCacheStats ProcThreeTreeService::GetCacheStats() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    std::size_t idle = 0;
    for (const auto& [hash, variant] : m_Variants)
    {
        if (variant.RefCount == 0)
            ++idle;
    }
    return VariantCacheStats{m_BuildCount, m_Variants.Size(), idle, m_TextureSets.Size(), m_TextureUploadCount};
}

void ProcThreeTreeService::Refresh(uint64_t deviceRebuildGeneration)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_RenderServices)
        return;
    const bool rebuilt = deviceRebuildGeneration != m_DeviceRebuildGeneration;
    m_DeviceRebuildGeneration = deviceRebuildGeneration;
    if (!rebuilt || deviceRebuildGeneration == 0)
        return;
    std::vector<uint64_t> unusedHashes;
    for (const auto& [hash, variant] : m_Variants)
    {
        if (variant.RefCount == 0)
            unusedHashes.push_back(hash);
    }
    for (const uint64_t hash : unusedHashes)
    {
        if (ProcThreeTreeVariant* variant = m_Variants.Find(hash))
        {
            const uint64_t texHash = variant->TextureHash;
            FreeVariantResources(m_RenderServices, *variant);
            ReleaseTextureSetLocked(texHash);
            m_FreeSlots.push_back(variant->Slot);
            m_Variants.Erase(hash);
            m_Inputs.Erase(hash);
        }
    }
    for (auto& [key, preview] : m_PreviewVariants)
        FreeVariantResources(m_RenderServices, preview);
    m_PreviewVariants.clear();
    m_PreviewInputs.clear();
    for (auto& [hash, variant] : m_Variants)
        FreeVariantResources(m_RenderServices, variant);
    for (auto& [texHash, texSet] : m_TextureSets)
        DiscardTextureSetResources(m_RenderServices, texSet);
    m_TextureSets.Clear();
    for (auto& [hash, variant] : m_Variants)
    {
        if (const VariantBuildInputs* inputs = m_Inputs.Find(hash))
            BuildVariant(variant, *inputs);
    }
}

void ProcThreeTreeService::BuildVariant(ProcThreeTreeVariant& variant, const VariantBuildInputs& inputs)
{
    ++m_BuildCount;

    const uint64_t textureHash = ComputeTextureHash(inputs.RecipeJson);
    const bool haveCachedTex = HasTextureSetLocked(textureHash);

    GenerationOptions opts{};
    opts.GenerateLODs = inputs.GenerateLODs;
    opts.LodProfile = LodProfileName(inputs.LodProfile);
    opts.GenerateColliders = inputs.GenerateColliders;
    opts.ColliderMode = (inputs.ColliderMode == Components::ProcThreeTreeColliderMode::Branches)
                            ? "branches"
                            : "trunk";
    opts.AnimatePlantCycle = true;
    opts.GenerateMaps = !haveCachedTex;

    GeneratedAsset asset{};
    std::string error;
    if (!ProcThreeTreeRuntime::Get().GenerateAsset(inputs.RecipeJson, opts, asset, error))
    {
        Logger::Log::Warning("[ProcThreeTree] Generation failed: {}", error);
        return;
    }
    UploadVariantFromAsset(variant, inputs, asset, !haveCachedTex, nullptr);
}

void ProcThreeTreeService::UploadVariantFromAsset(ProcThreeTreeVariant& variant,
                                                  const VariantBuildInputs& inputs,
                                                  GeneratedAsset& asset,
                                                  bool hasMaps,
                                                  const ProcThreeTreeVariant* reuseTexturesFrom)
{
    variant.Bounds = asset.Bounds;
    variant.VertexCount = static_cast<uint32_t>(asset.Combined.Vertices.size());
    variant.TriangleCount = static_cast<uint32_t>(asset.Combined.Indices.size() / 3u);
    variant.LeafCount = asset.Stats.Leaves;
    variant.IsRigid = asset.MatParams.IsRigid;
    variant.IsGrassTile = (asset.Kind == "grassTile");
    variant.Cycle = {};
    if (asset.Kind == "stylized")
    {
        const PlantCycle cycle = ReadPlantCycle(nlohmann::json::parse(asset.RecipeJson));
        if (cycle.Animated())
            variant.Cycle = cycle;
    }
    variant.DisableLeafFlutter = asset.MatParams.DisableLeafFlutter;
    {
        uint64_t gh = Hashing::Fnv1a64(inputs.RecipeJson.data(), inputs.RecipeJson.size());
        gh = Hashing::HashCombine(gh, inputs.GenerateLODs ? 1ull : 0ull);
        gh = Hashing::HashCombine(gh, static_cast<uint64_t>(inputs.LodProfile));
        gh = Hashing::HashCombine(gh, inputs.GenerateColliders ? 1ull : 0ull);
        gh = Hashing::HashCombine(gh, static_cast<uint64_t>(inputs.ColliderMode));
        variant.GeometryHash = gh == 0 ? 1ull : gh;
    }
    variant.Colliders = std::move(asset.Colliders);

    if (!m_RenderServices)
        return;

    auto& meshes = m_RenderServices->GetMeshGPURegistry();
    variant.Combined = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 0u}, asset.Combined, true);
    if (!asset.Combined.Vertices.empty() && !asset.Combined.Indices.empty())
        variant.CpuSurfaceMesh = std::make_shared<Mesh>(asset.Combined);
    else
        variant.CpuSurfaceMesh.reset();
    variant.Wood = {};
    variant.CutWood = {};
    variant.Foliage = {};
    if (!asset.Wood.Vertices.empty() && !asset.Wood.Indices.empty())
        variant.Wood = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 1u}, asset.Wood);
    if (!asset.Foliage.Vertices.empty() && !asset.Foliage.Indices.empty())
        variant.Foliage = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 2u}, asset.Foliage);
    const uint64_t textureHash = ComputeTextureHash(inputs.RecipeJson);
    ProcThreeTreeTextureSet* cachedTex = m_TextureSets.Find(textureHash);
    const bool hasCutWood = !asset.CutWood.Vertices.empty() && !asset.CutWood.Indices.empty() &&
                            (asset.CutMaps.HasData() ||
                             (cachedTex && cachedTex->CutAlbedo.IsValid()) ||
                             (reuseTexturesFrom && reuseTexturesFrom->CutAlbedo.IsValid()));
    if (hasCutWood)
        variant.CutWood = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 3u}, asset.CutWood);

    // Upload CPU-synthesized PBR textures into the ref-counted texture cache, or reuse cached
    // GPU textures so geometry-only edits (height/size/shape) and shader-uniform edits never
    // recreate or re-attach GPU textures.
    bool uploadedNewTexture = false;
    if (hasMaps && (asset.BarkMaps.HasData() || asset.LeafMaps.HasData() || (hasCutWood && asset.CutMaps.HasData())))
    {
        ProcThreeTreeTextureSet& texSet = m_TextureSets.GetOrInsert(textureHash);
        texSet.TextureHash = textureHash;
        const bool needsBaseMaps = !texSet.BarkAlbedo.IsValid() && !texSet.LeafAlbedo.IsValid() &&
                                   (asset.BarkMaps.HasData() || asset.LeafMaps.HasData());
        if (needsBaseMaps)
        {
            texSet.BarkAlbedo = UploadGeneratedTexture(*m_RenderServices, asset.BarkMaps.Albedo, "ProcThreeTree_BarkAlbedo");
            texSet.BarkNormal = UploadGeneratedTexture(*m_RenderServices, asset.BarkMaps.Normal, "ProcThreeTree_BarkNormal");
            texSet.BarkOrm = UploadGeneratedTexture(*m_RenderServices, asset.BarkMaps.Orm, "ProcThreeTree_BarkORM");
            const bool layered = asset.Kind == "stylized" && asset.MatParams.IsCard;
            texSet.LeafAlbedo = UploadGeneratedTexture(*m_RenderServices, asset.LeafMaps.Albedo,
                                                       "ProcThreeTree_LeafAlbedo", layered);
            texSet.LeafNormal = UploadGeneratedTexture(*m_RenderServices, asset.LeafMaps.Normal, "ProcThreeTree_LeafNormal");
            texSet.LeafOrm = UploadGeneratedTexture(*m_RenderServices, asset.LeafMaps.Orm, "ProcThreeTree_LeafORM");
            texSet.LeafCoverageKept = asset.LeafMaps.Albedo.Mips.size() > 1u;
            ++m_TextureUploadCount;
            uploadedNewTexture = true;
        }
        if (hasCutWood && !texSet.CutAlbedo.IsValid() && asset.CutMaps.HasData())
        {
            texSet.CutAlbedo = UploadGeneratedTexture(*m_RenderServices, asset.CutMaps.Albedo, "ProcThreeTree_CutAlbedo");
            texSet.CutNormal = UploadGeneratedTexture(*m_RenderServices, asset.CutMaps.Normal, "ProcThreeTree_CutNormal");
            texSet.CutOrm = UploadGeneratedTexture(*m_RenderServices, asset.CutMaps.Orm, "ProcThreeTree_CutORM");
            ++m_TextureUploadCount;
            uploadedNewTexture = true;
        }
        cachedTex = &texSet;
    }

    if (cachedTex && (cachedTex->BarkAlbedo.IsValid() || cachedTex->LeafAlbedo.IsValid()))
    {
        if (variant.TextureHash != textureHash)
        {
            AcquireTextureSetLocked(textureHash);
            if (variant.TextureHash != 0)
                ReleaseTextureSetLocked(variant.TextureHash);
            variant.TextureHash = textureHash;
        }
        CopyTextureHandlesFromSet(variant, *cachedTex);
    }

    const ProcThreeTreeVariant* texSrc =
        (cachedTex && (cachedTex->BarkAlbedo.IsValid() || cachedTex->LeafAlbedo.IsValid()))
            ? &variant
            : (reuseTexturesFrom ? reuseTexturesFrom : &variant);

    const float angleRad = inputs.WindDirectionDeg * (std::numbers::pi_v<float> / 180.0f);
    const bool enableWind = inputs.WindEnabled && !asset.MatParams.IsRigid && inputs.WindStrength > 0.0001f;
    const float scale = enableWind ? inputs.WindStrength : 0.0f;
    const float woodWindScale = variant.IsGrassTile ? 0.0f : scale;
    const Mathematics::Vector3 windVec(
        std::cos(angleRad) * scale, 0.0f, -std::sin(angleRad) * scale);
    const Mathematics::Vector3 woodWindVec(
        std::cos(angleRad) * woodWindScale, 0.0f, -std::sin(angleRad) * woodWindScale);
    const float baseY = std::max(0.0f, asset.Bounds.center.y - asset.Bounds.halfExtents.y);
    const float topY = asset.Bounds.center.y + asset.Bounds.halfExtents.y;
    const float height = std::max(0.25f, topY - baseY);
    const float unlitVal = asset.MatParams.Unlit ? 1.0f : 0.0f;
    const uint64_t matPropsHash = ComputeMaterialPropsHash(asset, hasCutWood);

    auto* woodMat = m_RenderServices->Materials().Registry().Find(variant.WoodMaterialGuid);
    auto* leafMat = m_RenderServices->Materials().Registry().Find(variant.FoliageMaterialGuid);
    auto* cutMat = hasCutWood ? m_RenderServices->Materials().Registry().Find(variant.CutWoodMaterialGuid) : nullptr;
    // Skip recreating GPU materials when no new textures were uploaded; during interactive
    // non-texture drags (!hasMaps), preserve the currently bound textures in place.
    const bool hasBoundTextures = variant.BoundTextureHash != 0;
    const bool canUpdateInPlace =
        !uploadedNewTexture &&
        hasBoundTextures &&
        (variant.BoundTextureHash == textureHash || !hasMaps) &&
        variant.MaterialPropsHash == matPropsHash &&
        variant.HasCutWood == hasCutWood &&
        woodMat && woodMat->GetGraphicsPipelineId().IsValid() &&
        leafMat && leafMat->GetGraphicsPipelineId().IsValid() &&
        (!hasCutWood || (cutMat && cutMat->GetGraphicsPipelineId().IsValid()));

    if (canUpdateInPlace)
    {
        ApplyWindToMaterial(woodMat, woodWindVec, woodWindScale, inputs.WindSpeed, 0.0f, height, baseY,
                            inputs.UseSceneWindVolumes && !variant.IsGrassTile);
        ApplyWindToMaterial(cutMat, woodWindVec, woodWindScale, inputs.WindSpeed, 0.0f, height, baseY,
                            inputs.UseSceneWindVolumes && !variant.IsGrassTile);
        ApplyWindToMaterial(leafMat, windVec, scale, inputs.WindSpeed,
                            asset.MatParams.DisableLeafFlutter ? 0.0f : inputs.WindFlutter, height, baseY,
                            inputs.UseSceneWindVolumes);
        variant.MaterialsReady = true;
        return;
    }

    // Wood / Rock / Mineral / Soil Material
    MaterialDocument woodDoc = MakeWoodRuntimeMaterialShape();
    woodDoc.materialName = "ProcThreeTree Wood (" + asset.Species + ")";
    woodDoc.properties["barkDepth"] = asset.MatParams.BarkDepth;
    // Upstream tree.js always sets metalness=1 with metalnessMap=orm (bark/stone encode 0 in orm.b;
    // metallic ores/minerals encode >0).
    woodDoc.properties["metallic"] = 1.0f;
    woodDoc.properties["mineralClarity"] = asset.MatParams.MineralClarity;
    woodDoc.properties["mineralPages"] = asset.MatParams.MineralPages;
    woodDoc.properties["mineralFacets"] = asset.MatParams.MineralFacets;
    woodDoc.properties["useVertexColor"] = asset.MatParams.HasVertexColorsWood ? 1.0f : 0.0f;
    woodDoc.properties["unlit"] = unlitVal;
    ApplyWindToDocument(woodDoc, woodWindVec, woodWindScale, inputs.WindSpeed, 0.0f, height, baseY,
                        inputs.UseSceneWindVolumes && !variant.IsGrassTile,
                        !asset.MatParams.HasVertexColorsWood);

    // Foliage Material
    MaterialDocument leafDoc = MakeFoliageRuntimeMaterialShape();
    leafDoc.materialName = "ProcThreeTree Foliage (" + asset.Species + ")";
    if (asset.Kind == "stylized")
    {
        woodDoc.properties["paintedLight"] = 0.72f;
        leafDoc.properties["paintedLight"] = 0.84f;
        woodDoc.properties["plantMotion"] = asset.MatParams.FixedBase ? 3.0f : 1.0f;
        const float motion = asset.MatParams.IsCard ? 2.0f : 1.0f;
        leafDoc.properties["plantMotion"] = asset.MatParams.FixedBase ? motion + 3.0f : motion;
    }
    if (asset.MatParams.PixelArt)
    {
        leafDoc.properties["plantMotion"] = 6.0f;
        leafDoc.textureFilter = MaterialTextureFilter::Point;
    }
    leafDoc.properties["baseColor"] = std::vector<float>{1.0f, 1.0f, 1.0f, asset.MatParams.LeafOpacity};
    leafDoc.properties["alphaCutoff"] = asset.MatParams.AlphaCutoff;
    leafDoc.properties["leafTransmission"] = asset.MatParams.LeafTransmission;
    leafDoc.properties["undersideMix"] = asset.MatParams.UndersideMix;
    leafDoc.properties["underColour"] = std::vector<float>{
        asset.MatParams.UnderColour[0], asset.MatParams.UnderColour[1], asset.MatParams.UnderColour[2]};
    leafDoc.properties["petalUvMode"] = asset.MatParams.PetalUvMode;
    leafDoc.properties["bothFaces"] = asset.MatParams.BothFaces ? 1.0f : 0.0f;
    leafDoc.properties["useVertexColor"] = asset.MatParams.HasVertexColorsFoliage ? 1.0f : 0.0f;
    leafDoc.properties["unlit"] = unlitVal;
    ApplyWindToDocument(leafDoc, windVec, scale, inputs.WindSpeed,
                        asset.MatParams.DisableLeafFlutter ? 0.0f : inputs.WindFlutter, height, baseY,
                        inputs.UseSceneWindVolumes, false);

    m_RenderServices->Materials().RegisterMaterialFromDocument(variant.WoodMaterialGuid, woodDoc);
    m_RenderServices->Materials().RegisterMaterialFromDocument(variant.FoliageMaterialGuid, leafDoc);

    woodMat = m_RenderServices->Materials().Registry().Find(variant.WoodMaterialGuid);
    leafMat = m_RenderServices->Materials().Registry().Find(variant.FoliageMaterialGuid);
    BindTextureSet(*m_RenderServices, woodMat, texSrc->BarkAlbedo, texSrc->BarkNormal, texSrc->BarkOrm, false);
    BindTextureSet(*m_RenderServices, leafMat, texSrc->LeafAlbedo, texSrc->LeafNormal, texSrc->LeafOrm,
                   texSrc->LeafCoverageKept);

    cutMat = nullptr;
    if (hasCutWood)
    {
        MaterialDocument cutDoc = MakeWoodRuntimeMaterialShape();
        cutDoc.materialName = "ProcThreeTree CutWood (" + asset.Species + ")";
        cutDoc.properties["barkDepth"] = 0.0f;
        cutDoc.properties["metallic"] = 0.0f;
        cutDoc.properties["useVertexColor"] = 0.0f;
        cutDoc.properties["unlit"] = unlitVal;
        ApplyWindToDocument(cutDoc, woodWindVec, woodWindScale, inputs.WindSpeed, 0.0f, height, baseY,
                            inputs.UseSceneWindVolumes, false);
        m_RenderServices->Materials().RegisterMaterialFromDocument(variant.CutWoodMaterialGuid, cutDoc);
        cutMat = m_RenderServices->Materials().Registry().Find(variant.CutWoodMaterialGuid);
        BindTextureSet(*m_RenderServices, cutMat, texSrc->CutAlbedo, texSrc->CutNormal, texSrc->CutOrm, false);
    }

    if (cachedTex && (cachedTex->BarkAlbedo.IsValid() || cachedTex->LeafAlbedo.IsValid()))
        variant.BoundTextureHash = textureHash;
    else if (!hasMaps && reuseTexturesFrom && reuseTexturesFrom->BoundTextureHash != 0)
        variant.BoundTextureHash = reuseTexturesFrom->BoundTextureHash;
    else if (hasMaps)
        variant.BoundTextureHash = 0u;
    variant.MaterialPropsHash = matPropsHash;
    variant.HasCutWood = hasCutWood;
    variant.MaterialsReady = (woodMat && woodMat->GetGraphicsPipelineId().IsValid()) ||
                             (cutMat && cutMat->GetGraphicsPipelineId().IsValid()) ||
                             (leafMat && leafMat->GetGraphicsPipelineId().IsValid());
}

void ProcThreeTreeService::FreeVariantResources(Engine::Renderer::RenderServices* renderServices,
                                                ProcThreeTreeVariant& variant)
{
    if (renderServices)
    {
        auto* woodMat = renderServices->Materials().Registry().Find(variant.WoodMaterialGuid);
        auto* cutMat = renderServices->Materials().Registry().Find(variant.CutWoodMaterialGuid);
        auto* leafMat = renderServices->Materials().Registry().Find(variant.FoliageMaterialGuid);
        // Unbind borrowed handles from materials without discarding the shared texture cache entry.
        UnbindTextureSlot(*renderServices, woodMat, variant.WoodMaterialGuid, kAlbedoSlot, variant.BarkAlbedo);
        UnbindTextureSlot(*renderServices, woodMat, variant.WoodMaterialGuid, kNormalSlot, variant.BarkNormal);
        UnbindTextureSlot(*renderServices, woodMat, variant.WoodMaterialGuid, kMetalRoughSlot, variant.BarkOrm);
        UnbindTextureSlot(*renderServices, cutMat, variant.CutWoodMaterialGuid, kAlbedoSlot, variant.CutAlbedo);
        UnbindTextureSlot(*renderServices, cutMat, variant.CutWoodMaterialGuid, kNormalSlot, variant.CutNormal);
        UnbindTextureSlot(*renderServices, cutMat, variant.CutWoodMaterialGuid, kMetalRoughSlot, variant.CutOrm);
        UnbindTextureSlot(*renderServices, leafMat, variant.FoliageMaterialGuid, kAlbedoSlot, variant.LeafAlbedo);
        UnbindTextureSlot(*renderServices, leafMat, variant.FoliageMaterialGuid, kNormalSlot, variant.LeafNormal);
        UnbindTextureSlot(*renderServices, leafMat, variant.FoliageMaterialGuid, kMetalRoughSlot, variant.LeafOrm);
        if (!variant.MeshKey.IsNull())
            renderServices->GetMeshGPURegistry().UnregisterModel(variant.MeshKey);
    }
    ClearBorrowedTextureHandles(variant);
    variant.TextureHash = 0;
    variant.BoundTextureHash = 0;
    variant.MaterialPropsHash = 0;
    variant.HasCutWood = false;
    variant.Combined = {};
    variant.Wood = {};
    variant.CutWood = {};
    variant.Foliage = {};
    variant.CpuSurfaceMesh.reset();
}

std::optional<ProcThreeTreeRuntimeState> ProcThreeTreeService::FindRuntime(uint64_t worldId,
                                                                           ECS::EntityHandle entity) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    auto it = m_Runtimes.find(RuntimeKey{worldId, entity.Bits()});
    if (it == m_Runtimes.end())
        return std::nullopt;
    return it->second;
}

void ProcThreeTreeService::StoreRuntime(uint64_t worldId, ECS::EntityHandle entity,
                                        const ProcThreeTreeRuntimeState& state)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Runtimes.insert_or_assign(RuntimeKey{worldId, entity.Bits()}, state);
}

void ProcThreeTreeService::EraseRuntime(uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Runtimes.erase(RuntimeKey{worldId, entity.Bits()});
}

bool ProcThreeTreeService::ResolveExternalMesh(ECS::World& world, ECS::EntityHandle entity,
                                               std::shared_ptr<const Mesh>& outMesh,
                                               GUID& outGuid,
                                               uint64_t& outGeometryRevision,
                                               bool& outIsTreeOrFoliage,
                                               float& outLocalRadius) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const RuntimeKey key{world.GetWorldId(), entity.Bits()};
    auto it = m_Runtimes.find(key);
    if (it == m_Runtimes.end())
        return false;
    const ProcThreeTreeRuntimeState& state = it->second;
    const ProcThreeTreeVariant* variant = nullptr;
    if (state.IsPreview)
    {
        if (auto pit = m_PreviewVariants.find(key); pit != m_PreviewVariants.end())
            variant = &pit->second;
    }
    if (!variant && state.VariantHash != 0)
        variant = m_Variants.Find(state.VariantHash);
    if (!variant || !variant->CpuSurfaceMesh || variant->CpuSurfaceMesh->Indices.empty())
        return false;
    outMesh = variant->CpuSurfaceMesh;
    outGuid = state.MeshGuid.IsNull() ? variant->MeshKey : state.MeshGuid;
    outGeometryRevision = variant->GeometryHash;
    outIsTreeOrFoliage = !variant->IsGrassTile;
    const float extLen = variant->Bounds.halfExtents.Length();
    outLocalRadius = (std::isfinite(extLen) && extLen > 0.05f) ? extLen : 0.5f;
    return true;
}

void ProcThreeTreeService::CollectSurfaceBlendInstances(
    ECS::World& world,
    std::vector<std::tuple<ECS::EntityHandle, uint32_t, bool, float>>& outInstances) const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const uint64_t worldId = world.GetWorldId();
    constexpr uint32_t kInvalid = Rendering::GPUScene::kInvalidInstanceIndex;
    for (const auto& [key, state] : m_Runtimes)
    {
        if (key.WorldId != worldId)
            continue;
        const ECS::EntityHandle entity = ECS::EntityHandle::FromBits(key.EntityBits);
        if (!world.IsValid(entity))
            continue;
        const ProcThreeTreeVariant* variant = nullptr;
        if (state.IsPreview)
        {
            if (auto pit = m_PreviewVariants.find(key); pit != m_PreviewVariants.end())
                variant = &pit->second;
        }
        if (!variant && state.VariantHash != 0)
            variant = m_Variants.Find(state.VariantHash);
        const bool isTree = variant ? !variant->IsGrassTile : true;
        float radius = (variant && variant->Bounds.halfExtents.Length() > 0.05f)
                           ? variant->Bounds.halfExtents.Length()
                           : 0.5f;
        if (const auto* wt = world.GetComponent<Components::WorldTransform>(entity))
        {
            const auto& b = wt->Basis.GetGLM();
            const float sx = glm::length(b[0]);
            const float sy = glm::length(b[1]);
            const float sz = glm::length(b[2]);
            radius *= std::max({sx, sy, sz, 0.001f});
        }
        for (uint32_t idx : {state.WoodInstanceIndex, state.CutWoodInstanceIndex, state.FoliageInstanceIndex})
        {
            if (idx != kInvalid)
                outInstances.emplace_back(entity, idx, isTree, radius);
        }
    }
}

void ReleaseCollider(ProcThreeTreeRuntimeState& state)
{
    if (state.ColliderWorldGen != 0 &&
        state.ColliderWorldGen == PhysicsECS::PhysicsWorldService::GetWorldGeneration())
    {
        if (auto* pw = PhysicsECS::PhysicsWorldService::TryGet())
        {
            if (state.ColliderBody.IsValid())
                pw->DestroyBody(state.ColliderBody);
            if (state.ColliderShape.IsValid())
                pw->DestroyShape(state.ColliderShape);
            for (const Physics::ShapeHandle& child : state.ColliderChildShapes)
            {
                if (child.IsValid())
                    pw->DestroyShape(child);
            }
        }
    }
    state.ColliderBody = {};
    state.ColliderShape = {};
    state.ColliderChildShapes.clear();
    state.ColliderWorldGen = 0;
    state.HasColliderPose = false;
}

uint32_t ProcThreeTreeService::ReleasePartInstances(
    Engine::Renderer::RenderServices& renderServices,
    ProcThreeTreeRuntimeState& state,
    std::vector<Engine::Renderer::ShadowCasterChangeSphere>& changedCasters)
{
    ReleaseCollider(state);
    constexpr uint32_t kInvalid = Rendering::GPUScene::kInvalidInstanceIndex;
    auto* scene = renderServices.GetGPUScene();
    if (!scene)
    {
        uint32_t unfreed = 0;
        if (state.WoodInstanceIndex != kInvalid) ++unfreed;
        if (state.CutWoodInstanceIndex != kInvalid) ++unfreed;
        if (state.FoliageInstanceIndex != kInvalid) ++unfreed;
        state.WoodInstanceIndex = kInvalid;
        state.CutWoodInstanceIndex = kInvalid;
        state.FoliageInstanceIndex = kInvalid;
        return unfreed;
    }

    const std::span<const float> margins =
        renderServices.Materials().MaterialDeformationMarginSpanAsLastCulled();
    uint32_t slots[3]{};
    std::size_t slotCount = 0;
    for (uint32_t* idx : {&state.WoodInstanceIndex, &state.CutWoodInstanceIndex, &state.FoliageInstanceIndex})
    {
        if (*idx == kInvalid)
            continue;
        if (*idx < scene->GetInstances().size())
        {
            const Rendering::GPUInstance row = scene->GetInstances()[*idx];
            changedCasters.push_back(Engine::Renderer::EnclosingCasterSphere(row, row, 1.0f, margins));
            slots[slotCount++] = *idx;
        }
        *idx = kInvalid;
    }
    if (slotCount != 0)
        scene->RemoveInstances(std::span<const uint32_t>(slots, slotCount));
    return 0;
}

void ProcThreeTreeService::ReleaseForEntity(uint64_t worldId, ECS::EntityHandle entity,
                                            Components::ProcThreeTree& comp)
{
    std::optional<ProcThreeTreeRuntimeState> state;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_Runtimes.find(RuntimeKey{worldId, entity.Bits()});
        if (it != m_Runtimes.end())
        {
            state = it->second;
            m_Runtimes.erase(it);
        }
    }
    if (state.has_value())
    {
        if (Engine::Renderer::RenderServices* rs = ResolveRenderServices())
        {
            std::vector<Engine::Renderer::ShadowCasterChangeSphere> casters;
            ReleasePartInstances(*rs, *state, casters);
            if (!casters.empty())
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                auto& queue = m_PendingCasterChanges.GetOrInsert(worldId);
                queue.insert(queue.end(), casters.begin(), casters.end());
            }
        }
        else
        {
            ReleaseCollider(*state);
        }
        if (state->VariantHash != 0 && !state->IsPreview)
            ReleaseVariant(state->VariantHash);
        ReleasePreviewResources(worldId, entity);
    }
    ResetComponentRuntimeFields(comp);
}

void ProcThreeTreeService::DrainPendingCasterChanges(
    uint64_t worldId, std::vector<Engine::Renderer::ShadowCasterChangeSphere>& outChanges)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    auto* queued = m_PendingCasterChanges.Find(worldId);
    if (!queued)
        return;
    outChanges.insert(outChanges.end(), queued->begin(), queued->end());
    m_PendingCasterChanges.Erase(worldId);
}

Engine::Renderer::RenderServices* ProcThreeTreeService::ResolveRenderServices() const
{
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_RenderServices)
            return m_RenderServices;
    }
    return EngineCore::GetInstance().GetRenderServices();
}

} // namespace GameEngine::ProcThreeTree
