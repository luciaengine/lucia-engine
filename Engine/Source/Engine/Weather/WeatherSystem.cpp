#include "Engine/Weather/WeatherSystem.h"

#include "Core/Engine.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/WeatherContactField.h"
#include "Engine/Rendering/WindVolumeResolver.h"
#include "Engine/Weather/LightningFeature.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Particles.h"
#include "Components/Rendering/Ocean.h"
#include "Components/Rendering/PostProcessEffects/AtmosphericCloudLayer.h"
#include "Components/Rendering/PostProcessEffects/HeightFogEffect.h"
#include "Components/Rendering/PostProcessEffects/VolumetricClouds.h"
#include "Components/Rendering/PostProcessEffects/RainSettingsEffect.h"
#include "Components/Rendering/PostProcessEffects/VolumetricFogEffect.h"
#include "Components/Rendering/SkyEnvironment.h"
#include "Components/Rendering/WindVolume.h"
#include "Components/Weather/SurfaceWeathering.h"
#include "Components/Transform.h"
#include "Engine/Weather/RainShelter.h"
#include "Components/Weather/WeatherManager.h"
#include "Components/Weather/WeatherReceiver.h"
#include "ECS/ECSTemplates.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine
{
namespace
{
using namespace Components;

struct WeatherProfile
{
    float Cloud, Fog, Wind, Rain, Snow, Hail;
};

WeatherProfile Profile(WeatherCondition condition)
{
    switch (condition)
    {
        case WeatherCondition::Cloudy: return {0.72f, 0.08f, 3, 0, 0, 0};
        case WeatherCondition::Mist:  return {0.4f, 1, 0.5f, 0, 0, 0};
        case WeatherCondition::Rain:  return {0.8f, 0.35f, 5, 1, 0, 0};
        case WeatherCondition::Storm: return {1, 0.65f, 16, 1, 0, 0};
        case WeatherCondition::Snow:  return {0.85f, 0.5f, 3, 0, 1, 0};
        case WeatherCondition::Hail:  return {0.95f, 0.45f, 12, 0.25f, 0, 1};
        default: return {0, 0, 1, 0, 0, 0};
    }
}

void AdvanceCalendar(WeatherManager& weather, float seconds)
{
    constexpr auto kYear = Rendering::kDaysInCalendarYear;
    double hour = std::isfinite(weather.TimeOfDayHours) ? weather.TimeOfDayHours : 10.0;
    if (weather.DayLengthSeconds > 0)
        hour += 24.0 * seconds / weather.DayLengthSeconds;
    double date = (std::clamp(weather.DayOfYear, 1, kYear) - 1) + std::fmod(std::floor(hour / 24), kYear);
    weather.DayOfYear = 1 + static_cast<int>(std::fmod(date + kYear, kYear));
    weather.TimeOfDayHours = std::fmod(hour, 24.0);
    if (weather.TimeOfDayHours < 0)
        weather.TimeOfDayHours += 24;
    const int day = weather.DayOfYear;
    int season = day < 60 || day >= 335 ? 3 : day < 152 ? 0 : day < 244 ? 1 : 2;
    weather.Season = static_cast<WeatherSeason>((season + (weather.SouthernHemisphere ? 2 : 0)) % 4);
}

void Advance(WeatherManager& weather, float seconds)
{
    AdvanceCalendar(weather, seconds);
    if (weather.Condition != weather.PreviousTarget)
    {
        weather.PreviousTarget = weather.Condition;
        weather.RemainingSeconds = std::max(0.0f, weather.TransitionSeconds);
    }
    const auto target = Profile(weather.Condition);
    const float t = weather.RemainingSeconds > seconds ? seconds / weather.RemainingSeconds : 1.0f;
    weather.RemainingSeconds = std::max(0.0f, weather.RemainingSeconds - seconds);
    weather.CloudCover = std::lerp(weather.CloudCover, target.Cloud, t);
    weather.Fog = std::lerp(weather.Fog, target.Fog, t);
    weather.WindSpeed = std::lerp(weather.WindSpeed, target.Wind, t);
    weather.Rain = std::lerp(weather.Rain, target.Rain, t);
    weather.Snow = std::lerp(weather.Snow, target.Snow, t);
    weather.Hail = std::lerp(weather.Hail, target.Hail, t);
    const float wet = weather.Surface == WeatherSurface::Wet ? 1.0f :
                      weather.Surface == WeatherSurface::Dry ? 0.0f : std::max(weather.Rain, weather.Hail);
    const float duration = wet < weather.Wetness ? weather.DryingSeconds : weather.TransitionSeconds;
    const float step = duration > 0 ? seconds / duration : 1.0f;
    weather.Wetness += std::clamp(wet - weather.Wetness, -step, step);
}

template<class Component, class Value>
void SetField(ECS::World& world, ECS::EntityHandle entity, Value Component::*field, Value value)
{
    const auto* component = world.GetComponent<Component>(entity);
    if (component && component->*field != value && world.IsComponentEnabled(entity, ECS::GetComponentTypeId<Component>()))
        world.GetComponentForWrite<Component>(entity)->*field = value;
}

void Drive(ECS::World& world, ECS::EntityHandle entity, const WeatherManager& weather, const WeatherReceiver& receiver,
           bool driveRainIntensity)
{
    SetField(world, entity, &SkyEnvironment::TimeOfDayHours, static_cast<float>(weather.TimeOfDayHours));
    SetField(world, entity, &SkyEnvironment::DayOfYear, weather.DayOfYear);
    SetField(world, entity, &SkyEnvironment::AutoSunMoon, true);
    SetField(world, entity, &SkyEnvironment::AnimateTimeOfDay, false);
    SetField(world, entity, &HeightFogEffect::Intensity, weather.Fog);
    SetField(world, entity, &VolumetricFogEffect::Intensity, weather.Fog);
    if (driveRainIntensity)
        SetField(world, entity, &RainSettingsEffect::RainIntensity, weather.Rain);
    SetField(world, entity, &VolumetricClouds::DensityMultiplier, weather.CloudCover);
    // Morph the volumetric cloud deck from fair-weather cumulus to thick low dark storm clouds.
    const float cover = Math::Clamp01(weather.CloudCover);
    const float storminess = Math::Clamp01(weather.Rain * 0.75f + weather.Hail + weather.Snow * 0.6f);
    SetField(world, entity, &VolumetricClouds::DensityOffset,
             -5.2f + cover * 4.7f + storminess * 0.35f);
    SetField(world, entity, &VolumetricClouds::Thickness,
             900.0f + cover * 1200.0f + storminess * 900.0f);
    SetField(world, entity, &VolumetricClouds::Altitude,
             1100.0f - cover * 300.0f - storminess * 200.0f);
    SetField(world, entity, &VolumetricClouds::LightAbsorptionTowardSun,
             0.8f + cover * 0.4f + storminess * 0.55f);
    SetField(world, entity, &VolumetricClouds::DarknessThreshold,
             0.35f - cover * 0.13f - storminess * 0.14f);
    SetField(world, entity, &VolumetricClouds::BaseBrightness,
             0.88f - cover * 0.16f - storminess * 0.22f);
    SetField(world, entity, &VolumetricClouds::BaseSpeed,
             0.18f + std::max(0.0f, weather.WindSpeed) * 0.12f);
    SetField(world, entity, &AtmosphericCloudLayer::Opacity, weather.CloudCover);
    SetField(world, entity, &WindVolume::Speed, weather.WindSpeed);
    SetField(world, entity, &OceanRenderer::GlobalWindSpeed, std::clamp(weather.WindSpeed, 0.0f, 40.0f));
    const float amount = receiver.Particles == WeatherParticleKind::Snow ? weather.Snow :
                         receiver.Particles == WeatherParticleKind::Hail ? weather.Hail : weather.Rain;
    SetField(world, entity, &ParticleEmitter3D::EmissionFraction, amount);
    SetField(world, entity, &ParticleEmitter3D::Emitting, amount > receiver.EmissionThreshold);
}

void UpdateSurface(ECS::World& world, ECS::EntityHandle target, const WorldTransform& transform,
                   const SurfaceWeathering& surface, const RainShelterField& shelters,
                   const WeatherManager& weather, float seconds)
{
    const bool sheltered = shelters.Covers(transform.GetPosition() - Mathematics::WorldPosition{}, target.Bits());
    const float targetWet = sheltered ? 0.0f : weather.Rain;
    const float previous = surface.Wetness;
    const float duration = targetWet < previous ? weather.DryingSeconds : weather.TransitionSeconds;
    const float ramp = std::min(seconds, std::abs(targetWet - previous) * std::max(duration, 0.0f));
    const float wet = duration > 0 ? previous + std::clamp(targetWet - previous, -seconds / duration, seconds / duration) : targetWet;
    const float dose = ramp * (previous + wet) * 0.5f + (seconds - ramp) * wet;
    const float64 rust =
        std::min(1.0, surface.Rust + static_cast<float64>(dose) / std::max(1.0, static_cast<float64>(surface.SecondsToRust)));
    if (previous != wet || surface.Rust != rust)
    {
        auto* state = world.GetComponentForWrite<SurfaceWeathering>(target);
        state->Wetness = wet;
        state->Rust = rust;
    }
}
}

ECS::EntityHandle WeatherSystem::FindManager(ECS::World& world)
{
    ECS::EntityHandle active{};
    world.Query<ECS::Read<Components::WeatherManager>>().Each(
        [&active](ECS::EntityHandle entity, const Components::WeatherManager&) {
            if (!active.IsValid() || entity < active)
                active = entity;
        });
    return active;
}

void WeatherSystem::Update(ECS::World& world, float32 deltaTime)
{
    const auto entity = FindManager(world);
    if (!entity.IsValid())
        return;
    auto& weather = *world.GetComponentForWrite<Components::WeatherManager>(entity);
    const float seconds = std::isfinite(deltaTime) ? std::max(0.0f, deltaTime) : 0.0f;
    Advance(weather, seconds);
    const RainShelterField* sheltersPtr = nullptr;
    auto ensureShelters = [&]() -> const RainShelterField& {
        if (!sheltersPtr)
            sheltersPtr = &CollectRainShelters(world);
        return *sheltersPtr;
    };
    bool hasSurfaceWeathering = false;
    world.Query<ECS::Read<WorldTransform>, ECS::Read<SurfaceWeathering>>().Each(
        [&](ECS::EntityHandle, const WorldTransform&, const SurfaceWeathering&)
        {
            hasSurfaceWeathering = true;
        });
    if (hasSurfaceWeathering)
    {
        const auto& shelters = ensureShelters();
        world.Query<ECS::Read<WorldTransform>, ECS::Read<SurfaceWeathering>>().Each(
            [&](ECS::EntityHandle target, const WorldTransform& transform, const SurfaceWeathering& surface)
            {
                UpdateSurface(world, target, transform, surface, shelters, weather, seconds);
            });
    }
    const uint64_t worldId = world.GetWorldId();
    const float* prevRain = m_LastDrivenRain.Find(worldId);
    const bool rainChanged = !prevRain || std::abs(*prevRain - weather.Rain) > 1e-5f;
    m_LastDrivenRain.InsertOrAssign(worldId, weather.Rain);
    world.Query<ECS::Read<Components::WeatherReceiver>>().Each(
        [&world, &weather, rainChanged](ECS::EntityHandle target, const Components::WeatherReceiver& receiver) {
            Drive(world, target, weather, receiver, rainChanged);
        });

    float stormIntensity = 0.0f;
    if (weather.Condition == Components::WeatherCondition::Storm)
        stormIntensity = std::clamp(0.45f + 0.55f * weather.Rain, 0.45f, 1.0f);
    else if (weather.Rain > 0.6f && weather.WindSpeed >= 10.0f)
        stormIntensity = std::clamp(((weather.Rain - 0.6f) / 0.4f) *
                                        std::min((weather.WindSpeed - 10.0f) / 6.0f, 1.0f) * 0.5f,
                                    0.0f, 0.5f);

    Mathematics::Vector3 cameraPosWS(0.0f, 10.0f, 0.0f);
    bool hasCamera = false;
    world.Query<ECS::Read<Components::Camera>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle camEnt, const Components::Camera&, const Components::WorldTransform& camXf)
        {
            if (!hasCamera && world.IsComponentEnabled(camEnt, ECS::GetComponentTypeId<Components::Camera>()))
            {
                const Mathematics::WorldPosition wp = camXf.GetPosition();
                cameraPosWS = Mathematics::Vector3(static_cast<float>(wp.X),
                                                   static_cast<float>(wp.Y),
                                                   static_cast<float>(wp.Z));
                hasCamera = true;
            }
        });

    float cloudBaseAltitudeY = 900.0f;
    bool hasCloud = false;
    world.Query<ECS::Read<Components::VolumetricClouds>>().Each(
        [&](ECS::EntityHandle cloudEnt, const Components::VolumetricClouds& clouds)
        {
            if (!hasCloud && clouds.Enabled &&
                world.IsComponentEnabled(cloudEnt, ECS::GetComponentTypeId<Components::VolumetricClouds>()))
            {
                cloudBaseAltitudeY = std::max(clouds.Altitude, 200.0f);
                hasCloud = true;
            }
        });

    LightningFeature::Get().UpdateWorld(world.GetWorldId(), seconds, stormIntensity,
                                        cameraPosWS, cloudBaseAltitudeY, 0.0f);

    if (auto* services = EngineCore::GetInstance().GetRenderServices())
    {
        const float activeRain = std::max(weather.Rain, weather.Wetness * 0.35f);
        if (activeRain > 0.01f)
        {
            auto& wc = services->EnsureFeature<Renderer::WeatherContactFeature>();
            const Renderer::ResolvedWind wind = Renderer::WindVolumeResolver::ResolveAt(
                world, cameraPosWS.x, cameraPosWS.y, cameraPosWS.z);
            Renderer::WeatherContactWorldConfig cfg{};
            cfg.maxSplashes = 256u;
            cfg.maxDrips = 256u;
            const auto& shelters = ensureShelters();
            cfg.groundY = (shelters.Map.Elevation.y > 0.0f)
                              ? shelters.Map.Elevation.x
                              : (cameraPosWS.y - 2.0f);
            cfg.windVel = {wind.VelocityX, wind.VelocityY, wind.VelocityZ};
            wc.SetWorldConfig(world.GetWorldId(), cfg);
            wc.SetWorldDripEmitters(world.GetWorldId(),
                                    Renderer::ExtractOverhangDripEmitters(shelters, cameraPosWS, 128u, 0.12f));
        }
        else if (auto* wc = services->GetFeature<Renderer::WeatherContactFeature>())
        {
            wc->ClearWorld(world.GetWorldId());
        }
    }
}
}
