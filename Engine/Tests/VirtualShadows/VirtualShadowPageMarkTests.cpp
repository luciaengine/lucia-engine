#include "Engine/Rendering/VirtualShadows/VirtualShadowLookup.h"
#include "Engine/Rendering/VirtualShadows/VirtualShadowRequestReuse.h"

#include "Engine/Rendering/VirtualShadows/VirtualShadowPageMark.h"

#include "Mathematics/MatrixOps.h"

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include "TestDeviceHelper.h"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <vector>

using namespace GameEngine::Rendering;
using GameEngine::Engine::Renderer::VirtualShadowMarkParamsGPU;
using GameEngine::Engine::Renderer::VirtualShadowMarkProjectionGPU;

namespace
{

class VirtualShadowPageMarkTest : public ::testing::Test
{
  protected:
    void TearDown() override
    {
        if (!m_Device)
            return;
        m_Device->WaitForIdle();
        if (m_Set.IsValid())
            m_Device->DestroyDescriptorSet(m_Set);
        if (m_LookupSet.IsValid())
            m_Device->DestroyDescriptorSet(m_LookupSet);
        if (m_LookupDepth.IsValid())
            m_Device->DestroyTexture(m_LookupDepth);
        if (m_Depth.IsValid())
            m_Device->DestroyTexture(m_Depth);
        if (m_Sampler.IsValid())
            m_Device->DestroySampler(m_Sampler);
        if (m_ComparisonSampler.IsValid())
            m_Device->DestroySampler(m_ComparisonSampler);
        for (BufferHandle buffer : m_Buffers)
            m_Device->DestroyBuffer(buffer);
    }

    BufferHandle MakeBuffer(size_t bytes, BufferUsage usage, BufferMemoryUsage memory)
    {
        BufferDesc desc{};
        desc.size = bytes;
        desc.usage = static_cast<uint32_t>(usage);
        desc.memoryUsage = memory;
        desc.debugName = "VirtualShadowPageMarkTest.Buffer";
        const BufferHandle buffer = m_Device->CreateBuffer(desc);
        EXPECT_TRUE(buffer.IsValid());
        if (buffer.IsValid())
            m_Buffers.push_back(buffer);
        return buffer;
    }

    void Upload(BufferHandle buffer, const void* bytes, size_t size)
    {
        void* mapped = m_Device->MapBuffer(buffer);
        ASSERT_NE(mapped, nullptr);
        std::memcpy(mapped, bytes, size);
        m_Device->UnmapBuffer(buffer);
    }

    std::unique_ptr<IDevice> m_Device;
    DescriptorSetHandle m_Set{};
    TextureHandle m_Depth{};
    TextureHandle m_LookupDepth{};
    DescriptorSetHandle m_LookupSet{};
    SamplerHandle m_Sampler{};
    SamplerHandle m_ComparisonSampler{};
    std::vector<BufferHandle> m_Buffers;
};

TEST_F(VirtualShadowPageMarkTest, MarksSunPageEdgesSpotMipsAndBothPointFaces)
{
    m_Device = CreateVulkanDeviceFast();
    if (!m_Device)
        GTEST_SKIP() << "No graphics device available";
    RecordProperty("graphics_api", static_cast<int>(m_Device->GetAPI()));

    ShaderPackage pkg{};
    std::string error;
    ASSERT_TRUE(LoadShaderPkg("Shaders/virtual_shadow_mark.shaderpkg", m_Device->PreferredShaderSource(), pkg, &error))
        << error;
    auto shader = pkg.stageBytes.find("cs");
    ASSERT_NE(shader, pkg.stageBytes.end());

    constexpr std::array types{DescriptorType::CombinedImageSampler, DescriptorType::StorageBuffer,
                               DescriptorType::StorageBuffer, DescriptorType::UniformBuffer};
    DescriptorSetLayoutDesc layout{};
    for (uint32_t binding = 0; binding < types.size(); ++binding)
    {
        DescriptorBinding descriptor{};
        descriptor.binding = binding;
        descriptor.type = types[binding];
        descriptor.count = 1;
        descriptor.shaderStages = kShaderStageCompute;
        layout.bindings.push_back(descriptor);
    }
    ComputePipelineDesc pipelineDesc{};
    pipelineDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(shader->second));
    pipelineDesc.DescriptorSetLayouts.push_back(m_Device->InternDescriptorSetLayout(layout));
    pipelineDesc.DebugName = "VirtualShadowPageMarkTest";
    const auto pipeline = m_Device->GetOrCreateComputePipeline(m_Device->InternComputePipeline(pipelineDesc));
    ASSERT_TRUE(pipeline.IsValid());

    constexpr uint32_t kWidth = 512;
    constexpr uint32_t kHeight = 513;
    constexpr uint32_t kTextureExtent = kHeight + 16;
    constexpr uint32_t kViewportX = 9;
    constexpr uint32_t kViewportY = 5;
    std::vector<float> depth(kTextureExtent * kTextureExtent, 0.0f);
    depth[(kViewportY + 256) * kTextureExtent + kViewportX + 255] = 0.5f;
    depth[0] = 1.0f; // Outside the viewport, even though it has non-sky depth.
    const size_t depthBytes = depth.size() * sizeof(float);

    // Pack 16 fine pages, four intermediate pages and one coarsest page
    // per projection, deliberately sharing destination words across groups.
    constexpr uint32_t kProjections = 7;
    constexpr uint32_t kFirstPage = 23;
    constexpr uint32_t kPagesPerProjection = 21;
    constexpr uint32_t kWords = (kFirstPage + kProjections * kPagesPerProjection + 31) / 32;
    std::array<VirtualShadowMarkProjectionGPU, kProjections> projections{};
    for (uint32_t i = 0; i < kProjections; ++i)
    {
        auto& p = projections[i];
        p.ViewClipToLightClip.Data()[0] = p.ViewClipToLightClip.Data()[5] = 1.0f;
        p.ViewClipToLightClip.Data()[10] = p.ViewClipToLightClip.Data()[15] = 1.0f;
        p.FirstPage = kFirstPage + i * kPagesPerProjection;
        p.PagesPerAxis = 4;
        p.LastMip = 2;
    }
    projections[0].LastMip = 0;
    projections[0].ViewClipToLightClip.Data()[13] = 0.5f;
    projections[2].ViewClipToLightClip.Data()[12] = 1.0f;
    projections[3].ViewClipToLightClip.Data()[12] = -1.0f;
    projections[2].FilterRadiusUV = projections[3].FilterRadiusUV = 1.5f / 1024.0f;
    projections[4].ViewClipToLightClip.Data()[12] = 4.0f;
    projections[5].ViewClipToLightClip.Data()[0] = 4.0f;
    // This light-space X depends on receiver depth. The receiver compute
    // witness supplies analytic helper-lane gradients for mip selection.
    projections[6].ViewClipToLightClip.Data()[8] = 2.0f;
    projections[6].ViewClipToLightClip.Data()[12] = -1.02f;
    projections[6].NormalBiasClipBounds[0] = 0.04472136f;
    projections[6].NormalBiasClipBounds[1] = projections[6].NormalBiasClipBounds[2] = 0.02f;
    const VirtualShadowMarkParamsGPU params{kWidth, kHeight, kProjections, kWords, kViewportX, kViewportY, 0u, 0.0f, {0.0f, 0.0f, 0.0f, 1.0f}, {}};

