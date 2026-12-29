#pragma once

#include "ECS/Systems.h"
#include "Types/Types.h"

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::Ocean
{

/// Extracts active Components::LakeSurface entities along with sun/sky lighting into LakeRenderFeature.
class LakeExtractionSystem : public ECS::ISystem
{
public:
    explicit LakeExtractionSystem(Engine::Renderer::RenderServices* services) : m_Services(services) {}
    const char* GetName() const override { return "LakeExtractionSystem"; }
    void Update(ECS::World& world, float32 deltaTime) override;

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    Engine::Renderer::RenderServices* m_Services = nullptr;
    float m_LastRainTime = -1;
    float32 m_Time = 0.0f;
    bool m_HoldsLakes = false;
};

} // namespace GameEngine::Ocean
