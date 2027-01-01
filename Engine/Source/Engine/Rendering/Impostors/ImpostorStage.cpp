#include "Engine/Rendering/Impostors/ImpostorStage.h"

#include "Engine/Rendering/Impostors/ImpostorBaker.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Logger/Logger.h"
#include "Mathematics/Vector4.h"
#include "Platform/Environment.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::Engine::Renderer
{

namespace
{

Mesh MakeImpostorStripMesh()
{
    Mesh mesh = PrimitiveGenerator::GeneratePlaneSpriteUv();
    mesh.Name = "ImpostorStrips";
    const auto corners = std::move(mesh.Vertices);
    const auto triangleIndices = std::move(mesh.Indices);
    mesh.Vertices.reserve(kImpostorStripCount * corners.size());
    mesh.Indices.reserve(kImpostorStripIndexCount);
    for (uint32 strip = 0; strip < kImpostorStripCount; ++strip)
    {
        const auto firstVertex = static_cast<uint32>(mesh.Vertices.size());
        for (Vertex vertex : corners)
        {
            const float row = (static_cast<float>(strip) + vertex.TexCoords[1]) /
                              static_cast<float>(kImpostorStripCount);
            vertex.Position[2] = 0.5f - row;
            vertex.TexCoords[1] += static_cast<float>(2u * strip);
            mesh.Vertices.push_back(vertex);
        }
        for (const uint32 corner : triangleIndices)
            mesh.Indices.push_back(firstVertex + corner);
    }
    return mesh;
}

MaterialDocument MakeImpostorCardDocument(std::string_view name, const Mathematics::Vector3& center, float radius,
                                           const Mathematics::Vector4& atlasParams, float frameSize,
                                           float normalCoherenceWeight, bool hasSurface, bool hasSilhouette,
                                           ImpostorCardSource source)
{
    MaterialDocument doc{};
    doc.schemaVersion = 3;
    doc.materialName = std::string(name);
    doc.lightingModel = "StandardPBR";
    doc.surfaceShader = "Surfaces/impostor.glsl";
    const bool packed = source == ImpostorCardSource::PackedForest;
    doc.vertexModifier = packed ? "VertexModifiers/forest_impostor.glsl" : "VertexModifiers/impostor_card.glsl";
    if (source == ImpostorCardSource::Plant)
        doc.vertexModifier = "VertexModifiers/procthreetree_card.glsl";
    doc.customVertexShader = packed;
    doc.alphaMode = MaterialAlphaMode::Mask;
    doc.doubleSided = true;
    doc.properties["alphaCutoff"] = 0.5f;
    doc.properties["impostorBounds"] = std::vector<float>{center.x, center.y, center.z, radius};
    doc.properties["impostorNormalCoherenceWeight"] = normalCoherenceWeight;
    doc.properties["impostorAtlas"] = std::vector<float>(std::begin(atlasParams.v), std::end(atlasParams.v));
    doc.properties["impostorSilhouetteFrameSize"] = frameSize;
    doc.properties["impostorHasSurface"] = hasSurface ? 1.0f : 0.0f;
    doc.textures["albedoMap"] = std::string{};
    doc.textures["normalMap"] = std::string{};
    if (hasSurface)
        doc.textures["metallicRoughnessMap"] = std::string{};
    if (hasSilhouette)
        doc.textures["emissiveMap"] = std::string{};
    return doc;
}

} // namespace

void ImpostorStage::PrewarmCardMaterial(RenderServices& services, ImpostorCardSource source, bool enableSubsurface)
{
    const uint32 index = (2u * static_cast<uint32>(source)) | (enableSubsurface ? 1u : 0u);
    const uint8 bit = static_cast<uint8>(1u << index);
    if ((m_PrewarmedCardMask.load(std::memory_order_acquire) & bit) != 0u)
        return;

    static constexpr const char* kPrewarmIds[] = {
        "engine/impostor/prewarm/scene",
        "engine/impostor/prewarm/scene-sss",
        "engine/impostor/prewarm/forest",
        "engine/impostor/prewarm/forest-sss",
        "engine/impostor/prewarm/plant",
        "engine/impostor/prewarm/plant-sss",
    };
    static constexpr const char* kPrewarmNames[] = {
        "ImpostorPrewarmScene",
        "ImpostorPrewarmSceneSSS",
        "ImpostorPrewarmForest",
        "ImpostorPrewarmForestSSS",
        "ImpostorPrewarmPlant",
        "ImpostorPrewarmPlantSSS",
    };
    const ImpostorAtlasKey defaultKey{};
    const Mathematics::Vector4 atlasParams(static_cast<float>(defaultKey.FramesPerSide), -1.0f, 0.0f, 0.0f);
    const MaterialDocument doc =
        MakeImpostorCardDocument(kPrewarmNames[index], Mathematics::Vector3(0.0f, 0.0f, 0.0f), 1.0f, atlasParams,
                                 static_cast<float>(defaultKey.FrameSize), 1.0f, true, true, source);
    const Rendering::MaterialKeyword extraKeywords =
        enableSubsurface ? Rendering::MaterialKeyword::Subsurface : Rendering::MaterialKeyword::None;
    if (services.RegisterAndPrewarmMaterial(GUID::Derive(GUID::Null(), kPrewarmIds[index]), doc, extraKeywords) !=
        nullptr)
    {
        m_PrewarmedCardMask.fetch_or(bit, std::memory_order_acq_rel);
    }
}

void ImpostorStage::EnsureCardMesh(RenderServices& services)
{
    Rendering::MeshGPURegistry& registry = services.GetMeshGPURegistry();
    const Rendering::MeshGPUHandle card =
        registry.RegisterSubmesh(Rendering::MeshGPUKey{GUID::Derive(GUID::Null(), "engine/impostor/strips"), 0u},
                                 MakeImpostorStripMesh());
    const Rendering::MeshGPUEntry* entry = registry.Find(card);
    m_CardMesh = card;
    m_CardMeshIndex.store(entry ? entry->gpuMeshIndex : kNoCardMesh, std::memory_order_relaxed);
}

bool ImpostorStage::IsEnabled()
{
    static const bool enabled = Platform::EnvironmentSwitchEnabled("GE_IMPOSTORS", true);
    return enabled;
}

float ImpostorStage::DefaultSwitchCoverage(const RenderServices& services, Rendering::ViewId viewId)
{
    const uint32 height = services.Views().GetViewWorldViewportHeight(viewId);
    const uint32 renderHeight = height > 0u ? height : Rendering::kLodSseFallbackViewportH;
    return static_cast<float>(ImpostorAtlasKey{}.FrameSize) / static_cast<float>(renderHeight);
}

void ImpostorStage::ApplyToSlice(Rendering::GPUDrawStreamBuilder::ViewLODParams& lod, const RenderServices& services,
                                 Rendering::ViewId viewId) const
{
    if (!IsEnabled() || services.GetMeshGPURegistry().GetLodSelectionMode() == Rendering::LodSelectionMode::Off)
        return;
    lod.impostorCardMesh = m_CardMeshIndex.load(std::memory_order_relaxed);
    lod.impostorSwitchCoverage = DefaultSwitchCoverage(services, viewId);
    lod.impostorSwitchHysteresis = kSwitchHysteresis;
}

const Material* ImpostorStage::RegisterCardMaterial(RenderServices& services, const GUID& material,
                                                    std::string_view name, const ImpostorAtlas& atlas,
                                                    const Mathematics::Vector3& center, float radius,
                                                    uint32 framesPerSide, Mathematics::OctahedralLayout layout,
                                                    ImpostorCardSource source, float normalCoherenceWeight,
                                                    bool enableSubsurface, const Material* windSource)
{
    if (!atlas.Color.IsValid() || !atlas.NormalDepth.IsValid())
        return nullptr;
    Material* registered = services.Materials().Registry().Find(material);
    const StringId albedo = HashStringId("albedoMap");
    const StringId normal = HashStringId("normalMap");
    const StringId surfaceSlot = HashStringId("metallicRoughnessMap");
    const StringId silhouette = HashStringId("emissiveMap");
    const float frameSize = atlas.Silhouette.IsValid()
        ? static_cast<float>(atlas.FrameSize) : 0.0f;
    // impostorAtlas: frames per side, layout, debug tint, highest ready mip.
    // Negative is the hemisphere with a packed overhead frame.
    const Mathematics::Vector4 atlasParams(
        static_cast<float>(framesPerSide), atlas.HasPoleFrame ? -1.0f :
            (layout == Mathematics::OctahedralLayout::Hemisphere ? 0.0f : 1.0f),
        Platform::EnvironmentSwitchEnabled("GE_IMPOSTOR_DEBUG_TINT", false) ? 1.0f : 0.0f,
        static_cast<float>(atlas.HighestReadyMip));
    const StringId atlasProperty = HashStringId("impostorAtlas");
    const bool subsurfaceMatches =
        registered &&
        Rendering::HasKeyword(registered->GetVariantKey().materialKeywords, Rendering::MaterialKeyword::Subsurface) ==
            enableSubsurface;
    const bool surfaceMatches =
        registered && (!atlas.Surface.IsValid() || registered->GetTexture(surfaceSlot) == atlas.Surface);
    if (!registered || registered->GetTexture(albedo) != atlas.Color || !subsurfaceMatches || !surfaceMatches)
    {
        const MaterialDocument doc =
            MakeImpostorCardDocument(name, center, radius, atlasParams, frameSize, normalCoherenceWeight,
                                     atlas.Surface.IsValid(), atlas.Silhouette.IsValid(), source);
        const Rendering::MaterialKeyword extraKeywords =
            enableSubsurface ? Rendering::MaterialKeyword::Subsurface : Rendering::MaterialKeyword::None;
        registered = services.RegisterAndPrewarmMaterial(material, doc, extraKeywords);
        if (!registered)
            return nullptr;
        // The atlas is a runtime texture: bound by handle, as a video frame is.
        registered->SetTexture(albedo, atlas.Color);
        registered->SetBindlessTextureIndex(albedo, services.Textures().GetBindlessIndex(atlas.Color));
        registered->SetTexture(normal, atlas.NormalDepth);
        registered->SetBindlessTextureIndex(normal, services.Textures().GetBindlessIndex(atlas.NormalDepth));
        if (atlas.Surface.IsValid())
        {
            registered->SetTexture(surfaceSlot, atlas.Surface);
            registered->SetBindlessTextureIndex(surfaceSlot, services.Textures().GetBindlessIndex(atlas.Surface));
        }
        if (atlas.Silhouette.IsValid())
        {
            registered->SetTexture(silhouette, atlas.Silhouette);
            registered->SetBindlessTextureIndex(silhouette, services.Textures().GetBindlessIndex(atlas.Silhouette));
        }
    }
    else
    {
        // The same atlas gains its mips over several frames: only the ready mip changes.
        Mathematics::Vector4 current{};
        if (!registered->GetVector(atlasProperty, current.v, 4) || current.w != atlasParams.w)
            registered->SetVector(atlasProperty, atlasParams.v, 4);
    }
    if (source == ImpostorCardSource::Plant && windSource)
    {
        // The atlas is a rest pose. Wind can change without a new bake.
        for (const StringId property : {HashStringId("windStrength"), HashStringId("windParams")})
        {
            Mathematics::Vector4 value{}, current{};
            if (windSource->GetVector(property, value.v, 4) &&
                (!registered->GetVector(property, current.v, 4) ||
                 !std::equal(std::begin(value.v), std::end(value.v), std::begin(current.v))))
                registered->SetVector(property, value.v, 4);
        }
        const StringId illustration = HashStringId("impostorIllustrated");
        const float painted = windSource->GetFloat(HashStringId("unlit")) > 0.5f &&
                              windSource->GetFloat(HashStringId("paintedLight")) > 0.0f ? 1.0f : 0.0f;
        if (registered->GetFloat(illustration) != painted)
            registered->SetFloat(illustration, painted);
        const StringId volumes = HashStringId("useSceneWindVolumes");
        const float enabled = windSource->GetFloat(volumes, 1.0f);
        if (registered->GetFloat(volumes) != enabled)
            registered->SetFloat(volumes, enabled);
    }
    return registered->GetGraphicsPipelineId().IsValid() ? registered : nullptr;
}

std::vector<uint32> ImpostorStage::PartMeshIndices(const RenderServices& services,
                                                   std::span<const Rendering::MeshGPUHandle> parts)
{
    std::vector<uint32> indices;
    indices.reserve(parts.size());
    const Rendering::MeshGPURegistry& registry = services.GetMeshGPURegistry();
    for (const Rendering::MeshGPUHandle part : parts)
    {
        const Rendering::MeshGPUEntry* entry = registry.Find(part);
        if (!entry || entry->gpuMeshIndex == 0xFFFFFFFFu)
            return {};
        indices.push_back(entry->gpuMeshIndex);
    }
    return indices;
}

bool ImpostorStage::Link(RenderServices& services, std::span<const uint32> partMeshes, const Material& card,
                         float switchCoverage) const
{
    Rendering::GPUScene* scene = services.GetGPUScene();
    const uint32 cardMesh = m_CardMeshIndex.load(std::memory_order_relaxed);
    const uint32 cardMaterial = card.GetGpuSceneMaterialIndex();
    // The CPU draw path of the compatibility profile has no scatter to select the card.
    if (!scene || partMeshes.empty() || cardMesh == kNoCardMesh || cardMaterial == 0xFFFFFFFFu
        || !services.GetProfile().UseGpuDrivenDraws)
        return false;
    // The scatter routes a card through the material-dependent shadow rows, as an alpha-masked
    // material with a vertex modifier always is.
    if (services.Materials().GetMaterialDepthClass(cardMaterial) != Rendering::MaterialDepthClass::MaterialDependent)
    {
        Logger::Log::Error("ImpostorStage: card material {} is not material-dependent in depth; it is not linked",
                           cardMaterial);
        return false;
    }
    // The scatter measures the switch on the sphere the atlas was baked on (impostorBounds.w).
    float bounds[4]{};
    if (!card.GetVector(HashStringId("impostorBounds"), bounds, 4) || !(bounds[3] > 0.0f))
    {
        Logger::Log::Error("ImpostorStage: card material {} has no impostorBounds radius; it is not linked",
                           cardMaterial);
        return false;
    }
    return scene->SetMeshImpostorGroup(partMeshes, cardMaterial, cardMesh, switchCoverage, bounds[3]);
}

void ImpostorStage::Unlink(RenderServices& services, std::span<const uint32> partMeshes)
{
    Rendering::GPUScene* scene = services.GetGPUScene();
    if (!scene)
        return;
    if (!partMeshes.empty())
        scene->ClearMeshImpostorGroup(partMeshes.front());
}

void ImpostorStage::SubmitCards(RenderServices& services, uint64 worldId, std::span<const Material* const> cards) const
{
    if (cards.empty() || !m_CardMesh.IsValid())
        return;
    // A card is alpha-masked and casts a shadow; the scatter, not this record, decides which
    // instances draw it, so the record names no instance of its own and every layer.
    const uint32 flags = kSubmissionFlagCastShadows | 2u
                         | Rendering::DepthClassInstanceFlagBits(Rendering::MaterialDepthClass::MaterialDependent);
    std::vector<WorldSubmissionRecord> records;
    uint64 revision = Hashing::kFnv1a64OffsetBasis;
    for (const auto& view : services.Views().GetViews())
    {
        if (view.worldId != 0 && view.worldId != worldId)
            continue;
        for (const Material* card : cards)
        {
            WorldSubmissionRecord record{};
            record.viewId = view.id;
            record.meshHandle = m_CardMesh;
            record.material = card;
            record.renderLayerMask = Rendering::RenderLayerMask::All();
            record.flags = flags;
            records.push_back(record);
            revision = Hashing::HashCombine(revision, Hashing::HashPointer(card));
            revision = Hashing::HashCombine(revision, static_cast<uint64>(view.id));
        }
    }
    // A nonzero revision names an unchanged record set, so equal frames keep their batch keys.
    if (!records.empty())
        services.SubmitWorldSubmissions(records, revision | 1u);
}

void ImpostorStage::OnDeviceRebuilt(Rendering::IDevice* /*device*/)
{
    // The card mesh and prewarmed card pipelines are registered again after device rebuild.
    m_CardMeshIndex.store(kNoCardMesh, std::memory_order_relaxed);
    m_PrewarmedCardMask.store(0u, std::memory_order_release);
}

} // namespace GameEngine::Engine::Renderer
