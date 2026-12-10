// ReflectionProbeSystem's no-probe-selected warning. Rejecting one probe is a routine
// outcome in a multi-probe scene (each probe covers its own room), so the diagnostic
// hangs off the selection OUTCOME: warn once when a frame ends with every enabled probe
// rejecting the active camera, latched until a probe is accepted again — never per probe,
// where any accepted probe clearing the latch spams a two-room scene every frame.
// The warning paths do not touch the device, so a bare RenderServices instance suffices
// (same seam as RenderServicesDrsModeTests). Only the installed probe source needs a device.

#include "Components/Rendering/Camera.h"
#include "Components/Rendering/ReflectionProbe.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/Light.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECSModules/Rendering/Systems/ReflectionProbeSystem.h"
#include "Engine/Rendering/IRenderFeature.h"
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SceneReflectionProbeEnvironmentSource.h"
#include "Engine/Rendering/SkyEnvironmentSource.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Rendering/Core/Device.h"
#include "Scene/SceneSchemaRegistry.h"
#include "TestDeviceHelper.h"

#include "Logger/CallbackSink.h"
#include "Logger/Logger.h"

#include <gtest/gtest.h>
#include <map>

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::Engine::Renderer;
using GameEngine::Mathematics::Vector3;
using GameEngine::Mathematics::WorldPosition;

namespace
{
// One coordinate of a world position, in meters from the world origin.
float Coordinate(const Mathematics::WorldPosition& position, int axis)
{
    return (position - Mathematics::WorldPosition{})[static_cast<std::size_t>(axis)];
}
// A render feature with one content digest per world, as the terrain and ocean features keep.
class ProbeContentFeature final : public IRenderFeature
{
  public:
    void SetContent(uint64_t worldId, uint64_t digest) { m_Content[worldId] = digest; }
    uint64_t ContentDigest(uint64_t worldId) const override
    {
        const auto it = m_Content.find(worldId);
        return it != m_Content.end() ? it->second : 0u;
    }

  private:
    std::map<uint64_t, uint64_t> m_Content;
};

} // namespace

TEST(ReflectionProbeSchema, InfluenceShapeRoundTripsThroughTheReflectedSchema)
{
    Scene::EnsureBuiltInSchemasRegistered();
    const auto* schema = Scene::SceneSchemaRegistry::Find("ReflectionProbe");
    ASSERT_NE(schema, nullptr);
    ECS::World world;
    for (const char* shape : {"Box", "Ellipsoid"})
    {
        SCOPED_TRACE(shape);
        const auto entity = world.CreateEntity();
        std::string error;
        ASSERT_TRUE(schema->ApplyProperty(world, entity, {}, "InfluenceShape", shape, &error)) << error;
        const auto expected = std::string_view(shape) == "Box"
            ? Components::ReflectionProbeInfluenceShape::Box
            : Components::ReflectionProbeInfluenceShape::Ellipsoid;
        ASSERT_NE(world.GetComponent<Components::ReflectionProbe>(entity), nullptr);
        EXPECT_EQ(world.GetComponent<Components::ReflectionProbe>(entity)->InfluenceShape, expected);

        std::vector<std::string> lines;
        schema->Serialize(world, entity, {}, lines);
        const auto restored = world.CreateEntity();
        bool wroteShape = false;
        for (const auto& line : lines)
        {
            EXPECT_EQ(line.find("BoxProjection"), std::string::npos);
            constexpr std::string_view prefix = "ReflectionProbe.InfluenceShape = ";
            if (line.starts_with(prefix))
            {
                wroteShape = true;
                ASSERT_TRUE(schema->ApplyProperty(world, restored, {}, "InfluenceShape",
                                                  std::string_view(line).substr(prefix.size()), &error)) << error;
            }
        }
        ASSERT_TRUE(wroteShape);
        ASSERT_NE(world.GetComponent<Components::ReflectionProbe>(restored), nullptr);
        EXPECT_EQ(world.GetComponent<Components::ReflectionProbe>(restored)->InfluenceShape, expected);
    }
}

