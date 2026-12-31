#include "Assets/ModelAsset.h"
#include "Components/Rendering/PlanarReflection.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECSModules/Rendering/Systems/PlanarReflectionSystem.h"
#include "Engine/Rendering/PlanarReflectionFeature.h"
#include "Engine/Rendering/PlanarReflectionMath.h"
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "TestCameraEye.h"
#include "TestDeviceHelper.h"
#include "StagedTestPaths.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Engine/Rendering/Pipeline/Nodes/EngineNodeTypes.h"
#include "Engine/Rendering/Pipeline/Nodes/PlanarReflectionNode.h"
#include "Engine/Rendering/Pipeline/PipelineFrameResources.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/RenderGraph/RGResourcePool.h"
#include <gtest/gtest.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <limits>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
namespace
{
Rendering::CameraData TestCamera(bool ortho = false)
{
    Rendering::CameraData camera{};
    const auto v = glm::lookAtLH(glm::vec3(0, 2, -6), glm::vec3(0, 0, 0), glm::vec3(0, 1, 0));
    const auto p = ortho ? glm::orthoLH_ZO(-4.0f, 4.0f, -3.0f, 3.0f, 100.0f, 0.1f)
                         : glm::perspectiveLH_ZO(glm::radians(60.0f), 1.5f, 100.0f, 0.1f);
    const auto vp = p * v;
    camera.view = Mathematics::Matrix4x4(v);
    camera.proj = Mathematics::Matrix4x4(p);
    camera.viewProj = Mathematics::Matrix4x4(vp);
    camera.cameraPos.w = ortho ? 1.0f : 0.0f;
    SetCameraEye(camera, Mathematics::WorldPosition{0.0, 2.0, -6.0});
    return camera;
}
PlanarReflectionPlane Plane()
{
    PlanarReflectionPlane p;
    const glm::mat4 identity(1);
    EXPECT_TRUE(ResolvePlanarReflectionPlane(glm::value_ptr(identity), 7, {}, p));
    return p;
}
ECS::EntityHandle AddPlane(ECS::World& world)
{
    const auto e = world.CreateEntity();
    world.AddComponentImmediate(e, Components::PlanarReflection{});
    world.AddComponentImmediate(e, Components::WorldTransform{});
    return e;
}
}

TEST(PlanarReflectionRegistration, SharedEngineRegistryCreatesPerViewNode)
{
    Pipeline::RenderPipelineNodeRegistry registry;
    Pipeline::Nodes::RegisterEngineNodeTypes(registry);
    const auto* type = registry.Find("PlanarReflection");
    ASSERT_NE(type, nullptr);
    EXPECT_TRUE(type->perView);
    ASSERT_TRUE(type->factory);
    EXPECT_NE(type->factory(), nullptr);
}
TEST(PlanarReflectionRegistration, CompositeSupportsInPlaceGraphicsAfterCompute)
{
    const auto desc = Pipeline::Nodes::PlanarReflectionNode::CompositeTargetDesc(640,480);
    EXPECT_EQ(desc.width,640u); EXPECT_EQ(desc.height,480u);
    for (auto usage : {Rendering::TextureUsage::RenderTarget, Rendering::TextureUsage::ShaderResource,
                       Rendering::TextureUsage::UnorderedAccess})
        EXPECT_NE(desc.usage & static_cast<uint32_t>(usage),0u);
}

