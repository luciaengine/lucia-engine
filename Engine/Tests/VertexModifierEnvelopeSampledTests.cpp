// The sampled bound check for the deformation envelopes the shipped vertex
// modifiers declare.
//
// Culling trusts an @deformationEnvelope: a deforming instance's sphere is
// widened by the declared distance and nothing else. A declaration below what
// the modifier really does lets deformed geometry be culled while on screen, so
// each shipped declaration is checked against the modifier's own GLSL: the
// modifier source is spliced into a compute kernel that supplies the inputs it
// reads, and the kernel runs it over a grid of clock values, wind vectors,
// material parameters, positions, texture coordinates and instance seeds,
// keeping the largest displacement over the scale property's magnitude. That
// ratio must stay at or under the declared meters.
//
// What is real here and what is not: the modifier text and the declaration are
// the shipped file, read from the source tree, and the declaration is read by
// the production parser (BuildShaderPropertyTable). The kernel around the
// modifier is written here; it stands in for the composed vertex stage only in
// the inputs the modifier reads. A sample grid finds the largest displacement it
// visits, not the true supremum, so the check catches a declaration that is too
// low, not one that is merely loose.

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "Rendering/Materials/Shader/ShaderPropertyTable.h"

#include "TestDeviceHelper.h"

#include <gtest/gtest.h>

#include <bit>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifndef GE_RENDERER_REPO_ROOT
#error "GE_RENDERER_REPO_ROOT must be defined by CMake (source anchoring for shader contracts)"
#endif

using namespace GameEngine::Rendering;

namespace
{
namespace fs = std::filesystem;

const fs::path kRepoRoot = fs::path(GE_RENDERER_REPO_ROOT);

// The modifiers this file samples, relative to the repository root.
const char* const kProcThreeTreeWind = "Packages/procthreetree/Assets/Shaders/VertexModifiers/procthreetree_wind.glsl";
const char* const kStaticCard = "Engine/Modules/Rendering/Shaders/VertexModifiers/impostor_card.glsl";
const char* const kPlantCard = "Packages/procthreetree/Assets/Shaders/VertexModifiers/procthreetree_card.glsl";
const char* const kSnowCover = "Engine/Modules/Rendering/Shaders/VertexModifiers/snow_cover.glsl";
const char* const kFoliageWind = "Engine/Modules/Rendering/Shaders/VertexModifiers/foliage_wind.glsl";

std::string ReadText(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

DeformationEnvelopeDeclaration ReadDeclaration(const std::string& modifierText, const std::string& file)
{
    const ShaderPropertyTable table = BuildShaderPropertyTable(
        {{"", "surface.glsl", ShaderPropertyOrigin::Surface}, {modifierText, file, ShaderPropertyOrigin::VertexModifier}});
    return table.DeformationEnvelope;
}

// procthreetree_wind.glsl reads its wind vector from Props.windStrength (xyz, w = strength scale),
// its speed, flutter, tree height and base height from Props.windParams,
// the clock, the model matrix and the sector from InstanceData,
// the weather wind volumes from Light, and leaf weight/phase/flex from aUV1 and aColor.
constexpr uint32_t kTimeSamples = 2048u;
constexpr uint32_t kWindSamples = 32u;
constexpr uint32_t kShapeSamples = 6u * 7u * 4u * 4u * 2u;

const char* const kProcThreeTreeWindPrologue = R"(#version 450
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

#include "Includes/instance_sector.glsl"
struct InstanceData
{
    float deformationTimeSeconds;
    uint instanceIndex;
    mat4 modelMatrix;
    ivec3 sector;
};
struct WeatherLightLanes
{
    vec4 uWeatherWindCount;
    vec4 uClimate;
    vec4 uWeatherWind[7];
};
WeatherLightLanes Light;
struct ProcThreeTreeWindProps
{
    vec4 windStrength;
    vec4 windParams;
    float useSceneWindVolumes;
    float allowRootPin;
    float plantMotion;
};
ProcThreeTreeWindProps Props;
vec4 aColor;
vec2 aUV1;
#define HAS_COLOR
#define HAS_UV1
#line 1
)";

const char* const kProcThreeTreeWindSampler = R"(
layout(std430, set = 0, binding = 0) buffer SampledBound
{
    uint maxRatioBits;
    uint sampleCount;
};

void main()
{
    uint timeIndex = gl_GlobalInvocationID.x;
    uint windIndex = gl_GlobalInvocationID.y;
    uint shapeIndex = gl_GlobalInvocationID.z;

    float azimuth = float(windIndex % 8u) * (6.2831853 / 8.0) + 0.1;
    float elevation = float((windIndex / 8u) % 2u) * 0.8 - 0.4;
    float magnitude = (windIndex / 16u) == 0u ? 0.34 : 2.0;
    vec3 windDir = vec3(cos(elevation) * cos(azimuth), sin(elevation), cos(elevation) * sin(azimuth));

    const float heights[6] = float[6](0.0, 3.0, 6.0, 8.5, 10.0, 14.0);
    uint heightIndex = shapeIndex % 6u;
    uint seedIndex = (shapeIndex / 42u) % 4u;
    uint instanceIndex = (shapeIndex / 168u) % 4u;

    Light.uWeatherWindCount = vec4(0.0);
    Light.uClimate = vec4(0.0);
    for (int i = 0; i < 7; ++i)
        Light.uWeatherWind[i] = vec4(0.0);
    Props.windStrength = vec4(windDir * magnitude, 1.0);
    Props.windParams = vec4(1.0, 1.0, 10.0, 0.0);
    Props.useSceneWindVolumes = 1.0;
    Props.allowRootPin = 0.0;
    Props.plantMotion = float((shapeIndex / 6u) % 7u);
    aColor = vec4(1.0, 0.0, 0.0, 1.0);
    aUV1 = vec2(1.0, float(seedIndex) * 0.23 + 0.05);

    InstanceData inst;
    inst.deformationTimeSeconds = float(timeIndex) * 0.7371;
    inst.instanceIndex = instanceIndex * 37u + 3u;
    inst.modelMatrix = mat4(1.0);
    inst.modelMatrix[3] = vec4(float(instanceIndex) * 9.0, 0.0, 0.0, 1.0);
    inst.sector = ivec3(0);

    vec3 position = vec3(float(timeIndex % 7u) * 1.3 - 4.0, heights[heightIndex],
                         float(timeIndex % 5u) * 1.7 - 3.0);
    if (Props.plantMotion == 6.0)
    {
        aUV1 = vec2(clamp(position.y / 10.0, 0.0, 1.0), 0.03 + float(seedIndex) * 0.025);
        vec3 corner = position + vec3(7.0 * aUV1.y, aUV1.y, 0.0);
        vec3 move = ModifyVertex(position, inst) - position;
        float cells = move.x / aUV1.y;
        if (length(ModifyVertex(corner, inst) - corner - move) > 0.00001 ||
            abs(cells - round(cells)) > 0.0001 || move.y != 0.0 || move.z != 0.0)
            atomicMax(maxRatioBits, floatBitsToUint(100.0));
    }
    float ratio = length(ModifyVertex(position, inst) - position) / magnitude;
    atomicMax(maxRatioBits, floatBitsToUint(ratio));
    atomicAdd(sampleCount, 1u);
}
)";