    TextureDesc td{};
    td.width = td.height = kTextureExtent;
    td.depth = td.mipLevels = td.sampleCount = td.arrayLayers = 1;
    // The upload API copies the color aspect. The sampled float values are
    // identical to what the shader reads from resolved view depth.
    td.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "VirtualShadowPageMarkTest.Depth";
    m_Depth = m_Device->CreateTexture(td);
    m_Sampler = m_Device->CreateSampler(SamplerDesc::PointClamp("VirtualShadowPageMarkTest"));
    ASSERT_TRUE(m_Depth.IsValid());
    ASSERT_TRUE(m_Sampler.IsValid());

    using Words = std::array<uint32_t, kWords>;
    const auto upload = MakeBuffer(depthBytes, BufferUsage::TransferSrc, BufferMemoryUsage::Upload);
    const auto projectionBuffer = MakeBuffer(sizeof(projections), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const auto paramsBuffer = MakeBuffer(sizeof(params), BufferUsage::Uniform, BufferMemoryUsage::Upload);
    const auto requests = MakeBuffer(sizeof(Words), BufferUsage::Storage | BufferUsage::TransferDst,
                                     BufferMemoryUsage::Readback);
    ASSERT_TRUE(upload.IsValid() && projectionBuffer.IsValid() && paramsBuffer.IsValid() && requests.IsValid());
    ASSERT_NO_FATAL_FAILURE(Upload(upload, depth.data(), depthBytes));
    ASSERT_NO_FATAL_FAILURE(Upload(projectionBuffer, projections.data(), sizeof(projections)));
    ASSERT_NO_FATAL_FAILURE(Upload(paramsBuffer, &params, sizeof(params)));

    DescriptorSetDesc ds{};
    ds.layout = layout;
    m_Set = m_Device->CreateDescriptorSet(ds);
    ASSERT_TRUE(m_Set.IsValid());
    m_Device->UpdateCombinedImageSamplerBinding(m_Set, 0, m_Depth, m_Sampler);
    m_Device->UpdateStorageBufferBinding(m_Set, 1, projectionBuffer, 0, sizeof(projections));
    m_Device->UpdateStorageBufferBinding(m_Set, 2, requests, 0, sizeof(Words));
    DescriptorSetUpdate uniform{};
    uniform.binding = 3;
    uniform.type = DescriptorType::UniformBuffer;
    uniform.buffers = {paramsBuffer};
    uniform.bufferOffsets = {0};
    uniform.bufferRanges = {sizeof(params)};
    m_Device->UpdateDescriptorSet(m_Set, uniform);

    auto commands = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(commands, nullptr);
    commands->Begin();
    commands->CopyBufferToTextureSubresource(upload, m_Depth, 0, 0, kTextureExtent, kTextureExtent);
    commands->Barrier(ResourceBarrier::CreateTextureBarrier(m_Depth, ResourceState::CopyDest,
                                                            ResourceState::ShaderResource));
    commands->FillBuffer(requests, 0, sizeof(Words), 0);
    commands->Barrier(ResourceBarrier::CreateBufferBarrier(requests, ResourceState::CopyDest,
                                                           ResourceState::UnorderedAccess));
    commands->SetPipeline(pipeline);
    commands->BindDescriptorSet(0, m_Set, pipeline);
    commands->Dispatch((kWidth + 7) / 8, (kHeight + 7) / 8, kProjections);
    commands->End();
    m_Device->ExecuteCommandLists({commands.get()});
    m_Device->WaitForIdle();

    Words actual{};
    void* mapped = m_Device->MapBuffer(requests);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(actual.data(), mapped, sizeof(actual));
    m_Device->UnmapBuffer(requests);

    constexpr uint32_t kCoarsest = 1u << 20;
    constexpr uint32_t kParents = (1u << 16) | (1u << 17) | (1u << 18) | (1u << 19) | kCoarsest;
    constexpr std::array<uint32_t, kProjections> projectionMasks{
        (1u << 1) | (1u << 2) | (1u << 5) | (1u << 6),
        (1u << 5) | (1u << 6) | (1u << 9) | (1u << 10) | kParents,
        (1u << 7) | (1u << 11) | (1u << 17) | (1u << 19) | kCoarsest,
        (1u << 4) | (1u << 8) | (1u << 16) | (1u << 18) | kCoarsest,
        0u,
        (1u << 5) | (1u << 9) | (1u << 16) | (1u << 18) | kCoarsest,
        (1u << 5) | (1u << 6) | (1u << 9) | (1u << 10) | kParents,
    };
    Words expected{};
    for (uint32_t i = 0; i < kProjections; ++i)
    {
        for (uint32_t page = 0; page < kPagesPerProjection; ++page)
        {
            if ((projectionMasks[i] & (1u << page)) == 0)
                continue;
            const uint32_t address = projections[i].FirstPage + page;
            expected[address / 32] |= 1u << (address % 32);
        }
    }
    EXPECT_EQ(actual, expected);

    // Construct the physical lookup only from the marker's actual request
    // bits, then run the production mip and bilinear lookup on the GPU.
    using namespace GameEngine::Engine::Renderer;
    std::array<uint32_t, kProjections * kPagesPerProjection + kFirstPage> assignments;
    assignments.fill(0xffffffffu);
    for (uint32_t address = 0; address < assignments.size(); ++address)
        if ((actual[address / 32] & (1u << (address % 32))) != 0)
            assignments[address] = 0;
    struct Metadata
    {
        VirtualShadowLookupHeaderGPU Header{};
        VirtualShadowLookupProjectionGPU Projection{};
    } metadata;
    metadata.Projection.RelativeToLightClip = projections[6].ViewClipToLightClip;
    metadata.Projection.FirstPage = projections[6].FirstPage;
    metadata.Projection.PagesPerAxis = 4;
    metadata.Projection.LastMip = 2;
    const auto table = MakeBuffer(sizeof(assignments), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const auto lookupMetadata = MakeBuffer(sizeof(metadata), BufferUsage::Storage, BufferMemoryUsage::Upload);
    constexpr std::array resultExpected{1.0f, 0.0f, 0.0f};
    const auto result = MakeBuffer(sizeof(resultExpected), BufferUsage::Storage, BufferMemoryUsage::Readback);
    ASSERT_TRUE(table.IsValid() && lookupMetadata.IsValid() && result.IsValid());
    ASSERT_NO_FATAL_FAILURE(Upload(table, assignments.data(), sizeof(assignments)));
    ASSERT_NO_FATAL_FAILURE(Upload(lookupMetadata, &metadata, sizeof(metadata)));
    TextureDesc lookupDepth = td;
    lookupDepth.width = lookupDepth.height = 128;
    lookupDepth.arrayLayers = 2;
    lookupDepth.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    lookupDepth.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::DepthStencil);
    lookupDepth.debugName = "VirtualShadowPageMarkTest.LookupDepth";
    m_LookupDepth = m_Device->CreateTexture(lookupDepth);
    ASSERT_TRUE(m_LookupDepth.IsValid());
    m_ComparisonSampler = m_Device->CreateSampler(SamplerDesc::ShadowComparePCF("VirtualShadowPageMarkTest.Compare"));
    ASSERT_TRUE(m_ComparisonSampler.IsValid());
    ShaderPackage lookupPackage{};
    ASSERT_TRUE(LoadShaderPkg("Shaders/virtual_shadow_receiver_test.shaderpkg", m_Device->PreferredShaderSource(), lookupPackage, &error)) << error;
    const auto lookupShader = lookupPackage.stageBytes.find("cs");
    ASSERT_NE(lookupShader, lookupPackage.stageBytes.end());
    // The atlas is a separate image at b0 and b61; b142 and b141 are the point and compare samplers
    // (frame_samplers.glsl).
    constexpr std::array lookupTypes{DescriptorType::Texture,       DescriptorType::StorageBuffer,
                                     DescriptorType::StorageBuffer, DescriptorType::StorageBuffer,
                                     DescriptorType::Texture,       DescriptorType::Sampler,
                                     DescriptorType::Sampler};
    constexpr std::array lookupBindings{0u, 1u, 2u, 60u, 61u, 142u, 141u};
    DescriptorSetLayoutDesc lookupLayout{};
    for (size_t index = 0; index < lookupTypes.size(); ++index)
    {
        DescriptorBinding descriptor{};
        descriptor.binding = lookupBindings[index];
        descriptor.type = lookupTypes[index];
        descriptor.count = 1;
        descriptor.shaderStages = kShaderStageCompute;
        lookupLayout.bindings.push_back(descriptor);
    }
    ComputePipelineDesc lookupPipelineDesc{};
    lookupPipelineDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(lookupShader->second);
    lookupPipelineDesc.DescriptorSetLayouts.push_back(m_Device->InternDescriptorSetLayout(lookupLayout));
    lookupPipelineDesc.DebugName = "VirtualShadowPageMarkTest.Receiver";
    const auto lookupPipeline = m_Device->GetOrCreateComputePipeline(m_Device->InternComputePipeline(lookupPipelineDesc));
    ASSERT_TRUE(lookupPipeline.IsValid());
    DescriptorSetDesc lookupSet{};
    lookupSet.layout = lookupLayout;
    m_LookupSet = m_Device->CreateDescriptorSet(lookupSet);
    ASSERT_TRUE(m_LookupSet.IsValid());
    m_Device->UpdateImageBinding(m_LookupSet, 0, m_LookupDepth);
    m_Device->UpdateSamplerBinding(m_LookupSet, 142, m_Sampler);
    m_Device->UpdateImageBinding(m_LookupSet, 61, m_LookupDepth);
    m_Device->UpdateSamplerBinding(m_LookupSet, 141, m_ComparisonSampler);
    m_Device->UpdateStorageBufferBinding(m_LookupSet, 1, table, 0, sizeof(assignments));
    m_Device->UpdateStorageBufferBinding(m_LookupSet, 2, result, 0, sizeof(resultExpected));
    m_Device->UpdateStorageBufferBinding(m_LookupSet, 60, lookupMetadata, 0, sizeof(metadata));
    commands = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(commands, nullptr);
    commands->Begin();
    // Populate real depth attachments. The generic buffer upload copies a
    // color aspect; depth clears also exercise the production compare sampler.
    commands->Barrier(ResourceBarrier::CreateTextureBarrier(m_LookupDepth, ResourceState::Undefined,
                                                            ResourceState::DepthWrite, 0, 1, 0, 2));
    for (uint32_t layer = 0; layer < 2; ++layer)
    {
        RenderPassDesc pass{};
        pass.depthTarget = m_LookupDepth;
        pass.clearDepthValue = 0.75f;
        pass.useDepthView = true;
        pass.depthViewDesc.aspect = TextureAspect::Depth;
        pass.depthViewDesc.baseLayer = layer;
        pass.depthViewDesc.layerCount = 1;
        pass.depthViewDesc.levelCount = 1;
        commands->BeginRenderPass(pass);
        commands->EndRenderPass();
    }
    // A sampled depth image is read in the depth read-only layout (DepthSampled).
    commands->Barrier(ResourceBarrier::CreateTextureBarrier(m_LookupDepth, ResourceState::DepthWrite,
                                                            ResourceState::DepthSampled, 0, 1, 0, 2));
    commands->SetPipeline(lookupPipeline);
    commands->BindDescriptorSet(0, m_LookupSet, lookupPipeline);
    commands->Dispatch(1, 1, 1);
    commands->End();
    m_Device->ExecuteCommandLists({commands.get()});
    m_Device->WaitForIdle();
    std::array<float, resultExpected.size()> resultActual{};
    mapped = m_Device->MapBuffer(result);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(resultActual.data(), mapped, sizeof(resultActual));
    m_Device->UnmapBuffer(result);
    RecordProperty("receiver_mip", static_cast<int>(resultActual[0]));
    EXPECT_EQ(resultActual, resultExpected);

    // Exercise union retention with the production GPU marker. These are
    // prescribed raster-domain inputs, not a rasterizer or TAA resolve test.
    using GameEngine::Engine::Renderer::Pipeline::Nodes::VirtualShadowRequestReuse;
    using Phase = std::array<VirtualShadowMarkProjectionGPU, kProjections>;
    std::array<Phase, 3> phases{projections, projections, projections};
    const std::array<float, 3> phaseDepth{0.5f, 0.25f, 0.75f};
    for (uint32_t phase = 0; phase < phases.size(); ++phase)
        for (auto& projection : phases[phase])
            for (uint32_t axis = 0; axis < 4; ++axis)
                projection.ViewClipToLightClip.Data()[12 + axis] +=
                    (static_cast<float>(phase) * 0.5f / kWidth) * projection.ViewClipToLightClip.Data()[axis];
    const auto runMarker = [&](uint32_t phase, bool clear, BufferHandle target)
    {
        depth[(kViewportY + 256) * kTextureExtent + kViewportX + 255] = phaseDepth[phase];
        ASSERT_NO_FATAL_FAILURE(Upload(upload, depth.data(), depthBytes));
        ASSERT_NO_FATAL_FAILURE(Upload(projectionBuffer, phases[phase].data(), sizeof(projections)));
        m_Device->UpdateStorageBufferBinding(m_Set, 2, target, 0, sizeof(Words));
        auto mark = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
        ASSERT_NE(mark, nullptr);
        mark->Begin();
        mark->Barrier(ResourceBarrier::CreateTextureBarrier(m_Depth, ResourceState::ShaderResource, ResourceState::CopyDest));
        mark->CopyBufferToTextureSubresource(upload, m_Depth, 0, 0, kTextureExtent, kTextureExtent);
        mark->Barrier(ResourceBarrier::CreateTextureBarrier(m_Depth, ResourceState::CopyDest, ResourceState::ShaderResource));
        if (clear)
        {
            mark->Barrier(ResourceBarrier::CreateBufferBarrier(target, ResourceState::UnorderedAccess, ResourceState::CopyDest));
            mark->FillBuffer(target, 0, sizeof(Words), 0);
            mark->Barrier(ResourceBarrier::CreateBufferBarrier(target, ResourceState::CopyDest, ResourceState::UnorderedAccess));
        }
        else
            mark->Barrier(ResourceBarrier::CreateBufferBarrier(target, ResourceState::UnorderedAccess, ResourceState::UnorderedAccess));
        mark->SetPipeline(pipeline);
        mark->BindDescriptorSet(0, m_Set, pipeline);
        mark->Dispatch((kWidth + 7) / 8, (kHeight + 7) / 8, kProjections);
        mark->End();
        m_Device->ExecuteCommandLists({mark.get()});
        m_Device->WaitForIdle();
        ASSERT_EQ(m_Device->GetDeviceHealth(), DeviceHealth::Healthy);
    };
    const auto readWords = [&](BufferHandle target)
    {
        Words value{};
        void* data = m_Device->MapBuffer(target);
        EXPECT_NE(data, nullptr);
        if (data)
        {
            std::memcpy(value.data(), data, sizeof(value));
            m_Device->UnmapBuffer(target);
        }
        return value;
    };
    std::array<Words, 3> fresh{};
    // One reference buffer is sufficient: each dispatch completes before its
    // descriptor or upload memory changes, and every reference clears it.
    const auto referenceBuffer = MakeBuffer(sizeof(Words), BufferUsage::Storage | BufferUsage::TransferDst, BufferMemoryUsage::Readback);
    ASSERT_TRUE(referenceBuffer.IsValid());
    for (uint32_t phase = 0; phase < phases.size(); ++phase)
    {
        ASSERT_NO_FATAL_FAILURE(runMarker(phase, true, referenceBuffer));
        fresh[phase] = readWords(referenceBuffer);
    }
    for (uint32_t phase = 0; phase < fresh.size(); ++phase)
    {
        bool hasExclusiveBit = false;
        for (uint32_t word = 0; word < kWords; ++word)
            hasExclusiveBit |= (fresh[phase][word] & ~fresh[(phase + 1) % fresh.size()][word]) != 0;
        EXPECT_TRUE(hasExclusiveBit) << "phase witness must change actual requested pages: " << phase;
    }
    VirtualShadowRequestReuse cache;
    ElisionInputBlob domain;
    domain.Append(uint64_t{1});
    constexpr std::array<uint32_t, 8> sequence{0, 1, 0, 1, 0, 1, 2, 0};
    uint32_t dispatches = 0;
    for (uint64_t frame = 0; frame < sequence.size(); ++frame)
    {
        const uint32_t phase = sequence[frame];
        ElisionInputBlob key;
        key.AppendBytes(phases[phase].data(), sizeof(projections));
        key.Append(phaseDepth[phase]);
        key.Append(params);
        const bool reuse = cache.CanReuse(frame, domain, key, requests.id, false, true);
        EXPECT_EQ(reuse, frame == 5 || frame == 7);
        if (!reuse)
        {
            const auto write = cache.PrepareWrite();
            ASSERT_NO_FATAL_FAILURE(runMarker(phase, write.Clear, requests));
            ASSERT_TRUE(cache.MarkSubmitted(write.Ticket, key, requests.id));
            ++dispatches;
        }
        const auto retained = readWords(requests);
        for (uint32_t word = 0; word < kWords; ++word)
            EXPECT_EQ(retained[word] & fresh[phase][word], fresh[phase][word]);
    }
    Words unionExpected{};
    for (uint32_t word = 0; word < kWords; ++word)
        unionExpected[word] = fresh[0][word] | fresh[1][word] | fresh[2][word];
    EXPECT_EQ(readWords(requests), unionExpected);
    EXPECT_EQ(dispatches, 6u);
    RecordProperty("phase_union_dispatches", dispatches);

}

TEST_F(VirtualShadowPageMarkTest, SkipsDirectionalPagesBeyondMaxShadowDistance)
{
    m_Device = CreateVulkanDeviceFast();
    if (!m_Device)
        GTEST_SKIP() << "No graphics device available";

    ShaderPackage pkg{};
    std::string error;
    ASSERT_TRUE(LoadShaderPkg("Shaders/virtual_shadow_mark.shaderpkg", m_Device->PreferredShaderSource(), pkg, &error))
        << error;
    auto shader = pkg.stageBytes.find("cs");
    ASSERT_NE(shader, pkg.stageBytes.end());

    constexpr std::array types{DescriptorType::CombinedImageSampler, DescriptorType::StorageBuffer,
                               DescriptorType::StorageBuffer, DescriptorType::UniformBuffer};
    DescriptorSetLayoutDesc layout{};
    for (uint32_t binding = 0; binding < types.size(); ++binding)
    {
        DescriptorBinding descriptor{};
        descriptor.binding = binding;
        descriptor.type = types[binding];
        descriptor.count = 1;
        descriptor.shaderStages = kShaderStageCompute;
        layout.bindings.push_back(descriptor);
    }
    ComputePipelineDesc pipelineDesc{};
    pipelineDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(shader->second));
    pipelineDesc.DescriptorSetLayouts.push_back(m_Device->InternDescriptorSetLayout(layout));
    pipelineDesc.DebugName = "VirtualShadowPageMarkDistanceTest";
    const auto pipeline = m_Device->GetOrCreateComputePipeline(m_Device->InternComputePipeline(pipelineDesc));
    ASSERT_TRUE(pipeline.IsValid());

