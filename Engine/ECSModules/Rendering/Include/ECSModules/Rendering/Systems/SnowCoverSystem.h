#pragma once

#include "AssetCore/GUID.h"
#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Types/FlatMap.h"
#include "Engine/Weather/Snowpack.h"

namespace GameEngine::Engine::Renderer
{
class RenderServices;

class SnowCoverSystem : public ECS::ISystem
{
public:
    explicit SnowCoverSystem(RenderServices* services) : m_Services(services) {}
    const char* GetName() const override { return "SnowCoverSystem"; }
    void Update(ECS::World& world, float32 seconds) override;

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    struct Cap
    {
        ECS::EntityHandle Child{};
        GUID MeshGuid{};
        GUID Source{};
        uint64 Revision = 0;
        std::array<Mathematics::Vector3, 16> Branches{};
        bool Canopy = false;
        int64 LastGust = -1;
        bool Seen = false;
    };
    struct Gusts
    {
        decltype(SnowGPU::Releases) Releases{};
        float LastTime = 0;
    };
    FlatMap<uint64, Gusts> m_Gusts;
    RenderServices* m_Services;
    FlatMap<uint64, FlatMap<ECS::EntityHandle, Cap>> m_Caps;
};
}
