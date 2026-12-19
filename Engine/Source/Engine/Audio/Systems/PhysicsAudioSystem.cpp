#include "ECSModules/Audio/Systems/PhysicsAudioSystem.h"

#include "Audio/AcousticScene.h"
#include "Audio/AudioSystem.h"
#include "Audio/AudioTypes.h"
#include "Audio/ProceduralAudioCache.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "Engine/Audio/AcousticWorldService.h"
#include "Engine/Audio/PhysicsAudioBridge.h"
#include "Mathematics/Interpolation.h"
#include "Physics/PhysicsEvents.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <vector>

namespace GameEngine::Engine::Audio
{
using namespace ::GameEngine::Audio;

namespace
{

struct LoopVoiceEntry
{
    AudioEmitterHandle voice{};
    PhysicsAudioKind kind = PhysicsAudioKind::Scrape;
    AudioClipHandle clip{};
    float32 lastVolume = 1.0f;
    float32 lastPitch = 1.0f;
    float32 lastCutoffHz = 20000.0f;
};

} // namespace

struct PhysicsAudioSystem::Impl
{
    PhysicsAudioBridge bridge;
    ProceduralAudioCache clipCache;
    FlatMap<uint64, LoopVoiceEntry> loopVoices;

    std::mutex contactMutex;
    std::vector<Physics::ContactEvent> queuedContacts;

    Physics::PhysicsWorld* explicitPhysicsWorld = nullptr;
    Physics::PhysicsWorld* boundPhysicsWorld = nullptr;
    Physics::PhysicsWorld::ListenerId listenerId = 0u;
    uint64 boundServiceGeneration = 0u;
    uint64 lastResetGeneration = 0u;
    uint64 totalImpactsPlayed = 0u;

    void StopAllLoops(AudioSystem* audio)
    {
        if (audio && audio->IsInitialized())
        {
            for (const auto& [key, entry] : loopVoices)
            {
                (void)key;
                if (entry.voice.IsValid())
                    audio->Stop(entry.voice);
            }
        }
        loopVoices.Clear();
    }

    void UnbindListener()
    {
        // Shutdown destroys the service world and its listeners before the next audio update.
        // Generation zero denotes an explicit, caller-owned world.
        const bool alive = boundServiceGeneration == 0u ||
                           boundServiceGeneration == PhysicsECS::PhysicsWorldService::GetWorldGeneration();
        if (alive && boundPhysicsWorld && listenerId != 0u)
            boundPhysicsWorld->RemoveContactListener(listenerId);
        boundPhysicsWorld = nullptr;
        boundServiceGeneration = 0u;
        listenerId = 0u;
        std::lock_guard<std::mutex> lock(contactMutex);
        queuedContacts.clear();
    }

