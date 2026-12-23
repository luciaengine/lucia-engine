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
class SplatCloud;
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

    explicit WorldDistanceFieldSystem(RenderServices* services) : m_Services(services) {}
    const char* GetName() const override { return "WorldDistanceFieldSystem"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    static std::vector<WdfPrimitiveGPU> ExtractWorldPrimitives(
        ECS::World& world,
        const Mathematics::Vector3* cameraPos = nullptr,
        size_t maxPrimitives = kMaxWorldPrimitives);

private:
    struct CachedSplatPrimitives
    {
        std::weak_ptr<const GaussianSplatting::SplatCloud> Cloud;
        std::weak_ptr<const GaussianSplatting::SplatRegionTable> Regions;
        std::vector<WdfPrimitiveGPU> LocalPrimitives;
    };

    RenderServices* m_Services = nullptr;
    FlatSet<uint64_t> m_ManagedWorlds;
    FlatMap<uint64_t, CachedSplatPrimitives> m_SplatCache;
};

} // namespace GameEngine::Engine::Renderer