    constexpr uint32_t kWidth = 16;
    constexpr uint32_t kHeight = 16;
    constexpr uint32_t kProjections = 2;
    constexpr uint32_t kPagesPerProjection = 16;
    constexpr uint32_t kWords = 1;

    // Reverse-Z perspective near=10, far=500 -> depth 0.5 is ~19.6m (in), depth 0.05 is ~144.9m (out of 50m).
    const auto proj = GameEngine::Mathematics::Matrix4x4::PerspectiveReverseZ(1.5707963f, 1.0f, 10.0f, 500.0f);
    const auto invProj = GameEngine::Mathematics::Inverse(proj);
    std::vector<float> depth(kWidth * kHeight, 0.0f);
    depth[2 * kWidth + 2] = 0.5f;   // maps to page (0, 0) -> bit 0
    depth[13 * kWidth + 13] = 0.05f; // maps to page (3, 3) -> bit 15
    const size_t depthBytes = depth.size() * sizeof(float);

    std::array<VirtualShadowMarkProjectionGPU, kProjections> projections{};
    for (uint32_t i = 0; i < kProjections; ++i)
    {
        auto& p = projections[i];
        p.ViewClipToLightClip.Data()[0] = p.ViewClipToLightClip.Data()[5] = 1.0f;
        p.ViewClipToLightClip.Data()[10] = p.ViewClipToLightClip.Data()[15] = 1.0f;
        p.FirstPage = i * kPagesPerProjection;
        p.PagesPerAxis = 4;
        p.LastMip = 0;
    }
    const VirtualShadowMarkParamsGPU params{
        kWidth,
        kHeight,
        kProjections,
        kWords,
        0u,
        0u,
        1u,
        50.0f,
        {invProj[0][3], invProj[1][3], invProj[2][3], invProj[3][3]},
        {invProj[0][2], invProj[1][2], invProj[2][2], invProj[3][2]},
    };

