#pragma once

#include "ECS/Systems.h"
#include "Types/Types.h"

namespace GameEngine::PhysicsECS
{
// Copies simulated body transforms back into ECS Transform + WorldTransform.
class PhysicsWritebackSystem : public ECS::ISystem
{
public:
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    const char* GetName() const override { return "PhysicsWritebackSystem"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    // Number of parallel chunks executed by the last Update (0 when serial or empty).
    size_t GetLastParallelChunkCount() const { return m_LastParallelChunkCount; }

private:
    size_t m_LastParallelChunkCount = 0;
};

} // namespace GameEngine::PhysicsECS

