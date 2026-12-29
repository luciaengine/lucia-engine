#pragma once

#include "KonstruktComponent.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::KonstruktJs
{

inline constexpr const char* kKonstruktProviderId = "KonstruktJs";

struct KonstruktCpuMesh
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t Revision = 0u;
    Mathematics::Vector4 BaseColor{0.70f, 0.53f, 0.35f, 1.0f};
    float Roughness = 0.80f;
    float Metallic = 0.0f;
    float ComputedLift = 0.0f;
    std::size_t PartCount = 0u;
};

uint64_t HashKonstruktStructure(const Components::KonstruktStructure& comp);
KonstruktCpuMesh BuildKonstruktStructure(const Components::KonstruktStructure& comp);

} // namespace GameEngine::KonstruktJs
