#include "Engine/Rendering/Systems/GaussianSplatExtractionSystem.h"

#include "Assets/AssetManager.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"
#include "GaussianSplatting/SplatLodAndSort.h"
#include "Logger/Logger.h"
#include "Mathematics/Matrix4x4.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{

struct EntitySplatOverride
{
    std::shared_ptr<const GaussianSplatting::SplatCloud> CloudOverride;
    std::shared_ptr<const GaussianSplatting::SplatRegionTable> Regions;
};

struct EntityOverrideKey
{
    uint64 WorldId = 0u;
    uint64 EntityBits = 0u;

    bool operator==(const EntityOverrideKey&) const = default;
    bool operator<(const EntityOverrideKey& rhs) const
    {
        if (WorldId != rhs.WorldId)
            return WorldId < rhs.WorldId;
        return EntityBits < rhs.EntityBits;
    }
};

std::mutex g_OverrideMutex;
std::vector<std::pair<EntityOverrideKey, EntitySplatOverride>> g_EntityOverrides;
std::atomic<uint64> g_CacheGeneration{1u};

EntitySplatOverride FindOverrideLocked(EntityOverrideKey key)
{
    for (const auto& entry : g_EntityOverrides)
    {
        if (entry.first == key)
            return entry.second;
    }
    return {};
}

void UpsertOverrideLocked(EntityOverrideKey key, EntitySplatOverride value)
{
    for (auto& entry : g_EntityOverrides)
    {
        if (entry.first == key)
        {
            entry.second = std::move(value);
            return;
        }
    }
    g_EntityOverrides.emplace_back(key, std::move(value));
}

bool ReadFileBytes(const std::filesystem::path& path, std::vector<uint8>& outBytes)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
        return false;
    const std::streamsize size = in.tellg();
    if (size <= 0)
        return false;
    outBytes.resize(static_cast<size_t>(size));
    in.seekg(0, std::ios::beg);
    return static_cast<bool>(in.read(reinterpret_cast<char*>(outBytes.data()), size));
}

} // namespace

GaussianSplatExtractionSystem::GaussianSplatExtractionSystem(RenderServices* renderServices)
    : m_RenderServices(renderServices)
{
}

std::shared_ptr<const GaussianSplatting::SplatCloud> GaussianSplatExtractionSystem::LoadSplatCloudFromAssetPath(
    const std::string& assetPath, std::string* outError)
{
    if (assetPath.empty())
        return nullptr;

    std::filesystem::path path(assetPath);
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) && path.is_relative())
    {
        if (const AssetManager* am = EngineCore::GetInstance().TryGetAssetManager())
            path = am->ResolveAssetPath(assetPath);
    }

    std::vector<uint8> bytes;
    if (!ReadFileBytes(path, bytes))
    {
        if (outError)
            *outError = "Failed to read splat asset: " + path.string();
        return nullptr;
    }

    const std::string ext = LowerCaseExtension(path);
    GaussianSplatting::SplatCloud cloud =
        (ext == ".sog") ? GaussianSplatting::LoadSplatCloudFromSog(bytes, outError)
                        : GaussianSplatting::LoadSplatCloudFromPly(bytes, outError);
    if (cloud.Empty())
        return nullptr;

    return std::make_shared<GaussianSplatting::SplatCloud>(std::move(cloud));
}

void GaussianSplatExtractionSystem::SetEntityRegionTable(
    uint64 worldId,
    uint64 entityBits,
    std::shared_ptr<const GaussianSplatting::SplatRegionTable> table)
{
    std::lock_guard<std::mutex> lock(g_OverrideMutex);
    EntitySplatOverride entry = FindOverrideLocked({worldId, entityBits});
    entry.Regions = std::move(table);
    UpsertOverrideLocked({worldId, entityBits}, std::move(entry));
}

void GaussianSplatExtractionSystem::SetEntityCloudOverride(
    uint64 worldId,
    uint64 entityBits,
    std::shared_ptr<const GaussianSplatting::SplatCloud> cloud,
    std::shared_ptr<const GaussianSplatting::SplatRegionTable> table)
{
    std::lock_guard<std::mutex> lock(g_OverrideMutex);
    UpsertOverrideLocked({worldId, entityBits}, EntitySplatOverride{std::move(cloud), std::move(table)});
}

