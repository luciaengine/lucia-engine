// RenderServicesViewState.cpp
// Part of the RenderServices implementation — split by concern from the
// former single RenderServices.cpp. All files define members of the same
// RenderServices class; shared file-scope helpers live in RenderServicesDetail.h.
//
// The camera/view registries and persistent per-view state moved to ViewRegistry
// (A1.2 S1). What stays here is world-scoped extraction state (lights, post-
// process, fog, content digests), the effective-settings blenders that combine a
// per-view override from the registry with a world fallback, and the device
// writer WriteViewLightBuffer.
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/PathTracingService.h"
#include "Mathematics/Interpolation.h"
#include "Types/ColorUtils.h"
#include "Core/CpuProfiler.h"
#include "Core/Time.h"
#include "Engine/Rendering/IRenderFeature.h"

#include "Core/DebugMetrics.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialBinder.h"
#include "Engine/Rendering/MaterialCompiler.h"
#include "Engine/Rendering/ShaderGraphMaterial.h"
#include "Rendering/Geometry/VertexLayoutBuilder.h"
#include "Rendering/Materials/MaterialBuildService.h"
#include "Rendering/Materials/MaterialParamsLayout.h"
#include "Rendering/Materials/MaterialBuilder.h"
#include "Assets/AssetManager.h"
#include "Assets/BinaryAsset.h"
#include "Assets/MaterialAsset.h"
#include "Assets/ModelAsset.h"
#include "Assets/TextureAsset.h"
#include "Core/Application.h"
#include "Core/Engine.h"
#include "Engine/Rendering/ShadowMapRenderFeature.h"
#include "Engine/Rendering/ImageBasedLightingFeature.h"
#include "Engine/Rendering/IEnvironmentSource.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Engine/Rendering/RetargetRenderFeature.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Logger/Logger.h"
#include "Memory/ScratchScope.h"
#include "Rendering/Common/Utils.h"
#include "Rendering/Core/HashUtils.h"

#include <bit>
#include "Rendering/Core/BindlessResourceManager.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/DeviceFormatting.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Camera/CameraDerivation.h"
#include "Rendering/Core/CullingStrategy.h"
#include "Rendering/Core/FrustumCullingStrategy.h"
#include "Rendering/Core/GPUCulling.h"
#include "Rendering/Core/GPUDrawStreamBuilder.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Materials/MaterialHelper.h"
#include "Rendering/Materials/Shader/ShaderReflection.h"
#include "Rendering/Passes/SRGBEncodePass.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Rendering/Utils/BufferHelpers.h"
#include "Rendering/Utils/TextureUploadHelpers.h"
#include "Rendering/Utils/CubeLut/CubeLutFileParser.h"
#include "Rendering/Utils/CubeLut/CubeLutGpuUpload.h"
#include "Rendering/Core/NamedPushConstantWriter.h"
#include "Types/StringId.h"
#include "Mathematics/Matrix4x4.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Common/Frustum.h"
#include "Rendering/Common/MatrixUtils.h"

#include "Rendering/Core/ThreadingUtils.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cassert>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <span>
#include <sstream>
#include <string>
#include <vector>
#include "RenderServicesDetail.h"

