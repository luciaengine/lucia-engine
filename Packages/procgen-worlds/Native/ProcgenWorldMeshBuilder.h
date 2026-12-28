#pragma once

#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"
#include "ProcgenWorldComponent.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::ProcgenWorlds
{

inline constexpr const char* kProcgenWorldProviderId = "ProcgenWorlds";

struct ProcgenWorldCpuMesh
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t Revision = 0u;
    Mathematics::Vector4 BaseColor{0.42f, 0.56f, 0.46f, 1.0f}; // Earthy/oceanic PBR color
    float Roughness = 0.86f;
    float Metallic = 0.0f;
};

uint64_t HashProcgenWorld(const Components::ProcgenWorld& comp);
ProcgenWorldCpuMesh BuildProcgenWorld(const Components::ProcgenWorld& comp);

} // namespace GameEngine::ProcgenWorlds