namespace {
Components::WorldTransform MakeTransform(float x, float scale = 4.0f)
{
    Components::WorldTransform xf{};
    xf.Basis[0].x = scale;
    xf.Basis[1].y = scale;
    xf.Basis[2].z = scale;
    xf.Position = Mathematics::WorldPosition{x, 0.0, 0.0};
    return xf;
}
ECS::EntityHandle AddProbe(ECS::World& world, float x, uint32 priority = 0)
{
    const auto e = world.CreateEntity();
    Components::ReflectionProbe probe{};
    probe.Priority = priority;
    world.AddComponentImmediate(e, probe);
    world.AddComponentImmediate(e, MakeTransform(x));
    return e;
}

Components::WorldTransform MakeWorldTransform(const WorldPosition& position, const Vector3& scale)
{
    Components::WorldTransform xf{};
    xf.Basis[0].x = scale.x;
    xf.Basis[1].y = scale.y;
    xf.Basis[2].z = scale.z;
    xf.Position = position;
    return xf;
}

Components::WorldTransform MakeTransform(const Vector3& position, const Vector3& scale)
{
    return MakeWorldTransform(WorldPosition::FromVector3(position), scale);
}

// A probe volume centered at x, half-extent = scale / 2 on every axis.
ECS::EntityHandle AddProbe(ECS::World& world, float x, float scale, bool boxProjection)
{
    ECS::EntityHandle e = world.CreateEntity();
    Components::ReflectionProbe probe{};
    probe.BoxProjection = boxProjection;
    probe.BlendDistance = 0.0f; // hard edge: accept/reject only, no blend-zone weighting
    world.AddComponentImmediate(e, probe);
    world.AddComponentImmediate(e, MakeTransform(Vector3(x, 0.0f, 0.0f), Vector3(scale, scale, scale)));
    return e;
}
ECS::EntityHandle AddCamera(ECS::World& world, float x)
{
    ECS::EntityHandle e = world.CreateEntity();
    world.AddComponentImmediate(e, Components::Camera{});
    world.AddComponentImmediate(e, MakeTransform(Vector3(x, 0.0f, 0.0f), Vector3(1.0f, 1.0f, 1.0f)));
    return e;
}

void MoveCamera(ECS::World& world, ECS::EntityHandle camera, float x)
{
    auto* xf = world.GetComponentForWrite<Components::WorldTransform>(camera);
    ASSERT_NE(xf, nullptr);
    xf->Position.X = x;
}

void Drive(ReflectionProbeSystem& system, ECS::World& world, int frames)
{
    for (int i = 0; i < frames; ++i)
        system.Update(world, 0.016f);
}

// A box probe at the origin with the given scale (half-extents = scale / 2) and a camera at
// cameraPosition.
void AddBoxProbeAndCamera(ECS::World& world, const Vector3& scale, const Vector3& cameraPosition)
{
    ECS::EntityHandle probeEntity = world.CreateEntity();
    Components::ReflectionProbe probe{};
    probe.InfluenceShape = Components::ReflectionProbeInfluenceShape::Box;
    probe.BlendDistance = 0.0f;
    world.AddComponentImmediate(probeEntity, probe);
    world.AddComponentImmediate(probeEntity, MakeTransform(Vector3(), scale));

    ECS::EntityHandle cameraEntity = world.CreateEntity();
    world.AddComponentImmediate(cameraEntity, Components::Camera{});
    world.AddComponentImmediate(cameraEntity, MakeTransform(cameraPosition, Vector3(1.0f, 1.0f, 1.0f)));
}

// An entity placed by a Transform, as a scene load places it. Its WorldTransform is the identity with
// Version 0 until the hierarchy resolves it; `resolved` writes the Transform's pose with Version 1.
ECS::EntityHandle AddPlacedEntity(ECS::World& world, const Vector3& position, float scale, bool resolved)
{
    ECS::EntityHandle e = world.CreateEntity();
    Components::Transform local{};
    local.Basis[0].x = scale;
    local.Basis[1].y = scale;
    local.Basis[2].z = scale;
    local.Position = Mathematics::WorldPosition::FromVector3(position);
    world.AddComponentImmediate(e, local);
    if (!world.HasComponent<Components::WorldTransform>(e))
        world.AddComponentImmediate(e, Components::WorldTransform{});
    if (resolved)
    {
        Components::WorldTransform* xf = world.GetComponentForWrite<Components::WorldTransform>(e);
        xf->Position = local.Position;
        xf->Basis = local.Basis;
        xf->Version = 1u;
    }
    return e;
}

ECS::EntityHandle AddPlacedBoxProbe(ECS::World& world, float scale, bool resolved)
{
    ECS::EntityHandle e = AddPlacedEntity(world, Vector3(), scale, resolved);
    Components::ReflectionProbe probe{};
    probe.BoxProjection = true;
    probe.BlendDistance = 0.0f;
    world.AddComponentImmediate(e, probe);
    return e;
}

// Installs a probe source owned by `world`, as a probe selected on an earlier frame leaves it.
ImageBasedLightingFeature& InstallProbeSource(RenderServices& rs, const ECS::World& world)
{
    auto& feature = rs.EnsureFeature<ImageBasedLightingFeature>();
    auto source = std::make_unique<SceneReflectionProbeEnvironmentSource>(rs);
    SceneReflectionProbeEnvironmentDesc desc{};
    desc.WorldId = world.GetWorldId();
    source->SetProbe(desc);
    feature.SetEnvironmentSource(std::move(source));
    return feature;
}

// The far arm of the large-world tests: 300 km out on X and Z, where adjacent fp32 values are 31.25 mm apart.
constexpr double kFarFromOrigin = 300000.0;

WorldPosition Offset(double base, double x, double y, double z)
{
    return WorldPosition{base + x, y, base + z};
}

// A box probe with half-extents scale / 2, the given blend distance and the capture position moved by originOffset.
ECS::EntityHandle AddBoxProbeAt(ECS::World& world, const WorldPosition& center, float scale, float blendDistance,
                                const Vector3& originOffset)
{
    ECS::EntityHandle e = world.CreateEntity();
    Components::ReflectionProbe probe{};
    probe.BoxProjection = true;
    probe.BlendDistance = blendDistance;
    probe.OriginOffsetX = originOffset.x;
    probe.OriginOffsetY = originOffset.y;
    probe.OriginOffsetZ = originOffset.z;
    world.AddComponentImmediate(e, probe);
    world.AddComponentImmediate(e, MakeWorldTransform(center, Vector3(scale, scale, scale)));
    return e;
}

void AddCameraAt(ECS::World& world, const WorldPosition& eye)
{
    ECS::EntityHandle e = world.CreateEntity();
    world.AddComponentImmediate(e, Components::Camera{});
    world.AddComponentImmediate(e, MakeWorldTransform(eye, Vector3(1.0f, 1.0f, 1.0f)));
}

// One selection pass on `device`. Returns the description of the probe that the IBL feature captures, or nullopt.
std::optional<SceneReflectionProbeEnvironmentDesc> SelectOnce(Rendering::IDevice& device, ECS::World& world)
{
    RenderServices rs;
    if (!rs.Initialize(&device))
    {
        ADD_FAILURE() << "RenderServices did not initialize";
        return std::nullopt;
    }
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    std::optional<SceneReflectionProbeEnvironmentDesc> selected;
    if (const ImageBasedLightingFeature* feature = rs.GetFeature<ImageBasedLightingFeature>())
        if (const auto* source = dynamic_cast<const SceneReflectionProbeEnvironmentSource*>(feature->GetEnvironmentSource()))
            selected = source->GetProbe();
    rs.Shutdown();
    return selected;
}

struct TwoProbeSelection
{
    ECS::EntityHandle ProbeA;
    std::optional<SceneReflectionProbeEnvironmentDesc> Selected;
};

// Two box probes of equal priority with half-extents 4, around `base` on X and Z. The camera is 1.975 m from probe A
// along X and 1.98 m from probe B along Z, so A is nearer. 300 km out, the fp32 positions put A 2.0 m away and
// B 1.96875 m away.
TwoProbeSelection SelectBetweenTwoProbes(Rendering::IDevice& device, double base)
{
    ECS::World world;
    TwoProbeSelection result;
    result.ProbeA = AddBoxProbeAt(world, Offset(base, 0.0125, 2.0, 0.02), 8.0f, 0.0f, Vector3());
    AddBoxProbeAt(world, Offset(base, 1.9875, 2.0, 2.0), 8.0f, 0.0f, Vector3());
    AddCameraAt(world, Offset(base, 1.9875, 2.0, 0.02));
    result.Selected = SelectOnce(device, world);
    return result;
}

void ExpectSameVector(const Vector3& actual, const Vector3& expected)
{
    EXPECT_EQ(actual.x, expected.x);
    EXPECT_EQ(actual.y, expected.y);
    EXPECT_EQ(actual.z, expected.z);
}

// One box probe with half-extents 4, a blend distance of 1 m and a moved capture position. The camera is 3.49 m
// along X from the center, 0.51 m inside the blend zone.
std::optional<SceneReflectionProbeEnvironmentDesc> SelectInsideTheBlendZone(Rendering::IDevice& device, double base)
{
    ECS::World world;
    AddBoxProbeAt(world, Offset(base, 0.0125, 2.0, 0.02), 8.0f, 1.0f, Vector3(0.7f, -0.4f, 1.3f));
    AddCameraAt(world, Offset(base, 3.5025, 2.0, 0.02));
    return SelectOnce(device, world);
}

} // namespace

