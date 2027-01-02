#include "GlowingPlanktonSystem.h"

#include "GlowingPlanktonAssets.h"
#include "GlowingPlanktonAudio.h"
#include "GlowingPlanktonComponent.h"
#include "GlowingPlanktonRenderFeature.h"

#include "Audio/AudioSystem.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/RenderServices.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <mutex>
#include <unordered_set>
#include <vector>

namespace GameEngine::GlowingPlankton
{
namespace
{

struct EntityKeyPair
{
    std::uint64_t WorldId = 0u;
    std::uint64_t EntityKey = 0u;
    bool operator==(const EntityKeyPair& o) const noexcept
    {
        return WorldId == o.WorldId && EntityKey == o.EntityKey;
    }
};

struct EntityKeyPairHash
{
    std::size_t operator()(const EntityKeyPair& k) const noexcept
    {
        return std::hash<std::uint64_t>{}(k.WorldId * 0x9E3779B97F4A7C15ULL ^ k.EntityKey);
    }
};

struct PendingCommand
{
    enum class Kind { PointerSet, PointerRelease, Splash, RandomSplash, Swirl };
    Kind Type = Kind::Splash;
    std::uint64_t PointerId = 0u;
    float x = 0.0f;
    float z = -4.6f;
    float CamDist = 4.5f;
    float Strength = 1.0f;
    bool Down = false;
};

struct HubState
{
    std::mutex Mutex;
    std::unordered_map<EntityKeyPair, std::vector<PendingCommand>, EntityKeyPairHash> Commands;
    std::unordered_map<EntityKeyPair, PlanktonTelemetry, EntityKeyPairHash> Telemetry;
    bool ShoreLoaded = false;
    PlanktonAssetBundle ShoreHolder;
};

HubState& GetHub()
{
    static HubState s_Hub;
    return s_Hub;
}

GlowingPlanktonSim::ShoreSampler MakeShoreSampler()
{
    auto& hub = GetHub();
    std::lock_guard lock(hub.Mutex);
    if (!hub.ShoreLoaded)
    {
        hub.ShoreLoaded = true;
        PlanktonAssetBundle tmp;
        if (LoadAssetBundle(tmp, nullptr))
        {
            hub.ShoreHolder.Shore = std::move(tmp.Shore);
        }
    }
    if (!hub.ShoreHolder.Shore.Valid())
        return nullptr;
    const RgbaImageData shoreCopy = hub.ShoreHolder.Shore;
    return [shoreCopy](float x, float z) -> float {
        const std::int32_t w = static_cast<std::int32_t>(shoreCopy.Width);
        const std::int32_t h = static_cast<std::int32_t>(shoreCopy.Height);
        const std::int32_t i = static_cast<std::int32_t>(std::floor(((x - kDomCenterX) / kDomSize + 0.5f) * static_cast<float>(w)));
        const std::int32_t j = static_cast<std::int32_t>(std::floor(((z - kDomCenterZ) / kDomSize + 0.5f) * static_cast<float>(h)));
        if (i < 0 || j < 0 || i >= w || j >= h)
            return -0.6f;
        const std::size_t idx = (static_cast<std::size_t>(j) * shoreCopy.Width + static_cast<std::size_t>(i)) * 4u;
        return (static_cast<float>(shoreCopy.Pixels[idx]) / 255.0f - 0.5f) * 1.2f;
    };
}

} // namespace

void RuntimeSetPointer(std::uint64_t worldId, std::uint64_t entityKey, std::uint64_t pointerId,
                       float x, float z, float camDist, bool down)
{
    auto& hub = GetHub();
    std::lock_guard lock(hub.Mutex);
    hub.Commands[{worldId, entityKey}].push_back({PendingCommand::Kind::PointerSet, pointerId, x, z, camDist, 1.0f, down});
}

void RuntimeReleasePointer(std::uint64_t worldId, std::uint64_t entityKey, std::uint64_t pointerId)
{
    auto& hub = GetHub();
    std::lock_guard lock(hub.Mutex);
    hub.Commands[{worldId, entityKey}].push_back({PendingCommand::Kind::PointerRelease, pointerId, 0.0f, 0.0f, 0.0f, 0.0f, false});
}

void RuntimeTriggerSplash(std::uint64_t worldId, std::uint64_t entityKey, float x, float z, float strength)
{
    auto& hub = GetHub();
    std::lock_guard lock(hub.Mutex);
    hub.Commands[{worldId, entityKey}].push_back({PendingCommand::Kind::Splash, 0u, x, z, 0.0f, strength, false});
}

void RuntimeTriggerRandomSplash(std::uint64_t worldId, std::uint64_t entityKey)
{
    auto& hub = GetHub();
    std::lock_guard lock(hub.Mutex);
    hub.Commands[{worldId, entityKey}].push_back({PendingCommand::Kind::RandomSplash, 0u, 0.0f, 0.0f, 0.0f, 1.0f, false});
}

void RuntimeTriggerDemoSwirl(std::uint64_t worldId, std::uint64_t entityKey)
{
    auto& hub = GetHub();
    std::lock_guard lock(hub.Mutex);
    hub.Commands[{worldId, entityKey}].push_back({PendingCommand::Kind::Swirl, 0u, 0.0f, 0.0f, 0.0f, 1.0f, false});
}

bool RuntimeGetTelemetry(std::uint64_t worldId, std::uint64_t entityKey, PlanktonTelemetry& outTelemetry)
{
    auto& hub = GetHub();
    std::lock_guard lock(hub.Mutex);
    const auto it = hub.Telemetry.find({worldId, entityKey});
    if (it == hub.Telemetry.end())
        return false;
    outTelemetry = it->second;
    return true;
}

GlowingPlanktonSystem::GlowingPlanktonSystem(Engine::Renderer::RenderServices* services)
    : m_Services(services)
{
}

GlowingPlanktonSystem::~GlowingPlanktonSystem()
{
    if (Audio::AudioSystem* audio = EngineCore::GetInstance().GetAudioSystem())
    {
        for (auto& [key, rt] : m_Entities)
        {
            (void)key;
            if (rt.AmbienceEmitter.IsValid())
                audio->Stop(rt.AmbienceEmitter);
            if (rt.StirEmitter.IsValid())
                audio->Stop(rt.StirEmitter);
            if (rt.AmbienceClip.IsValid())
                audio->ReleaseClip(rt.AmbienceClip);
            if (rt.StirClip.IsValid())
                audio->ReleaseClip(rt.StirClip);
            if (rt.PlopClip.IsValid())
                audio->ReleaseClip(rt.PlopClip);
        }
    }
    if (m_Services)
    {
        if (auto* feature = m_Services->GetFeature<GlowingPlanktonRenderFeature>())
        {
            feature->ClearEntities(m_WorldId);
        }
    }
}

void GlowingPlanktonSystem::Update(ECS::World& world, float32 dt)
{
    if (!m_Services)
        return;

    m_WorldId = world.GetWorldId();
    std::vector<PlanktonSceneEntity> active;
    std::unordered_set<std::uint64_t> seen;

    world.Query<ECS::Read<Components::GlowingPlankton>>().Each(
        [&](ECS::EntityHandle entity, const Components::GlowingPlankton& comp) {
            const std::uint64_t key = entity.Bits();
            seen.insert(key);

            EntityRuntime& rt = m_Entities[key];
            if (!rt.Initialized)
            {
                rt.Initialized = true;
                rt.Sim.SetShoreSampler(MakeShoreSampler());
                rt.Sim.Reset(comp.WelcomeSwirl);
                rt.LastStepNonce = comp.StepRequestNonce;
                rt.LastRestartNonce = comp.RestartRequestNonce;
                rt.LastSplashNonce = comp.SplashRequestNonce;
                rt.LastSwirlNonce = comp.SwirlRequestNonce;
                ++rt.ResetEpoch;
            }

            if (comp.RestartRequestNonce != rt.LastRestartNonce)
            {
                rt.LastRestartNonce = comp.RestartRequestNonce;
                rt.Sim.Reset(comp.WelcomeSwirl);
                ++rt.ResetEpoch;
            }
            if (comp.SplashRequestNonce != rt.LastSplashNonce)
            {
                rt.LastSplashNonce = comp.SplashRequestNonce;
                rt.Sim.TriggerRandomSplash();
            }
            if (comp.SwirlRequestNonce != rt.LastSwirlNonce)
            {
                rt.LastSwirlNonce = comp.SwirlRequestNonce;
                rt.Sim.QueueDemoSwirl();
            }

            // Drain queued interactive commands from Editor tools / Studio panel
            std::vector<PendingCommand> cmds;
            {
                auto& hub = GetHub();
                std::lock_guard lock(hub.Mutex);
                if (auto it = hub.Commands.find({m_WorldId, key}); it != hub.Commands.end())
                {
                    cmds.swap(it->second);
                }
            }
            for (const auto& cmd : cmds)
            {
                switch (cmd.Type)
                {
                case PendingCommand::Kind::PointerSet:
                    rt.Sim.SetPointer(cmd.PointerId, cmd.x, cmd.z, cmd.CamDist, cmd.Down);
                    break;
                case PendingCommand::Kind::PointerRelease:
                    rt.Sim.ReleasePointer(cmd.PointerId);
                    break;
                case PendingCommand::Kind::Splash:
                    rt.Sim.Plop(cmd.x, cmd.z, cmd.Strength);
                    break;
                case PendingCommand::Kind::RandomSplash:
                    rt.Sim.TriggerRandomSplash();
                    break;
                case PendingCommand::Kind::Swirl:
                    rt.Sim.QueueDemoSwirl();
                    break;
                }
            }

            const bool doStep = !comp.Paused || (comp.StepRequestNonce != rt.LastStepNonce);
            if (comp.StepRequestNonce != rt.LastStepNonce)
            {
                rt.LastStepNonce = comp.StepRequestNonce;
            }
            if (doStep && comp.Enabled)
            {
                rt.LastOutput = rt.Sim.Step(std::max(dt, 1.0f / 240.0f), comp);
            }

            // Procedural audio lifecycle wired to EngineCore's AudioSystem.
            if (Audio::AudioSystem* audio = EngineCore::GetInstance().GetAudioSystem();
                audio && audio->IsInitialized())
            {
                const bool wantAudio = comp.Enabled && comp.EnableAudio && !comp.Paused;
                if (wantAudio && !rt.AudioActive)
                {
                    if (!rt.AmbienceClip.IsValid())
                    {
                        const auto amb = SynthesizePlanktonAmbience(101u);
                        rt.AmbienceClip = audio->CreatePcmClip(amb.Samples, amb.SampleRate, 1u);
                    }
                    if (!rt.StirClip.IsValid())
                    {
                        const auto stir = SynthesizePlanktonStirLoop(303u);
                        rt.StirClip = audio->CreatePcmClip(stir.Samples, stir.SampleRate, 1u);
                    }
                    if (!rt.PlopClip.IsValid())
                    {
                        const auto plop = SynthesizePlanktonPlop(1.0f, 202u);
                        rt.PlopClip = audio->CreatePcmClip(plop.Samples, plop.SampleRate, 1u);
                    }
                    if (rt.AmbienceClip.IsValid())
                    {
                        Audio::PlayOptions opts{};
                        opts.loop = true;
                        opts.volume = std::clamp(comp.MasterVolume * comp.AmbienceVolume, 0.0f, 1.5f);
                        rt.AmbienceEmitter = audio->Play2D(rt.AmbienceClip, opts);
                    }
                    if (rt.StirClip.IsValid())
                    {
                        Audio::PlayOptions opts{};
                        opts.loop = true;
                        opts.volume = 0.0f;
                        rt.StirEmitter = audio->Play2D(rt.StirClip, opts);
                    }
                    rt.AudioActive = true;
                }
                else if (!wantAudio && rt.AudioActive)
                {
                    if (rt.AmbienceEmitter.IsValid())
                    {
                        audio->Stop(rt.AmbienceEmitter);
                        rt.AmbienceEmitter = {};
                    }
                    if (rt.StirEmitter.IsValid())
                    {
                        audio->Stop(rt.StirEmitter);
                        rt.StirEmitter = {};
                    }
                    rt.AudioActive = false;
                }

                if (rt.AudioActive)
                {
                    const float master = std::clamp(comp.MasterVolume, 0.0f, 1.5f);
                    if (rt.AmbienceEmitter.IsValid())
                    {
                        audio->SetVolume(rt.AmbienceEmitter,
                                         master * std::clamp(comp.AmbienceVolume, 0.0f, 1.5f));
                    }
                    if (rt.StirEmitter.IsValid())
                    {
                        const float stirVol = std::min(1.1f, rt.LastOutput.StirSpeed * 0.55f) *
                                              master * std::clamp(comp.InteractionVolume, 0.0f, 1.5f);
                        audio->SetVolume(rt.StirEmitter, stirVol);
                    }
                    if (rt.LastOutput.PlopEvents > 0u && rt.PlopClip.IsValid())
                    {
                        Audio::PlayOptions opts{};
                        opts.loop = false;
                        opts.volume = std::clamp(rt.LastOutput.LastPlopStrength * master *
                                                 comp.InteractionVolume, 0.0f, 1.5f);
                        audio->Play2D(rt.PlopClip, opts);
                    }
                }
            }

            {
                auto& hub = GetHub();
                std::lock_guard lock(hub.Mutex);
                hub.Telemetry[{m_WorldId, key}] = rt.LastOutput.Telemetry;
            }

            if (!comp.Enabled)
                return;

            PlanktonSceneEntity item{};
            item.EntityKey = key;
            item.WorldId = m_WorldId;
            item.Position = {};
            item.Rotation = Mathematics::Quaternion::Identity();
            item.UniformScale = 1.0f;
            if (const auto* wxf = world.GetComponent<Components::WorldTransform>(entity);
                wxf && wxf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
            {
                item.Position = {static_cast<float>(wxf->Position.X),
                                 static_cast<float>(wxf->Position.Y),
                                 static_cast<float>(wxf->Position.Z)};
                const glm::mat3& m = wxf->Basis.GetGLM();
                const float sx = glm::length(m[0]);
                const float sy = glm::length(m[1]);
                const float sz = glm::length(m[2]);
                item.UniformScale = std::max(0.01f, (sx + sy + sz) / 3.0f);
                if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
                {
                    item.Rotation = Mathematics::Quaternion(glm::normalize(glm::quat_cast(glm::mat3(m[0] / sx, m[1] / sy, m[2] / sz))));
                }
            }
            else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
            {
                item.Position = {static_cast<float>(xf->Position.X),
                                 static_cast<float>(xf->Position.Y),
                                 static_cast<float>(xf->Position.Z)};
                item.Rotation = xf->GetRotation().Normalized();
                const Mathematics::Vector3 s = xf->GetScale();
                item.UniformScale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
            }

            item.ResetEpoch = rt.ResetEpoch;
            item.Settings = comp;
            item.Step = rt.LastOutput;
            active.push_back(std::move(item));
        });

    for (auto it = m_Entities.begin(); it != m_Entities.end();)
    {
        if (!seen.contains(it->first))
        {
            if (Audio::AudioSystem* audio = EngineCore::GetInstance().GetAudioSystem())
            {
                auto& rt = it->second;
                if (rt.AmbienceEmitter.IsValid())
                    audio->Stop(rt.AmbienceEmitter);
                if (rt.StirEmitter.IsValid())
                    audio->Stop(rt.StirEmitter);
                if (rt.AmbienceClip.IsValid())
                    audio->ReleaseClip(rt.AmbienceClip);
                if (rt.StirClip.IsValid())
                    audio->ReleaseClip(rt.StirClip);
                if (rt.PlopClip.IsValid())
                    audio->ReleaseClip(rt.PlopClip);
            }
            it = m_Entities.erase(it);
        }
        else
            ++it;
    }

    if (active.empty())
    {
        if (auto* feature = m_Services->GetFeature<GlowingPlanktonRenderFeature>())
        {
            feature->ClearEntities(m_WorldId);
        }
        return;
    }

    m_Services->EnsureFeature<GlowingPlanktonRenderFeature>(*m_Services)
        .SetActiveEntities(m_WorldId, std::move(active));
}

} // namespace GameEngine::GlowingPlankton
