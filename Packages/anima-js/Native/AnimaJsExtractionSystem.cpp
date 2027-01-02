#include "AnimaJsExtractionSystem.h"

#include "AnimaJsAssetCache.h"
#include "AnimaJsComponent.h"
#include "AnimaJsMeshBuilder.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "Engine/Rendering/TextureService.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Utils/TextureUploadHelpers.h"
#include "Types/FlatSet.h"
#include "Types/Fnv1a.h"
#include "Types/StringId.h"

#include <algorithm>
#include <cstring>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::AnimaJs
{
namespace
{

uint64_t HashFloatBits(uint64_t h, float v) noexcept
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

} // namespace

AnimaJsExtractionSystem::AnimaJsExtractionSystem(
    Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

AnimaJsExtractionSystem::~AnimaJsExtractionSystem()
{
    if (!m_RenderServices)
        return;

    const StringId albedoSlot = HashStringId("albedoMap");
    m_TexturedMaterials.ForEach([&](uint64_t /*key*/, const GUID& matGuid) {
        if (auto* mat = m_RenderServices->Materials().Registry().Find(matGuid))
            m_RenderServices->Textures().BindMaterialTexture(mat, albedoSlot, {});
        m_RenderServices->Materials().Registry().Unregister(matGuid);
    });
    m_TexturedMaterials.Clear();

    m_UploadedTextures.ForEach([&](uint64_t /*key*/, const Rendering::TextureHandle& texHandle) {
        if (texHandle.IsValid())
            m_RenderServices->Textures().DiscardTextureDeferred(texHandle);
    });
    m_UploadedTextures.Clear();
}

GUID AnimaJsExtractionSystem::EnsureTexturedMaterial(const AnimaDecodedTexture& tex,
                                                     const Mathematics::Vector4& baseColor,
                                                     float roughness,
                                                     float metallic,
                                                     bool doubleSided)
{
    if (!m_RenderServices || tex.Width == 0u || tex.Height == 0u || tex.Rgba8.empty() || tex.ContentHash == 0u)
        return GUID::Null();

    Rendering::TextureHandle texHandle{};
    if (auto* foundTex = m_UploadedTextures.Find(tex.ContentHash))
    {
        texHandle = *foundTex;
    }
    else
    {
        Rendering::TextureMipUploadEntry mip{};
        mip.Pixels = tex.Rgba8.data();
        mip.SizeBytes = tex.Rgba8.size();
        mip.Width = tex.Width;
        mip.Height = tex.Height;

        std::string refusal;
        const std::string debugName = "AnimaJs_Albedo_" + std::to_string(tex.ContentHash);
        texHandle = m_RenderServices->Textures().CreateTextureFromMips(
            Rendering::TextureFormat::RGBA8_SRGB,
            std::span<const Rendering::TextureMipUploadEntry>(&mip, 1u),
            debugName.c_str(),
            refusal);
        if (!texHandle.IsValid())
            return GUID::Null();

        m_UploadedTextures.InsertOrAssign(tex.ContentHash, texHandle);
    }

    uint64_t matKey = Hashing::kFnv1a64OffsetBasis;
    matKey = Hashing::HashCombine(matKey, tex.ContentHash);
    matKey = HashFloatBits(matKey, baseColor.x);
    matKey = HashFloatBits(matKey, baseColor.y);
    matKey = HashFloatBits(matKey, baseColor.z);
    matKey = HashFloatBits(matKey, baseColor.w);
    matKey = HashFloatBits(matKey, roughness);
    matKey = HashFloatBits(matKey, metallic);
    matKey = Hashing::HashCombine(matKey, doubleSided ? 1ull : 0ull);
    if (matKey == 0u)
        matKey = 1u;

    if (auto* foundMat = m_TexturedMaterials.Find(matKey))
    {
        if (m_RenderServices->Materials().Registry().Find(*foundMat) != nullptr)
            return *foundMat;
    }

    const GUID matGuid = GUID::Derive(
        GUID::Null(), "anima-js-textured-material/" + std::to_string(matKey));
    MaterialDocument doc = MaterialDocument::CreateDefaultPBR("AnimaJs Textured");
    doc.doubleSided = doubleSided;
    doc.properties["baseColor"] = std::vector<float>{
        std::clamp(baseColor.x, 0.0f, 2.0f),
        std::clamp(baseColor.y, 0.0f, 2.0f),
        std::clamp(baseColor.z, 0.0f, 2.0f),
        std::clamp(baseColor.w, 0.0f, 1.0f)};
    doc.properties["roughness"] = std::clamp(roughness, 0.04f, 1.0f);
    doc.properties["metallic"] = std::clamp(metallic, 0.0f, 1.0f);
    doc.properties["opacity"] = std::clamp(baseColor.w, 0.0f, 1.0f);

    if (auto* mat = m_RenderServices->Materials().RegisterMaterialFromDocument(matGuid, doc))
    {
        m_RenderServices->Textures().BindMaterialTexture(mat, HashStringId("albedoMap"), texHandle);
        m_TexturedMaterials.InsertOrAssign(matKey, matGuid);
        return matGuid;
    }
    return GUID::Null();
}

bool AnimaJsExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.Empty())
        return true;
    return world.Query<ECS::Read<Components::AnimaCreature>>().Count() != 0u;
}

