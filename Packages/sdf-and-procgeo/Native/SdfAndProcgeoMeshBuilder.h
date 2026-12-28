#pragma once

#include "Mathematics/Vector4.h"
#include "SdfAndProcgeoComponent.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::SdfAndProcgeo
{

inline constexpr const char* kSdfAndProcgeoProviderId = "SdfAndProcgeo";

struct SdfAndProcgeoMeshOutput
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::Vector4 BaseColor{0.62f, 0.62f, 0.62f, 1.0f};
    float Roughness = 0.65f;
    float Metallic = 0.0f;
    uint64_t Revision = 0u;
};

uint64_t HashSdfAndProcgeoMesh(const Components::SdfProceduralGeometry& comp);
std::shared_ptr<Mesh> BuildSdfAndProcgeoMesh(const Components::SdfProceduralGeometry& comp);
SdfAndProcgeoMeshOutput BuildSdfAndProcgeoMeshOutput(const Components::SdfProceduralGeometry& comp);

} // namespace GameEngine::SdfAndProcgeo
