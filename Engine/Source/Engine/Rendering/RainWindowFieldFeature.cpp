// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
#include "Engine/Rendering/RainWindowFieldFeature.h"
#include "Types/Fnv1a.h"

#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <algorithm>
#include <cstring>

namespace GameEngine::Engine::Renderer
{
namespace
{
constexpr uint32_t kWindowFieldSize = 256u;
}

void RainWindowFieldFeature::ClearWorld(uint64_t worldId)
{
    std::lock_guard lock(m_Mutex);
    m_Worlds.Erase(worldId);
}

bool RainWindowFieldFeature::DeclareFrame(Rendering::RenderGraph::RGFrame& frame, RenderServices& services,
                                          uint64_t worldId, float rainIntensity, float dropSize, float rippleSpeed,
                                          float nowSeconds, Rendering::RenderGraph::RGTexture& outTex,
                                          uint32_t& outBindlessIndex)
{
    outTex = {};
    outBindlessIndex = 0u;

    Rendering::IDevice* device = services.GetDevice();
    if (!device)
        return false;

    std::lock_guard lock(m_Mutex);
    WindowState& state = m_Worlds.GetOrInsert(worldId);
    if (state.TextureName.empty())
    {
        state.TextureName = "RainWindowField.W" + std::to_string(worldId);
        state.Sim.Seed(static_cast<uint32_t>(Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, worldId)));
        // Pre-warm briefly so windows show mature rivulets and mist immediately on open.
        // Drop size scaling is applied live in rain_window.glsl UV tiling to avoid double-scaling.
        (void)dropSize;
        for (int i = 0; i < 90; ++i)
            state.Sim.StepWindow(1.0f / 60.0f, std::max(rainIntensity, 0.5f), std::max(rippleSpeed, 0.6f), 1.0f);
        state.Sim.BakeWindowFieldRGBA8(state.PendingRgba, kWindowFieldSize, kWindowFieldSize, 1.0f / 60.0f);
        ++state.Revision;
        state.LastStepTime = nowSeconds;
    }
    else
    {
        const double rawDelta = static_cast<double>(nowSeconds) - state.LastStepTime;
        if (rawDelta < 0.0 || rawDelta >= 1e-4)
        {
            const float dt = (rawDelta > 0.0) ? std::clamp(static_cast<float>(rawDelta), 0.0f, 0.05f) : (1.0f / 60.0f);
            state.LastStepTime = nowSeconds;
            const float speedScale = std::clamp(rippleSpeed, 0.0f, 4.0f);
            if (speedScale > 0.0001f)
            {
                state.Sim.StepWindow(dt, rainIntensity, speedScale, 1.0f);
                state.Sim.BakeWindowFieldRGBA8(state.PendingRgba, kWindowFieldSize, kWindowFieldSize, dt * speedScale);
                ++state.Revision;
            }
        }
    }

    Rendering::TextureDesc desc{};
    desc.width = kWindowFieldSize;
    desc.height = kWindowFieldSize;
    desc.depth = 1u;
    desc.mipLevels = 1u;
    desc.arrayLayers = 1u;
    desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    desc.usage = static_cast<uint32_t>(Rendering::TextureUsage::TransferDst |
                                       Rendering::TextureUsage::ShaderResource);
    desc.persistent = true;
    desc.debugName = state.TextureName.c_str();

    outTex = frame.ImportPersistentTexture(state.TextureName.c_str(), desc);
    if (!outTex.IsValid())
        return false;

    const Rendering::TextureHandle physical = frame.PhysicalTexture(outTex);
    if (!physical.IsValid())
        return false;

    const size_t expectedBytes = size_t(kWindowFieldSize) * size_t(kWindowFieldSize) * 4u;
    const bool handleChanged = physical != state.LastPhysicalHandle;
    const bool needsUpload =
        (handleChanged || state.UploadedRevision != state.Revision) && state.PendingRgba.size() == expectedBytes;

    if (needsUpload)
    {
        const size_t srcRowBytes = size_t(kWindowFieldSize) * 4u;
        const size_t rowAlign = std::max<size_t>(4u, device->GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
        const size_t totalBytes = rowPitch * size_t(kWindowFieldSize);
        const auto staging = frame.AllocUpload(totalBytes, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            auto* dst = static_cast<uint8_t*>(staging.Ptr);
            for (uint32_t y = 0u; y < kWindowFieldSize; ++y)
            {
                std::memcpy(dst + size_t(y) * rowPitch,
                            state.PendingRgba.data() + size_t(y) * srcRowBytes,
                            srcRowBytes);
            }
            const auto rgTex = outTex;
            const std::string passName = state.TextureName + ".Upload";
            frame.AddPass(
                passName.c_str(), Rendering::PassPhase::kDefault,
                [rgTex](Rendering::RenderGraph::RGPassBuilder& p)
                {
                    p.Write(rgTex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
                },
                [staging, rgTex, rowPitch](Rendering::RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    ctx.Cmd->CopyBufferToTextureSubresource(
                        staging.Buffer, tex, 0u, 0u, kWindowFieldSize, kWindowFieldSize,
                        staging.Offset, rowPitch, 1u, 0u, 0u, 0u,
                        Rendering::ResourceState::CopyDest);
                });
            frame.MarkPersistentTextureInitialized(outTex);
            state.LastPhysicalHandle = physical;
            state.UploadedRevision = state.Revision;
        }
    }

    if (!services.GetProfile().IsCompat())
        outBindlessIndex = services.Textures().GetBindlessIndex(physical);
    return true;
}

} // namespace GameEngine::Engine::Renderer
