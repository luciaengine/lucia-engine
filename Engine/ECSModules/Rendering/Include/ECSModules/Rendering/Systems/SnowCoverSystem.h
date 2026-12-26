#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Types/FlatMap.h"

namespace GameEngine::Engine::Renderer
{
class RenderServices;

class SnowCoverSystem : public ECS::ISystem
{
public:
    explicit SnowCoverSystem(RenderServices* services) : m_Services(services) {}
    const char* GetName() const override { return "SnowCoverSystem"; }
    void Update(ECS::World& world, float32 seconds) override;

private:
    struct Cap
    {
        ECS::EntityHandle Child{};
        GUID MeshGuid{};
        GUID Source{};
        uint64 Revision = 0;
        bool Seen = false;
    };
    RenderServices* m_Services;
    FlatMap<uint64, FlatMap<ECS::EntityHandle, Cap>> m_Caps;
};
}
