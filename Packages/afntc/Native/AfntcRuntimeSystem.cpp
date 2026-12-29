#include "AfntcRuntimeSystem.h"

#include "AfntcCodec.h"
#include "AfntcComponent.h"
#include "AfntcGpuPack.h"
#include "Components/Rendering/MeshRenderer.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialRegistry.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Utils/TextureUploadHelpers.h"
#include "Types/FlatSet.h"
#include "Types/StringId.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace GameEngine::Afntc
{
namespace
{

bool ReadBinaryFile(const std::filesystem::path& path, std::vector<std::uint8_t>& outBytes, std::string& outError)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
    {
        outError = "Could not open AF-NTC file: " + path.string();
        return false;
    }
    const std::streamsize size = file.tellg();
    if (size <= 0)
    {
        outError = "AF-NTC file is empty: " + path.string();
        return false;
    }
    outBytes.resize(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    if (!file.read(reinterpret_cast<char*>(outBytes.data()), size))
    {
        outError = "Failed reading AF-NTC file: " + path.string();
        return false;
    }
    return true;
}

std::vector<Rendering::TextureMipUploadEntry> BuildMipEntries(const std::vector<PackedAfntcTextureMip>& mips)
{
    std::vector<Rendering::TextureMipUploadEntry> entries;
    entries.reserve(mips.size());
    for (const PackedAfntcTextureMip& mip : mips)
    {
        entries.push_back(Rendering::TextureMipUploadEntry{
            mip.Rgba8.data(),
            mip.Rgba8.size(),
            mip.Width,
            mip.Height,
        });
    }
    return entries;
}

} // namespace

AfntcRuntimeSystem::AfntcRuntimeSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

AfntcRuntimeSystem::~AfntcRuntimeSystem()
{
    ReleaseAll();
}

bool AfntcRuntimeSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Bindings.Empty())
        return true;
    return world.Query<ECS::Read<Components::AfntcSurface>>().Count() != 0u;
}

void AfntcRuntimeSystem::ReleaseAssetResources(AssetResources& res)
{
    if (!m_RenderServices)
        return;
    auto& texService = m_RenderServices->Textures();
    if (res.Pyr0.IsValid())
        texService.DiscardTextureDeferred(res.Pyr0);
    if (res.Pyr1.IsValid())
        texService.DiscardTextureDeferred(res.Pyr1);
    if (res.Weights.IsValid())
        texService.DiscardTextureDeferred(res.Weights);
    res = AssetResources{};
}

void AfntcRuntimeSystem::ReleaseAll()
{
    for (auto& [hash, res] : m_Assets)
        ReleaseAssetResources(res);
    m_Assets.Clear();
    m_Bindings.Clear();
}

