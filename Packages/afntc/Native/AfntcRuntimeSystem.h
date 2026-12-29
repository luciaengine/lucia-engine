#pragma once

// Runtime ECS system that binds AF-NTC neural PBR assets to MeshRenderer entities.
// Idle worlds pay zero per-frame work via HasScheduledWork.

#include "AssetCore/GUID.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/TextureService.h"
#include "Types/FlatMap.h"

#include <array>
#include <cstdint>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::Afntc
{

class AfntcRuntimeSystem : public ECS::ISystem
{
public:
    explicit AfntcRuntimeSystem(Engine::Renderer::RenderServices* renderServices);
    ~AfntcRuntimeSystem() override;

    const char* GetName() const override { return "AfntcRuntimeSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float deltaTime) override;

    void ReleaseAll();

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    struct EntityKey
    {
        uint64_t WorldId = 0u;
        uint64_t EntityBits = 0u;

        bool operator==(const EntityKey& other) const noexcept
        {
            return WorldId == other.WorldId && EntityBits == other.EntityBits;
        }

        bool operator<(const EntityKey& other) const noexcept
        {
            if (WorldId != other.WorldId)
                return WorldId < other.WorldId;
            return EntityBits < other.EntityBits;
        }
    };

    struct AssetResources
    {
        GUID MaterialGuid;
        Engine::Renderer::TextureHandle Pyr0;
        Engine::Renderer::TextureHandle Pyr1;
        Engine::Renderer::TextureHandle Weights;
        std::array<float, 4> BaseExtra0{0.0f, 0.0f, 0.0f, 0.0f};
        bool Valid = false;
    };

    struct EntityBinding
    {
        uint64_t AssetPathHash = 0u;
        uint32_t Revision = 0u;
        GUID MaterialGuid;
        GUID OriginalMaterialGuid;
        bool RestoredOriginal = false;
    };

    bool EnsureAssetLoaded(uint64_t pathHash, AssetResources& outResources);
    void ReleaseAssetResources(AssetResources& res);

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    FlatMap<uint64_t, AssetResources> m_Assets;
    FlatMap<EntityKey, EntityBinding> m_Bindings;
};

} // namespace GameEngine::Afntc
