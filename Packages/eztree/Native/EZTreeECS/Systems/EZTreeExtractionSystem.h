#pragma once

#include "Components/Rendering/LocalBounds.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Rendering/Core/Handle.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::Components
{
struct EZTree;
}

namespace GameEngine::ECS
{
struct EntityHandle;
}

namespace GameEngine::EZTreeECS
{

class EZTreeService;

/// Draws every generated tree as an instance of its variant (EZTreeService). It holds one
/// variant reference and up to three GPU instances per tree, and gives them back when the
/// tree's options change or the tree goes away.
class EZTreeExtractionSystem : public ECS::ISystem
{
public:
    explicit EZTreeExtractionSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~EZTreeExtractionSystem() override;

    void Update(ECS::World& world, float32 deltaTime) override;

private:
    // World id and 64-bit entity handle bits.
    using BindingKey = std::pair<uint64, uint64>;
    struct TreeBinding
    {
        uint64 Hash = 0;   // Options hash of the variant this tree holds a reference to; 0 = none.
        uint64 Stamp = 0;  // m_UpdateStamp of the last pass that visited the tree.
        // Branch, leaf, trellis.
        std::array<uint32, 3> Instances{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    };

    struct FrameContext;

    void ExtractTree(FrameContext& frame, ECS::EntityHandle entity, Components::EZTree& tree, bool active);
    static void ReleaseVariantFields(Components::EZTree& tree);
    void ReleaseUnseenTrees(uint64 worldId, EZTreeService& service);
    void RequestImpostors(FrameContext& frame);

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    FlatMap<BindingKey, TreeBinding> m_Bindings;
    // The impostor link of a variant's parts: the card material index and the part mesh indices.
    struct ImpostorLink
    {
        uint32 CardMaterial = 0xFFFFFFFFu;
        std::vector<uint32> Meshes; // Empty while not linked.
    };
    FlatMap<uint64, ImpostorLink> m_ImpostorLinks; // By variant options hash.
    uint64 m_UpdateStamp = 0;
    // A device rebuild frees the GPU meshes; when the generation moves, the trees add
    // their instances again over the regenerated variants.
    uint64 m_LastDeviceRebuildGeneration = 0;
    // This Update's caster changes: a row added, released, or written with other bounds.
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
    // A component add or remove moves the entity and the table's last row, so the pass that
    // holds each tree's component only collects them; after the pass, Update queues them for the
    // world's next command flush.
    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> m_MadeBounds;
    std::vector<ECS::EntityHandle> m_StaleMeshComponents;
    // This system posts from the extraction wave beside the render extraction, so it
    // posts through a stage of its own that the frame thread joins after the wave.
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
};

} // namespace GameEngine::EZTreeECS
