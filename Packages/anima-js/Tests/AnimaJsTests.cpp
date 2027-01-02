#include <gtest/gtest.h>

#include "AnimaJsCatalog.h"
#include "AnimaJsComponent.h"
#include "AnimaJsExtractionSystem.h"
#include "AnimaJsMeshBuilder.h"
#include "AnimaJsMotion.h"
#include "AnimaJsSceneSchema.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/LocalBounds.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/FlatSet.h"

#include <cmath>
#include <string>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::AnimaJs;

TEST(AnimaJsCatalogTest, TaxonomyCountsAndUniquenessMatchUpstream)
{
    const auto packs = GetPacks();
    const auto species = GetSpeciesCatalog();

    EXPECT_EQ(packs.size(), 55u);
    EXPECT_EQ(species.size(), 329u);

    FlatSet<std::string_view> seenKeys;
    int birdCount = 0;
    int insectCount = 0;
    int mammalCount = 0;
    int amphibianCount = 0;
    int reptileCount = 0;
    int fishCount = 0;
    int molluscCount = 0;
    int annelidCount = 0;
    int cnidarianCount = 0;
    int crustaceanCount = 0;
    int echinodermCount = 0;
    int farmCount = 0;
    int regionalCount = 0;

    for (std::size_t i = 0; i < species.size(); ++i)
    {
        const SpeciesInfo& sp = species[i];
        EXPECT_EQ(sp.Index, static_cast<uint16_t>(i));
        EXPECT_TRUE(seenKeys.Insert(sp.Key)) << "Duplicate species key: " << sp.Key;
        EXPECT_NE(sp.Name[0], '\0');
        EXPECT_NE(sp.Latin[0], '\0');
        if (sp.IsFarmAnimal) ++farmCount;
        if (sp.IsRegional) ++regionalCount;

        switch (sp.Kind)
        {
            case AnimalKind::Bird:
                ++birdCount;
                EXPECT_GT(sp.LengthMeters, 0.0f);
                EXPECT_GT(sp.SpanMeters, 0.0f);
                EXPECT_GT(sp.WingbeatHz, 0.0f);
                break;
            case AnimalKind::Insect: ++insectCount; break;
            case AnimalKind::Mammal: ++mammalCount; break;
            case AnimalKind::Amphibian: ++amphibianCount; break;
            case AnimalKind::Reptile: ++reptileCount; break;
            case AnimalKind::Fish: ++fishCount; break;
            case AnimalKind::Mollusc: ++molluscCount; break;
            case AnimalKind::Annelid: ++annelidCount; break;
            case AnimalKind::Cnidarian: ++cnidarianCount; break;
            case AnimalKind::Crustacean: ++crustaceanCount; break;
            case AnimalKind::Echinoderm: ++echinodermCount; break;
            default: FAIL() << "Unexpected AnimalKind for " << sp.Key;
        }
    }

    EXPECT_EQ(birdCount, 82);
    EXPECT_EQ(insectCount, 88);
    EXPECT_EQ(mammalCount, 133);
    EXPECT_EQ(amphibianCount, 5);
    EXPECT_EQ(reptileCount, 6);
    EXPECT_EQ(fishCount, 9);
    EXPECT_EQ(molluscCount, 2);
    EXPECT_EQ(annelidCount, 1);
    EXPECT_EQ(cnidarianCount, 1);
    EXPECT_EQ(crustaceanCount, 1);
    EXPECT_EQ(echinodermCount, 1);
    EXPECT_EQ(farmCount, 98);
    EXPECT_EQ(regionalCount, 276);
}

TEST(AnimaJsCatalogTest, FindByKeyAndArchetypeProportionsValid)
{
    const SpeciesInfo* robin = FindSpeciesByKey("robin");
    ASSERT_NE(robin, nullptr);
    EXPECT_EQ(robin->Kind, AnimalKind::Bird);
    EXPECT_NEAR(robin->WingbeatHz, 14.7f, 0.01f);

    EXPECT_EQ(FindSpeciesByKey("nonexistent-creature-xyz"), nullptr);
    EXPECT_EQ(FindSpeciesIndexByKey("nonexistent-creature-xyz"), -1);

    for (const SpeciesInfo& sp : GetSpeciesCatalog())
    {
        const ArchetypeProportions p = GetArchetypeProportions(sp);
        EXPECT_GT(p.BodyLength, 0.0f) << sp.Key;
        EXPECT_GT(p.BodyWidth, 0.0f) << sp.Key;
        EXPECT_GT(p.BodyHeight, 0.0f) << sp.Key;
        EXPECT_TRUE(std::isfinite(p.WingSpan)) << sp.Key;
        EXPECT_TRUE(std::isfinite(p.DefaultBeatHz)) << sp.Key;
        EXPECT_TRUE(std::isfinite(p.DefaultStrideHz)) << sp.Key;
        EXPECT_LE(p.LegCount, kMaxAnimalLegs) << sp.Key;
    }
}