TEST(PlanarReflectionMath, ArbitraryPlaneReflectionIsAnInvolutionAndFixesPlanePoints)
{
    const glm::vec3 normal = glm::normalize(glm::vec3(1, 2, -3));
    const glm::vec4 plane(normal, -2.0f);
    const auto reflection = PlanarReflectionMatrix(plane);
    const glm::vec4 onPlane(normal * 2.0f, 1);
    EXPECT_LT(glm::length(reflection * onPlane - onPlane), 1e-5f);
    const glm::vec4 point(4, -2, 7, 1);
    EXPECT_NEAR(glm::dot(plane, reflection * point), -glm::dot(plane, point), 1e-5f);
    EXPECT_LT(glm::length(reflection * reflection * point - point), 1e-5f);
    EXPECT_NEAR(glm::determinant(reflection), -1.0f, 1e-5f);
}
TEST(PlanarReflectionMath, InverseTransposeNormalHandlesRotatedScaledParent)
{
    auto world = glm::translate(glm::mat4(1), glm::vec3(3, -2, 5));
    world = glm::rotate(world, 0.7f, glm::normalize(glm::vec3(1, 0, 1)));
    world = glm::scale(world, glm::vec3(4, 2, 7));
    world[2] += world[0] * 0.2f;
    PlanarReflectionPlane p;
    ASSERT_TRUE(ResolvePlanarReflectionPlane(glm::value_ptr(world), 1, {}, p));
    EXPECT_NEAR(glm::length(glm::vec3(p.Equation)), 1, 1e-6f);
    for (const auto local : {glm::vec4(0, 0, 0, 1), glm::vec4(.5f, 0, -.5f, 1)})
    {
        const auto position = world * local;
        EXPECT_NEAR(glm::dot(p.Equation, position), 0, 1e-5f);
        EXPECT_LT(glm::length(p.WorldToLocal * position - local), 1e-5f);
    }
}
TEST(PlanarReflectionMath, ReverseZClipsBelowPlaneForPerspectiveAndOrthographicCameras)
{
    for (bool ortho : {false, true})
    {
        SCOPED_TRACE(ortho);
        const auto main = TestCamera(ortho);
        Rendering::CameraData mirror{};
        ASSERT_TRUE(MakePlanarReflectionCamera(main, Plane(), mirror));
        EXPECT_NEAR(mirror.cameraPos[1], -2, 1e-6f);
        const auto vp = mirror.viewProj.GetGLM();
        const auto above = vp * glm::vec4(0, 1, 0, 1);
        const auto below = vp * glm::vec4(0, -.5f, 0, 1);
        EXPECT_GT(above.w, 0);
        EXPECT_GE(above.z, 0);
        EXPECT_LE(above.z, above.w);
        EXPECT_GT(below.z, below.w);
        // Mirror plane positions map to the same screen XY as the main view.
        const auto mainPoint = main.viewProj.GetGLM() * glm::vec4(1, 0, 0, 1);
        const auto mirrorPoint = vp * glm::vec4(1, 0, 0, 1);
        EXPECT_NEAR(mainPoint.x / mainPoint.w, mirrorPoint.x / mirrorPoint.w, 1e-6f);
        EXPECT_NEAR(mainPoint.y / mainPoint.w, mirrorPoint.y / mirrorPoint.w, 1e-6f);
    }
}
TEST(PlanarReflectionMath, RejectsBacksideCamerasSingularTransformsAndNonfiniteSettings)
{
    auto main = TestCamera();
    SetCameraEye(main, Mathematics::WorldPosition{0.0, -1.0, -6.0});
    Rendering::CameraData mirror{};
    EXPECT_FALSE(MakePlanarReflectionCamera(main, Plane(), mirror));
    glm::mat4 singular(0);
    PlanarReflectionPlane p;
    EXPECT_FALSE(ResolvePlanarReflectionPlane(glm::value_ptr(singular), 1, {}, p));
    glm::mat4 bad(1); bad[0][0] = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(ResolvePlanarReflectionPlane(glm::value_ptr(bad), 1, {}, p));
    Components::PlanarReflection settings;
    settings.ResolutionScale = std::numeric_limits<float>::infinity();
    const glm::mat4 identity(1);
    EXPECT_TRUE(ResolvePlanarReflectionPlane(glm::value_ptr(identity), 1, settings, p));
    EXPECT_FLOAT_EQ(p.Settings.ResolutionScale, 0.5f);
}
TEST(PlanarReflectionMath, BlurFollowsRoughnessAndCaptureResolution)
{
    EXPECT_FLOAT_EQ(PlanarReflectionBlurSigma(0, 0.5f), 0);
    EXPECT_NEAR(PlanarReflectionBlurSigma(0.35f, 0.5f), 0.735f, 1e-6f);
    EXPECT_NEAR(PlanarReflectionBlurSigma(0.35f, 1.0f), 1.47f, 1e-6f);
    EXPECT_FLOAT_EQ(PlanarReflectionBlurSigma(1, 1), 4);
}
TEST(PlanarReflectionMath, SharedOceanAndMirrorCameraHaveIdenticalConventions)
{
    const auto main = TestCamera();
    Rendering::CameraData ocean{}, mirror{};
    ASSERT_TRUE(MakeMirrorCaptureCamera(main, Plane().Equation, kPlanarClipBias, false, ocean));
    ASSERT_TRUE(MakePlanarReflectionCamera(main, Plane(), mirror));
    for (int i = 0; i < 16; ++i) EXPECT_FLOAT_EQ(ocean.viewProj.Data()[i], mirror.viewProj.Data()[i]);
    for (int i = 0; i < 4; ++i) EXPECT_FLOAT_EQ(ocean.cameraPos[i], mirror.cameraPos[i]);
}
TEST(PlanarReflectionMath, MirroredEyeAndRelativeProjectionKeepSubcentimeterPositionFarFromOrigin)
{
    auto main = TestCamera();
    const Mathematics::WorldPosition eye{125000.003, 2.003, -60000.007};
    for (int row = 0; row < 3; ++row)
        main.view[3][row] = static_cast<float>(
            -(main.view[0][row] * eye.X + main.view[1][row] * eye.Y + main.view[2][row] * eye.Z));
    main.viewProj = main.proj * main.view;
    SetCameraEye(main, eye);
    const auto inputEye = CameraEye(main);
    Rendering::CameraData reflected{};
    ASSERT_TRUE(MakeMirrorCaptureCamera(main, glm::vec4(0, 1, 0, 0), kPlanarClipBias, true, reflected));
    const auto observed = CameraEye(reflected);
    EXPECT_NEAR(observed.X, inputEye.X, 0.0002);
    EXPECT_NEAR(observed.Y, -inputEye.Y, 0.0002);
    EXPECT_NEAR(observed.Z, inputEye.Z, 0.0002);
    const auto relative = ViewRelativePoint(reflected, observed);
    const auto atEye = reflected.viewRel.GetGLM() * glm::vec4(relative.x, relative.y, relative.z, 1.0f);
    EXPECT_LT(glm::length(glm::vec3(atEye)), 0.0002f);
    const auto expected = reflected.proj * reflected.viewRel;
    for (int i = 0; i < 16; ++i)
        EXPECT_NEAR(reflected.viewProjRel.Data()[i], expected.Data()[i], 0.0002f);
}

