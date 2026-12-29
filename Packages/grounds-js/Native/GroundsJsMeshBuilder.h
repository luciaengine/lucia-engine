#pragma once

#include "GroundsJsComponent.h"
#include "GroundsJsDeformation.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::GroundsJs
{

inline constexpr const char* kGroundsJsProviderId = "GroundsJs";

struct GroundsSurfaceCpuMesh
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t Revision = 0u;
    Mathematics::Vector4 BaseColor{0.82f, 0.85f, 0.89f, 1.0f};
    float Roughness = 0.68f;
    float Metallic = 0.0f;
};

uint64_t HashGroundsSurface(const Components::GroundsSurface& comp);
GroundsSurfaceCpuMesh BuildGroundsSurfaceMesh(const Components::GroundsSurface& comp);
GroundsSurfaceCpuMesh BuildGroundsMeshFromField(const GroundsDeformationField& field,
                                                const GroundSurfaceDescriptor& surfaceDesc,
                                                float wetness = 0.0f,
                                                float wear = 0.0f,
                                                int32_t gridResolution = 96);

} // namespace GameEngine::GroundsJs
