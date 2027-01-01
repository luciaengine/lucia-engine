// The outline effect on a real device: the mask's coverage channel, the visible channel against the
// scene depth, and the composite's pick of the strength at the nearest covered texel; plus the
// contracts the node, the builder and the effect stand on (mask format, draw build, registration,
// extraction, and the gates that declare nothing).
#include <gtest/gtest.h>

#include "AssetCore/GUID.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/Outlined.h"
#include "Components/Rendering/PostProcessEffects/OutlineEffect.h"
#include "Components/Transform.h"
#include "ECS/Components.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Rendering/OutlineMaskDrawBuilder.h"
#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"
#include "Engine/Rendering/Pipeline/Nodes/OutlineNode.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/PostProcessEffectRegistry.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/PostProcessVolumeExtract.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Engine/Rendering/ViewRegistry.h"
#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Geometry/VertexAttributeFlags.h"
#include "Rendering/Geometry/VertexLayoutBuilder.h"
#include "Rendering/Passes/OutlineRenderer.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "StagedTestPaths.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Rendering;
using namespace GameEngine::Engine::Renderer;
using namespace GameEngine::Engine::Renderer::Pipeline;
namespace OutlinePasses = GameEngine::Rendering::Passes;
namespace PipelineNodes = GameEngine::Engine::Renderer::Pipeline::Nodes;

namespace
{

constexpr uint32_t kExtent = 64;

struct FramePools
{
    RenderGraph::RGResourcePool Persistent;
    RenderGraph::RGTransientPool Transient;
    RenderGraph::RGUploadRing Ring;
    explicit FramePools(Rendering::IDevice* d) : Persistent(d), Transient(d), Ring(d, 2, 65536) {}
};

TextureDesc TargetDesc(TextureFormat format)
{
    TextureDesc d{};
    d.width = kExtent;
    d.height = kExtent;
    d.depth = 1;
    d.mipLevels = 1;
    d.arrayLayers = 1;
    d.sampleCount = 1;
    d.format = static_cast<uint32_t>(format);
    // TransferSrc carries the readback copy; TransferDst the probe's own clear.
    // A D32 image is not a color target: the device rejects it with a render-target usage.
    d.usage = format == TextureFormat::D32_FLOAT
                  ? static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource |
                                          TextureUsage::TransferSrc)
                  : static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource |
                                          TextureUsage::TransferSrc | TextureUsage::TransferDst);
    return d;
}

// The push layout of the outline_mask shaders, zeroed: the prepass push carries one matrix.
struct PrefillPush
{
    float ViewProjectionModel[16];
    float Pad[16];
};
static_assert(sizeof(PrefillPush) == 128, "PrefillPush layout must match the outline_mask shaders");

// The depth pipeline of the prepass: the mask vertex and fragment paths, no color write, depth write.
GraphicsPipelineId MakeDepthPipeline(IDevice& device)
{
    ShaderPackage pkg{};
    std::string error;
    if (!LoadShaderPkg("Shaders/outline_mask.shaderpkg", device.PreferredShaderSource(), pkg, &error))
        return {};
    PipelineDesc pd{};
    pd.type = PipelineType::Graphics;
    pd.vertexShader = pkg.stageBytes["vs"];
    pd.pixelShader = pkg.stageBytes["fs"];
    pd.depthAttachmentFormat = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    pd.EnableDepthTest(true, ReverseZ::kNearerOrEqual);
    pd.pushConstantRanges = {{.size = static_cast<uint32_t>(sizeof(PrefillPush)),
                              .stagesMask = kShaderStageVertex | kShaderStageFragment}};
    // Only the position of the standard interleaved core stream (stride 32).
    pd.vertexBindings.push_back({VertexBinding::Core, 32u, 0u});
    pd.vertexAttributes.push_back({VertexLocation::Position, VertexBinding::Core, Format::R32G32B32_FLOAT, 0u});
    return PipelineDescTranslator::InternGraphics(device, pd);
}

// A camera-facing quad at z = `depthZ` spanning the NDC box [x0,x1] x [y0,y1]. Under an identity view
// projection its stored depth is 0.5 - 0.5 * z, and NDC x maps to pixel (x + 1) * kExtent / 2.
Rendering::MeshGPUHandle RegisterQuad(RenderServices& rs, float x0, float x1, float y0, float y1, float depthZ)
{
    Mesh mesh{};
    mesh.Name = "OutlineTestQuad";
    Vertex v0{}, v1{}, v2{}, v3{};
    v0.Position[0] = x0; v0.Position[1] = y0; v0.Position[2] = depthZ;
    v1.Position[0] = x1; v1.Position[1] = y0; v1.Position[2] = depthZ;
    v2.Position[0] = x1; v2.Position[1] = y1; v2.Position[2] = depthZ;
    v3.Position[0] = x0; v3.Position[1] = y1; v3.Position[2] = depthZ;
    v0.Normal[2] = 1.0f; v1.Normal[2] = 1.0f; v2.Normal[2] = 1.0f; v3.Normal[2] = 1.0f;
    mesh.Vertices = {v0, v1, v2, v3};
    mesh.Indices = {0, 1, 2, 0, 2, 3};
    return rs.GetMeshGPURegistry().RegisterSubmesh({GUID::Generate(), 0}, mesh);
}

// The device, the RenderServices spine and one view, as the render-graph pass tests stand them up.
struct OutlineFixture
{
    std::unique_ptr<Rendering::IDevice> Device;
    RenderServices Rs;
    Rendering::CameraId Cam{};
    Rendering::ViewId View{};

