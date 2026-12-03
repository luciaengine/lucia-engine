// Build as the MinimalHost entry point against the pin in VERSIONS.md.
#include "BenchCommon.h"
#include "Core/Application/ApplicationGlobalState.h"
#include "Memory/Memory.h"
#include "World/ECS/Registry.h"

#include <cstdio>

namespace
{
using namespace bench;
namespace ECS = Lumina::ECS;

void Run(const BenchConfig& config, std::size_t count)
{
    ECS::FRegistry world;
    std::vector<ECS::FEntity> handles;
    handles.reserve(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto entity = world.Create();
        handles.push_back(entity);
        world.Emplace<Position>(entity, Position{static_cast<float>(i), static_cast<float>(i) * 0.5f});
        world.Emplace<Velocity>(entity, Velocity{0.1f, 0.1f});
        world.Emplace<DataComp>(entity, DataComp{});
        world.Emplace<Health>(entity, Health{100});
    }

    auto movement = world.View<Position, const Velocity>();
    auto data = world.View<DataComp>();
    auto health = world.View<Health, const Damage>();
    const auto churn = config.ChurnDivisor == 0 ? 0 : count / config.ChurnDivisor;
    std::vector<double> samples;
    samples.reserve(config.IterateRuns);
    for (int frame = 0; frame < config.IterateWarmups + config.IterateRuns; ++frame)
    {
        const auto start = Clock::now();
        movement.ForEach([](Position& p, const Velocity& v) {
            p.x += v.x * kDeltaTime;
            p.y += v.y * kDeltaTime;
        });
        data.ForEach([](DataComp& d) {
            ++d.thingy;
            d.dingy += 0.0001f;
        });
        for (std::size_t k = 0; k < churn; ++k)
        {
            const auto entity = handles[(frame * churn + k) % count];
            if (world.HasAll<Damage>(entity))
                world.Remove<Damage>(entity);
            else
                world.Emplace<Damage>(entity, Damage{10});
        }
        health.ForEach([](Health& h, const Damage& d) {
            h.hp -= d.amount;
            if (h.hp <= 0)
                h.hp = 100;
        });
        const auto end = Clock::now();
        if (frame >= config.IterateWarmups)
            samples.push_back(MsBetween(start, end));
    }

    std::uint64_t checksum = 0;
    for (const auto entity : handles)
        checksum = checksum * 31 + static_cast<std::uint64_t>(world.Get<Health>(entity).hp);
    for (std::size_t frame = 0; frame < samples.size(); ++frame)
        std::printf("%zu,%zu,%zu,%llu,%.9f\n", count, config.ChurnDivisor, frame,
                    static_cast<unsigned long long>(checksum), samples[frame]);
}
} // namespace

int main()
{
    Lumina::Memory::Initialize();
    Lumina::FApplicationGlobalState state("Component churn benchmark");
    bench::BenchConfig config;
    config.IterateWarmups = 32;
    config.IterateRuns = 128;
    for (const std::size_t count : {1024, 16384})
    {
        for (const std::size_t divisor : {0, 256, 16, 2})
        {
            config.ChurnDivisor = divisor;
            Run(config, count);
        }
    }
    return 0;
}
