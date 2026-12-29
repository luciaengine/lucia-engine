#pragma once

#include "AnimaJsComponent.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::AnimaJs
{

inline constexpr const char* kAnimaJsProviderId = "AnimaJs";

struct AnimaCreatureCpuMesh
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t Revision = 0u;
    Mathematics::Vector4 BaseColor{0.46f, 0.40f, 0.34f, 1.0f};
    float Roughness = 0.68f;
    float Metallic = 0.0f;
    bool DoubleSided = false;
};

uint64_t HashAnimaCreature(const Components::AnimaCreature& comp);
AnimaCreatureCpuMesh BuildAnimaCreature(const Components::AnimaCreature& comp);

} // namespace GameEngine::AnimaJs
