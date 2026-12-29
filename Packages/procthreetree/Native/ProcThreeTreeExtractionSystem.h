#pragma once

#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Engine/Rendering/WorldDrawTypes.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
class ShadowCasterChangeStage;
}

namespace GameEngine::ProcThreeTree
{

class ProcThreeTreeExtractionSystem : public ECS::ISystem
{
public:
    explicit ProcThreeTreeExtractionSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~ProcThreeTreeExtractionSystem() override;

    void Update(ECS::World& world, float32 deltaTime) override;

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    struct VariantImpostorLink
    {
        uint32_t LinkedMaterial = 0xFFFFFFFFu;
        float SwitchCoverage = -1.0f;
        std::vector<uint32_t> LinkedMeshes;
    };

    void UnlinkImpostor(VariantImpostorLink& link);
    void ClearImpostorState();

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
    std::vector<Engine::Renderer::WorldSubmissionRecord> m_Submissions;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    FlatMap<uint64_t, VariantImpostorLink> m_LinkedImpostors;
    FlatMap<uint32_t, uint32_t> m_ImpostorOwners;
    uint64_t m_DeviceGeneration = 0;
};

} // namespace GameEngine::ProcThreeTree
