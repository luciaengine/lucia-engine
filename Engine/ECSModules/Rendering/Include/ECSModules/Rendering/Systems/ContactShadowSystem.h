#pragma once

#include "ECS/Systems.h"
#include "Engine/Rendering/ContactShadowFeature.h"

namespace GameEngine::Engine::Renderer
{

class RenderServices;

/// Extracts ContactShadowReceiver and ContactShadowCaster entities each frame and syncs them into
/// ContactShadowFeature. Zero overhead when no receivers exist in the world.
class ContactShadowSystem : public ECS::ISystem
{
public:
    explicit ContactShadowSystem(RenderServices* services) : m_Services(services) {}
    const char* GetName() const override { return "ContactShadowSystem"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    static ContactShadowWorldSnapshot ResolveWorld(ECS::World& world);

private:
    RenderServices* m_Services = nullptr;
};

} // namespace GameEngine::Engine::Renderer