TEST(ReflectionProbeSystem, TwoRoomsRetainBothCapturesWhenCameraLeavesBothVolumes)
{
    ECS::World world;
    AddProbe(world, 0.0f);
    AddProbe(world, 10.0f);
    const auto camera = world.CreateEntity();
    world.AddComponentImmediate(camera, Components::Camera{});
    world.AddComponentImmediate(camera, MakeTransform(0.0f, 1.0f));
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* feature = rs.GetFeature<ImageBasedLightingFeature>();
    ASSERT_NE(feature, nullptr);
    ASSERT_EQ(feature->GetLocalProbeCount(world.GetWorldId()), 2u);
    const auto* first = feature->GetLocalProbeCapture(world.GetWorldId(), 0);
    const auto* second = feature->GetLocalProbeCapture(world.GetWorldId(), 1);
    world.GetComponentForWrite<Components::WorldTransform>(camera)->Position.X = 100.0f;
    for (int i = 0; i < 10; ++i) system.Update(world, 0.016f);
    EXPECT_EQ(feature->GetLocalProbeCapture(world.GetWorldId(), 0), first);
    EXPECT_EQ(feature->GetLocalProbeCapture(world.GetWorldId(), 1), second);
    EXPECT_FLOAT_EQ(feature->GetLocalProbeDesc(world.GetWorldId(), 0)->Intensity, 1.0f);
    EXPECT_FLOAT_EQ(feature->GetLocalProbeDesc(world.GetWorldId(), 1)->Intensity, 1.0f);
    EXPECT_EQ(feature->GetEnvironmentSource(), nullptr) << "local probes must not replace the global sky source";
}

TEST(ReflectionProbeSystem, PriorityReorderPreservesCaptureIdentity)
{
    ECS::World world;
    AddProbe(world, 0.0f);
    auto right = AddProbe(world, 10.0f);
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* feature = rs.GetFeature<ImageBasedLightingFeature>();
    const auto* rightCapture = feature->GetLocalProbeCapture(world.GetWorldId(), 1);
    world.GetComponentForWrite<Components::ReflectionProbe>(right)->Priority = 100;
    system.Update(world, 0.016f);
    EXPECT_EQ(feature->GetLocalProbeCapture(world.GetWorldId(), 0), rightCapture);
    EXPECT_EQ(feature->GetLocalProbeDesc(world.GetWorldId(), 0)->Priority, 100u);
}

TEST(ReflectionProbeSystem, WorldsAreIsolatedAndDisablingRemovesOnlyTheOwningProbe)
{
    ECS::World leftWorld, rightWorld, previewWorld;
    const auto left = AddProbe(leftWorld, 0.0f);
    AddProbe(rightWorld, 10.0f);
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(leftWorld, 0.016f);
    system.Update(rightWorld, 0.016f);
    auto* feature = rs.GetFeature<ImageBasedLightingFeature>();
    const auto* right = feature->GetLocalProbeCapture(rightWorld.GetWorldId(), 0);
    system.Update(previewWorld, 0.016f);
    leftWorld.AddComponentImmediate(left, ECS::ComponentDisabled<Components::ReflectionProbe>{});
    system.Update(leftWorld, 0.016f);
    EXPECT_EQ(feature->GetLocalProbeCount(leftWorld.GetWorldId()), 0u);
    EXPECT_EQ(feature->GetLocalProbeCount(previewWorld.GetWorldId()), 0u);
    EXPECT_EQ(feature->GetLocalProbeCapture(rightWorld.GetWorldId(), 0), right);
}

TEST(ReflectionProbeSystem, CapacityUsesPriorityAndStableEntityOrder)
{
    ECS::World world;
    AddProbe(world, 0.0f, 1);
    AddProbe(world, 10.0f, 2);
    AddProbe(world, 20.0f, 3);
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* feature = rs.GetFeature<ImageBasedLightingFeature>();
    ASSERT_EQ(feature->GetLocalProbeCount(world.GetWorldId()), 2u);
    EXPECT_EQ(feature->GetLocalProbeDesc(world.GetWorldId(), 0)->Priority, 3u);
    EXPECT_EQ(feature->GetLocalProbeDesc(world.GetWorldId(), 1)->Priority, 2u);
}

TEST(ReflectionProbeSystem, EllipsoidRetainsVolumeAndOffsetWithoutCamera)
{
    ECS::World world;
    auto entity = AddProbe(world, 7.0f);
    auto* probe = world.GetComponentForWrite<Components::ReflectionProbe>(entity);
    probe->InfluenceShape = Components::ReflectionProbeInfluenceShape::Ellipsoid;
    probe->OriginOffsetX = 0.5f;
    probe->BlendDistance = 0.75f;
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* feature = rs.GetFeature<ImageBasedLightingFeature>();
    auto* desc = feature->GetLocalProbeDesc(world.GetWorldId(), 0);
    ASSERT_NE(desc, nullptr);
    EXPECT_FALSE(desc->BoxProjection);
    EXPECT_FLOAT_EQ(desc->BoxHalfExtents[0], 2.0f);
    EXPECT_FLOAT_EQ(Coordinate(desc->BoxCenter, 0), 7.0f);
    EXPECT_FLOAT_EQ(Coordinate(desc->Position, 0), 7.5f);
    EXPECT_FLOAT_EQ(desc->BlendDistance, 0.75f);
}

TEST(ReflectionProbeSystem, ClosingAWorldReleasesItsCaptureViews)
{
    ECS::World world;
    AddProbe(world, 0.0f);
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* feature = rs.GetFeature<ImageBasedLightingFeature>();
    ASSERT_EQ(feature->GetLocalProbeCount(world.GetWorldId()), 1u);
    FeatureCullingContext culling{};
    feature->OnScheduleCulling(culling);
    // The next frame has no ECS registration for the closed world.
    feature->OnScheduleCulling(culling);
    EXPECT_EQ(feature->GetLocalProbeCount(world.GetWorldId()), 0u);
    EXPECT_TRUE(rs.Views().GetViews().empty());
}

TEST(ReflectionProbeSystem, MaterialEditsInvalidateOnceCaptureButBlendControlsDoNot)
{
    RenderServices rs;
    SceneReflectionProbeEnvironmentSource source(rs);
    SceneReflectionProbeEnvironmentDesc desc{};
    desc.WorldId = 1;
    desc.SourceKey = 1;
    desc.UpdateMode = SceneReflectionProbeUpdateMode::Once;
    source.SetProbe(desc);
    auto material = Material::TestFactory::Create(GUID::Null(), "Probe material", 16);
    Material::TestFactory::AddPropertyLayout(material, HashStringId("roughness"), 0, 4);
    const auto initial = source.InputDigest();
    desc.Intensity = 2;
    desc.BlendDistance = 3;
    desc.Priority = 7;
    source.SetProbe(desc);
    EXPECT_EQ(source.InputDigest(), initial);
    material.SetFloat(HashStringId("roughness"), 0.8f);
    EXPECT_NE(source.InputDigest(), initial);
    const auto edited = source.InputDigest();
    desc.CaptureEnvironment = true;
    source.SetProbe(desc);
    EXPECT_NE(source.InputDigest(), edited);
}