void AnimaJsExtractionSystem::Update(ECS::World& world, float deltaTime)
{
    const uint64_t worldId = world.GetWorldId();
    m_ChangedCasters.clear();

    m_DiskPollTimer += std::max(0.0f, deltaTime);
    const bool pollDiskThisTick = (m_DiskPollTimer >= 0.5f);
    if (pollDiskThisTick)
        m_DiskPollTimer = 0.0f;

    FlatSet<uint64_t> seenEntities;
    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> updatedBounds;
    std::vector<std::pair<ECS::EntityHandle, Components::AnimaCreature>> updatedComponents;

    world.Query<ECS::Read<Components::AnimaCreature>>().Each(
        [&](ECS::EntityHandle entity, const Components::AnimaCreature& rawComp)
        {
            const uint64_t entityBits = entity.Bits();
            seenEntities.Insert(entityBits);

            Components::AnimaCreature comp = rawComp;
            if (comp.Playing && deltaTime > 0.0f && comp.AnimationSpeed > 0.0f)
            {
                comp.Phase += deltaTime;
                updatedComponents.emplace_back(entity, comp);
            }

            Components::WorldTransform worldTransform{};
            if (const auto* wt = world.GetComponent<Components::WorldTransform>(entity))
            {
                worldTransform = *wt;
            }
            else if (const auto* tf = world.GetComponent<Components::Transform>(entity))
            {
                worldTransform.Position = tf->Position;
                worldTransform.Basis = tf->Basis;
                worldTransform.Version = 1u;
            }

            const EntityKey key{worldId, entityBits};
            CachedMesh* entry = m_Cache.Find(key);
            if (pollDiskThisTick && entry && !entry->UsedUpstreamGlb)
                AnimaJsAssetCache::Get().PollDiskAvailability(comp.SpeciesIndex, comp.PreferSculpted);

            const uint64_t desiredRev = HashAnimaCreature(comp);
            if (!entry || entry->Revision != desiredRev)
            {
                AnimaCreatureCpuMesh built = BuildAnimaCreature(comp);
                CachedMesh fresh{};
                fresh.Revision = built.Revision;
                fresh.CpuMesh = std::move(built.CpuMesh);
                fresh.AlbedoTexture = std::move(built.AlbedoTexture);
                fresh.LocalBounds = built.LocalBounds;
                fresh.BaseColor = built.BaseColor;
                fresh.Roughness = built.Roughness;
                fresh.Metallic = built.Metallic;
                fresh.DoubleSided = built.DoubleSided;
                fresh.UsedUpstreamGlb = built.UsedUpstreamGlb;
                entry = &m_Cache.InsertOrAssign(key, std::move(fresh));

                Components::LocalBounds lb{};
                lb.Box = entry->LocalBounds;
                updatedBounds.emplace_back(entity, lb);
            }

            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.CpuMesh = entry->CpuMesh;
            payload.LocalBounds = entry->LocalBounds;
            payload.GeometryRevision = entry->Revision;
            payload.BaseColor = entry->BaseColor;
            payload.Roughness = entry->Roughness;
            payload.Metallic = entry->Metallic;
            payload.DoubleSided = entry->DoubleSided;
            payload.IsTreeOrFoliage = false;
            payload.CastsShadows = comp.CastsShadows;

            if (m_RenderServices && entry->AlbedoTexture)
            {
                payload.MaterialOverrideGuid = EnsureTexturedMaterial(
                    *entry->AlbedoTexture, entry->BaseColor, entry->Roughness,
                    entry->Metallic, entry->DoubleSided);
            }

            Engine::Renderer::ProceduralMeshInstanceService::Get().UpsertEntityMesh(
                kAnimaJsProviderId,
                m_RenderServices,
                world,
                entity,
                worldTransform,
                payload,
                &m_ChangedCasters);
        });

    for (const auto& [entity, comp] : updatedComponents)
        world.AddComponentImmediate(entity, comp);

    for (const auto& [entity, lb] : updatedBounds)
        world.AddComponent(entity, lb);

    m_Cache.EraseIf([worldId, &seenEntities](const EntityKey& key, const CachedMesh&) {
        return key.WorldId == worldId && !seenEntities.Contains(key.EntityBits);
    });

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

} // namespace GameEngine::AnimaJs
