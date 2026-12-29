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

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    struct PoolRainState
    {
        uint32_t RngState = 0u;
        float DropAccumulator = 0.0f;
    };

    float m_LastRainTime = -1;
    Engine::Renderer::RenderServices* m_Services = nullptr;
    FlatMap<uint64_t, Mathematics::Vector3> m_PrevSplasherPos;
    FlatMap<uint64_t, PoolRainState> m_PoolRainState;
};

} // namespace GameEngine::Ocean