    void BindToPhysicsWorld(Physics::PhysicsWorld* pw, uint64 serviceGeneration = 0u)
    {
        // The allocator can reuse the previous world's address.
        if (serviceGeneration == boundServiceGeneration && pw == boundPhysicsWorld)
            return;
        UnbindListener();
        boundServiceGeneration = serviceGeneration;
        if (!pw)
            return;
        boundPhysicsWorld = pw;
        listenerId = pw->AddContactListener([this](const Physics::ContactEvent& ev)
        {
            std::lock_guard<std::mutex> lock(contactMutex);
            queuedContacts.push_back(ev);
        });
    }
};

PhysicsAudioSystem::PhysicsAudioSystem(AudioSystem* audioSystem)
    : m_Impl(std::make_unique<Impl>()),
      m_Audio(audioSystem)
{
}

PhysicsAudioSystem::~PhysicsAudioSystem()
{
    DetachPhysicsWorld();
}

void PhysicsAudioSystem::AttachPhysicsWorld(Physics::PhysicsWorld* physicsWorld)
{
    if (!m_Impl)
        return;
    m_Impl->explicitPhysicsWorld = physicsWorld;
    m_Impl->StopAllLoops(m_Audio);
    m_Impl->bridge.Reset();
    m_Impl->BindToPhysicsWorld(physicsWorld);
}

void PhysicsAudioSystem::DetachPhysicsWorld()
{
    if (!m_Impl)
        return;
    m_Impl->explicitPhysicsWorld = nullptr;
    m_Impl->StopAllLoops(m_Audio);
    m_Impl->bridge.Reset();
    m_Impl->UnbindListener();
    m_Impl->clipCache.Clear(m_Audio);
}

std::uint64_t PhysicsAudioSystem::GetTotalImpactsPlayed() const
{
    return m_Impl ? m_Impl->totalImpactsPlayed : 0u;
}

std::size_t PhysicsAudioSystem::GetActiveLoopVoiceCount() const
{
    return m_Impl ? m_Impl->loopVoices.Size() : 0u;
}

std::size_t PhysicsAudioSystem::GetCachedClipCount() const
{
    return m_Impl ? m_Impl->clipCache.Size() : 0u;
}

void PhysicsAudioSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_Impl || !m_Audio || !m_Audio->IsInitialized())
        return;

    const uint64 resetGen = world.GetLifecycleResetGeneration();
    if (resetGen != m_Impl->lastResetGeneration)
    {
        m_Impl->lastResetGeneration = resetGen;
        m_Impl->StopAllLoops(m_Audio);
        m_Impl->bridge.Reset();
    }

    // Track PhysicsWorld lifetime: explicit attachment (tests) takes precedence over global service.
    if (m_Impl->explicitPhysicsWorld != nullptr)
    {
        if (m_Impl->boundPhysicsWorld != m_Impl->explicitPhysicsWorld)
            m_Impl->BindToPhysicsWorld(m_Impl->explicitPhysicsWorld);
    }
    else
    {
        const uint64 serviceGen = PhysicsECS::PhysicsWorldService::GetWorldGeneration();
        Physics::PhysicsWorld* serviceWorld = PhysicsECS::PhysicsWorldService::TryGet();
        if (serviceGen != m_Impl->boundServiceGeneration || serviceWorld != m_Impl->boundPhysicsWorld)
        {
            m_Impl->StopAllLoops(m_Audio);
            m_Impl->bridge.Reset();
            m_Impl->BindToPhysicsWorld(serviceWorld, serviceGen);
        }
    }

    const Mathematics::WorldPosition listenerWorldPos = m_Audio->GetListenerPosition(0u);
    const Mathematics::Vector3 listenerPos{
        static_cast<float32>(listenerWorldPos.X),
        static_cast<float32>(listenerWorldPos.Y),
        static_cast<float32>(listenerWorldPos.Z),
    };

    // Update live master stereo room reverb from surrounding AcousticScene geometry when present.
    AcousticScene* acousticScene = AcousticWorldService::FindAcousticScene(world);
    if (acousticScene && acousticScene->TriangleCount() > 0u)
    {
        const RoomReverbEstimate reverbEst = acousticScene->EvaluateRoomReverb(listenerPos);
        m_Audio->SetReverbParameters(reverbEst.RoomSize, reverbEst.Damping, reverbEst.WetMix);
    }

    std::vector<Physics::ContactEvent> contacts;
    {
        std::lock_guard<std::mutex> lock(m_Impl->contactMutex);
        contacts.swap(m_Impl->queuedContacts);
    }

    Physics::PhysicsWorld* physics = m_Impl->boundPhysicsWorld;
    if (contacts.empty() && m_Impl->loopVoices.Empty())
        return;

    const BodyAudioLookupFn lookup = [&](Physics::BodyHandle body, uint64 userData) -> BodyAudioProperties
    {
        BodyAudioProperties props{};
        if (physics && body.IsValid() && physics->IsBodyValid(body))
        {
            props.LinearVelocity = physics->GetLinearVelocity(body);
            props.AngularVelocity = physics->GetAngularVelocity(body);
        }

        const ECS::EntityHandle entity = ECS::EntityHandle::FromBits(userData);
        if (entity.IsValid() && world.IsValid(entity))
        {
            if (const auto* bodyComp = world.GetComponent<Components::PhysicsBody>(entity))
            {
                props.Mass = std::max(0.05f, bodyComp->mass);
                props.Surface = AcousticWorldService::InferSurfaceProfile(bodyComp->material);
            }
            SurfaceAudioProfile overrideProfile{};
            if (AcousticWorldService::FindEntitySurfaceProfile(world, entity, overrideProfile))
                props.Surface = std::move(overrideProfile);
        }
        return props;
    };

    const std::vector<PhysicsAudioCommand> cmds =
        m_Impl->bridge.ProcessContactEvents(deltaTime, listenerPos, contacts, lookup);

    for (const PhysicsAudioCommand& cmd : cmds)
    {
        float32 directGain = 1.0f;
        float32 lowPassHz = 20000.0f;
        if (acousticScene && acousticScene->TriangleCount() > 0u)
        {
            const AcousticEmitterAttenuation atten =
                PhysicsAudioBridge::ComputeAcousticAttenuation(*acousticScene, cmd.Position, listenerPos);
            directGain = atten.DirectGain;
            lowPassHz = atten.LowPassCutoffHz;
        }

        const float32 finalGain = Math::Clamp01(cmd.Gain * directGain);
        const Mathematics::WorldPosition cmdWorldPos = Mathematics::WorldPosition::FromVector3(cmd.Position);

        if (cmd.Kind == PhysicsAudioKind::Impact)
        {
            if (finalGain <= 1.0e-3f)
                continue;
            const AudioClipHandle clip =
                m_Impl->clipCache.GetOrSynthesize(*m_Audio, PhysicsAudioKind::Impact, cmd.Surface);
            if (!clip.IsValid())
                continue;

            PlayOptions opts{};
            opts.volume = finalGain;
            opts.pitch = std::clamp(cmd.Pitch, 0.4f, 2.5f);
            opts.loop = false;
            opts.spatialized = true;
            opts.bus = 2u;
            opts.falloff.minDistance = 1.5f;
            opts.falloff.maxDistance = 60.0f;
            const AudioEmitterHandle voice =
                m_Audio->Play3D(clip, 0u, cmdWorldPos, Mathematics::Vector3{}, opts);
            if (voice.IsValid())
            {
                m_Audio->SetLowPassCutoffHz(voice, lowPassHz);
                ++m_Impl->totalImpactsPlayed;
            }
            continue;
        }

        // Continuous Scrape / Roll loop management
        if (cmd.StopLoop)
        {
            if (auto* entry = m_Impl->loopVoices.Find(cmd.LoopKey))
            {
                if (entry->voice.IsValid())
                    m_Audio->Stop(entry->voice);
                m_Impl->loopVoices.Erase(cmd.LoopKey);
            }
            continue;
        }

        LoopVoiceEntry* existing = m_Impl->loopVoices.Find(cmd.LoopKey);
        if (existing && existing->voice.IsValid() && !m_Audio->IsAlive(existing->voice))
            existing->voice = AudioEmitterHandle{};

        const bool modeChanged = existing && existing->kind != cmd.Kind;
        if (!existing || !existing->voice.IsValid() || modeChanged)
        {
            if (existing && existing->voice.IsValid())
                m_Audio->Stop(existing->voice);

            const AudioClipHandle clip =
                m_Impl->clipCache.GetOrSynthesize(*m_Audio, cmd.Kind, cmd.Surface);
            if (!clip.IsValid())
                continue;

            PlayOptions opts{};
            opts.volume = finalGain;
            opts.pitch = std::clamp(cmd.Pitch, 0.4f, 2.5f);
            opts.loop = true;
            opts.spatialized = true;
            opts.bus = 2u;
            opts.falloff.minDistance = 1.5f;
            opts.falloff.maxDistance = 60.0f;
            const AudioEmitterHandle voice =
                m_Audio->Play3D(clip, 0u, cmdWorldPos, Mathematics::Vector3{}, opts);
            if (!voice.IsValid())
                continue;
            m_Audio->SetLowPassCutoffHz(voice, lowPassHz);

            LoopVoiceEntry entry{};
            entry.voice = voice;
            entry.kind = cmd.Kind;
            entry.clip = clip;
            entry.lastVolume = finalGain;
            entry.lastPitch = opts.pitch;
            entry.lastCutoffHz = lowPassHz;
            m_Impl->loopVoices.InsertOrAssign(cmd.LoopKey, entry);
        }
        else
        {
            const float32 clampedPitch = std::clamp(cmd.Pitch, 0.4f, 2.5f);
            m_Audio->SetEmitter3D(existing->voice, 0u, cmdWorldPos, Mathematics::Vector3{});
            if (std::fabs(existing->lastVolume - finalGain) > 0.005f)
            {
                m_Audio->SetVolume(existing->voice, finalGain);
                existing->lastVolume = finalGain;
            }
            if (std::fabs(existing->lastPitch - clampedPitch) > 0.005f)
            {
                m_Audio->SetPitch(existing->voice, clampedPitch);
                existing->lastPitch = clampedPitch;
            }
            if (std::fabs(existing->lastCutoffHz - lowPassHz) > 50.0f)
            {
                m_Audio->SetLowPassCutoffHz(existing->voice, lowPassHz);
                existing->lastCutoffHz = lowPassHz;
            }
        }
    }
}

} // namespace GameEngine::Engine::Audio
