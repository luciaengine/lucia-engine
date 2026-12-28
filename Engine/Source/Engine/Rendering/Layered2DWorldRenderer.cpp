#include "Engine/Rendering/Layered2DWorldRenderer.h"

#include "Components/Rendering/Camera.h"
#include "Components/Rendering/RenderSorting.h"
#include "Components/Rendering/Sprite2D.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/Pipeline/PipelineFrameResources.h"
#include "Logger/Logger.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>

namespace GameEngine::Engine::Renderer
{
using namespace ::GameEngine::Rendering;

namespace
{

struct SpriteSortEntry
{
    int32_t SortingOrder = 0;
    float ZDepth = 0.0f;
    uint64_t EntityId = 0u;
    Layered2DSpriteGPU Gpu{};
};

Mathematics::Matrix4x4 BuildOrthoViewProj(ECS::World* world, uint32_t width, uint32_t height)
{
    const float aspect = (height > 0u) ? (static_cast<float>(width) / static_cast<float>(height)) : 1.0f;
    float orthoHeight = 10.0f;
    float centerX = 0.0f;
    float centerY = 0.0f;
    float nearZ = -100.0f;
    float farZ = 100.0f;
    if (world)
    {
        bool found = false;
        world->Query<ECS::Read<Components::Camera>, ECS::Read<Components::WorldTransform>>().Each(
            [&](ECS::EntityHandle, const Components::Camera& cam, const Components::WorldTransform& wt)
            {
                if (found || cam.Perspective)
                    return;
                orthoHeight = std::max(0.01f, cam.OrthographicSize);
                centerX = static_cast<float>(wt.Position.X);
                centerY = static_cast<float>(wt.Position.Y);
                nearZ = cam.NearZ;
                farZ = cam.FarZ;
                found = true;
            });
    }
    const float halfH = orthoHeight * 0.5f;
    const float halfW = halfH * aspect;
    return Mathematics::MakeOrthographicLH_ZO_ReverseZ(
        centerX - halfW, centerX + halfW,
        centerY - halfH, centerY + halfH,
        nearZ, farZ);
}

} // namespace

Layered2DWorldRenderer::Layered2DWorldRenderer() = default;

Layered2DWorldRenderer::~Layered2DWorldRenderer()
{
    Shutdown();
}

bool Layered2DWorldRenderer::Initialize(const RendererInitContext& context)
{
    Shutdown();
    m_Device = context.Device;
    return m_Device != nullptr;
}

void Layered2DWorldRenderer::ResetResources()
{
    if (m_Device)
    {
        if (m_RetainedSpriteBuffer.IsValid())
            m_Device->DestroyBuffer(m_RetainedSpriteBuffer);
        if (m_WhiteTexture.IsValid())
            m_Device->DestroyTexture(m_WhiteTexture);
        if (m_Sampler.IsValid())
            m_Device->DestroySampler(m_Sampler);
    }
    m_RetainedSpriteBuffer = {};
    m_RetainedCapacityBytes = 0u;
    m_WhiteTexture = {};
    m_Sampler = {};
    m_Pipeline = {};
    m_Set0Layout = {};
    m_LastSpriteHash = 0u;
    m_LastSpriteCount = 0u;
    m_LoadAttempted = false;
    m_Ready = false;
}

void Layered2DWorldRenderer::Shutdown()
{
    ResetResources();
    m_Outputs.clear();
    m_CpuSprites.clear();
    m_Device = nullptr;
}

Rendering::ViewId Layered2DWorldRenderer::CreateView(std::string_view /*debugName*/)
{
    return m_NextViewId++;
}

void Layered2DWorldRenderer::DestroyView(Rendering::ViewId /*viewId*/) {}

bool Layered2DWorldRenderer::EnsureResources()
{
    if (!m_Device)
        return false;
    if (m_Ready)
        return true;
    if (m_LoadAttempted)
        return false;
    m_LoadAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/layered_2d_sprite.shaderpkg", m_Device->PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("Layered2DWorldRenderer: failed to load shader package: {}", err);
        return false;
    }
    const auto vsIt = pkg.stageBytes.find("vs");
    const auto fsIt = pkg.stageBytes.find("fs");
    if (vsIt == pkg.stageBytes.end() || vsIt->second.empty() ||
        fsIt == pkg.stageBytes.end() || fsIt->second.empty())
    {
        return false;
    }