TEST(PlanarReflectionMath, SharedShadowsPreserveSourceProjectionAndDepthAcrossOrigins)
{
    auto source = TestCamera();
    auto receiver = source;
    const auto moveEye = [](Rendering::CameraData& camera, const Mathematics::WorldPosition& eye)
    {
        for (int row = 0; row < 3; ++row)
            camera.view[3][row] = static_cast<float>(
                -(camera.view[0][row] * eye.X + camera.view[1][row] * eye.Y + camera.view[2][row] * eye.Z));
        camera.viewProj = camera.proj * camera.view;
        SetCameraEye(camera, eye);
    };
    moveEye(source, Mathematics::WorldPosition{100000.003, 2.001, -60000.007});
    moveEye(receiver, Mathematics::WorldPosition{-100000.004, 2.009, -60000.001});
    const auto origin = [](const Rendering::CameraData& c)
    {
        const auto p = SectorToWorld(CameraRenderOriginSector(c));
        return glm::vec3(p.x, p.y, p.z);
    };
    ShadowDataGPU data{};
    glm::mat4 light = glm::scale(glm::mat4(1), glm::vec3(.125f,.25f,.5f));
    for (auto& vp : data.shadowVP) vp = light;
    data.terrainShadowGrid0[0] = 20.0f;
    data.terrainShadowGrid0[1] = 30.0f;
    data.terrainShadowGrid0[2] = 40.0f;
    data.terrainShadowGrid0[3] = 50.0f;
    data.terrainShadowGrid3[2] = 60.0f;
    RebaseDirectionalShadowData(data,source,receiver);
    const auto originDelta = origin(receiver) - origin(source);
    EXPECT_FLOAT_EQ(data.terrainShadowGrid0[0], 20.0f - originDelta.x);
    EXPECT_FLOAT_EQ(data.terrainShadowGrid0[1], 30.0f - originDelta.z);
    EXPECT_FLOAT_EQ(data.terrainShadowGrid0[2], 40.0f - originDelta.x);
    EXPECT_FLOAT_EQ(data.terrainShadowGrid0[3], 50.0f - originDelta.z);
    EXPECT_FLOAT_EQ(data.terrainShadowGrid3[2], 60.0f - originDelta.y);
    const glm::vec3 world(100020,3,-60000);
    const auto expected = light * glm::vec4(world-origin(source),1);
    const auto actual = data.shadowVP[0].GetGLM() * glm::vec4(world-origin(receiver),1);
    EXPECT_LT(glm::length(actual-expected),1e-5f);
    const auto depth = Tests::ExactViewDepth(source, Mathematics::WorldPosition{world.x, world.y, world.z});
    EXPECT_NEAR(glm::dot(glm::make_vec4(data.ShadowReferenceDepth),glm::vec4(world-origin(receiver),1)),depth,1e-4f);
}
TEST(PlanarReflectionSystem, MirrorShaderTracksLightsInTheCapturedWorld)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    {
        RenderServices services;
        ASSERT_TRUE(services.Initialize(device.get()));
        auto& caps = const_cast<Rendering::RenderingDeviceCapabilities&>(device->GetCapabilities());
        const bool originalPreference = caps.prefersForwardShaderSpecialization;
        caps.prefersForwardShaderSpecialization = true;
        constexpr uint64_t kWorld = 12;
        MirrorCaptureView capture;
        capture.Camera = services.Views().AllocateCamera("Mirror");
        capture.View = services.Views().AllocateView("Mirror", capture.Camera);
        services.Views().SetViewWorldId(capture.View, kWorld);
        const auto withoutLocalLights = capture.ResolveForwardSpecialization(services, false);
        ASSERT_NE(withoutLocalLights, nullptr);
        ExtractedLight point{};
        point.type = Components::LightType::Point;
        services.SubmitLight(kWorld + 1, point);
        EXPECT_EQ(capture.ResolveForwardSpecialization(services, false), withoutLocalLights);
        services.SubmitLight(kWorld, point);
        const auto withLocalLights = capture.ResolveForwardSpecialization(services, false);
        ASSERT_NE(withLocalLights, nullptr);
        EXPECT_NE(withLocalLights, withoutLocalLights);
        caps.prefersForwardShaderSpecialization = false;
        EXPECT_EQ(capture.ResolveForwardSpecialization(services, false), nullptr);
        caps.prefersForwardShaderSpecialization = originalPreference;
        ReleaseMirrorCaptureView(services, capture);
    }
    device->Shutdown();
}

TEST(PlanarReflectionSystem, SharedCaptureTracksWorldMaskAndReleasesItsRegistryEntries)
{
    RenderServices services;
    MirrorCaptureView capture;
    Rendering::ViewDesc main{};
    main.worldId = 12; main.renderLayerMask = Rendering::RenderLayerMask{0xFu};
    main.cameraId = services.Views().AllocateCamera("MainMirrorTest");
    services.Views().SetCameraData(main.cameraId, TestCamera(), {0.25f, 543.0f});
    UpdateMirrorCaptureView(services,main,TestCamera(),0x5u,capture);
    const auto id = capture.View;
    auto* view = services.Views().FindViewDesc(id);
    ASSERT_NE(view,nullptr);
    EXPECT_FALSE(view->activeRenderPipeline);
    EXPECT_EQ(view->purpose,Rendering::ViewPurpose::UtilityCapture);
    ASSERT_NE(services.Views().FindPerView(id), nullptr);
    EXPECT_TRUE(services.Views().FindPerView(id)->SchedulesOwnWorldBucketer);
    EXPECT_EQ(view->worldId,12u);
    EXPECT_EQ(view->renderLayerMask.Bits,0x5u);
    const auto ranges = services.Views().FindCameraRanges(capture.Camera);
    EXPECT_FLOAT_EQ(ranges.Near, 0.25f);
    EXPECT_FLOAT_EQ(ranges.CullingRange, 543.0f);
    main.worldId = 13;
    UpdateMirrorCaptureView(services,main,TestCamera(),0x2u,capture);
    EXPECT_EQ(capture.View,id);
    EXPECT_EQ(services.Views().FindViewDesc(id)->worldId,13u);
    EXPECT_EQ(services.Views().FindViewDesc(id)->renderLayerMask.Bits,0x2u);
    ReleaseMirrorCaptureView(services,capture);
    EXPECT_EQ(capture.View,0u);
    EXPECT_EQ(services.Views().FindViewDesc(id),nullptr);
    EXPECT_EQ(services.Views().FindPerView(id), nullptr);
}
TEST(PlanarReflectionSystem, DisabledAndRemovedComponentsStopContributing)
{
    ECS::World world;
    const auto e = AddPlane(world);
    EXPECT_EQ(PlanarReflectionSystem::ResolvePlanes(world).size(), 1u);
    world.AddComponentImmediate(e, ECS::ComponentDisabled<Components::PlanarReflection>{});
    EXPECT_TRUE(PlanarReflectionSystem::ResolvePlanes(world).empty());
    world.RemoveComponentImmediate<ECS::ComponentDisabled<Components::PlanarReflection>>(e);
    world.AddComponentImmediate(e, ECS::Disabled{});
    EXPECT_TRUE(PlanarReflectionSystem::ResolvePlanes(world).empty());
    world.RemoveComponentImmediate<ECS::Disabled>(e);
    world.RemoveComponentImmediate<Components::PlanarReflection>(e);
    EXPECT_TRUE(PlanarReflectionSystem::ResolvePlanes(world).empty());
}
TEST(PlanarReflectionSystem, CapturesAreWorldScopedAndDoNotCreateProbeEnvironmentState)
{
    RenderServices services;
    PlanarReflectionSystem system(&services);
    ECS::World a, b;
    const auto e = AddPlane(a);
    AddPlane(b);
    system.Update(a, 0); system.Update(b, 0);
    auto* feature = services.GetFeature<PlanarReflectionFeature>();
    ASSERT_NE(feature, nullptr);
    Rendering::ViewDesc view{};
    view.worldId = a.GetWorldId();
    view.cameraId = services.Views().AllocateCamera("PlanarTestCamera");
    services.Views().SetCameraData(view.cameraId, TestCamera(), {0.1f, 100.0f});
    EXPECT_TRUE(feature->HasPlanes(view));
    a.AddComponentImmediate(e, ECS::ComponentDisabled<Components::PlanarReflection>{});
    system.Update(a, 0);
    EXPECT_FALSE(feature->HasPlanes(view));
    view.worldId = b.GetWorldId();
    EXPECT_TRUE(feature->HasPlanes(view));
    view.purpose = Rendering::ViewPurpose::UtilityCapture;
    EXPECT_FALSE(feature->HasPlanes(view));
    EXPECT_EQ(services.GetFeature<ImageBasedLightingFeature>(), nullptr);
}
TEST(PlanarReflectionSystem, PriorityBudgetIsDeterministic)
{
    RenderServices services;
    PlanarReflectionFeature feature;
    std::vector<PlanarReflectionPlane> planes;
    for (uint32_t i = 0; i < 7; ++i)
    {
        auto p = Plane(); p.EntityId = i; p.Settings.Priority = i / 2;
        planes.push_back(p);
    }
    feature.SyncWorld(services, 123, planes);
    Rendering::ViewDesc view{}; view.worldId = 123;
    view.cameraId = services.Views().AllocateCamera("PlanarTestCamera");
    services.Views().SetCameraData(view.cameraId, TestCamera(), {0.1f, 100.0f});
    const auto selected = feature.GetPlanes(view);
    ASSERT_EQ(selected.size(), 4u);
    EXPECT_EQ(selected[0].EntityId, 6u);
    EXPECT_EQ(selected[1].EntityId, 4u);
    EXPECT_EQ(selected[2].EntityId, 5u);
    EXPECT_EQ(selected[3].EntityId, 2u);
}