#include "Rendering/Core/CommandList.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "TestDeviceHelper.h"
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>

// Execute the production GLSL and the production EnvData upload together. This
// catches shader/CPU layout drift as well as the two-room blending behavior.
TEST(ReflectionProbeSystem, GpuWeightsBlendRoomsSkyPriorityAndCaptureReadiness)
{
#ifndef GE_RENDERER_REPO_ROOT
    GTEST_SKIP() << "Repository shader source unavailable";
#else
    using namespace GameEngine::Rendering;
    auto device = CreateVulkanDeviceFast();
    if (!device) GTEST_SKIP() << "No rendering device available";
    RenderServices rs;
    ImageBasedLightingFeature feature;
    ASSERT_TRUE(feature.Initialize(device.get()));
    SceneReflectionProbeEnvironmentDesc probes[2];
    for (uint32_t i = 0; i < 2; ++i)
    {
        auto& probe = probes[i];
        probe.WorldId = 1;
        probe.SourceKey = i + 1;
        const float x = i == 0 ? -2.0f : 2.0f;
        probe.BoxCenter = Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(x, 0.0f, 0.0f));
        // The capture is offset from the volume center on purpose.
        probe.Position = Mathematics::WorldPosition::FromVector3(Mathematics::Vector3(x, 0.5f, 0.0f));
        probe.BoxHalfExtents = Mathematics::Vector3(4.0f, 4.0f, 4.0f);
        probe.BlendDistance = 2.0f;
        probe.CaptureResolution = 32;
    }
    feature.UpdateLocalProbes(rs, 1, probes);
    for (uint32_t i = 0; i < 2; ++i)
    {
        auto* capture = const_cast<ImageBasedLightingFeature*>(feature.GetLocalProbeCapture(1, i));
        ASSERT_TRUE(capture->Initialize(device.get()));
        capture->SetLastBakedDigest(1); // completed-capture publication seam
    }
    const auto shaderDir = std::filesystem::path(GE_RENDERER_REPO_ROOT) / "Engine/Modules/Rendering/Shaders";
    ShaderProgramCompileRequest request{};
    request.debugName = "LocalProbeBlendGpuTest";
    request.baseDirectory = shaderDir;
    request.includeDirs = {shaderDir};
    request.cacheRoot = std::filesystem::temp_directory_path() / "ge-local-probe-gpu-tests";
    ShaderStageCompileSpec stage{};
    stage.stage = "cs";
    stage.sourcePath = shaderDir / "local_probe_test.comp";
    stage.inlineSource = R"GLSL(#version 450
#include "Includes/env_data_ubo.glsl"
#include "Includes/local_reflections.glsl"
layout(local_size_x=1) in;
layout(std430,set=0,binding=0) buffer Results { vec4 values[]; } result;
void main() {
    result.values[0] = vec4(GE_LocalProbeWeights(vec3(-4,0,0)), 0);
    result.values[1] = vec4(GE_LocalProbeWeights(vec3(0,0,0)), 0);
    result.values[2] = vec4(GE_LocalProbeWeights(vec3(4,0,0)), 0);
    result.values[3] = vec4(GE_LocalProbeWeights(vec3(5,0,0)), 0);
    result.values[4] = vec4(GE_LocalProbeWeights(vec3(7,0,0)), 0);
    result.values[5] = vec4(GE_ProbeReflectionDirection(LocalProbes.localProbes[0], vec3(-3,0,0), vec3(1,0,0)), 0);
    GE_LocalProbeData p = LocalProbes.localProbes[0];
    p.halfExtentsProjection = vec4(4,2,1,0);
    p.control.z = 2u;
    p.axisX = vec4(0,0,1,0); p.axisZ = vec4(-1,0,0,0);
    result.values[6] = vec4(GE_ProbeInfluence(p, p.centerBlend.xyz + vec3(0,0,3)),
                            GE_ProbeInfluence(p, p.centerBlend.xyz + vec3(0,0,3.5)),
                            GE_ProbeInfluence(p, p.centerBlend.xyz + vec3(1.1,0,0)), 0);
})GLSL";
    request.stages.push_back(stage);
    ShaderProgramCompileResult compiled{};
    std::string error;
    ASSERT_TRUE(ShaderCompileService::CompileProgramToCache(request, device->PreferredShaderSource(), compiled, &error)) << error;
    PipelineDesc pipelineDesc{};
    pipelineDesc.type = PipelineType::Compute;
    pipelineDesc.computeShader = compiled.stageBytes.at("cs");
    DescriptorSetLayoutDesc layout{};
    auto binding = [&](uint32_t index, DescriptorType type) {
        DescriptorBinding desc{};
        desc.binding = index; desc.type = type; desc.count = 1; desc.shaderStages = kShaderStageCompute;
        layout.bindings.push_back(desc);
    };
    binding(0, DescriptorType::StorageBuffer);
    binding(21, DescriptorType::UniformBuffer);
    binding(69, DescriptorType::UniformBuffer);
    for (uint32_t i = 62; i <= 65; ++i) binding(i, DescriptorType::CombinedImageSampler);
    pipelineDesc.descriptorSetLayouts.push_back(layout);
    const auto pipeline = device->CreatePipeline(pipelineDesc);
    ASSERT_TRUE(pipeline.IsValid());
    constexpr size_t bytes = 7 * 4 * sizeof(float);
    BufferDesc outputDesc{};
    outputDesc.size = bytes;
    outputDesc.usage = static_cast<uint32_t>(BufferUsage::Storage);
    outputDesc.memoryUsage = BufferMemoryUsage::Readback;
    outputDesc.flags = BufferCreateFlags::PersistentlyMapped;
    const auto output = device->CreateBuffer(outputDesc);
    ASSERT_TRUE(output.IsValid());
    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    const auto set = device->CreateDescriptorSet(setDesc);
    ASSERT_TRUE(set.IsValid());
    DescriptorSetUpdate outputBinding{};
    outputBinding.binding = 0;
    outputBinding.type = DescriptorType::StorageBuffer;
    outputBinding.buffers = {output}; outputBinding.bufferOffsets = {0}; outputBinding.bufferRanges = {bytes};
    device->UpdateDescriptorSet(set, outputBinding);
    for (uint32_t i = 62; i <= 65; ++i)
        device->UpdateCombinedImageSamplerBinding(set, i, feature.GetSet().diffuseEnvView, feature.GetCubeSampler());

    auto run = [&]() {
        DescriptorSetUpdate envBinding{};
        envBinding.binding = 21; envBinding.type = DescriptorType::UniformBuffer;
        envBinding.buffers = {feature.UploadEnvData(device.get(), 1)};
        envBinding.bufferOffsets = {0}; envBinding.bufferRanges = {ImageBasedLightingFeature::kEnvDataBytes};
        device->UpdateDescriptorSet(set, envBinding);
        DescriptorSetUpdate localProbesBinding{};
        localProbesBinding.binding = 69; localProbesBinding.type = DescriptorType::UniformBuffer;
        localProbesBinding.buffers = {feature.UploadLocalProbesData(device.get(), 1)};
        localProbesBinding.bufferOffsets = {0};
        localProbesBinding.bufferRanges = {ImageBasedLightingFeature::kLocalProbesBytes};
        device->UpdateDescriptorSet(set, localProbesBinding);
        auto commands = device->CreateCommandList(IDevice::QueueType::Compute);
        commands->Begin(); commands->SetPipeline(pipeline); commands->BindDescriptorSet(0, set, pipeline);
        commands->Dispatch(1,1,1); commands->End();
        device->ExecuteCommandLists({commands.get()}); device->WaitForIdle();
        std::array<std::array<float,4>,7> values{};
        auto* mapped = device->MapBuffer(output);
        EXPECT_NE(mapped, nullptr);
        if (mapped) std::memcpy(values.data(), mapped, bytes);
        device->UnmapBuffer(output);
        return values;
    };
    auto equal = run();
    const float expected[5][3] = {{1,0,0}, {0.5f,0.5f,0}, {0,1,0}, {0,0.5f,0.5f}, {0,0,1}};
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 3; ++j) EXPECT_NEAR(equal[i][j], expected[i][j], 1e-5f) << i << "," << j;
    EXPECT_NEAR(equal[5][0], 4.0f / std::sqrt(16.25f), 1e-5f);
    EXPECT_NEAR(equal[5][1], -0.5f / std::sqrt(16.25f), 1e-5f);
    EXPECT_NEAR(equal[6][0], 1.0f, 1e-5f);
    EXPECT_NEAR(equal[6][1], 0.5f, 1e-5f);
    EXPECT_NEAR(equal[6][2], 0.0f, 1e-5f);

    probes[0].Priority = 0xFFFFFFFFu; // preserve full integer priority in the UBO
    feature.UpdateLocalProbes(rs, 1, probes);
    auto priority = run();
    EXPECT_NEAR(priority[1][0], 1.0f, 1e-5f);
    EXPECT_NEAR(priority[1][1], 0.0f, 1e-5f);
    const_cast<ImageBasedLightingFeature*>(feature.GetLocalProbeCapture(1, 0))->SetLastBakedDigest(0);
    auto pending = run();
    EXPECT_NEAR(pending[0][2], 1.0f, 1e-5f) << "a pending capture leaves sky coverage";
    EXPECT_NEAR(pending[1][1], 1.0f, 1e-5f) << "a pending high-priority probe must not hide a completed lower-priority probe";
    device->DestroyDescriptorSet(set);
    device->DestroyPipeline(pipeline);
    device->DestroyBuffer(output);
