#include "ProcThreeTreeService.h"

#include "Core/Engine.h"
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
                                                const char* debugName)
{
    if (tex.Mips.empty() || tex.Width == 0 || tex.Height == 0)
        return {};
    std::vector<GeneratedMip> chain = BuildCompleteMipChain(tex);
    std::vector<Rendering::TextureMipUploadEntry> entries;
    entries.reserve(chain.size());
    for (const GeneratedMip& mip : chain)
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

void UnbindAndDiscardTexture(Engine::Renderer::RenderServices& rs,
                             Engine::Renderer::Material* mat,
                             const GUID& matGuid,
                             StringId slot,
                             Rendering::TextureHandle& handle)
{
    if (!handle.IsValid())
        return;
    if (mat)
        rs.Textures().RestoreMaterialTextureBinding(mat, matGuid, slot);
    rs.Textures().DiscardTextureDeferred(handle);
    handle = {};
}

} // namespace

void ResetComponentRuntimeFields(Components::ProcThreeTree& comp)
{
    comp.RuntimeVariantHash = 0;
    comp.RuntimeMeshGuid.fill(0u);
    comp.RuntimeCombinedMeshHandleId = 0;
    comp.RuntimeWoodMeshHandleId = 0;
    comp.RuntimeFoliageMeshHandleId = 0;
    comp.RuntimeWoodInstanceIndex = Components::ProcThreeTree::kInvalidInstanceIndex;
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
    comp.RuntimeFoliageMeshHandleId = state.FoliageMeshHandleId;
    comp.RuntimeWoodInstanceIndex = state.WoodInstanceIndex;
    comp.RuntimeFoliageInstanceIndex = state.FoliageInstanceIndex;
    std::copy(state.MeshGuid.GetData().begin(), state.MeshGuid.GetData().end(), comp.RuntimeMeshGuid.begin());
    comp.RuntimeVertexCount = variant.VertexCount;
    comp.RuntimeTriangleCount = variant.TriangleCount;
    comp.RuntimeLeafCount = variant.LeafCount;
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
}

void ProcThreeTreeService::Shutdown()
{
    StopWorker();
    Engine::Renderer::RenderServices* rs = nullptr;
    FastHashMap<RuntimeKey, ProcThreeTreeRuntimeState, RuntimeKeyHash> remainingRuntimes;
    FlatMap<uint64_t, ProcThreeTreeVariant> remainingVariants;
    FastHashMap<RuntimeKey, ProcThreeTreeVariant, RuntimeKeyHash> remainingPreviews;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        rs = m_RenderServices;
        m_RenderServices = nullptr;
        remainingRuntimes.swap(m_Runtimes);
        remainingVariants = std::move(m_Variants);
        remainingPreviews.swap(m_PreviewVariants);
        m_Variants.Clear();
        m_Inputs.Clear();
        m_PreviewInputs.clear();
        m_InteractivePreviews.clear();
        m_InFlightHashes.clear();
        m_FreeSlots.clear();
        m_NextSlot = 0;
        m_SweepTick = 0;
        m_BuildCount = 0;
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
    }
}

void ProcThreeTreeService::EnsureWorkerStartedLocked()
{
    if (m_WorkerThread.joinable())
        return;
    m_WorkerStop = false;
    m_WorkerThread = std::thread(&ProcThreeTreeService::WorkerLoop, this);
}

void ProcThreeTreeService::StopWorker()
{
    {
        std::lock_guard<std::mutex> wlock(m_WorkerMutex);
        m_WorkerStop = true;
        m_PendingAsyncBuilds.clear();
        m_CompletedAsyncBuilds.clear();
    }
    m_WorkerCv.notify_all();
    if (m_WorkerThread.joinable())
        m_WorkerThread.join();
}