    TextureDesc td{};
    td.width = td.height = kWidth;
    td.depth = td.mipLevels = td.sampleCount = td.arrayLayers = 1;
    td.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "VirtualShadowPageMarkDistanceTest.Depth";
    m_Depth = m_Device->CreateTexture(td);
    m_Sampler = m_Device->CreateSampler(SamplerDesc::PointClamp("VirtualShadowPageMarkDistanceTest"));
    ASSERT_TRUE(m_Depth.IsValid() && m_Sampler.IsValid());

    const auto upload = MakeBuffer(depthBytes, BufferUsage::TransferSrc, BufferMemoryUsage::Upload);
    const auto projectionBuffer = MakeBuffer(sizeof(projections), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const auto paramsBuffer = MakeBuffer(sizeof(params), BufferUsage::Uniform, BufferMemoryUsage::Upload);
    const auto requests =
        MakeBuffer(sizeof(uint32_t), BufferUsage::Storage | BufferUsage::TransferDst, BufferMemoryUsage::Readback);
    ASSERT_TRUE(upload.IsValid() && projectionBuffer.IsValid() && paramsBuffer.IsValid() && requests.IsValid());
    ASSERT_NO_FATAL_FAILURE(Upload(upload, depth.data(), depthBytes));
    ASSERT_NO_FATAL_FAILURE(Upload(projectionBuffer, projections.data(), sizeof(projections)));
    ASSERT_NO_FATAL_FAILURE(Upload(paramsBuffer, &params, sizeof(params)));

    DescriptorSetDesc ds{};
    ds.layout = layout;
    m_Set = m_Device->CreateDescriptorSet(ds);
    ASSERT_TRUE(m_Set.IsValid());
    m_Device->UpdateCombinedImageSamplerBinding(m_Set, 0, m_Depth, m_Sampler);
    m_Device->UpdateStorageBufferBinding(m_Set, 1, projectionBuffer, 0, sizeof(projections));
    m_Device->UpdateStorageBufferBinding(m_Set, 2, requests, 0, sizeof(uint32_t));
    DescriptorSetUpdate uniform{};
    uniform.binding = 3;
    uniform.type = DescriptorType::UniformBuffer;
    uniform.buffers = {paramsBuffer};
    uniform.bufferOffsets = {0};
    uniform.bufferRanges = {sizeof(params)};
    m_Device->UpdateDescriptorSet(m_Set, uniform);

    auto commands = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(commands, nullptr);
    commands->Begin();
    commands->CopyBufferToTextureSubresource(upload, m_Depth, 0, 0, kWidth, kHeight);
    commands->Barrier(ResourceBarrier::CreateTextureBarrier(m_Depth, ResourceState::CopyDest,
                                                            ResourceState::ShaderResource));
    commands->FillBuffer(requests, 0, sizeof(uint32_t), 0);
    commands->Barrier(ResourceBarrier::CreateBufferBarrier(requests, ResourceState::CopyDest,
                                                           ResourceState::UnorderedAccess));
    commands->SetPipeline(pipeline);
    commands->BindDescriptorSet(0, m_Set, pipeline);
    commands->Dispatch((kWidth + 7) / 8, (kHeight + 7) / 8, kProjections);
    commands->End();
    m_Device->ExecuteCommandLists({commands.get()});
    m_Device->WaitForIdle();

    uint32_t word = 0;
    void* mapped = m_Device->MapBuffer(requests);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(&word, mapped, sizeof(word));
    m_Device->UnmapBuffer(requests);

    // Projection 0 (directional): bit 0 (19.6m) set, bit 15 (144.9m > 50m) skipped.
    // Projection 1 (local): both bits 16 and 31 set (directional distance cutoff does not apply).
    const uint32_t expected = (1u << 0) | (1u << 16) | (1u << 31);
    EXPECT_EQ(word, expected);
}

TEST_F(VirtualShadowPageMarkTest, SinglePassDirectionalCollapsesWorkgroupsAndMatchesPerProjection)
{
    m_Device = CreateVulkanDeviceFast();
    if (!m_Device)
        GTEST_SKIP() << "No graphics device available";
    RecordProperty("graphics_api", static_cast<int>(m_Device->GetAPI()));

    ShaderPackage pkg{};
    std::string error;
    ASSERT_TRUE(LoadShaderPkg("Shaders/virtual_shadow_mark.shaderpkg", m_Device->PreferredShaderSource(), pkg, &error))
        << error;
    auto shader = pkg.stageBytes.find("cs");
    ASSERT_NE(shader, pkg.stageBytes.end());

    constexpr std::array types{DescriptorType::CombinedImageSampler, DescriptorType::StorageBuffer,
                               DescriptorType::StorageBuffer, DescriptorType::UniformBuffer};
    DescriptorSetLayoutDesc layout{};
    for (uint32_t binding = 0; binding < types.size(); ++binding)
    {
        DescriptorBinding descriptor{};
        descriptor.binding = binding;
        descriptor.type = types[binding];
        descriptor.count = 1;
        descriptor.shaderStages = kShaderStageCompute;
        layout.bindings.push_back(descriptor);
    }
    ComputePipelineDesc pipelineDesc{};
    pipelineDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(shader->second));
    pipelineDesc.DescriptorSetLayouts.push_back(m_Device->InternDescriptorSetLayout(layout));
    pipelineDesc.DebugName = "VirtualShadowPageMarkSinglePassTest";
    const auto pipeline = m_Device->GetOrCreateComputePipeline(m_Device->InternComputePipeline(pipelineDesc));
    ASSERT_TRUE(pipeline.IsValid());