    bool Up()
    {
        Utils::SetShaderPathResolver(+[](const std::filesystem::path& rel)
        {
            const std::filesystem::path base(RENDERING_SHADER_OUTPUT_DIR);
            if (rel.begin() != rel.end() && *rel.begin() == "Shaders")
                return base.parent_path() / rel;
            return base / rel;
        });
        Device = CreateVulkanDeviceFast();
        if (!Device)
            return false;
        if (!Rs.Initialize(Device.get()))
            return false;
        Cam = Rs.Views().AllocateCamera("OutlineTestCam");
        CameraData cd{};
        cd.view = Mathematics::Matrix4x4::Identity();
        cd.proj = Mathematics::Matrix4x4::Identity();
        cd.viewProj = Mathematics::Matrix4x4::Identity();
        cd.viewProjRel = Mathematics::Matrix4x4::Identity();
        Rs.Views().SetCameraData(Cam, ::GameEngine::Tests::TestCameraWithEye(cd), {0.1f, 1000.0f});
        View = Rs.Views().AllocateView("OutlineTestView", Cam);
        Rs.Views().SetViewRenderLayerMask(View, RenderLayerMask::Default());
        Rendering::ViewClearConfig clear{};
        clear.clearColor = true;
        clear.clearColorValue.a = 1.0f;
        clear.clearDepth = true;
        clear.clearDepthValue = ReverseZ::kClearFar;
        Rs.Views().SetViewTargets(View, 0, 0, 0, clear);
        return true;
    }

    void Down()
    {
        Rs.Shutdown();
        Device->Shutdown();
        Utils::SetShaderPathResolver(nullptr);
    }
};

// The bytes of a texture, read back row-major after the frame.
std::vector<uint8_t> ReadTexture(Rendering::IDevice& device, TextureHandle tex, uint32_t w, uint32_t h,
                                 uint32_t channels, ResourceState from = ResourceState::ShaderResource)
{
    std::vector<uint8_t> out(static_cast<size_t>(w) * h * channels, 0);
    const BufferHandle readback = device.CreateReadbackBuffer(out.size(), "OutlineTest.Readback");
    if (!readback.IsValid())
        return out;
    auto cl = device.CreateCommandList(Rendering::IDevice::QueueType::Graphics);
    if (!cl)
    {
        device.DestroyBuffer(readback);
        return out;
    }
    cl->Begin();
    cl->Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(tex, from,
                                                                ResourceState::CopySource, 0, 1, 0, 1));
    cl->CopyTextureSubresourceToBuffer(tex, 0, 0, readback, w, h, 0, 0, 0, w * channels);
    cl->End();
    CommandList* raw = cl.get();
    device.ExecuteCommandLists({raw});
    device.FinalizeFrame();
    device.WaitForIdle();
    if (const void* mapped = device.MapBuffer(readback))
    {
        std::memcpy(out.data(), mapped, out.size());
        device.UnmapBuffer(readback);
    }
    device.DestroyBuffer(readback);
    return out;
}

// The channel `channel` of the texel (x, y) of a readback with `channels` channels.
uint8_t Channel(const std::vector<uint8_t>& px, uint32_t w, uint32_t x, uint32_t y, uint32_t channels,
                uint32_t channel = 0)
{
    return px[(static_cast<size_t>(y) * w + x) * channels + channel];
}

// One world with one entity and its transform, the mesh draws of one builder pass over it, and the
// buffer handles of those draws.
struct QuadScenario
{
    ECS::World World;
    ECS::EntityHandle Entity{};
    std::vector<OutlinePasses::OutlineMaskDraw> Draws;
    BufferHandle CoreVertices{};
    BufferHandle Indices{};
    uint32_t IndexType = 0;
    uint32_t IndexCount = 0;
};

void FillOutlinedQuad(OutlineFixture& f, QuadScenario& s, float x0, float x1, float y0, float y1, float depthZ)
{
    const Rendering::MeshGPUHandle mesh = RegisterQuad(f.Rs, x0, x1, y0, y1, depthZ);
    s.Entity = s.World.CreateEntity();
    s.World.AddComponentImmediate(s.Entity, Components::WorldTransform{});
    Components::MeshRenderer renderer{};
    renderer.meshGpuHandleId = mesh.id;
    s.World.AddComponentImmediate(s.Entity, renderer);
    const CameraData* camera = f.Rs.Views().FindCameraData(f.Cam);
    OutlineMaskDrawBuilder builder(s.World, f.Rs, *camera);
    EXPECT_TRUE(builder.AppendMeshRenderer(s.Entity, *s.World.GetComponent<Components::WorldTransform>(s.Entity)));
    s.Draws = builder.TakeDraws();
    if (!s.Draws.empty())
    {
        s.CoreVertices = s.Draws[0].CoreVertices;
        s.Indices = s.Draws[0].Indices;
        s.IndexType = s.Draws[0].IndexType;
        s.IndexCount = s.Draws[0].IndexCount;
    }
}

// A pass that clears one color target and draws nothing: the stand-in for the view's own clear.
void AddClearPass(RenderGraph::RGFrame& frame, RenderGraph::RGTexture target, const char* name)
{
    frame.AddPass(name, Rendering::PassPhase::kEarlySetup,
                  [target](RenderGraph::RGPassBuilder& p)
                  { p.AttachColor(0, target, {.Load = RenderGraph::RGLoadOp::Clear}); },
                  [](RenderGraph::RGContext&) {});
}

} // namespace

// The mask format follows the style: one channel while the strengths are equal, two when they differ.
TEST(OutlineRenderingTests, TheMaskFormatFollowsTheStrengths)
{
    OutlinePasses::OutlineStyle equal{};
    equal.VisibleStrength = 0.7f;
    equal.HiddenStrength = 0.7f;
    EXPECT_FALSE(equal.TestsOcclusion());
    EXPECT_EQ(OutlinePasses::OutlineRenderer::MaskFormat(equal), TextureFormat::R8_UNORM);

    OutlinePasses::OutlineStyle split{};
    split.VisibleStrength = 1.0f;
    split.HiddenStrength = 0.3f;
    EXPECT_TRUE(split.TestsOcclusion());
    EXPECT_EQ(OutlinePasses::OutlineRenderer::MaskFormat(split), TextureFormat::R8G8_UNORM);
}

// A draw animates when its silhouette moves without a transform change: skinning or wind.
TEST(OutlineRenderingTests, ADrawAnimatesOnlyWhenItsSilhouetteMoves)
{
    OutlinePasses::OutlineMaskDraw draw{};
    EXPECT_FALSE(draw.Animates());
    draw.Skinned = true;
    EXPECT_TRUE(draw.Animates());
    draw.Skinned = false;
    draw.Surface.WindStrength.w = 1.0f;
    EXPECT_TRUE(draw.Animates());
}