TEST(AnimaJsEcologyTest, BiomeFilteringRespectsWaterDayNightAndLight)
{
    const int32_t mallardIdx = FindSpeciesIndexByKey("mallard");
    const int32_t dragonflyIdx = FindSpeciesIndexByKey("dragonfly");
    const int32_t glowWormIdx = FindSpeciesIndexByKey("glow-worm");
    ASSERT_GE(mallardIdx, 0);
    ASSERT_GE(dragonflyIdx, 0);
    ASSERT_GE(glowWormIdx, 0);

    BiomeQuery pondDay{};
    pondDay.Biome = AnimalBiome::Pond;
    pondDay.Weather = AnimalWeather::Sun;
    pondDay.Month = 7u;
    pondDay.Hour = 13.0f;
    EXPECT_TRUE(EvaluateSpeciesActivity(static_cast<uint16_t>(mallardIdx), pondDay).Active);
    EXPECT_TRUE(EvaluateSpeciesActivity(static_cast<uint16_t>(dragonflyIdx), pondDay).Active);

    BiomeQuery pondNoWater = pondDay;
    pondNoWater.AutoNearWater = false;
    pondNoWater.NearWater = false;
    EXPECT_FALSE(EvaluateSpeciesActivity(static_cast<uint16_t>(mallardIdx), pondNoWater).Active);

    BiomeQuery hedgeNight{};
    hedgeNight.Biome = AnimalBiome::Hedgerow;
    hedgeNight.Weather = AnimalWeather::Sun;
    hedgeNight.Month = 6u;
    hedgeNight.Hour = 23.0f;
    hedgeNight.ArtificialLight = false;
    EXPECT_TRUE(EvaluateSpeciesActivity(static_cast<uint16_t>(glowWormIdx), hedgeNight).Active);

    hedgeNight.ArtificialLight = true;
    EXPECT_FALSE(EvaluateSpeciesActivity(static_cast<uint16_t>(glowWormIdx), hedgeNight).Active);

    const auto meadowList = SelectSpeciesForBiome({AnimalBiome::Meadow, AnimalWeather::Sun, 7u, 14.0f});
    EXPECT_FALSE(meadowList.empty());
}

TEST(AnimaJsMotionTest, PhaseAnimationEvaluatesDistinctGaitsAndWings)
{
    auto eval = [](const char* key, float phase, AnimalActivity act = AnimalActivity::Auto) {
        AnimalSettings s{};
        const int32_t idx = FindSpeciesIndexByKey(key);
        EXPECT_GE(idx, 0) << key;
        s.SpeciesIndex = static_cast<uint16_t>(std::max(0, idx));
        s.Activity = act;
        s.Phase = phase;
        s.Seed = 7u;
        return EvaluateAnimaPose(s);
    };

    const auto bird0 = eval("robin", 0.0f, AnimalActivity::Flight);
    const auto bird1 = eval("robin", 0.04f, AnimalActivity::Flight);
    EXPECT_NE(bird0.WingElevation, bird1.WingElevation);

    const auto horse0 = eval("horse", 0.0f);
    const auto horse1 = eval("horse", 0.35f);
    EXPECT_EQ(horse0.ActiveLegs, 4u);
    EXPECT_NE(horse0.LegSwings[0], horse1.LegSwings[0]);

    const auto beetle0 = eval("ground-beetle", 0.0f);
    const auto beetle1 = eval("ground-beetle", 0.14f);
    EXPECT_EQ(beetle0.ActiveLegs, 6u);
    EXPECT_NE(beetle0.LegSwings[0], beetle1.LegSwings[0]);

    const auto snake0 = eval("grass-snake", 0.0f);
    const auto snake1 = eval("grass-snake", 0.25f);
    EXPECT_NE(snake0.SpineBend, snake1.SpineBend);

    const auto frog0 = eval("common-frog", 0.10f);
    const auto frog1 = eval("common-frog", 0.55f);
    EXPECT_TRUE(std::isfinite(frog0.BodyHeave));
    EXPECT_NE(frog0.BodyHeave, frog1.BodyHeave);

    const auto fish0 = eval("roach", 0.0f);
    const auto fish1 = eval("roach", 0.11f);
    EXPECT_NE(fish0.TailYaw, fish1.TailYaw);
}

