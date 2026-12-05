#include "Physics/PhysicsBackend.h"

#include <gtest/gtest.h>

namespace
{
class JoltPhysicsTestEnvironment final : public testing::Environment
{
    void SetUp() override { GameEngine::Physics::SetProjectPhysicsBackend(GameEngine::Physics::PhysicsBackend::Jolt); }
    void TearDown() override { GameEngine::Physics::SetProjectPhysicsBackend(GameEngine::Physics::PhysicsBackend::ProjectDefault); }
};
const auto* const s_JoltEnvironment = testing::AddGlobalTestEnvironment(new JoltPhysicsTestEnvironment());
}
