#include "Engine/Rendering/Pipeline/Nodes/LightUploadNode.h"

#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/LightProfileCache.h"
#include "Engine/Rendering/RainWindowFieldFeature.h"
#include "Engine/Rendering/SnowFieldFeature.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Components/Rendering/IesProfile.h"
#include "Core/Time.h"

#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Types/StringId.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;
static_assert(sizeof(LightUploadNode::GPULightPacked) == 144, "GPULightPacked must be 144 bytes");

namespace
{
void LogClusteredLightOverflow(const ViewDesc& view, uint32_t droppedCount, uint32_t totalCount)
{
    const std::string viewId = "view " + std::to_string(static_cast<uint32_t>(view.id));
    const std::string label = (view.debugName != nullptr && view.debugName[0] != '\0')
                                  ? (std::string("\"") + view.debugName + "\" (" + viewId + ")")
                                  : viewId;
    const std::string limitText = FormatGroupedInteger(kMaxClusteredLights);
    Logger::Log::Warning(
        "Clustered lighting: {} dropped {} of {} (limit {} per view), keeping the strongest {}. "
        "Reduce active point, spot, or area lights or cull distant lights to stay within {} per view. "
        "Debug statistics report the dropped count (droppedClusteredLights).",
        label, FormatCount(droppedCount, "clustered light", "clustered lights"), FormatGroupedInteger(totalCount),
        limitText, limitText, limitText);
}
} // namespace

bool LightUploadNode::IsBufferedLight(const ExtractedLight& light)
{
    return light.type != GameEngine::Components::LightType::Directional &&
           light.type != GameEngine::Components::LightType::Ambient;
}

LightUploadNode::GPULightPacked LightUploadNode::PackLight(const ExtractedLight& in, const CameraData& camera,
                                                           int32_t shadowSlot)
{
    GPULightPacked p{};
    p.type = static_cast<uint32_t>(in.type);
    p.castsShadows = in.castsShadows;
    p.areaShape = static_cast<uint32_t>(in.areaShape);
    p.castsLight = in.castsLight;
    const float inner = std::clamp(in.innerAngle, 0.0f, 3.1415926f);
    const float outer = std::clamp(in.outerAngle, 0.0f, 3.1415926f);
    p.spotCosInner = std::cos(std::min(inner, outer));
    p.spotCosOuter = std::cos(std::max(inner, outer));
    const Mathematics::Vector3 position = ViewRelativePoint(camera, in.positionWS);
    p.position[0] = position.x;
    p.position[1] = position.y;
    p.position[2] = position.z;
    p.range = in.range;
    p.directionWS[0] = in.directionWS[0];
    p.directionWS[1] = in.directionWS[1];
    p.directionWS[2] = in.directionWS[2];
    p.areaRightWS[0] = in.rightWS[0];
    p.areaRightWS[1] = in.rightWS[1];
    p.areaRightWS[2] = in.rightWS[2];
    p.areaUpWS[0] = in.upWS[0];
    p.areaUpWS[1] = in.upWS[1];
    p.areaUpWS[2] = in.upWS[2];
    p.intensity = in.intensity;
    p.color[0] = in.color[0];
    p.color[1] = in.color[1];
    p.color[2] = in.color[2];
    p.areaWidth = std::max(in.areaWidth, 0.001f);
    p.areaHeight = std::max(in.areaHeight, 0.001f);
    p.areaRadius = std::max(in.areaRadius, 0.001f);
    p.falloffMode = static_cast<float>(static_cast<uint32_t>(in.falloff));
    p.decay = std::max(in.decay, 0.0f);
    p.fogContribution = std::max(in.fogContribution, 0.0f);
    p.fogDensityBoost = std::max(in.fogDensityBoost, 0.0f);
    p.fogOriginFade = Math::Clamp01(in.fogOriginFade);
    p.fogAnisotropy = std::clamp(in.fogAnisotropy, -0.95f, 0.95f);
    p.shadowSlot = shadowSlot;
    p.lightFunctionId = static_cast<int32_t>(in.LightFunctionId);
    return p;
}

