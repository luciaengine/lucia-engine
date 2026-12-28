#pragma once

#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"
#include "ProcgenCityComponent.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::ProcgenCities
{

inline constexpr const char* kProcgenCityProviderId = "ProcgenCities";

struct ProcgenCityCpuMesh
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t Revision = 0u;
    Mathematics::Vector4 BaseColor{0.54f, 0.56f, 0.59f, 1.0f}; // Concrete / slate PBR color
    float Roughness = 0.78f;
    float Metallic = 0.05f;
};

uint64_t HashProcgenCity(const Components::ProcgenCity& comp);
ProcgenCityCpuMesh BuildProcgenCity(const Components::ProcgenCity& comp);

} // namespace GameEngine::ProcgenCities
