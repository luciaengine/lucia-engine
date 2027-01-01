#include "Animation/ProceduralSecondaryMotion.h"

#include "Mathematics/Interpolation.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

namespace GameEngine::Animation
{
namespace
{

using Mathematics::Vector3;

ProceduralBoneRole ClassifyBoneName(std::string_view rawName)
{
    const std::string lower = ToLowerAscii(rawName);
    auto has = [&](std::string_view token) { return lower.find(token) != std::string::npos; };

    if (has("eye"))
        return ProceduralBoneRole::Eye;
    if (has("head"))
        return ProceduralBoneRole::Head;
    if (has("neck"))
        return ProceduralBoneRole::Neck;
    if (has("spine") || has("chest") || has("torso"))
        return ProceduralBoneRole::Spine;
    if (has("tail"))
        return ProceduralBoneRole::Tail;
    if (has("ear"))
        return ProceduralBoneRole::Ear;
    if (has("wing"))
        return ProceduralBoneRole::Wing;
    if (has("cape") || has("skirt") || has("cloak"))
        return ProceduralBoneRole::SkirtOrCape;
    if (has("weapon") || has("sword") || has("sheath"))
        return ProceduralBoneRole::Weapon;
    return ProceduralBoneRole::None;
}

bool ContainsBoneRoleParent(
    const SkeletonData& skeleton,
    const std::vector<ProceduralBoneRole>& roles,
    uint32 boneIndex,
    ProceduralBoneRole role)
{
    if (boneIndex >= skeleton.Parent.size())
        return false;
    const int32 parent = skeleton.Parent[boneIndex];
    if (parent < 0 || static_cast<uint32>(parent) >= roles.size())
        return false;
    return roles[static_cast<uint32>(parent)] == role;
}

void StepDampedSpring(float& value, float& velocity, float target, float stiffness, float damping, float dt)
{
    const float force = (target - value) * stiffness - velocity * damping;
    velocity += force * dt;
    value += velocity * dt;
    if (!std::isfinite(value) || !std::isfinite(velocity))
    {
        value = 0.0f;
        velocity = 0.0f;
    }
}

} // namespace

ProceduralRigProfile InferProceduralRigProfile(const SkeletonData& skeleton)
{
    ProceduralRigProfile profile{};
    const uint32 count = skeleton.BoneCount;
    if (count == 0u || skeleton.BoneNames.size() < count)
        return profile;

    std::vector<ProceduralBoneRole> roles(count, ProceduralBoneRole::None);
    for (uint32 i = 0u; i < count; ++i)
    {
        roles[i] = ClassifyBoneName(skeleton.BoneNames[i]);
    }

    for (uint32 i = 0u; i < count; ++i)
    {
        switch (roles[i])
        {
        case ProceduralBoneRole::Spine:
            profile.SpineChain.push_back(i);
            break;
        case ProceduralBoneRole::Neck:
            if (profile.NeckBone == UINT32_MAX)
                profile.NeckBone = i;
            break;
        case ProceduralBoneRole::Head:
            if (profile.HeadBone == UINT32_MAX)
                profile.HeadBone = i;
            break;
        case ProceduralBoneRole::Eye:
            profile.EyeBones.push_back(i);
            break;
        case ProceduralBoneRole::Tail:
        case ProceduralBoneRole::Ear:
        case ProceduralBoneRole::Wing:
        case ProceduralBoneRole::SkirtOrCape:
        case ProceduralBoneRole::Weapon:
        {
            // Start a new chain at each root bone of a given trailing role.
            if (!ContainsBoneRoleParent(skeleton, roles, i, roles[i]))
            {
                ProceduralTrailingChain chain{};
                chain.Role = roles[i];
                chain.Bones.push_back(i);
                // Follow single-role descendant order deterministically.
                uint32 current = i;
                for (;;)
                {
                    uint32 nextChild = UINT32_MAX;
                    for (uint32 candidate = 0u; candidate < count; ++candidate)
                    {
                        if (candidate < skeleton.Parent.size() &&
                            skeleton.Parent[candidate] == static_cast<int32>(current) &&
                            roles[candidate] == roles[i])
                        {
                            nextChild = candidate;
                            break;
                        }
                    }
                    if (nextChild == UINT32_MAX)
                        break;
                    chain.Bones.push_back(nextChild);
                    current = nextChild;
                }
                profile.TrailingChains.push_back(std::move(chain));
            }
            break;
        }
        default:
            break;
        }
    }

    return profile;
}

void ProceduralSecondaryMotionSolver::ApplyStrikeImpulse(const Vector3& localHitDirection, float strength)
{
    if (!std::isfinite(strength) || strength <= 0.0f)
        return;
    const float clamped = std::min(strength, 3.0f);
    const Vector3 dir = localHitDirection.LengthSquared() > 1e-6f
                            ? localHitDirection.Normalize()
                            : Vector3(0.0f, 0.0f, 1.0f);
    m_RecoilVel.x += dir.z * 6.0f * clamped;
    m_RecoilVel.z -= dir.x * 5.0f * clamped;
    m_RecoilVel.y += dir.x * 1.5f * clamped;
}

void ProceduralSecondaryMotionSolver::Reset()
{
    m_BreathPhase = 0.0f;
    m_BlinkTimer = 2.5f;
    m_BlinkWeight = 0.0f;
    m_TurnLean = 0.0f;
    m_AccelPitch = 0.0f;
    m_PrevSpeed = 0.0f;
    m_RecoilEuler = {};
    m_RecoilVel = {};
    m_ChainStates.clear();
    m_HasPrevSpeed = false;
}

std::vector<ProceduralBoneOffset> ProceduralSecondaryMotionSolver::Update(
    const ProceduralRigProfile& profile,
    const ProceduralLifeInput& input)
{
    std::vector<ProceduralBoneOffset> offsets;
    const float dt = std::isfinite(input.DeltaTime) ? std::clamp(input.DeltaTime, 0.0f, 0.05f) : 0.0f;
    if (dt <= 0.0f)
        return offsets;

    // Seed-shifted breathing cycle for asynchronous crowds.
    const float seedOffset = static_cast<float>(input.EntitySeed % 97u) * 0.13f;
    m_BreathPhase = std::fmod(m_BreathPhase + dt * 1.85f, 2.0f * std::numbers::pi_v<float>);
    const float breath = std::sin(m_BreathPhase + seedOffset);

    // Deterministic blink cycle (period ~3.5s, quick 0.18s blink envelope).
    m_BlinkTimer -= dt;
    if (m_BlinkTimer <= -0.18f)
    {
        m_BlinkTimer = 3.2f + static_cast<float>((input.EntitySeed * 29u) % 17u) * 0.1f;
    }
    if (m_BlinkTimer < 0.0f)
    {
        const float u = Math::Clamp01(-m_BlinkTimer / 0.18f);
        m_BlinkWeight = std::sin(u * std::numbers::pi_v<float>);
    }
    else
    {
        m_BlinkWeight = 0.0f;
    }

    const float speed = std::isfinite(input.WorldVelocity.Length()) ? input.WorldVelocity.Length() : 0.0f;
    const float accel = m_HasPrevSpeed ? std::clamp((speed - m_PrevSpeed) / dt, -15.0f, 15.0f) : 0.0f;
    m_PrevSpeed = speed;
    m_HasPrevSpeed = true;

    const float targetLean = std::clamp(-input.YawAngularVelocityRad * 0.14f, -0.25f, 0.25f);
    const float targetPitch = std::clamp(accel * 0.02f, -0.18f, 0.18f) + (input.Airborne ? 0.08f : 0.0f);
    const float blend = Math::Clamp01(dt * 8.0f);
    m_TurnLean = Math::Lerp(m_TurnLean, targetLean, blend);
    m_AccelPitch = Math::Lerp(m_AccelPitch, targetPitch, blend);

    StepDampedSpring(m_RecoilEuler.x, m_RecoilVel.x, 0.0f, 80.0f, 12.0f, dt);
    StepDampedSpring(m_RecoilEuler.y, m_RecoilVel.y, 0.0f, 80.0f, 12.0f, dt);
    StepDampedSpring(m_RecoilEuler.z, m_RecoilVel.z, 0.0f, 80.0f, 12.0f, dt);

    if (!profile.SpineChain.empty())
    {
        const float invSpine = 1.0f / static_cast<float>(profile.SpineChain.size());
        for (uint32 bone : profile.SpineChain)
        {
            const Vector3 euler(
                (breath * 0.025f + m_AccelPitch + m_RecoilEuler.x) * invSpine,
                m_RecoilEuler.y * invSpine,
                (m_TurnLean + m_RecoilEuler.z) * invSpine);
            offsets.push_back(ProceduralBoneOffset{bone, euler});
        }
    }

    Vector3 gazeEuler{};
    if (input.HasGazeTarget && input.GazeTargetLocal.LengthSquared() > 1e-6f)
    {
        const Vector3 g = input.GazeTargetLocal.Normalize();
        gazeEuler.y = std::clamp(std::atan2(g.x, g.z), -0.6f, 0.6f);
        gazeEuler.x = std::clamp(-std::asin(std::clamp(g.y, -1.0f, 1.0f)), -0.35f, 0.35f);
    }

    if (profile.NeckBone != UINT32_MAX)
    {
        offsets.push_back(ProceduralBoneOffset{profile.NeckBone, gazeEuler * 0.35f});
    }
    if (profile.HeadBone != UINT32_MAX)
    {
        offsets.push_back(ProceduralBoneOffset{profile.HeadBone, gazeEuler * 0.55f + m_RecoilEuler * 0.3f});
    }
    for (uint32 eyeBone : profile.EyeBones)
    {
        offsets.push_back(ProceduralBoneOffset{eyeBone, gazeEuler * 0.25f});
    }

    m_ChainStates.resize(profile.TrailingChains.size());
    for (std::size_t c = 0u; c < profile.TrailingChains.size(); ++c)
    {
        const ProceduralTrailingChain& chain = profile.TrailingChains[c];
        TrailingChainState& state = m_ChainStates[c];
        const float targetYaw = std::clamp(-input.YawAngularVelocityRad * 0.28f, -0.5f, 0.5f);
        const float targetPitchChain = std::clamp(-speed * 0.03f, -0.35f, 0.35f);
        StepDampedSpring(state.SwingYaw, state.SwingYawVel, targetYaw, 35.0f, 7.0f, dt);
        StepDampedSpring(state.SwingPitch, state.SwingPitchVel, targetPitchChain, 28.0f, 6.5f, dt);

        const float count = static_cast<float>(std::max<std::size_t>(1u, chain.Bones.size()));
        for (std::size_t b = 0u; b < chain.Bones.size(); ++b)
        {
            const float tipWeight = (static_cast<float>(b) + 1.0f) / count;
            offsets.push_back(ProceduralBoneOffset{
                chain.Bones[b],
                Vector3(state.SwingPitch * tipWeight, state.SwingYaw * tipWeight, 0.0f),
            });
        }
    }

    return offsets;
}

} // namespace GameEngine::Animation
