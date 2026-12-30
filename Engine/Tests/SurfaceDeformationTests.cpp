#include "Engine/Rendering/Systems/SurfaceDeformationSystem.h"
#include "Engine/Weather/MultiSurfaceDeformationAbi.h"
#include "Engine/Weather/MultiSurfaceDeformationField.h"

#include "Components/Transform.h"
#include "Components/Weather/WeatherManager.h"
#include "ECS/ECSTemplates.h"
#include "Ocean/WaterRippleSimulation.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "TerrainECS/GroundDeformationBuffer.h"
#include "TerrainECS/TrampledVegetationTrails.h"

#include <gtest/gtest.h>

#include <cmath>
#include <set>
#include <tuple>
#include <vector>

using namespace GameEngine;
using GameEngine::Engine::GetSurfaceDustTint;
using GameEngine::Engine::GetSurfaceSkidTint;
using GameEngine::Engine::kSurfaceStateCount;
using GameEngine::Engine::MakeSurfaceWeatherInput;
using GameEngine::Engine::ResolveSurfaceState;
using GameEngine::Engine::SurfaceDeformationConfig;
using GameEngine::Engine::SurfaceDeformationField;
using GameEngine::Engine::SurfaceFootprintContact;
using GameEngine::Engine::SurfaceFxEvent;
using GameEngine::Engine::SurfaceFxKind;
using GameEngine::Engine::SurfaceSkidMarkSegment;
using GameEngine::Engine::SurfaceSphereContact;
using GameEngine::Engine::SurfaceStateId;
using GameEngine::Engine::SurfaceWeatherInput;
using GameEngine::Engine::SurfaceWheelContact;

TEST(SurfaceDeformation, ResolvesAllElevenStatesAndWeatherTransitions)
{
    EXPECT_EQ(static_cast<int>(SurfaceStateId::DryAsphalt), 0);
    EXPECT_EQ(static_cast<int>(SurfaceStateId::DryDirtGravel), 1);
    EXPECT_EQ(static_cast<int>(SurfaceStateId::WetPuddle), 2);
    EXPECT_EQ(static_cast<int>(SurfaceStateId::Mud), 3);
    EXPECT_EQ(static_cast<int>(SurfaceStateId::Snow), 4);
    EXPECT_EQ(static_cast<int>(SurfaceStateId::Slush), 5);
    EXPECT_EQ(static_cast<int>(SurfaceStateId::Ice), 6);
    EXPECT_EQ(static_cast<int>(SurfaceStateId::DrySand), 7);
    EXPECT_EQ(static_cast<int>(SurfaceStateId::WetSand), 8);
    EXPECT_EQ(static_cast<int>(SurfaceStateId::GrassFoliage), 9);
    EXPECT_EQ(static_cast<int>(SurfaceStateId::ShallowWater), 10);

    // Dry dirt + rain -> mud
    Components::WeatherManager rainMgr{};
    rainMgr.Condition = Components::WeatherCondition::Rain;
    rainMgr.Season = Components::WeatherSeason::Spring;
    rainMgr.Rain = 0.85f;
    rainMgr.Wetness = 0.80f;
    EXPECT_EQ(ResolveSurfaceState(MakeSurfaceWeatherInput(rainMgr, SurfaceStateId::DryDirtGravel)),
              SurfaceStateId::Mud);

    // Hollow + rain -> wet puddle
    SurfaceWeatherInput hollowRain = MakeSurfaceWeatherInput(rainMgr, SurfaceStateId::DryAsphalt);
    hollowRain.HollowDepth01 = 0.70f;
    EXPECT_EQ(ResolveSurfaceState(hollowRain), SurfaceStateId::WetPuddle);

    // Wet puddle / wet surface / slush + below freezing -> ice
    SurfaceWeatherInput frozenPuddle = hollowRain;
    frozenPuddle.TemperatureCelsius = -4.0f;
    EXPECT_EQ(ResolveSurfaceState(frozenPuddle), SurfaceStateId::Ice);

    SurfaceWeatherInput frozenSlush{};
    frozenSlush.BaseSurface = SurfaceStateId::Slush;
    frozenSlush.Wetness01 = 0.6f;
    frozenSlush.TemperatureCelsius = -2.0f;
    EXPECT_EQ(ResolveSurfaceState(frozenSlush), SurfaceStateId::Ice);

    SurfaceWeatherInput wetSlush{};
    wetSlush.BaseSurface = SurfaceStateId::Slush;
    wetSlush.Wetness01 = 0.6f;
    wetSlush.TemperatureCelsius = 2.0f;
    EXPECT_EQ(ResolveSurfaceState(wetSlush), SurfaceStateId::Slush);

    // Active snow / depth -> snow
    SurfaceWeatherInput snowIn{};
    snowIn.BaseSurface = SurfaceStateId::DryDirtGravel;
    snowIn.SnowDepthMeters = 0.14f;
    snowIn.TemperatureCelsius = -6.0f;
    EXPECT_EQ(ResolveSurfaceState(snowIn), SurfaceStateId::Snow);

    // Dry sand vs wet sand (shoreline moisture)
    SurfaceWeatherInput sand{};
    sand.BaseSurface = SurfaceStateId::DrySand;
    EXPECT_EQ(ResolveSurfaceState(sand), SurfaceStateId::DrySand);
    sand.ShorelineMoisture01 = 0.65f;
    EXPECT_EQ(ResolveSurfaceState(sand), SurfaceStateId::WetSand);

    // Grass worn by repeated passes -> dry dirt (or mud when wet)
    SurfaceWeatherInput grass{};
    grass.BaseSurface = SurfaceStateId::GrassFoliage;
    EXPECT_EQ(ResolveSurfaceState(grass), SurfaceStateId::GrassFoliage);
    grass.TrampleWear01 = 0.90f;
    EXPECT_EQ(ResolveSurfaceState(grass), SurfaceStateId::DryDirtGravel);
    grass.Wetness01 = 0.70f;
    EXPECT_EQ(ResolveSurfaceState(grass), SurfaceStateId::Mud);

    // Shallow water
    SurfaceWeatherInput water{};
    water.WaterDepthMeters = 0.18f;
    water.TemperatureCelsius = 12.0f;
    EXPECT_EQ(ResolveSurfaceState(water), SurfaceStateId::ShallowWater);
}