// foliage_wind.glsl reads its material properties from Props (base and height, sway and
// flutter meters, the pivot switch), the clock, the model matrix and the sector from
// InstanceData, the weather wind volumes from Light, and the leaf pivot and card radius
// from aUV6 and aUV7. One wind volume covers the world and sets the wind, so the modifier
// sees the full wind strength. One invocation is one sample: x walks the clock and the
// pivot's horizontal place, y the wind direction and speed, z the flutter and sway meters,
// their scale, the pivot offset, the card radius (exact, loose and malformed), the pivot
// height and the pivot switch. The result is the largest
// |displacement| / |foliageWindMotion| as float bits and the number of samples taken.
constexpr uint32_t kFoliageTimeSamples = 2048u;
constexpr uint32_t kFoliageWindSamples = 24u;
constexpr uint32_t kFoliageShapeSamples = 4u * 2u * 4u * 3u * 2u * 2u;

const char* const kFoliageWindPrologue = R"(#version 450
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

#include "Includes/instance_sector.glsl"
struct InstanceData
{
    float deformationTimeSeconds;
    mat4 modelMatrix;
    ivec3 sector;
};
struct WeatherLightLanes
{
    vec4 uWeatherWindCount;
    vec4 uClimate;
    vec4 uWeatherWind[7];
};
WeatherLightLanes Light;
struct FoliageWindProps
{
    vec2 foliageWindHeight;
    vec2 foliageWindMotion;
    float foliageLeafPivots;
};
FoliageWindProps Props;
vec2 aUV6;
vec2 aUV7;
)";

// The leaf pivot path compiles only where the mesh has UV6 and UV7.
const char* const kFoliageLeafPivotDefines = "#define HAS_UV6\n#define HAS_UV7\n";

const char* const kFoliageWindSampler = R"(
layout(std430, set = 0, binding = 0) buffer SampledBound
{
    uint maxRatioBits;
    uint sampleCount;
};

void main()
{
    uint timeIndex = gl_GlobalInvocationID.x;
    uint windIndex = gl_GlobalInvocationID.y;
    uint shapeIndex = gl_GlobalInvocationID.z;

    float azimuth = float(windIndex % 8u) * (6.2831853 / 8.0) + 0.1;
    const float speeds[3] = float[3](3.0, 10.0, 25.0);
    vec3 velocity = vec3(cos(azimuth), 0.0, sin(azimuth)) * speeds[windIndex / 8u];
    Light.uWeatherWindCount = vec4(1.0, 0.0, 0.0, 0.0);
    Light.uClimate = vec4(0.0);
    Light.uWeatherWind[0] = vec4(0.0, 0.0, 0.0, 1.0);
    Light.uWeatherWind[1] = vec4(1.0, 0.0, 0.0, 1.0);
    Light.uWeatherWind[2] = vec4(0.0, 1.0, 0.0, 1.0);
    Light.uWeatherWind[3] = vec4(0.0, 0.0, 1.0, 1.0);
    Light.uWeatherWind[4] = vec4(velocity, 1.0);
    Light.uWeatherWind[5] = vec4(0.0, 0.7, 70.0, 1.0);
    Light.uWeatherWind[6] = vec4(0.0, 1.0, 1.0, 0.0);

    const vec2 motions[4] = vec2[4](vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(1.0, 1.0), vec2(0.3, 1.0));
    const float scales[2] = float[2](0.05, 1.0);
    const vec3 offsets[4] = vec3[4](vec3(0.0, 0.2, 0.0), vec3(0.2, 0.0, 0.0), vec3(0.12, 0.12, 0.05), vec3(0.0));
    const float radiusScales[3] = float[3](1.0, 2.0, 0.5);
    const float pivotHeights[2] = float[2](0.5, 1.5);
    vec2 motion = motions[shapeIndex % 4u] * scales[(shapeIndex / 4u) % 2u];
    vec3 offset = offsets[(shapeIndex / 8u) % 4u];
    float offsetLength = length(offset);
    float radius = offsetLength > 0.0 ? offsetLength * radiusScales[(shapeIndex / 32u) % 3u] : 0.1;
    Props.foliageWindHeight = vec2(0.0, 1.0);
    Props.foliageWindMotion = motion;
    Props.foliageLeafPivots = float(shapeIndex / 192u);

    vec3 pivot = vec3(float(timeIndex % 7u) * 1.3 - 4.0, pivotHeights[(shapeIndex / 96u) % 2u],
                      float(timeIndex % 5u) * 1.7 - 3.0);
    aUV6 = pivot.xy;
    aUV7 = vec2(pivot.z, radius);

    InstanceData inst;
    inst.deformationTimeSeconds = float(timeIndex) * 0.7371;
    inst.modelMatrix = mat4(1.0);
    inst.sector = ivec3(0);

    vec3 position = pivot + offset;
    float ratio = length(ModifyVertex(position, inst) - position) / length(motion);
    atomicMax(maxRatioBits, floatBitsToUint(ratio));
    atomicAdd(sampleCount, 1u);
}
)";

