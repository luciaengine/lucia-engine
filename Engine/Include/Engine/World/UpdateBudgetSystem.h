#pragma once

#include "Components/World/UpdateBudgetTarget.h"
#include "Components/World/UpdatePriority.h"
#include "ECS/Entity.h"
#include "ECS/Systems.h"
#include "Engine/World/UpdateBudget.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <array>
#include <vector>

namespace GameEngine::Engine::WorldSystems
{

/// Scores and ranks UpdateBudgetTarget entities per group against active cameras using
/// double-precision distances, offscreen attenuation, priority bias, and hard budget caps.
/// Writes UpdatePriority with staggered DueThisFrame flags for downstream consumers.
class UpdateBudgetSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    const char* GetName() const override { return "UpdateBudget"; }
    void Update(ECS::World& world, float32 deltaTime) override;

  private:
    struct Viewer
    {
        Mathematics::WorldPosition Position;
        Mathematics::Vector3 Forward{0.0f, 0.0f, 1.0f};
    };

    struct Entry
    {
        ECS::EntityHandle Entity;
        Components::UpdateBudgetTarget Target;
        Mathematics::WorldPosition Position;
        float32 SortScore = 1.0f;
        float32 ClampedScore = 1.0f;
    };

    std::vector<Viewer> m_Viewers;
    std::vector<ECS::EntityHandle> m_Missing;
    std::vector<Entry> m_Entries;
    std::array<std::vector<size_t>, Components::UpdateBudget::kGroupCount> m_Buckets;
};

} // namespace GameEngine::Engine::WorldSystems
