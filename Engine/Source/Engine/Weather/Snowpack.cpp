#include "Engine/Weather/Snowpack.h"

#include "Components/Rendering/PostProcessVolume.h"
#include "Components/Transform.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Mathematics/Interpolation.h"
#include "PhysicsECS/Components/CharacterController.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Engine
{
using Mathematics::Vector3;

void Snowpack::Advance(const Components::SnowEffect& s, float32 seconds, float32 weight)
{
    const float dt = std::clamp(seconds, 0.0f, 0.25f);
    const float cold = std::clamp(-s.Temperature / 5.0f, -3.0f, 3.0f);
    const float w = Math::Clamp01(weight);
    const float snow = Math::Clamp01(s.Snowfall) * Math::Clamp01(1.0f - s.Temperature * 0.5f) * w;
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
    m_Data.Cover = {depth, snow, w * m_Frost * Math::Clamp01(s.Frost), w * m_Ice * Math::Clamp01(s.Freeze)};
    uint32 count = 0;
    for (uint32 i = 0; i < static_cast<uint32>(m_Data.Optics.z); ++i)
    {
        auto print = m_Data.Prints[i];
        const float bin = std::floor(print.w);
        const float compression = std::min(depth, print.w - bin - gain - loss);
        if (compression > 0.001f && s.Tracks > 0.0f)
        {
            print.w = bin + compression;
            m_Data.Prints[count++] = print;
        }
    }
    m_Data.Optics = {0.001f * std::clamp(s.FlakeSize, 1.0f, 30.0f),
                     std::clamp(s.Glitter, 0.0f, 3.0f), static_cast<float>(count), w};
}

void Snowpack::Step(const Vector3& foot, float32 heading, float32 compression)
{
    const float depth = std::min(compression, m_Data.Cover.x);
    if (depth <= 0.001f)
        return;
    auto& prints = m_Data.Prints;
    if (m_Data.Optics.z >= static_cast<float>(prints.size()))
    {
        std::move(prints.begin() + 1, prints.end(), prints.begin());
        --m_Data.Optics.z;
    }
    const float bin = std::round(heading * (32.0f / std::numbers::pi_v<float>));
    prints[static_cast<uint32>(m_Data.Optics.z)] = {foot.x, foot.y, foot.z, bin + depth};
    ++m_Data.Optics.z;
}

SnowGPU SnowExtraction::Extract(ECS::World& world, float32 seconds, ECS::EntityHandle owner)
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
    }
    state.Pack.Advance(settings, seconds, volume->Weight);
    for (auto& pair : state.Walkers)
        pair.second.Seen = false;
    if (settings.Tracks > 0 && state.Pack.Data().Cover.x > 0.001f)
    {
        world.Query<ECS::Read<Components::CharacterController>, ECS::Read<Components::WorldTransform>>()
            .Each([&](ECS::EntityHandle e, const Components::CharacterController& motor, const Components::WorldTransform& xf)
            {
                if (!motor.grounded)
                    return;
                const auto p = xf.GetPosition();
                const Vector3 foot(static_cast<float>(p.X), static_cast<float>(p.Y), static_cast<float>(p.Z));
                auto* walker = state.Walkers.Find(e);
                if (!walker)
                {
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
                walker->Distance += distance;
                while (walker->Distance >= 0.52f && distance > 0.0f)
                {
                    walker->Distance -= 0.52f;
                    const float side = walker->Left ? -0.105f : 0.105f;
                    const Vector3 offset = Vector3(delta.z, 0.0f, -delta.x) * (side / distance);
                    state.Pack.Step(foot - delta * (walker->Distance / distance) + offset,
                                    std::atan2(delta.x, delta.z), settings.Tracks);
                    walker->Left = !walker->Left;
                }
            });
    }
    state.Walkers.EraseIf([](const ECS::EntityHandle&, const Walker& walker) { return !walker.Seen; });
    return state.Pack.Data();
}
}
