#include "DebugServer/SplatDemo/StormMeadowSceneBuilder.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/GaussianSplatRenderer.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/Ocean.h"
#include "Components/Rendering/PostProcessEffects/BloomEffect.h"
#include "Components/Rendering/PostProcessEffects/HeightFogEffect.h"
#include "Components/Rendering/PostProcessEffects/VignetteEffect.h"
#include "Components/Rendering/PostProcessEffects/VolumetricClouds.h"
#include "Components/Rendering/PostProcessEffects/VolumetricCloudsPresets.h"
#include "Components/Rendering/PostProcessVolume.h"
#include "Components/Rendering/SkyEnvironment.h"
#include "Components/Rendering/WindVolume.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

constexpr std::string_view kOceanName = "StormMeadow_Ocean";
constexpr std::string_view kSunName = "StormMeadow_Sun";
constexpr std::string_view kSkyName = "StormMeadow_Sky";
constexpr std::string_view kAtmosphereName = "StormMeadow_Atmosphere";
constexpr std::string_view kWindName = "StormMeadow_Wind";

ECS::EntityHandle FindEntityByName(ECS::World& world, std::string_view targetName)
{
    ECS::EntityHandle found{};
    world.Query<ECS::Read<Components::Name>>()
        .Each([&](ECS::EntityHandle e, const Components::Name& name)
              {
                  if (!found.IsValid() && name.View() == targetName)
                      found = e;
              });
    return found;
}