    constexpr uint32_t kWidth = 16;
    constexpr uint32_t kHeight = 16;
    constexpr uint32_t kDirectional = 4;
    constexpr uint32_t kLocal = 2;
    constexpr uint32_t kProjections = kDirectional + kLocal;
    constexpr uint32_t kFirstPage = 19;
    constexpr uint32_t kPagesPerProjection = 21;
    constexpr uint32_t kWords = (kFirstPage + kProjections * kPagesPerProjection + 31) / 32;

    const auto proj = GameEngine::Mathematics::Matrix4x4::PerspectiveReverseZ(1.5707963f, 1.0f, 10.0f, 500.0f);
    const auto invProj = GameEngine::Mathematics::Inverse(proj);
    std::vector<float> depth(kWidth * kHeight, 0.0f);
    depth[2 * kWidth + 2] = 0.5f;   // ~19.6m (within 50m directional range): page (0,0) + parents
    depth[13 * kWidth + 13] = 0.05f; // ~144.9m (> 50m directional range): page (3,3) + parents
    const size_t depthBytes = depth.size() * sizeof(float);

    std::array<VirtualShadowMarkProjectionGPU, kProjections> projections{};
    for (uint32_t i = 0; i < kProjections; ++i)
    {
        auto& p = projections[i];
        p.ViewClipToLightClip.Data()[0] = p.ViewClipToLightClip.Data()[5] = 1.0f;
        p.ViewClipToLightClip.Data()[10] = p.ViewClipToLightClip.Data()[15] = 1.0f;
        p.FirstPage = kFirstPage + i * kPagesPerProjection;
        p.PagesPerAxis = 4;
        p.LastMip = 2;
    }
    const VirtualShadowMarkParamsGPU params{
        kWidth,
        kHeight,
        kProjections,
        kWords,
        0u,
        0u,
        kDirectional,
        50.0f,
        {invProj[0][3], invProj[1][3], invProj[2][3], invProj[3][3]},
        {invProj[0][2], invProj[1][2], invProj[2][2], invProj[3][2]},
    };

    TextureDesc td{};
    td.width = td.height = kWidth;
    td.depth = td.mipLevels = td.sampleCount = td.arrayLayers = 1;
    td.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "VirtualShadowPageMarkSinglePassTest.Depth";
    m_Depth = m_Device->CreateTexture(td);
    m_Sampler = m_Device->CreateSampler(SamplerDesc::PointClamp("VirtualShadowPageMarkSinglePassTest"));
    ASSERT_TRUE(m_Depth.IsValid() && m_Sampler.IsValid());

