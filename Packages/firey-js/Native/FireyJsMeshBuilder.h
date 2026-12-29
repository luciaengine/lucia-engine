#pragma once

#include "FireyJsComponent.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::FireyJs
{

inline constexpr const char* kFireyJsProviderId = "FireyJs";

struct FireyCpuMesh
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t Revision = 0u;
    Mathematics::Vector4 BaseColor{1.0f, 0.45f, 0.1f, 1.0f};
    float Roughness = 0.45f;
    float Metallic = 0.05f;
    bool DoubleSided = false;
};

uint64_t HashFireyComponent(const Components::FireyEffect& comp);
FireyCpuMesh BuildFireyMesh(const Components::FireyEffect& comp);

} // namespace GameEngine::FireyJs