TEST(SurfaceDeformation, RoutesContactsAcrossGroundRipplesGrassAndSnow)
{
    SurfaceDeformationConfig cfg{};
    cfg.Resolution = 64u;
    cfg.WorldExtentMeters = 16.0f;
    cfg.SnowResolution = 64u;
    cfg.SnowWorldSizeMeters = 12.0f;
    SurfaceDeformationField field(cfg);

    // 1. Mud wheel rut -> GroundDeformationBuffer
    SurfaceWheelContact mudWheel{};
    mudWheel.StartWorld = {-2.0f, 0.0f, 0.0f};
    mudWheel.EndWorld = {2.0f, 0.0f, 0.0f};
    mudWheel.HalfWidth = 0.22f;
    mudWheel.SpeedMps = 8.0f;
    mudWheel.Slip01 = 0.35f;
    mudWheel.HasWeatherOverride = true;
    mudWheel.WeatherOverride.BaseSurface = SurfaceStateId::DryDirtGravel;
    mudWheel.WeatherOverride.Rain01 = 0.9f;
    mudWheel.WeatherOverride.Wetness01 = 0.9f;
    const auto mudRes = field.StampWheel(mudWheel);
    EXPECT_EQ(mudRes.ResolvedState, SurfaceStateId::Mud);
    EXPECT_TRUE(mudRes.GroundStamped);
    EXPECT_LT(field.GetGroundBuffer().Sample({0.0f, 0.0f}).Depth, -0.02f);

    // 2. Puddle wheel pass -> WaterRippleSimulation distortion > 0
    SurfaceWheelContact puddleWheel{};
    puddleWheel.StartWorld = {-1.0f, 0.0f, 3.0f};
    puddleWheel.EndWorld = {1.0f, 0.0f, 3.0f};
    puddleWheel.HalfWidth = 0.22f;
    puddleWheel.SpeedMps = 7.0f;
    puddleWheel.HasWeatherOverride = true;
    puddleWheel.WeatherOverride.BaseSurface = SurfaceStateId::WetPuddle;
    puddleWheel.WeatherOverride.Wetness01 = 1.0f;
    const auto puddleRes = field.StampWheel(puddleWheel);
    EXPECT_EQ(puddleRes.ResolvedState, SurfaceStateId::WetPuddle);
    EXPECT_TRUE(puddleRes.RippleDisturbed);
    field.Step(0.05f);
    EXPECT_GT(field.GetWaterRipples().PeakAmplitude(), 0.001f);

    // 3. Grass repeated passes -> TrampledVegetationTrails + wear transition to DryDirtGravel
    SurfaceWeatherInput grassWeather{};
    grassWeather.BaseSurface = SurfaceStateId::GrassFoliage;
    grassWeather.TemperatureCelsius = 18.0f;
    field.SetWeather(grassWeather);
    SurfaceFootprintContact step{};
    step.CenterWorld = {3.0f, 0.0f, -2.0f};
    step.SpeedMps = 2.0f;
    SurfaceStateId lastGrassState = SurfaceStateId::GrassFoliage;
    for (int i = 0; i < 5; ++i)
        lastGrassState = field.StampFootprint(step).ResolvedState;
    EXPECT_GT(field.GetVegetationTrails().Sample({3.0f, -2.0f}).Strength, 0.5f);
    EXPECT_EQ(lastGrassState, SurfaceStateId::DryDirtGravel);

    // 4. Snow contact -> SnowTrackField
    SurfaceSphereContact snowBall{};
    snowBall.StartWorld = {-1.5f, 0.0f, -3.0f};
    snowBall.EndWorld = {1.5f, 0.0f, -3.0f};
    snowBall.Radius = 0.35f;
    snowBall.SpeedMps = 5.0f;
    snowBall.HasWeatherOverride = true;
    snowBall.WeatherOverride.BaseSurface = SurfaceStateId::DryDirtGravel;
    snowBall.WeatherOverride.SnowDepthMeters = 0.16f;
    snowBall.WeatherOverride.TemperatureCelsius = -6.0f;
    const auto snowRes = field.StampSphere(snowBall);
    EXPECT_EQ(snowRes.ResolvedState, SurfaceStateId::Snow);
    EXPECT_TRUE(snowRes.SnowStamped);
    EXPECT_LT(field.GetSnowTrackField().SampleWorld(0.0f, -3.0f).HeightDelta, -0.01f);
}