    using Words = std::array<uint32_t, kWords>;
    const auto upload = MakeBuffer(depthBytes, BufferUsage::TransferSrc, BufferMemoryUsage::Upload);
    const auto projectionBuffer = MakeBuffer(sizeof(projections), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const auto paramsBuffer = MakeBuffer(sizeof(params), BufferUsage::Uniform, BufferMemoryUsage::Upload);
    const auto requests =
        MakeBuffer(sizeof(Words), BufferUsage::Storage | BufferUsage::TransferDst, BufferMemoryUsage::Readback);
    ASSERT_TRUE(upload.IsValid() && projectionBuffer.IsValid() && paramsBuffer.IsValid() && requests.IsValid());
    ASSERT_NO_FATAL_FAILURE(Upload(upload, depth.data(), depthBytes));
    ASSERT_NO_FATAL_FAILURE(Upload(projectionBuffer, projections.data(), sizeof(projections)));
    ASSERT_NO_FATAL_FAILURE(Upload(paramsBuffer, &params, sizeof(params)));

    DescriptorSetDesc ds{};
    ds.layout = layout;
    m_Set = m_Device->CreateDescriptorSet(ds);
    ASSERT_TRUE(m_Set.IsValid());
    m_Device->UpdateCombinedImageSamplerBinding(m_Set, 0, m_Depth, m_Sampler);
    m_Device->UpdateStorageBufferBinding(m_Set, 1, projectionBuffer, 0, sizeof(projections));
    m_Device->UpdateStorageBufferBinding(m_Set, 2, requests, 0, sizeof(Words));
    DescriptorSetUpdate uniform{};
    uniform.binding = 3;
    uniform.type = DescriptorType::UniformBuffer;
    uniform.buffers = {paramsBuffer};
    uniform.bufferOffsets = {0};
    uniform.bufferRanges = {sizeof(params)};
    m_Device->UpdateDescriptorSet(m_Set, uniform);

    auto commands = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(commands, nullptr);
    commands->Begin();
    commands->CopyBufferToTextureSubresource(upload, m_Depth, 0, 0, kWidth, kHeight);
    commands->Barrier(ResourceBarrier::CreateTextureBarrier(m_Depth, ResourceState::CopyDest,
                                                            ResourceState::ShaderResource));
    commands->FillBuffer(requests, 0, sizeof(Words), 0);
    commands->Barrier(ResourceBarrier::CreateBufferBarrier(requests, ResourceState::CopyDest,
                                                           ResourceState::UnorderedAccess));
    commands->SetPipeline(pipeline);
    commands->BindDescriptorSet(0, m_Set, pipeline);
    const uint32_t dispatchZ =
        GameEngine::Engine::Renderer::ComputeVirtualShadowMarkDispatchZ(projections, kDirectional, kWords);
    ASSERT_EQ(dispatchZ, 1u + kLocal);
    commands->Dispatch((kWidth + 7) / 8, (kHeight + 7) / 8, dispatchZ);
    commands->End();
    m_Device->ExecuteCommandLists({commands.get()});
    m_Device->WaitForIdle();

    Words actual{};
    void* mapped = m_Device->MapBuffer(requests);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(actual.data(), mapped, sizeof(actual));
    m_Device->UnmapBuffer(requests);

    constexpr uint32_t kNearMask = (1u << 0) | (1u << 16) | (1u << 20);
    constexpr uint32_t kLocalMask = kNearMask | (1u << 15) | (1u << 19);
    Words expected{};
    for (uint32_t i = 0; i < kProjections; ++i)
    {
        const uint32_t mask = i < kDirectional ? kNearMask : kLocalMask;
        for (uint32_t page = 0; page < kPagesPerProjection; ++page)
        {
            if ((mask & (1u << page)) == 0)
                continue;
            const uint32_t address = projections[i].FirstPage + page;
            expected[address / 32] |= 1u << (address % 32);
        }
    }
    EXPECT_EQ(actual, expected);
}

TEST_F(VirtualShadowPageMarkTest, SinglePassDirectionalFallsBackWhenWordSpanExceedsWorkgroupLimit)
{
    m_Device = CreateVulkanDeviceFast();
    if (!m_Device)
        GTEST_SKIP() << "No graphics device available";
    RecordProperty("graphics_api", static_cast<int>(m_Device->GetAPI()));

    ShaderPackage pkg{};
    std::string error;
    ASSERT_TRUE(LoadShaderPkg("Shaders/virtual_shadow_mark.shaderpkg", m_Device->PreferredShaderSource(), pkg, &error))
        << error;
    auto shader = pkg.stageBytes.find("cs");
    ASSERT_NE(shader, pkg.stageBytes.end());

    constexpr std::array types{DescriptorType::CombinedImageSampler, DescriptorType::StorageBuffer,
                               DescriptorType::StorageBuffer, DescriptorType::UniformBuffer};
    DescriptorSetLayoutDesc layout{};
    for (uint32_t binding = 0; binding < types.size(); ++binding)
    {
        DescriptorBinding descriptor{};
        descriptor.binding = binding;
        descriptor.type = types[binding];
        descriptor.count = 1;
        descriptor.shaderStages = kShaderStageCompute;
        layout.bindings.push_back(descriptor);
    }
    ComputePipelineDesc pipelineDesc{};
    pipelineDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(shader->second));
    pipelineDesc.DescriptorSetLayouts.push_back(m_Device->InternDescriptorSetLayout(layout));
    pipelineDesc.DebugName = "VirtualShadowPageMarkFallbackTest";
    const auto pipeline = m_Device->GetOrCreateComputePipeline(m_Device->InternComputePipeline(pipelineDesc));
    ASSERT_TRUE(pipeline.IsValid());

    constexpr uint32_t kWidth = 16;
    constexpr uint32_t kHeight = 16;
    constexpr uint32_t kDirectional = 2;
    constexpr uint32_t kPages = 16;
    constexpr uint32_t kFarWord = GameEngine::Engine::Renderer::kVirtualShadowMarkMaxProjectionWords + 4u;
    constexpr uint32_t kWords = kFarWord + 1u;

    std::vector<float> depth(kWidth * kHeight, 0.0f);
    depth[2 * kWidth + 2] = 0.5f;
    const size_t depthBytes = depth.size() * sizeof(float);

    std::array<VirtualShadowMarkProjectionGPU, kDirectional> projections{};
    for (uint32_t i = 0; i < kDirectional; ++i)
    {
        auto& p = projections[i];
        p.ViewClipToLightClip.Data()[0] = p.ViewClipToLightClip.Data()[5] = 1.0f;
        p.ViewClipToLightClip.Data()[10] = p.ViewClipToLightClip.Data()[15] = 1.0f;
        p.FirstPage = (i == 0u) ? 0u : (kFarWord * 32u);
        p.PagesPerAxis = 4;
        p.LastMip = 0;
    }
    const VirtualShadowMarkParamsGPU params{
        kWidth, kHeight, kDirectional, kWords, 0u, 0u, kDirectional, 0.0f, {0.0f, 0.0f, 0.0f, 1.0f}, {}};

    const uint32_t dispatchZ =
        GameEngine::Engine::Renderer::ComputeVirtualShadowMarkDispatchZ(projections, kDirectional, kWords);
    ASSERT_EQ(dispatchZ, kDirectional);

    TextureDesc td{};
    td.width = td.height = kWidth;
    td.depth = td.mipLevels = td.sampleCount = td.arrayLayers = 1;
    td.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "VirtualShadowPageMarkFallbackTest.Depth";
    m_Depth = m_Device->CreateTexture(td);
    m_Sampler = m_Device->CreateSampler(SamplerDesc::PointClamp("VirtualShadowPageMarkFallbackTest"));
    ASSERT_TRUE(m_Depth.IsValid() && m_Sampler.IsValid());

    const size_t requestBytes = kWords * sizeof(uint32_t);
    const auto upload = MakeBuffer(depthBytes, BufferUsage::TransferSrc, BufferMemoryUsage::Upload);
    const auto projectionBuffer = MakeBuffer(sizeof(projections), BufferUsage::Storage, BufferMemoryUsage::Upload);
    const auto paramsBuffer = MakeBuffer(sizeof(params), BufferUsage::Uniform, BufferMemoryUsage::Upload);
    const auto requests =
        MakeBuffer(requestBytes, BufferUsage::Storage | BufferUsage::TransferDst, BufferMemoryUsage::Readback);
    ASSERT_TRUE(upload.IsValid() && projectionBuffer.IsValid() && paramsBuffer.IsValid() && requests.IsValid());
    ASSERT_NO_FATAL_FAILURE(Upload(upload, depth.data(), depthBytes));
    ASSERT_NO_FATAL_FAILURE(Upload(projectionBuffer, projections.data(), sizeof(projections)));
    ASSERT_NO_FATAL_FAILURE(Upload(paramsBuffer, &params, sizeof(params)));