struct SampledBound
{
    float MaxRatio = 0.0f;
    uint32_t Samples = 0;
    std::string SkipReason;
};

// A sampler kernel: one compute shader whose invocations each write one displacement
// ratio into binding 0, and its dispatch size in workgroups.
struct SamplerKernel
{
    std::string DebugName;
    fs::path BaseDirectory;
    std::string Source;
    uint32_t GroupsX = 0;
    uint32_t GroupsY = 0;
    uint32_t GroupsZ = 0;
};

SampledBound RunSampler(const SamplerKernel& kernel)
{
    SampledBound out{};
    if (!ShaderCompileService::IsCompilerAvailable())
    {
        out.SkipReason = "no shader compiler in this build";
        return out;
    }
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
    {
        out.SkipReason = "no Vulkan device available";
        return out;
    }

    ShaderProgramCompileRequest req{};
    req.debugName = kernel.DebugName;
    req.baseDirectory = kernel.BaseDirectory;
    req.cacheRoot = fs::temp_directory_path() / "ge_modifier_envelope_sampled_cache";
    req.includeDirs = {kRepoRoot / "Engine" / "Modules" / "Rendering" / "Shaders"};
    ShaderStageCompileSpec cs{};
    cs.stage = "cs";
    cs.sourcePath = req.baseDirectory / (kernel.DebugName + ".comp");
    cs.inlineSource = kernel.Source;
    req.stages = {cs};
    ShaderProgramCompileResult compiled{};
    std::string error;
    EXPECT_TRUE(ShaderCompileService::CompileProgramToCache(req, ShaderSourceKind::SpirV, compiled, &error)) << error;
    const auto spirv = compiled.stageBytes.find("cs");
    if (spirv == compiled.stageBytes.end())
        return out;

    // The descriptors keep a pointer to their debug names, so the names live for the whole run.
    const std::string layoutName = kernel.DebugName + ".Layout";
    const std::string setName = kernel.DebugName + ".Set";
    const std::string resultName = kernel.DebugName + ".Result";

    DescriptorSetLayoutDesc layout{};
    layout.debugName = layoutName.c_str();
    DescriptorBinding binding{};
    binding.binding = 0;
    binding.type = DescriptorType::StorageBuffer;
    binding.count = 1;
    binding.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(binding);

    ComputePipelineDesc pipelineDesc{};
    pipelineDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(spirv->second);
    pipelineDesc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
    pipelineDesc.DebugName = kernel.DebugName;
    const PipelineHandle pipeline =
        device->GetOrCreateComputePipeline(device->InternComputePipeline(pipelineDesc));
    EXPECT_TRUE(pipeline.IsValid());

    BufferDesc resultDesc{};
    resultDesc.size = 16;
    resultDesc.usage = static_cast<uint32_t>(BufferUsage::Storage) | static_cast<uint32_t>(BufferUsage::TransferDst);
    resultDesc.memoryUsage = BufferMemoryUsage::Readback;
    resultDesc.debugName = resultName.c_str();
    const BufferHandle result = device->CreateBuffer(resultDesc);
    std::memset(device->MapBuffer(result), 0, resultDesc.size);
    device->UnmapBuffer(result);

    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    setDesc.transient = true;
    setDesc.debugName = setName.c_str();
    const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    device->UpdateStorageBufferBinding(set, 0, result, 0, resultDesc.size);

    auto commands = device->CreateCommandList(IDevice::QueueType::Graphics);
    commands->Begin();
    commands->SetPipeline(pipeline);
    commands->BindDescriptorSet(0, set, pipeline);
    commands->Dispatch(kernel.GroupsX, kernel.GroupsY, kernel.GroupsZ);
    commands->End();
    device->ExecuteCommandLists({commands.get()});
    device->WaitForIdle();

    uint32_t words[2]{};
    std::memcpy(words, device->MapBuffer(result), sizeof(words));
    device->UnmapBuffer(result);
    device->DestroyBuffer(result);
    device->Shutdown();
    out.MaxRatio = std::bit_cast<float>(words[0]);
    out.Samples = words[1];
    return out;
}

SampledBound SampleProcThreeTreeWind(const std::string& modifierText, bool withRain = false)
{
    std::string prologue = kProcThreeTreeWindPrologue;
    std::string sampler = kProcThreeTreeWindSampler;
    if (withRain)
    {
        const std::string needle = "Light.uClimate = vec4(0.0);";
        const size_t pos = sampler.find(needle);
        if (pos != std::string::npos)
            sampler.replace(pos, needle.size(), "Light.uClimate = vec4(1.0, 1.0, 0.0, 1.0);");
    }
    return RunSampler({"procthreetree_wind_sampled_bound", kRepoRoot / "Packages" / "procthreetree" / "Assets" / "Shaders",
                       prologue + modifierText + sampler, kTimeSamples / 64u,
                       kWindSamples, kShapeSamples});
}

