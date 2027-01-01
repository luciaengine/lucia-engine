#include "IslandFeature.h"
#include "Composite.inl"
#include "IslandLight.h"

#include "Components/Hierarchy.h"
#include "Components/Rendering/Look.h"
#include "Components/Rendering/PostProcessEffects/HeightFogEffect.h"
#include "Components/SceneViewHidden.h"
#include "Components/Weather/WeatherManager.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/DrawCommand.h"
#include "Engine/Rendering/FogSunLightingResolver.h"
#include "Engine/Rendering/HeightFogParamsUBO.h"
#include "Engine/Rendering/Pipeline/Nodes/HeightFogParamsUploadNode.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ViewExposureScale.h"
#include "Engine/Rendering/VolumetricFogRenderer.h"
#include "Engine/Rendering/WindVolumeResolver.h"
#include "Engine/Weather/WeatherSystem.h"
#include "Logger/Logger.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Core/ReverseZ.h"
#include "Types/StringId.h"
#include "WindECS/Systems/SceneWindSystem.h"

#include <cmath>
#include <cstring>

#include <nlohmann/json.hpp>

namespace GameEngine::Shadeland
{
namespace
{
using namespace Rendering;
using namespace Engine::Renderer;
using Json = nlohmann::json;

Json CameraVector(glm::vec3 local)
{
    return {local.x, local.y, -local.z};
}
} // namespace

IslandFeature::IslandFeature(RenderServices& services)
    : m_Subscription(services.EnsureFeature<CameraSurfaceFeature>().Subscribe(
          {.Draw = [this](ForwardEmitContext& context, RenderGraph::RGTexture depth, MaterialKeyword keywords)
           { Emit(context, depth, keywords); },
           .HasResolvedMaterial = [this, &services](ViewId view)
           {
              std::lock_guard lock(m_Mutex);
              return VisibleIsland(services,view)!=nullptr; }}))
{
}

IslandFeature::~IslandFeature()
{
    m_Subscription = {};
    ReleaseAll();
}

bool IslandFeature::WritesDynamicDepth() const
{
    std::lock_guard lock(m_Mutex);
    return !m_Worlds.Empty();
}

void IslandFeature::Release(View& view)
{
    view.Native.reset();
    view.Output = {};
}

void IslandFeature::ReleaseAll()
{
    for (auto& [id, view] : m_Views)
        Release(*view);
    m_Views.Clear();
    if (m_Device)
    {
        if (m_Indices.IsValid())
            m_Device->DestroyBuffer(m_Indices);
        if (m_Linear.IsValid())
            m_Device->DestroySampler(m_Linear);
        if (m_Point.IsValid())
            m_Device->DestroySampler(m_Point);
    }
    m_Indices = {};
    m_Point = {};
    m_Linear = {};
    m_Meta = {};
    m_Pipeline = {};
    m_Device = nullptr;
}

void IslandFeature::OnDeviceRebuilt(IDevice*)
{
    std::lock_guard lock(m_Mutex);
    ReleaseAll();
}

void IslandFeature::OnViewReleased(ViewId id)
{
    std::lock_guard lock(m_Mutex);
    if (auto* view = m_Views.Find(id))
        Release(**view);
    m_Views.Erase(id);
}

void IslandFeature::Clear(uint64_t world)
{
    std::lock_guard lock(m_Mutex);
    m_Worlds.Erase(world);
    m_Views.EraseIf([&](ViewId, const auto& view)
                    {
        if (view->World != world)
            return false;
        Release(*view);
        return true; });
}

void IslandFeature::Extract(ECS::World& world, float dt)
{
    std::vector<Instance> instances;
    world.Query<ECS::Read<Components::ShadelandIsland>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::ShadelandIsland& settings, const Components::WorldTransform& pose)
        {
            instances.push_back({entity, settings, pose,
                                 world.HasComponent<Components::SceneViewHiddenInHierarchy>(entity)});
            // Legacy single-entity islands carry both environments themselves.
            instances.back().Ocean.Enabled = instances.back().Sky.Enabled = settings.Layout == 0;
        });
    if (instances.empty())
        return Clear(world.GetWorldId());
    // Resolve the child components into one snapshot so brush hits, shoreline,
    // clouds and terrain always see the same tide and light in a given frame.
    const auto gather = [&]<class T>(Visibility Instance::* visibility)
    {
        world.Query<ECS::Read<T>, ECS::Read<Components::Parent>>().Each(
            [&](ECS::EntityHandle entity, const T& part, const Components::Parent& parent)
            {
                for (auto& island : instances)
                    if (island.Entity == parent.Entity)
                    {
                        island.*visibility = {true, world.HasComponent<Components::SceneViewHiddenInHierarchy>(entity)};
                        std::ranges::copy(part.Values, island.Settings.Values.begin() + T::First);
                    }
            });
    };
    gather.template operator()<Components::ShadelandOcean>(&Instance::Ocean);
    gather.template operator()<Components::ShadelandSky>(&Instance::Sky);
    const auto manager = Engine::WeatherSystem::FindManager(world);
    const auto* weather = manager.IsValid() ? world.GetComponent<Components::WeatherManager>(manager) : nullptr;
    const auto wind = WindECS::SceneWindQuery(world);
    for (auto& island : instances)
    {
        const int look = std::clamp(int(island.Settings.Values[Setting::Look]), 0, 8);
        const auto& preset = kLooks[look];
        island.Hour = look ? preset.Hour : weather ? float(weather->TimeOfDayHours)
                                                   : 12.f;
        island.Rain = weather ? weather->Rain : preset.Rain;
        island.Mist = std::max(island.Settings.Values[Setting::Mist], weather ? weather->Fog : 0.f);
        const auto point = island.Pose.GetPosition();
        const auto gust = wind.SampleNow(point);
        const auto local = WindVolumeResolver::ResolveAt(world, point, {gust.x, gust.y, gust.z});
        island.Wind = {local.VelocityX, local.VelocityY, local.VelocityZ};
    }
    std::lock_guard lock(m_Mutex);
    // Advance once per world update. Secondary cameras must see the same waves and fish.
    const auto* previous = m_Worlds.Find(world.GetWorldId());
    for (auto& island : instances)
    {
        if (previous)
            for (const auto& old : *previous)
                if (old.Entity == island.Entity)
                {
                    island.Time = old.Time;
                    island.Beat = old.Beat;
                    island.DriftX = old.DriftX;
                    island.DriftZ = old.DriftZ;
                    break;
                }
        island.Time += dt;
        island.Beat += dt / (island.Settings.Values[2] * (kLooks[std::clamp(int(island.Settings.Values[Setting::Look]), 0, 8)].Rain > 0 ? 4.4f / 5.4f : 1.f));
        // Integrate displacement so changing direction or strength never jumps the clouds.
        const auto& basis = island.Pose.Basis.GetGLM();
        if (std::abs(glm::determinant(basis)) >= 1e-12f)
        {
            const auto v = glm::inverse(basis) * static_cast<glm::vec3>(island.Wind);
            const auto velocity = glm::vec2(v.x, -v.z) * (glm::length(basis[0]) / 8.0f);
            const auto displacement = velocity * (dt / std::max(1.0f, glm::length(velocity) / 2.5f));
            island.DriftX += displacement.x;
            island.DriftZ += displacement.y;
        }
    }
    m_Worlds.InsertOrAssign(world.GetWorldId(), std::move(instances));
}

