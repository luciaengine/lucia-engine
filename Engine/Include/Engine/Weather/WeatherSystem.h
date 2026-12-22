#pragma once

#include "ECS/Systems.h"
#include "Types/FlatMap.h"

#include <cstdint>

namespace GameEngine::Engine
{
class WeatherSystem : public ECS::ISystem
{
public:
    const char* GetName() const override { return "Weather"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    /// The enabled manager with the lowest entity ID owns this world's weather.
    static ECS::EntityHandle FindManager(ECS::World& world);

private:
    FlatMap<uint64_t, float> m_LastDrivenRain;
};
}