#endif
}


TEST(ReflectionProbeSystem, ProjectionBoundsDoNotChangeInfluenceBounds)
{
    ECS::World world;
    auto entity = AddProbe(world, 5.0f);
    auto* probe = world.GetComponentForWrite<Components::ReflectionProbe>(entity);
    probe->InfluenceShape = Components::ReflectionProbeInfluenceShape::Box;
    probe->ProjectionScaleX = 2;
    probe->ProjectionOffsetZ = 3;
    probe->OriginOffsetY = 0.5f;
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* feature = rs.GetFeature<ImageBasedLightingFeature>();
    const auto* desc = feature->GetLocalProbeDesc(world.GetWorldId(), 0);
    ASSERT_NE(desc, nullptr);
    EXPECT_TRUE(desc->BoxProjection);
    EXPECT_EQ(desc->InfluenceShape, 1u);
    EXPECT_FLOAT_EQ(desc->BoxHalfExtents[0], 2);
    EXPECT_FLOAT_EQ(desc->ProjectionHalfExtents[0], 4);
    EXPECT_FLOAT_EQ(Coordinate(desc->ProjectionCenter, 2), 3);
    EXPECT_FLOAT_EQ(Coordinate(desc->BoxCenter, 2), 0);
    EXPECT_FLOAT_EQ(Coordinate(desc->Position, 1), 0.5f);
    EXPECT_GT(desc->InfluenceRadius, 6.0f) << "Capture range must include the projection room's walls";
    probe = world.GetComponentForWrite<Components::ReflectionProbe>(entity);
    probe->InfluenceShape = Components::ReflectionProbeInfluenceShape::Ellipsoid;
    system.Update(world, 0.016f);
    desc = feature->GetLocalProbeDesc(world.GetWorldId(), 0);
    EXPECT_EQ(desc->InfluenceShape, 2u);
    EXPECT_FLOAT_EQ(desc->BoxHalfExtents[0], 2);
}

TEST(ReflectionProbeSystem, MovingGeometryInvalidatesOnlyIntersectingCaptureRanges)
{
    ECS::World world;
    AddProbe(world, 0);
    AddProbe(world, 20);
    const auto wall = world.CreateEntity();
    world.AddComponentImmediate(wall, Components::MeshRenderer{});
    world.AddComponentImmediate(wall, Components::LocalBounds{});
    world.AddComponentImmediate(wall, MakeTransform(0, 1));
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* ibl = rs.GetFeature<ImageBasedLightingFeature>();
    auto digest = [&](uint32_t index) { return ibl->GetLocalProbeDesc(world.GetWorldId(), index)->SceneEditDigest; };
    auto west = digest(0), east = digest(1);
    world.GetComponentForWrite<Components::WorldTransform>(wall)->Position.X = 1;
    system.Update(world, 0.016f);
    EXPECT_NE(digest(0), west);
    EXPECT_EQ(digest(1), east);
    west = digest(0);
    world.GetComponentForWrite<Components::WorldTransform>(wall)->Position.X = 20;
    system.Update(world, 0.016f);
    EXPECT_NE(digest(0), west) << "Removing a wall from the old room changes that room's capture";
    EXPECT_NE(digest(1), east) << "Entering the new room invalidates its capture too";
}

