#include "AnimaJsMotion.h"

#include "AnimaJsCatalog.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace GameEngine::AnimaJs
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTau = kPi * 2.0f;

float WrapUnit(float x) noexcept
{
    return x - std::floor(x);
}

float SmoothStep(float a, float b, float x) noexcept
{
    if (b <= a)
        return (x >= b) ? 1.0f : 0.0f;
    const float u = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

// Deterministic phase jitter derived from seed so flocks/swarms desynchronize naturally.
float SeedPhaseOffset(uint32_t seed) noexcept
{
    uint32_t x = seed * 0x9e3779b1u;
    x ^= x >> 16;
    x *= 0x85ebca6bu;
    x ^= x >> 13;
    return static_cast<float>(x & 0xFFFFu) / 65536.0f;
}

} // namespace

AnimalActivity ResolveEffectiveActivity(const SpeciesInfo& species, AnimalActivity requested) noexcept
{
    if (requested != AnimalActivity::Auto)
        return requested;
    if (species.DefaultActivity != AnimalActivity::Auto)
        return species.DefaultActivity;
    if (species.Kind == AnimalKind::Bird)
        return AnimalActivity::Flight;
    if (species.Kind == AnimalKind::Fish)
        return AnimalActivity::Swim;
    if (species.Motion == AnimalMotion::Dive || species.Motion == AnimalMotion::Paddle ||
        species.Motion == AnimalMotion::Swim || species.Motion == AnimalMotion::Undulate ||
        species.Motion == AnimalMotion::Pulse)
        return AnimalActivity::Swim;
    if (species.Motion == AnimalMotion::Flutter || species.Motion == AnimalMotion::Patrol ||
        species.Motion == AnimalMotion::Reed || species.Motion == AnimalMotion::Hover ||
        species.Motion == AnimalMotion::Feeding || species.Motion == AnimalMotion::Hawking ||
        species.Motion == AnimalMotion::Swarm || species.Motion == AnimalMotion::Signal ||
        species.Motion == AnimalMotion::Drift || species.Motion == AnimalMotion::Sally ||
        species.Motion == AnimalMotion::Dart || species.Motion == AnimalMotion::Lace ||
        species.Motion == AnimalMotion::Silk || species.Motion == AnimalMotion::Forage)
    {
        return AnimalActivity::Flight;
    }
    return AnimalActivity::Walk;
}

