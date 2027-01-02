#include "TreadmarksComponent.h"
#include "TreadmarksField.h"
#include "TreadmarksMeshBuilder.h"
#include "TreadmarksSceneSchema.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneSchemaRegistry.h"

#include <gtest/gtest.h>

#include <cmath>

using namespace GameEngine;
using namespace GameEngine::Treadmarks;

TEST(TreadmarksJsTests, PresetsCoverAllSixSurfaceKinds)
{
    std::size_t count = 0;
    const auto* presets = GetSurfacePresets(count);
    ASSERT_EQ(count, 6u);
    EXPECT_EQ(presets[0].Kind, SurfaceKind::Asphalt);
    EXPECT_EQ(presets[1].Kind, SurfaceKind::Snow);
    EXPECT_EQ(presets[2].Kind, SurfaceKind::Clay);
    EXPECT_EQ(presets[3].Kind, SurfaceKind::Dust);
    EXPECT_EQ(presets[4].Kind, SurfaceKind::Leaves);
    EXPECT_EQ(presets[5].Kind, SurfaceKind::Puddle);
}

TEST(TreadmarksJsTests, SnowTyreRutCreatesDepressionAndRaisedRim)
{
    TreadmarksConfig cfg{};
    cfg.Kind = SurfaceKind::Snow;
    cfg.CellSize = 0.01f;
    cfg.Resolution = 160u;
    cfg.MaxSink = 0.095f;
    TreadmarksField field(cfg);

    ContactSample wheel{};
    wheel.Kind = ContactKind::Tyre;
    wheel.Tread = TyreTread::Truck;
    wheel.X = 0.0f;
    wheel.Speed = 1.5f;
    for (int i = 0; i <= 12; ++i)
    {
        wheel.Z = 0.48f - static_cast<float>(i) * 0.08f;
        field.Track(0u, wheel, i == 12);
    }
    field.Update(1.0f / 60.0f);

    const auto center = field.SurfaceAt(0.0f, 0.0f);
    EXPECT_GT(center.SinkDepth, 0.05f);
    EXPECT_LE(center.SinkDepth, 0.10f);
    EXPECT_GT(center.Compaction, 0.5f);
    EXPECT_GT(field.GetTotalDisplacedVolume(), 0.0f);

    // Shoulder beside tyre should lift slightly above 0.
    bool sawRim = false;
    for (float x = 0.10f; x <= 0.30f; x += 0.01f)
    {
        if (field.SurfaceAt(x, 0.0f).RimHeight > 0.002f)
        {
            sawRim = true;
            break;
        }
    }
    EXPECT_TRUE(sawRim);
}

TEST(TreadmarksJsTests, AsphaltSkidMarksAndClayPickupCarryOut)
{
    TreadmarksConfig clayCfg{};
    clayCfg.Kind = SurfaceKind::Clay;
    clayCfg.Resolution = 128u;
    clayCfg.CellSize = 0.015f;
    TreadmarksField field(clayCfg);

    ContactSample tyre{};
    tyre.Kind = ContactKind::Tyre;
    tyre.X = 0.0f;
    tyre.Z = 0.0f;
    field.Track(0u, tyre, false);
    const auto picked = field.GetPickupState(0u);
    EXPECT_GT(picked.CoatingAmount, 0.0f);

    TreadmarksConfig asphaltCfg{};
    asphaltCfg.Kind = SurfaceKind::Asphalt;
    asphaltCfg.Resolution = 128u;
    asphaltCfg.CellSize = 0.015f;
    field.Reset(asphaltCfg);
    tyre.Slip = 0.8f;
    tyre.Z = 0.0f;
    field.Stamp(tyre, 0u);
    EXPECT_GT(field.SurfaceAt(0.0f, 0.0f).MarkIntensity, 0.2f);
    EXPECT_FLOAT_EQ(field.SurfaceAt(0.0f, 0.0f).SinkDepth, 0.0f);
}

