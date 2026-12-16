#include "Engine/Rendering/Pipeline/Nodes/ParticleMediaNode.h"

#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Mathematics/Interpolation.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <utility>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{

bool ParticleMediaNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (!j.is_object())
            return true;
        m_Enabled = j.value("enabled", false);

        Rendering::ParticleMediaParams params = m_Grid.Params();
        params.ExtinctionCoeff = std::max(j.value("extinction", params.ExtinctionCoeff), 0.0f);
        params.ScatteringAlbedo = Math::Clamp01(j.value("albedo", params.ScatteringAlbedo));
        params.HenyeyGreensteinG = std::clamp(j.value("anisotropy", params.HenyeyGreensteinG), -0.95f, 0.95f);
        params.RaymarchSteps = std::clamp(j.value("steps", params.RaymarchSteps), 4u, 128u);
        m_Grid.Configure(params);
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("Invalid ParticleMedia settings: ") + e.what();
        return false;
    }
    return true;
}

void ParticleMediaNode::Declare(RenderPipelineInstance& /*instance*/, const PipelineDeclareContext& /*ctx*/)
{
}

void ParticleMediaNode::DeclareForView(ViewDeclare& /*d*/)
{
    if (!m_Enabled)
        return;
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