TEST(ReflectionProbeSystem, MaterialVersionsAndLightEditsRefreshStaticCaptures)
{
    ECS::World world;
    AddProbe(world, 0);
    AddProbe(world, 20);
    RenderServices rs;
    rs.Materials().Registry().SeedTextureSlotDefaults(0, 0, 0);
    const GUID materialId = GUID::Generate();
    MaterialDocument document{};
    document.materialName = "Probe wall";
    document.lightingModel = "StandardPBR";
    auto* material = rs.Materials().Registry().Register(materialId, document);
    ASSERT_NE(material, nullptr);
    Material::TestFactory::AddPropertyLayout(*material, HashStringId("probe_test_value"), 0, 4);
    auto wall = world.CreateEntity();
    Components::MeshRenderer mesh{};
    mesh.materialAssetGuid.Set(materialId);
    world.AddComponentImmediate(wall, mesh);
    world.AddComponentImmediate(wall, Components::LocalBounds{});
    world.AddComponentImmediate(wall, MakeTransform(0, 1));
    auto sun = world.CreateEntity();
    world.AddComponentImmediate(sun, Components::Light{});
    world.AddComponentImmediate(sun, MakeTransform(0, 1));
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* ibl = rs.GetFeature<ImageBasedLightingFeature>();
    auto digest = [&](uint32_t index) { return ibl->GetLocalProbeCapture(world.GetWorldId(), index)->GetEnvironmentSource()->InputDigest(); };
    auto west = digest(0), east = digest(1);
    material->SetFloat(HashStringId("probe_test_value"), 0.4f);
    system.Update(world, 0.016f);
    EXPECT_NE(digest(0), west);
    EXPECT_EQ(digest(1), east) << "A material outside a probe's capture range must not invalidate it";
    west = digest(0);
    material->SetFloat(HashStringId("probe_test_value"), 0.4f);
    system.Update(world, 0.016f);
    EXPECT_EQ(digest(0), west) << "Idempotent material writes must not keep static probes baking";
    world.GetComponentForWrite<Components::Light>(sun)->ColorTemperature = 3500;
    world.GetComponentForWrite<Components::Light>(sun)->UseColorTemperature = true;
    system.Update(world, 0.016f);
    EXPECT_NE(digest(0), west);
    EXPECT_NE(digest(1), east) << "Directional-light edits affect both capture ranges";
}

// A point light lights a capture inside its reach only. An edit of it rebakes the probes that it
// reaches and no other probe; a light that reaches no probe rebakes none.
TEST(ReflectionProbeSystem, PointLightEditsRefreshOnlyTheCapturesTheLightReaches)
{
    ECS::World world;
    AddProbe(world, 0);
    AddProbe(world, 20);
    const auto lamp = world.CreateEntity();
    Components::Light light{};
    light.Type = Components::LightType::Point;
    light.Range = 2.0f;
    world.AddComponentImmediate(lamp, light);
    world.AddComponentImmediate(lamp, MakeTransform(0, 1));
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* ibl = rs.GetFeature<ImageBasedLightingFeature>();
    auto digest = [&](uint32_t index) { return ibl->GetLocalProbeDesc(world.GetWorldId(), index)->SceneEditDigest; };
    auto west = digest(0), east = digest(1);
    world.GetComponentForWrite<Components::Light>(lamp)->Intensity = 8.0f;
    system.Update(world, 0.016f);
    EXPECT_NE(digest(0), west) << "the lamp is inside the reach of the west capture";
    EXPECT_EQ(digest(1), east) << "the lamp is outside the reach of the east capture";
    world.GetComponentForWrite<Components::WorldTransform>(lamp)->Position.X = 10;
    system.Update(world, 0.016f);
    west = digest(0);
    east = digest(1);
    world.GetComponentForWrite<Components::Light>(lamp)->Intensity = 2.0f;
    system.Update(world, 0.016f);
    EXPECT_EQ(digest(0), west) << "a lamp that reaches no capture must not rebake it";
    EXPECT_EQ(digest(1), east) << "a lamp that reaches no capture must not rebake it";
}

// A capture shows the shadow of a point, spot or area light in its reach, so turning that shadow on
// or off rebakes the probe.
TEST(ReflectionProbeSystem, ALocalLightShadowSwitchRefreshesTheCaptureItReaches)
{
    ECS::World world;
    AddProbe(world, 0);
    const auto lamp = world.CreateEntity();
    Components::Light light{};
    light.Type = Components::LightType::Point;
    light.Range = 2.0f;
    world.AddComponentImmediate(lamp, light);
    world.AddComponentImmediate(lamp, MakeTransform(0, 1));
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* ibl = rs.GetFeature<ImageBasedLightingFeature>();
    const auto before = ibl->GetLocalProbeDesc(world.GetWorldId(), 0)->SceneEditDigest;
    world.GetComponentForWrite<Components::Light>(lamp)->CastsShadows = true;
    system.Update(world, 0.016f);
    EXPECT_NE(ibl->GetLocalProbeDesc(world.GetWorldId(), 0)->SceneEditDigest, before)
        << "the shadow of a lamp in reach changes the capture";
}

TEST(ReflectionProbeSystem, ExplicitRebakeRefreshesProbesWithoutChangingOtherWorlds)
{
    ECS::World first, second;
    auto e = AddProbe(first, 0);
    AddProbe(second, 0);
    RenderServices rs;
    ReflectionProbeSystem system(&rs);
    system.Update(first, 0.016f); system.Update(second, 0.016f);
    auto* ibl = rs.GetFeature<ImageBasedLightingFeature>();
    auto* firstSource = ibl->GetLocalProbeCapture(first.GetWorldId(), 0)->GetEnvironmentSource();
    auto* secondSource = ibl->GetLocalProbeCapture(second.GetWorldId(), 0)->GetEnvironmentSource();
    auto a = firstSource->InputDigest(), b = secondSource->InputDigest();
    const auto key = ibl->GetLocalProbeDesc(first.GetWorldId(), 0)->SourceKey;
    ibl->RequestLocalProbeRebake(first.GetWorldId(), key);
    EXPECT_NE(firstSource->InputDigest(), a);
    EXPECT_EQ(secondSource->InputDigest(), b);
}

TEST(ReflectionProbeSystem, AgingOutweighsPriority)
{
    RenderServices rs;
    SceneReflectionProbeEnvironmentSource high(rs), waiting(rs);
    SceneReflectionProbeEnvironmentDesc desc{};
    desc.SourceKey = 1; desc.WorldId = 1; desc.Priority = 0xffffffffu;
    high.SetProbe(desc);
    desc.SourceKey = 2; desc.Priority = 0;
    waiting.SetProbe(desc);
    high.TickPending(0.01f);
    waiting.TickPending(3.0f);
    EXPECT_GT(waiting.SchedulingScore(), high.SchedulingScore()) << "A low-priority probe cannot starve";

}

TEST(ReflectionProbeSystem, PublishingACompletedCapturePreservesFeatureAndResourceOwnership)
{
    using namespace Rendering;
    auto device = CreateVulkanDeviceFast();
    if (!device) GTEST_SKIP() << "No rendering device available";
    ImageBasedLightingFeature visible, staging;
    ASSERT_TRUE(visible.Initialize(device.get()));
    ASSERT_TRUE(staging.Initialize(device.get()));
    ASSERT_TRUE(staging.EnsureCaptureResolution(32));
    const auto oldDiffuse = visible.GetIrradianceCube();
    const auto oldSpecular = visible.GetPrefilterCube();
    const auto newSpecular = staging.GetPrefilterCube();
    const auto oldLut = visible.GetBrdfLut();
    const auto buffer = visible.UploadEnvData(device.get());
    EXPECT_EQ(visible.GetPrefilterCube(), oldSpecular) << "Staging allocation cannot replace the visible capture";
    visible.PublishCaptureFrom(staging);
    EXPECT_EQ(visible.GetPrefilterCube(), newSpecular);
    EXPECT_EQ(visible.GetEnvCaptureSize(), 32u);
    EXPECT_EQ(staging.GetIrradianceCube(), oldDiffuse);
    EXPECT_EQ(staging.GetPrefilterCube(), oldSpecular);
    EXPECT_EQ(visible.GetBrdfLut(), oldLut);
    EXPECT_EQ(visible.UploadEnvData(device.get()), buffer);
    device->WaitForIdle();
}


