#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureVolumeResolver.h"

#include "Components/Rendering/RuntimeVirtualTextureVolume.h"
#include "Components/Transform.h"
#include "ECS/Entity.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/TextureService.h"
#include "Mathematics/Matrix4x4.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{
namespace
{

// World-axis-aligned bounds of the transformed unit cube. The row sums are the support of the
// rotated cube on each world axis, so a rotated volume keeps the full extent it occupies.
bool ComputeWorldBounds(const Components::WorldTransform& transform, Mathematics::Vector3& outMin,
                        Mathematics::Vector3& outMax)
{
    const Mathematics::Vector3 center = transform.GetPosition() - Mathematics::WorldPosition{};
    const Mathematics::Matrix4x4 matrix = transform.ToMatrix4x4(center);
    Mathematics::Vector3 halfExtents(0.0f, 0.0f, 0.0f);
    for (int row = 0; row < 3; ++row)
    {
        float sum = 0.0f;
        for (int column = 0; column < 3; ++column)
            sum += std::fabs(matrix[column][row]);
        halfExtents[row] = sum * 0.5f;
    }
    if (!(halfExtents.x > 0.0f) || !(halfExtents.y > 0.0f) || !(halfExtents.z > 0.0f) ||
        !std::isfinite(halfExtents.x) || !std::isfinite(halfExtents.y) || !std::isfinite(halfExtents.z) ||
        !std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(center.z))
        return false;
    outMin = center - halfExtents;
    outMax = center + halfExtents;
    return true;
}

bool ValidLayerConfig(const Components::RuntimeVirtualTextureVolume& volume, uint32 layer)
{
    const float tiling = volume.LayerTiling[layer];
    const float weight = volume.LayerWeight[layer];
    const int32 channel = volume.LayerWeightChannel[layer];
    if (!std::isfinite(tiling) || !(tiling > 0.0f) || !std::isfinite(weight) || weight < 0.0f)
        return false;
    return channel >= static_cast<int32>(RuntimeVirtualTextureWeightSource::Constant) &&
           channel <= static_cast<int32>(RuntimeVirtualTextureWeightSource::SplatAlpha);
}

uint64 ExternalRevision(const TextureService& textures, const GUID& guid)
{
    const std::optional<TextureService::ExternalTextureState> state = textures.FindExternalTexture(guid);
    return state ? state->Revision : 0u;
}

RuntimeVirtualTextureLayerConfig ToLayerConfig(const Components::RuntimeVirtualTextureVolume& volume,
                                               uint32 layer)
{
    RuntimeVirtualTextureLayerConfig config{};
    config.Tiling = volume.LayerTiling[layer];
    config.Weight = volume.LayerWeight[layer];
    config.WeightSource = static_cast<RuntimeVirtualTextureWeightSource>(volume.LayerWeightChannel[layer]);
    return config;
}

RuntimeVirtualTextureVolumeSource ResolveVolume(ECS::EntityHandle entity,
                                                const Components::RuntimeVirtualTextureVolume& volume,
                                                const Components::WorldTransform& transform,
                                                TextureService& textures, uint64 worldId)
{
    RuntimeVirtualTextureVolumeSource source{};
    source.WorldId = worldId;
    source.EntityKey = entity.Bits();
    source.Desc.Projection = static_cast<RuntimeVirtualTextureProjection>(static_cast<int32>(volume.Projection));
    source.Desc.PageCountX = volume.PageCountX;
    source.Desc.PageCountY = volume.PageCountY;
    source.Desc.MaxMipLevels = volume.MaxMipLevels;
    source.Desc.PhysicalPages = volume.PhysicalPages;
    source.Desc.PageSize = kRuntimeVirtualTexturePageSize;
    source.Desc.Gutter = kRuntimeVirtualTextureGutter;
    bool configValid = static_cast<int32>(volume.Projection) >= 0 && static_cast<int32>(volume.Projection) <= 2;
    configValid = configValid && volume.PageCountX > 0u && volume.PageCountY > 0u &&
                  volume.MaxMipLevels > 0u && volume.PhysicalPages > 0u;
    if (!ComputeWorldBounds(transform, source.Desc.WorldMin, source.Desc.WorldMax))
        configValid = false;
    if (!source.Desc.IsValid())
        configValid = false;

    bool needsWeightMap = false;
    for (uint32 layer = 0u; layer < kRuntimeVirtualTextureMaxLayers; ++layer)
    {
        configValid = configValid && ValidLayerConfig(volume, layer);
        source.LayerConfigs[layer] = ToLayerConfig(volume, layer);
        const GUID guid = volume.Layers[layer].ToGuid();
        source.LayerGuids[layer] = guid;
        if (guid.IsNull())
        {
            source.Layers[layer] = textures.GetDefaultWhiteTexture();
            source.LayerConfigs[layer].Weight = 0.0f;
            continue;
        }
        needsWeightMap |= source.LayerConfigs[layer].WeightSource != RuntimeVirtualTextureWeightSource::Constant;
        source.HasLayer = true;
        source.Layers[layer] = textures.GetOrUpload(guid);
        source.LayerRevisions[layer] = ExternalRevision(textures, guid);
    }

    source.WeightGuid = volume.WeightMap.ToGuid();
    if (!source.WeightGuid.IsNull())
    {
        source.WeightMap = textures.GetOrUpload(source.WeightGuid);
        source.WeightRevision = ExternalRevision(textures, source.WeightGuid);
    }

    else if (!needsWeightMap)
        source.WeightMap = textures.GetDefaultWhiteTexture();

    bool handlesValid = source.HasLayer && source.WeightMap.IsValid();
    for (uint32 layer = 0u; layer < kRuntimeVirtualTextureMaxLayers; ++layer)
    {
        if (!source.LayerGuids[layer].IsNull() && !source.Layers[layer].IsValid())
            handlesValid = false;
    }
    source.SourcesReady = configValid && handlesValid;
    return source;
}

} // namespace

void RuntimeVirtualTextureVolumeResolver::Extract(ECS::World& world, TextureService& textures,
                                                  uint64 worldId,
                                                  std::vector<RuntimeVirtualTextureVolumeSource>& out)
{
    out.clear();
    world.Query<ECS::Read<Components::RuntimeVirtualTextureVolume>, ECS::Read<Components::WorldTransform>>()
        .Each([&](ECS::EntityHandle entity, const Components::RuntimeVirtualTextureVolume& volume,
                  const Components::WorldTransform& transform)
        {
            if (!volume.Enabled)
                return;
            out.push_back(ResolveVolume(entity, volume, transform, textures, worldId));
        });
    std::sort(out.begin(), out.end(), [](const RuntimeVirtualTextureVolumeSource& a,
                                         const RuntimeVirtualTextureVolumeSource& b)
    { return a.EntityKey < b.EntityKey; });
}

} // namespace GameEngine::Engine::Renderer
