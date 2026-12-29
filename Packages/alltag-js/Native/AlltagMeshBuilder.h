#pragma once

#include "AlltagComponent.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::AlltagJs
{

inline constexpr const char* kAlltagProviderId = "AlltagJs";

struct AlltagCpuMesh
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t Revision = 0u;
    Mathematics::Vector4 BaseColor{0.55f, 0.56f, 0.52f, 1.0f};
    float Roughness = 0.62f;
    float Metallic = 0.14f;
    uint32_t PartCount = 0u;
    AlltagObjectPose Pose{};
};

uint64_t HashAlltagObject(const Components::AlltagObject& comp) noexcept;
AlltagCpuMesh BuildAlltagMesh(const Components::AlltagObject& comp);
AlltagCpuMesh BuildAlltagMeshFromPlan(const AlltagPlan& plan,
                                      AlltagLod lod = AlltagLod::Near,
                                      float wetness = 0.0f,
                                      float groundSlopeDeg = 0.0f);

} // namespace GameEngine::AlltagJs
