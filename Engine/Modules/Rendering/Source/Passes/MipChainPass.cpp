#include "Rendering/Passes/MipChainPass.h"

#include "Logger/Logger.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFullscreen.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <memory>

namespace GameEngine::Rendering::Passes
{
namespace
{
// The stock copy program: a linear tap at the centre of each destination texel of half the size is the box
// mean of the 2x2 source texels under it.
struct MipChainDeviceState
{
    DescriptorSetLayoutDesc Layout{};
    PipelineDesc Pipeline{};
    GraphicsPipelineId PipelineId{};
    SamplerHandle Sampler{};
    bool WarnedLoad = false;
};

// Boxed: a pass keeps a pointer to its device state from declaration to record.
FlatMap<IDevice*, std::unique_ptr<MipChainDeviceState>> g_States;

MipChainDeviceState* EnsureMipChainState(IDevice& device)
{
    std::unique_ptr<MipChainDeviceState>& slot = g_States.GetOrInsert(&device);
    if (!slot)
    {
        slot = std::make_unique<MipChainDeviceState>();
        device.RegisterPerDeviceCacheCleanup("Passes.MipChain", [](IDevice* d) { CleanupMipChainPassForDevice(d); });
    }
    MipChainDeviceState& state = *slot;
    // A failed load retries at the next declaration and logs once.
    if (state.Pipeline.vertexShader.empty() &&
        !RenderGraph::LoadCopyPipelineDesc(device.PreferredShaderSource(), "MipChain.Pipeline", "MipChain.Set0",
                                           state.Layout, state.Pipeline) &&
        !state.WarnedLoad)
    {
        state.WarnedLoad = true;
        Logger::Log::Error("MipChain: Shaders/copy.shaderpkg did not load; mips are not built. Build the "
                           "CompileShaderPkgs target to stage it");
    }
    if (!state.PipelineId.IsValid() && !state.Pipeline.vertexShader.empty())
        state.PipelineId = PipelineDescTranslator::InternGraphics(device, state.Pipeline);
    if (!state.Sampler.IsValid())
    {
        SamplerDesc desc{};
        desc.minFilter = 1; // linear
        desc.magFilter = 1;
        desc.mipFilter = 0;
        desc.addressModeU = 2; // clamp to edge
        desc.addressModeV = 2;
        desc.addressModeW = 2;
        desc.debugName = "MipChain.LinearClamp";
        state.Sampler = device.CreateSampler(desc);
    }
    return state.PipelineId.IsValid() && state.Sampler.IsValid() ? &state : nullptr;
}

struct MipPassData
{
    const MipChainDeviceState* State = nullptr;
    TextureViewHandle Source{};
    uint32_t Width = 0;
    uint32_t Height = 0;
    PipelineHandle Pipeline{};
    DescriptorSetHandle Descriptors{};
};

bool PrepareMipPass(RenderGraph::RGPrepareContext& context, MipPassData& data)
{
    IDevice* device = context.GetDevice();
    if (!device)
        return false;
    data.Pipeline = context.PreparePipeline(data.State->PipelineId);
    if (!data.Pipeline.IsValid())
        return false;
    DescriptorSetDesc desc{};
    desc.layout = data.State->Layout;
    desc.transient = true;
    desc.debugName = "MipChain.DS0";
    data.Descriptors = device->CreateDescriptorSet(desc);
    if (!data.Descriptors.IsValid())
        return false;
    device->UpdateCombinedImageSamplerBinding(data.Descriptors, 0, data.Source, data.State->Sampler);
    return true;
}

void RecordMipPass(RenderGraph::RGContext& context, const MipPassData& data)
{
    if (!context.Cmd)
        return;
    context.Cmd->SetPipeline(data.Pipeline);
    context.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(data.Width), static_cast<float>(data.Height));
    context.Cmd->SetScissor(0, 0, data.Width, data.Height);
    context.Cmd->BindDescriptorSet(0, data.Descriptors, data.Pipeline);
    context.Cmd->Draw(3, 1);
}

bool RefuseMipChain(const char* passName, const char* reason)
{
    Logger::Log::Error("MipChain '{}': {}; no pass is declared", passName, reason);
    return false;
}
} // namespace

void RequestMipChainPipeline(IDevice& device, const PipelineFormatKey& formats)
{
    if (const MipChainDeviceState* state = EnsureMipChainState(device);
        state && state->PipelineId.IsValid())
        device.RequestGraphicsPipeline(state->PipelineId, formats);
}

void CleanupMipChainPassForDevice(IDevice* device)
{
    if (!device)
        return;
    const std::unique_ptr<MipChainDeviceState>* state = g_States.Find(device);
    if (!state)
        return;
    if (*state && (*state)->Sampler.IsValid())
        device->DestroySampler((*state)->Sampler);
    g_States.Erase(device);
}

bool AddMipChainPassesRG(RenderGraph::RGFrame& frame, const MipChainParamsRG& params, const char* passName)
{
    IDevice* device = frame.Device();
    if (!device)
        return false;
    if (!params.Texture.IsValid())
        return RefuseMipChain(passName, "the texture is not a texture of the frame");
    const RenderGraph::RGResourceDesc& desc = frame.Graph().ResourceDesc(params.Texture.Id);
    if (desc.MipLevels < 2)
        return RefuseMipChain(passName, "the texture has one mip");
    if (desc.SampleCount > 1 || desc.ArrayLayers > 1)
        return RefuseMipChain(passName, "the texture must have one sample and one layer");
    if (params.MipViews.size() + 1 < desc.MipLevels)
        return RefuseMipChain(passName, "there is no view for each mip the chain reads");
    const MipChainDeviceState* state = EnsureMipChainState(*device);
    if (!state)
        return false;

    for (uint32_t mip = 1; mip < desc.MipLevels; ++mip)
    {
        auto* data = frame.AllocatePassData<MipPassData>();
        data->State = state;
        data->Source = params.MipViews[mip - 1];
        data->Width = std::max(1u, desc.Width >> mip);
        data->Height = std::max(1u, desc.Height >> mip);
        const RenderGraph::RGTexture texture = params.Texture;
        frame.AddPass(
            passName, PassPhase::kFinalize,
            [data, texture, mip](RenderGraph::RGPassBuilder& pass)
            {
                pass.UsePipeline(data->State->PipelineId);
                pass.Read(texture, RenderGraph::RGTextureRead::Sampled, RenderGraph::RGRange{mip - 1, 1, 0, 1});
                RenderGraph::RGAttachmentOps ops{};
                ops.Load = RenderGraph::RGLoadOp::DontCare;
                ops.Store = RenderGraph::RGStoreOp::Store;
                pass.AttachColor(0, texture, ops, RenderGraph::RGRange{mip, 1, 0, 1});
                pass.Prepare([data](RenderGraph::RGPrepareContext& context) { return PrepareMipPass(context, *data); });
            },
            [data](RenderGraph::RGContext& context) { RecordMipPass(context, *data); });
    }
    return true;
}

} // namespace GameEngine::Rendering::Passes
