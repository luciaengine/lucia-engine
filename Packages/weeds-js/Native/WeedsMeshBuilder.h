#pragma once

// Adapted from WeedsJS (https://github.com/maxliebscher/WeedsJS, MIT License,
// commit 67726edff2b001a8e9339b94774af5aaf0f39a2b).

#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"
#include "WeedsComponent.h"

#include <cstdint>
#include <memory>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::WeedsJs
{

inline constexpr const char* kWeedsProviderId = "WeedsJs";

struct WeedsFieldMetrics
{
    int32_t InstanceCount = 0;
    int32_t PostCount = 0;
    int32_t VertexCount = 0;
    int32_t TriangleCount = 0;
    float AverageGust = 0.0f;
    float DryBlend = 0.0f;
    bool InSeason = true;
};

struct WeedsFieldCpuMesh
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    uint64_t Revision = 0u;
    Mathematics::Vector4 BaseColor{0.37f, 0.59f, 0.22f, 1.0f};
    float Roughness = 0.78f;
    float Metallic = 0.0f;
    bool DoubleSided = true;
    bool IsTreeOrFoliage = true;
    WeedsFieldMetrics Metrics{};
};

uint64_t HashWeedsField(const Components::WeedsField& comp) noexcept;
WeedsFieldMetrics EvaluateWeedsMetrics(const Components::WeedsField& comp);
WeedsFieldCpuMesh BuildWeedsField(const Components::WeedsField& comp);

} // namespace GameEngine::WeedsJs