// leafPivots compiles the UV6 and UV7 path (sway, or authored pivots with flutter);
// without it the modifier compiles the sway-only path.
SampledBound SampleFoliageWind(const std::string& modifierText, bool leafPivots, float cutoff = 0.0f,
                               bool withRain = false, float windSpeedOverride = -1.0f)
{
    std::string defines = leafPivots ? kFoliageLeafPivotDefines : "";
    defines += R"(
#define GE_HAS_FOLIAGE_SHADOW_VIEWER
struct TestCamera { vec4 uFoliageShadowViewer; ivec4 uRenderOriginSector; };
const TestCamera Cam = TestCamera(vec4(12.0, 0.0, 0.0, )" + std::to_string(cutoff) + R"(), ivec4(0));
)";
    std::string sampler = kFoliageWindSampler;
    if (withRain)
    {
        const std::string needle = "Light.uClimate = vec4(0.0);";
        const size_t pos = sampler.find(needle);
        if (pos != std::string::npos)
            sampler.replace(pos, needle.size(), "Light.uClimate = vec4(1.0, 1.0, 0.0, 1.0);");
    }
    if (windSpeedOverride >= 0.0f)
    {
        const std::string needle = "const float speeds[3] = float[3](3.0, 10.0, 25.0);";
        const size_t pos = sampler.find(needle);
        if (pos != std::string::npos)
        {
            const std::string s = std::to_string(windSpeedOverride);
            sampler.replace(pos, needle.size(),
                            "const float speeds[3] = float[3](" + s + ", " + s + ", " + s + ");");
        }
    }
    return RunSampler({leafPivots ? "foliage_wind_pivots_sampled_bound" : "foliage_wind_sway_sampled_bound",
                       kRepoRoot / "Engine" / "Modules" / "Rendering" / "Shaders",
                       std::string(kFoliageWindPrologue) + defines + "#line 1\n" + modifierText + sampler,
                       kFoliageTimeSamples / 64u, kFoliageWindSamples, kFoliageShapeSamples});
}

} // namespace

// Every shipped modifier that declares an envelope is sampled here. A new one
// fails this test until a sampler for it is added beside the others.
TEST(VertexModifierEnvelopeSampled, EveryShippedDeclarationHasASampler)
{
    std::set<std::string> declaring;
    for (const char* tree : {"Engine/Modules", "Packages"})
    {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(kRepoRoot / tree, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec))
        {
            if (ec || !it->is_regular_file() || it->path().extension() != ".glsl")
                continue;
            const std::string relative = fs::relative(it->path(), kRepoRoot).generic_string();
            if (ReadDeclaration(ReadText(it->path()), relative).Declared)
                declaring.insert(relative);
        }
    }
    EXPECT_EQ(declaring, (std::set<std::string>{kProcThreeTreeWind, kFoliageWind, kSnowCover, kStaticCard,
                                                 kPlantCard}));
}

// At a fixed viewer a static card has no clock displacement. A moving card
// samples its strip boundaries in local space, with the bottom rows pinned.
TEST(VertexModifierEnvelopeSampled, ImpostorStripMotionStaysWithinItsEnvelope)
{
    const auto fixed = ReadDeclaration(ReadText(kRepoRoot / kStaticCard), kStaticCard);
    const auto moving = ReadDeclaration(ReadText(kRepoRoot / kPlantCard), kPlantCard);
    ASSERT_TRUE(fixed.Usable()) << fixed.Refusal;
    ASSERT_TRUE(moving.Usable()) << moving.Refusal;
    ASSERT_EQ(moving.ScaledBy, "windStrength");
    const std::string source = std::string(kProcThreeTreeWindPrologue) + R"(
#include "Includes/impostor_frame.glsl"
#include "Includes/impostor_pose.glsl"
#include "Includes/plant_sway.glsl"
layout(std430, set = 0, binding = 0) buffer SampledBound { uint maximum; uint samples; };
void main()
{
    InstanceData inst;
    inst.sector = ivec3(0);
    inst.modelMatrix = mat4(1.0);
    Light.uWeatherWindCount = vec4(0.0);
    float angle = float(gl_GlobalInvocationID.y) * 0.39;
    vec4 viewer = vec4(25.0 * sin(angle), 5.0, 25.0 * cos(angle), 1.0);
    vec4 bounds = vec4(0.0, 5.0, 0.0, 6.0);
    float row = float(gl_GlobalInvocationID.z) * 0.25 - 1.0;
    vec4 atlas = vec4(8.0, 0.0, 0.0, 0.0);
    vec2 plane, restPlane;
    inst.deformationTimeSeconds = 0.0;
    vec4 rest = GE_ImpostorPose(inst, ivec3(0), bounds, atlas, viewer, true, restPlane);
    inst.deformationTimeSeconds = float(gl_GlobalInvocationID.x) * 0.11;
    vec4 pose = GE_ImpostorPose(inst, ivec3(0), bounds, atlas, viewer, true, plane);
    vec3 right, up;
    GE_ImpostorFrameAxes(GE_ImpostorDecode(pose.xy, atlas), right, up);
    vec4 params = vec4(1.0, 0.0, 10.0, 0.0);
    vec3 delta = GE_CardWind(inst, bounds, up, row, vec4(2.0, 0.0, 0.0, 2.0), params, 1.0);
    vec3 calm = GE_CardWind(inst, bounds, up, row, vec4(0.0), params, 1.0);
    float ratio = length(delta) * bounds.w * plane.y / 2.0;
    if (pose != rest || plane != restPlane || calm != vec3(0.0) || (row <= -0.5 && ratio != 0.0))
        ratio = 100.0;
    atomicMax(maximum, floatBitsToUint(ratio));
    atomicAdd(samples, 1u);
}
)";
    const auto result = RunSampler({"impostor_strip_envelope", kRepoRoot, source, 8u, 16u, 9u});
    if (!result.SkipReason.empty())
        GTEST_SKIP() << result.SkipReason;
    ASSERT_EQ(result.Samples, 512u * 16u * 9u);
    EXPECT_FLOAT_EQ(fixed.Meters, 0.0f);
    EXPECT_GT(result.MaxRatio, 0.08f);
    EXPECT_LE(result.MaxRatio, moving.Meters);
}

