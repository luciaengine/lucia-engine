#pragma once

#include "Assets/ModelAsset.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "SurfaceAging/GeometryAnalysis.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Engine::Renderer
{

class RenderServices;

/// Non-destructively synchronizes entities carrying `Components::SurfaceAging` (both MeshRenderer
/// and Terrain hosts):
///  - Analyzes source geometry attributes (multi-scale signed curvature, cavity, local height, brush mask)
///    without modifying source assets or mutating the host's `MeshRenderer`.
///  - Registers/updates a runtime `Surfaces/surface_aging.glsl` overlay material preserving the host's
///    base PBR textures, and binds `Components::SurfaceAgingOverride` for zero-Z-fight extraction.
///  - Generates and manages runtime-only instanced children (`GeneratedEntity` + `RuntimeOnlyEntity`)
///    for 3D curled paint-peel flakes, 3D moss tufts (Lucia's bundled moss species), and automated
///    3D micro-scatter (dirt clumps, debris chips, fallen flakes, pebbles, surface specks).
class SurfaceAgingSystem : public ECS::ISystem
{
public:
    explicit SurfaceAgingSystem(RenderServices* renderServices);
    ~SurfaceAgingSystem() override = default;

    const char* GetName() const override { return "SurfaceAgingSystem"; }
    void Update(ECS::World& world, float32 deltaTime) override;

private:
    struct EntityAgingState
    {
        uint64 ShaderHash = 0u;
        uint64 AnalysisHash = 0u;
        uint64 BrushMaskHash = 0u;
        uint64 GeometryHash = 0u;
        float32 TimeSinceGeometryRebuild = 10.0f;
        uint64 BaseMaterialRevision = 0u;
        GUID SourceModelGuid{};
        uint32 SourceSubmeshIndex = 0u;
        GUID OverlayMeshGuid{};
        GUID OverlayMaterialGuid{};
        GUID PeelMeshGuid{};
        GUID PeelMaterialGuid{};
        SurfaceAging::AnalyzedMeshAttributes CachedAttributes{};
        Mesh CachedOverlayMesh{};
        std::vector<ECS::EntityHandle> GeneratedChildren;
    };

    void EnsureSharedScatterArchetypes();
    void CleanupEntity(ECS::World& world, ECS::EntityHandle host, EntityAgingState& state);
    void DestroyGeneratedChildren(ECS::World& world, EntityAgingState& state);

    RenderServices* m_RenderServices = nullptr;
    bool m_ArchetypesReady = false;
    GUID m_ScatterMeshGuids[5]{};
    GUID m_ScatterMaterialGuid{};
    GUID m_MossModelGuids[5]{};
    GUID m_MossTextureGuids[5]{};
    FlatMap<ECS::EntityHandle, EntityAgingState> m_States;
};

} // namespace GameEngine::Engine::Renderer