bool AfntcRuntimeSystem::EnsureAssetLoaded(uint64_t pathHash, AssetResources& outResources)
{
    if (const AssetResources* existing = m_Assets.Find(pathHash))
    {
        outResources = *existing;
        return existing->Valid;
    }

    AssetResources res{};
    if (!m_RenderServices || pathHash == 0u)
    {
        m_Assets.InsertOrAssign(pathHash, res);
        return false;
    }

    const std::string pathStr = AfntcPathStore::Get().Resolve(pathHash);
    if (pathStr.empty())
    {
        m_Assets.InsertOrAssign(pathHash, res);
        return false;
    }

    std::vector<std::uint8_t> bytes;
    std::string error;
    if (!ReadBinaryFile(std::filesystem::path(pathStr), bytes, error))
    {
        Logger::Log::Warning("AfntcRuntimeSystem: {}", error);
        m_Assets.InsertOrAssign(pathHash, res);
        return false;
    }

    AfntcAsset asset{};
    if (!ParseAfntc(bytes, asset, &error))
    {
        Logger::Log::Warning("AfntcRuntimeSystem: failed to parse '{}': {}", pathStr, error);
        m_Assets.InsertOrAssign(pathHash, res);
        return false;
    }

    PackedAfntcGpuData packed{};
    if (!PackAfntcGpuData(asset, packed, &error))
    {
        Logger::Log::Warning("AfntcRuntimeSystem: failed to pack '{}': {}", pathStr, error);
        m_Assets.InsertOrAssign(pathHash, res);
        return false;
    }

    auto& texService = m_RenderServices->Textures();
    const std::vector<Rendering::TextureMipUploadEntry> pyr0Entries = BuildMipEntries(packed.Pyr0Mips);
    res.Pyr0 = texService.CreateTextureFromMips(
        Rendering::TextureFormat::RGBA8_UNORM, pyr0Entries, "AfntcPyr0", error);
    if (!res.Pyr0.IsValid())
    {
        Logger::Log::Warning("AfntcRuntimeSystem: failed uploading pyr0 for '{}': {}", pathStr, error);
        m_Assets.InsertOrAssign(pathHash, res);
        return false;
    }

    if (packed.HasAux && !packed.Pyr1Mips.empty())
    {
        const std::vector<Rendering::TextureMipUploadEntry> pyr1Entries = BuildMipEntries(packed.Pyr1Mips);
        res.Pyr1 = texService.CreateTextureFromMips(
            Rendering::TextureFormat::RGBA8_UNORM, pyr1Entries, "AfntcPyr1", error);
        if (!res.Pyr1.IsValid())
        {
            Logger::Log::Warning("AfntcRuntimeSystem: failed uploading pyr1 for '{}': {}", pathStr, error);
            ReleaseAssetResources(res);
            m_Assets.InsertOrAssign(pathHash, res);
            return false;
        }
    }

    const std::array<Rendering::TextureMipUploadEntry, 1> weightEntries{{
        {
            packed.Weights.Rgba16f.data(),
            packed.Weights.Rgba16f.size() * sizeof(std::uint16_t),
            packed.Weights.Width,
            packed.Weights.Height,
        },
    }};
    res.Weights = texService.CreateTextureFromMips(
        Rendering::TextureFormat::R16G16B16A16_FLOAT, weightEntries, "AfntcWeights", error);
    if (!res.Weights.IsValid())
    {
        Logger::Log::Warning("AfntcRuntimeSystem: failed uploading weights for '{}': {}", pathStr, error);
        ReleaseAssetResources(res);
        m_Assets.InsertOrAssign(pathHash, res);
        return false;
    }

    res.MaterialGuid = GUID::Derive(GUID::Null(), "afntc/material/" + std::to_string(pathHash));
    const MaterialDocument doc = BuildAfntcMaterialDocument(asset, packed, "AFNTC_" + asset.Header.MaterialId);
    Engine::Renderer::Material* mat = m_RenderServices->RegisterAndPrewarmMaterial(res.MaterialGuid, doc);
    if (!mat)
    {
        Logger::Log::Warning("AfntcRuntimeSystem: failed registering material for '{}'", pathStr);
        ReleaseAssetResources(res);
        m_Assets.InsertOrAssign(pathHash, res);
        return false;
    }

    const StringId albedoSlot = HashStringId("albedoMap");
    const StringId normalSlot = HashStringId("normalMap");
    const StringId mrSlot = HashStringId("metallicRoughnessMap");

    mat->SetTexture(albedoSlot, res.Pyr0);
    mat->SetBindlessTextureIndex(albedoSlot, texService.GetBindlessIndex(res.Pyr0));

    const Engine::Renderer::TextureHandle pyr1Handle =
        res.Pyr1.IsValid() ? res.Pyr1 : texService.GetDefaultBlackTexture();
    mat->SetTexture(normalSlot, pyr1Handle);
    mat->SetBindlessTextureIndex(normalSlot, texService.GetBindlessIndex(pyr1Handle));

    mat->SetTexture(mrSlot, res.Weights);
    mat->SetBindlessTextureIndex(mrSlot, texService.GetBindlessIndex(res.Weights));

    res.BaseExtra0 = {
        asset.Header.LodBiasShift,
        static_cast<float>(static_cast<std::uint8_t>(asset.Header.Agg)),
        static_cast<float>(static_cast<std::uint8_t>(asset.Header.LevelBlend)),
        packed.HasAux ? 1.0f : 0.0f,
    };
    res.Valid = true;
    m_Assets.InsertOrAssign(pathHash, res);
    outResources = res;
    return true;
}