    m_Set0Layout = {};
    m_Set0Layout.debugName = "Layered2D_Sprite_Set0";
    m_Set0Layout.bindings.push_back(DescriptorBinding{0u, DescriptorType::UniformBuffer, 1u, kShaderStageVertex,
                                                      "Layered2DViewBlock", 0u, false, false, false, false, false});
    m_Set0Layout.bindings.push_back(DescriptorBinding{1u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex,
                                                      "SpritesBlock", kDescriptorBindingReadOnlyStorage, false, false,
                                                      false, false, false});
    m_Set0Layout.bindings.push_back(DescriptorBinding{2u, DescriptorType::CombinedImageSampler, 1u,
                                                      kShaderStageFragment, "uSpriteTex", 0u, true, false, false,
                                                      false, false});

    GraphicsPipelineDesc gd{};
    gd.Kind = GraphicsPipelineKind::VertexFragment;
    gd.VertexShader = std::make_shared<const std::vector<uint8_t>>(vsIt->second);
    gd.PixelShader = std::make_shared<const std::vector<uint8_t>>(fsIt->second);
    gd.DescriptorSetLayouts = {m_Device->InternDescriptorSetLayout(m_Set0Layout)};
    gd.Rasterization.cullMode = CullModeFlagBits::None;
    gd.DepthStencil.depthTestEnable = false;
    gd.DepthStencil.depthWriteEnable = false;
    ColorBlendAttachmentState blend{};
    blend.blendEnable = true;
    blend.srcColorBlendFactor = BlendFactor::SrcAlpha;
    blend.dstColorBlendFactor = BlendFactor::OneMinusSrcAlpha;
    blend.colorBlendOp = BlendOp::Add;
    blend.srcAlphaBlendFactor = BlendFactor::One;
    blend.dstAlphaBlendFactor = BlendFactor::OneMinusSrcAlpha;
    blend.alphaBlendOp = BlendOp::Add;
    blend.colorWriteMask = 0xFu;
    gd.ColorBlend.attachments = {blend};
    DynamicStateInfo dyn{};
    dyn.states = {DynamicState::Viewport, DynamicState::Scissor};
    gd.DynamicState = dyn;
    gd.DebugName = "Layered2D_Sprite";
    m_Pipeline = m_Device->InternGraphicsPipeline(std::move(gd));

    m_Sampler = m_Device->CreateSampler(SamplerDesc::MaterialLinearClamp("Layered2D.LinearClamp"));

    TextureDesc whiteDesc{};
    whiteDesc.width = 1u;
    whiteDesc.height = 1u;
    whiteDesc.depth = 1u;
    whiteDesc.mipLevels = 1u;
    whiteDesc.arrayLayers = 1u;
    whiteDesc.sampleCount = 1u;
    whiteDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    whiteDesc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    whiteDesc.debugName = "Layered2D.White1x1";
    m_WhiteTexture = m_Device->CreateTexture(whiteDesc);
    if (m_WhiteTexture.IsValid())
    {
        BufferDesc upDesc{};
        upDesc.size = 16u;
        upDesc.usage = static_cast<uint32_t>(BufferUsage::TransferSrc);
        upDesc.memoryUsage = BufferMemoryUsage::Upload;
        upDesc.debugName = "Layered2D.WhiteUpload";
        const BufferHandle upBuf = m_Device->CreateBuffer(upDesc);
        if (upBuf.IsValid())
        {
            if (void* mapped = m_Device->MapBuffer(upBuf))
            {
                const uint32_t whiteRgba = 0xFFFFFFFFu;
                std::memcpy(mapped, &whiteRgba, sizeof(whiteRgba));
                m_Device->UnmapBuffer(upBuf);
            }
            auto cmd = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
            cmd->Begin();
            cmd->Barrier(ResourceBarrier::CreateTextureBarrier(
                m_WhiteTexture, ResourceState::Undefined, ResourceState::CopyDest));
            cmd->CopyBufferToTextureSubresource(upBuf, m_WhiteTexture, 0u, 0u, 1u, 1u, 0u);
            cmd->Barrier(ResourceBarrier::CreateTextureBarrier(
                m_WhiteTexture, ResourceState::CopyDest, ResourceState::ShaderResource));
            cmd->End();
            m_Device->ExecuteCommandLists({cmd.get()});
            m_Device->WaitForIdle();
            m_Device->DestroyBuffer(upBuf);
        }
    }

    m_Ready = m_Pipeline.IsValid() && m_Sampler.IsValid() && m_WhiteTexture.IsValid();
    return m_Ready;
}

