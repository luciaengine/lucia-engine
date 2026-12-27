#include "Ocean/RainImpact.h"

#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RainWaterGrid.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/WindVolumeResolver.h"
#include "Engine/Weather/RainShelter.h"
#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Ocean
{
namespace
{
// Matches rain_impacts.glsl, including the fractional seed on negative cells.
float RainHash(float x, float z)
{
    const auto ix = static_cast<int>(std::floor(x));
    const auto iz = static_cast<int>(std::floor(z));
    const auto fx = static_cast<uint32_t>((x - ix) * 1024.0f + 0.5f);
    const auto fz = static_cast<uint32_t>((z - iz) * 1024.0f + 0.5f);
    const auto h = Hashing::PcgHash32(static_cast<uint32_t>(ix) ^ (fx * 0x27D4EB2Du));
    return Hashing::PcgHashUnit(Hashing::PcgHash32(h ^ (static_cast<uint32_t>(iz) * 0x9E3779B9u) ^ (fz * 0x165667B1u)));
}
} // namespace

RainFrame::RainFrame(ECS::World& world, Engine::Renderer::RenderServices& services, float dt, float& lastTime)
    : World(world)
{
    using Engine::Renderer::RainWaterGrid;
    const auto id = world.GetWorldId();
    const auto& pp = services.GetWorldPostProcessSettings(id);
    const float now = services.GetShaderAnimationTimeSeconds();
    const float start = lastTime < 0 ? std::max(0.0f, now - std::min(dt, 0.1f)) : std::max(lastTime, now - 0.1f);
    lastTime = now;
    const auto* camera = services.Views().FindMainCameraData(id);
    if (!camera)
    {
        for (const auto& view : services.Views().GetViews())
        {
            if (view.worldId == id && view.RenderedByPipeline())
            {
                camera = services.Views().FindCameraData(view.cameraId);
                if (camera)
                    break;
            }
        }
    }
    if (camera)
        Focus = {static_cast<float>(camera->Eye.X), static_cast<float>(camera->Eye.Z)};
    if (dt <= 0 || now <= start || !pp.RainSettingsActive || pp.RainIntensity <= 0 || pp.WaterRippleSpeed <= 0)
        return;

    const auto* weather = services.FindWorldWeatherWind(id);
    const float amount = Math::Clamp01(pp.RainIntensity) *
                         (weather && weather->Climate.w > 0.5f ? weather->Climate.x : 1.0f);
    if (amount <= 0)
        return;

    const bool localRain = weather && weather->Count[0] > 0;
    const float scale = std::clamp(pp.WaterDropSize + pp.FallingRainSizeOffset, 0.25f, 2.0f);
    const int firstX = RainWaterGrid::FirstCell(Focus.x);
    const int firstZ = RainWaterGrid::FirstCell(Focus.y);
    constexpr int side = RainWaterGrid::Side;
    for (int i = 0; i < side * side; ++i)
    {
        const float x = static_cast<float>(firstX + i % side);
        const float z = static_cast<float>(firstZ + i / side);
        const float seed = RainHash(x + 73.1f, z + 73.1f);
        const float rate = (0.65f + seed * 0.45f) * 0.95f;
        const float cycle = std::floor(now * rate + seed * 19.0f);
        if (start * rate + seed * 19.0f >= cycle)
            continue;
        const float a = x + cycle, b = z + cycle;
        const float threshold = RainHash(a + 41.0f, b + 41.0f) / amount;
        if (threshold > (localRain ? 2.0f : 1.0f))
            continue;
        Drops.push_back({RainWaterGrid::Center(firstX + i % side, firstZ + i / side), scale * (0.7f + 0.6f * RainHash(a, b)),
                         RainHash(a + 157.3f, b + 157.3f), localRain ? threshold : -1.0f});
    }
}

bool RainImpact::Exposed(ECS::World& world, float height) const
{
    const Mathematics::Vector3 point{Position.x, height, Position.y};
    if (Engine::CollectRainShelters(world).Covers(point))
        return false;
    if (Threshold < 0)
        return true;
    const auto wind = Engine::Renderer::WindVolumeResolver::ResolveAt(world, point.x, point.y + 0.002f, point.z);
    return wind.RainAmount > 0 && Threshold <= wind.RainAmount;
}
} // namespace GameEngine::Ocean