std::shared_ptr<const GaussianSplatting::SplatRegionTable> GaussianSplatExtractionSystem::GetEntityRegionTable(
    uint64 worldId, uint64 entityBits)
{
    std::lock_guard<std::mutex> lock(g_OverrideMutex);
    return FindOverrideLocked({worldId, entityBits}).Regions;
}

std::shared_ptr<const GaussianSplatting::SplatCloud> GaussianSplatExtractionSystem::GetEntityCloudOverride(
    uint64 worldId, uint64 entityBits)
{
    std::lock_guard<std::mutex> lock(g_OverrideMutex);
    return FindOverrideLocked({worldId, entityBits}).CloudOverride;
}

void GaussianSplatExtractionSystem::ClearEntityRegionTable(uint64 worldId, uint64 entityBits)
{
    std::lock_guard<std::mutex> lock(g_OverrideMutex);
    const EntityOverrideKey key{worldId, entityBits};
    std::erase_if(g_EntityOverrides, [key](const auto& entry) { return entry.first == key; });
}

void GaussianSplatExtractionSystem::InvalidateCache(const std::string& assetPath)
{
    if (!assetPath.empty())
        m_CloudCache.Erase(assetPath);
}

void GaussianSplatExtractionSystem::InvalidateAllCaches()
{
    g_CacheGeneration.fetch_add(1u, std::memory_order_relaxed);
}

const GaussianSplatExtractionSystem::CachedLodCloud* GaussianSplatExtractionSystem::GetOrLoadCached(
    const std::string& assetPath)
{
    if (assetPath.empty())
        return nullptr;
    const uint64 gen = g_CacheGeneration.load(std::memory_order_relaxed);
    if (m_ObservedCacheGeneration != gen)
    {
        m_CloudCache.Clear();
        m_ObservedCacheGeneration = gen;
    }
    if (const auto* cached = m_CloudCache.Find(assetPath))
        return cached->Levels.empty() ? nullptr : cached;

    std::string err;
    auto loaded = LoadSplatCloudFromAssetPath(assetPath, &err);
    CachedLodCloud entry{};
    if (loaded && !loaded->Empty())
    {
        if (loaded->Size() > 256u)
        {
            GaussianSplatting::SplatLodChain chain = GaussianSplatting::BuildSplatLodChain(*loaded, 4u, 0.08f);
            entry.Levels.reserve(chain.Levels.size());
            for (auto& lvl : chain.Levels)
            {
                if (!lvl.Empty())
                    entry.Levels.push_back(std::make_shared<GaussianSplatting::SplatCloud>(std::move(lvl)));
            }
        }
        if (entry.Levels.empty())
            entry.Levels.push_back(std::move(loaded));
    }
    else if (!err.empty())
    {
        LOG_WARNING("GaussianSplatExtraction: {}", err);
    }
    const CachedLodCloud& stored = m_CloudCache.InsertOrAssign(assetPath, std::move(entry));
    return stored.Levels.empty() ? nullptr : &stored;
}

void GaussianSplatExtractionSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    if (!m_RenderServices)
        return;

    Mathematics::Vector3 activeCameraPos{};
    bool hasCamera = false;
    for (const auto& view : m_RenderServices->Views().GetViews())
    {
        if (const auto* cam = m_RenderServices->Views().FindCameraData(view.cameraId))
        {
            activeCameraPos = Mathematics::Vector3{static_cast<float32>(cam->Eye.X),
                                                   static_cast<float32>(cam->Eye.Y),
                                                   static_cast<float32>(cam->Eye.Z)};
            hasCamera = true;
            break;
        }
    }

    const uint64 worldId = world.GetWorldId();
    world.Query<ECS::Read<Components::WorldTransform>, ECS::Read<Components::GaussianSplatRenderer>>()
        .Each([&](ECS::EntityHandle e,
                  const Components::WorldTransform& wt,
                  const Components::GaussianSplatRenderer& comp)
              {
                  if (!comp.Visible)
                      return;

                  const Mathematics::Vector3 posF{static_cast<float32>(wt.Position.X),
                                                  static_cast<float32>(wt.Position.Y),
                                                  static_cast<float32>(wt.Position.Z)};

                  auto populateCommon = [&](GaussianSplatSubmission& sub)
                  {
                      sub.EntityKey = (worldId << 32u) ^ e.Bits();
                      sub.WorldMatrix = Mathematics::Matrix4x4::FromBasis(wt.Basis, posF);
                      sub.OpacityScale = std::max(comp.OpacityScale, 0.0f);
                      sub.MaxShDegree = std::min(comp.MaxShDegree, 3u);
                      sub.WindStrength = std::clamp(comp.WindStrength, 0.0f, 4.0f);
                      sub.AnimationSpeed = std::clamp(comp.AnimationSpeed, 0.0f, 4.0f);
                      sub.AtmosphericFogStrength = std::clamp(comp.AtmosphericFogStrength, 0.0f, 2.0f);
                      sub.SunRimStrength = std::clamp(comp.SunRimStrength, 0.0f, 4.0f);
                      sub.ModifierParams = Mathematics::Vector4{
                          comp.ModifierParam0, comp.ModifierParam1, comp.ModifierParam2, comp.ModifierParam3};
                      if (comp.ModifierShader[0] != '\0')
                          sub.ModifierShaders.emplace_back(comp.ModifierShader);
                  };

                  if (comp.SourceMode == Components::GaussianSplatSourceMode::Procedural)
                  {
                      if (comp.ProceduralGeneratorShader[0] == '\0' || comp.ProceduralSplatCount == 0u)
                          return;

                      GaussianSplatSubmission sub{};
                      sub.Procedural = true;
                      sub.ProceduralGeneratorShader = comp.ProceduralGeneratorShader;
                      sub.ProceduralSplatCount = comp.ProceduralSplatCount;
                      sub.ProceduralSeed = comp.ProceduralSeed;
                      sub.MaxShDegree = 0u;
                      populateCommon(sub);
                      sub.MaxShDegree = 0u;
                      m_RenderServices->SubmitGaussianSplats(worldId, std::move(sub));
                      return;
                  }

                  if (comp.AssetPath[0] == '\0')
                      return;
                  const std::string path(comp.AssetPath);
                  EntitySplatOverride overrideEntry{};
                  {
                      std::lock_guard<std::mutex> lock(g_OverrideMutex);
                      overrideEntry = FindOverrideLocked({worldId, e.Bits()});
                  }

                  std::shared_ptr<const GaussianSplatting::SplatCloud> selectedCloud = overrideEntry.CloudOverride;
                  if (!selectedCloud)
                  {
                      const CachedLodCloud* cached = GetOrLoadCached(path);
                      if (!cached || cached->Levels.empty())
                          return;

                      size_t lodIdx = 0u;
                      if (!overrideEntry.Regions && hasCamera && cached->Levels.size() > 1u)
                      {
                          const Mathematics::Vector3 delta = posF - activeCameraPos;
                          const float32 dist = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
                          const float32 radius = std::max(
                              (cached->Levels[0]->Bounds.max - cached->Levels[0]->Bounds.min).Length() * 0.5f, 0.5f);
                          const float32 ratio = dist / radius;
                          if (ratio > 24.0f)
                              lodIdx = std::min<size_t>(3u, cached->Levels.size() - 1u);
                          else if (ratio > 12.0f)
                              lodIdx = std::min<size_t>(2u, cached->Levels.size() - 1u);
                          else if (ratio > 5.0f)
                              lodIdx = std::min<size_t>(1u, cached->Levels.size() - 1u);
                      }
                      selectedCloud = cached->Levels[lodIdx];
                  }

                  GaussianSplatSubmission sub{};
                  sub.Cloud = std::move(selectedCloud);
                  sub.Regions = std::move(overrideEntry.Regions);
                  populateCommon(sub);
                  m_RenderServices->SubmitGaussianSplats(worldId, std::move(sub));
              });
}

} // namespace GameEngine::Engine::Renderer
