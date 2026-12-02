#include "Rendering/Core/CommandList.h"
#include "JobSystem/ParallelAlgorithms.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "TestGlslCompile.h"

#include <array>
#include <gtest/gtest.h>

#if RENDERING_HAS_SHADERC
namespace GameEngine::Rendering
{
namespace
{
constexpr uint32_t kStripCount = 3;
constexpr uint32_t kStripWidth = 8;
constexpr uint32_t kWidth = kStripCount * kStripWidth;
constexpr uint32_t kHeight = 8;
constexpr uint32_t kFormat = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);

PipelineHandle CreateStripPipeline(IDevice& device, uint32_t depthFormat)
{
    PipelineDesc description{};
    description.type = PipelineType::Graphics;
    description.vertexShader = Tests::CompileGlsl(R"(
#version 450
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.5, 1.0);
})", shaderc_vertex_shader, "strip.vert");
    description.pixelShader = Tests::CompileGlsl(R"(
#version 450
layout(push_constant) uniform Strip { uint index; } strip;
layout(location = 0) out vec4 color;
void main() {
    color = vec4(0, 0, 0, 1);
    color[strip.index] = 1.0;
})", shaderc_fragment_shader, "strip.frag");
    description.depthAttachmentFormat = depthFormat;
    description.colorAttachmentFormats = {kFormat};
    description.rasterizationState.cullMode = CullModeFlagBits::None;
    description.depthStencilState.depthTestEnable = false;
    description.depthStencilState.depthWriteEnable = false;
    description.pushConstantSize = sizeof(uint32_t);
    description.pushConstantStagesMask = kShaderStageFragment;
    return device.CreatePipeline(description);
}

void RecordStrip(IDevice& device, std::unique_ptr<CommandList>& commands, PipelineHandle pipeline,
                 BufferHandle indexBuffer, uint32_t index, uint32_t depthFormat)
{
    commands = device.CreateSecondaryCommandList(IDevice::QueueType::Graphics);
    ASSERT_TRUE(commands);
    CommandList::SecondaryBeginInfo inheritance{};
    inheritance.depthFormat = depthFormat;
    inheritance.colorAttachmentCount = 1;
    inheritance.colorFormats[0] = kFormat;
    commands->BeginSecondary(inheritance);
    commands->SetPipeline(pipeline);
    commands->SetViewport(0, 0, kWidth, kHeight);
    commands->SetScissor(index * kStripWidth, 0, kStripWidth, kHeight);
    commands->SetPushConstants(index);
    if (index == 0)
        commands->Draw(3);
    else if (index == 1)
        commands->Draw(3, 1, 0, 0);
    else
    {
        commands->SetIndexBuffer(indexBuffer);
        commands->DrawIndexed(3, 1, 0, 0, 0);
    }
    commands->End();
}