bool IslandFeature::Initialize(IDevice& device)
{
    if (m_Device)
        return std::ranges::all_of(m_Pipeline, [](auto id)
                                   { return id.IsValid(); }) &&
               m_Indices.IsValid() && m_Linear.IsValid() && m_Point.IsValid();
    m_Device = &device;
    static_assert(std::size(kCompositeVariants) == std::tuple_size_v<decltype(m_Pipeline)>);
    for (size_t variant = 0; variant < std::size(kCompositeVariants); ++variant)
    {
        DescriptorSetLayoutDesc layout{};
        layout.debugName = "Island";
        DescriptorSetMeta set{};
        constexpr const char* names[] = {"IslandParams", "islandColor", "islandDepth", "IslandHeightFog", "islandInfo", "ge_gtaoTex"};
        for (uint32_t slot = 0; slot < std::size(names); ++slot)
        {
            if ((variant == 8 && slot != 0 && slot != 2) ||
                (slot == 4 && !(variant & 1)) || (slot == 5 && !(variant & 2)))
                continue;
            const bool image = slot != 0 && slot != 3;
            const bool filtered = slot == 1 || slot == 5;
            layout.bindings.push_back({slot, image ? DescriptorType::CombinedImageSampler : DescriptorType::UniformBuffer,
                                       1u, kShaderStageFragment});
            layout.bindings.back().imageFilterableFloat = filtered;
            DescriptorBindingMeta binding{};
            binding.Binding = slot;
            binding.Name = names[slot];
            binding.Type = image ? ShaderMetaBindingType::kCombinedImageSampler : ShaderMetaBindingType::kUniformBuffer;
            binding.Count = 1;
            binding.StagesMask = ShaderMetaStage::kFragment;
            if (image)
                binding.Image = DescriptorBindingMeta::ImageInfo{.Dim = 2u, .Filtered = filtered};
            set.Bindings.push_back(std::move(binding));
        }
        FinalizeSetLayout(set);
        m_Meta[variant].Sets.push_back(std::move(set));
        PipelineDesc pipe{};
        pipe.type = PipelineType::Graphics;
        const std::span<const uint8_t> vertex(kVertex), fragment(kCompositeVariants[variant]);
        pipe.vertexShader.assign(vertex.begin(), vertex.end());
        pipe.pixelShader.assign(fragment.begin(), fragment.end());
        pipe.rasterizationSamples = 1;
        pipe.SetCullingMode(CullModeFlagBits::None);
        pipe.EnableDepthTest(true, ReverseZ::kNearerOrEqual);
        pipe.depthStencilState.depthWriteEnable = true;
        pipe.AddDynamicState(DynamicState::Viewport);
        pipe.AddDynamicState(DynamicState::Scissor);
        pipe.descriptorSetLayouts.push_back(layout);
        pipe.debugName = "Shadeland";
        m_Pipeline[variant] = PipelineDescTranslator::InternGraphics(device, pipe);
    }
    m_Linear = device.CreateSampler(SamplerDesc::MaterialLinearClamp("IslandColor"));
    m_Point = device.CreateSampler(SamplerDesc::PointClamp("IslandDepth"));
    constexpr uint16_t indices[] = {0, 1, 2};
    BufferDesc desc{};
    desc.size = sizeof(indices);
    desc.usage = static_cast<uint32_t>(BufferUsage::Index);
    desc.memoryUsage = BufferMemoryUsage::Upload;
    desc.debugName = "IslandTriangle";
    m_Indices = device.CreateBuffer(desc);
    if (m_Indices.IsValid())
        device.UpdateBuffer(m_Indices, 0, sizeof(indices), indices);
    return m_Indices.IsValid() && std::ranges::all_of(m_Pipeline, [](auto id)
                                                      { return id.IsValid(); }) &&
           m_Linear.IsValid() && m_Point.IsValid();
}