TEST(PlanarReflectionMath, VerticalMirrorClipsItsBackSide)
{
    const auto transform = glm::rotate(glm::mat4(1), glm::radians(-90.0f), glm::vec3(1, 0, 0));
    PlanarReflectionPlane plane;
    ASSERT_TRUE(ResolvePlanarReflectionPlane(glm::value_ptr(transform), 1, {}, plane));
    Rendering::CameraData reflected{};
    ASSERT_TRUE(MakePlanarReflectionCamera(TestCamera(), plane, reflected));
    EXPECT_NEAR(reflected.cameraPos[2], 6, 1e-5f);
    const auto vp = reflected.viewProj.GetGLM();
    const auto front = vp * glm::vec4(0, 1, -1, 1);
    const auto behind = vp * glm::vec4(0, 1, 1, 1);
    EXPECT_GT(front.w, 0);
    EXPECT_GE(front.z, 0);
    EXPECT_LE(front.z, front.w);
    EXPECT_GT(behind.z, behind.w);
}

namespace
{
using glm::vec2;
using glm::vec4;
using glm::abs;
using glm::clamp;
using glm::dot;
using glm::exp;
using glm::max;
using glm::min;
using glm::mix;
using glm::normalize;
using glm::smoothstep;
using glm::sqrt;
#include "../Modules/Rendering/Shaders/Includes/planar_reconstruction.glsl"
}

TEST(PlanarReflectionReconstruction, PreservesConstantHdrAndEmptyCapture)
{
    for (auto value : {vec4(0), vec4(1000, 80, 3, 1), vec4(2, 1, .5f, .25f)})
        for (int y = 0; y <= 8; ++y)
            for (int x = 0; x <= 8; ++x)
            {
                vec4 samples[16];
                std::fill(std::begin(samples), std::end(samples), value);
                const auto output = GE_PlanarReconstruct(samples, vec2(x, y) / 8.0f);
                for (int c = 0; c < 4; ++c)
                    EXPECT_NEAR(output[c], value[c], 2e-4f);
            }
}

TEST(PlanarReflectionReconstruction, SilhouetteCoverageRemainsPremultipliedWithoutHdrRinging)
{
    const vec4 foreground(500, 100, 20, 1);
    vec4 samples[16];
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            samples[y * 4 + x] = x + y >= 3 ? foreground : vec4(0);
    for (int y = 0; y <= 16; ++y)
        for (int x = 0; x <= 16; ++x)
        {
            const auto output = GE_PlanarReconstruct(samples, vec2(x, y) / 16.0f);
            EXPECT_GE(output.w, 0);
            EXPECT_LE(output.w, 1);
            for (int c = 0; c < 3; ++c)
            {
                EXPECT_GE(output[c], 0);
                EXPECT_LE(output[c], foreground[c]);
                EXPECT_NEAR(output[c], foreground[c] * output.w, foreground[c] * 1e-6f);
            }
        }
}

TEST(PlanarReflectionReconstruction, ReducesDiagonalStepErrorAgainstBilinear)
{
    double reconstructedError = 0, bilinearError = 0;
    for (float slope : {0.5f, 1.0f, 2.0f})
        for (float offset : {-0.3f, 0.0f, 0.3f})
            for (int y = -20; y <= 20; ++y)
                for (int x = -20; x <= 20; ++x)
                {
                    const vec2 position = vec2(x, y) / 4.0f;
                    const auto base = glm::floor(position);
                    const auto fraction = position - base;
                    vec4 samples[16];
                    for (int j = 0; j < 4; ++j)
                        for (int i = 0; i < 4; ++i)
                        {
                            const auto p = base + vec2(i - 1, j - 1);
                            samples[j * 4 + i] = vec4(p.y > slope * p.x + offset ? 1.0f : 0.0f);
                        }
                    // Integrate the analytic edge across a 4x-upscaled pixel.
                    float reference = 0;
                    for (int sy = 0; sy < 8; ++sy)
                        for (int sx = 0; sx < 8; ++sx)
                        {
                            auto p = position + ((vec2(sx, sy) + .5f) / 8.0f - .5f) * .25f;
                            reference += p.y > slope * p.x + offset ? 1.0f / 64.0f : 0.0f;
                        }
                    const float reconstructed = GE_PlanarReconstruct(samples, fraction).x;
                    const float bilinear = mix(mix(samples[5], samples[6], fraction.x),
                                               mix(samples[9], samples[10], fraction.x), fraction.y).x;
                    reconstructedError += (reconstructed - reference) * (reconstructed - reference);
                    bilinearError += (bilinear - reference) * (bilinear - reference);
                }
    EXPECT_LT(reconstructedError, bilinearError) << "reconstruction=" << reconstructedError
                                                << " bilinear=" << bilinearError;
}

