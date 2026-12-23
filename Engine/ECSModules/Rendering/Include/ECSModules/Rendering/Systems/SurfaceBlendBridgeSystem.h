#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/SurfaceBlendBridgeGeometry.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Engine::Renderer
{

class RenderServices;

/// Non-destructive ECS system that generates and maintains conformed 3D blend-zone transition
/// meshes (ConcaveFillet, SoilMound, RootCollar, RubbleSkirt) for entities carrying
/// `Components::SurfaceBlendBridge`. Rebuilds automatically whenever the host mesh, its
/// transform, its bridge parameters, or underlying Terrain / CBTTerrain heights change, and
/// cleans up its `GeneratedEntity` + GPU submesh whenever the bridge is disabled or removed.
class SurfaceBlendBridgeSystem : public ECS::ISystem
{
public:
    explicit SurfaceBlendBridgeSystem(RenderServices* renderServices);
    ~SurfaceBlendBridgeSystem() override;

    void Update(ECS::World& world, float32 deltaTime) override;

    /// Builds a height+normal sampler over all enabled Terrains (or underlying surface fallback) in `world`.
    static SurfaceBlendBridgeHeightSampler BuildSurfaceSampler(ECS::World& world,
                                                               ECS::EntityHandle excludeEntity,
                                                               uint64_t* outTerrainStamp = nullptr);

    /// Generates the conformed bridge mesh for `entity` on demand (used by Update, Bake, and tests).
    static SurfaceBlendBridgeResult GenerateBridgeForEntity(ECS::World& world, ECS::EntityHandle entity,
                                                            const SurfaceBlendBridgeHeightSampler* customSampler = nullptr);

    /// Exports the entity's current procedural bridge geometry to a binary `.glb` file on disk.
    static bool BakeBridgeForEntityToGlb(ECS::World& world, ECS::EntityHandle entity,
                                         const std::filesystem::path& outputPath, std::string* outError = nullptr);

    /// Exports the entity's current procedural bridge geometry to a `.obj` file on disk.
    static bool BakeBridgeForEntityToObj(ECS::World& world, ECS::EntityHandle entity,
                                         const std::filesystem::path& outputPath, std::string* outError = nullptr);

    /// Requests an immediate non-destructive rebuild on the next tick for `entity` (or all if invalid).
    static void RequestRebuild(ECS::EntityHandle entity = {});

private:
    struct BridgeRecord
    {
        ECS::EntityHandle GeneratedEntity{};
        GUID RuntimeModelGuid{};
        uint64_t Signature = 0u;
    };

    void DestroyRecord(ECS::World& world, const BridgeRecord& rec);

    RenderServices* m_RenderServices = nullptr;
    FlatMap<ECS::EntityHandle, BridgeRecord> m_Records;
    std::vector<ECS::EntityHandle> m_SeenHosts;
    uint64_t m_LastRebuildEpoch = 0u;
};

} // namespace GameEngine::Engine::Renderer