uint64_t IslandFeature::Paint(uint64_t world, ECS::EntityHandle entity, uint32_t id, uint64_t revision,
                              const Brush& brush, const char* phase, float x, float y, bool shift)
{
    std::lock_guard lock(m_Mutex);
    auto* entry = m_Views.Find(id);
    if (!entry || (*entry)->Entity != entity || (*entry)->World != world || (*entry)->Failed ||
        !(*entry)->Native || (*entry)->Revision != revision)
        return revision;
    auto& view = **entry;
    auto edit = view.Native->Paint(brush, phase, x, y, shift);
    if (!edit.empty() && edit != "null")
    {
        view.Revision = AppendStroke(revision, std::move(edit));
        view.Native->CommitStroke(revision, view.Revision);
        if (auto* instances = m_Worlds.Find(world))
            for (auto& instance : *instances)
                if (instance.Entity == entity)
                    instance.Settings.Revision = view.Revision;
    }
    return view.Revision;
}

const IslandFeature::Instance* IslandFeature::VisibleIsland(RenderServices& services, ViewId view)
{
    const auto* desc = services.Views().FindViewDesc(view);
    if (!desc || (desc->purpose != ViewPurpose::Game && desc->purpose != ViewPurpose::EditorScene))
        return nullptr;
    const auto* camera = services.Views().FindCameraData(desc->cameraId);
    if (!camera || std::abs(camera->proj[3][3]) > .5f || !camera->proj[0][0] || !camera->proj[1][1])
        return nullptr;
    const auto* instances = m_Worlds.Find(desc->worldId);
    if (!instances && !desc->worldId && m_Worlds.Size() == 1)
        instances = &m_Worlds.begin()->second;
    if (instances)
        for (const auto& instance : *instances)
            if (desc->purpose == ViewPurpose::Game || !instance.Hidden)
                return &instance;
    return nullptr;
}

