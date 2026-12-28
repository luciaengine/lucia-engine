#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SceneColorGrab.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Passes/MsaaColorResolvePass.h"

#include <array>

namespace GameEngine::Ocean
{

// Lakes and shallow water draw directly into the pipeline resolve texture when MSAA is off.
// Select the actual attachment before requesting its pipeline or declaring any texture uploads.
inline Rendering::RenderGraph::RGTexture LocalWaterColorTarget(const Engine::Renderer::Pipeline::ViewDeclare& d,
                                                               bool& canResolveColor)
{
    canResolveColor = false;
    if (!d.ViewResolve.IsValid() || d.ViewResolve.Id == d.ViewColor.Id)
        return d.ViewColor;
    const auto& color = d.Frame.Graph().ResourceDesc(d.ViewColor.Id);
    const auto& resolve = d.Frame.Graph().ResourceDesc(d.ViewResolve.Id);
    if (resolve.SampleCount == 1u)
    {
        if (color.SampleCount > 1u)
            canResolveColor = Rendering::Passes::CanResolveMsaaColor(
                static_cast<Rendering::TextureFormat>(color.Format), color.SampleCount,
                static_cast<Rendering::TextureFormat>(resolve.Format), resolve.SampleCount);
        else if (d.ResolveFromPipeline)
            return d.ViewResolve;
    }
    return d.ViewColor;
}

inline bool LocalWaterPipelineReady(const Engine::Renderer::Pipeline::ViewDeclare& d,
                                    Rendering::GraphicsPipelineId pipeline, Rendering::RenderGraph::RGTexture color,
                                    Rendering::RenderGraph::RGTexture depth,
                                    Engine::Renderer::SceneColorGrab* grab,
                                    Rendering::RenderGraph::RGTexture grabSource)
{
    auto& device = *d.Services.GetDevice();
    if (d.View.purpose != Rendering::ViewPurpose::EditorScene || !device.BuildsPipelineRequestsOffCallingThread())
        return true;

    const auto attachment = [&d](Rendering::RenderGraph::RGTexture target, bool isDepth) {
        const auto& desc = d.Frame.Graph().ResourceDesc(target.Id);
        return Rendering::RenderGraph::RGAttachmentKeyInput{
            0u, isDepth, static_cast<Rendering::TextureFormat>(desc.Format), desc.SampleCount};
    };
    std::array<Rendering::RenderGraph::RGAttachmentKeyInput, 2> inputs{attachment(color, false)};
    if (depth.IsValid())
        inputs[1] = attachment(depth, true);
    const auto formats = Rendering::RenderGraph::DeriveFormatKey(
        inputs.data(), depth.IsValid() ? 2u : 1u, Rendering::TextureFormat{});
    const auto state = device.RequestGraphicsPipeline(pipeline, formats);
    if (state == Rendering::PipelineBuildState::Pending)
    {
        // Overlap the copy or MSAA resolve with the first surface build.
        if (grab && grabSource.IsValid())
        {
            const auto source = attachment(grabSource, false);
            grab->RequestPipeline(device, Rendering::RenderGraph::DeriveFormatKey(&source, 1u, Rendering::TextureFormat{}));
        }
        d.Services.Views().RequestViewFrame(d.View.id);
    }
    return state == Rendering::PipelineBuildState::Warm;
}

} // namespace GameEngine::Ocean