Mathematics::Quaternion MakeDirectionRotationLH(const Mathematics::Vector3& forwardDir)
{
    const Mathematics::Vector3 f = forwardDir.NormalizeOr({0.0f, -0.2f, -0.98f});
    const Mathematics::Vector3 worldUp{0.0f, 1.0f, 0.0f};
    const Mathematics::Vector3 r = Mathematics::Vector3::Cross(worldUp, f).NormalizeOr({1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 u = Mathematics::Vector3::Cross(f, r).NormalizeOr(worldUp);
    const glm::mat3 basis(glm::vec3(r.x, r.y, r.z), glm::vec3(u.x, u.y, u.z), glm::vec3(f.x, f.y, f.z));
    return Mathematics::Quaternion(glm::quat_cast(basis));
}

void ApplyWindSync(ECS::World& world, float32 windStrength)
{
    const float32 clampedWind = std::clamp(windStrength, 0.0f, 4.0f);

    const ECS::EntityHandle windEntity = FindEntityByName(world, kWindName);
    if (windEntity.IsValid())
    {
        if (auto* wv = world.GetComponentForWrite<Components::WindVolume>(windEntity))
        {
            wv->Speed = 12.0f * clampedWind;
            wv->Turbulence = std::clamp(0.28f + 0.28f * clampedWind, 0.1f, 1.0f);
        }
    }

    const ECS::EntityHandle oceanEntity = FindEntityByName(world, kOceanName);
    if (oceanEntity.IsValid())
    {
        if (auto* oceanRenderer = world.GetComponentForWrite<Components::OceanRenderer>(oceanEntity))
        {
            oceanRenderer->GlobalWindSpeed = 6.0f + 14.0f * clampedWind;
            oceanRenderer->GlobalWindTurbulence = std::clamp(0.18f + 0.14f * clampedWind, 0.05f, 0.85f);
        }
        if (auto* spectrum = world.GetComponentForWrite<Components::OceanWaveSpectrum>(oceanEntity))
        {
            spectrum->WindSpeed = 6.0f + 14.0f * clampedWind;
            spectrum->Multiplier = std::clamp(0.65f + 0.45f * clampedWind, 0.25f, 2.5f);
        }
    }
}

void DisableCompetingDefaultSceneEntities(ECS::World& world)
{
    std::vector<ECS::EntityHandle> toDestroy;
    world.Query<ECS::Read<Components::Name>>()
        .Each([&](ECS::EntityHandle e, const Components::Name& name)
              {
                  const std::string_view v = name.View();
                  if (v == "Ground" || v == "Sphere" || v == "Mirror Sphere" ||
                      v == "Directional Light" || v == "Sky Environment" || v == "Post Process Volume")
                  {
                      toDestroy.push_back(e);
                  }
              });
    for (ECS::EntityHandle e : toDestroy)
    {
        if (world.IsValid(e))
            world.DestroyEntity(e);
    }
}

} // namespace

ECS::EntityHandle FindStormMeadowSplatsEntity(ECS::World& world)
{
    return FindEntityByName(world, kStormMeadowSplatsName);
}

bool ClearStormMeadowScene(ECS::World& world)
{
    std::vector<ECS::EntityHandle> toDestroy;
    world.Query<ECS::Read<Components::Name>>()
        .Each([&](ECS::EntityHandle e, const Components::Name& name)
              {
                  const std::string_view v = name.View();
                  if (v == kStormMeadowRootName || v.starts_with("StormMeadow_"))
                      toDestroy.push_back(e);
              });
    for (ECS::EntityHandle e : toDestroy)
    {
        if (world.IsValid(e))
            world.DestroyEntity(e);
    }
    return !toDestroy.empty();
}

StormMeadowSpawnResult SpawnStormMeadowScene(ECS::World& world, const StormMeadowConfig& rawConfig)
{
    ClearStormMeadowScene(world);
    DisableCompetingDefaultSceneEntities(world);

    StormMeadowConfig cfg = rawConfig;
    cfg.SplatCount = std::clamp(cfg.SplatCount, 1024u, 6000000u);
    cfg.WindStrength = std::clamp(cfg.WindStrength, 0.0f, 4.0f);
    cfg.AnimationSpeed = std::clamp(cfg.AnimationSpeed, 0.0f, 4.0f);
    cfg.AtmosphericFogStrength = std::clamp(cfg.AtmosphericFogStrength, 0.0f, 2.0f);
    cfg.SunRimStrength = std::clamp(cfg.SunRimStrength, 0.0f, 4.0f);
    cfg.DuneHeightScale = std::clamp(cfg.DuneHeightScale, 0.2f, 3.0f);
    cfg.DustIntensity = std::clamp(cfg.DustIntensity, 0.0f, 3.0f);

    StormMeadowSpawnResult result{};
    result.SplatCount = cfg.SplatCount;

    // 1. Root organizer entity.
    const ECS::EntityHandle root = world.CreateEntity();
    world.AddComponentImmediate(root, Components::MakeName(std::string(kStormMeadowRootName)));
    world.AddComponentImmediate(root, Components::Transform{});
    world.AddComponentImmediate(root, Components::WorldTransform{});
    result.RootEntity = root;

    // 2. Low-angle storm horizon sun breaking through clouds over the sea (+Z horizon).
    // Toward-sun direction sits slightly left-of-center and ~7.5 deg above the ocean horizon
    // so grass crests catch dramatic golden-chartreuse rim light and the sea shows a broad silver sun path.
    const Mathematics::Vector3 towardSun = Mathematics::Vector3{-0.04f, 0.13f, 0.991f}.Normalize();
    const Mathematics::Vector3 sunShineDir{-towardSun.x, -towardSun.y, -towardSun.z};
    const ECS::EntityHandle sunEntity = world.CreateEntity();
    world.AddComponentImmediate(sunEntity, Components::MakeName(std::string(kSunName)));
    world.AddComponentImmediate(
        sunEntity, Components::Transform::FromTRS(
                       Mathematics::WorldPosition(0.0, 40.0, 0.0),
                       MakeDirectionRotationLH(sunShineDir),
                       Mathematics::Vector3{1.0f, 1.0f, 1.0f}));
    world.AddComponentImmediate(sunEntity, Components::WorldTransform{});

    Components::Light sunLight{};
    sunLight.Type = Components::LightType::Directional;
    sunLight.Color[0] = 1.0f;
    sunLight.Color[1] = 0.97f;
    sunLight.Color[2] = 0.90f;
    sunLight.Intensity = 65000.0f;
    sunLight.IntensityUnit = Components::LightUnit::Lux;
    sunLight.CastsLight = true;
    sunLight.CastsShadows = true;
    sunLight.CascadeCount = 4u;
    sunLight.ShadowAngularDiameter = 2.5f;
    world.AddComponentImmediate(sunEntity, sunLight);
    result.SunEntity = sunEntity;

    // 3. Moody coastal storm sky linked to the low-angle sun.
    const ECS::EntityHandle skyEntity = world.CreateEntity();
    world.AddComponentImmediate(skyEntity, Components::MakeName(std::string(kSkyName)));
    world.AddComponentImmediate(skyEntity, Components::Parent{root});
    world.AddComponentImmediate(skyEntity, Components::Transform{});
    world.AddComponentImmediate(skyEntity, Components::WorldTransform{});

    Components::SkyEnvironment sky{};
    sky.Mode = Components::SkyMode::Physical;
    sky.AutoSunMoon = false;
    sky.AnimateTimeOfDay = false;
    sky.TimeOfDayDrivesSunLight = false;
    sky.SunLight = sunEntity;
    sky.SunDirOverride[0] = towardSun.x;
    sky.SunDirOverride[1] = towardSun.y;
    sky.SunDirOverride[2] = towardSun.z;
    sky.ShowSun = true;
    sky.SunSize = 5.5f;
    sky.SkyExposureTrim = 0.20f;
    sky.IblIntensity = 1.15f;
    sky.AmbientTintSky = ColorLinear{0.78f, 0.82f, 0.86f};
    sky.AmbientTintEquator = ColorLinear{0.88f, 0.89f, 0.86f};
    sky.AmbientTintGround = ColorLinear{0.58f, 0.62f, 0.54f};
    world.AddComponentImmediate(skyEntity, sky);
    result.SkyEntity = skyEntity;

    // 4. Native Lucia choppy storm Ocean at sea level (y = 0) stretching to the horizon.
    const ECS::EntityHandle oceanEntity = world.CreateEntity();
    world.AddComponentImmediate(oceanEntity, Components::MakeName(std::string(kOceanName)));
    world.AddComponentImmediate(oceanEntity, Components::Parent{root});
    world.AddComponentImmediate(oceanEntity, Components::Transform{});
    world.AddComponentImmediate(oceanEntity, Components::WorldTransform{});

    Components::OceanSurface oceanSurface{};
    oceanSurface.DeepColor = ColorLinear{0.022f, 0.030f, 0.038f, 1.0f};
    oceanSurface.FoamColor = ColorLinear{0.88f, 0.90f, 0.91f, 1.0f};
    oceanSurface.ChoppyScale = 1.50f;
    oceanSurface.FresnelPower = 3.8f;
    oceanSurface.ReflectionStrength = 1.0f;
    oceanSurface.SubsurfaceStrength = 0.16f;
    oceanSurface.FoamAmount = 1.55f;
    oceanSurface.FoamFadeRate = 0.50f;
    oceanSurface.WaveFoamCoverage = 0.44f;
    oceanSurface.WaveFoamStrength = 1.15f;
    oceanSurface.FoamScale = 5.5f;
    oceanSurface.Spray = false;
    world.AddComponentImmediate(oceanEntity, oceanSurface);

    Components::OceanRenderer oceanRenderer{};
    oceanRenderer.QualityOverride = 2u;
    oceanRenderer.LodCount = 7u;
    oceanRenderer.GlobalWindSpeed = 6.0f + 14.0f * cfg.WindStrength;
    oceanRenderer.GlobalWindDirection = 34.0f;
    oceanRenderer.GlobalWindTurbulence = std::clamp(0.18f + 0.14f * cfg.WindStrength, 0.05f, 0.85f);
    world.AddComponentImmediate(oceanEntity, oceanRenderer);

    Components::OceanWaveSpectrum spectrum{};
    spectrum.WindSpeed = oceanRenderer.GlobalWindSpeed;
    spectrum.WindDirectionDegrees = 34.0f;
    spectrum.Turbulence = oceanRenderer.GlobalWindTurbulence;
    spectrum.Multiplier = std::clamp(0.65f + 0.45f * cfg.WindStrength, 0.25f, 2.5f);
    spectrum.Chop = 1.55f;
    world.AddComponentImmediate(oceanEntity, spectrum);
    result.OceanEntity = oceanEntity;

    // 5. Global PostProcessVolume: dramatic VolumetricClouds storm ceiling + coastal HeightFog + Bloom + Vignette.
    const ECS::EntityHandle atmoEntity = world.CreateEntity();
    world.AddComponentImmediate(atmoEntity, Components::MakeName(std::string(kAtmosphereName)));
    world.AddComponentImmediate(atmoEntity, Components::Parent{root});
    world.AddComponentImmediate(atmoEntity, Components::Transform{});
    world.AddComponentImmediate(atmoEntity, Components::WorldTransform{});

    Components::PostProcessVolume ppVol{};
    ppVol.IsGlobal = true;
    ppVol.Priority = 120;
    ppVol.Weight = 1.0f;
    world.AddComponentImmediate(atmoEntity, ppVol);

    Components::VolumetricClouds clouds{};
    Components::ApplyVolumetricCloudsPreset(clouds, Components::VolumetricCloudsPreset::BrokenCeiling);
    clouds.Enabled = true;
    clouds.Quality = Components::VolumetricCloudsQuality::High;
    clouds.Altitude = 680.0f;
    clouds.Thickness = 1200.0f;
    clouds.CloudScale = 0.14f;
    clouds.DensityMultiplier = 1.15f;
    clouds.DensityOffset = -2.4f;
    clouds.LightAbsorptionThroughCloud = 1.25f;
    clouds.LightAbsorptionTowardSun = 1.20f;
    clouds.DarknessThreshold = 0.16f;
    clouds.ForwardScattering = 0.88f;
    clouds.BaseBrightness = 0.78f;
    clouds.BaseSpeed = 0.42f;
    clouds.DetailSpeed = 0.72f;
    world.AddComponentImmediate(atmoEntity, clouds);

    Components::HeightFogEffect fog{};
    fog.Enabled = true;
    fog.Intensity = 0.72f;
    fog.Density = 0.45f;
    fog.MaxOpacity = 0.68f;
    fog.DistanceFogEnabled = true;
    fog.MinDistance = 48.0f;
    fog.SmoothLength = 95.0f;
    fog.MaxDistance = 360.0f;
    fog.HeightFogEnabled = true;
    fog.BaseHeight = 0.0f;
    fog.TransitionLength = 28.0f;
    fog.ColorMode = Components::HeightFogColorMode::SkyHorizon;
    fog.Emissive[0] = 0.24f;
    fog.Emissive[1] = 0.27f;
    fog.Emissive[2] = 0.26f;
    fog.SkyEnabled = true;
    fog.SkyFillStart = 0.0f;
    fog.SkyFillEnd = 0.09f;
    world.AddComponentImmediate(atmoEntity, fog);

    Components::BloomEffect bloom{};
    bloom.Enabled = true;
    bloom.Threshold = 0.85f;
    bloom.Knee = 0.35f;
    bloom.Intensity = 0.32f;
    bloom.Radius = 3.2f;
    bloom.Scatter = 0.58f;
    world.AddComponentImmediate(atmoEntity, bloom);

    Components::VignetteEffect vignette{};
    vignette.Enabled = true;
    vignette.Intensity = 0.32f;
    vignette.Smoothness = 0.28f;
    vignette.Rounded = false;
    world.AddComponentImmediate(atmoEntity, vignette);
    result.AtmosphereEntity = atmoEntity;

    // 6. Global WindVolume shared by the 3M procedural splats, ocean, and clouds.
    const ECS::EntityHandle windEntity = world.CreateEntity();
    world.AddComponentImmediate(windEntity, Components::MakeName(std::string(kWindName)));
    world.AddComponentImmediate(windEntity, Components::Parent{root});
    world.AddComponentImmediate(windEntity, Components::Transform{});
    world.AddComponentImmediate(windEntity, Components::WorldTransform{});

    Components::WindVolume wind{};
    wind.IsGlobal = true;
    wind.Priority = 100;
    wind.Weight = 1.0f;
    wind.DirectionX = 0.82f;
    wind.DirectionY = 0.0f;
    wind.DirectionZ = 0.57f;
    wind.Speed = 12.0f * cfg.WindStrength;
    wind.Turbulence = std::clamp(0.28f + 0.28f * cfg.WindStrength, 0.1f, 1.0f);
    wind.GustFrequency = 0.65f;
    wind.GustScale = 58.0f;
    wind.RainAmount = 0.0f;
    world.AddComponentImmediate(windEntity, wind);
    result.WindEntity = windEntity;

    // 7. 3,000,000 Procedural Gaussian Splats (dunes, wind-swept grass, blowing dust, drifting seeds).
    const ECS::EntityHandle splatsEntity = world.CreateEntity();
    world.AddComponentImmediate(splatsEntity, Components::MakeName(std::string(kStormMeadowSplatsName)));
    world.AddComponentImmediate(splatsEntity, Components::Parent{root});
    world.AddComponentImmediate(
        splatsEntity, Components::Transform::FromTRS(
                          Mathematics::WorldPosition(0.0, 0.0, 0.0),
                          Mathematics::Quaternion::Identity(),
                          Mathematics::Vector3{1.0f, 1.0f, 1.0f}));
    world.AddComponentImmediate(splatsEntity, Components::WorldTransform{});

    Components::GaussianSplatRenderer splat{};
    splat.SourceMode = Components::GaussianSplatSourceMode::Procedural;
    splat.SetProceduralGeneratorShader(kStormMeadowGeneratorShader);
    splat.SetModifierShader(kStormMeadowModifierShader);
    splat.ProceduralSplatCount = cfg.SplatCount;
    splat.ProceduralSeed = cfg.Seed;
    splat.Visible = true;
    splat.OpacityScale = 1.0f;
    splat.NearZ = 0.1f;
    splat.MaxShDegree = 0u;
    splat.WindStrength = cfg.WindStrength;
    splat.AnimationSpeed = cfg.AnimationSpeed;
    splat.AtmosphericFogStrength = cfg.AtmosphericFogStrength;
    splat.SunRimStrength = cfg.SunRimStrength;
    splat.ModifierParam0 = cfg.DuneHeightScale;
    splat.ModifierParam1 = cfg.DustIntensity;
    world.AddComponentImmediate(splatsEntity, splat);
    result.SplatsEntity = splatsEntity;

    return result;
}

bool UpdateStormMeadowParams(ECS::World& world, const StormMeadowConfig& cfg)
{
    const ECS::EntityHandle splatsEntity = FindStormMeadowSplatsEntity(world);
    if (!splatsEntity.IsValid())
        return false;

    auto* splat = world.GetComponentForWrite<Components::GaussianSplatRenderer>(splatsEntity);
    if (!splat)
        return false;

    splat->ProceduralSplatCount = std::clamp(cfg.SplatCount, 1024u, 6000000u);
    splat->ProceduralSeed = cfg.Seed;
    splat->WindStrength = std::clamp(cfg.WindStrength, 0.0f, 4.0f);
    splat->AnimationSpeed = std::clamp(cfg.AnimationSpeed, 0.0f, 4.0f);
    splat->AtmosphericFogStrength = std::clamp(cfg.AtmosphericFogStrength, 0.0f, 2.0f);
    splat->SunRimStrength = std::clamp(cfg.SunRimStrength, 0.0f, 4.0f);
    splat->ModifierParam0 = std::clamp(cfg.DuneHeightScale, 0.2f, 3.0f);
    splat->ModifierParam1 = std::clamp(cfg.DustIntensity, 0.0f, 3.0f);

    ApplyWindSync(world, splat->WindStrength);
    return true;
}

void DisableCompetingDefaultSceneEntities(ECS::World& world)
{
    std::vector<ECS::EntityHandle> toDestroy;
    world.Query<ECS::Read<Components::Name>>()
        .Each([&](ECS::EntityHandle e, const Components::Name& name)
              {
                  const std::string_view v = name.View();
                  if (v == "Ground" || v == "Sphere" || v == "Mirror Sphere" ||
                      v == "Directional Light" || v == "Sky Environment" || v == "Post Process Volume")
                  {
                      toDestroy.push_back(e);
                  }
              });
    for (ECS::EntityHandle e : toDestroy)
    {
        if (world.IsValid(e))
            world.DestroyEntity(e);
    }
}

} // namespace GameEngine::Editor
