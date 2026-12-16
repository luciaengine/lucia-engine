#pragma once

#include "Audio/AudioHandles.h"
#include "ECS/Systems.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace GameEngine::Audio
{
class AudioSystem;
}

namespace GameEngine::Physics
{
class PhysicsWorld;
}

namespace GameEngine::Engine::Audio
{

// Consumes live Physics::ContactEvent batches from either Jolt or Box3D backends,
// synthesizes and caches procedural impact/scrape/roll PCM clips on demand,
// drives spatialized AudioSystem voices with AcousticScene occlusion and LPF,
// and updates live stereo room reverb from the listener's surrounding geometry.
class PhysicsAudioSystem : public ECS::ISystem
{
  public:
    static constexpr ECS::SystemCadence Cadence = ECS::SystemCadence::Frame;
    static constexpr ECS::SystemTime Time = ECS::SystemTime::Gameplay;
    static constexpr ECS::SystemRunsIn RunsIn = ECS::SystemRunsIn::PlayOnly;

    explicit PhysicsAudioSystem(GameEngine::Audio::AudioSystem* audioSystem);
    ~PhysicsAudioSystem() override;

    const char* GetName() const override { return "PhysicsAudio"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    // Binds to an explicit PhysicsWorld (typically used by tests across backends).
    // Pass nullptr to resume automatic tracking of PhysicsWorldService.
    void AttachPhysicsWorld(Physics::PhysicsWorld* physicsWorld);
    void DetachPhysicsWorld();

    std::uint64_t GetTotalImpactsPlayed() const;
    std::size_t GetActiveLoopVoiceCount() const;
    std::size_t GetCachedClipCount() const;

  private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
    GameEngine::Audio::AudioSystem* m_Audio = nullptr; // not owned
};

} // namespace GameEngine::Engine::Audio
