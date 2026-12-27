#pragma once

#include "ECS/Systems.h"
#include "Engine/Rendering/WorldDistanceField.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace GameEngine::GaussianSplatting
{
struct SplatCloud;
struct SplatRegionTable;
} // namespace GameEngine::GaussianSplatting

namespace GameEngine::Engine::Renderer
{

class RenderServices;

/// Extracts mesh bounding boxes and smooth Gaussian splat clusters into WorldDistanceFieldFeature
/// whenever a world enables Distance Field Shadows. Zero overhead when disabled.
class WorldDistanceFieldSystem : public ECS::ISystem
{
public:
    static constexpr size_t kMaxWorldPrimitives = 192u;
    static constexpr size_t kMaxMeshSdfBricks = 64u;
    static constexpr uint32 kMeshSdfResolution = 16u;

    explicit WorldDistanceFieldSystem(RenderServices* services) : m_Services(services) {}
    const char* GetName() const override { return "WorldDistanceFieldSystem"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    static std::vector<WdfPrimitiveGPU> ExtractWorldPrimitives(
        ECS::World& world,
        const Mathematics::Vector3* cameraPos = nullptr,
        size_t maxPrimitives = kMaxWorldPrimitives,
        std::vector<float>* outMeshAtlas = nullptr);

private:
    struct CachedSplatPrimitives
    {
        std::weak_ptr<const GaussianSplatting::SplatCloud> Cloud;
        std::weak_ptr<const GaussianSplatting::SplatRegionTable> Regions;
        std::vector<WdfPrimitiveGPU> LocalPrimitives;
    };

    struct CachedMeshSdfBrick
    {
        Mathematics::Vector3 MinBounds{};
        Mathematics::Vector3 MaxBounds{};
        uint32 Resolution = 0u;
        std::vector<float> Distances;
    };

    RenderServices* m_Services = nullptr;
    FlatSet<uint64_t> m_ManagedWorlds;
    FlatMap<uint64_t, CachedSplatPrimitives> m_SplatCache;
    FlatMap<uint64_t, CachedMeshSdfBrick> m_MeshSdfCache;
};

} // namespace GameEngine::Engine::Renderer