void IslandFeature::Emit(ForwardEmitContext& context, RenderGraph::RGTexture earlyDepth, MaterialKeyword keywords)
{
    if (!context.Frame || !context.Device || !context.Services || context.Purpose != ForwardEmitPurpose::World)
        return;
    auto& services = *context.Services;
    std::lock_guard lock(m_Mutex);
    const auto* visible = VisibleIsland(services, context.ViewId);
    if (!visible)
        return;
    const auto& instance = *visible;
    const auto* desc = services.Views().FindViewDesc(context.ViewId);
    const auto* camera = services.Views().FindCameraData(desc->cameraId);
    const bool editing = desc->purpose == ViewPurpose::EditorScene;
    auto& slot = m_Views.GetOrInsert(context.ViewId);
    if (!slot || slot->Entity != instance.Entity || slot->World != desc->worldId)
    {
        if (slot)
            Release(*slot);
        slot = std::make_unique<View>();
        slot->Entity = instance.Entity;
        slot->World = desc->worldId;
    }
    const float exposure = ResolveDisplayReferredScale(services, *desc, context.TargetPreExposed);
    if (!slot->Failed && (!Initialize(*context.Device) || !Render(context, *camera, instance, *slot, editing, exposure, earlyDepth, keywords)))
    {
        slot->Failed = true;
        Logger::Log::Error("[Shadeland] Could not render island in view {}", context.ViewId);
    }
}

