#include "../Source/Engine/Rendering/Decals/DecalProjection.h"
#include "Components/Rendering/DecalProjector.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SkinnedMeshRenderer.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/Pipeline/Nodes/DecalProjectorNode.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderServices.h"
#include "EngineTestShaderSetup.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include "Rendering/Core/RenderGraph/RGTransientPool.h"
#include "Rendering/Core/RenderGraph/RGUploadRing.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"

#include <gtest/gtest.h>

#include <format>
#include <memory>
#include <vector>

namespace GameEngine::Engine::Renderer
{
using namespace Mathematics;
using namespace ::GameEngine::Rendering;
using namespace ::GameEngine::Engine::Renderer::Pipeline;

TEST(DecalProjection, FadesFromTheAuthoredDistanceToTheDrawLimit)
{
    EXPECT_FLOAT_EQ(DecalDistanceFade(1000, 0, 0.5f), 1.0f);
    EXPECT_FLOAT_EQ(DecalDistanceFade(2, 8, 0.5f), 1.0f);
    EXPECT_FLOAT_EQ(DecalDistanceFade(6, 8, 0.5f), 0.5f);
    EXPECT_FLOAT_EQ(DecalDistanceFade(8, 8, 1), 0.0f);
    EXPECT_FLOAT_EQ(DecalDistanceFade(7, 8, 1), 1.0f);
}

TEST(DecalProjection, ClipsTheDrawToTheCameraViewport)
{
    const Rect viewport{20, 10, 160, 80};
    EXPECT_EQ(ProjectDecalBounds(Matrix4x4::Identity(), viewport), (Rect{60, 30, 80, 40}));
    EXPECT_TRUE(ProjectDecalBounds(Matrix4x4::Translation({4, 0, 0}), viewport).IsEmpty());
}

TEST(DecalProjection, CameraInsideTheProjectorCoversTheViewport)
{
    const auto projection = Matrix4x4::PerspectiveReverseZ(1.0f, 1.0f, 0.1f, 100.0f);
    const Rect viewport{0, 0, 64, 64};
    EXPECT_EQ(ProjectDecalBounds(projection, viewport), viewport);
    EXPECT_TRUE(ProjectDecalBounds(projection * Matrix4x4::Translation({0, 0, -2}), viewport).IsEmpty());
}

TEST(DecalProjection, ReconstructsLocalCoordinatesOnARotatedWall)
{
    const Rect viewport{0, 0, 128, 128};
    const auto camera = Matrix4x4::PerspectiveReverseZ(1.0f, 1.0f, 0.1f, 100.0f);
    Matrix4x4 wall;
    wall[0] = {2, 0, 0, 0};
    wall[1] = {0, 0, -0.5f, 0};
    wall[2] = {0, 4, 0, 0};
    wall[3] = {0, 0, 8, 1};
    Matrix4x4 clipToLocal;
    Rect bounds;
    ASSERT_TRUE(BuildDecalProjection(camera * wall, viewport, clipToLocal, bounds));
    const auto clip = camera.Transform({0.5f, -1.0f, 8.0f, 1});
    const auto local = clipToLocal.Transform({clip.x / clip.w, clip.y / clip.w, clip.z / clip.w, 1});
    EXPECT_NEAR(local.x / local.w, 0.25f, 1e-5f);
    EXPECT_NEAR(local.y / local.w, 0.0f, 1e-5f);
    EXPECT_NEAR(local.z / local.w, -0.25f, 1e-5f);
    wall[1] = {};
    EXPECT_FALSE(BuildDecalProjection(camera * wall, viewport, clipToLocal, bounds));
}

namespace
{
Mesh MakeSkinnedDecalTarget()
{
    Mesh mesh{};
    mesh.Vertices = {
        Vertex{{-0.25f, -0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        Vertex{{0.25f, -0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        Vertex{{0.0f, 0.25f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    mesh.Indices = {0u, 1u, 2u};
    mesh.Skinned = true;
    mesh.Joints0 = {0u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 2u, 0u, 0u, 0u};
    mesh.Weights0 = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f};
    mesh.Joints1 = {0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
    mesh.Weights1 = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    return mesh;
}

CameraData MakeLookAtCamera(const Vector3& eye, const Vector3& target)
{
    CameraData data{};
    data.cameraPos = Vector4(eye, 1.0f);
    data.view = MakeLookAtLH(eye, target, Vector3(0.0f, 1.0f, 0.0f));
    data.proj = MakePerspectiveLH_ZO_ReverseZ(1.0f, 1.0f, 0.1f, 100.0f);
    data.viewProj = data.proj * data.view;
    return Tests::TestCameraWithEye(data);
}
} // namespace

TEST(DecalProjection, MultiViewClippedMeshDecalsSurviveLaterViewsAndReuseGeometry)
{
    Rendering::Utils::SetShaderPathResolver(&Testing::EngineTestShaderPathResolver);
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    RenderServices rs;
    ASSERT_TRUE(rs.Initialize(device.get()));

    RenderPipelineNodeRegistry nodeRegistry;
    ASSERT_TRUE(nodeRegistry.RegisterNode<Nodes::DecalProjectorNode>("DecalProjector", true));

    RenderPipelineBlueprint bp;
    bp.pipelineName = "MultiViewDecalTest";
    {
        RenderPipelineBlueprint::Pass pass{};
        pass.id = "DecalProjector";
        pass.type = "DecalProjector";
        pass.enabled = true;
        pass.perView = true;
        pass.passJson = R"({"id":"DecalProjector","type":"DecalProjector"})";
        bp.passes.push_back(pass);
    }
    bp.outputs.push_back({"FinalColor", "View.Color"});

    RenderPipelineInstance instance(rs, nodeRegistry);
    instance.SetBlueprint(bp);

    ECS::World worldWithDecal;
    worldWithDecal.RegisterComponents<Components::WorldTransform, Components::DecalProjector,
                                      Components::MeshRenderer, Components::SkinnedMeshRenderer>();
    ECS::World emptyWorld;
    emptyWorld.RegisterComponents<Components::WorldTransform, Components::DecalProjector>();

    const GUID modelGuid = GUID::Generate();
    const Mesh targetMesh = MakeSkinnedDecalTarget();
    const MeshGPUHandle sourceHandle =
        rs.GetMeshGPURegistry().RegisterSubmesh({modelGuid, 0u}, targetMesh, /*retainCpuMesh=*/true);
    ASSERT_TRUE(sourceHandle.IsValid());

    const ECS::EntityHandle targetEntity = worldWithDecal.CreateEntity();
    Components::WorldTransform targetTransform{};
    targetTransform.Position = WorldPosition(0.0, 0.0, 5.0);
    targetTransform.Basis = Matrix3x3::Identity();
    worldWithDecal.AddComponentImmediate(targetEntity, targetTransform);
    Components::MeshRenderer meshRenderer{};
    meshRenderer.modelAssetGuid.Set(modelGuid);
    meshRenderer.meshId = 0u;
    meshRenderer.meshGpuHandleId = static_cast<uint32>(sourceHandle);
    meshRenderer.RenderLayers = RenderLayerMask::Default();
    worldWithDecal.AddComponentImmediate(targetEntity, meshRenderer);
    worldWithDecal.AddComponentImmediate(targetEntity, Components::SkinnedMeshRenderer{});

    const ECS::EntityHandle decalEntity = worldWithDecal.CreateEntity();
    Components::WorldTransform decalTransform{};
    decalTransform.Position = WorldPosition(0.0, 0.0, 5.0);
    decalTransform.Basis = Matrix3x3::Identity();
    worldWithDecal.AddComponentImmediate(decalEntity, decalTransform);
    Components::DecalProjector decal{};
    decal.Opacity = 1.0f;
    worldWithDecal.AddComponentImmediate(decalEntity, decal);

    const CameraId camA = rs.Views().AllocateCamera("DecalCamA");
    const CameraId camB = rs.Views().AllocateCamera("DecalCamB");
    const CameraId camEmpty = rs.Views().AllocateCamera("DecalCamEmpty");
    rs.Views().SetCameraData(camA, MakeLookAtCamera({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 5.0f}), {0.1f, 100.0f});
    rs.Views().SetCameraData(camB, MakeLookAtCamera({2.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 5.0f}), {0.1f, 100.0f});
    rs.Views().SetCameraData(camEmpty, MakeLookAtCamera({0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 5.0f}), {0.1f, 100.0f});

    const ViewId viewA = rs.Views().AllocateView("DecalViewA", camA);
    const ViewId viewB = rs.Views().AllocateView("DecalViewB", camB);
    const ViewId viewEmpty = rs.Views().AllocateView("DecalViewEmpty", camEmpty);
    rs.Views().SetViewWorldId(viewA, worldWithDecal.GetWorldId());
    rs.Views().SetViewWorldId(viewB, worldWithDecal.GetWorldId());
    rs.Views().SetViewWorldId(viewEmpty, emptyWorld.GetWorldId());
    rs.Views().SetViewRenderLayerMask(viewA, RenderLayerMask::Default());
    rs.Views().SetViewRenderLayerMask(viewB, RenderLayerMask::Default());
    rs.Views().SetViewRenderLayerMask(viewEmpty, RenderLayerMask::Default());

    RenderGraph::RGResourcePool persistentPool(device.get());
    RenderGraph::RGTransientPool transientPool(device.get());
    RenderGraph::RGUploadRing uploadRing(device.get(), 4u, 256u * 1024u);
    RenderGraph::RGFrame frame(device.get(), &persistentPool, &transientPool, &uploadRing);

    TextureDesc colorDesc{};
    colorDesc.width = 64u;
    colorDesc.height = 64u;
    colorDesc.mipLevels = 1u;
    colorDesc.arrayLayers = 1u;
    colorDesc.sampleCount = 1u;
    colorDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    colorDesc.usage = static_cast<uint32_t>(TextureUsage::RenderTarget | TextureUsage::ShaderResource);

    TextureDesc depthDesc{};
    depthDesc.width = 64u;
    depthDesc.height = 64u;
    depthDesc.mipLevels = 1u;
    depthDesc.arrayLayers = 1u;
    depthDesc.sampleCount = 1u;
    depthDesc.format = static_cast<uint32_t>(TextureFormat::D32_FLOAT);
    depthDesc.usage = static_cast<uint32_t>(TextureUsage::DepthStencil | TextureUsage::ShaderResource);

    const GUID runtimeDecalGuid = GUID::Derive(
        GUID::Null(),
        std::format("mesh-decal/runtime/{}/{}/{}", worldWithDecal.GetWorldId(), decalEntity.Bits(),
                    targetEntity.Bits()));

    auto declareViews = [&](uint64_t frameIndex, const std::vector<ViewId>& activeViews)
    {
        frame.BeginFrame(frameIndex);
        std::vector<ViewTargetsRG> targets;
        targets.reserve(activeViews.size());
        for (ViewId viewId : activeViews)
        {
            const std::string suffix = std::to_string(static_cast<uint32_t>(viewId));
            const auto color = frame.ImportPersistentTexture(("Decal.Color." + suffix).c_str(), colorDesc);
            const auto depth = frame.ImportPersistentTexture(("Decal.Depth." + suffix).c_str(), depthDesc);
            targets.push_back(ViewTargetsRG{viewId, color, depth, {}});
        }
        instance.Declare(frame, targets, rs.Views().GetViews());
    };

    // Frame 1: viewA acquires the clipped mesh decal, then viewEmpty has no decals.
    // viewEmpty must not unregister viewA's clipped mesh before viewA executes.
    declareViews(1u, {viewA, viewEmpty});
    const MeshGPUHandle handleAfterEmptyView = rs.GetMeshGPURegistry().FindHandle({runtimeDecalGuid, 0u});
    EXPECT_TRUE(handleAfterEmptyView.IsValid())
        << "a later view with no decals must not unregister an earlier view's clipped mesh decal";

    // Frame 2: viewA and viewB both see the same decal from different camera positions.
    // Both views must share the cached clipped mesh without re-hashing/replacing the submesh.
    const uint64_t hashesBeforeMultiView = rs.GetMeshGPURegistry().GetComputedContentHashCountForTest();
    declareViews(2u, {viewA, viewB});
    const MeshGPUHandle handleAfterBothViews = rs.GetMeshGPURegistry().FindHandle({runtimeDecalGuid, 0u});
    EXPECT_TRUE(handleAfterBothViews.IsValid());
    if (handleAfterEmptyView.IsValid())
        EXPECT_EQ(handleAfterBothViews, handleAfterEmptyView);
    EXPECT_EQ(rs.GetMeshGPURegistry().GetComputedContentHashCountForTest(), hashesBeforeMultiView)
        << "differing camera positions across views must not force a signature mismatch and re-register";

    // Frames 3-4: removing the decal cleans up the runtime submesh once no view acquires it.
    worldWithDecal.DestroyEntity(decalEntity);
    worldWithDecal.ProcessCommands();
    declareViews(3u, {viewA});
    declareViews(4u, {viewA});
    EXPECT_FALSE(rs.GetMeshGPURegistry().FindHandle({runtimeDecalGuid, 0u}).IsValid())
        << "an unused clipped mesh decal must still be unregistered on subsequent frames";

    rs.Shutdown();
    device->WaitForIdle();
    device->Shutdown();
}
}
