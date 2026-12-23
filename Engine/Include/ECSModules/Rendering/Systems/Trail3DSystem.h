#pragma once

#include "ECS/ECS.h"
#include "ECS/SystemScheduling.h"
#include "Engine/Rendering/Trail3DRibbon.h"
#include "Types/Types.h"

#include <unordered_map>

namespace GameEngine::Engine::Renderer
{
class RenderServices;

/// ECS extraction system updating standalone Trail3D histories and publishing ribbons
/// to Trail3DRenderFeature each frame.
class Trail3DSystem : public ECS::ISystem
{
  public:
    explicit Trail3DSystem(RenderServices* renderServices = nullptr);

    void Update(ECS::World& world, float32 deltaTime) override;
    const char* GetName() const override { return "Trail3DSystem"; }

    /// Clears recorded trail history for one entity (e.g. after teleporting a projectile).
    void ClearEntityTrail(ECS::EntityHandle entity);

    /// Read-only inspection of an entity's recorded trail history (for diagnostics and tests).
    const Trail3DHistory* FindHistory(ECS::EntityHandle entity) const;

    std::size_t ActiveTrailCount() const { return m_Histories.size(); }

  private:
    RenderServices* m_RenderServices = nullptr;
    double m_ElapsedSeconds = 0.0;
    std::unordered_map<uint64, Trail3DHistory> m_Histories;
};

} // namespace GameEngine::Engine::Renderer
