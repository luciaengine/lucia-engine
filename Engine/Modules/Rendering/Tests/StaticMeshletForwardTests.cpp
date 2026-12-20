#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/GPUScene.h"

#include "ScopedEnvVar.h"
#include "StagedTestPaths.h"
#include "TestGlslCompile.h"

#include <bit>

#if RENDERING_HAS_SHADERC
using namespace GameEngine::Rendering;

TEST(StaticMeshletForward, ShippedStagesMatchIndexedCoverageDepthAndIdentities)
{
    const Tests::ScopedEnvVar headless("GE_HEADLESS_TEST", "1");
    const Tests::ScopedEnvVar meshlets("GE_STATIC_MESHLETS", "1");
    const Tests::ScopedEnvVar temporal("GE_TEMPORAL_MESHLETS", "1");
    DeviceDesc deviceDesc{};
    deviceDesc.preferredAPI = GraphicsAPI::Vulkan;
    deviceDesc.enableDynamicRendering = true;
    auto device = DeviceFactory::CreateDevice(deviceDesc);
    if (!device || !device->Initialize(deviceDesc) || !device->GetCapabilities().staticMeshletDrawLimit)
        GTEST_SKIP() << "static Vulkan meshlets unavailable";

    std::vector<BufferHandle> buffers;
    auto upload = [&](const auto& data, BufferUsage usage)
    {
        BufferDesc desc{};
        desc.size = sizeof(data);
        desc.usage = static_cast<uint32_t>(usage);
        desc.memoryUsage = BufferMemoryUsage::Upload;
        const auto buffer = device->CreateBuffer(desc);
        if (buffer.IsValid())
        {
            device->UpdateBuffer(buffer, 0, sizeof(data), &data);
            buffers.push_back(buffer);
        }
        return buffer;
    };
    auto address = [&](const auto& data)
    {
        return device->GetBufferDeviceAddress(upload(data, BufferUsage::ShaderDeviceAddress | BufferUsage::Storage));
    };

    // The dispatch starts at a nonzero first index, vertex offset and first instance.
    // Four 32-byte core vertices, the first is padding.
    const std::array<float, 32> core{0,0,0,0,0,1,0,0,
                                    -0.375f,-0.75f,0.625f,0,0,1,0,0,
                                     0.375f,-0.75f,0.625f,0,0,1,0,0,
                                     0,0.75f,0.625f,0,0,1,0,0};
    const std::array<uint32_t, 20> topology{
        0, 0x00010000u, 2,              // uint16 index stream, padded to a word
        1, 13, 16,                     // one leaf, remaps and triangles relative to header
        std::bit_cast<uint32_t>(-0.375f), std::bit_cast<uint32_t>(-0.75f), std::bit_cast<uint32_t>(0.625f), 0,
        std::bit_cast<uint32_t>(0.375f), std::bit_cast<uint32_t>(0.75f), std::bit_cast<uint32_t>(0.625f), 0, 3, 1,
        0,1,2, 0x020100u};
    const std::array<uint32_t, 5> record{3, 2, 2, 1, 1};
    const uint32_t count = 1;
    const std::array<uint32_t, 3> slots{0, 1, 0};
    std::array<GPUInstance, 2> instances{};
    for (size_t i = 0; i < instances.size(); ++i)
    {
        instances[i].transform = GameEngine::Mathematics::Matrix4x4::Translation({i == 0 ? 0.5f : -0.5f, 0, 0});
        instances[i].materialIndex = i == 0 ? 37 : 89;
        instances[i].custom0.x = i == 0 ? 14.0f : 71.0f;
    }
    CameraData camera{};
    camera.viewProjRel = GameEngine::Mathematics::Matrix4x4::Identity();
    const auto cameraBuffer = upload(camera, BufferUsage::Uniform);
    ASSERT_TRUE(cameraBuffer.IsValid());
    struct Push
    {
        uint64_t Slots, Instances;
        uint32_t Material, Pad;
        uint64_t Core, Tangent, Color, Index, Records, Count;
        uint32_t Index16, Tail;
    } push{address(slots), address(instances), ~0u, 0, address(core), 0, 0,
           address(topology), address(record), address(count), 1, 0};
    static_assert(sizeof(Push) == 80u);
    ASSERT_TRUE(push.Core && push.Index && push.Records && push.Count && push.Slots && push.Instances);

    constexpr char fragment[] = R"(
#version 460
layout(location=6) flat in uint material;
layout(location=7) flat in vec4 custom;
layout(location=0) out vec4 color;
void main() { color = vec4(float(material)/255.0, custom.x/255.0, 1.0, 1.0); }
)";
    // The indexed reference computes the same two known positions and identities directly.
    constexpr char vertex[] = R"(