TEST(VertexModifierEnvelopeSampled, SnowMeltAndBranchReleaseStayInsideTheDeclaredEnvelope)
{
    const std::string modifier = ReadText(kRepoRoot / kSnowCover);
    const auto declared = ReadDeclaration(modifier, kSnowCover);
    ASSERT_TRUE(declared.Usable()) << declared.Refusal;
    const std::string prologue = R"(#version 450
layout(local_size_x = 64) in;
#include "Includes/instance_sector.glsl"
#define HAS_COLOR
struct InstanceData { mat4 modelMatrix; ivec3 sector; };
struct SnowLight { vec4 uSnowCover; vec4 uSnowOptics; vec4 uSnowReleases[4]; };
SnowLight Light;
vec2 aUV0;
vec4 aColor;
)";
    const std::string sampler = R"(
layout(std430, set=0, binding=0) buffer SampledBound { uint maxRatioBits; uint sampleCount; };
void main()
{
    uvec3 id = gl_GlobalInvocationID;
    Light.uSnowCover = vec4(float(id.x) * 0.01, 0, 0, 0);
    Light.uSnowOptics = vec4(0, 0, 0, 1);
    for (int i=0; i<4; ++i)
        Light.uSnowReleases[i] = vec4(0);
    Light.uSnowReleases[0].w = float(id.y) * 0.125;
    aUV0 = vec2(float(id.z) * 0.05 - 0.4, float(id.z % 2u));
    aColor = vec4(float(id.z) / 16.0, float(id.y) / 32.0, 1, 1);
    InstanceData inst = InstanceData(mat4(1), ivec3(0));
    vec3 position = vec3(0.1, 0.0, 0.0);
    vec3 delta = ModifyVertex(position, inst) - position;
    atomicMax(maxRatioBits, floatBitsToUint(length(delta)));
    atomicAdd(sampleCount, 1u);
}
)";
    const SampledBound sampled = RunSampler({"snow_cover_sampled_bound",
        kRepoRoot / "Engine" / "Modules" / "Rendering" / "Shaders", prologue + modifier + sampler, 1, 32, 17});
    if (!sampled.SkipReason.empty())
        GTEST_SKIP() << sampled.SkipReason;
    ASSERT_EQ(sampled.Samples, 64u * 32u * 17u);
    EXPECT_GT(sampled.MaxRatio, 0.5f);
    EXPECT_LE(sampled.MaxRatio, declared.Meters);
}

TEST(VertexModifierEnvelopeSampled, ProcThreeTreeWindStaysInsideItsDeclaredEnvelope)
{
    const std::string modifierText = ReadText(kRepoRoot / kProcThreeTreeWind);
    ASSERT_FALSE(modifierText.empty()) << "not found: " << (kRepoRoot / kProcThreeTreeWind).string();
    const DeformationEnvelopeDeclaration declared = ReadDeclaration(modifierText, kProcThreeTreeWind);
    ASSERT_TRUE(declared.Usable()) << declared.Refusal;
    ASSERT_EQ(declared.ScaledBy, "windStrength") << "the sampler divides by the wind vector's length";

    const SampledBound sampled = SampleProcThreeTreeWind(modifierText);
    if (!sampled.SkipReason.empty())
        GTEST_SKIP() << sampled.SkipReason;
    ASSERT_EQ(sampled.Samples, kTimeSamples * kWindSamples * kShapeSamples) << "every sample must run";
    ::testing::Test::RecordProperty("sampledMaxRatio", std::to_string(sampled.MaxRatio));
    EXPECT_GT(sampled.MaxRatio, 0.5f * declared.Meters) << "the sampler never moved a vertex far";
    EXPECT_LE(sampled.MaxRatio, declared.Meters)
        << "procthreetree_wind.glsl moves a vertex " << sampled.MaxRatio << " x |windStrength.xyz|, past its declared "
        << "@deformationEnvelope " << declared.Meters << ": raise the declaration";
}

// Sway moves a vertex at most foliageWindMotion.x along the wind. Flutter turns the
// leaf around its pivot by an angle limited to motion.y / radius, so the chord is at
// most motion.y. The sum x + y is at most 1.414214 x |foliageWindMotion|.
static void ExpectFoliageWindInsideItsDeclaredEnvelope(bool leafPivots)
{
    const std::string modifierText = ReadText(kRepoRoot / kFoliageWind);
    ASSERT_FALSE(modifierText.empty()) << "not found: " << (kRepoRoot / kFoliageWind).string();
    const DeformationEnvelopeDeclaration declared = ReadDeclaration(modifierText, kFoliageWind);
    ASSERT_TRUE(declared.Usable()) << declared.Refusal;
    ASSERT_EQ(declared.ScaledBy, "foliageWindMotion") << "the sampler divides by the motion vector's length";

    const SampledBound sampled = SampleFoliageWind(modifierText, leafPivots);
    if (!sampled.SkipReason.empty())
        GTEST_SKIP() << sampled.SkipReason;
    ASSERT_EQ(sampled.Samples, kFoliageTimeSamples * kFoliageWindSamples * kFoliageShapeSamples)
        << "every sample must run";
    ::testing::Test::RecordProperty("sampledMaxRatio", std::to_string(sampled.MaxRatio));
    // Sway alone reaches a ratio near 1 at full wind and a gust peak, so a pass is
    // only proof if the grid gets past half of the declaration.
    EXPECT_GT(sampled.MaxRatio, 0.5f * declared.Meters) << "the sampler never moved a vertex far";
    EXPECT_LE(sampled.MaxRatio, declared.Meters)
        << "foliage_wind.glsl moves a vertex " << sampled.MaxRatio << " x |foliageWindMotion|, past its declared "
        << "@deformationEnvelope " << declared.Meters << ": raise the declaration";
}