TEST(SurfaceDeformation, MultiLapDeepeningDrySandReposeAndCarryOverFade)
{
    SurfaceDeformationConfig cfg{};
    cfg.Resolution = 64u;
    cfg.WorldExtentMeters = 24.0f;
    cfg.DefaultCarryDecayMeters = 6.0f;
    SurfaceDeformationField field(cfg);

    // Multi-lap mud rut deepens monotonically.
    SurfaceWheelContact lap{};
    lap.StartWorld = {-3.0f, 0.0f, 0.0f};
    lap.EndWorld = {3.0f, 0.0f, 0.0f};
    lap.HalfWidth = 0.25f;
    lap.HasWeatherOverride = true;
    lap.WeatherOverride.BaseSurface = SurfaceStateId::Mud;
    lap.WeatherOverride.Wetness01 = 0.9f;

    field.StampWheel(lap);
    const float depthPass1 = field.GetGroundBuffer().Sample({0.0f, 0.0f}).Depth;
    field.StampWheel(lap);
    field.StampWheel(lap);
    const float depthPass3 = field.GetGroundBuffer().Sample({0.0f, 0.0f}).Depth;
    EXPECT_LT(depthPass3, depthPass1);

    // Dry sand collapses faster than wet sand during Step().
    SurfaceDeformationField drySandField(cfg);
    SurfaceDeformationField wetSandField(cfg);
    SurfaceWheelContact sandWheel{};
    sandWheel.StartWorld = {-2.0f, 0.0f, 0.0f};
    sandWheel.EndWorld = {2.0f, 0.0f, 0.0f};
    sandWheel.HalfWidth = 0.22f;
    sandWheel.HasWeatherOverride = true;
    sandWheel.WeatherOverride.BaseSurface = SurfaceStateId::DrySand;
    drySandField.StampWheel(sandWheel);
    sandWheel.WeatherOverride.ShorelineMoisture01 = 0.8f;
    wetSandField.StampWheel(sandWheel);
    const float dryStart = std::abs(drySandField.GetGroundBuffer().Sample({0.0f, 0.0f}).Depth);
    const float wetStart = std::abs(wetSandField.GetGroundBuffer().Sample({0.0f, 0.0f}).Depth);
    for (int i = 0; i < 20; ++i)
    {
        drySandField.Step(0.1f);
        wetSandField.Step(0.1f);
    }
    const float dryRetained = std::abs(drySandField.GetGroundBuffer().Sample({0.0f, 0.0f}).Depth) / std::max(dryStart, 1e-4f);
    const float wetRetained = std::abs(wetSandField.GetGroundBuffer().Sample({0.0f, 0.0f}).Depth) / std::max(wetStart, 1e-4f);
    EXPECT_LT(dryRetained, wetRetained);

    // Carry-over from Mud onto DryAsphalt deposits fading streaks over traveled distance.
    SurfaceWheelContact mudCharge{};
    mudCharge.ActorId = 42u;
    mudCharge.StartWorld = {-4.0f, 0.0f, 4.0f};
    mudCharge.EndWorld = {-2.0f, 0.0f, 4.0f};
    mudCharge.HasWeatherOverride = true;
    mudCharge.WeatherOverride.BaseSurface = SurfaceStateId::Mud;
    mudCharge.WeatherOverride.Wetness01 = 0.9f;
    field.StampWheel(mudCharge);

    SurfaceWheelContact dryExit1 = mudCharge;
    dryExit1.StartWorld = {-2.0f, 0.0f, 4.0f};
    dryExit1.EndWorld = {2.0f, 0.0f, 4.0f};
    dryExit1.WeatherOverride.BaseSurface = SurfaceStateId::DryAsphalt;
    dryExit1.WeatherOverride.Wetness01 = 0.0f;
    const auto res1 = field.StampWheel(dryExit1);

    SurfaceWheelContact dryExit2 = dryExit1;
    dryExit2.StartWorld = {2.0f, 0.0f, 4.0f};
    dryExit2.EndWorld = {8.0f, 0.0f, 4.0f};
    const auto res2 = field.StampWheel(dryExit2);

    EXPECT_TRUE(res1.CarryOverDeposited);
    EXPECT_TRUE(res2.CarryOverDeposited);
    const auto nearTrail = field.QueryCarryOverAt(0.0f, 4.0f);
    const auto farTrail = field.QueryCarryOverAt(5.0f, 4.0f);
    EXPECT_EQ(nearTrail.SourceState, SurfaceStateId::Mud);
    EXPECT_GT(nearTrail.Coating01, farTrail.Coating01);
    EXPECT_GT(farTrail.Coating01, 0.0f);
}

