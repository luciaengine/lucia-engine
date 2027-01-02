#pragma once

#include "AssetCore/GUID.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"
#include "Rendering/Core/Device.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::Engine::Renderer
{
class RenderServices;
class ShadowCasterChangeStage;
}

namespace GameEngine::AnimaJs
{

struct AnimaDecodedTexture;

class AnimaJsExtractionSystem : public ECS::ISystem
{
public:
    explicit AnimaJsExtractionSystem(Engine::Renderer::RenderServices* renderServices);
    ~AnimaJsExtractionSystem() override;

    const char* GetName() const override { return "AnimaJsExtractionSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float deltaTime) override;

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

    struct CachedMesh
    {
        uint64_t Revision = 0u;
        std::shared_ptr<Mesh> CpuMesh;
        std::shared_ptr<const AnimaDecodedTexture> AlbedoTexture;
        Mathematics::BoundingBox LocalBounds{};
        Mathematics::Vector4 BaseColor{0.46f, 0.40f, 0.34f, 1.0f};
        float Roughness = 0.68f;
        float Metallic = 0.0f;
        bool DoubleSided = false;
        bool UsedUpstreamGlb = false;
    };

    GUID EnsureTexturedMaterial(const AnimaDecodedTexture& tex,
                                const Mathematics::Vector4& baseColor,
                                float roughness,
                                float metallic,
                                bool doubleSided);

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    FlatMap<EntityKey, CachedMesh> m_Cache;
    FlatMap<uint64_t, Rendering::TextureHandle> m_UploadedTextures;
    FlatMap<uint64_t, GUID> m_TexturedMaterials;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
    float m_DiskPollTimer = 0.0f;
};

} // namespace GameEngine::AnimaJs
