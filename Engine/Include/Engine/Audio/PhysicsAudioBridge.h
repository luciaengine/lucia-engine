// Engine bridge from Physics::ContactEvent & AcousticScene into PhysicsAudioRouter and
// AudioSystem attenuation parameters.

#pragma once

#include "Audio/AcousticScene.h"
#include "Audio/PhysicsAudioRouter.h"
#include "Physics/PhysicsEvents.h"
#include "Types/Types.h"

#include <functional>
#include <span>
#include <vector>

namespace GameEngine::Audio
{

struct BodyAudioProperties
{
    SurfaceAudioProfile Surface{};
    float32 Mass = 1.0f;
    Mathematics::Vector3 LinearVelocity{};
    Mathematics::Vector3 AngularVelocity{};
    float32 Radius = 0.25f;
};

using BodyAudioLookupFn = std::function<BodyAudioProperties(Physics::BodyHandle, uint64)>;

struct AcousticEmitterAttenuation
{
    float32 DirectGain = 1.0f;
    float32 LowPassCutoffHz = 20000.0f;
    float32 ReverbSend = 0.0f;
    DirectAcousticPath Path{};
};

/// Translates Physics::ContactEvent batches into PhysicsAudioRouter impacts/loops and
/// evaluates direct-path acoustic attenuation for emitters.
class PhysicsAudioBridge
{
  public:
    explicit PhysicsAudioBridge(const PhysicsAudioConfig& config = {});

    std::vector<PhysicsAudioCommand> ProcessContactEvents(
        float32 dtSeconds, const Mathematics::Vector3& listenerPosition,
        std::span<const Physics::ContactEvent> contacts, const BodyAudioLookupFn& lookup);

    size_t ActiveLoopCount() const { return m_Router.ActiveLoopCount(); }
    void Reset();

    static uint64 CanonicalContactPairId(Physics::BodyHandle bodyA, Physics::BodyHandle bodyB);

    static AcousticEmitterAttenuation ComputeAcousticAttenuation(
        const AcousticScene& scene, const Mathematics::Vector3& sourcePosition,
        const Mathematics::Vector3& listenerPosition, float32 sourceRadius = 0.35f,
        uint32 rayCount = 16u);

  private:
    PhysicsAudioRouter m_Router;
};

} // namespace GameEngine::Audio
