#include "Engine/Rendering/Pipeline/ForwardFogKeywords.h"

#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Rendering/Core/Device.h"

namespace GameEngine::Engine::Renderer::Pipeline
{

Rendering::MaterialKeyword HeightFogKeyword(const PostProcessSettings& settings, bool heightFogParamsPublished)
{
    if (!heightFogParamsPublished || !settings.IsHeightFogActive())
        return Rendering::MaterialKeyword::None;
    return Rendering::MaterialKeyword::HeightFog;
}

Rendering::MaterialKeyword HeightFogPassKeyword(ViewDeclare& d)
{
    return HeightFogKeyword(d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId),
                            d.ResolveBuffer(Names::Res::HeightFogParams).IsValid());
}

Rendering::MaterialKeyword VolumetricFogPassKeyword(ViewDeclare& d)
{
    if (!d.ResolveBuffer(Names::Res::VolumetricFogParams).IsValid() ||
        !d.ResolveTexture(Names::Res::VolumetricFog).IsValid())
        return Rendering::MaterialKeyword::None;
    return Rendering::MaterialKeyword::VolumetricFog;
}

Rendering::MaterialKeyword VolumetricCloudsPassKeyword(ViewDeclare& d, const std::string& cloudsRef)
{
    if (cloudsRef.empty() ||
        !d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId).IsVolumetricCloudsActive())
        return Rendering::MaterialKeyword::None;
    // An editor view may still be building its cloud pipelines. Do not materialize an
    // unwritten front mask for late transparent draws while its producer is deferred.
    const auto* device = d.Services.GetDevice();
    const bool editor = d.View.purpose == Rendering::ViewPurpose::EditorScene && device &&
                        device->BuildsPipelineRequestsOffCallingThread();
    const auto mask = editor ? d.FindPublishedViewTexture(d.View.id, cloudsRef) : d.ResolveTexture(cloudsRef);
    if (!mask.IsValid())
        return Rendering::MaterialKeyword::None;
    return Rendering::MaterialKeyword::VolumetricClouds;
}

} // namespace GameEngine::Engine::Renderer::Pipeline