void LightUploadNode::CollectPackedLights(std::span<const ExtractedLight> lights,
                                          const Rendering::CameraData& camera,
                                          std::span<const int32_t> shadowSlotOfCluster,
                                          std::vector<GPULightPacked>& outPacked)
{
    outPacked.clear();
    uint32_t writeIdx = 0;
    for (const auto& in : lights)
    {
        if (!IsBufferedLight(in))
            continue;
        if (writeIdx >= kMaxBufferedLights)
            break;
        const int32_t shadowSlot = writeIdx < shadowSlotOfCluster.size() ? shadowSlotOfCluster[writeIdx] : -1;
        outPacked.push_back(PackLight(in, camera, shadowSlot));
        ++writeIdx;
    }
}

uint32_t LightUploadNode::AssignLightProfileSlots(std::span<GPULightPacked> packed,
                                                  const Components::LightProfileLibrary& library)
{
    std::array<uint16_t, Components::kIesProfileMaxPerView> profileIds{};
    uint32_t profileCount = 0;
    for (GPULightPacked& light : packed)
    {
        light.iesProfileSlot = -1;
        if ((light.type != 1u && light.type != 2u) || light.lightFunctionId < static_cast<int32_t>(Components::kIesProfileIdFirst) ||
            light.lightFunctionId > static_cast<int32_t>(Components::kIesProfileIdLast))
            continue;
        const uint16_t id = static_cast<uint16_t>(light.lightFunctionId);
        if (!library.Find(id))
            continue;
        int32_t slot = -1;
        for (uint32_t i = 0; i < profileCount; ++i)
        {
            if (profileIds[i] == id)
            {
                slot = static_cast<int32_t>(i);
                break;
            }
        }
        if (slot < 0)
        {
            if (profileCount >= Components::kIesProfileMaxPerView)
                continue;
            slot = static_cast<int32_t>(profileCount);
            profileIds[profileCount++] = id;
        }
        light.iesProfileSlot = slot;
    }
    return profileCount;
}

uint32_t LightUploadNode::PackLightProfileTable(std::span<const GPULightPacked> packed,
                                                const Components::LightProfileLibrary& library,
                                                std::vector<float>& outFloats)
{
    outFloats.clear();
    uint32_t profileCount = 0;
    std::array<const Components::IesProfile*, Components::kIesProfileMaxPerView> bySlot{};
    for (const GPULightPacked& light : packed)
    {
        if (light.iesProfileSlot < 0 || light.iesProfileSlot >= static_cast<int32_t>(Components::kIesProfileMaxPerView))
            continue;
        const Components::IesProfile* profile = library.Find(static_cast<uint16_t>(light.lightFunctionId));
        if (!profile)
            continue;
        bySlot[static_cast<size_t>(light.iesProfileSlot)] = profile;
        profileCount = std::max(profileCount, static_cast<uint32_t>(light.iesProfileSlot) + 1u);
    }
    if (profileCount == 0u)
        return 0u;

    constexpr size_t kSamplesPerProfile = Components::kIesProfileSampleCount;
    outFloats.assign(Components::kIesProfileHeaderFloats + size_t(profileCount) * kSamplesPerProfile, 0.0f);
    const std::array<uint32_t, 4> header{profileCount, Components::kIesProfileVerticalSamples,
                                         Components::kIesProfileHorizontalSamples, 0u};
    std::memcpy(outFloats.data(), header.data(), sizeof(header));
    for (uint32_t slot = 0; slot < profileCount; ++slot)
    {
        if (!bySlot[slot])
            continue;
        const auto grid = bySlot[slot]->CanonicalGrid();
        std::copy(grid.begin(), grid.end(),
                  outFloats.data() + Components::kIesProfileHeaderFloats + size_t(slot) * kSamplesPerProfile);
    }
    return profileCount;
}