void AfntcRuntimeSystem::Update(ECS::World& world, float /*deltaTime*/)
{
    if (!m_RenderServices)
        return;

    const uint64_t worldId = world.GetWorldId();
    FlatSet<uint64_t> seenEntities;

    world.Query<ECS::Read<Components::AfntcSurface>, ECS::Write<Components::MeshRenderer>>().Each(
        [&](ECS::EntityHandle entity, const Components::AfntcSurface& surface, Components::MeshRenderer& mr)
        {
            const uint64_t entityBits = entity.Bits();
            seenEntities.Insert(entityBits);
            const EntityKey key{worldId, entityBits};

            if (!surface.Enabled || surface.AssetPathHash == 0u)
            {
                if (EntityBinding* binding = m_Bindings.Find(key); binding && !binding->RestoredOriginal)
                {
                    if (binding->OriginalMaterialGuid.IsNull())
                        mr.materialAssetGuid.Clear();
                    else
                        mr.materialAssetGuid.Set(binding->OriginalMaterialGuid);
                    binding->RestoredOriginal = true;
                }
                return;
            }

            EntityBinding* binding = m_Bindings.Find(key);
            if (binding && binding->AssetPathHash == surface.AssetPathHash &&
                binding->Revision == surface.Revision && !binding->RestoredOriginal)
            {
                if (mr.materialAssetGuid.ToGuid() != binding->MaterialGuid)
                    mr.materialAssetGuid.Set(binding->MaterialGuid);
                return;
            }

            AssetResources res{};
            if (!EnsureAssetLoaded(surface.AssetPathHash, res) || !res.Valid)
                return;

            if (!binding)
            {
                EntityBinding next{};
                next.OriginalMaterialGuid = mr.materialAssetGuid.ToGuid();
                binding = &m_Bindings.InsertOrAssign(key, next);
            }

            if (Engine::Renderer::Material* mat = m_RenderServices->Materials().Registry().Find(res.MaterialGuid))
            {
                const float uvParams[4]{surface.UvScaleX, surface.UvScaleY, surface.UvOffsetX, surface.UvOffsetY};
                mat->SetVector(HashStringId("afntcUvParams"), uvParams, 4);
                const float extra0[4]{
                    res.BaseExtra0[0] + surface.LodBiasShift,
                    res.BaseExtra0[1],
                    res.BaseExtra0[2],
                    res.BaseExtra0[3],
                };
                mat->SetVector(HashStringId("afntcExtra0"), extra0, 4);
            }

            mr.materialAssetGuid.Set(res.MaterialGuid);
            binding->AssetPathHash = surface.AssetPathHash;
            binding->Revision = surface.Revision;
            binding->MaterialGuid = res.MaterialGuid;
            binding->RestoredOriginal = false;
        });

    std::vector<EntityKey> stale;
    for (const auto& [key, binding] : m_Bindings)
    {
        if (key.WorldId != worldId)
            continue;
        if (!seenEntities.Contains(key.EntityBits))
        {
            const ECS::EntityHandle entity = ECS::EntityHandle::FromBits(key.EntityBits);
            if (const auto* existingMr = world.GetComponent<Components::MeshRenderer>(entity))
            {
                if (existingMr->materialAssetGuid.ToGuid() == binding.MaterialGuid)
                {
                    Components::MeshRenderer updated = *existingMr;
                    if (binding.OriginalMaterialGuid.IsNull())
                        updated.materialAssetGuid.Clear();
                    else
                        updated.materialAssetGuid.Set(binding.OriginalMaterialGuid);
                    world.AddComponentImmediate(entity, updated);
                }
            }
            stale.push_back(key);
        }
    }
    for (const EntityKey& key : stale)
        m_Bindings.Erase(key);
}

} // namespace GameEngine::Afntc