// The builder turns an outlined entity's MeshRenderer into one mask draw, and counts the meshes it
// skips: an unbound handle and a handle the registry does not hold.
TEST(OutlineRenderingTests, TheBuilderTurnsAnOutlinedMeshRendererIntoOneMaskDraw)
{
    OutlineFixture f;
    if (!f.Up())
        GTEST_SKIP() << "No Vulkan device available";
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::WorldTransform{});
    const CameraData* camera = f.Rs.Views().FindCameraData(f.Cam);
    OutlineMaskDrawBuilder builder(world, f.Rs, *camera);

    EXPECT_FALSE(builder.AppendMesh(entity, *world.GetComponent<Components::WorldTransform>(entity), 0, true));
    EXPECT_EQ(builder.UnboundMeshCount(), 1u);
    EXPECT_FALSE(builder.AppendMesh(entity, *world.GetComponent<Components::WorldTransform>(entity), 999999, true));
    EXPECT_EQ(builder.UnknownMeshCount(), 1u);
    EXPECT_FALSE(builder.AppendMeshRenderer(entity, *world.GetComponent<Components::WorldTransform>(entity)));
    EXPECT_TRUE(builder.TakeDraws().empty());

    const Rendering::MeshGPUHandle mesh = RegisterQuad(f.Rs, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f);
    Components::MeshRenderer renderer{};
    renderer.meshGpuHandleId = mesh.id;
    world.AddComponentImmediate(entity, renderer);
    EXPECT_TRUE(builder.AppendMeshRenderer(entity, *world.GetComponent<Components::WorldTransform>(entity)));
    const auto draws = builder.TakeDraws();
    ASSERT_EQ(draws.size(), 1u);
    EXPECT_FALSE(draws[0].Skinned);
    EXPECT_TRUE(draws[0].CoreVertices.IsValid());
    EXPECT_EQ(draws[0].IndexCount, 6u);
    f.Down();
}

TEST(OutlineRenderingTests, PlantCoverageTracksTheSelectedRowAndViewClock)
{
    OutlineFixture f;
    if (!f.Up())
        GTEST_SKIP() << "No Vulkan device available";
    QuadScenario s;
    FillOutlinedQuad(f, s, -0.15f, 0.15f, 0.45f, 0.85f, 0.5f);
    ASSERT_EQ(s.Draws.size(), 1u);
    const auto upload = [&](BufferUsage usage, const auto& data)
    {
        BufferDesc desc{};
        desc.size = sizeof(data);
        desc.usage = static_cast<uint32_t>(usage);
        desc.memoryUsage = BufferMemoryUsage::Upload;
        const auto buffer = f.Device->CreateBuffer(desc);
        f.Device->UpdateBuffer(buffer, 0, sizeof(data), &data);
        return buffer;
    };
    std::array<GPUInstance, 2> rows{};
    for (auto& row : rows)
        row.transform = Mathematics::Matrix4x4::Identity();
    rows[1].transform.Data()[12] = -0.45f;
    const auto instances = upload(BufferUsage::Storage, rows);
    auto& draw = s.Draws.front();
    draw.Instances = instances;
    draw.Surface.AlphaTexture = f.Rs.Textures().GetDefaultWhiteTexture();
    draw.PlantSampler = f.Rs.Textures().GetSampler(SamplerPreset::LinearRepeat);
    draw.Surface.AlphaCutoff = 0;
    draw.Surface.WindParams = {1, 0, 1, 0};
    OutlinePasses::OutlineRenderer renderer;
    const auto render = [&](uint32_t index, float wind, float time)
    {
        FramePools pools(f.Device.get());
        RenderGraph::RGFrame frame(f.Device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0);
        ForwardLightUBO light{};
        light.uTimeParams[2] = time;
        OutlinePasses::OutlineMaskTargets targets{};
        targets.PlantLight = upload(BufferUsage::Uniform, light);
        targets.Mask = frame.ImportPersistentTexture("Plant.Mask", TargetDesc(TextureFormat::R8_UNORM));
        targets.Viewport = {0, 0, static_cast<int32_t>(kExtent), static_cast<int32_t>(kExtent)};
        draw.PlantInstance = index;
        draw.Surface.WindStrength = {wind, 0, 0, wind};
        EXPECT_TRUE(draw.Animates());
        EXPECT_TRUE(renderer.DeclareMask(frame, targets, s.Draws, {}, {}, "Plant.Mask", Rendering::PassPhase::kPostProcess));
        frame.MarkOutput(targets.Mask);
        frame.Execute();
        f.Device->WaitForIdle();
        auto pixels = ReadTexture(*f.Device, frame.PhysicalTexture(targets.Mask), kExtent, kExtent, 1,
                                  ResourceState::ShaderResource);
        f.Device->DestroyBuffer(targets.PlantLight);
        return pixels;
    };
    const auto still = render(1, 0, 0);
    EXPECT_GT(std::count(still.begin(), still.end(), 255), 50);
    EXPECT_EQ(still, render(1, 0, 2));
    EXPECT_NE(still, render(0, 0, 0));
    const auto gust = render(1, 3, 0.7f);
    EXPECT_NE(still, gust);
    EXPECT_NE(gust, render(1, 3, 2.8f));
    draw.PlantMotion = 3;
    EXPECT_EQ(still, render(1, 3, 0.7f));

    // The fallback is LOD 0, but the camera is dissolving from 0 to 1.
    // Even at an identical pose the two masks must partition every texel.
    constexpr uint32_t pair = (64u << 24u) | 0x100u | 1u;
    draw.RenderedLevels = upload(BufferUsage::Storage, std::array<uint32_t, 2>{255u, pair});
    draw.PlantFlags = 16u | 32u;
    const auto hidden = render(0, 0, 0);
    EXPECT_EQ(std::count(hidden.begin(), hidden.end(), 255), 0);
    const auto outgoing = render(1, 0, 0);
    draw.PlantFlags = 16u | (1u << 8u);
    const auto incoming = render(1, 0, 0);
    EXPECT_GT(std::count(outgoing.begin(), outgoing.end(), 255), 0);
    EXPECT_GT(std::count(incoming.begin(), incoming.end(), 255), 0);
    ASSERT_EQ(incoming.size(), still.size());
    ASSERT_EQ(outgoing.size(), still.size());
    for (size_t pixel = 0; pixel < still.size(); ++pixel)
        ASSERT_EQ(incoming[pixel] + outgoing[pixel], still[pixel]) << pixel;
    f.Device->DestroyBuffer(draw.RenderedLevels);

    // Dilation must not turn the card's dither holes into yellow flecks.
    // At a fixed distance every outgoing fragment carries the same weight.
    constexpr uint32_t cardPair = (96u << 24u) | (1u << 16u) | 0x100u | 255u;
    draw.RenderedLevels = upload(BufferUsage::Storage, std::array<uint32_t, 2>{255u, cardPair});
    draw.PlantFlags = 16u | 32u;
    const auto fading = render(1, 0, 0);
    ASSERT_EQ(fading.size(), still.size());
    for (size_t pixel = 0; pixel < still.size(); ++pixel)
        if (still[pixel])
            ASSERT_NEAR(fading[pixel], 255.0f * 31.0f / 127.0f, 1.0f) << pixel;
    f.Device->DestroyBuffer(draw.RenderedLevels);
    f.Device->DestroyBuffer(instances);
    f.Down();
}

