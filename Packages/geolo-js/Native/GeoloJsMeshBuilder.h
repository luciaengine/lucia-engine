#pragma once

#include "GeoloJsComponent.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::GeoloJs
{

inline constexpr const char* kGeoloJsProviderId = "GeoloJs";

struct GeoloCpuMeshOutput
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t Revision = 0u;
    Mathematics::Vector4 BaseColor{0.301f, 0.143f, 0.098f, 1.0f};
    float Roughness = 0.91f;
    float Metallic = 0.0f;
    TopologyAudit Audit{};
};

uint64_t HashGeoloFormation(const Components::GeoloFormation& comp);
GeoloCpuMeshOutput BuildGeoloFormationMesh(const Components::GeoloFormation& comp);

} // namespace GameEngine::GeoloJs
