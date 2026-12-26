#pragma once

#include "Mathematics/Vector2.h"

#include <vector>

namespace GameEngine::ECS { class World; }
namespace GameEngine::Engine::Renderer { class RenderServices; }

namespace GameEngine::Ocean
{
struct RainImpact
{
    Mathematics::Vector2 Position;
    float Diameter;
    float Selection;
    float Threshold;

    bool Exposed(ECS::World& world, float height) const;
};

// One crossing of the primary flight clock per cell, independent of how many
// reflection, shadow or scene views render during the simulation step.
struct RainFrame
{
    ECS::World& World;
    Mathematics::Vector2 Focus{};
    std::vector<RainImpact> Drops;

    RainFrame(ECS::World& world, Engine::Renderer::RenderServices& services, float dt, float& lastTime);
};
} // namespace GameEngine::Ocean
