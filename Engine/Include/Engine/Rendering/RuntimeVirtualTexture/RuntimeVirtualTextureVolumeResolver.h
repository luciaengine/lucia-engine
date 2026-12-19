#pragma once

#include "AssetCore/GUID.h"
#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureTypes.h"
#include "Rendering/Core/Handle.h"

#include <array>
#include <cstdint>
#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Engine::Renderer
{

class TextureService;

// One enabled authored volume after extraction. Texture handles are real resident GPU textures;
// SourcesReady is false while a configured layer or the weight map is still loading or failed.
struct RuntimeVirtualTextureVolumeSource
{
    uint64 WorldId = 0u;
    uint64 EntityKey = 0u;
    RuntimeVirtualTextureDesc Desc{};
    std::array<Rendering::TextureHandle, kRuntimeVirtualTextureMaxLayers> Layers{};
    Rendering::TextureHandle WeightMap{};
    std::array<RuntimeVirtualTextureLayerConfig, kRuntimeVirtualTextureMaxLayers> LayerConfigs{};
    std::array<GUID, kRuntimeVirtualTextureMaxLayers> LayerGuids{};
    GUID WeightGuid{};
    std::array<uint64, kRuntimeVirtualTextureMaxLayers> LayerRevisions{};
    uint64 WeightRevision = 0u;
    bool HasLayer = false;
    bool SourcesReady = false;
};

// Resolves enabled RuntimeVirtualTextureVolume entities of one world into CPU extraction records.
// World bounds come from the transformed unit cube. A configured layer or weight map must have a
// resident TextureService handle; unused layer slots bind the service's white fallback at weight 0.
class RuntimeVirtualTextureVolumeResolver
{
  public:
    static void Extract(ECS::World& world, TextureService& textures, uint64 worldId,
                        std::vector<RuntimeVirtualTextureVolumeSource>& out);
};

} // namespace GameEngine::Engine::Renderer