TEST(SurfaceDeformation, EmitsSkidMarksWeatherWashingAndDistinctSurfaceFxTints)
{
    SurfaceDeformationConfig cfg{};
    cfg.Resolution = 64u;
    cfg.WorldExtentMeters = 24.0f;
    SurfaceDeformationField field(cfg);

    // High-slip dry asphalt -> dark rubber skid mark
    SurfaceWheelContact asphaltSkid{};
    asphaltSkid.ActorId = 7u;
    asphaltSkid.StartWorld = {-2.0f, 0.0f, 0.0f};
    asphaltSkid.EndWorld = {2.0f, 0.0f, 0.0f};
    asphaltSkid.SpeedMps = 14.0f;
    asphaltSkid.Slip01 = 0.85f;
    asphaltSkid.HasWeatherOverride = true;
    asphaltSkid.WeatherOverride.BaseSurface = SurfaceStateId::DryAsphalt;
    EXPECT_TRUE(field.StampWheel(asphaltSkid).SkidEmitted);

    // Ice -> bright white scrape mark
    SurfaceWheelContact iceScrape = asphaltSkid;
    iceScrape.ActorId = 8u;
    iceScrape.StartWorld = {-2.0f, 0.0f, 2.0f};
    iceScrape.EndWorld = {2.0f, 0.0f, 2.0f};
    iceScrape.Slip01 = 0.65f;
    iceScrape.WeatherOverride.BaseSurface = SurfaceStateId::Ice;
    iceScrape.WeatherOverride.TemperatureCelsius = -5.0f;
    EXPECT_TRUE(field.StampWheel(iceScrape).SkidEmitted);

    std::vector<SurfaceSkidMarkSegment> marks;
    ASSERT_EQ(field.GetSkidMarks().CopyActiveSegments(marks), 2u);
    EXPECT_LT(marks[0].Color.x, 0.15f); // dark rubber
    EXPECT_GT(marks[0].Heat01, 0.5f);
    EXPECT_GT(marks[1].Color.x, 0.80f); // bright ice scrape

    // Rain washes marks down faster than dry weather.
    SurfaceDeformationField dryField(cfg);
    SurfaceDeformationField rainField(cfg);
    SurfaceDeformationField snowField(cfg);
    SurfaceWeatherInput rainW{};
    rainW.Rain01 = 1.0f;
    rainW.Wetness01 = 1.0f;
    rainField.SetWeather(rainW);
    SurfaceWeatherInput snowW{};
    snowW.Snow01 = 1.0f;
    snowW.SnowDepthMeters = 0.2f;
    snowW.TemperatureCelsius = -6.0f;
    snowField.SetWeather(snowW);

    asphaltSkid.WeatherOverride.BaseSurface = SurfaceStateId::Mud;
    asphaltSkid.WeatherOverride.Wetness01 = 0.8f;
    dryField.StampWheel(asphaltSkid);
    rainField.StampWheel(asphaltSkid);
    snowField.StampWheel(asphaltSkid);

    for (int i = 0; i < 10; ++i)
    {
        dryField.Step(0.5f);
        rainField.Step(0.5f);
        snowField.Step(0.5f);
    }
    std::vector<SurfaceSkidMarkSegment> dryMarks, rainMarks, snowMarks;
    ASSERT_EQ(dryField.GetSkidMarks().CopyActiveSegments(dryMarks), 1u);
    ASSERT_EQ(rainField.GetSkidMarks().CopyActiveSegments(rainMarks), 1u);
    ASSERT_EQ(snowField.GetSkidMarks().CopyActiveSegments(snowMarks), 1u);
    EXPECT_LT(rainMarks[0].Opacity, dryMarks[0].Opacity);
    EXPECT_LT(snowMarks[0].Opacity, dryMarks[0].Opacity);

    // Distinct dust/spray RGB tint across all 11 surface states.
    std::set<std::tuple<int, int, int>> uniqueTints;
    for (uint32 i = 0u; i < kSurfaceStateCount; ++i)
    {
        const auto s = static_cast<SurfaceStateId>(i);
        const auto& tint = GetSurfaceDustTint(s);
        uniqueTints.emplace(static_cast<int>(std::round(tint.Color.x * 100.0f)),
                            static_cast<int>(std::round(tint.Color.y * 100.0f)),
                            static_cast<int>(std::round(tint.Color.z * 100.0f)));
        EXPECT_GT(tint.EmissionScale, 0.0f);
        EXPECT_GT(GetSurfaceSkidTint(s).BaseOpacity, 0.0f);
    }
    EXPECT_EQ(uniqueTints.size(), kSurfaceStateCount);

    // FX events emitted across mud, puddle, dirt/gravel, asphalt skid, and snow.
    SurfaceDeformationField fxField(cfg);
    auto stampState = [&](SurfaceStateId base, float rain, float snowDepth, float temp, float slip)
    {
        SurfaceWheelContact c{};
        c.StartWorld = {-1.0f, 0.0f, 0.0f};
        c.EndWorld = {1.0f, 0.0f, 0.0f};
        c.SpeedMps = 12.0f;
        c.Slip01 = slip;
        c.HasWeatherOverride = true;
        c.WeatherOverride.BaseSurface = base;
        c.WeatherOverride.Rain01 = rain;
        c.WeatherOverride.Wetness01 = rain;
        c.WeatherOverride.SnowDepthMeters = snowDepth;
        c.WeatherOverride.TemperatureCelsius = temp;
        fxField.StampWheel(c);
    };
    stampState(SurfaceStateId::DryDirtGravel, 0.9f, 0.0f, 15.0f, 0.4f); // MudSplatter
    stampState(SurfaceStateId::WetPuddle, 1.0f, 0.0f, 15.0f, 0.2f);     // WaterSplash
    stampState(SurfaceStateId::DryDirtGravel, 0.0f, 0.0f, 20.0f, 0.4f); // GravelSpray
    stampState(SurfaceStateId::DryAsphalt, 0.0f, 0.0f, 20.0f, 0.8f);    // RubberSkid
    stampState(SurfaceStateId::DryDirtGravel, 0.0f, 0.16f, -6.0f, 0.4f); // SnowRoosterTail

    std::vector<SurfaceFxEvent> fx;
    EXPECT_EQ(fxField.DrainFxEvents(fx), 5u);
    EXPECT_EQ(fx[0].Kind, SurfaceFxKind::MudSplatter);
    EXPECT_EQ(fx[1].Kind, SurfaceFxKind::WaterSplash);
    EXPECT_EQ(fx[2].Kind, SurfaceFxKind::GravelSpray);
    EXPECT_EQ(fx[3].Kind, SurfaceFxKind::RubberSkid);
    EXPECT_EQ(fx[4].Kind, SurfaceFxKind::SnowRoosterTail);
}