#version 460
layout(location=6) flat out uint material;
layout(location=7) flat out vec4 custom;
void main() {
    const vec2 p[3] = vec2[](vec2(-0.375,-0.75),vec2(0.375,-0.75),vec2(0.0,0.75));
    bool left = gl_InstanceIndex == 1;
    gl_Position = vec4(p[gl_VertexIndex-1]+vec2(left ? -0.5 : 0.5, 0.0),0.625,1.0);
    material = left ? 89u : 37u;
    custom = vec4(left ? 71.0 : 14.0);
}
)";
    const auto indexBuffer = upload(topology, BufferUsage::Index);
    ASSERT_TRUE(indexBuffer.IsValid());
    constexpr uint32_t extent = 32, pixels = extent * extent;
    enum Arm { Indexed, Mesh, Occluded, PreviouslyHidden, Revealed, CameraCut, ArmCount };
    const bool temporalSupported = device->GetCapabilities().supportsTemporalMeshlets;
    const std::array<uint32_t, 65536> emptyHistory{};
    struct TemporalPush
    {
        Push Geometry;
        uint64_t Previous, Current, Counters;
        uint32_t PreviousEpoch, CurrentEpoch, RecoveryOnly, Pad;
    } history{push, 0, 0, 0, 0, 1, 0, 0};
    static_assert(sizeof(history) == 120);
    const auto empty = temporalSupported ? address(emptyHistory) : 0;
    const auto hidden = temporalSupported ? address(emptyHistory) : 0;
    history.Counters = temporalSupported ? address(std::array<uint32_t, 6>{}) : 0;
    std::array<std::array<uint32_t, pixels>, ArmCount> colors{};
    std::array<std::array<float, pixels>, ArmCount> depths{};
    for (uint32_t arm = 0; arm < static_cast<uint32_t>(temporalSupported ? ArmCount : Occluded); ++arm)
    {
        PipelineDesc pipe{};
        pipe.pixelShader = Tests::CompileGlsl(fragment, shaderc_fragment_shader, "identity.frag");
        pipe.colorAttachmentFormats = {static_cast<uint32_t>(TextureFormat::RGBA8_UNORM)};
        pipe.depthAttachmentFormat = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
        pipe.EnableDepthTest(true);
        pipe.depthStencilState.depthWriteEnable = true;
        pipe.depthStencilState.depthCompareOp = CompareOp::GreaterOrEqual;
        pipe.rasterizationState.cullMode = CullModeFlagBits::None;
        DescriptorSetHandle set{}, depthSet{};
        TextureHandle pyramid{};
        SamplerHandle sampler{};
        const bool late = arm == Occluded || arm == Revealed;
        if (arm == 0)
        {
            pipe.type = PipelineType::Graphics;
            pipe.vertexShader = Tests::CompileGlsl(vertex, shaderc_vertex_shader, "reference.vert");
        }
        else
        {
            pipe.type = PipelineType::Mesh;
            const char* meshFile = arm == Mesh ? "static_meshlet_forward.mesh.spv" :
                late ? "static_meshlet_late.mesh.spv" : "static_meshlet_early.mesh.spv";
            pipe.meshShader = Utils::ReadFile((GameEngine::TestPaths::StagedRoot() / "Shaders" / meshFile).string());
            pipe.amplificationShader = Utils::ReadFile((GameEngine::TestPaths::StagedRoot() / "Shaders/static_meshlet_forward.task.spv").string());
            ASSERT_FALSE(pipe.meshShader.empty());
            ASSERT_FALSE(pipe.amplificationShader.empty());
            pipe.pushConstantSize = arm == Mesh ? sizeof(push) : sizeof(history);
            pipe.pushConstantStagesMask = kShaderStageMesh | kShaderStageTask;
            DescriptorSetDesc descriptor{};
            descriptor.layout.bindings.push_back({5, DescriptorType::UniformBuffer, 1, kShaderStageMesh});
            pipe.descriptorSetLayouts.push_back(descriptor.layout);
            set = device->CreateDescriptorSet(descriptor);
            ASSERT_TRUE(set.IsValid());
            device->UpdateBufferBinding(set, 5, cameraBuffer, 0, sizeof(camera));
            if (arm >= Occluded)
            {
                history.Previous = arm == Occluded ? empty : hidden;
                history.Current = arm == Occluded ? hidden : empty;
                history.PreviousEpoch = arm == Occluded || arm == CameraCut ? 0u : 1u;
                history.CurrentEpoch = arm == Occluded ? 1u : 2u;
                history.RecoveryOnly = arm == Revealed;
            }
            if (late)
            {
                TextureDesc desc{};
                desc.width = desc.height = extent;
                desc.mipLevels = 6;
                desc.format = static_cast<uint32_t>(TextureFormat::R32_FLOAT);
                desc.usage = static_cast<uint32_t>(TextureUsage::ShaderResource | TextureUsage::TransferDst);
                pyramid = device->CreateTexture(desc);
                sampler = device->CreateSampler({});
                DescriptorSetDesc hzb{};
                hzb.layout.bindings.push_back({0, DescriptorType::CombinedImageSampler, 1, kShaderStageMesh});
                pipe.descriptorSetLayouts.emplace_back();
                pipe.descriptorSetLayouts.push_back(hzb.layout);
                depthSet = device->CreateDescriptorSet(hzb);
                ASSERT_TRUE(depthSet.IsValid() && pyramid.IsValid() && sampler.IsValid());
                device->UpdateCombinedImageSamplerBinding(depthSet, 0, pyramid, sampler);
            }
        }
        const auto pipeline = device->CreatePipeline(pipe);
        ASSERT_TRUE(pipeline.IsValid());
        TextureDesc target{};
        target.width = target.height = extent;
        target.format = pipe.colorAttachmentFormats.front();
        target.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::TransferSrc);
        auto color = device->CreateTexture(target);
        target.format = pipe.depthAttachmentFormat;
        target.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::TransferSrc);
        auto depth = device->CreateTexture(target);
        const auto colorOut = device->CreateReadbackBuffer(sizeof(colors[arm]));
        const auto depthOut = device->CreateReadbackBuffer(sizeof(depths[arm]));
        ASSERT_TRUE(color.IsValid() && depth.IsValid() && colorOut.IsValid() && depthOut.IsValid());
        auto cmd = device->CreateCommandList(IDevice::QueueType::Graphics);
        cmd->Begin();
        if (late)
        {
            // Moving the occluder out of view changes the current pyramid from near to clear.
            const GameEngine::ColorLinear value{arm == Occluded ? 0.875f : 0.0f, 0.0f, 0.0f, 0.0f};
            for (uint32_t mip = 0; mip < 6; ++mip)
                cmd->ClearColorImageSubresource(pyramid, mip, 0, value);
            cmd->Barrier(ResourceBarrier::CreateTextureBarrier(pyramid, ResourceState::CopyDest,
                ResourceState::ShaderResource, 0, 6, 0, 1));
        }
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(color, ResourceState::Undefined, ResourceState::RenderTarget));
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(depth, ResourceState::Undefined, ResourceState::DepthWrite));
        RenderPassDesc pass{};
        pass.colorTargets[0] = color;
        pass.colorTargetCount = 1;
        pass.clearColor[0] = true;
        pass.depthTarget = depth;
        pass.clearDepth = true;
        pass.clearDepthValue = 0.0f;
        pass.depthStoreOp = RenderPassDesc::StoreOp::Store;
        cmd->BeginRenderPass(pass);
        cmd->SetViewport(0,0,extent,extent);
        cmd->SetScissor(0,0,extent,extent);
        cmd->SetPipeline(pipeline);
        if (arm == 0)
        {
            cmd->SetIndexBuffer(indexBuffer, IndexType::Uint16);
            cmd->DrawIndexed(3, 2, 2, 1, 1);
        }
        else
        {
            cmd->BindDescriptorSet(0, set, pipeline);
            if (late) cmd->BindDescriptorSet(2, depthSet, pipeline);
            if (arm == Mesh) cmd->SetConstants(0, sizeof(push), &push);
            else cmd->SetConstants(0, sizeof(history), &history);
            cmd->DrawMeshTasks(2); // the second record is outside the cursor
        }
        cmd->EndRenderPass();
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(color, ResourceState::RenderTarget, ResourceState::CopySource));
        cmd->Barrier(ResourceBarrier::CreateTextureBarrier(depth, ResourceState::DepthWrite, ResourceState::CopySource));
        cmd->CopyTextureToBuffer(color, colorOut, extent, extent);
        cmd->CopyTextureToBuffer(depth, depthOut, extent, extent);
        cmd->End();
        device->ExecuteCommandLists({cmd.get()});
        device->WaitForIdle();
        for (auto [handle, destination] : {std::pair{colorOut, static_cast<void*>(colors[arm].data())},
                                           std::pair{depthOut, static_cast<void*>(depths[arm].data())}})
        {
            const void* mapped = device->MapBuffer(handle);
            ASSERT_NE(mapped, nullptr);
            std::memcpy(destination, mapped, pixels * sizeof(uint32_t));
            device->UnmapBuffer(handle);
            device->DestroyBuffer(handle);
        }
        if (depthSet.IsValid()) device->DestroyDescriptorSet(depthSet);
        if (sampler.IsValid()) device->DestroySampler(sampler);
        if (pyramid.IsValid()) device->DestroyTexture(pyramid);
        if (set.IsValid()) device->DestroyDescriptorSet(set);
        device->DestroyPipeline(pipeline);
        device->DestroyTexture(depth);
        device->DestroyTexture(color);
    }
    EXPECT_EQ(depths[0][16*extent+8], 0.625f);
    EXPECT_EQ(depths[0][16*extent+24], 0.625f);
    EXPECT_EQ(colors[0][16*extent+8] & 0xffffu, 89u | (71u << 8));
    EXPECT_EQ(colors[0][16*extent+24] & 0xffffu, 37u | (14u << 8));
    EXPECT_EQ(colors[0], colors[1]);
    EXPECT_EQ(depths[0], depths[1]);
    if (temporalSupported)
    {
        const std::array<float, pixels> clearDepth{};
        EXPECT_EQ(depths[Occluded], clearDepth);
        EXPECT_EQ(depths[PreviouslyHidden], clearDepth);
        EXPECT_EQ(depths[Revealed], depths[Indexed]);
        EXPECT_EQ(colors[Revealed], colors[Indexed]);
        EXPECT_EQ(depths[CameraCut], depths[Indexed]);
        EXPECT_EQ(colors[CameraCut], colors[Indexed]);
    }
    for (const auto buffer : buffers) device->DestroyBuffer(buffer);
    device->Shutdown();
}
#endif