bool IslandFeature::Render(ForwardEmitContext& context, const Rendering::CameraData& camera,
                           const Instance& instance, View& view, bool editing, float exposure, RenderGraph::RGTexture earlyDepth, MaterialKeyword keywords)
{
    const auto& settings = instance.Settings;
    const auto& pose = instance.Pose;
    const auto& basis = pose.Basis.GetGLM();
    const float scale = glm::length(basis[0]);
    if (scale < 0.0001f || std::abs(glm::determinant(basis)) < 1e-12f)
        return true;
    const auto local = glm::inverse(basis);
    const auto eye = CameraEye(camera);
    const auto offset = glm::vec3(eye.X - pose.Position.X, eye.Y - pose.Position.Y, eye.Z - pose.Position.Z);
    const auto axes = glm::mat3(glm::inverse(camera.viewRel.GetGLM()));
    const float tanHalf = 1.0f / std::abs(camera.proj[1][1]);
    const float aspect = std::abs(camera.proj[1][1] / camera.proj[0][0]);
    constexpr float nearPlane = 0.05f, farPlane = 4000;
    Json lens{{"eye", CameraVector(local * offset)}, {"right", CameraVector(glm::normalize(local * axes[0]))}, {"up", CameraVector(glm::normalize(local * axes[1]))}, {"fwd", CameraVector(glm::normalize(local * axes[2]))}, {"near", nearPlane}, {"far", farPlane}, {"aspect", aspect}, {"tanHalf", tanHalf}};
    Json params;
    for (size_t i = 0; i < settings.Values.size(); ++i)
        params[kParameters[i].Key] = settings.Values[i];

    const bool ocean = instance.Ocean.Visible(editing);
    const bool sky = instance.Sky.Visible(editing);
    params["driftX"] = instance.DriftX;
    params["driftZ"] = instance.DriftZ;
    const float shotHour = context.Services->Views().ViewShotHour(context.ViewId, -1.f);
    params["hour"] = shotHour >= 0 ? shotHour : instance.Hour;
    const int look = std::clamp(int(settings.Values[Setting::Look]), 0, 8);
    if (look)
    {
        const auto& preset = kLooks[look];
        // Fallback for an unlit scene, fixed in island space. ResolveFogSunLighting
        // supplies the authoritative vector whenever the scene has a sun.
        params["sunAzimuth"] = preset.Azimuth;
        params["sunElevation"] = preset.Elevation;
        params["clouds"] = settings.Values[9] * preset.Clouds;
        params["waveSize"] = settings.Values[1] * preset.Waves;
        if (preset.Rain > 0)
        {
            params["wavePeriod"] = settings.Values[2] * (4.4f / 5.4f);
            params["breakers"] = settings.Values[3] * 1.6f;
            params["foam"] = settings.Values[4] * 1.5f;
            params["caustics"] = settings.Values[5] * .2f;
            params["clarity"] = settings.Values[6] * .75f;
        }
    }
    params["rain"] = instance.Rain;
    params["mist"] = instance.Mist;
    params["savedTide"] = settings.Values[0];
    params["ocean"] = ocean;
    params["sky"] = sky;
    if (!ocean)
    {
        // Put the waterline below the deepest seabed for terrain shading and brush hits.
        params["tide"] = -20.0f;
        params["caustics"] = 0.0f;
        params["waveSize"] = 0.0f;
    }
    auto& services = *context.Services;
    const auto& post = services.GetEffectivePostProcessSettings(context.ViewId, view.World);
    const float legacy = settings.Layout ? 0.0f : 1.0f - post.ComicOutlineShadelandWeight;
    params["ink"] = legacy * params["ink"].get<float>() + post.ComicOutlineInkLines;
    params["wash"] = legacy * params["wash"].get<float>() + post.ComicOutlineBrushWash;
    params["grain"] = legacy * params["grain"].get<float>() + post.ComicOutlineShadelandGrain;

    // Camera and scene vectors use the same local basis and handedness. A zero
    // direction leaves a legacy scene's saved angles in effect until it has a sun.
    const auto sun = ResolveFogSunLighting(services, context.ViewId, true, 1.0f, {.Direction = {0, 0, 0}});
    if (sun.Direction.LengthSquared() > 0)
        lens["sun"] = CameraVector(glm::normalize(local * static_cast<glm::vec3>(sun.Direction)));
    const auto velocity = local * static_cast<glm::vec3>(instance.Wind);
    const auto horizontal = glm::vec2(velocity.x, -velocity.z);
    const float speed = glm::length(horizontal);
    const auto direction = speed > 1e-6f ? horizontal / speed : glm::vec2(1.0f, 0.0f);
    // The default scene breeze (8 m/s) corresponds to unit sway at any island scale.
    lens["wind"] = {direction.x, direction.y, std::min(speed * scale / 8.0f, 2.5f)};
    if (shotHour >= 0 && sun.Direction.LengthSquared() == 0)
    {
        const float u = (shotHour - 12.f) / 7.4f;
        const float night = std::clamp((shotHour - 19.4f) / 10.2f, 0.f, 1.f);
        const float daylight = glm::mix(u, 1.f - 1.864865f * glm::smoothstep(0.f, 1.f, night), float(shotHour > 19.4f));
        params["sunAzimuth"] = 312 + 62 * daylight;
        params["sunElevation"] = shotHour <= 19.4f ? std::max(12.f, 54 - 46 * u * u) : 12.f + 7.5924f * night + 28.f * std::sin(night * 3.14159265f);
    }
    const auto viewport = services.Views().GetViewWorldViewportHeight(context.ViewId);
    const float height = std::clamp((viewport ? viewport : 720) * params["resolution"].get<float>(),
                                    2.0f, std::max(2.0f, std::sqrt(6000000.0f / aspect)));
    const uint32_t w = std::max(2L, std::lround(height * aspect)), h = std::lround(height);
    auto& frame = *context.Frame;
    auto& output = view.Output;
    constexpr size_t paramsSize = sizeof(Mathematics::Vector4) * 9;
    const auto buffer = frame.AllocUpload(paramsSize, 256);
    const auto fogBuffer = frame.AllocUpload<HeightFogParamsUBO>();
    if (!buffer.Valid() || !fogBuffer.Valid())
        return true;
    try
    {
        if (!view.Native)
            view.Native = std::make_unique<IslandRenderer>(*m_Device);
        const bool alpine = settings.Values[Setting::Highlands] > .5f;
        const bool regenerate = view.Seed != settings.Seed || view.Alpine != alpine || view.BaseBearing != settings.Values[Setting::BaseBearing] || view.BaseTide != settings.Values[Setting::BaseTide];
        if (regenerate || view.Revision != settings.Revision)
        {
            view.Native->Restore(settings.Seed, view.Revision, settings.Revision, regenerate, alpine, settings.Values[Setting::BaseBearing], settings.Values[Setting::BaseTide]);
            view.Alpine = alpine;
            view.BaseBearing = settings.Values[Setting::BaseBearing];
            view.BaseTide = settings.Values[Setting::BaseTide];
            view.Seed = settings.Seed;
            view.Revision = settings.Revision;
        }
        params["editing"] = editing;
        if (!output.RenderedFor.IsFor(frame))
        {
            if (!view.Native->Render(frame, w, h, lens, params, static_cast<float>(instance.Time),
                                     static_cast<float>(instance.Beat), output))
                return false;
            output.RenderedFor.Stamp(frame);
        }
    }
    catch (const std::exception& error)
    {
        Logger::Log::Error("[Shadeland] Native resource failure: {}", error.what());
        return false;
    }
    auto* data = static_cast<Mathematics::Vector4*>(buffer.Ptr);
    data[0] = {1 / nearPlane, 1 / farPlane, camera.proj[2][2], camera.proj[3][2] / scale};
    const bool fogActive = post.IsHeightFogActive();
    // Display-referred paint cancels the sensor baseline. Keep deliberate
    // volume compensation on top, just as on other scene surfaces.
    data[1] = {exposure * std::exp2(post.ExposureCompensationEv), sky ? 1.f : 0.f, fogActive ? 1.f : 0.f, scale};
    const auto relative = CameraEyeRelativeToOrigin(camera);
    const bool neutral = post.ViewOutput == PostProcessViewOutput::Look && post.Look == static_cast<int32>(Components::Look::Neutral);
    data[2] = {relative.x, relative.y, relative.z, neutral ? 1.f : 0.f};
    const auto axis = [](glm::vec3 v)
    { return Mathematics::Vector4{v.x, v.y, v.z, 0}; };
    data[3] = axis(axes[0] * (tanHalf * aspect));
    data[4] = axis(axes[1] * tanHalf);
    data[5] = axis(axes[2]);
    for (int i = 0; i < 3; ++i)
    {
        const auto v = local * axes[i];
        data[6 + i] = {v.x, v.y, -v.z, 0};
    }
    // skyWash(0) converted from the painted sRGB palette to linear light.
    ColorLinear horizon{.817f, .848f, .798f};
    if (sky && (post.IsVolumetricFogActive() || fogActive))
    {
        const auto light = World::LightAt(params.at("hour").get<float>(), instance.Rain, instance.Mist, instance.Time);
        const auto rim = light.Tints[5];
        if (rim.w > 0)
        {
            const auto color = glm::mix(glm::vec3(.915f, .93f, .905f), glm::vec3(rim), rim.w);
            const auto linear = glm::pow((color + .055f) / 1.055f, glm::vec3(2.4f));
            horizon = {linear.r, linear.g, linear.b};
        }
    }
    if (sky && post.IsVolumetricFogActive())
    {
        if (auto* volume = services.GetFeature<VolumetricFogRenderer>())
        {
            const auto* desc = services.Views().FindViewDesc(context.ViewId);
            const float scaleToScene = 1.f / ResolveViewExposureScale(services, *desc);
            volume->SetSkyRadiance(context.ViewId, frame.FrameIndex(),
                                   {horizon.r * scaleToScene, horizon.g * scaleToScene, horizon.b * scaleToScene});
        }
    }
    HeightFogParamsUBO fog{};
    if (fogActive)
    {
        Pipeline::Nodes::HeightFogParamsUploadNode::Build(services, context.ViewId, post, &camera, fog);
        // No sky lookup texture is bound on the island. Its horizon is the linear
        // equivalent of skyWash(0). With no island sky use the volume's own colors.
        fog.colorSource = static_cast<int32>(HeightFogColorSource::Fixed);
        if (sky && post.HeightFogColorMode == static_cast<int32>(Components::HeightFogColorMode::SkyHorizon))
        {
            fog.colorSource = static_cast<int32>(HeightFogColorSource::SkyConstant);
            fog.skyHorizonScale = 1.f;
            fog.skyHorizonColorR = horizon.r;
            fog.skyHorizonColorG = horizon.g;
            fog.skyHorizonColorB = horizon.b;
        }
    }
    std::memcpy(fogBuffer.Ptr, &fog, sizeof(fog));
    view.Buffers = {{{HashStringId("IslandParams"), buffer.Buffer, buffer.Offset, paramsSize},
                     {HashStringId("IslandHeightFog"), fogBuffer.Buffer, fogBuffer.Offset, sizeof(fog)}}};
    const bool normals = HasKeyword(keywords, MaterialKeyword::SSSRNormalRoughness);
    const size_t variant = earlyDepth.IsValid() ? 8 : size_t(normals) | (HasKeyword(keywords, MaterialKeyword::GTAO) ? 2 : 0) | (HasKeyword(keywords, MaterialKeyword::SurfaceBlendId) ? 4 : 0);
    view.Textures = {{{HashStringId("islandDepth"), output.Depth, m_Point},
                      {HashStringId("islandColor"), output.Color, m_Linear},
                      {HashStringId("islandInfo"), output.Info, m_Point}}};
    DrawCommand command{};
    command.InternedPipeline = m_Pipeline[variant];
    command.PipelineMeta = &m_Meta[variant];
    command.Geometry.AltGeom.IB = m_Indices;
    command.Geometry.AltGeom.IndexType = IndexType::Uint16;
    command.IndexCount = 3;
    command.InstanceCount = 1;
    command.Bindings.Buffers = view.Buffers;
    if (earlyDepth.IsValid())
    {
        view.DepthBuffer = view.Buffers[0];
        view.DepthTexture = view.Textures[0];
        command.Bindings.Buffers = {&view.DepthBuffer, 1};
        command.Bindings.Textures = {&view.DepthTexture, 1};
        RenderServices::WorldPassTargetsRG targets{};
        targets.Depth = earlyDepth;
        return services.AddForwardCommandPassForView(frame, context.ViewId, targets, MaterialKeyword::None,
                                                     {&command, 1}, {&output.DepthTarget, 1}, "Island.CameraDepth")
            .IsValid();
    }
    command.Bindings.Textures = std::span(view.Textures).first(normals ? 3 : 2);
    services.EmitForwardSampledRead(frame, context.ViewId, output.ColorTarget);
    services.EmitForwardSampledRead(frame, context.ViewId, output.DepthTarget);
    if (normals)
        services.EmitForwardSampledRead(frame, context.ViewId, output.InfoTarget);
    services.EmitForwardCommand(context.ViewId, command, ForwardDrawDepth::ColourPass);
    services.NotifyUnversionedMotion(context.ViewId);
    return true;
}
} // namespace GameEngine::Shadeland