AnimalPoseState EvaluateAnimaPose(const AnimalSettings& rawSettings) noexcept
{
    AnimalSettings settings = rawSettings;
    settings.Sanitize();

    const SpeciesInfo& sp = GetSpeciesByIndex(settings.SpeciesIndex);
    const ArchetypeProportions arch = GetArchetypeProportions(sp);
    const AnimalActivity activity = ResolveEffectiveActivity(sp, settings.Activity);

    const float p = (settings.Phase + SeedPhaseOffset(settings.Seed)) * settings.AnimationSpeed;
    const float duty = settings.GaitDuty;

    AnimalPoseState pose{};
    pose.Seconds = settings.Phase;
    pose.ActiveLegs = std::min<uint8_t>(arch.LegCount, static_cast<uint8_t>(kMaxAnimalLegs));
    pose.BodyPitch = settings.BodyTilt;

    const bool isBirdFlight = (sp.Kind == AnimalKind::Bird && activity == AnimalActivity::Flight);
    const bool isBatFlight = (sp.Motion == AnimalMotion::Hawking && activity != AnimalActivity::Idle && activity != AnimalActivity::Perch);
    const bool isInsectFlight = (sp.Kind == AnimalKind::Insect && arch.WingPairs > 0u &&
                                 activity != AnimalActivity::Idle && activity != AnimalActivity::Perch &&
                                 activity != AnimalActivity::Walk && activity != AnimalActivity::Ground);

    if (activity == AnimalActivity::Idle)
    {
        const float breath = std::sin(p * 1.8f);
        pose.BodyHeave = arch.BodyHeight * 0.025f * breath;
        pose.HeadPitch = 0.04f * std::sin(p * 1.1f);
        pose.HeadYaw = 0.14f * std::sin(p * 0.65f);
        pose.TailYaw = 0.08f * std::sin(p * 0.9f) * settings.TailSway;
        pose.WingFold = (arch.WingPairs > 0u) ? 0.92f : 0.0f;
        for (uint8_t i = 0u; i < pose.ActiveLegs; ++i)
            pose.LegPlanted[i] = 1u;
    }
    else if (isBirdFlight || isBatFlight)
    {
        const float hz = std::max(0.5f, arch.DefaultBeatHz) * settings.WingbeatScale;
        const float stroke = p * hz * kTau;
        const std::string_view profile(sp.Profile);
        const bool soarProfile = (profile == "soar" || profile == "owl" || profile == "kite" ||
                                  profile == "stork" || profile == "crane" || profile == "gull");
        const float glideBlend = soarProfile ? SmoothStep(0.35f, 0.82f, std::sin(p * 0.75f)) : 0.0f;
        const float active = (1.0f - glideBlend) * settings.WingSpread;

        pose.WingElevation = active * (0.14f + 0.78f * std::sin(stroke)) + glideBlend * 0.12f * settings.WingSpread;
        pose.WingSweep = active * (0.16f * std::cos(stroke) - 0.08f * std::sin(2.0f * stroke));
        pose.WingPitch = active * 0.24f * std::cos(stroke);
        pose.WingFold = (1.0f - std::clamp(settings.WingSpread, 0.0f, 1.0f)) * 0.82f +
                        active * 0.30f * std::max(0.0f, -std::cos(stroke));
        pose.BodyHeave = arch.BodyHeight * 0.14f * std::sin(stroke - 0.85f) * active;
        pose.BodyPitch += 0.07f * std::cos(stroke) * active;
        pose.BodyBank = 0.12f * std::sin(p * 0.85f);
        pose.TailPitch = -0.06f * std::sin(stroke) * settings.TailSway;
        pose.TailYaw = 0.08f * std::sin(p * 1.1f) * settings.TailSway;
        pose.HeadPitch = -0.05f * std::cos(stroke) * active;

        for (uint8_t i = 0u; i < pose.ActiveLegs; ++i)
        {
            pose.LegSwings[i] = -0.58f;
            pose.LegLifts[i] = arch.LegLength * 0.35f;
            pose.LegPlanted[i] = 0u;
        }
    }
    else if (isInsectFlight)
    {
        const float hz = std::max(1.0f, arch.DefaultBeatHz) * settings.WingbeatScale;
        const float stroke = p * hz * kTau;
        const float spread = settings.WingSpread;
        if (sp.Motion == AnimalMotion::Flutter)
        {
            pose.WingElevation = spread * (0.22f + 0.92f * std::sin(stroke));
        }
        else
        {
            pose.WingElevation = spread * 0.95f * std::sin(stroke);
        }
        pose.WingSweep = spread * 0.32f * std::cos(stroke);
        pose.WingPitch = spread * 0.36f * std::cos(stroke);
        pose.HindWingElevation = (arch.WingPairs > 1u)
            ? spread * 0.92f * std::sin(stroke + (sp.Motion == AnimalMotion::Patrol ? 1.57f : -0.35f))
            : 0.0f;
        pose.BodyHeave = arch.BodyHeight * 0.22f * std::sin(stroke - 0.6f);
        pose.BodyPitch += 0.09f * std::sin(p * 3.1f);
        pose.BodyBank = 0.10f * std::sin(p * 1.4f);
    }
    else if (sp.Kind == AnimalKind::Fish || sp.Motion == AnimalMotion::Dive ||
             sp.Motion == AnimalMotion::Swim || sp.Motion == AnimalMotion::Undulate ||
             sp.Motion == AnimalMotion::Pulse)
    {
        const float hz = std::max(0.4f, arch.DefaultBeatHz) * settings.WingbeatScale;
        pose.SwimWave = p * hz * kTau;
        pose.SpineBend = (sp.Motion == AnimalMotion::Pulse ? 0.0f : 0.28f) * std::sin(pose.SwimWave) * settings.StrideAmplitude;
        pose.TailYaw = (sp.Motion == AnimalMotion::Pulse ? 0.12f : 0.48f) * std::sin(pose.SwimWave - 1.1f) * settings.TailSway;
        pose.WingElevation = (sp.Motion == AnimalMotion::Undulate) ? (0.35f * std::sin(pose.SwimWave) * settings.WingSpread) : 0.0f;
        pose.WingSweep = 0.24f * std::sin(pose.SwimWave * 1.5f) * settings.WingSpread;
        pose.BodyHeave = arch.BodyHeight * (sp.Motion == AnimalMotion::Pulse ? 0.22f : 0.06f) * std::sin(pose.SwimWave);
    }
    else if (sp.Motion == AnimalMotion::Slither || sp.Motion == AnimalMotion::Burrow || sp.Motion == AnimalMotion::Glide)
    {
        const float hz = std::max(0.2f, arch.DefaultStrideHz);
        pose.SwimWave = p * hz * kTau;
        pose.SpineBend = (sp.Motion == AnimalMotion::Glide ? 0.06f : 0.38f) *
                         std::sin(pose.SwimWave) * settings.StrideAmplitude;
        pose.TailYaw = (sp.Motion == AnimalMotion::Glide ? 0.05f : 0.42f) *
                       std::sin(pose.SwimWave - 1.4f) * settings.TailSway;
        pose.BodyHeave = (sp.Motion == AnimalMotion::Burrow)
            ? arch.BodyHeight * 0.10f * std::sin(pose.SwimWave * 2.0f)
            : 0.0f;
    }
    else if (sp.Motion == AnimalMotion::Hop)
    {
        const float u = WrapUnit(p * std::max(0.25f, arch.DefaultStrideHz));
        const float airborne = SmoothStep(0.18f, 0.28f, u) * (1.0f - SmoothStep(0.76f, 0.86f, u));
        const float arc = airborne * std::sin(kPi * std::clamp((u - 0.18f) / 0.68f, 0.0f, 1.0f));
        pose.BodyHeave = arch.LegLength * 1.35f * arc * settings.StrideAmplitude;
        pose.BodyPitch += 0.42f * std::sin(kTau * u) * airborne;
        for (uint8_t i = 0u; i < pose.ActiveLegs; ++i)
        {
            pose.LegPhases[i] = u;
            pose.LegSwings[i] = (i >= 2u ? -0.90f : 0.65f) * arc * settings.StrideAmplitude;
            pose.LegLifts[i] = arch.LegLength * 0.28f * arc;
            pose.LegPlanted[i] = (airborne < 0.05f) ? 1u : 0u;
        }
    }
    else
    {
        const float hz = std::max(0.25f, arch.DefaultStrideHz);
        const float beat = p * hz;
        static constexpr std::array<float, 6> kTripodOffsets = {0.0f, 0.5f, 0.5f, 0.0f, 0.0f, 0.5f};
        static constexpr std::array<float, 4> kTrotOffsets = {0.0f, 0.5f, 0.5f, 0.0f};
        static constexpr std::array<float, 4> kBoundOffsets = {0.0f, 0.06f, 0.5f, 0.56f};
        static constexpr std::array<float, 2> kBipedOffsets = {0.0f, 0.5f};

        for (uint8_t i = 0u; i < pose.ActiveLegs; ++i)
        {
            float offset = 0.0f;
            if (pose.ActiveLegs == 6u) offset = kTripodOffsets[i];
            else if (pose.ActiveLegs == 4u) offset = (sp.Motion == AnimalMotion::Bound) ? kBoundOffsets[i] : kTrotOffsets[i];
            else if (i < 2u) offset = kBipedOffsets[i];

            const float u = WrapUnit(beat + offset);
            pose.LegPhases[i] = u;
            if (u < duty)
            {
                const float stance = u / duty;
                pose.LegSwings[i] = (0.5f - stance) * 0.72f * settings.StrideAmplitude;
                pose.LegLifts[i] = 0.0f;
                pose.LegPlanted[i] = 1u;
            }
            else
            {
                const float swing = (u - duty) / (1.0f - duty);
                const float s = std::sin(kPi * swing);
                pose.LegSwings[i] = (-0.5f + SmoothStep(0.0f, 1.0f, swing)) * 0.72f * settings.StrideAmplitude;
                pose.LegLifts[i] = arch.LegLength * 0.22f * s * s * settings.StrideAmplitude;
                pose.LegPlanted[i] = 0u;
            }
        }

        pose.BodyHeave = arch.LegLength * 0.045f * std::sin(beat * kTau * 2.0f) * settings.StrideAmplitude;
        pose.BodyPitch += ((sp.Motion == AnimalMotion::Bound) ? 0.14f : 0.03f) * std::sin(beat * kTau) * settings.StrideAmplitude;
        pose.TailYaw = 0.22f * std::sin(beat * kTau * 0.5f) * settings.TailSway;
        pose.TailPitch = 0.08f * std::cos(beat * kTau) * settings.TailSway;
        pose.HeadYaw = 0.12f * std::sin(p * 1.15f);
        pose.HeadPitch = 0.06f * std::sin(p * 1.9f + 0.5f);

        if (sp.Kind == AnimalKind::Bird &&
            (activity == AnimalActivity::Perch || activity == AnimalActivity::Ground || activity == AnimalActivity::Swim))
        {
            pose.WingFold = 0.92f;
            if (activity == AnimalActivity::Swim)
            {
                pose.BodyHeave = arch.BodyHeight * 0.05f * std::sin(p * 2.2f);
                pose.BodyPitch += 0.025f * std::cos(p * 1.7f);
            }
        }
    }

    if (sp.Motion == AnimalMotion::Glow || sp.Motion == AnimalMotion::Signal)
    {
        const float wave = 0.5f + 0.5f * std::sin(5.6f * p);
        const float w2 = wave * wave;
        pose.Glow = w2 * w2;
    }

    return pose;
}

} // namespace GameEngine::AnimaJs