TEST(SurfaceDeformation, FlatCAbiMatchesNativeBehaviorAndSkidReadback)
{
    EXPECT_EQ(ge_surface_abi_version(), GE_SURFACE_ABI_VERSION);
    GeSurfaceConfig cfg = ge_surface_default_config();
    cfg.resolution = 64u;
    cfg.worldExtentMeters = 16.0f;
    cfg.snowResolution = 64u;
    cfg.snowWorldSizeMeters = 12.0f;
    GeSurfaceFieldHandle* handle = ge_surface_create(&cfg);
    ASSERT_NE(handle, nullptr);

    GeSurfaceWeatherInput mudWeather{};
    mudWeather.baseSurface = GE_SURFACE_DRY_DIRT_GRAVEL;
    mudWeather.rain01 = 0.95f;
    mudWeather.wetness01 = 0.95f;
    mudWeather.temperatureCelsius = 14.0f;
    EXPECT_EQ(ge_surface_resolve_state(&mudWeather), GE_SURFACE_MUD);
    ge_surface_set_weather(handle, &mudWeather);

    GeSurfaceWheelContact wheel{};
    wheel.startX = -2.0f;
    wheel.endX = 2.0f;
    wheel.halfWidth = 0.2f;
    wheel.wheelRadius = 0.35f;
    wheel.loadScale = 1.0f;
    wheel.slip01 = 0.6f;
    wheel.speedMps = 10.0f;
    wheel.actorId = 99u;

    GeSurfaceContactResult cRes{};
    ASSERT_EQ(ge_surface_stamp_wheel(handle, &wheel, &cRes), 1);
    EXPECT_EQ(cRes.resolvedState, GE_SURFACE_MUD);
    EXPECT_EQ(cRes.groundStamped, 1u);
    EXPECT_EQ(cRes.skidEmitted, 1u);

    ge_surface_step(handle, 0.05f);

    GeSurfaceSample sample{};
    ASSERT_EQ(ge_surface_query(handle, 0.0f, 0.0f, &sample), 1);
    EXPECT_EQ(sample.state, GE_SURFACE_MUD);
    EXPECT_LT(sample.groundDepth, -0.02f);

    GeSurfaceSkidMarkSegment marks[4]{};
    const uint32_t copied = ge_surface_copy_skid_marks(handle, marks, 4u);
    ASSERT_EQ(copied, 1u);
    EXPECT_EQ(marks[0].surface, GE_SURFACE_MUD);
    EXPECT_FLOAT_EQ(marks[0].colorR, GetSurfaceSkidTint(SurfaceStateId::Mud).Color.x);

    GeSurfaceSkidMarkSegment drained[4]{};
    EXPECT_EQ(ge_surface_drain_skid_marks(handle, drained, 4u), 1u);
    EXPECT_EQ(ge_surface_drain_skid_marks(handle, drained, 4u), 0u);

    GeSurfaceFxEvent fx[8]{};
    ASSERT_GE(ge_surface_drain_fx(handle, fx, 8u), 1u);
    EXPECT_EQ(fx[0].kind, GE_SURFACE_FX_MUD_SPLATTER);
    EXPECT_FLOAT_EQ(fx[0].tintR, GetSurfaceDustTint(SurfaceStateId::Mud).Color.x);

    GeSurfaceRgb rgb{};
    float emit = 0.0f;
    ASSERT_EQ(ge_surface_get_dust_tint(GE_SURFACE_DRY_SAND, &rgb, &emit), 1);
    EXPECT_FLOAT_EQ(rgb.r, GetSurfaceDustTint(SurfaceStateId::DrySand).Color.x);

    GeSurfaceSnapshot snap{};
    ASSERT_EQ(ge_surface_get_snapshot(handle, &snap), 1);
    EXPECT_EQ(snap.activeSkidMarkCount, 1u);
    EXPECT_EQ(snap.groundResolution, 64u);

    std::vector<GeSurfaceRgba> texels(64u * 64u);
    EXPECT_EQ(ge_surface_copy_ground_texels(handle, texels.data(), 64u * 64u), 64u * 64u);
    std::vector<uint8_t> rippleRgba(64u * 64u * 4u);
    EXPECT_EQ(ge_surface_copy_ripple_rgba8(handle, rippleRgba.data(), static_cast<uint32_t>(rippleRgba.size())),
              static_cast<uint32_t>(rippleRgba.size()));

    ge_surface_destroy(handle);
}