TEST(VertexModifierEnvelopeSampled, FoliageWindSwayStaysInsideItsDeclaredEnvelope)
{
    ExpectFoliageWindInsideItsDeclaredEnvelope(false);
}

TEST(VertexModifierEnvelopeSampled, FoliageWindLeafFlutterStaysInsideItsDeclaredEnvelope)
{
    ExpectFoliageWindInsideItsDeclaredEnvelope(true);
}

TEST(VertexModifierEnvelopeSampled, DistantFoliageShadowUsesRestPoseAcrossWindAndLeafPhases)
{
    const std::string modifierText = ReadText(kRepoRoot / kFoliageWind);
    ASSERT_FALSE(modifierText.empty());
    for (bool pivots : {false, true})
    {
        const auto sampled = SampleFoliageWind(modifierText, pivots, 10.0f);
        if (!sampled.SkipReason.empty())
            GTEST_SKIP() << sampled.SkipReason;
        ASSERT_EQ(sampled.Samples, kFoliageTimeSamples * kFoliageWindSamples * kFoliageShapeSamples);
        EXPECT_FLOAT_EQ(sampled.MaxRatio, 0.0f);
        const auto boundary = SampleFoliageWind(modifierText, pivots, 12.0f);
        ASSERT_EQ(boundary.Samples, sampled.Samples);
        EXPECT_GT(boundary.MaxRatio, 0.0f);
    }
}

TEST(VertexModifierEnvelopeSampled, ProcThreeTreeWindWithRainStaysInsideItsDeclaredEnvelope)
{
    const std::string modifierText = ReadText(kRepoRoot / kProcThreeTreeWind);
    ASSERT_FALSE(modifierText.empty());
    const DeformationEnvelopeDeclaration declared = ReadDeclaration(modifierText, kProcThreeTreeWind);
    ASSERT_TRUE(declared.Usable()) << declared.Refusal;

    const SampledBound sampled = SampleProcThreeTreeWind(modifierText, true);
    if (!sampled.SkipReason.empty())
        GTEST_SKIP() << sampled.SkipReason;
    ASSERT_EQ(sampled.Samples, kTimeSamples * kWindSamples * kShapeSamples);
    EXPECT_GT(sampled.MaxRatio, 0.5f * declared.Meters);
    EXPECT_LE(sampled.MaxRatio, declared.Meters);
}

TEST(VertexModifierEnvelopeSampled, FoliageWindWithRainProducesCalmDeflectionWithinEnvelope)
{
    const std::string modifierText = ReadText(kRepoRoot / kFoliageWind);
    ASSERT_FALSE(modifierText.empty());
    const DeformationEnvelopeDeclaration declared = ReadDeclaration(modifierText, kFoliageWind);
    ASSERT_TRUE(declared.Usable()) << declared.Refusal;

    const SampledBound rainyWindy = SampleFoliageWind(modifierText, true, 0.0f, true);
    if (!rainyWindy.SkipReason.empty())
        GTEST_SKIP() << rainyWindy.SkipReason;
    ASSERT_EQ(rainyWindy.Samples, kFoliageTimeSamples * kFoliageWindSamples * kFoliageShapeSamples);
    EXPECT_GT(rainyWindy.MaxRatio, 0.5f * declared.Meters);
    EXPECT_LE(rainyWindy.MaxRatio, declared.Meters);

    const SampledBound calmDry = SampleFoliageWind(modifierText, true, 0.0f, false, 0.0f);
    ASSERT_EQ(calmDry.Samples, rainyWindy.Samples);
    EXPECT_FLOAT_EQ(calmDry.MaxRatio, 0.0f);

    const SampledBound calmRainy = SampleFoliageWind(modifierText, true, 0.0f, true, 0.0f);
    ASSERT_EQ(calmRainy.Samples, rainyWindy.Samples);
    EXPECT_GT(calmRainy.MaxRatio, 0.05f);
    EXPECT_LE(calmRainy.MaxRatio, declared.Meters);
}

