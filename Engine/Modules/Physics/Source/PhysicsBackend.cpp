#include "Physics/PhysicsBackend.h"

#include <atomic>

namespace GameEngine::Physics
{
namespace
{
std::atomic<PhysicsBackend> s_ProjectBackend{PhysicsBackend::ProjectDefault};
}

const char* PhysicsBackendName(PhysicsBackend backend)
{
    switch (backend)
    {
    case PhysicsBackend::Box3D: return "Box3D";
    case PhysicsBackend::Box2D: return "Box2D";
    case PhysicsBackend::Jolt: return "Jolt";
    case PhysicsBackend::ProjectDefault: return "ProjectDefault";
    }
    return "";
}

bool TryParsePhysicsBackend(std::string_view name, PhysicsBackend& backend)
{
    for (auto candidate : {PhysicsBackend::Box3D, PhysicsBackend::Jolt, PhysicsBackend::Box2D})
    {
        if (name == PhysicsBackendName(candidate))
        {
            backend = candidate;
            return true;
        }
    }
    return false;
}

bool IsPhysicsBackendAvailable(PhysicsBackend backend)
{
    switch (backend)
    {
#ifdef GE_PHYSICS_HAS_BOX3D
    case PhysicsBackend::Box3D: return true;
#endif
#ifdef GE_PHYSICS_HAS_BOX2D
    case PhysicsBackend::Box2D: return true;
#endif
#if GE_PHYSICS_BACKEND_JOLT
    case PhysicsBackend::Jolt: return true;
#endif
    default: return false;
    }
}

PhysicsBackend DefaultPhysicsBackend()
{
    if (IsPhysicsBackendAvailable(PhysicsBackend::Jolt))
        return PhysicsBackend::Jolt;
    if (IsPhysicsBackendAvailable(PhysicsBackend::Box3D))
        return PhysicsBackend::Box3D;
    if (IsPhysicsBackendAvailable(PhysicsBackend::Box2D))
        return PhysicsBackend::Box2D;
    return PhysicsBackend::Jolt;
}

void SetProjectPhysicsBackend(PhysicsBackend backend)
{
    s_ProjectBackend.store(backend, std::memory_order_relaxed);
}

PhysicsBackend ResolvePhysicsBackend(PhysicsBackend backend)
{
    if (backend == PhysicsBackend::ProjectDefault)
        backend = s_ProjectBackend.load(std::memory_order_relaxed);
    return backend == PhysicsBackend::ProjectDefault ? DefaultPhysicsBackend() : backend;
}

bool IsCrossPlatformDeterministicEnabled()
{
#if defined(JPH_CROSS_PLATFORM_DETERMINISTIC)
    return true;
#else
    return false;
#endif
}
}
