#pragma once

#include "ECS/Systems.h"
#include "Engine/Rendering/SurfaceBlendFeature.h"

namespace GameEngine::Engine::Renderer
{

class RenderServices;

/// Extracts per-entity SurfaceBlend overrides, Terrain/CBTTerrain entities, and Auto-Blend
/// Placed Assets on Terrain classifications each frame into SurfaceBlendFeature.
class SurfaceBlendSystem : public ECS::ISystem
{
public:
    explicit SurfaceBlendSystem(RenderServices* services) : m_Services(services) {}
    const char* GetName() const override { return "SurfaceBlendSystem"; }

    static SurfaceBlendWorldState ResolveWorld(ECS::World& world, const SurfaceBlendSettings& settings);

    void Update(ECS::World& world, float32 deltaTime) override;

private:
    RenderServices* m_Services = nullptr;
};

} // namespace GameEngine::Engine::Renderer