TEST(TreadmarksJsTests, PuddleSpawnsPropagatingRingsAndLeavesClearCover)
{
    TreadmarksConfig puddleCfg{};
    puddleCfg.Kind = SurfaceKind::Puddle;
    puddleCfg.Resolution = 96u;
    puddleCfg.CellSize = 0.015f;
    TreadmarksField field(puddleCfg);

    ContactSample drop{};
    drop.Kind = ContactKind::Sphere;
    drop.Impact = 0.9f;
    field.Stamp(drop, 0u);
    const float r0 = field.GetRings()[0].Radius;
    ASSERT_TRUE(field.GetRings()[0].Active);
    field.Update(0.15f);
    EXPECT_GT(field.GetRings()[0].Radius, r0);

    TreadmarksConfig leafCfg{};
    leafCfg.Kind = SurfaceKind::Leaves;
    leafCfg.Resolution = 96u;
    leafCfg.CellSize = 0.015f;
    field.Reset(leafCfg);
    EXPECT_NEAR(field.SurfaceAt(0.0f, 0.0f).LeafCover, 1.0f, 1e-3f);
    ContactSample ball{};
    ball.Kind = ContactKind::Sphere;
    field.Stamp(ball, 0u);
    EXPECT_LT(field.SurfaceAt(0.0f, 0.0f).LeafCover, 0.5f);
}

TEST(TreadmarksJsTests, SynthesizesFootstepPcmAndBuildsMeshAndSchema)
{
    std::vector<float> pcm;
    TreadmarksField::SynthesizeFootstepPcm(pcm, 24000u, "snow", 0u, 0.08f);
    ASSERT_GT(pcm.size(), 1000u);
    float energy = 0.0f;
    for (float s : pcm)
        energy += s * s;
    EXPECT_GT(energy, 0.01f);

    TreadmarksConfig cfg{};
    cfg.Kind = SurfaceKind::Snow;
    cfg.Resolution = 32u;
    cfg.CellSize = 0.05f;
    TreadmarksField field(cfg);
    ContactSample boot{};
    boot.Kind = ContactKind::Foot;
    boot.Sole = SoleProfile::Boot;
    field.Stamp(boot, 0u);

    const auto mesh = BuildTreadmarksMesh(field);
    EXPECT_EQ(mesh.Positions.size(), 32u * 32u * 3u);
    EXPECT_EQ(mesh.Normals.size(), 32u * 32u * 3u);
    EXPECT_EQ(mesh.AlbedoRgba.size(), 32u * 32u * 4u);
    EXPECT_EQ(mesh.Indices.size(), 31u * 31u * 6u);

    RegisterTreadmarksSceneSchema();
    ECS::World world;
    const auto e = world.CreateEntity();
    Components::TreadmarksSurface src{};
    src.Kind = SurfaceKind::Clay;
    src.MaxSink = 0.07f;
    src.Wetness = 0.6f;
    world.AddComponentImmediate(e, src);
    ASSERT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("TreadmarksSurface"));
    const auto* schema = Scene::SceneSchemaRegistry::Find("TreadmarksSurface");
    ASSERT_NE(schema, nullptr);
    std::vector<std::string> lines;
    schema->Serialize(world, e, Scene::SceneWriteContext::WithoutWorld(), lines);
    const auto dst = world.CreateEntity();
    for (const auto& l : lines)
    {
        const auto eq = l.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::string key = l.substr(0, eq);
        ASSERT_TRUE(key.starts_with("TreadmarksSurface."));
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, dst, {}, key.substr(18), l.substr(eq + 3), &err)) << err;
    }
    const auto* out = world.GetComponent<Components::TreadmarksSurface>(dst);
    ASSERT_NE(out, nullptr);
    EXPECT_EQ(out->Kind, SurfaceKind::Clay);
    EXPECT_NEAR(out->MaxSink, 0.07f, 1e-4f);
    EXPECT_NEAR(out->Wetness, 0.6f, 1e-4f);
}
