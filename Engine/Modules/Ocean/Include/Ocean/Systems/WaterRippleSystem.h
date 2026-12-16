#pragma once

#include "ECS/Systems.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"

#include <cstdint>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::Ocean
{

/// Steps active WaterRipplePool entities and automatically injects footstep/wake trails for
/// moving WaterRippleSplasher entities inside each pool's height band.
class WaterRippleSystem : public ECS::ISystem
{
public:
    explicit WaterRippleSystem(Engine::Renderer::RenderServices* services) : m_Services(services) {}
    const char* GetName() const override { return "WaterRippleSystem"; }
    void Update(ECS::World& world, float32 deltaTime) override;

private:
    Engine::Renderer::RenderServices* m_Services = nullptr;
    FlatMap<uint64_t, Mathematics::Vector3> m_PrevSplasherPos;
};

} // namespace GameEngine::Ocean