void Layered2DWorldRenderer::SyncSprites(ECS::World& world)
{
    std::vector<SpriteSortEntry> entries;
    world.Query<ECS::Read<Components::Sprite2D>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::Sprite2D& sprite, const Components::WorldTransform& wt)
        {
            if (!sprite.Visible)
                return;
            const float* b = wt.Basis.Data();
            const float sx = std::max(0.0f, std::hypot(b[0], b[1]));
            const float sy = std::max(0.0f, std::hypot(b[3], b[4]));
            const float cosR = (sx > 1.0e-5f) ? (b[0] / sx) : 1.0f;
            const float sinR = (sx > 1.0e-5f) ? (b[1] / sx) : 0.0f;

            int32_t order = 0;
            if (const auto* sort = world.GetComponent<Components::RenderSorting>(entity))
                order = sort->Layer * 100000 + sort->OrderInLayer;

            SpriteSortEntry entry{};
            entry.SortingOrder = order;
            entry.ZDepth = static_cast<float>(wt.Position.Z);
            entry.EntityId = entity.Bits();
            entry.Gpu.PosSize = Mathematics::Vector4{
                static_cast<float>(wt.Position.X), static_cast<float>(wt.Position.Y), sx, sy};
            entry.Gpu.RotDepthPivot = Mathematics::Vector4{cosR, sinR, entry.ZDepth, 0.0f};
            const float u0 = sprite.FlipX ? sprite.U1 : sprite.U0;
            const float u1 = sprite.FlipX ? sprite.U0 : sprite.U1;
            const float v0 = sprite.FlipY ? sprite.V1 : sprite.V0;
            const float v1 = sprite.FlipY ? sprite.V0 : sprite.V1;
            entry.Gpu.UvRect = Mathematics::Vector4{u0, v0, u1, v1};
            entry.Gpu.TintColor = Mathematics::Vector4{
                sprite.Tint.r, sprite.Tint.g, sprite.Tint.b, sprite.Tint.a};
            entries.push_back(entry);
        });

    // Back-to-front painter order: lowest SortingOrder first, farthest ZDepth first (LH +Z forward).
    std::sort(entries.begin(), entries.end(), [](const SpriteSortEntry& a, const SpriteSortEntry& b)
    {
        if (a.SortingOrder != b.SortingOrder)
            return a.SortingOrder < b.SortingOrder;
        if (a.ZDepth != b.ZDepth)
            return a.ZDepth > b.ZDepth;
        return a.EntityId < b.EntityId;
    });

    m_CpuSprites.resize(entries.size());
    for (size_t i = 0u; i < entries.size(); ++i)
        m_CpuSprites[i] = entries[i].Gpu;
    m_LastSpriteCount = static_cast<uint32_t>(m_CpuSprites.size());

    if (m_CpuSprites.empty())
    {
        m_LastSpriteHash = 0u;
        return;
    }

    const uint64_t byteSize = static_cast<uint64_t>(m_CpuSprites.size()) * sizeof(Layered2DSpriteGPU);
    const uint64_t hash = Hashing::Fnv1a64(
        std::string_view(reinterpret_cast<const char*>(m_CpuSprites.data()), static_cast<size_t>(byteSize)));
    if (m_RetainedSpriteBuffer.IsValid() && byteSize <= m_RetainedCapacityBytes && hash == m_LastSpriteHash)
        return;

    if (!m_RetainedSpriteBuffer.IsValid() || byteSize > m_RetainedCapacityBytes)
    {
        if (m_RetainedSpriteBuffer.IsValid())
            m_Device->DestroyBuffer(m_RetainedSpriteBuffer);
        const uint64_t cap = std::max<uint64_t>(byteSize, sizeof(Layered2DSpriteGPU) * 64u);
        BufferDesc bd{};
        bd.size = cap;
        bd.usage = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
        bd.memoryUsage = BufferMemoryUsage::Upload;
        bd.debugName = "Layered2D.RetainedSprites";
        m_RetainedSpriteBuffer = m_Device->CreateBuffer(bd);
        m_RetainedCapacityBytes = m_RetainedSpriteBuffer.IsValid() ? cap : 0u;
    }

    if (m_RetainedSpriteBuffer.IsValid())
    {
        if (void* mapped = m_Device->MapBuffer(m_RetainedSpriteBuffer))
        {
            std::memcpy(mapped, m_CpuSprites.data(), static_cast<size_t>(byteSize));
            m_Device->UnmapBuffer(m_RetainedSpriteBuffer);
            m_LastSpriteHash = hash;
            ++m_SpriteUploadCount;
        }
    }
}

