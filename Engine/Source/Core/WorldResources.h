#pragma once

#include "ECS/Entity.h"

namespace GameEngine::ECS
{
/// Storage for engine-owned main-thread services. The factory and type must live in a resident engine library.
class WorldResources
{
  public:
    template<typename T, typename Factory>
    static T& GetOrCreate(World& world, Factory factory)
    {
        auto& resource = world.m_Resources[typeid(T)];
        if (!resource)
            resource = factory();
        return *static_cast<T*>(resource.get());
    }
};
}