TEST(SurfaceDeformation, EcsSystemUpdatesVehiclesCharactersAndDynamicBodies)
{
    ECS::World world;
    Components::WeatherManager weather{};
    weather.Condition = Components::WeatherCondition::Rain;
    weather.Rain = 0.9f;
    weather.Wetness = 0.9f;
    world.Create(weather);

    // Wheeled vehicle moving forward
    Components::PhysicsBody vBody{};
    vBody.motionType = Physics::MotionType::Dynamic;
    vBody.mass = 1200.0f;
    vBody.linearVelocityZ = 10.0f;
    Components::WheeledVehicle veh{};
    veh.wheelCount = 4u;
    veh.speedMps = 10.0f;
    veh.handBrake = 0.5f;
    Components::WorldTransform vXf{};
    vXf.Position = {0.0, 0.8, 0.0};
    auto vehEntity = world.Create(vBody, veh, vXf);

    // Walking character
    Components::CharacterController cc{};
    cc.mass = 75.0f;
    Components::WorldTransform cXf{};
    cXf.Position = {4.0, 0.9, 0.0};
    auto charEntity = world.Create(cc, cXf);

    // Dynamic rigid-body sphere
    Components::PhysicsBody sBody{};
    sBody.motionType = Physics::MotionType::Dynamic;
    sBody.mass = 12.0f;
    sBody.linearVelocityX = 3.0f;
    Components::SphereColliderShape sphere{};
    sphere.radius = 0.35f;
    Components::WorldTransform sXf{};
    sXf.Position = {-4.0, 0.35, 0.0};
    auto sphereEntity = world.Create(sBody, sphere, sXf);

    Engine::Renderer::SurfaceDeformationSystem system(nullptr);
    EXPECT_FALSE(system.IsWorldEnabled(world.GetWorldId()));

    SurfaceDeformationConfig cfg{};
    cfg.Resolution = 128u;
    cfg.WorldExtentMeters = 24.0f;
    auto& field = system.EnableWorld(world.GetWorldId(), cfg);

    system.StepWorld(world, 0.05f);
    vehEntity.GetForWrite<Components::WorldTransform>()->Position = {0.0, 0.8, 1.5};
    charEntity.GetForWrite<Components::WorldTransform>()->Position = {4.0, 0.9, 0.9};
    sphereEntity.GetForWrite<Components::WorldTransform>()->Position = {-2.5, 0.35, 0.0};
    system.StepWorld(world, 0.05f);

    std::vector<SurfaceFxEvent> fx;
    EXPECT_GT(system.ConsumeFxEvents(world.GetWorldId(), fx), 0u);
    EXPECT_GT(field.GetSkidMarks().GetActiveCount(), 0u);
    // Front-right wheel sweeps x = 0.9, z in [1.6, 3.1]; rear-right sweeps x = 0.9, z in [-1.6, -0.1].
    EXPECT_LT(field.GetGroundBuffer().Sample({0.9f, 2.2f}).Depth, -0.02f);
    EXPECT_LT(field.GetGroundBuffer().Sample({0.9f, -0.8f}).Depth, -0.02f);
    // Dynamic sphere sweeps z = 0.0, x in [-4.0, -2.5].
    EXPECT_LT(field.GetGroundBuffer().Sample({-3.2f, 0.0f}).Depth, -0.02f);
    EXPECT_GT(field.GetSnapshot().StateContactCounts[static_cast<uint32>(SurfaceStateId::Mud)], 0u);
}