TEST(ReflectionProbeSystem, LayerAndBoundsEditsRefreshCachedCaptureMembership)
{
    ECS::World world;
    const auto probe = AddProbe(world, 0);
    world.GetComponentForWrite<Components::ReflectionProbe>(probe)->CapturedLayers = Rendering::RenderLayerMask{1u};
    const auto object = world.CreateEntity();
    Components::MeshRenderer mesh{};
    const GUID material = GUID::Generate();
    mesh.materialAssetGuid.Set(material);
    mesh.RenderLayers = Rendering::RenderLayerMask{2u};
    world.AddComponentImmediate(object, mesh);
    world.AddComponentImmediate(object, Components::LocalBounds{});
    world.AddComponentImmediate(object, MakeTransform(0, 1));
    RenderServices services;
    ReflectionProbeSystem system(&services);
    system.Update(world, 0);
    auto* feature = services.GetFeature<ImageBasedLightingFeature>();
    ASSERT_NE(feature, nullptr);
    const auto capture = [&]() { return feature->GetLocalProbeDesc(world.GetWorldId(), 0); };
    ASSERT_NE(capture(), nullptr);
    EXPECT_TRUE(capture()->MaterialKeys.empty());
    for (int frame = 0; frame < 3; ++frame) system.Update(world, 0);
    world.GetComponentForWrite<Components::MeshRenderer>(object)->RenderLayers = Rendering::RenderLayerMask{1u};
    system.Update(world, 0);
    EXPECT_EQ(capture()->MaterialKeys, std::vector<GUID>{material});
    const auto included = capture()->SceneEditDigest;
    world.GetComponentForWrite<Components::LocalBounds>(object)->Box.center.x = 100;
    system.Update(world, 0);
    EXPECT_TRUE(capture()->MaterialKeys.empty());
    EXPECT_NE(capture()->SceneEditDigest, included);
    world.GetComponentForWrite<Components::LocalBounds>(object)->Box.center.x = 0;
    system.Update(world, 0);
    EXPECT_EQ(capture()->MaterialKeys, std::vector<GUID>{material});
    world.AddComponentImmediate(object, ECS::ComponentDisabled<Components::MeshRenderer>{});
    system.Update(world, 0);
    EXPECT_TRUE(capture()->MaterialKeys.empty());
}

TEST(ReflectionProbeSystem, RemovingAllProbesAndAddingOneRebuildsTheDescriptor)
{
    ECS::World world;
    const auto first = AddProbe(world, 0);
    RenderServices services;
    ReflectionProbeSystem system(&services);
    system.Update(world, 0);
    auto* feature = services.GetFeature<ImageBasedLightingFeature>();
    ASSERT_NE(feature, nullptr);
    const auto firstKey = feature->GetLocalProbeDesc(world.GetWorldId(), 0)->SourceKey;
    world.AddComponentImmediate(first, ECS::ComponentDisabled<Components::ReflectionProbe>{});
    system.Update(world, 0);
    EXPECT_EQ(feature->GetLocalProbeCount(world.GetWorldId()), 0u);
    AddProbe(world, 20);
    system.Update(world, 0);
    ASSERT_EQ(feature->GetLocalProbeCount(world.GetWorldId()), 1u);
    const auto* replacement = feature->GetLocalProbeDesc(world.GetWorldId(), 0);
    ASSERT_NE(replacement, nullptr);
    EXPECT_NE(replacement->SourceKey, firstKey);
    EXPECT_EQ(Coordinate(replacement->Position, 0), 20);
}

// A terrain or an ocean reaches every capture, as a directional light does: its content change
// recaptures both "Once" probes. Content of another world and an unchanged value do not.
TEST(ReflectionProbeSystem, FeatureContentChangesRefreshOnceCapturesInTheirWorldOnly)
{
    ECS::World world;
    AddProbe(world, 0);
    AddProbe(world, 20);
    RenderServices rs;
    auto& content = rs.EnsureFeature<ProbeContentFeature>();
    ReflectionProbeSystem system(&rs);
    system.Update(world, 0.016f);
    auto* ibl = rs.GetFeature<ImageBasedLightingFeature>();
    ASSERT_NE(ibl, nullptr);
    auto digest = [&](uint32_t index) { return ibl->GetLocalProbeDesc(world.GetWorldId(), index)->SceneEditDigest; };
    const auto west = digest(0), east = digest(1);

    content.SetContent(world.GetWorldId() + 1u, 0x5eedu);
    system.Update(world, 0.016f);
    EXPECT_EQ(digest(0), west) << "Content of another world must not recapture this world's probes";
    EXPECT_EQ(digest(1), east);

    content.SetContent(world.GetWorldId(), 0x7e44a1du);
    system.Update(world, 0.016f);
    EXPECT_NE(digest(0), west) << "A terrain or ocean that appears must recapture every probe";
    EXPECT_NE(digest(1), east);

    const auto westWithContent = digest(0);
    system.Update(world, 0.016f);
    EXPECT_EQ(digest(0), westWithContent) << "Unchanged content must not keep static probes baking";

    content.SetContent(world.GetWorldId(), 0u);
    system.Update(world, 0.016f);
    EXPECT_EQ(digest(0), west) << "Content that goes away returns the probe to its empty-scene digest";
    EXPECT_EQ(digest(1), east);
}

// The load frame: the hierarchy has not resolved the probe's or the camera's WorldTransform.
// The camera takes its Transform's pose, inside the probe's box; the probe holds no pose.
// The system keeps the current source and logs nothing; after the probe resolves, it logs nothing.
TEST(ReflectionProbeSystem, UnresolvedProbePose_KeepsTheSourceAndDoesNotWarn)
{
    ProbeWarningCapture capture;
    ECS::World world;
    const ECS::EntityHandle probe = AddPlacedBoxProbe(world, 10.0f, false); // half-extents 5
    ECS::EntityHandle camera = AddPlacedEntity(world, Vector3(0.0f, 0.0f, 3.0f), 1.0f, false);
    world.AddComponentImmediate(camera, Components::Camera{});

    RenderServices rs;
    ImageBasedLightingFeature& feature = InstallProbeSource(rs, world);
    ReflectionProbeSystem system(&rs);
    Drive(system, world, 1);

    EXPECT_EQ(capture.Count(), 0) << "an unresolved probe pose is not a camera outside the probe: "
                                  << capture.Last();
    EXPECT_NE(feature.GetEnvironmentSource(), nullptr) << "the load frame cleared the probe source";

    Components::WorldTransform* xf = world.GetComponentForWrite<Components::WorldTransform>(probe);
    xf->Basis = world.GetComponent<Components::Transform>(probe)->Basis;
    xf->Version = 1u;
    Drive(system, world, 1);
    EXPECT_EQ(capture.Count(), 0) << capture.Last();
}