TEST(PlanarReflectionBlur, PairedLinearSamplesReproduceNormalizedGaussian)
{
    for (float sigma : {0.25f, 0.75f, 1.0f, 2.0f, 4.0f})
    {
        const auto kernel = MakePlanarReflectionBlurKernel(sigma);
        ASSERT_LE(kernel.Count, 7u);
        float discrete[14]{};
        discrete[0] = kernel.Taps[0].y;
        for (uint32_t i = 1; i < kernel.Count; ++i)
        {
            const auto tap = kernel.Taps[i];
            const int left = static_cast<int>(std::floor(tap.x));
            const float fraction = tap.x - left;
            discrete[left] += tap.y * (1.0f - fraction);
            discrete[left + 1] += tap.y * fraction;
        }
        const int radius = static_cast<int>(std::ceil(3.0f * sigma));
        float total = 1;
        for (int i = 1; i <= radius; ++i) total += 2 * std::exp(-.5f * (i / sigma) * (i / sigma));
        float reconstructedTotal = discrete[0];
        for (int i = 0; i < 14; ++i)
        {
            const float expected = i <= radius ? std::exp(-.5f * (i / sigma) * (i / sigma)) / total : 0;
            EXPECT_NEAR(discrete[i], expected, 1e-6f);
            EXPECT_GE(discrete[i], 0);
            if (i > 0)
            {
                EXPECT_LE(discrete[i], discrete[i - 1] + 1e-6f);
                reconstructedTotal += 2 * discrete[i];
            }
        }
        EXPECT_NEAR(reconstructedTotal, 1, 1e-6f);
    }
    EXPECT_EQ(MakePlanarReflectionBlurKernel(0.75f).Count, 3u); // 5 fetches per axis
}
TEST(PlanarReflectionBlur, InvalidAndDisabledRadiiProduceIdentity)
{
    for (float sigma : {0.0f, -1.0f, std::numeric_limits<float>::infinity(),
                        std::numeric_limits<float>::quiet_NaN()})
    {
        const auto kernel = MakePlanarReflectionBlurKernel(sigma);
        EXPECT_EQ(kernel.Count, 1u);
        EXPECT_EQ(kernel.Taps[0].x, 0);
        EXPECT_EQ(kernel.Taps[0].y, 1);
    }
}

TEST(PlanarReflectionSystem, BudgetSelectsVisibleFrontFacingPlanesIndependentlyPerView)
{
    RenderServices services;
    PlanarReflectionFeature feature;
    std::vector<PlanarReflectionPlane> planes;
    const glm::mat4 transforms[] = {
        glm::translate(glm::mat4(1), glm::vec3(1000, 0, 0)),
        glm::translate(glm::mat4(1), glm::vec3(0, 0, -100)),
        glm::rotate(glm::mat4(1), glm::radians(180.0f), glm::vec3(1, 0, 0)),
        glm::translate(glm::mat4(1), glm::vec3(0, 4, 0)),
        glm::mat4(1)
    };
    for (uint32_t i = 0; i < std::size(transforms); ++i)
    {
        Components::PlanarReflection settings;
        settings.Priority = 10 - i;
        PlanarReflectionPlane plane;
        ASSERT_TRUE(ResolvePlanarReflectionPlane(glm::value_ptr(transforms[i]), i, settings, plane));
        planes.push_back(plane);
    }
    feature.SyncWorld(services, 123, planes);
    Rendering::ViewDesc first{};
    first.worldId = 123;
    first.cameraId = services.Views().AllocateCamera("FirstRoom");
    services.Views().SetCameraData(first.cameraId, TestCamera(), {0.1f, 100.0f});
    const auto selected = feature.GetPlanes(first);
    ASSERT_EQ(selected.size(), 1u);
    EXPECT_EQ(selected.front().EntityId, 4u);

    auto second = first;
    second.cameraId = services.Views().AllocateCamera("SecondRoom");
    auto camera = TestCamera();
    const auto view = glm::lookAtLH(glm::vec3(1000, 2, -6), glm::vec3(1000, 0, 0), glm::vec3(0, 1, 0));
    const auto viewProj = camera.proj.GetGLM() * view;
    camera.view = Mathematics::Matrix4x4(view);
    camera.viewProj = Mathematics::Matrix4x4(viewProj);
    SetCameraEye(camera, Mathematics::WorldPosition{1000.0, 2.0, -6.0});
    services.Views().SetCameraData(second.cameraId, camera, {0.1f, 100.0f});
    const auto otherRoom = feature.GetPlanes(second);
    ASSERT_EQ(otherRoom.size(), 1u);
    EXPECT_EQ(otherRoom.front().EntityId, 0u);
    EXPECT_EQ(feature.GetPlanes(first).front().EntityId, 4u);
    first.cameraId = 0;
    EXPECT_TRUE(feature.GetPlanes(first).empty());
}

TEST(PlanarReflectionOwnership, ShaderSetupUsesANamedOwnerFunction)
{
    const auto path = std::filesystem::path(__FILE__).parent_path().parent_path() /
        "Source/Engine/Rendering/Pipeline/Nodes/PlanarReflectionNode.cpp";
    std::ifstream file(path, std::ios::binary);
    const std::string source(std::istreambuf_iterator<char>(file), {});
    ASSERT_FALSE(source.empty());
    EXPECT_EQ(source.find("auto load ="), std::string::npos);
    EXPECT_NE(source.find("void LoadPlanarShader("), std::string::npos);
}

