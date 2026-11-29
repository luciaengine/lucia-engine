#pragma once

#include "Engine/Rendering/IRenderFeature.h"
#include "Types/Types.h"

#include <memory>

namespace GameEngine
{
class AssetManager;
namespace ECS { class World; }
namespace Engine::Renderer
{

/// Opt-in, raster-only coarse/fine cluster residency. Mutations run before extraction.
/// Preparation, graph declaration and execution share the serialized rendering owner.
class ClusterLODFeature final : public IRenderFeature
{
  public:
    ClusterLODFeature();
    ~ClusterLODFeature() override;

    /// Called during schedule registration, before any geometry declaration.
    bool Initialize(RenderServices& services, AssetManager& assets);
    /// Caller-thread, exclusive ECS preparation; freezes the cut for this app frame.
    void Prepare(ECS::World& world);
    /// Caps the triangles of all cluster LOD instances: groups above the pixel error budget refine
    /// in order of largest projected error until the next one does not fit. 0 (the default) removes
    /// the cap; forced LOD 0 and LOD selection off ignore it. Applies at the next Prepare.
    void SetTriangleBudget(uint64 triangles);

    /// Pause fine geometry and restore the coarse meshes at the next Prepare.
    void SetRuntimeEnabled(bool enabled);
    struct Activity
    {
        bool Available = false;
        bool Enabled = false;
        uint64 SplitInstances = 0;
    };
    /// The last prepared cluster cut for this world.
    Activity ReadActivity(uint64 world) const;
    bool BindWorldGeometry(Rendering::RenderGraph::RGFrame& frame, RenderServices& services,
                           std::weak_ptr<const void> owner) override;
    void OnDeviceRebuilt(Rendering::IDevice* device) override;

  private:
    struct State;
    std::unique_ptr<State> m_State;
};

} // namespace Engine::Renderer
} // namespace GameEngine
