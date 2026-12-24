#pragma once

#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"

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

private:
    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
};

} // namespace GameEngine::ProcThreeTree
