#pragma once

#include <cstdint>
#include <string_view>

namespace GameEngine::Physics
{
enum class PhysicsBackend : std::uint8_t
{
    Jolt,
    Box3D,
    Box2D,
    ProjectDefault,
};

const char* PhysicsBackendName(PhysicsBackend backend);
bool TryParsePhysicsBackend(std::string_view name, PhysicsBackend& backend);
bool IsPhysicsBackendAvailable(PhysicsBackend backend);
PhysicsBackend DefaultPhysicsBackend();

/// Applies the project setting to subsequently created worlds that inherit it.
void SetProjectPhysicsBackend(PhysicsBackend backend);
PhysicsBackend ResolvePhysicsBackend(PhysicsBackend backend);

/// Returns true when the compiled physics backend library enables cross-platform deterministic math.
bool IsCrossPlatformDeterministicEnabled();
}
