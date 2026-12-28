#include "Engine/Audio/PhysicsAudioBridge.h"

#include "Audio/AcousticPropagation.h"
#include "Mathematics/Interpolation.h"

#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Audio
{
namespace
{

Mathematics::Vector3 ToVector3(const Physics::WorldPosition& p)
{
    return Mathematics::Vector3{
        static_cast<float32>(p.X),
        static_cast<float32>(p.Y),
        static_cast<float32>(p.Z),
    };
}

BodyAudioProperties DefaultBodyProperties(Physics::BodyHandle handle, uint64 userData,
                                          const BodyAudioLookupFn& lookup)
{
    if (lookup)
        return lookup(handle, userData);
    return BodyAudioProperties{};
}

} // namespace

PhysicsAudioBridge::PhysicsAudioBridge(const PhysicsAudioConfig& config) : m_Router(config) {}

void PhysicsAudioBridge::Reset()
{
    m_Router.Reset();
}

uint64 PhysicsAudioBridge::CanonicalContactPairId(Physics::BodyHandle bodyA,
                                                  Physics::BodyHandle bodyB)
{
    uint64 a = bodyA.Value();
    uint64 b = bodyB.Value();
    if (a > b)
        std::swap(a, b);
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, a);
    h = Hashing::Fnv1a64Value(h, b);
    return h;
}

std::vector<PhysicsAudioCommand> PhysicsAudioBridge::ProcessContactEvents(
    float32 dtSeconds, const Mathematics::Vector3& listenerPosition,
    std::span<const Physics::ContactEvent> contacts, const BodyAudioLookupFn& lookup)
{
    std::vector<PhysicsImpactEvent> impacts;
    std::vector<PhysicsContactMotionEvent> motions;
    impacts.reserve(contacts.size());
    motions.reserve(contacts.size());

    const float32 safeDt = std::max(dtSeconds, 1.0e-4f);

    for (const Physics::ContactEvent& contact : contacts)
    {
        if (contact.state == Physics::ContactState::End)
            continue;

        const BodyAudioProperties propsA =
            DefaultBodyProperties(contact.bodyA, contact.userDataA, lookup);
        const BodyAudioProperties propsB =
            DefaultBodyProperties(contact.bodyB, contact.userDataB, lookup);

        const uint64 pairId = CanonicalContactPairId(contact.bodyA, contact.bodyB);
        const Mathematics::Vector3 pos = ToVector3(contact.point);
        const Mathematics::Vector3 normal =
            contact.normal.NormalizeOr(Mathematics::Vector3{0.0f, 1.0f, 0.0f});
        const Mathematics::Vector3 relVel = propsB.LinearVelocity - propsA.LinearVelocity;

        const float32 mA = std::max(0.05f, propsA.Mass);
        const float32 mB = std::max(0.05f, propsB.Mass);
        const float32 effectiveMass = (mA * mB) / (mA + mB);

        if (contact.state == Physics::ContactState::Begin)
        {
            const float32 velAlongNormal = std::fabs(Mathematics::Vector3::Dot(relVel, normal));
            const float32 impulseSpeed =
                effectiveMass > 0.0f ? (std::max(0.0f, contact.impulse) / effectiveMass) : 0.0f;
            PhysicsImpactEvent ev;
            ev.ContactPairId = pairId;
            ev.Position = pos;
            ev.RelativeSpeed = std::max(velAlongNormal, impulseSpeed);
            ev.MassA = mA;
            ev.MassB = mB;
            ev.SurfaceA = propsA.Surface;
            ev.SurfaceB = propsB.Surface;
            impacts.push_back(ev);
        }
        else if (contact.state == Physics::ContactState::Persist)
        {
            const Mathematics::Vector3 normalComponent =
                normal * Mathematics::Vector3::Dot(relVel, normal);
            const float32 slipSpeed = (relVel - normalComponent).Length();
            const float32 rollSpeedA = propsA.AngularVelocity.Length() * std::max(0.05f, propsA.Radius);
            const float32 rollSpeedB = propsB.AngularVelocity.Length() * std::max(0.05f, propsB.Radius);

            PhysicsContactMotionEvent motion;
            motion.ContactId = pairId;
            motion.Position = pos;
            motion.SlipSpeed = slipSpeed;
            motion.RollSpeed = std::max(rollSpeedA, rollSpeedB);
            motion.NormalForce = std::max(0.0f, contact.impulse) / safeDt;
            motion.Mass = effectiveMass;
            motion.SurfaceA = propsA.Surface;
            motion.SurfaceB = propsB.Surface;
            motions.push_back(motion);
        }
    }

    return m_Router.Step(dtSeconds, listenerPosition, impacts, motions);
}

AcousticEmitterAttenuation PhysicsAudioBridge::ComputeAcousticAttenuation(
    const AcousticScene& scene, const Mathematics::Vector3& sourcePosition,
    const Mathematics::Vector3& listenerPosition, float32 sourceRadius, uint32 rayCount)
{
    AcousticEmitterAttenuation out;
    out.Path = scene.EvaluateDirectPath(sourcePosition, listenerPosition, sourceRadius, rayCount);

    const float32 avgTransmission =
        (out.Path.Transmission.x + out.Path.Transmission.y + out.Path.Transmission.z) / 3.0f;
    const float32 avgAir =
        (out.Path.AirAbsorption.x + out.Path.AirAbsorption.y + out.Path.AirAbsorption.z) / 3.0f;
    const float32 directFactor =
        out.Path.Occlusion + (1.0f - out.Path.Occlusion) * avgTransmission;

    out.DirectGain = Math::Clamp01(directFactor * avgAir);

    const float32 highPassWeight = Math::Clamp01(
        (out.Path.Occlusion + (1.0f - out.Path.Occlusion) * out.Path.Transmission.z) *
        out.Path.AirAbsorption.z);
    out.LowPassCutoffHz = 400.0f + highPassWeight * (20000.0f - 400.0f);

    if (out.Path.Occlusion < 0.999f)
    {
        const DiffractionResult diff = scene.EvaluateAutoEdgeDiffraction(listenerPosition, sourcePosition);
        if (diff.IsBlocked)
        {
            out.DirectGain = std::max(out.DirectGain, Math::Clamp01(diff.BroadbandGain * avgAir));
            out.LowPassCutoffHz = std::min(out.LowPassCutoffHz, diff.SuggestedLowPassCutoffHz);
        }
    }

    const float32 distanceReverb = std::clamp(out.Path.Distance / 40.0f, 0.0f, 0.55f);
    const float32 occlusionReverb = (1.0f - out.Path.Occlusion) * 0.45f;
    out.ReverbSend = Math::Clamp01(0.05f + distanceReverb + occlusionReverb);

    return out;
}

} // namespace GameEngine::Audio
