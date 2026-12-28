#pragma once

#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"
#include "ProcgenDungeonComponent.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::ProcgenDungeons
{

inline constexpr const char* kProcgenDungeonProviderId = "ProcgenDungeons";

struct ProcgenDungeonCpuMesh
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t Revision = 0u;
    Mathematics::Vector4 BaseColor{0.68f, 0.61f, 0.51f, 1.0f}; // Warm stone PBR color
    float Roughness = 0.82f;
    float Metallic = 0.0f;
};

uint64_t HashProcgenDungeon(const Components::ProcgenDungeon& comp);
ProcgenDungeonCpuMesh BuildProcgenDungeon(const Components::ProcgenDungeon& comp);

} // namespace GameEngine::ProcgenDungeons