namespace
{
struct InteractionProbeResult
{
    float RootDisp = 0.0f;
    float TipPosX = 0.0f;
    float TipPosY = 0.0f;
    float TipNegX = 0.0f;
    float TipZeroLen = 0.0f;
    std::string SkipReason;
};

InteractionProbeResult RunVegetationInteractionProbe(const std::string& debugName,
                                                     const fs::path& baseDir,
                                                     const std::string& source)
{
    InteractionProbeResult out{};
    if (!ShaderCompileService::IsCompilerAvailable())
    {
        out.SkipReason = "no shader compiler in this build";
        return out;
    }
    std::unique_ptr<IDevice> device = CreateVulkanDeviceFast();
    if (!device)
    {
        out.SkipReason = "no Vulkan device available";
        return out;
    }

    ShaderProgramCompileRequest req{};
    req.debugName = debugName;
    req.baseDirectory = baseDir;
    req.cacheRoot = fs::temp_directory_path() / "ge_modifier_envelope_sampled_cache";
    req.includeDirs = {kRepoRoot / "Engine" / "Modules" / "Rendering" / "Shaders"};
    ShaderStageCompileSpec cs{};
    cs.stage = "cs";
    cs.sourcePath = req.baseDirectory / (debugName + ".comp");
    cs.inlineSource = source;
    req.stages = {cs};
    ShaderProgramCompileResult compiled{};
    std::string error;
    EXPECT_TRUE(ShaderCompileService::CompileProgramToCache(req, ShaderSourceKind::SpirV, compiled, &error)) << error;
    const auto spirv = compiled.stageBytes.find("cs");
    if (spirv == compiled.stageBytes.end())
        return out;

    DescriptorSetLayoutDesc layout{};
    layout.debugName = "VegInteractProbe.Layout";
    DescriptorBinding binding{};
    binding.binding = 0;
    binding.type = DescriptorType::StorageBuffer;
    binding.count = 1;
    binding.shaderStages = kShaderStageCompute;
    layout.bindings.push_back(binding);

    ComputePipelineDesc pipelineDesc{};
    pipelineDesc.ComputeShader = std::make_shared<const std::vector<uint8_t>>(spirv->second);
    pipelineDesc.DescriptorSetLayouts.push_back(device->InternDescriptorSetLayout(layout));
    pipelineDesc.DebugName = debugName;
    const PipelineHandle pipeline =
        device->GetOrCreateComputePipeline(device->InternComputePipeline(pipelineDesc));
    EXPECT_TRUE(pipeline.IsValid());

    BufferDesc resultDesc{};
    resultDesc.size = 32;
    resultDesc.usage = static_cast<uint32_t>(BufferUsage::Storage) | static_cast<uint32_t>(BufferUsage::TransferDst);
    resultDesc.memoryUsage = BufferMemoryUsage::Readback;
    resultDesc.debugName = "VegInteractProbe.Result";
    const BufferHandle result = device->CreateBuffer(resultDesc);
    std::memset(device->MapBuffer(result), 0, resultDesc.size);
    device->UnmapBuffer(result);

    DescriptorSetDesc setDesc{};
    setDesc.layout = layout;
    setDesc.transient = true;
    setDesc.debugName = "VegInteractProbe.Set";
    const DescriptorSetHandle set = device->CreateDescriptorSet(setDesc);
    device->UpdateStorageBufferBinding(set, 0, result, 0, resultDesc.size);

    auto commands = device->CreateCommandList(IDevice::QueueType::Graphics);
    commands->Begin();
    commands->SetPipeline(pipeline);
    commands->BindDescriptorSet(0, set, pipeline);
    commands->Dispatch(1, 1, 1);
    commands->End();
    device->ExecuteCommandLists({commands.get()});
    device->WaitForIdle();

    float words[5]{};
    std::memcpy(words, device->MapBuffer(result), sizeof(words));
    device->UnmapBuffer(result);
    device->DestroyBuffer(result);
    device->Shutdown();
    out.RootDisp = words[0];
    out.TipPosX = words[1];
    out.TipPosY = words[2];
    out.TipNegX = words[3];
    out.TipZeroLen = words[4];
    return out;
}
} // namespace

TEST(VertexModifierEnvelopeSampled, FoliageWindRespondsToInteractivePushAndSpringBack)
{
    const std::string modifierText = ReadText(kRepoRoot / kFoliageWind);
    ASSERT_FALSE(modifierText.empty());

    const std::string source = std::string(R"(#version 450
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
#define GE_SCENE_WEATHER
#include "Includes/instance_sector.glsl"
struct InstanceData { float deformationTimeSeconds; mat4 modelMatrix; ivec3 sector; };
struct CameraStub { vec4 uFoliageShadowViewer; ivec4 uRenderOriginSector; };
CameraStub Cam;
struct WeatherLightLanes {
    vec4 uWeatherWindCount;
    vec4 uClimate;
    vec4 uWeatherWind[7];
    vec4 uVegetationInteractionCount;
    vec4 uVegetationInteractions[72];
};
WeatherLightLanes Light;
struct FoliageWindProps { vec2 foliageWindHeight; vec2 foliageWindMotion; float foliageLeafPivots; };
FoliageWindProps Props;
)") + modifierText + R"(
layout(std430, set = 0, binding = 0) buffer ProbeOut { float values[5]; };
void main() {
    Cam.uFoliageShadowViewer = vec4(0.0);
    Cam.uRenderOriginSector = ivec4(0);
    Props.foliageWindHeight = vec2(0.0, 1.0);
    Props.foliageWindMotion = vec2(0.0, 0.0);
    Props.foliageLeafPivots = 0.0;
    Light.uWeatherWindCount = vec4(0.0);
    Light.uClimate = vec4(0.0);
    InstanceData inst;
    inst.deformationTimeSeconds = 0.0;
    inst.modelMatrix = mat4(1.0);
    inst.sector = ivec3(0);

    // Zero count: no displacement.
    Light.uVegetationInteractionCount = vec4(0.0);
    vec3 tip = vec3(0.0, 1.0, 0.0);
    vec3 root = vec3(0.0, 0.0, 0.0);
    values[4] = length(ModifyVertex(tip, inst) - tip);

    // Pusher at (-0.4, 0, 0) pushes plant at origin toward +X with downward arc droop.
    Light.uVegetationInteractionCount = vec4(1.0, 0.0, 0.0, 0.0);
    Light.uVegetationInteractions[0] = vec4(-0.4, 0.0, 0.0, 1.5);
    Light.uVegetationInteractions[1] = vec4(-0.4, 1.5, 0.0, 1.0);
    Light.uVegetationInteractions[2] = vec4(0.0, 0.5, 0.0, 0.0);
    values[0] = length(ModifyVertex(root, inst) - root);
    vec3 pushedPos = ModifyVertex(tip, inst) - tip;
    values[1] = pushedPos.x;
    values[2] = pushedPos.y;

    // Negative strength reverses bend (spring-back overshoot).
    Light.uVegetationInteractions[1].w = -0.6;
    values[3] = (ModifyVertex(tip, inst) - tip).x;
}
)";

    const auto probe = RunVegetationInteractionProbe(
        "foliage_wind_interaction_probe", kRepoRoot / "Engine" / "Modules" / "Rendering" / "Shaders", source);
    if (!probe.SkipReason.empty())
        GTEST_SKIP() << probe.SkipReason;
    EXPECT_FLOAT_EQ(probe.TipZeroLen, 0.0f);
    EXPECT_FLOAT_EQ(probe.RootDisp, 0.0f);
    EXPECT_GT(probe.TipPosX, 0.1f);
    EXPECT_LT(probe.TipPosY, -0.05f);
    EXPECT_LT(probe.TipNegX, -0.05f);
}