    DescriptorSetDesc ds{};
    ds.layout = layout;
    m_Set = m_Device->CreateDescriptorSet(ds);
    ASSERT_TRUE(m_Set.IsValid());
    m_Device->UpdateCombinedImageSamplerBinding(m_Set, 0, m_Depth, m_Sampler);
    m_Device->UpdateStorageBufferBinding(m_Set, 1, projectionBuffer, 0, sizeof(projections));
    m_Device->UpdateStorageBufferBinding(m_Set, 2, requests, 0, requestBytes);
    DescriptorSetUpdate uniform{};
    uniform.binding = 3;
    uniform.type = DescriptorType::UniformBuffer;
    uniform.buffers = {paramsBuffer};
    uniform.bufferOffsets = {0};
    uniform.bufferRanges = {sizeof(params)};
    m_Device->UpdateDescriptorSet(m_Set, uniform);

    auto commands = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
    ASSERT_NE(commands, nullptr);
    commands->Begin();
    commands->CopyBufferToTextureSubresource(upload, m_Depth, 0, 0, kWidth, kHeight);
    commands->Barrier(ResourceBarrier::CreateTextureBarrier(m_Depth, ResourceState::CopyDest,
                                                            ResourceState::ShaderResource));
    commands->FillBuffer(requests, 0, requestBytes, 0);
    commands->Barrier(ResourceBarrier::CreateBufferBarrier(requests, ResourceState::CopyDest,
                                                           ResourceState::UnorderedAccess));
    commands->SetPipeline(pipeline);
    commands->BindDescriptorSet(0, m_Set, pipeline);
    commands->Dispatch((kWidth + 7) / 8, (kHeight + 7) / 8, dispatchZ);
    commands->End();
    m_Device->ExecuteCommandLists({commands.get()});
    m_Device->WaitForIdle();

    std::vector<uint32_t> actual(kWords, 0u);
    void* mapped = m_Device->MapBuffer(requests);
    ASSERT_NE(mapped, nullptr);
    std::memcpy(actual.data(), mapped, requestBytes);
    m_Device->UnmapBuffer(requests);

    EXPECT_EQ(actual[0], 1u << 0);
    EXPECT_EQ(actual[kFarWord], 1u << 0);
}

TEST(VirtualShadowPageMarkHelperTest, DirectionalLevelMaxDistanceCapsPerspectiveAndSkipsOrtho)
{
    using GameEngine::Engine::Renderer::ComputeVirtualShadowDirectionalLevelMaxDistance;
    using GameEngine::Engine::Renderer::kVirtualShadowFineLevelOversample;

    // 90 deg vertical FOV (proj11 = 1.0), 1920x1080 -> horizontal proj00 = 9/16.
    // pixelSlope = min(2 / (9/16 * 1920), 2 / (1 * 1080)) = 2 / 1080.
    const float proj11 = 1.0f;
    const float proj00 = 9.0f / 16.0f;
    const float nextLevelWorldPerTexel = 0.0625f; // 6.25 cm texel -> ~50.625 m at 1080p * 1.5
    const float expected = kVirtualShadowFineLevelOversample * nextLevelWorldPerTexel / (2.0f / 1080.0f);
    EXPECT_NEAR(ComputeVirtualShadowDirectionalLevelMaxDistance(
                    nextLevelWorldPerTexel, proj00, proj11, 0.0f, 1920u, 1080u, 200.0f),
                expected, 1e-4f);

    // Clamps to globalMaxDistance when coarser level already covers past it.
    EXPECT_FLOAT_EQ(ComputeVirtualShadowDirectionalLevelMaxDistance(
                        nextLevelWorldPerTexel, proj00, proj11, 0.0f, 1920u, 1080u, 25.0f),
                    25.0f);

    // Scales inversely with viewport height and directly with nextLevelWorldPerTexel.
    const float doubled = ComputeVirtualShadowDirectionalLevelMaxDistance(
        nextLevelWorldPerTexel * 2.0f, proj00, proj11, 0.0f, 1920u, 1080u, 500.0f);
    EXPECT_NEAR(doubled, expected * 2.0f, 1e-4f);

    // Orthographic projections (proj33 == 1) and invalid inputs return 0 (uncapped).
    EXPECT_FLOAT_EQ(ComputeVirtualShadowDirectionalLevelMaxDistance(
                        nextLevelWorldPerTexel, proj00, proj11, 1.0f, 1920u, 1080u, 200.0f),
                    0.0f);
    EXPECT_FLOAT_EQ(ComputeVirtualShadowDirectionalLevelMaxDistance(
                        0.0f, proj00, proj11, 0.0f, 1920u, 1080u, 200.0f),
                    0.0f);
    EXPECT_FLOAT_EQ(ComputeVirtualShadowDirectionalLevelMaxDistance(
                        nextLevelWorldPerTexel, proj00, proj11, 0.0f, 0u, 1080u, 200.0f),
                    0.0f);
}