void ProcThreeTreeService::WorkerLoop()
{
    while (true)
    {
        RuntimeKey key{};
        AsyncBuildRequest req{};
        {
            std::unique_lock<std::mutex> wlock(m_WorkerMutex);
            m_WorkerCv.wait(wlock, [this] {
                return m_WorkerStop || !m_PendingAsyncBuilds.empty();
            });
            if (m_WorkerStop && m_PendingAsyncBuilds.empty())
                return;
            auto it = m_PendingAsyncBuilds.begin();
            key = it->first;
            req = std::move(it->second);
            m_PendingAsyncBuilds.erase(it);
        }

        GenerationOptions opts{};
        opts.GenerateLODs = req.InteractivePreview ? false : req.Inputs.GenerateLODs;
        opts.LodProfile = LodProfileName(req.Inputs.LodProfile);
        opts.GenerateColliders = req.InteractivePreview ? false : req.Inputs.GenerateColliders;
        opts.ColliderMode = (req.Inputs.ColliderMode == Components::ProcThreeTreeColliderMode::Branches)
                                ? "branches"
                                : "trunk";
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
            if (opts.GenerateLODs)
                ApplyGeneratedLods(result.Asset, opts);
            result.Succeeded = true;
        }
        else
        {
            Logger::Log::Warning("[ProcThreeTree] Async generation failed: {}", error);
        }

        std::lock_guard<std::mutex> wlock(m_WorkerMutex);
        if (!m_WorkerStop)
            m_CompletedAsyncBuilds.insert_or_assign(key, std::move(result));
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
    const RuntimeKey key{worldId, entity.Bits()};
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_InFlightHashes.find(key);
        const uint64_t tag = desiredHash ^ (interactivePreview ? 0x1000000000000000ull : 0ull)
                                         ^ (generateMaps ? 0x2000000000000000ull : 0ull);
        if (it != m_InFlightHashes.end() && it->second == tag)
            return;
        m_InFlightHashes[key] = tag;
    }

    AsyncBuildRequest req{};
    req.WorldId = worldId;
    req.Entity = entity;
    req.DesiredHash = desiredHash;
    req.InteractivePreview = interactivePreview;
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
        m_PendingAsyncBuilds.insert_or_assign(key, std::move(req));
    }
    m_WorkerCv.notify_one();
}

std::vector<ProcThreeTreeService::AsyncBuildResult> ProcThreeTreeService::TakeCompletedAsyncBuilds(
    uint64_t worldId)
{
    std::vector<AsyncBuildResult> out;
    std::lock_guard<std::mutex> wlock(m_WorkerMutex);
    for (auto it = m_CompletedAsyncBuilds.begin(); it != m_CompletedAsyncBuilds.end();)
    {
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
                pit->second.BarkAlbedo.IsValid())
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

    // Full-quality result: commit into m_Variants and free any temporary preview slot.
    if (auto pit = m_PreviewVariants.find(key); pit != m_PreviewVariants.end())
    {
        FreeVariantResources(m_RenderServices, pit->second);
        m_PreviewVariants.erase(pit);
        m_PreviewInputs.erase(key);
    }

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
        state.VariantHash = result.DesiredHash;
        state.IsPreview = false;
        state.HasFullMaps = true;
        state.MeshGuid = existing->MeshKey;
        state.CombinedMeshHandleId = static_cast<uint64_t>(existing->Combined);
        state.WoodMeshHandleId = static_cast<uint64_t>(existing->Wood);
        state.CutWoodMeshHandleId = static_cast<uint64_t>(existing->CutWood);
        state.FoliageMeshHandleId = static_cast<uint64_t>(existing->Foliage);
        return *existing;
    }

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
    UploadVariantFromAsset(variant, inputs, assetCopy, true, nullptr);
    m_Inputs.InsertOrAssign(result.DesiredHash, std::move(inputs));
    m_Variants.InsertOrAssign(result.DesiredHash, variant);

    state.VariantHash = result.DesiredHash;
    state.IsPreview = false;
    state.HasFullMaps = true;
    state.MeshGuid = variant.MeshKey;
    state.CombinedMeshHandleId = static_cast<uint64_t>(variant.Combined);
    state.WoodMeshHandleId = static_cast<uint64_t>(variant.Wood);
    state.CutWoodMeshHandleId = static_cast<uint64_t>(variant.CutWood);
    state.FoliageMeshHandleId = static_cast<uint64_t>(variant.Foliage);
    return variant;
}

void ProcThreeTreeService::ReleasePreviewResources(uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    const RuntimeKey key{worldId, entity.Bits()};
    m_InteractivePreviews.erase(key);
    m_InFlightHashes.erase(key);
    if (auto pit = m_PreviewVariants.find(key); pit != m_PreviewVariants.end())
    {
        FreeVariantResources(m_RenderServices, pit->second);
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

void ProcThreeTreeService::ReleaseVariant(uint64_t hash)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    ProcThreeTreeVariant* variant = m_Variants.Find(hash);
    if (!variant || variant->RefCount == 0)
        return;
    if (--variant->RefCount == 0)
        variant->IdleSinceSweep = m_SweepTick;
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
            FreeVariantResources(m_RenderServices, *variant);
            m_FreeSlots.push_back(variant->Slot);
            m_Variants.Erase(hash);
            m_Inputs.Erase(hash);
        }
    }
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

