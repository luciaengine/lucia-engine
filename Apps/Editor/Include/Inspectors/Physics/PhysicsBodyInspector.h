#pragma once

namespace GameEngine
{
// Registers the inspector UI for `Components::PhysicsBody`.
void RegisterPhysicsBodyInspector();

// Registers the inspector UI for advanced physics components (constraints, ragdolls, cloth, vehicles).
void RegisterPhysicsAdvancedInspectors();
} // namespace GameEngine