std::span<const ViewRenderOutput> Layered2DWorldRenderer::RenderViews(
    Rendering::RenderGraph::RGFrame& frame,
    std::span<const ViewRenderRequest> requests,
    const FrameRenderContext& /*context*/)
{
    m_Outputs.clear();
    if (!m_Device || !EnsureResources())
        return m_Outputs;

    for (const ViewRenderRequest& req : requests)
    {
        if (req.Width == 0u || req.Height == 0u)
            continue;
        if (req.World)
            SyncSprites(*req.World);

        const uint32_t usage = static_cast<uint32_t>(TextureUsage::RenderTarget) |
                               static_cast<uint32_t>(TextureUsage::ShaderResource);
        const TextureDesc targetDesc = Pipeline::MakeViewTargetDescRG(
            "Layered2D.Color", req.Width, req.Height, TextureFormat::R16G16B16A16_FLOAT, usage, 1u);
        const RenderGraph::RGTexture target = frame.CreateTexture("Layered2D.Color", targetDesc);

        const Layered2DViewGPU viewGpu{BuildOrthoViewProj(req.World, req.Width, req.Height)};
        const auto viewUp = frame.AllocUpload<Layered2DViewGPU>();
        if (viewUp.Valid())
            *viewUp.Ptr = viewGpu;

        RenderGraph::RGAttachmentOps colorOps{};
        colorOps.Load = RenderGraph::RGLoadOp::Clear;
        colorOps.Store = RenderGraph::RGStoreOp::Store;
        colorOps.Clear.Color = req.ClearColor;

        const uint32_t spriteCount = m_LastSpriteCount;
        const uint32_t w = req.Width;
        const uint32_t h = req.Height;
        const BufferHandle spriteBuf = m_RetainedSpriteBuffer;
        const uint64_t spriteBytes = std::max<uint64_t>(
            sizeof(Layered2DSpriteGPU), static_cast<uint64_t>(spriteCount) * sizeof(Layered2DSpriteGPU));

        frame.AddPass(
            "Layered2D.Sprites", PassPhase::kDefault,
            [target, colorOps, this](RenderGraph::RGPassBuilder& builder)
            {
                builder.UsePipeline(m_Pipeline);
                builder.AttachColor(0u, target, colorOps);
            },
            [this, viewUp, spriteBuf, spriteBytes, spriteCount, w, h](RenderGraph::RGContext& ctx)
            {
                if (!ctx.Cmd || spriteCount == 0u || !spriteBuf.IsValid() || !viewUp.Valid())
                    return;
                IDevice* dev = ctx.GetDevice();
                const PipelineHandle pipe = ctx.GetOrCreatePipelineVariant(m_Pipeline);
                if (!dev || !pipe.IsValid())
                    return;
                const DescriptorWrite bindings[] = {
                    {.Binding = 0u, .Type = DescriptorType::UniformBuffer,
                     .Buffer = viewUp.Buffer, .Offset = viewUp.Offset, .Range = sizeof(Layered2DViewGPU)},
                    {.Binding = 1u, .Type = DescriptorType::StorageBuffer,
                     .Buffer = spriteBuf, .Offset = 0u, .Range = spriteBytes},
                    {.Binding = 2u, .Type = DescriptorType::CombinedImageSampler,
                     .Texture = m_WhiteTexture, .Sampler = m_Sampler},
                };
                const DescriptorSetHandle set =
                    dev->GetOrCreateDescriptorSet(m_Set0Layout, bindings, "Layered2D.Sprite.Set0");
                if (!set.IsValid())
                    return;
                ctx.Cmd->SetPipeline(pipe);
                ctx.Cmd->SetViewport(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
                ctx.Cmd->SetScissor(0u, 0u, w, h);
                ctx.Cmd->BindDescriptorSet(0u, set, pipe);
                ctx.Cmd->Draw(6u, spriteCount, 0u, 0u);
            });

        ViewRenderOutput out{};
        out.View = req.View;
        out.FinalColor = target;
        out.ColorSpace = UI::UITextureSpace::DisplayLinearSdr();
        m_Outputs.push_back(out);
    }
    return m_Outputs;
}

} // namespace GameEngine::Engine::Renderer