TEST(VertexModifierEnvelopeSampled, ProcThreeTreeWindRespondsToInteractivePushAndSpringBack)
{
    const std::string modifierText = ReadText(kRepoRoot / kProcThreeTreeWind);
    ASSERT_FALSE(modifierText.empty());

    const std::string source = std::string(R"(#version 450
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
#define GE_SCENE_WEATHER
#include "Includes/instance_sector.glsl"
struct InstanceData { float deformationTimeSeconds; uint instanceIndex; mat4 modelMatrix; ivec3 sector; };
struct CameraStub { vec4 uFoliageShadowViewer; ivec4 uRenderOriginSector; };
CameraStub Cam;
struct WeatherLightLanes {
    vec4 uWeatherWindCount;
    vec4 uClimate;
    vec4 uWeatherWind[7];
    vec4 uVegetationInteractionCount;
    vec4 uVegetationInteractions[72];
};
WeatherLightLanes Light;
#define HAS_UV1
vec2 aUV1;
struct ProcThreeTreeWindProps { vec4 windStrength; vec4 windParams; float useSceneWindVolumes; float plantMotion; };
ProcThreeTreeWindProps Props;
)") + modifierText + R"(
layout(std430, set = 0, binding = 0) buffer ProbeOut { float values[5]; };
void main() {
    Cam.uFoliageShadowViewer = vec4(0.0);
    Cam.uRenderOriginSector = ivec4(0);
    Light.uWeatherWindCount = vec4(0.0);
    Light.uClimate = vec4(0.0);
    Props.windStrength = vec4(0.0, 0.0, 0.0, 0.0);
    Props.windParams = vec4(1.0, 1.0, 2.0, 0.0);
    Props.useSceneWindVolumes = 1.0;
    Props.plantMotion = MODE;
    aUV1 = vec2(Props.plantMotion > 3.5 ? 1.0 : 0.7, 0.4);
    InstanceData inst;
    inst.deformationTimeSeconds = 0.0;
    inst.instanceIndex = 1u;
    inst.modelMatrix = mat4(1.0);
    inst.sector = ivec3(0);

    vec3 tip = vec3(0.0, 2.0, 0.0);
    vec3 root = vec3(0.0, 0.0, 0.0);
    Light.uVegetationInteractionCount = vec4(0.0);
    values[4] = length(ModifyVertex(tip, inst) - tip);

    Light.uVegetationInteractionCount = vec4(1.0, 0.0, 0.0, 0.0);
    Light.uVegetationInteractions[0] = vec4(-0.4, 0.0, 0.0, 1.5);
    Light.uVegetationInteractions[1] = vec4(-0.4, 1.5, 0.0, 1.0);
    Light.uVegetationInteractions[2] = vec4(0.0, 0.5, 0.0, 0.0);
    values[0] = length(ModifyVertex(root, inst) - root);
    vec3 pushedPos = ModifyVertex(tip, inst) - tip;
    values[1] = pushedPos.x;
    values[2] = pushedPos.y;

    Light.uVegetationInteractions[1].w = -0.6;
    values[3] = (ModifyVertex(tip, inst) - tip).x;

    // An attachment high in the crown must stay put under both gusts and contact.
    if (Props.plantMotion > 2.5)
    {
        Props.windStrength = vec4(0.9, 0.0, 0.0, 1.0);
        aUV1.x = Props.plantMotion > 4.5 ? -1.0 : 0.0;
        values[4] += length(ModifyVertex(tip, inst) - tip);
    }
}
)";

    for (int mode = 0; mode <= 5; ++mode)
    {
        SCOPED_TRACE(mode);
        std::string variant = source;
        variant.replace(variant.find("= MODE;") + 2, 4, std::to_string(mode) + ".0");
        const auto probe = RunVegetationInteractionProbe(
            "procthreetree_wind_interaction_probe_" + std::to_string(mode),
            kRepoRoot / "Packages" / "procthreetree" / "Assets" / "Shaders", variant);
        if (!probe.SkipReason.empty())
            GTEST_SKIP() << probe.SkipReason;
        EXPECT_FLOAT_EQ(probe.TipZeroLen, 0.0f);
        EXPECT_FLOAT_EQ(probe.RootDisp, 0.0f);
        if (mode == 3)
        {
            EXPECT_FLOAT_EQ(probe.TipPosX, 0.0f);
            EXPECT_FLOAT_EQ(probe.TipPosY, 0.0f);
            EXPECT_FLOAT_EQ(probe.TipNegX, 0.0f);
        }
        else
        {
            EXPECT_GT(probe.TipPosX, 0.1f);
            EXPECT_LT(probe.TipPosY, -0.05f);
            EXPECT_LT(probe.TipNegX, -0.05f);
        }
    }
}