LightUploadNode::LightBufferUpload LightUploadNode::UploadLightBuffer(Rendering::RenderGraph::RGFrame& frame,
                                                                     std::span<const ExtractedLight> lights,
                                                                     const Rendering::CameraData& camera,
                                                                     std::span<const int32_t> shadowSlotOfCluster)
{
    std::vector<GPULightPacked> packed;
    CollectPackedLights(lights, camera, shadowSlotOfCluster, packed);
    const auto library = LightProfileCache::Snapshot();
    AssignLightProfileSlots(packed, *library);
    std::vector<float> profileFloats;
    const uint32_t profileCount = PackLightProfileTable(packed, *library, profileFloats);
    const uint32_t clusterableCount = static_cast<uint32_t>(packed.size());

    // At least one (zeroed) record even with no clusterable lights: WebGPU
    // validates the binding against the WGSL struct's minimum size, which
    // counts one element of the runtime light array; the header's count=0
    // keeps the shader from reading it.
    const size_t bytes =
        kLightBufferHeaderBytes + size_t(std::max(clusterableCount, 1u)) * sizeof(GPULightPacked);
    const auto alloc = frame.AllocUpload(bytes, 256);
    if (!alloc.Ptr)
        return {};

    uint8_t* dst = static_cast<uint8_t*>(alloc.Ptr);
    std::memset(dst, 0, bytes);
    std::memcpy(dst, &clusterableCount, sizeof(uint32_t));
    if (clusterableCount > 0u)
        std::memcpy(dst + kLightBufferHeaderBytes, packed.data(), size_t(clusterableCount) * sizeof(GPULightPacked));

    LightBufferUpload result{alloc.Buffer, alloc.Offset, bytes, {}};
    if (profileCount > 0u)
    {
        const size_t profileBytes = profileFloats.size() * sizeof(float);
        const auto profileAlloc = frame.AllocUpload(profileBytes, 16);
        if (profileAlloc.Ptr)
        {
            std::memcpy(profileAlloc.Ptr, profileFloats.data(), profileBytes);
            result.Profiles = {profileAlloc.Buffer, profileAlloc.Offset, profileBytes};
        }
    }
    return result;
}

bool LightUploadNode::Initialize(std::string nodeId, std::string nodeJson, std::string* outError)
{
    m_Id = std::move(nodeId);
    m_Json = std::move(nodeJson);
    m_ForwardBufferRef.clear();

    try
    {
        auto parsedJson = nlohmann::json::parse(m_Json);
        if (parsedJson.is_object())
        {
            if (parsedJson.contains("forwardBuffer") && parsedJson["forwardBuffer"].is_string())
                m_ForwardBufferRef = parsedJson["forwardBuffer"].get<std::string>();
            if (parsedJson.contains("buffer") && parsedJson["buffer"].is_string())
            {
                m_BufferRef = parsedJson["buffer"].get<std::string>();
            }
        }
    }
    catch (const std::exception& exception)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + exception.what();
        return false;
    }

    return true;
}

