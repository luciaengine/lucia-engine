#pragma once

#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

namespace GameEngine::Engine::Renderer
{
class RenderServices;
} // namespace GameEngine::Engine::Renderer

namespace GameEngine::Ocean
{

// Extracts active ShallowWater entities, automatically tracks moving physics bodies,
// characters, splashers, and dynamic meshes for wave deformations/wakes/splashes,
// and synchronizes sun/sky lighting into ShallowWaterRenderFeature.
class ShallowWaterSystem : public ECS::ISystem
{
public:
    explicit ShallowWaterSystem(Engine::Renderer::RenderServices* services)
        : m_Services(services)
    {
    }

    const char* GetName() const override { return "ShallowWater"; }
    void Update(ECS::World& world, float32 deltaTime) override;

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    struct PrevBodyState
    {
        Mathematics::Vector3 Pos{0.0f, 0.0f, 0.0f};
    };

    float m_LastRainTime = -1;
    Engine::Renderer::RenderServices* m_Services = nullptr;
    FlatMap<uint64_t, PrevBodyState> m_PrevBodies;
    float m_Time = 0.0f;
    bool m_HoldsBodies = false;
};

} // namespace GameEngine::Ocean