TEST(AnimaJsMeshBuilderTest, BuildsValidAnimatedMeshesAcrossKindsAndDetailLevels)
{
    const char* samples[] = {
        "robin", "mallard", "dragonfly", "ground-beetle",
        "horse", "red-fox", "common-frog", "grass-snake",
        "roach", "roman-snail", "earthworm",
        "brown-trout", "common-stingray", "moon-jellyfish",
        "shore-crab", "common-starfish", "harbour-seal"
    };

    for (const char* key : samples)
    {
        const int32_t idx = FindSpeciesIndexByKey(key);
        ASSERT_GE(idx, 0) << key;

        Components::AnimaCreature comp{};
        comp.SpeciesIndex = static_cast<uint16_t>(idx);
        comp.DetailLevel = static_cast<uint8_t>(AnimalDetailLevel::Medium);
        comp.Phase = 0.0f;

        const AnimaCreatureCpuMesh built = BuildAnimaCreature(comp);
        ASSERT_NE(built.CpuMesh, nullptr) << key;
        EXPECT_FALSE(built.CpuMesh->Vertices.empty()) << key;
        EXPECT_FALSE(built.CpuMesh->Indices.empty()) << key;
        EXPECT_EQ(built.CpuMesh->Indices.size() % 3u, 0u) << key;

        for (const Vertex& v : built.CpuMesh->Vertices)
        {
            EXPECT_TRUE(std::isfinite(v.Position[0]));
            EXPECT_TRUE(std::isfinite(v.Position[1]));
            EXPECT_TRUE(std::isfinite(v.Position[2]));
            const float nLen = std::sqrt(v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2]);
            EXPECT_NEAR(nLen, 1.0f, 1e-2f) << key;
        }
        for (uint32_t index : built.CpuMesh->Indices)
            EXPECT_LT(index, static_cast<uint32_t>(built.CpuMesh->Vertices.size())) << key;

        EXPECT_GT(built.LocalBounds.halfExtents.x, 0.0f) << key;
        EXPECT_GT(built.LocalBounds.halfExtents.y, 0.0f) << key;
        EXPECT_GT(built.LocalBounds.halfExtents.z, 0.0f) << key;
    }

    // Detail level changes vertex count cleanly.
    Components::AnimaCreature low{};
    low.SpeciesIndex = static_cast<uint16_t>(FindSpeciesIndexByKey("robin"));
    low.DetailLevel = static_cast<uint8_t>(AnimalDetailLevel::Low);
    Components::AnimaCreature high = low;
    high.DetailLevel = static_cast<uint8_t>(AnimalDetailLevel::High);
    EXPECT_LT(BuildAnimaCreature(low).CpuMesh->Vertices.size(),
              BuildAnimaCreature(high).CpuMesh->Vertices.size());

    // Hash changes deterministically when parameters change.
    const uint64_t h0 = HashAnimaCreature(low);
    low.Phase = 0.25f;
    const uint64_t h1 = HashAnimaCreature(low);
    EXPECT_NE(h0, h1);
}

TEST(AnimaJsSceneSchemaTest, RoundTripSerializationAndSpeciesKeyLookup)
{
    RegisterAnimaJsSceneSchemas();
    const auto* schema = Scene::SceneSchemaRegistry::Find("AnimaCreature");
    ASSERT_NE(schema, nullptr);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    Scene::SceneReadContext readCtx{};
    std::string err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "speciesKey", "\"red-fox\"", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "scale", "1.75", &err)) << err;
    ASSERT_TRUE(schema->ApplyProperty(world, entity, readCtx, "playing", "false", &err)) << err;
    EXPECT_FALSE(schema->ApplyProperty(world, entity, readCtx, "speciesKey", "\"does-not-exist\"", &err));

    const auto* comp = world.GetComponent<Components::AnimaCreature>(entity);
    ASSERT_NE(comp, nullptr);
    EXPECT_EQ(comp->SpeciesIndex, static_cast<uint16_t>(FindSpeciesIndexByKey("red-fox")));
    EXPECT_NEAR(comp->Scale, 1.75f, 1e-4f);
    EXPECT_FALSE(comp->Playing);

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(world, entity, writeCtx, lines);
    EXPECT_FALSE(lines.empty());
    bool foundKeyLine = false;
    for (const std::string& line : lines)
    {
        if (line.find("AnimaCreature.speciesKey = \"red-fox\"") != std::string::npos)
            foundKeyLine = true;
    }
    EXPECT_TRUE(foundKeyLine);
}

TEST(AnimaJsExtractionSystemTest, AdvancesPhaseAndCachesMeshHeadlessly)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();

    Components::AnimaCreature comp{};
    comp.SpeciesIndex = static_cast<uint16_t>(FindSpeciesIndexByKey("dragonfly"));
    comp.Playing = true;
    comp.Phase = 0.0f;
    comp.AnimationSpeed = 1.0f;
    world.AddComponentImmediate(entity, comp);

    AnimaJsExtractionSystem system(nullptr);
    system.Update(world, 0.05f);
    world.ProcessCommands();

    const auto* after1 = world.GetComponent<Components::AnimaCreature>(entity);
    ASSERT_NE(after1, nullptr);
    EXPECT_NEAR(after1->Phase, 0.05f, 1e-5f);
    EXPECT_TRUE(world.HasComponent<Components::LocalBounds>(entity));

    const uint64_t rev1 = Engine::Renderer::ProceduralMeshInstanceService::Get().GetGeometryRevision(
        kAnimaJsProviderId, world.GetWorldId(), entity);
    EXPECT_NE(rev1, 0u);

    system.Update(world, 0.05f);
    const auto* after2 = world.GetComponent<Components::AnimaCreature>(entity);
    ASSERT_NE(after2, nullptr);
    EXPECT_NEAR(after2->Phase, 0.10f, 1e-5f);

    const uint64_t rev2 = Engine::Renderer::ProceduralMeshInstanceService::Get().GetGeometryRevision(
        kAnimaJsProviderId, world.GetWorldId(), entity);
    EXPECT_NE(rev1, rev2);

    Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseProvider(kAnimaJsProviderId, nullptr);
}
