#include "Components/Weather/WeatherManager.h"
#include "Components/Weather/WeatherReceiver.h"
#include "Components/Rendering/Particles.h"
#include "Components/Rendering/PostProcessEffects/VolumetricFogEffect.h"
#include "Engine/Weather/WeatherSystem.h"
#include "ECS/ECSTemplates.h"
#include "Scene/SceneIO.h"
#include "TestTempDir.h"

#include <gtest/gtest.h>

using namespace GameEngine;

TEST(WeatherManager, CrossesNewYearAndBlendsFromTheCurrentWeather)
{
    ECS::World world;
    Components::WeatherManager manager{};
    manager.DayOfYear = 365;
    manager.TimeOfDayHours = 23.0;
    manager.DayLengthSeconds = 24;
    manager.Condition = Components::WeatherCondition::Rain;
    manager.TransitionSeconds = 4;
    auto entity = world.Create(manager);
    Engine::WeatherSystem system;
    system.Update(world, 2);
    const auto* weather = entity.Get<Components::WeatherManager>();
    EXPECT_EQ(weather->DayOfYear, 1);
    EXPECT_EQ(weather->TimeOfDayHours, 1);
    EXPECT_EQ(weather->Season, Components::WeatherSeason::Winter);
    EXPECT_FLOAT_EQ(weather->Rain, 0.5f);
    entity.GetForWrite<Components::WeatherManager>()->Condition = Components::WeatherCondition::Snow;
    system.Update(world, 2);
    EXPECT_FLOAT_EQ(weather->Rain, 0.25f);
    EXPECT_FLOAT_EQ(weather->Snow, 0.5f);
}

TEST(WeatherManager, DrivesOnlyConnectedFogAndParticleEmitters)
{
    ECS::World world;
    Components::WeatherManager manager{};
    manager.Condition = Components::WeatherCondition::Hail;
    manager.TransitionSeconds = 0;
    world.Create(manager);
    Components::WeatherReceiver receiver{};
    receiver.Particles = Components::WeatherParticleKind::Snow;
    auto linked = world.Create(receiver, Components::VolumetricFogEffect{}, Components::ParticleEmitter3D{});
    auto independent = world.Create(Components::VolumetricFogEffect{});
    Engine::WeatherSystem system;
    system.Update(world, 0);
    EXPECT_FALSE(linked.Get<Components::ParticleEmitter3D>()->Emitting);
    EXPECT_GT(linked.Get<Components::VolumetricFogEffect>()->Intensity, 0);
    EXPECT_NE(linked.Get<Components::VolumetricFogEffect>()->Intensity, independent.Get<Components::VolumetricFogEffect>()->Intensity);
    linked.GetForWrite<Components::WeatherReceiver>()->Particles = Components::WeatherParticleKind::Hail;
    system.Update(world, 0);
    EXPECT_TRUE(linked.Get<Components::ParticleEmitter3D>()->Emitting);
}


TEST(WeatherManager, SavedSceneResumesTheTransitionAndDriesAfterRain)
{
    const TestUtils::ScopedTempDir directory(TestUtils::MakeUniqueTempDirectory("weather_scene"));
    const auto path = directory.Path() / "weather.scene";
    ECS::World source;
    Components::WeatherManager manager{};
    manager.Condition = Components::WeatherCondition::Rain;
    manager.TransitionSeconds = 4;
    manager.DryingSeconds = 10;
    auto entity = source.Create(manager);
    Engine::WeatherSystem system;
    system.Update(source, 1);
    ASSERT_FLOAT_EQ(entity.Get<Components::WeatherManager>()->Wetness, 0.25f);
    ASSERT_TRUE(Scene::WriteSceneFile(source, path));
    ECS::World loaded;
    ASSERT_TRUE(Scene::ReadSceneInto(loaded, path, {}));
    const auto active = Engine::WeatherSystem::FindManager(loaded);
    ASSERT_TRUE(active.IsValid());
    system.Update(loaded, 3);
    auto* weather = loaded.GetComponentForWrite<Components::WeatherManager>(active);
    EXPECT_FLOAT_EQ(weather->Rain, 1);
    EXPECT_FLOAT_EQ(weather->Wetness, 1);
    weather->Condition = Components::WeatherCondition::Clear;
    weather->TransitionSeconds = 0;
    system.Update(loaded, 2);
    EXPECT_FLOAT_EQ(weather->Rain, 0);
    EXPECT_FLOAT_EQ(weather->Wetness, 0.8f);
}

TEST(WeatherManager, CalendarUsesMeteorologicalSeasonsInBothHemispheres)
{
    ECS::World world;
    auto entity = world.Create(Components::WeatherManager{});
    Engine::WeatherSystem system;
    auto* weather = entity.GetForWrite<Components::WeatherManager>();
    for (const auto& [day, season] : {std::pair{60, Components::WeatherSeason::Spring},
                                      std::pair{152, Components::WeatherSeason::Summer},
                                      std::pair{244, Components::WeatherSeason::Autumn},
                                      std::pair{335, Components::WeatherSeason::Winter}})
    {
        weather->DayOfYear = day;
        weather->SouthernHemisphere = false;
        system.Update(world, 0);
        EXPECT_EQ(weather->Season, season);
        weather->SouthernHemisphere = true;
        system.Update(world, 0);
        EXPECT_EQ(static_cast<int>(weather->Season), (static_cast<int>(season) + 2) % 4);
    }
}