TEST(PlanarReflectionSelection, SelectsNearestVisibleVerticalMirrorsAndRespectsBoundsAndDistance)
{
    Rendering::CameraData camera{};
    const auto view = glm::lookAtLH(glm::vec3(0.0f, 1.5f, 0.0f), glm::vec3(0.0f, 1.5f, 10.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const auto proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(glm::radians(60.0f), 1.5f, 0.1f, 200.0f).GetGLM();
    camera.view = Mathematics::Matrix4x4(view);
    camera.proj = Mathematics::Matrix4x4(proj);
    camera.viewProj = Mathematics::Matrix4x4(proj * view);
    SetCameraEye(camera, Mathematics::WorldPosition{0.0, 1.5, 0.0});

    // Vertical mirrors facing -Z (toward the camera at origin): rotate local +Y to -Z (-90 deg around X).
    auto makeVerticalMirror = [](uint32_t id, glm::vec3 pos, Components::PlanarReflection settings) {
        glm::mat4 world = glm::translate(glm::mat4(1.0f), pos);
        world = glm::rotate(world, glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));
        world = glm::scale(world, glm::vec3(2.0f, 1.0f, 2.0f));
        PlanarReflectionPlane plane{};
        EXPECT_TRUE(ResolvePlanarReflectionPlane(glm::value_ptr(world), id, settings, plane));
        return plane;
    };

    std::vector<PlanarReflectionPlane> planes;
    // Farther mirror with lower EntityId (would have won under EntityId-only tie-breaking).
    planes.push_back(makeVerticalMirror(1, glm::vec3(0.0f, 1.5f, 18.0f), {}));
    // Nearest mirror with higher EntityId.
    planes.push_back(makeVerticalMirror(50, glm::vec3(0.0f, 1.5f, 4.0f), {}));
    // Mid-distance mirror capped out by MaxDistance.
    Components::PlanarReflection tooFar{};
    tooFar.MaxDistance = 5.0f;
    planes.push_back(makeVerticalMirror(2, glm::vec3(0.0f, 1.5f, 9.0f), tooFar));
    // Close mirror whose VisibilityBounds exclude the camera at origin.
    Components::PlanarReflection otherRoom{};
    otherRoom.UseVisibilityBounds = true;
    otherRoom.VisibilityBoundsMin = {5.0f, 0.0f, 0.0f};
    otherRoom.VisibilityBoundsMax = {10.0f, 4.0f, 10.0f};
    planes.push_back(makeVerticalMirror(3, glm::vec3(0.0f, 1.5f, 2.0f), otherRoom));
    // Close mirror whose VisibilityBounds include the camera.
    Components::PlanarReflection inRoom{};
    inRoom.UseVisibilityBounds = true;
    inRoom.VisibilityBoundsMin = {-3.0f, 0.0f, -3.0f};
    inRoom.VisibilityBoundsMax = {3.0f, 4.0f, 5.0f};
    planes.push_back(makeVerticalMirror(40, glm::vec3(0.5f, 1.5f, 6.0f), inRoom));

    const auto nearestOne = SelectVisiblePlanarReflections(camera, planes, 1);
    ASSERT_EQ(nearestOne.size(), 1u);
    EXPECT_EQ(nearestOne[0].EntityId, 50u);

    const auto allVisible = SelectVisiblePlanarReflections(camera, planes, 4);
    ASSERT_EQ(allVisible.size(), 3u);
    EXPECT_EQ(allVisible[0].EntityId, 50u);
    EXPECT_EQ(allVisible[1].EntityId, 40u);
    EXPECT_EQ(allVisible[2].EntityId, 1u);
}

TEST(PlanarReflectionMath, MaxRenderFarClampsReflectedProjectionFarPlane)
{
    Rendering::CameraData main{};
    const auto view = glm::lookAtLH(glm::vec3(0.0f, 1.5f, 0.0f), glm::vec3(0.0f, 1.5f, 10.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const auto proj = Mathematics::MakePerspectiveLH_ZO_ReverseZ(glm::radians(60.0f), 1.5f, 0.1f, 200.0f).GetGLM();
    main.view = Mathematics::Matrix4x4(view);
    main.proj = Mathematics::Matrix4x4(proj);
    main.viewProj = Mathematics::Matrix4x4(proj * view);
    SetCameraEye(main, Mathematics::WorldPosition{0.0, 1.5, 0.0});

    // Vertical mirror at z = 4 facing -Z (toward the camera at origin); reflected camera is at z = 8 looking toward -Z.
    glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.5f, 4.0f));
    world = glm::rotate(world, glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));

    PlanarReflectionPlane unclampedPlane{};
    ASSERT_TRUE(ResolvePlanarReflectionPlane(glm::value_ptr(world), 8, {}, unclampedPlane));
    Components::PlanarReflection clampedSettings{};
    clampedSettings.MaxRenderFar = 25.0f;
    PlanarReflectionPlane clampedPlane{};
    ASSERT_TRUE(ResolvePlanarReflectionPlane(glm::value_ptr(world), 9, clampedSettings, clampedPlane));

    Rendering::CameraData unclamped{}, clamped{};
    ASSERT_TRUE(MakePlanarReflectionCamera(main, unclampedPlane, unclamped));
    ASSERT_TRUE(MakePlanarReflectionCamera(main, clampedPlane, clamped));

    // Point at z = -4 is 12m in front of the reflected camera (inside both 25m and 200m far planes).
    const auto inside = clamped.viewProj.GetGLM() * glm::vec4(0.0f, 1.5f, -4.0f, 1.0f);
    EXPECT_GT(inside.w, 0.0f);
    EXPECT_GT(inside.z, 0.0f);
    EXPECT_LT(inside.z, inside.w);

    // Point at z = -40 is 48m in front of the reflected camera: visible in unclamped (200m) but clipped past far (z < 0) when clamped to 25m.
    const auto unclampedFar = unclamped.viewProj.GetGLM() * glm::vec4(0.0f, 1.5f, -40.0f, 1.0f);
    const auto clampedFar = clamped.viewProj.GetGLM() * glm::vec4(0.0f, 1.5f, -40.0f, 1.0f);
    EXPECT_GT(unclampedFar.w, 0.0f);
    EXPECT_GT(unclampedFar.z, 0.0f);
    EXPECT_GT(clampedFar.w, 0.0f);
    EXPECT_LT(clampedFar.z, 0.0f);
}

TEST(PlanarReflectionSystem, MirrorCaptureForwardsAndClearsPostProcessOverride)
{
    RenderServices services;
    MirrorCaptureView capture;
    Rendering::ViewDesc main{};
    main.worldId = 12u;
    main.renderLayerMask = Rendering::RenderLayerMask{0xFu};
    main.cameraId = services.Views().AllocateCamera("MainMirrorPpCamera");
    main.id = services.Views().AllocateView("MainMirrorPpView", main.cameraId);
    services.Views().SetCameraData(main.cameraId, TestCamera(), {0.25f, 543.0f});

    PostProcessSettings overrideSettings{};
    overrideSettings.ExposureCompensationEv = 2.5f;
    services.Views().SetViewPostProcessOverride(main.id, overrideSettings);

    UpdateMirrorCaptureView(services, main, TestCamera(), 0xFu, capture);
    const PostProcessSettings* forwarded = services.Views().FindViewPostProcessOverride(capture.View);
    ASSERT_NE(forwarded, nullptr);
    EXPECT_FLOAT_EQ(forwarded->ExposureCompensationEv, 2.5f);

    services.Views().ClearViewPostProcessOverride(main.id);
    UpdateMirrorCaptureView(services, main, TestCamera(), 0xFu, capture);
    EXPECT_EQ(services.Views().FindViewPostProcessOverride(capture.View), nullptr);

    ReleaseMirrorCaptureView(services, capture);
    services.Views().ReleaseView(main.id);
    services.Views().ReleaseCamera(main.cameraId);
}