void LightUploadNode::DeclareForView(ViewDeclare& declare)
{
    // Pack exact-size clustered lights into the upload ring. Directional and ambient lights stay in LightUBO.
    const auto* viewDesc = declare.Services.Views().FindViewDesc(declare.View.id);
    const uint64_t worldId = viewDesc ? viewDesc->worldId : 0u;
    // Pre-sorted strongest-first by RenderServices::FinalizeWorldLights, so the
    // kMaxBufferedLights truncation keeps the top-contribution lights deterministically.
    const auto lights = declare.Services.GetWorldLights(worldId);

    if (!m_ForwardBufferRef.empty())
    {
        auto forward = declare.Frame.AllocUpload<ForwardLightUBO>();
        if (forward.Ptr)
        {
            ForwardLightUBO ubo{};
            ubo.uLightVP[0] = ubo.uLightVP[5] = ubo.uLightVP[10] = ubo.uLightVP[15] = 1.0f;
            PackForwardLightDirectionals(lights, ubo);
            for (const auto& light : lights)
            {
                if (light.type != GameEngine::Components::LightType::Ambient || !light.castsLight)
                    continue;
                for (size_t i = 0; i < 3; ++i)
                    ubo.uAmbient[i] += light.color[i] * light.intensity;
            }
            ubo.uAmbient[3] = 1.0f;
            ubo.uTimeParams[0] = declare.Services.GetShaderAnimationTimeSeconds();
            ubo.uTimeParams[1] = declare.Services.GetScrollAnimationTimeSeconds();
            ubo.uTimeParams[2] =
                declare.Services.TemporalHistory().ResolveDeformationClock(Time::GetCumulativeSeconds()).TimeSeconds;
            ubo.uTimeParams[3] = ubo.uTimeParams[1];
            const PostProcessSettings& pp =
                declare.Services.GetEffectivePostProcessSettings(declare.View.id, worldId);
            float worldRain = 0.0f;
            if (pp.RainSettingsActive != 0)
                worldRain = Math::Clamp01(pp.RainIntensity);
            else if (const auto* ww = declare.Services.FindWorldWeatherWind(worldId); ww && ww->Climate[3] > 0.5f)
                worldRain = Math::Clamp01(ww->Climate[0]);
            if (worldRain > 0.01f && !declare.Services.GetProfile().IsCompat())
            {
                Rendering::RenderGraph::RGTexture rainWinTex{};
                uint32_t rainWinBindless = 0u;
                auto& rainWin = declare.Services.EnsureFeature<RainWindowFieldFeature>();
                if (rainWin.DeclareFrame(declare.Frame, declare.Services, worldId, worldRain,
                                         pp.WaterDropSize, pp.WaterRippleSpeed,
                                         static_cast<float>(Time::GetCumulativeSeconds()),
                                         rainWinTex, rainWinBindless))
                {
                    declare.Services.SetViewRainWindowField(declare.Frame, declare.View.id, rainWinTex, rainWinBindless);
                }
            }
            else
            {
                declare.Services.SetViewRainWindowField(declare.Frame, declare.View.id, {}, 0u);
            }
            const auto* weatherWind = declare.Services.FindWorldWeatherWind(worldId);
            const bool snowActive = weatherWind && weatherWind->Snow.Cover.x * weatherWind->Snow.Optics.w > 0.001f;
            if (snowActive)
            {
                if (auto* snowFeature = declare.Services.GetFeature<SnowFieldFeature>())
                {
                    Rendering::RenderGraph::RGTexture snowTrackTex{};
                    SnowFieldGPU snowFieldUbo{};
                    if (snowFeature->DeclareTrackField(declare.Frame, declare.Services, worldId,
                                                       snowTrackTex, snowFieldUbo))
                    {
                        auto snowUpload = declare.Frame.AllocUpload<SnowFieldGPU>();
                        if (snowUpload.Valid())
                        {
                            *snowUpload.Ptr = snowFieldUbo;
                            declare.Services.SetViewSnowField(declare.Frame, declare.View.id, snowTrackTex, snowUpload);
                        }
                    }
                }
            }
            else
            {
                declare.Services.SetViewSnowField(declare.Frame, declare.View.id, {}, {});
            }
            declare.Services.PackViewMaterialGlobals(declare.View.id, worldId, ubo);
            std::memcpy(forward.Ptr, &ubo, sizeof(ubo));
            declare.PublishBuffer(m_ForwardBufferRef, {forward.Buffer, forward.Offset, sizeof(ubo), {}});
        }
    }

    uint32_t totalClusterable = 0;
    for (const auto& light : lights)
    {
        if (IsBufferedLight(light))
            ++totalClusterable;
    }

    const uint32_t uploadedCount = std::min(totalClusterable, kMaxClusteredLights);
    const uint32_t droppedCount = totalClusterable - uploadedCount;

    // Point-shadow atlas slot of each buffered light, by its buffer index. Computed once per (view,
    // frame) by the shadow assignment; -1 for lights the atlas budget did not admit.
    const auto cameraData = declare.Services.Views().ResolveCameraData(declare.View.id);
    const LightBufferUpload upload = UploadLightBuffer(
        declare.Frame, lights, cameraData,
        declare.Services.PointShadowSlotOfCluster(declare.View.id, worldId, cameraData));
    if (!upload.Valid())
        return;
    if (upload.Profiles.Valid())
        declare.Services.BindViewFrameBuffer(declare.Frame, declare.View.id, HashStringId("LightProfiles"),
                                             upload.Profiles.Buffer, upload.Profiles.Offset, upload.Profiles.Bytes);

    auto& perView = declare.Services.Views().PerView(declare.View.id);
    perView.DroppedClusteredLights = droppedCount;
    if (droppedCount > 0u)
    {
        if (!perView.ClusteredLightOverflowWarned)
        {
            perView.ClusteredLightOverflowWarned = true;
            LogClusteredLightOverflow(declare.View, droppedCount, totalClusterable);
        }
    }
    else
    {
        perView.ClusteredLightOverflowWarned = false;
    }

    declare.PublishBuffer(m_BufferRef, {upload.Buffer, upload.Offset, upload.Bytes, /*Graph*/ {}});
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