ProcThreeTreeService::VariantCacheStats ProcThreeTreeService::GetCacheStats() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    std::size_t idle = 0;
    for (const auto& [hash, variant] : m_Variants)
    {
        if (variant.RefCount == 0)
            ++idle;
    }
    return VariantCacheStats{m_BuildCount, m_Variants.Size(), idle};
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
            FreeVariantResources(m_RenderServices, *variant);
            m_FreeSlots.push_back(variant->Slot);
            m_Variants.Erase(hash);
            m_Inputs.Erase(hash);
        }
    }
    for (auto& [hash, variant] : m_Variants)
    {
        if (const VariantBuildInputs* inputs = m_Inputs.Find(hash))
            BuildVariant(variant, *inputs);
    }
}

void ProcThreeTreeService::BuildVariant(ProcThreeTreeVariant& variant, const VariantBuildInputs& inputs)
{
    ++m_BuildCount;

    GenerationOptions opts{};
    opts.GenerateLODs = inputs.GenerateLODs;
    opts.LodProfile = LodProfileName(inputs.LodProfile);
    opts.GenerateColliders = inputs.GenerateColliders;
    opts.ColliderMode = (inputs.ColliderMode == Components::ProcThreeTreeColliderMode::Branches)
                            ? "branches"
                            : "trunk";
    opts.GenerateMaps = true;

    GeneratedAsset asset{};
    std::string error;
    if (!ProcThreeTreeRuntime::Get().GenerateAsset(inputs.RecipeJson, opts, asset, error))
    {
        Logger::Log::Warning("[ProcThreeTree] Generation failed: {}", error);
        return;
    }
    ApplyGeneratedLods(asset, opts);
    UploadVariantFromAsset(variant, inputs, asset, true, nullptr);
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
    variant.Wood = {};
    variant.CutWood = {};
    variant.Foliage = {};
    if (!asset.Wood.Vertices.empty() && !asset.Wood.Indices.empty())
        variant.Wood = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 1u}, asset.Wood);
    if (!asset.Foliage.Vertices.empty() && !asset.Foliage.Indices.empty())
        variant.Foliage = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 2u}, asset.Foliage);
    const bool hasCutWood = !asset.CutWood.Vertices.empty() && !asset.CutWood.Indices.empty() &&
                            (asset.CutMaps.HasData() || (reuseTexturesFrom && reuseTexturesFrom->CutAlbedo.IsValid()));
    if (hasCutWood)
        variant.CutWood = meshes.RegisterSubmesh(Rendering::MeshGPUKey{variant.MeshKey, 3u}, asset.CutWood);

    // Upload CPU-synthesized PBR textures, or reuse already-uploaded GPU textures on geometry drags.
    if (hasMaps)
    {
        variant.BarkAlbedo = UploadGeneratedTexture(*m_RenderServices, asset.BarkMaps.Albedo, "ProcThreeTree_BarkAlbedo");
        variant.BarkNormal = UploadGeneratedTexture(*m_RenderServices, asset.BarkMaps.Normal, "ProcThreeTree_BarkNormal");
        variant.BarkOrm = UploadGeneratedTexture(*m_RenderServices, asset.BarkMaps.Orm, "ProcThreeTree_BarkORM");
        if (hasCutWood)
        {
            variant.CutAlbedo = UploadGeneratedTexture(*m_RenderServices, asset.CutMaps.Albedo, "ProcThreeTree_CutAlbedo");
            variant.CutNormal = UploadGeneratedTexture(*m_RenderServices, asset.CutMaps.Normal, "ProcThreeTree_CutNormal");
            variant.CutOrm = UploadGeneratedTexture(*m_RenderServices, asset.CutMaps.Orm, "ProcThreeTree_CutORM");
        }
        variant.LeafAlbedo = UploadGeneratedTexture(*m_RenderServices, asset.LeafMaps.Albedo, "ProcThreeTree_LeafAlbedo");
        variant.LeafNormal = UploadGeneratedTexture(*m_RenderServices, asset.LeafMaps.Normal, "ProcThreeTree_LeafNormal");
        variant.LeafOrm = UploadGeneratedTexture(*m_RenderServices, asset.LeafMaps.Orm, "ProcThreeTree_LeafORM");
        variant.LeafCoverageKept = asset.LeafMaps.Albedo.Mips.size() > 1u;
    }

    const ProcThreeTreeVariant* texSrc = hasMaps ? &variant : (reuseTexturesFrom ? reuseTexturesFrom : &variant);

    const float angleRad = inputs.WindDirectionDeg * (std::numbers::pi_v<float> / 180.0f);
    const bool enableWind = inputs.WindEnabled && !asset.MatParams.IsRigid && inputs.WindStrength > 0.0001f;
    const float scale = enableWind ? inputs.WindStrength : 0.0f;
    const float woodWindScale = (asset.Kind == "grassTile") ? 0.0f : scale;
    const Mathematics::Vector3 windVec(
        std::cos(angleRad) * scale, 0.0f, -std::sin(angleRad) * scale);
    const Mathematics::Vector3 woodWindVec(
        std::cos(angleRad) * woodWindScale, 0.0f, -std::sin(angleRad) * woodWindScale);
    const float baseY = std::max(0.0f, asset.Bounds.center.y - asset.Bounds.halfExtents.y);
    const float topY = asset.Bounds.center.y + asset.Bounds.halfExtents.y;
    const float height = std::max(0.25f, topY - baseY);
    const float unlitVal = asset.MatParams.Unlit ? 1.0f : 0.0f;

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
                        inputs.UseSceneWindVolumes && asset.Kind != "grassTile",
                        !asset.MatParams.HasVertexColorsWood);

    // Foliage Material
    MaterialDocument leafDoc = MakeFoliageRuntimeMaterialShape();
    leafDoc.materialName = "ProcThreeTree Foliage (" + asset.Species + ")";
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

    auto* woodMat = m_RenderServices->Materials().Registry().Find(variant.WoodMaterialGuid);
    auto* leafMat = m_RenderServices->Materials().Registry().Find(variant.FoliageMaterialGuid);
    BindTextureSet(*m_RenderServices, woodMat, texSrc->BarkAlbedo, texSrc->BarkNormal, texSrc->BarkOrm, false);
    BindTextureSet(*m_RenderServices, leafMat, texSrc->LeafAlbedo, texSrc->LeafNormal, texSrc->LeafOrm,
                   texSrc->LeafCoverageKept);

    Engine::Renderer::Material* cutMat = nullptr;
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
        // Precondition of DiscardTextureDeferred: repair every Material slot pointing at the texture first.
        UnbindAndDiscardTexture(*renderServices, woodMat, variant.WoodMaterialGuid, kAlbedoSlot, variant.BarkAlbedo);
        UnbindAndDiscardTexture(*renderServices, woodMat, variant.WoodMaterialGuid, kNormalSlot, variant.BarkNormal);
        UnbindAndDiscardTexture(*renderServices, woodMat, variant.WoodMaterialGuid, kMetalRoughSlot, variant.BarkOrm);
        UnbindAndDiscardTexture(*renderServices, cutMat, variant.CutWoodMaterialGuid, kAlbedoSlot, variant.CutAlbedo);
        UnbindAndDiscardTexture(*renderServices, cutMat, variant.CutWoodMaterialGuid, kNormalSlot, variant.CutNormal);
        UnbindAndDiscardTexture(*renderServices, cutMat, variant.CutWoodMaterialGuid, kMetalRoughSlot, variant.CutOrm);
        UnbindAndDiscardTexture(*renderServices, leafMat, variant.FoliageMaterialGuid, kAlbedoSlot, variant.LeafAlbedo);
        UnbindAndDiscardTexture(*renderServices, leafMat, variant.FoliageMaterialGuid, kNormalSlot, variant.LeafNormal);
        UnbindAndDiscardTexture(*renderServices, leafMat, variant.FoliageMaterialGuid, kMetalRoughSlot, variant.LeafOrm);
        if (!variant.MeshKey.IsNull())
            renderServices->GetMeshGPURegistry().UnregisterModel(variant.MeshKey);
    }
    variant.Combined = {};
    variant.Wood = {};
    variant.CutWood = {};
    variant.Foliage = {};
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