// The mask draws the coverage of the outlined mesh: covered pixels full, bare pixels empty.
TEST(OutlineRenderingTests, TheMaskDrawsTheCoverageOfTheOutlinedMesh)
{
    OutlineFixture f;
    if (!f.Up())
        GTEST_SKIP() << "No Vulkan device available";
    QuadScenario s;
    FillOutlinedQuad(f, s, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f);
    ASSERT_EQ(s.Draws.size(), 1u);

    FramePools pools(f.Device.get());
    RenderGraph::RGFrame frame(f.Device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
    frame.BeginFrame(0);
    const RenderGraph::RGTexture mask =
        frame.ImportPersistentTexture("OutlineTest.Mask", TargetDesc(TextureFormat::R8_UNORM));
    OutlinePasses::OutlineMaskTargets targets{};
    targets.Mask = mask;
    targets.Samples = 1;
    targets.Viewport = Mathematics::RectInt{0, 0, static_cast<int32_t>(kExtent), static_cast<int32_t>(kExtent)};
    OutlinePasses::OutlineRenderer renderer;
    EXPECT_TRUE(renderer.DeclareMask(frame, targets, std::move(s.Draws), OutlinePasses::OutlinePalette{},
                                     SamplerHandle{}, "OutlineTest.Mask", Rendering::PassPhase::kPostProcess));
    frame.MarkOutput(mask);
    frame.Execute();
    f.Device->WaitForIdle();

    const std::vector<uint8_t> px =
        ReadTexture(*f.Device, frame.PhysicalTexture(mask), kExtent, kExtent, 1, ResourceState::ShaderResource);
    uint32_t covered = 0;
    uint32_t bare = 0;
    for (const uint8_t value : px)
        (value > 127 ? covered : bare)++;
    EXPECT_GT(covered, 0u) << "the quad covers no pixel";
    EXPECT_GT(bare, 0u) << "the quad covers the whole mask";
    EXPECT_GT(Channel(px, kExtent, 32, 32, 1), 127u) << "the quad covers its centre";
    EXPECT_LT(Channel(px, kExtent, 2, 2, 1), 128u) << "the corner is bare";
    f.Down();
}

// With a scene depth, the mask's green channel is the coverage in front of it: the half of the quad
// the near prepass quad hides carries no green. The composite then gives those edges the hidden
// strength and the visible edges the visible strength.
TEST(OutlineRenderingTests, TheVisibleChannelHidesWhatTheSceneDepthHides)
{
    OutlineFixture f;
    if (!f.Up())
        GTEST_SKIP() << "No Vulkan device available";
    QuadScenario s;
    FillOutlinedQuad(f, s, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f);
    ASSERT_EQ(s.Draws.size(), 1u);
    // Reverse-Z: clip depth 1 - z/2, so a nearer quad stores a larger depth than a farther one.
    const float reverseZ[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -0.5f, 0, 0, 0, 1, 1};
    s.Draws[0].ViewProjectionModel = Mathematics::Matrix4x4::FromColumnMajor(reverseZ);
    const GraphicsPipelineId depthPipeline = MakeDepthPipeline(*f.Device);
    ASSERT_TRUE(depthPipeline.IsValid());

    // The prepass draw: a quad nearer than the mask quad over the left half of the frame.
    const Rendering::MeshGPUHandle prepassMesh = RegisterQuad(f.Rs, -1.0f, 0.0f, -1.0f, 1.0f, 0.25f);
    const CameraData* camera = f.Rs.Views().FindCameraData(f.Cam);
    OutlineMaskDrawBuilder prepassBuilder(s.World, f.Rs, *camera);
    EXPECT_TRUE(prepassBuilder.AppendMesh(s.Entity, *s.World.GetComponent<Components::WorldTransform>(s.Entity),
                                           prepassMesh.id, false));
    const auto prepassDraws = prepassBuilder.TakeDraws();
    ASSERT_EQ(prepassDraws.size(), 1u);

    FramePools pools(f.Device.get());
    RenderGraph::RGFrame frame(f.Device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
    frame.BeginFrame(0);
    const RenderGraph::RGTexture mask =
        frame.ImportPersistentTexture("OutlineTest.Mask", TargetDesc(TextureFormat::R8G8_UNORM));
    const RenderGraph::RGTexture depth =
        frame.ImportPersistentTexture("OutlineTest.Depth", TargetDesc(TextureFormat::D32_FLOAT));
    const RenderGraph::RGTexture target =
        frame.ImportPersistentTexture("OutlineTest.Target", TargetDesc(TextureFormat::RGBA8_UNORM));

    // The prepass: the depth clears to far, then the near quad covers the left half.
    frame.AddPass("OutlineTest.DepthPrefill", Rendering::PassPhase::kEarlySetup,
                  [depth](RenderGraph::RGPassBuilder& p)
                  { p.AttachDepth(depth, {.Load = RenderGraph::RGLoadOp::Clear}); },
                  [prepassDraws, depthPipeline, reverseZ](RenderGraph::RGContext& context)
                  {
                      CommandList* cl = context.Cmd;
                      cl->SetPipeline(context.GetOrCreatePipelineVariant(depthPipeline));
                      cl->SetVertexBuffer(prepassDraws[0].CoreVertices);
                      cl->SetIndexBuffer(prepassDraws[0].Indices,
                                         static_cast<IndexType>(prepassDraws[0].IndexType));
                      PrefillPush push{};
                      std::memcpy(push.ViewProjectionModel, reverseZ, sizeof(push.ViewProjectionModel));
                      cl->SetPushConstants(push);
                      cl->SetViewport(0.0f, 0.0f, static_cast<float>(kExtent), static_cast<float>(kExtent));
                      cl->SetScissor(0, 0, kExtent, kExtent);
                      cl->DrawIndexed(prepassDraws[0].IndexCount, 1u, prepassDraws[0].FirstIndex,
                                     prepassDraws[0].VertexOffset, 0u);
                  });
    AddClearPass(frame, target, "OutlineTest.TargetClear");

    OutlinePasses::OutlineMaskTargets targets{};
    targets.Mask = mask;
    targets.Samples = 1;
    targets.SceneDepth = depth;
    targets.Viewport = Mathematics::RectInt{0, 0, static_cast<int32_t>(kExtent), static_cast<int32_t>(kExtent)};
    OutlinePasses::OutlineRenderer renderer;
    OutlinePasses::OutlineStyle style{};
    style.Color = ColorLinear{1.0f, 0.0f, 0.0f, 1.0f};
    style.Thickness = 2.0f;
    style.VisibleStrength = 1.0f;
    style.HiddenStrength = 0.25f;
    const SamplerHandle linearClamp = f.Rs.Textures().GetSampler(SamplerPreset::LinearClamp);
    EXPECT_TRUE(renderer.DeclareMask(frame, targets, std::move(s.Draws), OutlinePasses::OutlinePalette{},
                                     linearClamp, "OutlineTest.Mask", Rendering::PassPhase::kPostProcess));
    EXPECT_TRUE(renderer.DeclareComposite(frame, target, mask, style, linearClamp,
                                          "OutlineTest.Composite", Rendering::PassPhase::kPostProcess));
    frame.MarkOutput(target);
    frame.Execute();
    f.Device->WaitForIdle();

    // The quad spans columns 16..47; the prepass hides its columns below 32.
    const std::vector<uint8_t> maskPx = ReadTexture(*f.Device, frame.PhysicalTexture(mask), kExtent, kExtent, 2);
    EXPECT_GT(Channel(maskPx, kExtent, 24, 32, 2), 127u) << "the hidden half carries coverage";
    EXPECT_LT(Channel(maskPx, kExtent, 24, 32, 2, 1), 128u) << "the hidden half carries no visible channel";
    EXPECT_GT(Channel(maskPx, kExtent, 40, 32, 2), 127u) << "the visible half carries coverage";
    EXPECT_GT(Channel(maskPx, kExtent, 40, 32, 2, 1), 127u) << "the visible half carries green";

    // One texel outside the visible right edge takes the visible strength; one outside the hidden
    // left edge takes the hidden strength; inside the coverage the target stays its clear.
    const std::vector<uint8_t> targetPx = ReadTexture(*f.Device, frame.PhysicalTexture(target), kExtent, kExtent, 4);
    EXPECT_GT(Channel(targetPx, kExtent, 49, 32, 4), 200u) << "the visible edge takes the visible strength";
    EXPECT_GT(Channel(targetPx, kExtent, 15, 32, 4), 40u) << "the hidden edge takes the hidden strength";
    EXPECT_LT(Channel(targetPx, kExtent, 15, 32, 4), 100u) << "the hidden edge is a quarter of the visible one";
    EXPECT_EQ(Channel(targetPx, kExtent, 32, 32, 4), 0u) << "inside the coverage the target is untouched";
    f.Down();
}

// Equal strengths skip the depth test and the second channel: both edges take the same strength.
TEST(OutlineRenderingTests, EqualStrengthsDrawOneChannelAndOneStrength)
{
    OutlineFixture f;
    if (!f.Up())
        GTEST_SKIP() << "No Vulkan device available";
    QuadScenario s;
    FillOutlinedQuad(f, s, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f);
    ASSERT_EQ(s.Draws.size(), 1u);

    FramePools pools(f.Device.get());
    RenderGraph::RGFrame frame(f.Device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
    frame.BeginFrame(0);
    const RenderGraph::RGTexture mask =
        frame.ImportPersistentTexture("OutlineTest.Mask", TargetDesc(TextureFormat::R8_UNORM));
    const RenderGraph::RGTexture target =
        frame.ImportPersistentTexture("OutlineTest.Target", TargetDesc(TextureFormat::RGBA8_UNORM));
    AddClearPass(frame, target, "OutlineTest.TargetClear");
    OutlinePasses::OutlineMaskTargets targets{};
    targets.Mask = mask;
    targets.Samples = 1;
    targets.Viewport = Mathematics::RectInt{0, 0, static_cast<int32_t>(kExtent), static_cast<int32_t>(kExtent)};
    OutlinePasses::OutlineRenderer renderer;
    OutlinePasses::OutlineStyle style{};
    style.Color = ColorLinear{1.0f, 0.0f, 0.0f, 1.0f};
    style.Thickness = 2.0f;
    style.VisibleStrength = 1.0f;
    style.HiddenStrength = 1.0f;
    const SamplerHandle linearClamp = f.Rs.Textures().GetSampler(SamplerPreset::LinearClamp);
    EXPECT_TRUE(renderer.DeclareMask(frame, targets, std::move(s.Draws), OutlinePasses::OutlinePalette{},
                                     linearClamp, "OutlineTest.Mask", Rendering::PassPhase::kPostProcess));
    EXPECT_TRUE(renderer.DeclareComposite(frame, target, mask, style, linearClamp,
                                          "OutlineTest.Composite", Rendering::PassPhase::kPostProcess));
    frame.MarkOutput(target);
    frame.Execute();
    f.Device->WaitForIdle();

    const std::vector<uint8_t> targetPx = ReadTexture(*f.Device, frame.PhysicalTexture(target), kExtent, kExtent, 4);
    const uint8_t visibleEdge = Channel(targetPx, kExtent, 49, 32, 4);
    const uint8_t hiddenEdge = Channel(targetPx, kExtent, 15, 32, 4);
    EXPECT_GT(visibleEdge, 200u);
    EXPECT_LE(std::abs(static_cast<int>(visibleEdge) - static_cast<int>(hiddenEdge)), 2)
        << "equal strengths give both edges one strength";
    f.Down();
}

// The node registers as a per-view "Outline" type, refuses a bad blueprint, and declares the mask and
// composite passes only when the settings carry the effect and an entity carries Outlined.
TEST(OutlineRenderingTests, TheOutlineNodeDeclaresOnlyWithOutlinesAndSettings)
{
    RenderPipelineNodeRegistry registry;
    PipelineNodes::RegisterEngineNodeTypes(registry);
    const RenderPipelineNodeTypeInfo* info = registry.Find("Outline");
    ASSERT_NE(info, nullptr);
    EXPECT_TRUE(info->perView);
    auto node = info->factory();
    ASSERT_NE(node, nullptr);
    EXPECT_STREQ(node->GetTypeName(), "Outline");
    std::string error;
    EXPECT_FALSE(node->Initialize("Outline", R"({"output":)", &error));
    EXPECT_FALSE(error.empty());
    ASSERT_TRUE(node->Initialize("Outline", R"({"output":"LDRFinal"})", &error));

    OutlineFixture f;
    if (!f.Up())
        GTEST_SKIP() << "No Vulkan device available";
    QuadScenario s;
    FillOutlinedQuad(f, s, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f);
    ASSERT_EQ(s.Draws.size(), 1u);
    s.World.AddComponentImmediate(s.Entity, Components::Outlined{});
    f.Rs.Views().SetViewWorldId(f.View, s.World.GetWorldId());

    PostProcessSettings settings{};
    settings.OutlineColorR = 1.0f;
    settings.OutlineColorG = 1.0f;
    settings.OutlineColorB = 1.0f;
    settings.OutlineColorA = 1.0f;
    settings.OutlineThickness = 2.0f;
    settings.OutlineVisibleStrength = 1.0f;
    settings.OutlineHiddenStrength = 1.0f;
    f.Rs.SetWorldPostProcessSettings(s.World.GetWorldId(), settings);

    RenderPipelineBlueprint bp;
    bp.pipelineName = "OutlineNodeTest";
    {
        RenderPipelineBlueprint::Pass pass{};
        pass.id = "Outline";
        pass.type = "Outline";
        pass.enabled = true;
        pass.perView = true;
        pass.passJson = R"({"id":"Outline","type":"Outline","output":"View.Resolve"})";
        bp.passes.push_back(pass);
    }
    bp.outputs.push_back({"FinalColor", "View.Resolve"});
    RenderPipelineInstance instance(f.Rs, registry);
    instance.SetBlueprint(bp);
    const std::vector<Rendering::ViewDesc> views(f.Rs.Views().GetViews().begin(), f.Rs.Views().GetViews().end());

    // An active world: the node declares the mask and the composite, and the ring draws outside the quad.
    FramePools pools(f.Device.get());
    RenderGraph::RGFrame frame(f.Device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
    frame.BeginFrame(0);
    const RenderGraph::RGTexture target =
        frame.ImportPersistentTexture("OutlineTest.Target", TargetDesc(TextureFormat::RGBA8_UNORM));
    const std::vector<ViewTargetsRG> targets = {ViewTargetsRG{f.View, target, {}, target}};
    instance.Declare(frame, targets, views);
    frame.MarkOutput(target);
    frame.Execute();
    f.Device->WaitForIdle();
    const std::vector<uint8_t> targetPx = ReadTexture(*f.Device, frame.PhysicalTexture(target), kExtent, kExtent, 4);
    EXPECT_GT(Channel(targetPx, kExtent, 49, 32, 4), 200u) << "the node drew the outline";

    // The same world with the marker disabled declares nothing: no Outline pass reaches the graph.
    s.World.AddComponentImmediate(s.Entity, ECS::Disabled{});
    FramePools pools2(f.Device.get());
    RenderGraph::RGFrame frame2(f.Device.get(), &pools2.Persistent, &pools2.Transient, &pools2.Ring);
    frame2.BeginFrame(1);
    const RenderGraph::RGTexture target2 =
        frame2.ImportPersistentTexture("OutlineTest.Target2", TargetDesc(TextureFormat::RGBA8_UNORM));
    const std::vector<ViewTargetsRG> targets2 = {ViewTargetsRG{f.View, target2, {}, target2}};
    instance.Declare(frame2, targets2, views);
    frame2.MarkOutput(target2);
    frame2.Execute();
    f.Device->WaitForIdle();
    bool sawOutlinePass = false;
    for (size_t i = 0; i < frame2.Graph().PassCount(); ++i)
        if (std::string_view(frame2.Graph().PassName(static_cast<RenderGraph::RGPassId>(i))).find("Outline") !=
            std::string_view::npos)
            sawOutlinePass = true;
    EXPECT_FALSE(sawOutlinePass) << "a disabled marker declares no outline pass";
    f.Down();
}

// The effect extracts into the settings with the component's clamps, and the settings gate the effect.
TEST(OutlineRenderingTests, TheOutlineEffectExtractsWithClampsAndGatesTheSettings)
{
    const PostProcessEffectDescriptor* descriptor =
        PostProcessEffectRegistry::Find(ECS::GetComponentTypeId<Components::OutlineEffect>());
    ASSERT_NE(descriptor, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    Components::OutlineEffect effect{};
    effect.Color = ColorLinear{2.0f, -1.0f, 0.5f, 3.0f};
    effect.Thickness = 100.0f;
    effect.VisibleEdgeStrength = 2.0f;
    effect.HiddenEdgeStrength = -1.0f;
    world.AddComponentImmediate(entity, effect);

    PostProcessExtractedVolume extracted{};
    descriptor->Extract(world, entity, PostProcessExtractContext{}, extracted);
    EXPECT_FLOAT_EQ(extracted.Settings.OutlineColorR, 1.0f);
    EXPECT_FLOAT_EQ(extracted.Settings.OutlineColorG, 0.0f);
    EXPECT_FLOAT_EQ(extracted.Settings.OutlineColorB, 0.5f);
    EXPECT_FLOAT_EQ(extracted.Settings.OutlineColorA, 1.0f);
    EXPECT_FLOAT_EQ(extracted.Settings.OutlineThickness, 16.0f);
    EXPECT_FLOAT_EQ(extracted.Settings.OutlineVisibleStrength, 1.0f);
    EXPECT_FLOAT_EQ(extracted.Settings.OutlineHiddenStrength, 0.0f);
    EXPECT_TRUE(extracted.Settings.IsOutlineActive());

    PostProcessSettings off{};
    off.OutlineColorA = 1.0f;
    EXPECT_FALSE(off.IsOutlineActive()) << "both strengths at zero turn the effect off";
    off.OutlineVisibleStrength = 1.0f;
    EXPECT_TRUE(off.IsOutlineActive());
    off.OutlineColorA = 0.0f;
    EXPECT_FALSE(off.IsOutlineActive()) << "an alpha of zero hides the outline";
}

TEST(OutlineRenderingTests, TheOutlineNodeRequestsItsMaskAndCompositePipelinesAhead)
{
    OutlineFixture f;
    if (!f.Up())
        GTEST_SKIP() << "No Vulkan device available";

    std::atomic<uint32_t> dispatched{0};
    f.Device->SetPipelineBuildDispatcher(
        {.Dispatch = [&dispatched](std::function<void()>, PipelineBuildPriority)
         { dispatched.fetch_add(1u, std::memory_order_relaxed); }});

    PostProcessSettings settings{};
    settings.OutlineColorA = 1.0f;
    settings.OutlineVisibleStrength = 1.0f;
    settings.OutlineHiddenStrength = 0.3f;
    f.Rs.Views().SetViewPostProcessOverride(f.View, settings);

    {
        RenderPipelineNodeRegistry registry;
        PipelineNodes::RegisterEngineNodeTypes(registry);
        RenderPipelineBlueprint bp;
        bp.pipelineName = "OutlineWarmTest";
        RenderPipelineBlueprint::Pass outline;
        outline.id = "outline";
        outline.type = "Outline";
        outline.enabled = true;
        outline.perView = true;
        outline.passJson = "{}";
        outline.phase = Rendering::PassPhase::kPostProcess;
        bp.passes.push_back(outline);
        bp.outputs.push_back({"FinalColor", "View.Resolve"});

        RenderPipelineInstance instance(f.Rs, registry);
        instance.SetBlueprint(bp);

        FramePools pools(f.Device.get());
        RenderGraph::RGFrame frame(f.Device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
        frame.BeginFrame(0);
        const RenderGraph::RGTexture color =
            frame.ImportPersistentTexture("OutlineWarm.Color", TargetDesc(TextureFormat::RGBA8_UNORM));
        const RenderGraph::RGTexture depth =
            frame.ImportPersistentTexture("OutlineWarm.Depth", TargetDesc(TextureFormat::D32_FLOAT));
        const std::vector<ViewTargetsRG> targets = {ViewTargetsRG{f.View, color, depth, color}};
        ViewDesc vd{};
        vd.id = f.View;
        vd.cameraId = f.Cam;
        const std::vector<ViewDesc> views = {vd};
        instance.Declare(frame, targets, views);

        if (f.Device->BuildsPipelineRequestsOffCallingThread())
            EXPECT_GE(dispatched.load(), 5u) << "OutlineNode must request its mask and composite pipelines ahead";

        frame.MarkOutput(color);
        frame.Execute();
        f.Device->WaitForIdle();
    }

    f.Device->SetPipelineBuildDispatcher({});
    f.Down();
}

TEST(OutlineRenderingTests, TileClassifiedCompositeMatchesFullscreenAndEmitsOnlyActiveTiles)
{
    OutlineFixture f;
    if (!f.Up())
        GTEST_SKIP() << "No Vulkan device available";
    QuadScenario s;
    // Small centered quad (16x16 in a 64x64 viewport) leaves corner 8x8 tiles empty.
    FillOutlinedQuad(f, s, -0.25f, 0.25f, -0.25f, 0.25f, 0.5f);
    ASSERT_EQ(s.Draws.size(), 1u);

    const BufferHandle argsReadback = f.Device->CreateReadbackBuffer(16u, "OutlineTest.TileArgsReadback");
    ASSERT_TRUE(argsReadback.IsValid());

    FramePools pools(f.Device.get());
    RenderGraph::RGFrame frame(f.Device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
    frame.BeginFrame(0);
    const RenderGraph::RGTexture mask =
        frame.ImportPersistentTexture("OutlineTest.TileMask", TargetDesc(TextureFormat::R8_UNORM));
    const RenderGraph::RGTexture tiledTarget =
        frame.ImportPersistentTexture("OutlineTest.TiledTarget", TargetDesc(TextureFormat::RGBA8_UNORM));
    const RenderGraph::RGTexture fullTarget =
        frame.ImportPersistentTexture("OutlineTest.FullTarget", TargetDesc(TextureFormat::RGBA8_UNORM));
    const RenderGraph::RGBuffer argsReadbackRG = frame.ImportExternalBuffer("OutlineTest.ArgsReadback", argsReadback, 16u);
    AddClearPass(frame, tiledTarget, "OutlineTest.TiledClear");
    AddClearPass(frame, fullTarget, "OutlineTest.FullClear");

    OutlinePasses::OutlineMaskTargets targets{};
    targets.Mask = mask;
    targets.Samples = 1;
    targets.Viewport = Mathematics::RectInt{0, 0, static_cast<int32_t>(kExtent), static_cast<int32_t>(kExtent)};
    OutlinePasses::OutlineRenderer renderer;
    OutlinePasses::OutlineStyle style{};
    style.Color = ColorLinear{1.0f, 0.5f, 0.25f, 1.0f};
    style.Thickness = 2.0f;
    style.VisibleStrength = 1.0f;
    style.HiddenStrength = 1.0f;
    const SamplerHandle linearClamp = f.Rs.Textures().GetSampler(SamplerPreset::LinearClamp);
    EXPECT_TRUE(renderer.DeclareMask(frame, targets, std::move(s.Draws), OutlinePasses::OutlinePalette{},
                                     linearClamp, "OutlineTest.TileMask", Rendering::PassPhase::kPostProcess));

    RenderGraph::RGBuffer drawArgs{};
    EXPECT_TRUE(renderer.DeclareComposite(frame, tiledTarget, mask, style, linearClamp,
                                          "OutlineTest.TiledComposite", Rendering::PassPhase::kPostProcess, &drawArgs,
                                          false));
    ASSERT_TRUE(drawArgs.IsValid());
    EXPECT_TRUE(renderer.DeclareComposite(frame, fullTarget, mask, style, linearClamp,
                                          "OutlineTest.FullComposite", Rendering::PassPhase::kPostProcess, nullptr,
                                          true));

    frame.AddPass("OutlineTest.CopyTileArgs", Rendering::PassPhase::kPostProcess,
                  [drawArgs, argsReadbackRG](RenderGraph::RGPassBuilder& p)
                  {
                      p.Read(drawArgs, RenderGraph::RGBufferRead::CopySrc);
                      p.Write(argsReadbackRG, RenderGraph::RGBufferWrite::CopyDst);
                  },
                  [drawArgs, argsReadbackRG](RenderGraph::RGContext& ctx)
                  {
                      if (ctx.Cmd)
                          ctx.Cmd->CopyBuffer(ctx.GetBuffer(drawArgs), ctx.GetBuffer(argsReadbackRG), 16u);
                  });

    frame.MarkOutput(tiledTarget);
    frame.MarkOutput(fullTarget);
    frame.MarkOutput(argsReadbackRG);
    frame.Execute();
    f.Device->WaitForIdle();

    std::array<uint32_t, 4> indirectArgs{};
    if (const void* mapped = f.Device->MapBuffer(argsReadback))
    {
        std::memcpy(indirectArgs.data(), mapped, sizeof(indirectArgs));
        f.Device->UnmapBuffer(argsReadback);
    }
    f.Device->DestroyBuffer(argsReadback);

    constexpr uint32_t kTotalTiles = (kExtent / 8u) * (kExtent / 8u); // 64
    EXPECT_EQ(indirectArgs[0], 6u);
    EXPECT_GT(indirectArgs[1], 0u);
    EXPECT_LT(indirectArgs[1], kTotalTiles) << "corner background tiles must not be emitted";

    const std::vector<uint8_t> tiledPx =
        ReadTexture(*f.Device, frame.PhysicalTexture(tiledTarget), kExtent, kExtent, 4);
    const std::vector<uint8_t> fullPx =
        ReadTexture(*f.Device, frame.PhysicalTexture(fullTarget), kExtent, kExtent, 4);
    ASSERT_EQ(tiledPx.size(), fullPx.size());
    EXPECT_EQ(tiledPx, fullPx) << "tile-classified composite must match fullscreen composite byte-for-byte";
    // Right outline edge just outside [-0.25, +0.25] (x=40) must carry bright outline color.
    EXPECT_GT(Channel(tiledPx, kExtent, 41, 32, 4), 200u);
    f.Down();
}

TEST(OutlineRenderingTests, TileClassifiedCompositeEmitsZeroTilesForEmptyMask)
{
    OutlineFixture f;
    if (!f.Up())
        GTEST_SKIP() << "No Vulkan device available";

    const BufferHandle argsReadback = f.Device->CreateReadbackBuffer(16u, "OutlineTest.EmptyArgsReadback");
    ASSERT_TRUE(argsReadback.IsValid());

    FramePools pools(f.Device.get());
    RenderGraph::RGFrame frame(f.Device.get(), &pools.Persistent, &pools.Transient, &pools.Ring);
    frame.BeginFrame(0);
    const RenderGraph::RGTexture mask =
        frame.ImportPersistentTexture("OutlineTest.EmptyMask", TargetDesc(TextureFormat::R8_UNORM));
    const RenderGraph::RGTexture target =
        frame.ImportPersistentTexture("OutlineTest.EmptyTarget", TargetDesc(TextureFormat::RGBA8_UNORM));
    const RenderGraph::RGBuffer argsReadbackRG =
        frame.ImportExternalBuffer("OutlineTest.EmptyArgsReadback", argsReadback, 16u);
    AddClearPass(frame, mask, "OutlineTest.EmptyMaskClear");
    AddClearPass(frame, target, "OutlineTest.EmptyTargetClear");

    OutlinePasses::OutlineRenderer renderer;
    OutlinePasses::OutlineStyle style{};
    style.Color = ColorLinear{1.0f, 1.0f, 1.0f, 1.0f};
    style.Thickness = 2.0f;
    style.VisibleStrength = 1.0f;
    style.HiddenStrength = 1.0f;
    const SamplerHandle linearClamp = f.Rs.Textures().GetSampler(SamplerPreset::LinearClamp);
    RenderGraph::RGBuffer drawArgs{};
    EXPECT_TRUE(renderer.DeclareComposite(frame, target, mask, style, linearClamp, "OutlineTest.EmptyComposite",
                                          Rendering::PassPhase::kPostProcess, &drawArgs, false));
    ASSERT_TRUE(drawArgs.IsValid());

    frame.AddPass("OutlineTest.CopyEmptyTileArgs", Rendering::PassPhase::kPostProcess,
                  [drawArgs, argsReadbackRG](RenderGraph::RGPassBuilder& p)
                  {
                      p.Read(drawArgs, RenderGraph::RGBufferRead::CopySrc);
                      p.Write(argsReadbackRG, RenderGraph::RGBufferWrite::CopyDst);
                  },
                  [drawArgs, argsReadbackRG](RenderGraph::RGContext& ctx)
                  {
                      if (ctx.Cmd)
                          ctx.Cmd->CopyBuffer(ctx.GetBuffer(drawArgs), ctx.GetBuffer(argsReadbackRG), 16u);
                  });

    frame.MarkOutput(target);
    frame.MarkOutput(argsReadbackRG);
    frame.Execute();
    f.Device->WaitForIdle();

    std::array<uint32_t, 4> indirectArgs{};
    if (const void* mapped = f.Device->MapBuffer(argsReadback))
    {
        std::memcpy(indirectArgs.data(), mapped, sizeof(indirectArgs));
        f.Device->UnmapBuffer(argsReadback);
    }
    f.Device->DestroyBuffer(argsReadback);

    EXPECT_EQ(indirectArgs[0], 6u);
    EXPECT_EQ(indirectArgs[1], 0u);
    const std::vector<uint8_t> targetPx = ReadTexture(*f.Device, frame.PhysicalTexture(target), kExtent, kExtent, 4);
    for (uint32_t i = 0; i < kExtent * kExtent; ++i)
        EXPECT_EQ(targetPx[i * 4u], 0u);
    f.Down();
}
