#pragma once

#include "AssetCore/GUID.h"
#include "ECS/Systems.h"
#include "Types/Types.h"
#include "Engine/Rendering/2D/SpriteRenderFeature.h"
#include "Engine/Rendering/SortingLayers.h"

#include <cstddef>
#include <optional>

namespace GameEngine
{
class AssetManager;
namespace Components
{
struct AnimatedSprite2D;
struct WorldTransform;
}
namespace ECS
{
template <typename T> class Writable;
}
}

namespace GameEngine::Engine::Renderer
{
class RenderServices;

/**
 * @brief Advances every AnimatedSprite2D's playback clock and extracts the
 * resolved frames into SpriteRenderFeature.
 *
 * Advancing and extracting share one pass because they share the asset
 * resolution: splitting them would resolve each .spriteframes twice per frame,
 * and there is no earlier phase to advance in anyway — the extraction runs after
 * TransformHierarchy (Extraction phase) because the world matrix it reads is
 * produced there.
 *
 * The renderer has no ECS access of its own, so this is the only seam between
 * the world and the sprite GPU state.
 */
class SpriteAnimationSystem : public ECS::ISystem
{
public:
    explicit SpriteAnimationSystem(RenderServices* renderServices);

    const char* GetName() const override { return "SpriteAnimation"; }
    void Update(ECS::World& world, float32 deltaTime) override;

private:
    void AdvanceAndExtractSprite(ECS::World& world, AssetManager& assets, ECS::EntityHandle entity,
                                 const Components::AnimatedSprite2D& sprite,
                                 const Components::WorldTransform& worldTransform, float32 deltaTime, std::optional<bool>& hasSortingGroups, std::size_t sortingScanBudget);
    /** Frame pixel extent of a sprite sheet, needed to size a quad from PixelsPerUnit. */
    struct TextureSize
    {
        float32 Width = 0.0f;
        float32 Height = 0.0f;
    };

    /** Read dimensions from the asset manager’s current resident texture. */
    std::optional<TextureSize> ResolveTextureSize(const GUID& textureGuid);

    RenderServices* m_RenderServices = nullptr;
    std::vector<SpriteDraw> m_Draws;
    std::vector<std::pair<uint64, SpriteLightDraw>> m_LightEntries;
    std::vector<SpriteLightDraw> m_PackedLights;
    std::vector<SpriteShadowSegmentWorld> m_ShadowSegments;
    Rendering::SortingLayers m_SortingLayers;
    uint64 m_SortingLayersRevision = UINT64_MAX;
};

} // namespace GameEngine::Engine::Renderer