TEST_F(VirtualShadowPageMarkTest, FineDirectionalLevelsSkipMarkingPastPerLevelDistanceCap)
{
    m_Device = CreateVulkanDeviceFast();
    if (!m_Device)
        GTEST_SKIP() << "No graphics device available";
    RecordProperty("graphics_api", static_cast<int>(m_Device->GetAPI()));

    ShaderPackage pkg{};
    std::string error;
    ASSERT_TRUE(LoadShaderPkg("Shaders/virtual_shadow_mark.shaderpkg", m_Device->PreferredShaderSource(), pkg, &error))
        << error;
    auto shader = pkg.stageBytes.find("cs");
    ASSERT_NE(shader, pkg.stageBytes.end());

    constexpr std::array types{DescriptorType::CombinedImageSampler, DescriptorType::StorageBuffer,
                               DescriptorType::StorageBuffer, DescriptorType::UniformBuffer};
    DescriptorSetLayoutDesc layout{};
    for (uint32_t binding = 0; binding < types.size(); ++binding)
    {
        DescriptorBinding descriptor{};
        descriptor.binding = binding;
        descriptor.type = types[binding];
        descriptor.count = 1;
        descriptor.shaderStages = kShaderStageCompute;
        layout.bindings.push_back(descriptor);
    }
    ComputePipelineDesc pipelineDesc{};
    pipelineDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(std::move(shader->second));
    pipelineDesc.DescriptorSetLayouts.push_back(m_Device->InternDescriptorSetLayout(layout));
    pipelineDesc.DebugName = "VirtualShadowPageMarkLevelCapTest";
    const auto pipeline = m_Device->GetOrCreateComputePipeline(m_Device->InternComputePipeline(pipelineDesc));
    ASSERT_TRUE(pipeline.IsValid());

    constexpr uint32_t kWidth = 16;
    constexpr uint32_t kHeight = 16;
    constexpr uint32_t kDirectional = 4;
    constexpr uint32_t kPagesPerProjection = 16;

    // Reverse-Z perspective near=10, far=500 ->
    //   depth 0.50 -> ~19.6m -> page (0,0) bit 0
    //   depth 0.20 -> ~46.3m -> page (1,1) bit 5
    //   depth 0.05 -> ~144.9m -> page (3,3) bit 15
    const auto proj = GameEngine::Mathematics::Matrix4x4::PerspectiveReverseZ(1.5707963f, 1.0f, 10.0f, 500.0f);
    const auto invProj = GameEngine::Mathematics::Inverse(proj);
    std::vector<float> depth(kWidth * kHeight, 0.0f);
    depth[2 * kWidth + 2] = 0.5f;
    depth[6 * kWidth + 6] = 0.2f;
    depth[13 * kWidth + 13] = 0.05f;
    const size_t depthBytes = depth.size() * sizeof(float);

    TextureDesc td{};
    td.width = td.height = kWidth;
    td.depth = td.mipLevels = td.sampleCount = td.arrayLayers = 1;
    td.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
    td.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
    td.debugName = "VirtualShadowPageMarkLevelCapTest.Depth";
    m_Depth = m_Device->CreateTexture(td);
    m_Sampler = m_Device->CreateSampler(SamplerDesc::PointClamp("VirtualShadowPageMarkLevelCapTest"));
    ASSERT_TRUE(m_Depth.IsValid() && m_Sampler.IsValid());

    const auto upload = MakeBuffer(depthBytes, BufferUsage::TransferSrc, BufferMemoryUsage::Upload);
    ASSERT_TRUE(upload.IsValid());
    ASSERT_NO_FATAL_FAILURE(Upload(upload, depth.data(), depthBytes));

    const auto runCase = [&](bool forceFallback, std::vector<uint32_t>& outMasks)
    {
        constexpr uint32_t kStrideWords = 1u;
        const uint32_t strideStepWords =
            forceFallback ? (GameEngine::Engine::Renderer::kVirtualShadowMarkMaxProjectionWords + 1u) : kStrideWords;
        const uint32_t wordCount = forceFallback ? (kDirectional * strideStepWords)
                                                 : ((kDirectional * kPagesPerProjection + 31u) / 32u);

        std::array<VirtualShadowMarkProjectionGPU, kDirectional> projections{};
        for (uint32_t i = 0; i < kDirectional; ++i)
        {
            auto& p = projections[i];
            p.ViewClipToLightClip.Data()[0] = p.ViewClipToLightClip.Data()[5] = 1.0f;
            p.ViewClipToLightClip.Data()[10] = p.ViewClipToLightClip.Data()[15] = 1.0f;
            p.FirstPage = forceFallback ? (i * strideStepWords * 32u) : (i * kPagesPerProjection);
            p.PagesPerAxis = 4;
            p.LastMip = 0;
        }
        const VirtualShadowMarkParamsGPU params{
            kWidth,
            kHeight,
            kDirectional,
            wordCount,
            0u,
            0u,
            kDirectional,
            200.0f,
            {invProj[0][3], invProj[1][3], invProj[2][3], invProj[3][3]},
            {invProj[0][2], invProj[1][2], invProj[2][2], invProj[3][2]},
            {30.0f, 60.0f, 120.0f, 0.0f},
        };

        const uint32_t dispatchZ =
            GameEngine::Engine::Renderer::ComputeVirtualShadowMarkDispatchZ(projections, kDirectional, wordCount);
        ASSERT_EQ(dispatchZ, forceFallback ? kDirectional : 1u);

        const size_t requestBytes = wordCount * sizeof(uint32_t);
        const auto projectionBuffer = MakeBuffer(sizeof(projections), BufferUsage::Storage, BufferMemoryUsage::Upload);
        const auto paramsBuffer = MakeBuffer(sizeof(params), BufferUsage::Uniform, BufferMemoryUsage::Upload);
        const auto requests =
            MakeBuffer(requestBytes, BufferUsage::Storage | BufferUsage::TransferDst, BufferMemoryUsage::Readback);
        ASSERT_TRUE(projectionBuffer.IsValid() && paramsBuffer.IsValid() && requests.IsValid());
        ASSERT_NO_FATAL_FAILURE(Upload(projectionBuffer, projections.data(), sizeof(projections)));
        ASSERT_NO_FATAL_FAILURE(Upload(paramsBuffer, &params, sizeof(params)));

        DescriptorSetDesc ds{};
        ds.layout = layout;
        DescriptorSetHandle set = m_Device->CreateDescriptorSet(ds);
        ASSERT_TRUE(set.IsValid());
        m_Device->UpdateCombinedImageSamplerBinding(set, 0, m_Depth, m_Sampler);
        m_Device->UpdateStorageBufferBinding(set, 1, projectionBuffer, 0, sizeof(projections));
        m_Device->UpdateStorageBufferBinding(set, 2, requests, 0, requestBytes);
        DescriptorSetUpdate uniform{};
        uniform.binding = 3;
        uniform.type = DescriptorType::UniformBuffer;
        uniform.buffers = {paramsBuffer};
        uniform.bufferOffsets = {0};
        uniform.bufferRanges = {sizeof(params)};
        m_Device->UpdateDescriptorSet(set, uniform);

        auto commands = m_Device->CreateCommandList(IDevice::QueueType::Graphics);
        ASSERT_NE(commands, nullptr);
        commands->Begin();
        commands->CopyBufferToTextureSubresource(upload, m_Depth, 0, 0, kWidth, kHeight);
        commands->Barrier(ResourceBarrier::CreateTextureBarrier(m_Depth, ResourceState::CopyDest,
                                                                ResourceState::ShaderResource));
        commands->FillBuffer(requests, 0, requestBytes, 0);
        commands->Barrier(ResourceBarrier::CreateBufferBarrier(requests, ResourceState::CopyDest,
                                                               ResourceState::UnorderedAccess));
        commands->SetPipeline(pipeline);
        commands->BindDescriptorSet(0, set, pipeline);
        commands->Dispatch((kWidth + 7) / 8, (kHeight + 7) / 8, dispatchZ);
        commands->End();
        m_Device->ExecuteCommandLists({commands.get()});
        m_Device->WaitForIdle();
        m_Device->DestroyDescriptorSet(set);

        std::vector<uint32_t> words(wordCount, 0u);
        void* mapped = m_Device->MapBuffer(requests);
        ASSERT_NE(mapped, nullptr);
        std::memcpy(words.data(), mapped, requestBytes);
        m_Device->UnmapBuffer(requests);

        outMasks.assign(kDirectional, 0u);
        for (uint32_t i = 0; i < kDirectional; ++i)
        {
            for (uint32_t page = 0; page < kPagesPerProjection; ++page)
            {
                const uint32_t addr = projections[i].FirstPage + page;
                if ((words[addr / 32u] & (1u << (addr % 32u))) != 0u)
                    outMasks[i] |= 1u << page;
            }
        }
    };

    const uint32_t expected0 = (1u << 0);
    const uint32_t expected1 = (1u << 0) | (1u << 5);
    const uint32_t expected2 = (1u << 0) | (1u << 5);
    const uint32_t expected3 = (1u << 0) | (1u << 5) | (1u << 15);

    std::vector<uint32_t> singlePassMasks;
    ASSERT_NO_FATAL_FAILURE(runCase(false, singlePassMasks));
    EXPECT_EQ(singlePassMasks[0], expected0);
    EXPECT_EQ(singlePassMasks[1], expected1);
    EXPECT_EQ(singlePassMasks[2], expected2);
    EXPECT_EQ(singlePassMasks[3], expected3);

    std::vector<uint32_t> fallbackMasks;
    ASSERT_NO_FATAL_FAILURE(runCase(true, fallbackMasks));
    EXPECT_EQ(fallbackMasks[0], expected0);
    EXPECT_EQ(fallbackMasks[1], expected1);
    EXPECT_EQ(fallbackMasks[2], expected2);
    EXPECT_EQ(fallbackMasks[3], expected3);
}

} // namespace