// Resolved probes that all reject the camera still warn once and clear the probe source.
TEST(ReflectionProbeSystem, ResolvedProbePose_CameraOutside_WarnsOnceAndClearsTheSource)
{
    ProbeWarningCapture capture;
    ECS::World world;
    AddPlacedBoxProbe(world, 4.0f, true); // half-extents 2
    ECS::EntityHandle camera = AddPlacedEntity(world, Vector3(0.0f, 0.0f, 5.0f), 1.0f, true);
    world.AddComponentImmediate(camera, Components::Camera{});

    RenderServices rs;
    ImageBasedLightingFeature& feature = InstallProbeSource(rs, world);
    ReflectionProbeSystem system(&rs);
    Drive(system, world, 5);

    ASSERT_EQ(capture.Count(), 1);
    EXPECT_NE(capture.Last().find("on its local Z axis"), std::string::npos) << capture.Last();
    EXPECT_EQ(feature.GetEnvironmentSource(), nullptr) << "a camera outside every probe keeps the probe source";
}

// The feature names the selected probe by its entity and world. When the camera leaves every
// probe, the system clears the probe source and the feature reports None.
TEST(ReflectionProbeSystem, SourceIdentity_NamesTheSelectedProbeThenNone)
{
    std::unique_ptr<Rendering::IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    ProbeWarningCapture capture; // the logger takes the warning when the camera leaves the probe
    {
        RenderServices rs;
        ASSERT_TRUE(rs.Initialize(device.get()));
        ECS::World world;
        const ECS::EntityHandle probe = AddProbe(world, 0.0f, 4.0f, true); // half-extents 2
        const ECS::EntityHandle camera = AddCamera(world, 0.0f);
        ReflectionProbeSystem system(&rs);
        Drive(system, world, 1);

        const ImageBasedLightingFeature* feature = rs.GetFeature<ImageBasedLightingFeature>();
        ASSERT_NE(feature, nullptr);
        const EnvironmentSourceIdentity selected = feature->GetEnvironmentSourceIdentity();
        EXPECT_EQ(selected.Kind, EnvironmentSourceKind::ReflectionProbe);
        EXPECT_EQ(selected.ProbeEntity, probe);
        EXPECT_EQ(selected.ProbeWorldId, world.GetWorldId());

        MoveCamera(world, camera, 10.0f);
        Drive(system, world, 1);
        EXPECT_EQ(feature->GetEnvironmentSourceIdentity().Kind, EnvironmentSourceKind::None);
        rs.Shutdown();
    }
    device->Shutdown();
}

// The sky source names the sky. The feature reports None for a sky source with no active sky
// and for no source.
TEST(ReflectionProbeSystem, SourceIdentity_SkyAndNone)
{
    RenderServices rs;
    EXPECT_EQ(SkyEnvironmentSource(rs).Identity().Kind, EnvironmentSourceKind::Sky);

    ImageBasedLightingFeature feature;
    EXPECT_EQ(feature.GetEnvironmentSourceIdentity().Kind, EnvironmentSourceKind::None);
    feature.SetEnvironmentSource(std::make_unique<SkyEnvironmentSource>(rs));
    EXPECT_EQ(feature.GetEnvironmentSourceIdentity().Kind, EnvironmentSourceKind::None)
        << "a sky source with no active sky has no content";
}

// The camera is 5 mm nearer to probe A than to probe B. At the origin and 300 km out the system selects A.
TEST(ReflectionProbeSystem, TheNearerOfTwoProbesIsSelectedAtTheOriginAnd300KilometersOut)
{
    std::unique_ptr<Rendering::IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    ProbeWarningCapture capture;
    {
        const TwoProbeSelection nearRun = SelectBetweenTwoProbes(*device, 0.0);
        const TwoProbeSelection farRun = SelectBetweenTwoProbes(*device, kFarFromOrigin);
        ASSERT_TRUE(nearRun.Selected.has_value() && farRun.Selected.has_value()) << "no probe was selected";
        EXPECT_TRUE(nearRun.Selected->ProbeEntity == nearRun.ProbeA) << "at the origin the farther probe was selected";
        EXPECT_TRUE(farRun.Selected->ProbeEntity == farRun.ProbeA) << "300 km out the farther probe was selected";
    }
    device->Shutdown();
}

// Inside the blend zone the weight, the capture radius and the probe record that the GPU gets are the same at the
// origin and 300 km out: the weight is 0.51 within 1e-4 and the radius is the same within 0.1 mm.
TEST(ReflectionProbeSystem, TheBlendWeightAndTheCaptureRadiusAreTheSameAtTheOriginAnd300KilometersOut)
{
    std::unique_ptr<Rendering::IDevice> device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available";
    ProbeWarningCapture capture;
    {
        const std::optional<SceneReflectionProbeEnvironmentDesc> nearRun = SelectInsideTheBlendZone(*device, 0.0);
        const std::optional<SceneReflectionProbeEnvironmentDesc> farRun =
            SelectInsideTheBlendZone(*device, kFarFromOrigin);
        ASSERT_TRUE(nearRun.has_value() && farRun.has_value()) << "no probe was selected";

        // The intensity is the probe's intensity (1) times the blend weight.
        EXPECT_NEAR(nearRun->Intensity, 0.51f, 1.0e-4f);
        EXPECT_NEAR(farRun->Intensity, 0.51f, 1.0e-4f) << "300 km out the blend weight is off";
        EXPECT_NEAR(farRun->InfluenceRadius, nearRun->InfluenceRadius, 1.0e-4f)
            << "300 km out the capture radius is off";

        const Vector3 nearCapture = nearRun->Position - nearRun->BoxCenter;
        const Vector3 farCapture = farRun->Position - farRun->BoxCenter;
        EXPECT_NEAR(farCapture.x, nearCapture.x, 1.0e-4f);
        EXPECT_NEAR(farCapture.y, nearCapture.y, 1.0e-4f);
        EXPECT_NEAR(farCapture.z, nearCapture.z, 1.0e-4f);
        ExpectSameVector(farRun->BoxHalfExtents, nearRun->BoxHalfExtents);
        ExpectSameVector(farRun->BoxAxisX, nearRun->BoxAxisX);
        ExpectSameVector(farRun->BoxAxisY, nearRun->BoxAxisY);
        ExpectSameVector(farRun->BoxAxisZ, nearRun->BoxAxisZ);
    }
    device->Shutdown();
}