namespace GameEngine
{
namespace Engine::Renderer
{
using namespace ::GameEngine::Rendering;

void RenderServices::SubmitLight(uint64 worldId, const ExtractedLight& light)
{
    auto& lights = m_WorldLights.GetOrInsert(worldId);
    if (lights.empty())
        lights.reserve(100);
    lights.push_back(light);
}

float DeliveredLuminance(const ExtractedLight& l)
{
    const float luma = ColorUtils::LinearRec709Luminance({l.color[0], l.color[1], l.color[2]});
    return std::max(luma, 0.0f) * std::max(l.intensity, 0.0f);
}

float LocalLightReach(GameEngine::Components::LightType type, GameEngine::Components::AreaLightShape shape, float range, float areaWidth,
                      float areaHeight, float areaRadius)
{
    const float reach = std::max(range, 0.0f);
    if (type != GameEngine::Components::LightType::Area)
        return reach;
    const float width = std::max(areaWidth, 0.001f);
    const float height = std::max(areaHeight, 0.001f);
    const float radius = std::max(areaRadius, 0.001f);
    switch (shape)
    {
    case GameEngine::Components::AreaLightShape::Rectangle: return reach + 0.5f * std::hypot(width, height);
    case GameEngine::Components::AreaLightShape::Disc:
    case GameEngine::Components::AreaLightShape::Sphere: return reach + radius;
    case GameEngine::Components::AreaLightShape::Cylinder: return reach + std::hypot(radius, 0.5f * height);
    }
    return reach;
}

namespace
{
// View-independent light importance for contribution ordering. Higher = keep
// first when the light list overflows a cap. Luminance-weighted radiant
// intensity scaled by spatial reach (range^2 ~ the screen/cluster footprint a
// light touches — the view-independent analog of "bigger/nearer"). Camera
// distance is deliberately NOT used: the world light list is shared across
// every view of the world and is index-coupled to the shadow builders'
// packedLightIndex, so a per-view sort would either desync shadows or force
// per-view light lists. Non-emitting lights sink to the bottom so they
// truncate first.
// Known residual: directional lights ride the same range^2 metric. Range is
// meaningless for them (extraction passes the component value through, default
// 10), so a directional authored with Range=0 scores 0 and sorts with the
// non-emitting lights — which can hand the primary-directional pick (see
// SelectPrimaryDirectional) to a weaker light. Tracked; not fixed here because
// changing the metric reorders every packed light index mid-frame consumer.
float LightContribution(const ExtractedLight& l)
{
    if (l.castsLight == 0u)
        return 0.0f;
    const float reach = l.range * l.range;
    return DeliveredLuminance(l) * std::max(reach, 0.0f);
}
} // namespace

void RenderServices::FinalizeWorldLights(uint64 worldId)
{
    std::vector<ExtractedLight>* const submitted = m_WorldLights.Find(worldId);
    if (!submitted)
        return;
    auto& lights = *submitted;
    const size_t count = lights.size();

    // Fail-visible: the engine lights up to kMaxDirectionalLights directionals
    // (strongest-first; cascaded shadows from the primary only). Directionals
    // past the cap contribute nothing, so say so once per episode instead of
    // silently ignoring them.
    size_t directionalCount = 0;
    for (const auto& l : lights)
    {
        if (l.type == GameEngine::Components::LightType::Directional)
            ++directionalCount;
    }
    if (directionalCount > kMaxDirectionalLights)
    {
        if (m_MultiDirectionalWarnedWorlds.Insert(worldId))
        {
            Logger::Log::Warning(
                "RenderServices: world {} extracted {} directional lights; lighting the strongest "
                "{} (cascaded shadows from the primary only). The remaining {} do not contribute.",
                worldId, directionalCount, kMaxDirectionalLights,
                directionalCount - kMaxDirectionalLights);
        }
    }
    else
    {
        m_MultiDirectionalWarnedWorlds.Erase(worldId);
    }

    if (count >= 2)
    {
        // Sort 16-byte keys (contribution, then id) in place of whole light records: the O(N log N) swaps stay
        // cheap at the kMaxClusteredLights cap. The records then go through a copy in the thread's scratch memory
        // back into the world's list, so the list keeps its storage from frame to frame.
        struct SortKey
        {
            float Contribution;
            uint32 Index;
            uint64 SortId;
        };
        Memory::ScratchScope scratch;
        const std::span<SortKey> keys = scratch.AllocateArrayForOverwrite<SortKey>(count);
        for (size_t i = 0; i < count; ++i)
            keys[i] = SortKey{LightContribution(lights[i]), static_cast<uint32>(i), lights[i].SortId};

        std::sort(keys.begin(), keys.end(),
                  [](const SortKey& a, const SortKey& b)
                  {
                      if (a.Contribution != b.Contribution)
                          return a.Contribution > b.Contribution; // strongest first
                      return a.SortId < b.SortId;                  // deterministic tie-break
                  });

        const std::span<const ExtractedLight> unsorted = scratch.CopyArray<ExtractedLight>(lights);
        for (size_t i = 0; i < count; ++i)
            lights[i] = unsorted[keys[i].Index];
    }

    // Light-list version: compares the bytes of the final sorted list with last frame's list, also
    // for 0 or 1 light, so an emptied list bumps it. The memcmp needs a record with no padding:
    // the static_assert pins the size, and a new member updates both.
    static_assert(sizeof(ExtractedLight) == 168,
                  "ExtractedLight layout changed — re-verify it stays padding-free "
                  "(the light-list version memcmp requires it) and update this size");
    std::vector<ExtractedLight>& snapshot = m_WorldLightSnapshots.GetOrInsert(worldId);
    const bool lightsChanged =
        snapshot.size() != lights.size() ||
        (!lights.empty() &&
         std::memcmp(snapshot.data(), lights.data(), lights.size() * sizeof(ExtractedLight)) != 0);
    if (lightsChanged)
    {
        uint64_t& version = m_WorldLightVersions.GetOrInsert(worldId);
        ++version;
        // Churn diagnostic (rate-limited): a version advancing every frame in
        // a static scene blocks the light-keyed elision families — name the
        // first differing light + byte so the unstable field is identifiable
        // from a log alone.
        if (version % 600 == 1 && snapshot.size() == lights.size() && !lights.empty())
        {
            const auto* a = reinterpret_cast<const uint8_t*>(snapshot.data());
            const auto* b = reinterpret_cast<const uint8_t*>(lights.data());
            const size_t total = lights.size() * sizeof(ExtractedLight);
            size_t firstDiff = 0;
            while (firstDiff < total && a[firstDiff] == b[firstDiff])
                ++firstDiff;
            if (firstDiff < total)
            {
                const size_t lightIdx = firstDiff / sizeof(ExtractedLight);
                const size_t fieldOff = firstDiff % sizeof(ExtractedLight);
                uint32_t oldWord = 0, newWord = 0;
                const size_t wordOff = firstDiff & ~size_t{3};
                std::memcpy(&oldWord, a + wordOff, sizeof(uint32_t));
                std::memcpy(&newWord, b + wordOff, sizeof(uint32_t));
                Logger::Log::Info("[IdleElision] world {} light-list churn: version {} — light {} "
                                  "(SortId {}) byte offset {} changed {:#x} -> {:#x}",
                                  worldId, version, lightIdx, lights[lightIdx].SortId, fieldOff,
                                  oldWord, newWord);
            }
        }
        snapshot = lights;
    }
}

std::span<const ExtractedLight> RenderServices::GetWorldLights(uint64 worldId) const
{
    const std::vector<ExtractedLight>* const lights = m_WorldLights.Find(worldId);
    if (!lights)
        return {};
    return *lights;
}

const ExtractedLight* SelectPrimaryDirectional(std::span<const ExtractedLight> sortedLights)
{
    for (const auto& l : sortedLights)
    {
        if (l.type == GameEngine::Components::LightType::Directional)
            return &l;
    }
    return nullptr;
}

const ExtractedLight* SelectLitPrimaryDirectional(std::span<const ExtractedLight> sortedLights)
{
    const ExtractedLight* primary = SelectPrimaryDirectional(sortedLights);
    if (!primary || primary->castsLight == 0u || !(DeliveredLuminance(*primary) > 0.0f))
        return nullptr;
    return primary;
}

std::optional<Mathematics::Vector3> TowardShadowCastingPrimaryDirectional(
    std::span<const ExtractedLight> sortedLights)
{
    constexpr float kMinLightDirectionLength = 1e-6f;
    const ExtractedLight* sun = SelectPrimaryDirectional(sortedLights);
    if (!sun || sun->castsShadows == 0)
        return std::nullopt;
    const Mathematics::Vector3 towardLight(-sun->directionWS[0], -sun->directionWS[1], -sun->directionWS[2]);
    const float length = towardLight.Length();
    if (!std::isfinite(length) || length <= kMinLightDirectionLength)
        return std::nullopt;
    return towardLight / length;
}

uint32 SelectShadedDirectionals(std::span<const ExtractedLight> sortedLights,
                                std::array<const ExtractedLight*, kMaxDirectionalLights>& out)
{
    const ExtractedLight* primary = SelectPrimaryDirectional(sortedLights);
    if (!primary)
        return 0;
    out[0] = primary;
    uint32 count = 1;
    for (const auto& l : sortedLights)
    {
        if (count >= kMaxDirectionalLights)
            break;
        if (l.type != GameEngine::Components::LightType::Directional || &l == primary)
            continue;
        if (l.castsLight == 0u || DeliveredLuminance(l) <= 0.0f)
            continue; // contributes nothing — don't spend a per-pixel BRDF on it
        out[count++] = &l;
    }
    return count;
}

// Rotation about the forward axis, relative to the same basis as the projected shader.
static float DirectionalProjectionRoll(const ExtractedLight& light)
{
    if (light.LightFunctionId == 0)
        return 0.0f;
    using Mathematics::Vector3;
    const Vector3 forward(light.directionWS[0], light.directionWS[1], light.directionWS[2]);
    const Vector3 reference = std::abs(forward.y) < 0.95f ? Vector3(0, 1, 0) : Vector3(0, 0, 1);
    const Vector3 right = Vector3::Cross(reference, forward).NormalizeOrZero();
    const Vector3 authored(light.rightWS[0], light.rightWS[1], light.rightWS[2]);
    return std::atan2(Vector3::Dot(authored, Vector3::Cross(forward, right)), Vector3::Dot(authored, right));
}

void PackForwardLightDirectionals(std::span<const ExtractedLight> sortedLights, ForwardLightUBO& ubo)
{
    // Primary: THE directional every shadow/fog/sky consumer agrees on — its
    // direction, color, intensity AND castsShadows gate all come from the one
    // light SelectPrimaryDirectional picks (never a weaker fill's flags).
    std::array<const ExtractedLight*, kMaxDirectionalLights> shaded{};
    const uint32 shadedCount = SelectShadedDirectionals(sortedLights, shaded);
    if (shadedCount == 0)
        return; // no directional: leave the zeroed lanes (count 0, dark sun)
    const ExtractedLight* sun = shaded[0];
    ubo.uSecondaryCount[1] = static_cast<float>(sun->LightFunctionId);
    ubo.uSecondaryCount[2] = DirectionalProjectionRoll(*sun);
    ubo.uLightDirWorld[0] = sun->directionWS[0];
    ubo.uLightDirWorld[1] = sun->directionWS[1];
    ubo.uLightDirWorld[2] = sun->directionWS[2];
    ubo.uLightDirWorld[3] = sun->intensity;
    ubo.uLightColorWorld[0] = sun->color[0];
    ubo.uLightColorWorld[1] = sun->color[1];
    ubo.uLightColorWorld[2] = sun->color[2];
    ubo.uLightColorWorld[3] = (sun->castsShadows != 0) ? 1.0f : 0.0f;

    // Secondaries: the next-strongest emitting directionals, additive and
    // unshadowed (the v1 semantic — cascades exist for the primary only, so a
    // secondary can brighten but never darken). Premultiplying color*intensity
    // here keeps the shader loop to one MAD per channel.
    uint32 packed = 0;
    for (uint32 i = 1; i < shadedCount; ++i)
    {
        const ExtractedLight& l = *shaded[i];
        ubo.uSecondaryDirs[packed][0] = l.directionWS[0];
        ubo.uSecondaryDirs[packed][1] = l.directionWS[1];
        ubo.uSecondaryDirs[packed][2] = l.directionWS[2];
        ubo.uSecondaryDirs[packed][3] = static_cast<float>(l.LightFunctionId);
        ubo.uSecondaryColors[packed][0] = l.color[0] * l.intensity;
        ubo.uSecondaryColors[packed][1] = l.color[1] * l.intensity;
        ubo.uSecondaryColors[packed][2] = l.color[2] * l.intensity;
        ubo.uSecondaryColors[packed][3] = DirectionalProjectionRoll(l);
        ++packed;
    }
    ubo.uSecondaryCount[0] = static_cast<float>(packed);
}

const PostProcessSettings RenderServices::kDefaultPostProcess{};
const ResolvedShadowSettings RenderServices::kDefaultShadowSettings{};
const ResolvedPathTracingSettings RenderServices::kDefaultPathTracingSettings{};

void RenderServices::SetWorldPostProcessSettings(uint64 worldId, const PostProcessSettings& settings)
{
    PostProcessSettings effective = settings;
    if (m_DeviceRenderBudget.has_value())
        m_DeviceRenderBudget->ApplyTo(effective);
    m_WorldPostProcess[worldId] = std::move(effective);
}

const PostProcessSettings& RenderServices::GetWorldPostProcessSettings(uint64 worldId) const
{
    const auto it = m_WorldPostProcess.find(worldId);
    if (it == m_WorldPostProcess.end())
        return kDefaultPostProcess;
    return it->second;
}

void RenderServices::SetWorldShadowSettings(uint64 worldId, const ResolvedShadowSettings& settings)
{
    ResolvedShadowSettings effective = settings;
    if (m_DeviceRenderBudget.has_value())
    {
        const bool supportsRT = m_Device && m_Device->GetCapabilities().supportsRayQuery;
        m_DeviceRenderBudget->ApplyTo(effective, supportsRT);
    }
    m_WorldShadowSettings[worldId] = effective;
}

const ResolvedShadowSettings& RenderServices::GetWorldShadowSettings(uint64 worldId) const
{
    const auto it = m_WorldShadowSettings.find(worldId);
    if (it == m_WorldShadowSettings.end())
        return kDefaultShadowSettings;
    return it->second;
}

void RenderServices::SetWorldPathTracingSettings(uint64 worldId, const ResolvedPathTracingSettings& settings)
{
    ResolvedPathTracingSettings effective = settings;
    if (m_DeviceRenderBudget.has_value())
        m_DeviceRenderBudget->ApplyTo(effective);
    m_WorldPathTracingSettings.InsertOrAssign(worldId, effective);
}

const ResolvedPathTracingSettings& RenderServices::GetWorldPathTracingSettings(uint64 worldId) const
{
    if (const auto* found = m_WorldPathTracingSettings.Find(worldId))
        return *found;
    return kDefaultPathTracingSettings;
}

bool RenderServices::IsPathTracingActiveForWorld(uint64 worldId) const
{
    const ResolvedPathTracingSettings& pt = GetWorldPathTracingSettings(worldId);
    return pt.Enabled && m_PathTracing && m_PathTracing->CanDeclarePass();
}

void RenderServices::SetDeviceRenderBudget(const DeviceRenderBudget& budget)
{
    m_DeviceRenderBudget = budget;
}

void RenderServices::ClearDeviceRenderBudget()
{
    m_DeviceRenderBudget.reset();
}

const DeviceRenderBudget* RenderServices::GetDeviceRenderBudget() const
{
    return m_DeviceRenderBudget.has_value() ? &(*m_DeviceRenderBudget) : nullptr;
}

void RenderServices::SetWorldRenderContentDigest(uint64 worldId, uint64 digest)
{
    m_WorldRenderContentDigests.InsertOrAssign(worldId, digest);
}

uint64 RenderServices::GetWorldRenderContentDigest(uint64 worldId) const
{
    const uint64* const digest = m_WorldRenderContentDigests.Find(worldId);
    return digest ? *digest : 0;
}

uint64 RenderServices::ComputeFeatureContentDigest(uint64 worldId) const
{
    uint64 digest = 0;
    ForEachFeature([&](const IRenderFeature& feature) { digest += feature.ContentDigest(worldId); });
    return digest;
}

const PostProcessSettings& RenderServices::GetEffectivePostProcessSettings(Rendering::ViewId viewId, uint64 worldId) const
{
    // A registry override REPLACES the world settings rather than blending into
    // them: an override is already a complete PostProcessSettings, so a view
    // that registers one takes it whole and only a view without one falls back.
    if (const PostProcessSettings* over = m_ViewRegistry.FindViewPostProcessOverride(viewId))
        return *over;
    return GetWorldPostProcessSettings(worldId);
}

void RenderServices::SetWorldVolumetricFogVolumes(uint64 worldId, std::vector<VolumetricFogLocalVolume> volumes)
{
    m_WorldVolumetricFogVolumes.InsertOrAssign(worldId, std::move(volumes));
}

std::span<const VolumetricFogLocalVolume> RenderServices::GetWorldVolumetricFogVolumes(uint64 worldId) const
{
    const std::vector<VolumetricFogLocalVolume>* const volumes = m_WorldVolumetricFogVolumes.Find(worldId);
    if (!volumes)
        return {};
    return *volumes;
}

std::span<const VolumetricFogLocalVolume> RenderServices::GetEffectiveVolumetricFogVolumes(Rendering::ViewId viewId, uint64 worldId) const
{
    if (const std::vector<VolumetricFogLocalVolume>* over =
            m_ViewRegistry.FindViewVolumetricFogVolumesOverride(viewId))
        return *over;
    return GetWorldVolumetricFogVolumes(worldId);
}

void RenderServices::SetWorldSpaceUIQuads(uint64 worldId,
                                          uint64 ownerToken,
                                          std::vector<WorldSpaceUIQuadSubmission> quads)
{
    std::vector<WorldSpaceUIQuadSubmission>* bucket = m_WorldSpaceUIQuads.Find(worldId);
    if (!bucket)
    {
        if (quads.empty())
            return;
        m_WorldSpaceUIQuads.InsertOrAssign(worldId, std::move(quads));
        return;
    }
    std::erase_if(*bucket, [ownerToken](const WorldSpaceUIQuadSubmission& q)
                  { return q.OwnerToken == ownerToken; });
    for (auto& q : quads)
        bucket->push_back(std::move(q));
}

void RenderServices::ClearWorldSpaceUIQuadsForOwner(uint64 ownerToken)
{
    for (auto& kv : m_WorldSpaceUIQuads)
    {
        std::erase_if(kv.second, [ownerToken](const WorldSpaceUIQuadSubmission& q)
                      { return q.OwnerToken == ownerToken; });
    }
}

std::vector<WorldSpaceUIQuadSubmission> RenderServices::GetWorldSpaceUIQuads(uint64 worldId) const
{
    std::vector<WorldSpaceUIQuadSubmission> out;
    auto appendWorld = [&out](const std::vector<WorldSpaceUIQuadSubmission>& src)
    { out.insert(out.end(), src.begin(), src.end()); };
    if (worldId == 0)
    {
        for (const auto& kv : m_WorldSpaceUIQuads)
            appendWorld(kv.second);
        return out;
    }
    if (const auto* bucket = m_WorldSpaceUIQuads.Find(worldId))
        appendWorld(*bucket);
    return out;
}

void RenderServices::SubmitGaussianSplats(uint64 worldId, GaussianSplatSubmission submission)
{
    const bool hasProcedural = submission.Procedural && !submission.ProceduralGeneratorShader.empty() &&
                               submission.ProceduralSplatCount > 0u;
    if (!hasProcedural && !submission.Cloud)
        return;
    std::vector<GaussianSplatSubmission>* bucket = m_WorldGaussianSplats.Find(worldId);
    if (!bucket)
    {
        std::vector<GaussianSplatSubmission> init;
        init.push_back(std::move(submission));
        m_WorldGaussianSplats.InsertOrAssign(worldId, std::move(init));
        return;
    }
    bucket->push_back(std::move(submission));
}

std::span<const GaussianSplatSubmission> RenderServices::GetWorldGaussianSplats(uint64 worldId) const
{
    const std::vector<GaussianSplatSubmission>* bucket = m_WorldGaussianSplats.Find(worldId);
    if (!bucket)
        return {};
    return *bucket;
}

void RenderServices::SubmitParticleMediaStamp(uint64 worldId, const ParticleMediaStamp& stamp)
{
    std::vector<ParticleMediaStamp>* bucket = m_WorldParticleMediaStamps.Find(worldId);
    if (!bucket)
    {
        std::vector<ParticleMediaStamp> init;
        init.push_back(stamp);
        m_WorldParticleMediaStamps.InsertOrAssign(worldId, std::move(init));
        return;
    }
    bucket->push_back(stamp);
}

std::span<const ParticleMediaStamp> RenderServices::GetWorldParticleMediaStamps(uint64 worldId) const
{
    const std::vector<ParticleMediaStamp>* bucket = m_WorldParticleMediaStamps.Find(worldId);
    if (!bucket)
        return {};
    return *bucket;
}

void RenderServices::SetViewRainWindowField(Rendering::RenderGraph::RGFrame& frame, ViewId viewId,
                                            Rendering::RenderGraph::RGTexture tex, uint32_t bindlessIndex)
{
    auto& vfr = ViewFrameRGFor(frame, viewId);
    vfr.RainWindowFieldTex = tex;
    vfr.RainWindowFieldBindlessIndex = bindlessIndex;
    m_ViewRainWindowBindless.InsertOrAssign(static_cast<uint32_t>(viewId), bindlessIndex);
}

void RenderServices::SetViewSnowField(Rendering::RenderGraph::RGFrame& frame, ViewId viewId,
                                      Rendering::RenderGraph::RGTexture tex,
                                      Rendering::RenderGraph::RGFrame::TypedUpload<SnowFieldGPU> data)
{
    auto& vfr = ViewFrameRGFor(frame, viewId);
    vfr.SnowTrackFieldTex = tex;
    vfr.SnowFieldData = data;
}

void RenderServices::PackViewMaterialGlobals(ViewId viewId, uint64 worldId, ForwardLightUBO& ubo) const
{
    const auto& settings = GetEffectivePostProcessSettings(viewId, worldId);
    const WeatherWindGPU* wind = m_WorldWeatherWind.Find(worldId);
    ubo.WeatherWind = wind ? *wind : WeatherWindGPU{};
    if (const auto* values = m_WorldMaterialCollectionValues.Find(worldId))
        ubo.CollectionOverrides = *values;
    // The free fourth lane follows the same per-view override as RainStreaks.
    ubo.uSecondaryCount[3] = settings.RainSettingsActive ? Math::Clamp01(settings.RainIntensity) : 0.0f;
    ubo.WeatherWind.Count[1] = std::clamp(settings.WaterDropSize, 0.25f, 2.0f);
    ubo.WeatherWind.Count[2] = std::clamp(settings.WaterRippleSpeed, 0.0f, 4.0f);
    ubo.WeatherWind.Shelter.Elevation.z = std::clamp(settings.SurfaceDropSize, 0.25f, 6.0f);
    ubo.WeatherWind.Shelter.Elevation.w = 1.0f + Math::Clamp01(settings.SurfaceDropSharpness);
    const uint32_t* rainIdx = m_ViewRainWindowBindless.Find(static_cast<uint32_t>(viewId));
    ubo.WeatherWind.Count[3] = (rainIdx && *rainIdx != 0u) ? static_cast<float>(*rainIdx + 1u) : 0.0f;
    ubo.VegetationInteractions = {};
    if (const auto* interactions = m_WorldVegetationInteractions.Find(worldId); interactions && !interactions->empty())
    {
        const uint32_t count = static_cast<uint32_t>(std::min<size_t>(
            interactions->size(), Rendering::kMaxForwardVegetationInteractions));
        ubo.VegetationInteractions.Count[0] = static_cast<float>(count);
        std::memcpy(ubo.VegetationInteractions.Volumes, interactions->data(),
                    static_cast<size_t>(count) * sizeof(Rendering::VegetationInteractionVolumeGPU));
    }
}

bool RenderServices::HasActiveWeatherWind(uint64 worldId) const
{
    const WeatherWindGPU* wind = m_WorldWeatherWind.Find(worldId);
    if (!wind || wind->Count[0] < 1.0f)
        return false;
    const uint32 count = std::min<uint32>(static_cast<uint32>(wind->Count[0]), kMaxWeatherWindVolumes);
    for (uint32 i = 0; i < count; ++i)
    {
        const float vx = wind->Volumes[i].VelocityWeight[0];
        const float vz = wind->Volumes[i].VelocityWeight[2];
        if (vx * vx + vz * vz > 1e-8f)
            return true;
    }
    return false;
}

uint64_t RenderServices::WeatherWindContentKey(uint64 worldId) const
{
    const WeatherWindGPU* wind = m_WorldWeatherWind.Find(worldId);
    if (!wind || wind->Count[0] < 1.0f)
        return 0u;
    const uint32 count = std::min<uint32>(static_cast<uint32>(wind->Count[0]), kMaxWeatherWindVolumes);
    uint64_t key = Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, count);
    return Hashing::Fnv1a64(wind->Volumes, static_cast<size_t>(count) * sizeof(WeatherWindVolumeGPU), key);
}

uint64_t RenderServices::CurrentDeformationTimeKey() const
{
    const float t = const_cast<ViewTemporalHistory&>(m_ViewTemporalHistory)
                        .ResolveDeformationClock(Time::GetCumulativeSeconds())
                        .TimeSeconds;
    return static_cast<uint64_t>(std::bit_cast<uint32_t>(t));
}

ForwardLightUBO RenderServices::BuildViewLightUBO(ViewId viewId, uint64 worldId)
{
    ForwardLightUBO ubo{};
    // Identity light VP (these views have no shadow map).
    ubo.uLightVP[0] = ubo.uLightVP[5] = ubo.uLightVP[10] = ubo.uLightVP[15] = 1.0f;
    // No default light — caller must SubmitLight() before WriteViewLightBuffer().

    // Directionals: primary (shadowed) + unshadowed secondaries, packed from
    // the strongest-first finalized list by the shared packer — the same
    // primary the shadow node emits cascades for.
    const auto lights = GetWorldLights(worldId);
    PackForwardLightDirectionals(lights, ubo);
    for (const auto& l : lights)
    {
        if (l.type == GameEngine::Components::LightType::Ambient)
        {
            ubo.uAmbient[0] = l.color[0];
            ubo.uAmbient[1] = l.color[1];
            ubo.uAmbient[2] = l.color[2];
            ubo.uAmbient[3] = l.intensity;
        }
    }

    // xy: the process-wide globals. zw: the endpoint lanes a deforming vertex
    // stage stamps into its InstanceData — the deformation lane rebased against
    // the origin every view shares so two endpoints of one frame difference
    // exactly, the scroll lane on its existing bounded wrap.
    ubo.uTimeParams[0] = GetShaderAnimationTimeSeconds();
    ubo.uTimeParams[1] = GetScrollAnimationTimeSeconds();
    ubo.uTimeParams[2] =
        m_ViewTemporalHistory.ResolveDeformationClock(Time::GetCumulativeSeconds()).TimeSeconds;
    ubo.uTimeParams[3] = ubo.uTimeParams[1];
    PackViewMaterialGlobals(viewId, worldId, ubo);
    return ubo;
}

void RenderServices::WriteViewLightBuffer(ViewId viewId)
{
    const ViewDesc* view = m_ViewRegistry.FindViewDesc(viewId);
    if (!view || !m_Device)
        return;

    // Each view uses the same ring position for a given device frame token.
    auto& perView = m_ViewRegistry.PerView(viewId);
    auto& lightBuffer = perView.SelectLightBuffer(static_cast<uint32_t>(
        m_LightRingFrameCounter.Tick(m_Device->GetFrameAdvanceToken()) % m_Device->GetFrameRingDepth()));
    if (!lightBuffer.IsValid())
    {
        Rendering::BufferDesc bufferDescription{};
        bufferDescription.size = sizeof(ForwardLightUBO);
        bufferDescription.usage = static_cast<uint32_t>(Rendering::BufferUsage::Uniform);
        bufferDescription.memoryUsage = Rendering::BufferMemoryUsage::Upload;
        // FrameSlotted: one slot of the per-view ring indexed above, so a host
        // write outside an acquired frame races whichever frame still holds it.
        bufferDescription.flags = Rendering::BufferCreateFlags::PersistentlyMapped |
                   Rendering::BufferCreateFlags::FrameSlotted;
        bufferDescription.debugName = "RenderServices.ViewLightUBO";
        lightBuffer = m_Device->CreateBuffer(bufferDescription);
        if (!lightBuffer.IsValid())
            return;
    }

    const ForwardLightUBO lightData = BuildViewLightUBO(viewId, view->worldId);

    m_Device->UpdateBuffer(lightBuffer, 0, sizeof(lightData), &lightData);
}

} // namespace Engine::Renderer
} // namespace GameEngine