TEST(PlanarReflectionSystem, DeclareMirrorCaptureWorldPublishesViewParams)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    class MirrorCaptureDeclareProbeNode final : public Pipeline::IRenderPipelineNode
    {
      public:
        explicit MirrorCaptureDeclareProbeNode(MirrorCaptureView& capture) : m_Capture(capture) {}

        const char* GetTypeName() const override { return "MirrorCaptureDeclareProbe"; }
        bool Initialize(std::string, std::string, std::string*) override { return true; }
        void DeclareForView(Pipeline::ViewDeclare& d) override
        {
            UpdateMirrorCaptureView(d.Services, d.View, TestCamera(), 0xFu, m_Capture);
            d.Services.Views().MarkViewExtracted(m_Capture.View, d.Frame.FrameIndex());
            d.Services.Views().MarkWorldExtracted(d.View.worldId, d.Frame.FrameIndex());
            PrepareMirrorCaptureView(d, m_Capture);

            Rendering::TextureDesc colorDesc{};
            colorDesc.width = 64u;
            colorDesc.height = 64u;
            colorDesc.depth = 1u;
            colorDesc.arrayLayers = 1u;
            colorDesc.mipLevels = 1u;
            colorDesc.sampleCount = 1u;
            colorDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::R16G16B16A16_FLOAT);
            colorDesc.usage =
                static_cast<uint32_t>(Rendering::TextureUsage::RenderTarget | Rendering::TextureUsage::ShaderResource);
            const auto color = d.Frame.CreateTexture("MirrorProbe.Color", colorDesc);

            Rendering::TextureDesc depthDesc = colorDesc;
            depthDesc.format = static_cast<uint32_t>(d.Services.GetDepthFormat());
            depthDesc.usage =
                static_cast<uint32_t>(Rendering::TextureUsage::DepthStencil | Rendering::TextureUsage::ShaderResource);
            const auto depth = d.Frame.CreateTexture("MirrorProbe.Depth", depthDesc);

            Declared = DeclareMirrorCaptureWorld(d, m_Capture, color, depth, {});
        }

        bool Declared = false;

      private:
        MirrorCaptureView& m_Capture;
    };

    {
        RenderServices services;
        ASSERT_TRUE(services.Initialize(device.get()));
        const auto mainCamera = services.Views().AllocateCamera("MirrorViewParamsMainCam");
        services.Views().SetCameraData(mainCamera, TestCamera(), {0.1f, 200.0f});
        const auto mainView = services.Views().AllocateView("MirrorViewParamsMainView", mainCamera);
        services.Views().SetViewWorldId(mainView, 7u);
        services.Views().SetViewRenderLayerMask(mainView, Rendering::RenderLayerMask::Default());
        PostProcessSettings pp{};
        pp.ExposureCompensationEv = 1.5f;
        services.Views().SetViewPostProcessOverride(mainView, pp);

        MirrorCaptureView capture{};
        MirrorCaptureDeclareProbeNode* probePtr = nullptr;
        Pipeline::RenderPipelineNodeRegistry registry;
        registry.Register(
            "MirrorCaptureDeclareProbe",
            [&] {
                auto node = std::make_unique<MirrorCaptureDeclareProbeNode>(capture);
                probePtr = node.get();
                return node;
            },
            true);

        Pipeline::RenderPipelineBlueprint bp;
        bp.pipelineName = "MirrorCaptureViewParamsProbe";
        Pipeline::RenderPipelineBlueprint::Pass pass;
        pass.id = "MirrorCaptureDeclareProbe";
        pass.type = "MirrorCaptureDeclareProbe";
        pass.enabled = true;
        pass.perView = true;
        pass.passJson = R"({"id":"MirrorCaptureDeclareProbe","type":"MirrorCaptureDeclareProbe"})";
        bp.passes.push_back(pass);

        Pipeline::RenderPipelineInstance instance(services, registry);
        instance.SetBlueprint(bp);
        Rendering::RenderGraph::RGResourcePool persistent(device.get());
        Rendering::RenderGraph::RGTransientPool transient(device.get());
        Rendering::RenderGraph::RGUploadRing ring(device.get(), 2u, 256u * 1024u);
        Rendering::RenderGraph::RGFrame frame(device.get(), &persistent, &transient, &ring);

        ASSERT_TRUE(device->BeginFrame());
        services.BeginWorldDrawFrame();
        services.BuildWorldBatchKeys();
        frame.BeginFrame(0u);
        const std::vector<Rendering::ViewDesc> views(services.Views().GetViews().begin(),
                                                     services.Views().GetViews().end());
        const std::vector<Pipeline::ViewTargetsRG> targets = {Pipeline::ViewTargetsRG{mainView, {}, {}, {}}};
        instance.Declare(frame, targets, views);

        ASSERT_NE(probePtr, nullptr);
        EXPECT_TRUE(probePtr->Declared);
        const Pipeline::PipelineFrameResources* resources = instance.FrameResourcesFor(&frame);
        ASSERT_NE(resources, nullptr);
        const auto viewParamsIt = resources->Buffers.find({capture.View, Pipeline::Names::Res::ViewParams});
        EXPECT_NE(viewParamsIt, resources->Buffers.end());
        if (viewParamsIt != resources->Buffers.end())
            EXPECT_TRUE(viewParamsIt->second.IsValid());

        frame.Execute();
        auto cmd = device->CreateCommandList(Rendering::IDevice::QueueType::Graphics);
        cmd->Begin();
        cmd->End();
        device->ExecuteCommandLists({cmd.get()});
        device->Present();
        device->WaitForIdle();
        ReleaseMirrorCaptureView(services, capture);
        services.Views().ReleaseView(mainView);
        services.Views().ReleaseCamera(mainCamera);
        services.Shutdown();
    }
    device->Shutdown();
}