void ExpectWorkerStrips(bool withDepthStencil)
{
    DeviceDesc description{};
    description.preferredAPI = GraphicsAPI::Vulkan;
    description.enableDebugLayer = withDepthStencil;
    description.enableSwapchain = false;
    description.enableDynamicRendering = true;
    auto device = DeviceFactory::CreateDevice(description);
    if (!device || !device->Initialize(description) || device->GetAPI() != GraphicsAPI::Vulkan)
        GTEST_SKIP() << "Vulkan unavailable";
    uint32_t depthFormat = 0;
    if (withDepthStencil)
    {
        if (!device->GetValidationStats().Enabled)
            GTEST_SKIP() << "Checking inherited attachment formats requires Vulkan validation";
        constexpr auto kDepthUsage = static_cast<uint32_t>(TextureUsage::DepthStencil);
        for (const auto format : {TextureFormat::D32_SFLOAT_S8_UINT, TextureFormat::D24_UNORM_S8_UINT})
        {
            if (device->IsTextureFormatSupported(format, kDepthUsage))
            {
                depthFormat = static_cast<uint32_t>(format);
                break;
            }
        }
        if (depthFormat == 0)
            GTEST_SKIP() << "No supported combined depth/stencil attachment format";
    }
    const PipelineHandle pipeline = CreateStripPipeline(*device, depthFormat);
    ASSERT_TRUE(pipeline.IsValid());
    TextureDesc targetDescription{};
    targetDescription.width = kWidth;
    targetDescription.height = kHeight;
    targetDescription.format = kFormat;
    targetDescription.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
    const auto target = device->CreateTexture(targetDescription);
    const auto readback = device->CreateReadbackBuffer(kWidth * kHeight * 4);
    ASSERT_TRUE(target.IsValid() && readback.IsValid());

    TextureHandle depth{};
    if (depthFormat != 0)
    {
        TextureDesc depthDescription = targetDescription;
        depthDescription.format = depthFormat;
        depthDescription.usage = static_cast<uint32_t>(TextureUsage::DepthStencil);
        depth = device->CreateTexture(depthDescription);
        ASSERT_TRUE(depth.IsValid());
    }

    constexpr std::array<uint16_t, 3> kIndices{0, 1, 2};
    BufferDesc indexDescription{};
    indexDescription.size = sizeof(kIndices);
    indexDescription.usage = static_cast<uint32_t>(BufferUsage::Index);
    indexDescription.memoryUsage = BufferMemoryUsage::Upload;
    const auto indexBuffer = device->CreateBuffer(indexDescription);
    ASSERT_TRUE(indexBuffer.IsValid());
    device->UpdateBuffer(indexBuffer, 0, sizeof(kIndices), kIndices.data());

    JobSystem::WorkStealingThreadPool workers(kStripCount);
    std::array<std::unique_ptr<CommandList>, kStripCount> segments;
    auto record = [&device, &segments, pipeline, indexBuffer, depthFormat](size_t index) {
        RecordStrip(*device, segments[index], pipeline, indexBuffer, static_cast<uint32_t>(index), depthFormat);
    };
    ASSERT_TRUE(JobSystem::ParallelFor(&workers, segments.size(), record));
    std::array<CommandList*, kStripCount> ordered;
    for (size_t index = 0; index < segments.size(); ++index)
    {
        ASSERT_TRUE(segments[index]);
        ordered[index] = segments[index].get();
    }

    auto primary = device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_TRUE(primary);
    primary->Begin();
    primary->Barrier(ResourceBarrier::CreateTextureBarrier(target, ResourceState::Undefined, ResourceState::RenderTarget));
    RenderPassDesc pass{};
    pass.colorTargetCount = 1;
    pass.colorTargets[0] = target;
    pass.clearColor[0] = true;
    if (depth.IsValid())
        primary->Barrier(ResourceBarrier::CreateTextureBarrier(depth, ResourceState::Undefined, ResourceState::DepthWrite));
    pass.depthTarget = depth;
    pass.clearDepth = depth.IsValid();
    pass.useSecondaryCommandBuffers = true;
    primary->BeginRenderPass(pass);
    primary->ExecuteSecondary(ordered.data(), kStripCount);
    primary->EndRenderPass();
    primary->Barrier(ResourceBarrier::CreateTextureBarrier(target, ResourceState::RenderTarget, ResourceState::CopySource));
    primary->CopyTextureToBuffer(target, readback, kWidth, kHeight);
    primary->End();
    device->ExecuteCommandLists({primary.get()});
    device->RetireSecondaryCommandLists(ordered.data(), kStripCount);
    device->WaitForIdle();
    const auto* pixels = static_cast<const uint8_t*>(device->MapBuffer(readback));
    ASSERT_NE(pixels, nullptr);
    for (uint32_t pixel = 0; pixel < kWidth * kHeight; ++pixel)
    {
        const uint32_t strip = pixel % kWidth / kStripWidth;
        for (uint32_t channel = 0; channel < 4; ++channel)
            ASSERT_EQ(pixels[4 * pixel + channel], channel == strip || channel == 3 ? 255 : 0) << "pixel " << pixel;
    }
    device->UnmapBuffer(readback);
    device->DestroyBuffer(indexBuffer);
    device->DestroyBuffer(readback);
    device->DestroyTexture(target);
    if (depth.IsValid())
        device->DestroyTexture(depth);
    device->DestroyPipeline(pipeline);
    const auto validation = device->GetValidationStats();
    for (const auto& entry : validation.Vuids)
        EXPECT_FALSE(entry.IsError) << entry.FirstMessage;
    EXPECT_EQ(validation.ErrorCount, 0u);
}

TEST(ConcurrentSecondaryDraws, EveryWorkerStripSurvivesPrimarySubmission)
{
    ExpectWorkerStrips(false);
}

TEST(ConcurrentSecondaryDraws, WorkersInheritCombinedDepthStencilAttachment)
{
    ExpectWorkerStrips(true);
}
} // namespace
} // namespace GameEngine::Rendering
#endif
