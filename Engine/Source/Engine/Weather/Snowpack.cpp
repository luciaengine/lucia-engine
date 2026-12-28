#include "Engine/Weather/Snowpack.h"

#include "Components/Rendering/PostProcessVolume.h"
#include "Components/Transform.h"
#include "Engine/Weather/RainShelter.h"
#include "ECS/ECSTemplates.h"
#include "Mathematics/Interpolation.h"
#include "PhysicsECS/Components/CharacterController.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Engine
{
using Mathematics::Vector2;
using Mathematics::Vector3;

float32 ComputeIceHaloIntensity(const SnowGPU& snow, float32 sunElevationY)
{
    if (snow.Optics.w <= 0.0f || snow.Cover.x <= 0.001f)
        return 0.0f;
    const float32 horizon = Math::SmoothStep(-0.02f, 0.08f, sunElevationY);
    if (horizon <= 0.0f)
        return 0.0f;
    const float32 crystalHaze = Math::Clamp01(0.35f * Math::Clamp01(snow.Cover.y) + 0.65f * Math::Clamp01(snow.Cover.z));
    return Math::Clamp01(snow.Optics.w * crystalHaze * horizon);
}

void Snowpack::Advance(const Components::SnowEffect& s, float32 seconds, float32 weight)
{
    const float dt = std::clamp(seconds, 0.0f, 0.25f);
    const float cold = std::clamp(-s.Temperature / 5.0f, -3.0f, 3.0f);
    const float w = Math::Clamp01(weight);
    const float coldFraction = Math::Clamp01(1.0f - s.Temperature * 0.5f);
    const float snow = Math::Clamp01(s.Snowfall) * coldFraction * w;
    // Keep deposition at its full rate while adding a flake layer every 33 units above 1.
    const float extraLayers = std::clamp(s.Snowfall - 1.0f, 0.0f, 99.0f) / 33.0f;
    const float flakeLayers = snow + extraLayers * coldFraction * w;
    const float gain = 0.001f * dt * snow * std::clamp(s.Accumulation, 0.0f, 20.0f);
    const float loss = 0.001f * dt * std::max(-cold, 0.0f) * std::clamp(s.MeltRate, 0.0f, 30.0f);
    if (m_Start != s.StartDepth)
    {
        m_Start = s.StartDepth;
        m_Data.Cover.x = m_Start;
        m_Data.Optics.z = 0;
    }
    const float depth = std::clamp(m_Data.Cover.x + gain - loss, 0.0f, std::clamp(s.MaxDepth, 0.0f, 0.6f));
    const float phase = dt * cold / std::max(1.0f, s.FreezeSeconds);
    m_Ice = Math::Clamp01(m_Ice + phase);
    m_Frost = Math::Clamp01(m_Frost + phase * 2.5f);
    m_Data.Cover = {depth, flakeLayers, w * m_Frost * Math::Clamp01(s.Frost), w * m_Ice * Math::Clamp01(s.Freeze)};
    const auto kicks = m_Data.Kicks;
    m_Data.Kicks = {};
    uint32 count = 0;
    for (uint32 i = 0; i < static_cast<uint32>(m_Data.Optics.z); ++i)
    {
        auto print = m_Data.Prints[i];
        const float bin = std::floor(print.w);
        const float compression = std::min(depth, print.w - bin - gain - loss);
        if (compression > 0.001f && s.Tracks > 0.0f)
        {
            for (size_t j = 0; j < kicks.size(); ++j)
            {
                auto kick = kicks[j];
                if (kick.x == static_cast<float>(i + 1) && kick.y + dt < 0.7f)
                {
                    kick.x = static_cast<float>(count + 1);
                    kick.y += dt;
                    m_Data.Kicks[j] = kick;
                }
            }
            print.w = bin + compression;
            m_Data.Prints[count++] = print;
        }
    }
    m_Data.Optics = {0.001f * std::clamp(s.FlakeSize, 1.0f, 30.0f),
                     std::clamp(s.Glitter, 0.0f, 3.0f), static_cast<float>(count), w};
}

void Snowpack::Step(const Vector3& foot, float32 heading, float32 compression, float32 speed, float32 side)
{
    if (compression <= 0.001f || m_Data.Cover.x <= 0.001f)
        return;

    auto& prints = m_Data.Prints;
    auto& kicks = m_Data.Kicks;
    const auto count = static_cast<uint32>(m_Data.Optics.z);
    uint32 drop = count == prints.size() ? 0 : count;
    float packed = 0;
    for (uint32 i = 0; i < count; ++i)
    {
        const auto& mark = prints[i];
        if (std::abs(foot.y - mark.y) < 0.15f && std::hypot(foot.x - mark.x, foot.z - mark.z) < 0.075f)
        {
            packed = mark.w - std::floor(mark.w);
            drop = i;
            break;
        }
    }
    // Refresh a compacted print at the end of the history. Keep airborne powder tied to its source.
    if (drop < count)
    {
        std::move(prints.begin() + drop + 1, prints.begin() + count, prints.begin() + drop);
        --m_Data.Optics.z;
        for (auto& kick : kicks)
        {
            if (kick.x == static_cast<float>(drop + 1))
                kick = {};
            else if (kick.x > static_cast<float>(drop + 1))
                --kick.x;
        }
    }
    const float depth = std::min(m_Data.Cover.x, packed + compression * (1.0f - packed / m_Data.Cover.x));
    const float bin = std::round(heading * (32.0f / std::numbers::pi_v<float>));
    prints[static_cast<uint32>(m_Data.Optics.z)] = {foot.x, foot.y, foot.z, bin + depth};
    ++m_Data.Optics.z;
    const float displaced = (depth - packed) * m_Data.Optics.w;
    if (speed > 0 && displaced > 0.001f)
    {
        const float launch = std::min(2.7f, 0.6f + 0.33f * speed) * std::sqrt(Math::Clamp01(displaced / 0.055f));
        auto& slot = kicks[0].x == 0 || (kicks[1].x != 0 && kicks[0].y >= kicks[1].y) ? kicks[0] : kicks[1];
        slot = {m_Data.Optics.z, 0, launch, side};
    }
}

float32 Snowpack::GroundSpeedScale(const Vector3& foot) const
{
    // Sample the width of the stride so alternating soles make a continuous packed path.
    float packed = 0;
    for (uint32 i = 0; i < static_cast<uint32>(m_Data.Optics.z); ++i)
    {
        const auto& mark = m_Data.Prints[i];
        if (std::abs(foot.y - mark.y) > 0.18f)
            continue;
        const float distance = std::hypot(foot.x - mark.x, foot.z - mark.z);
        packed = std::max(packed, (mark.w - std::floor(mark.w)) * Math::Clamp01((0.42f - distance) / 0.19f));
    }
    const float loose = std::max(0.0f, m_Data.Cover.x - packed) * m_Data.Optics.w;
    return 1.0f / (1.0f + 1.6f * loose);
}

SnowGPU SnowExtraction::Extract(ECS::World& world, float32 seconds, ECS::EntityHandle owner,
                                 const Vector2& windDirection, float32 windSpeed,
                                 SnowTrackField* externalTrackField)
{
    const auto id = world.GetWorldId();
    const auto* volume = owner.IsValid() ? world.GetComponent<Components::PostProcessVolume>(owner) : nullptr;
    const auto* snow = volume ? world.GetComponent<Components::SnowEffect>(owner) : nullptr;
    if (!snow || !snow->Enabled || !volume->IsGlobal || volume->Weight <= 0.0f)
    {
        m_Worlds.Erase(id);
        return {};
    }
    const auto& settings = *snow;
    auto& state = m_Worlds.GetOrInsert(id);
    if (state.Volume != owner)
    {
        state = {};
        state.Volume = owner;
        if (externalTrackField)
            externalTrackField->Clear();
    }
    SnowTrackField& trackField = externalTrackField ? *externalTrackField : state.TrackField;
    state.Pack.Advance(settings, seconds, volume->Weight);
    const float32 dt = std::clamp(seconds, 0.0f, 0.25f);
    const float32 baseDepth = state.Pack.Data().Cover.x;
    for (auto& pair : state.Walkers)
        pair.second.Seen = false;
    if (settings.Tracks > 0 && baseDepth > 0.001f)
    {
        const auto& shelters = CollectRainShelters(world);
        world.Query<ECS::Write<Components::CharacterController>, ECS::Read<Components::WorldTransform>>()
            .Each([&](ECS::EntityHandle e, Components::CharacterController& motor, const Components::WorldTransform& xf)
            {
                motor.groundSpeedScale = 1.0f;
                if (!motor.grounded)
                    return;
                const auto p = xf.GetPosition();
                const Vector3 foot(static_cast<float>(p.X), static_cast<float>(p.Y), static_cast<float>(p.Z));
                if (shelters.Covers(foot + Vector3(0, 0.15f, 0), e.Bits()))
                    return;
                if (!state.TrackCentered)
                {
                    trackField.RecenterSnapped({foot.x, foot.z});
                    state.TrackCentered = true;
                }
                else
                {
                    const Vector2 center = trackField.GetCenter();
                    if (std::hypot(foot.x - center.x, foot.z - center.y) > kSnowTrackWorldSizeMeters * 0.3f)
                        trackField.RecenterSnapped({foot.x, foot.z});
                }
                auto* walker = state.Walkers.Find(e);
                if (!walker)
                {
                    motor.groundSpeedScale = state.Pack.GroundSpeedScale(foot);
                    state.Walkers.GetOrInsert(e) = {foot, 0, false, true};
                    return;
                }
                walker->Seen = true;
                const Vector3 delta = foot - walker->Position;
                walker->Position = foot;
                const float distance = std::hypot(delta.x, delta.z);
                if (distance > 2.0f || std::abs(delta.y) > 0.65f)
                {
                    walker->Distance = 0.0f;
                    return;
                }
                const Vector3 ahead = distance > 0.001f ? delta * (0.25f / distance) : Vector3{};
                motor.groundSpeedScale = state.Pack.GroundSpeedScale(foot + ahead);
                walker->Distance += distance;
                while (walker->Distance >= 0.52f && distance > 0.0f)
                {
                    walker->Distance -= 0.52f;
                    const float side = walker->Left ? -0.105f : 0.105f;
                    const Vector3 offset = Vector3(delta.z, 0.0f, -delta.x) * (side / distance);
                    const Vector3 contact = foot - delta * (walker->Distance / distance) + offset;
                    const float speed = std::min(8.0f, distance / std::max(0.001f, seconds));
                    const float load = std::clamp(motor.mass / 80.0f, 0.25f, 2.0f) * (0.72f + speed * 0.1f);
                    if (!shelters.Covers(contact + Vector3(0, 0.15f, 0), e.Bits()))
                    {
                        const float heading = std::atan2(delta.x, delta.z);
                        const float compression = settings.Tracks * load;
                        state.Pack.Step(contact, heading, compression, speed, walker->Left ? -1.0f : 1.0f);
                        const float soleElevation = std::max(0.0f, baseDepth - compression);
                        trackField.PressBoot(contact, soleElevation, heading, walker->Left, baseDepth);
                    }
                    walker->Left = !walker->Left;
                }
            });
    }
    state.Walkers.EraseIf([](const ECS::EntityHandle&, const Walker& walker) { return !walker.Seen; });

    if (trackField.HasMarked() && dt > 0.0f)
    {
        trackField.StepSlump(1u, std::max(baseDepth, 0.02f));
        const float coldFraction = Math::Clamp01(1.0f - settings.Temperature * 0.5f);
        const float snowFlux = Math::Clamp01(settings.Snowfall) * coldFraction * Math::Clamp01(volume->Weight);
        const float windTransport = Math::SmoothStep(1.5f, 8.0f, windSpeed) * 0.5f;
        const float buryAmount = dt * (snowFlux * 0.08f + windTransport * 0.06f);
        if (buryAmount > 0.0f)
            trackField.StepBury(buryAmount, windDirection);
    }
    return state.Pack.Data();
}

const SnowTrackField* SnowExtraction::FindTrackField(uint64 worldId) const
{
    const State* state = m_Worlds.Find(worldId);
    return state ? &state->TrackField : nullptr;
}

std::vector<SnowPowderEvent> SnowExtraction::ConsumePowderEvents(uint64 /*worldId*/)
{
    return {};
}
}
