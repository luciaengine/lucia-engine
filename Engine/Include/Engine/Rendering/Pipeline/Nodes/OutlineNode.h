#pragma once

#include "Components/HierarchyQueries.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Rendering/Passes/OutlineRenderer.h"

#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

// Per-view node of the OutlineEffect: draws the meshes of the view's Outlined entities into a mask and blends the
// effect's outline around them over its output, in place. Declares nothing when the view's volumes give no outline or
// no entity is outlined. With different visible and hidden strengths the mask tests the view's depth, so the mask
// has the size and the sample count of that depth.
//
// Configured via .rendergraph JSON:
// { "type": "Outline", "enabled": true, "output": "LDRFinal" }
class OutlineNode final : public IRenderPipelineNode
{
  public:
    const char* GetTypeName() const override { return "Outline"; }

    bool Initialize(std::string nodeId, std::string nodeJson, std::string* outError) override;
    void DeclareForView(ViewDeclare& d) override;
    void RequestPipelinesAhead(const ViewPipelinesAhead& ahead) override;

  private:
    // The entities whose meshes the mask draws: each enabled Outlined entity and, when it asks, its descendants,
    // active in the hierarchy, once each.
    void CollectOutlinedEntities(ECS::World& world);

    std::string m_OutputRef = Names::View::Resolve;
    Rendering::Passes::OutlineRenderer m_Renderer;
    Components::ParentRelationIndex m_Hierarchy;
    std::vector<ECS::EntityHandle> m_Entities;
    std::vector<ECS::EntityHandle> m_Descendants;
};

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