TEST(PlanarReflectionSystem, ProceduralMeshRenderLayerMaskFiltersMirrorViews)
{
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";

    {
        RenderServices services;
        ASSERT_TRUE(services.Initialize(device.get()));
        Rendering::GPUScene* scene = services.GetGPUScene();
        ASSERT_NE(scene, nullptr);

        const std::filesystem::path shaderDir = TestPaths::StagedRenderingShadersDir();
        ASSERT_TRUE(std::filesystem::exists(shaderDir)) << "staged shader tree not found: " << shaderDir.string();
        const std::filesystem::path cacheRoot =
            std::filesystem::temp_directory_path() / ("ge_proc_layer_mask_" + GUID::Generate().ToString());
        std::filesystem::create_directories(cacheRoot);
        Rendering::MaterialBuildContext buildContext{};
        buildContext.AdapterShaderDir = shaderDir;
        buildContext.CacheRoot = cacheRoot;
        buildContext.IncludeDirs = {shaderDir};
        services.Materials().SetMaterialBuildContext(buildContext);

        ECS::World world;
        const auto mainCamera = services.Views().AllocateCamera("LayerFilterMainCam");
        services.Views().SetCameraData(mainCamera, TestCamera(), {0.1f, 200.0f});
        const auto viewLayer0 = services.Views().AllocateView("Layer0View", mainCamera);
        const auto viewLayer1 = services.Views().AllocateView("Layer1View", mainCamera);
        const auto viewLayer2 = services.Views().AllocateView("Layer2View", mainCamera);
        services.Views().SetViewWorldId(viewLayer0, world.GetWorldId());
        services.Views().SetViewWorldId(viewLayer1, world.GetWorldId());
        services.Views().SetViewWorldId(viewLayer2, world.GetWorldId());
        services.Views().SetViewRenderLayerMask(viewLayer0, Rendering::RenderLayerMask{1u << 0});
        services.Views().SetViewRenderLayerMask(viewLayer1, Rendering::RenderLayerMask{1u << 1});
        services.Views().SetViewRenderLayerMask(viewLayer2, Rendering::RenderLayerMask{1u << 2});

        auto mesh = std::make_shared<Mesh>();
        mesh->Name = "LayerFilterTriangle";
        mesh->Vertices.resize(3u);
        mesh->Vertices[1].Position[0] = 1.0f;
        mesh->Vertices[2].Position[1] = 1.0f;
        mesh->Indices = {0u, 1u, 2u};
        ProceduralMeshInstanceService::RecomputeSmoothNormals(*mesh);

        constexpr const char* kProvider = "LayerFilterUnitTestProvider";
        auto& svc = ProceduralMeshInstanceService::Get();
        const ECS::EntityHandle entitySingle = world.CreateEntity();
        const ECS::EntityHandle entityInstanced = world.CreateEntity();
        const ECS::EntityHandle entityZeroMask = world.CreateEntity();
        Components::WorldTransform wt{};

        const GUID matGuid = GUID::Generate();
        MaterialDocument matDoc = MaterialDocument::CreateDefaultPBR("LayerFilterMat");
        Material* mat = services.Materials().RegisterMaterialFromDocument(matGuid, matDoc);
        ASSERT_NE(mat, nullptr);
        services.Materials().FlushAsyncMaterialCompiles();
        ASSERT_TRUE(mat->GetGraphicsPipelineId().IsValid());
        ASSERT_NE(mat->GetGpuSceneMaterialIndex(), 0xFFFFFFFFu);

        services.BeginWorldDrawFrame();

        ProceduralMeshPayload singlePayload{};
        singlePayload.CpuMesh = mesh;
        singlePayload.GeometryRevision = 1u;
        singlePayload.RenderLayerMaskBits = 1u << 1;
        singlePayload.MaterialOverrideGuid = matGuid;
        svc.UpsertEntityMesh(kProvider, &services, world, entitySingle, wt, singlePayload);

        ProceduralMeshPayload instancedPayload{};
        instancedPayload.CpuMesh = mesh;
        instancedPayload.GeometryRevision = 2u;
        instancedPayload.RenderLayerMaskBits = 1u << 2;
        instancedPayload.MaterialOverrideGuid = matGuid;
        std::array<ProceduralInstanceTransform, 2> instData{};
        svc.UpsertEntityInstances(kProvider, &services, world, entityInstanced, instancedPayload, instData);

        ProceduralMeshPayload zeroMaskPayload{};
        zeroMaskPayload.CpuMesh = mesh;
        zeroMaskPayload.GeometryRevision = 3u;
        zeroMaskPayload.RenderLayerMaskBits = 0u;
        zeroMaskPayload.MaterialOverrideGuid = matGuid;
        svc.UpsertEntityMesh(kProvider, &services, world, entityZeroMask, wt, zeroMaskPayload);

        services.BuildWorldBatchKeys();
        auto& builder = services.GetWorldDrawBuilder();
        const auto subs0 = builder.GetSubmissions(viewLayer0);
        const auto subs1 = builder.GetSubmissions(viewLayer1);
        const auto subs2 = builder.GetSubmissions(viewLayer2);

        ASSERT_EQ(subs0.size(), 1u);
        EXPECT_EQ(subs0[0].renderLayerMask.Bits, Rendering::RenderLayerMask::Default().Bits);
        ASSERT_EQ(subs1.size(), 1u);
        EXPECT_EQ(subs1[0].renderLayerMask.Bits, 1u << 1);
        ASSERT_EQ(subs2.size(), 2u);
        EXPECT_EQ(subs2[0].renderLayerMask.Bits, 1u << 2);
        EXPECT_EQ(subs2[1].renderLayerMask.Bits, 1u << 2);

        const auto instances = scene->GetInstances();
        ASSERT_LT(subs0[0].instanceIndex, instances.size());
        EXPECT_EQ(instances[subs0[0].instanceIndex].renderLayerMask, Rendering::RenderLayerMask::Default().Bits);
        ASSERT_LT(subs1[0].instanceIndex, instances.size());
        EXPECT_EQ(instances[subs1[0].instanceIndex].renderLayerMask, 1u << 1);
        ASSERT_LT(subs2[0].instanceIndex, instances.size());
        EXPECT_EQ(instances[subs2[0].instanceIndex].renderLayerMask, 1u << 2);
        ASSERT_LT(subs2[1].instanceIndex, instances.size());
        EXPECT_EQ(instances[subs2[1].instanceIndex].renderLayerMask, 1u << 2);

        svc.ReleaseProvider(kProvider, &services);
        services.Views().ReleaseView(viewLayer0);
        services.Views().ReleaseView(viewLayer1);
        services.Views().ReleaseView(viewLayer2);
        services.Views().ReleaseCamera(mainCamera);
        services.Shutdown();
        std::error_code ec;
        std::filesystem::remove_all(cacheRoot, ec);
    }
    device->Shutdown();
}
