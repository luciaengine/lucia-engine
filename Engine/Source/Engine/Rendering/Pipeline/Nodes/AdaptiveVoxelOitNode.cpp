#include "Engine/Rendering/Pipeline/Nodes/AdaptiveVoxelOitNode.h"

#include "Engine/Rendering/AdaptiveVoxelOitFeature.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Passes/NextGenRenderOptions.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

bool AdaptiveVoxelOitNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    if (nodeJson.empty())
        return true;

    try
    {
        const nlohmann::json j = nlohmann::json::parse(nodeJson);
        if (j.contains("input") && j["input"].is_string())
            m_InputKey = j["input"].get<std::string>();
        if (j.contains("depth") && j["depth"].is_string())
            m_DepthKey = j["depth"].get<std::string>();
        if (j.contains("fragments") && j["fragments"].is_string())
            m_FragmentBufferKey = j["fragments"].get<std::string>();
        if (j.contains("output") && j["output"].is_string())
            m_OutputKey = j["output"].get<std::string>();
        if (j.contains("slabCount") && j["slabCount"].is_number_unsigned())
            m_VoxelSlices = std::clamp(j["slabCount"].get<uint32_t>(), 4u, 32u);
        else if (j.contains("voxelSlices") && j["voxelSlices"].is_number_unsigned())
            m_VoxelSlices = std::clamp(j["voxelSlices"].get<uint32_t>(), 4u, 32u);
        if (j.contains("forceEnabled") && j["forceEnabled"].is_boolean())
            m_ForceEnabled = j["forceEnabled"].get<bool>();
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }
    return true;
}

void AdaptiveVoxelOitNode::RequestPipelinesAhead(const ViewPipelinesAhead& ahead)
{
    IDevice* device = ahead.Services.GetDevice();
    const bool active =
        m_ForceEnabled ||
        ::GameEngine::Rendering::Passes::GetTransparencyMode() ==
            ::GameEngine::Rendering::Passes::TransparencyMode::AdaptiveVoxelOit;
    if (!device || !active || ahead.RenderWidth == 0u || ahead.RenderHeight == 0u)
        return;
    ahead.Services.EnsureFeature<AdaptiveVoxelOitFeature>().RequestPipelinesAhead(*device);
}

void AdaptiveVoxelOitNode::DeclareForView(ViewDeclare& d)
{
    const RenderGraph::RGTexture opaqueColor = d.ResolveTexture(m_InputKey);
    if (!opaqueColor.IsValid())
        return;

    const bool active =
        m_ForceEnabled ||
        ::GameEngine::Rendering::Passes::GetTransparencyMode() ==
            ::GameEngine::Rendering::Passes::TransparencyMode::AdaptiveVoxelOit;
    if (!active)
    {
        d.PublishTexture(m_OutputKey, opaqueColor);
        return;
    }

    const RenderGraph::RGTexture depth = d.ResolveTexture(m_DepthKey);
    const RenderGraph::RGTexture output = d.ResolveTexture(m_OutputKey);
    const PipelineBufferBindingRG fragBuf = d.ResolveBuffer(m_FragmentBufferKey);
    IDevice* device = d.Services.GetDevice();
    if (!device || !depth.IsValid() || d.RenderWidth == 0u || d.RenderHeight == 0u)
    {
        d.PublishTexture(m_OutputKey, opaqueColor);
        return;
    }

    const CameraRanges ranges = d.Services.Views().FindCameraRanges(d.View.cameraId);
    const float nearPlane = (ranges.Near > 1e-4f) ? ranges.Near : 0.1f;
    const float farPlane = (ranges.CullingRange > nearPlane) ? ranges.CullingRange : 1000.0f;

    auto& feature = d.Services.EnsureFeature<AdaptiveVoxelOitFeature>();
    RenderGraph::RGBuffer activeFragments = fragBuf.Graph;
    uint32_t fragmentCount =
        (fragBuf.Graph.IsValid() && fragBuf.Size >= sizeof(AvboitFragment))
            ? static_cast<uint32_t>(fragBuf.Size / sizeof(AvboitFragment))
            : 0u;

    if (fragmentCount == 0u)
    {
        const RenderGraph::RGTexture transLayer = d.ResolveTexture(Names::View::AvboitTransparentLayer);
        if (transLayer.IsValid())
        {
            const AvboitLayerInput layer{transLayer, {}, 0.99f};
            activeFragments = feature.DeclareLayerCapturePasses(
                d.Frame, *device, {&layer, 1u}, depth, d.RenderWidth, d.RenderHeight, nearPlane, farPlane, 1e-4f,
                &fragmentCount);
        }
    }
    if (!activeFragments.IsValid() || fragmentCount == 0u)
    {
        d.PublishTexture(m_OutputKey, opaqueColor);
        return;
    }

    AvboitSettings settings{};
    settings.Enabled = true;
    settings.SlabCount = m_VoxelSlices;

    const RenderGraph::RGTexture result = feature.DeclarePasses(
        d.Frame, *device, opaqueColor, depth, activeFragments, fragmentCount, d.RenderWidth, d.RenderHeight, nearPlane,
        farPlane, settings, output);
    if (result.IsValid())
    {
        if (d.IsPreExposed(opaqueColor))
            d.MarkPreExposed(result);
        d.PublishTexture(m_OutputKey, result);
    }
    else
    {
        d.PublishTexture(m_OutputKey, opaqueColor);
    }
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
