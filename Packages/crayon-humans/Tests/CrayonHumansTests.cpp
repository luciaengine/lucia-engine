#include <gtest/gtest.h>

#include "Animation/HumanBone.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Transform.h"
#include "CrayonCharacterComponent.h"
#include "CrayonCharacterPreset.h"
#include "CrayonCharacterSceneSchema.h"
#include "CrayonCharacterSystem.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Scene/SceneSchemaRegistry.h"

#include <cmath>
#include <limits>
#include <type_traits>

using namespace GameEngine;
using namespace GameEngine::CrayonHumans;

TEST(CrayonHumansTests, BuiltInPresetsValidateAndScaleSafely)
{
    const auto presets = GetBuiltInCrayonPresets();
    ASSERT_EQ(presets.size(), 5u);
    for (const CrayonCharacterPreset& preset : presets)
    {
        EXPECT_TRUE(preset.IsValid());
        EXPECT_TRUE(preset.RequiresAttribution);
        EXPECT_EQ(preset.AttributionLicense, "CC BY 4.0");
    }

    const CrayonCharacterPreset* adult = FindCrayonPreset("stylized_adult");
    ASSERT_NE(adult, nullptr);
    EXPECT_NEAR(adult->ComputeUniformScale(1.68f), 1.0f, 1e-5f);
    EXPECT_NEAR(adult->ComputeUniformScale(0.84f), 2.0f, 1e-5f);
    EXPECT_NEAR(adult->ComputeUniformScale(0.0f), 1.0f, 1e-5f);
    EXPECT_NEAR(adult->ComputeUniformScale(std::numeric_limits<float>::quiet_NaN()), 1.0f, 1e-5f);
    EXPECT_NE(FindCrayonPreset("stylized_chibi"), nullptr);
    EXPECT_NE(FindCrayonPreset("stylized_heroic"), nullptr);
    EXPECT_EQ(FindCrayonPreset("nonexistent"), nullptr);

    CrayonCharacterPreset invalid;
    invalid.Id = "";
    EXPECT_FALSE(invalid.IsValid());
}

TEST(CrayonHumansTests, RestPoseDeltaAndPreviewPosesAndStyles)
{
    const Mathematics::Quaternion aToT =
        ComputeRestPoseDelta(CrayonRestPose::APose, CrayonRestPose::TPose, Animation::HumanBone::LeftUpperArm);
    const Mathematics::Quaternion tToA =
        ComputeRestPoseDelta(CrayonRestPose::TPose, CrayonRestPose::APose, Animation::HumanBone::LeftUpperArm);
    const Mathematics::Quaternion roundTrip = (aToT * tToA).Normalized();
    EXPECT_NEAR(std::abs(roundTrip.GetGLM().w), 1.0f, 1e-4f);

    const auto styles = GetBuiltInCrayonStylePresets();
    ASSERT_EQ(styles.size(), 3u);

    const CrayonPreviewPose poses[] = {
        CrayonPreviewPose::Idle, CrayonPreviewPose::HeroStand, CrayonPreviewPose::CasualWave,
        CrayonPreviewPose::WalkPreview, CrayonPreviewPose::Victory,
    };
    for (CrayonPreviewPose p : poses)
    {
        Animation::CanonicalHumanoidPose out;
        BuildCrayonPreviewPose(p, 0.5f, out);
        EXPECT_EQ(out.HasRotation[static_cast<std::size_t>(Animation::HumanBone::RightUpperArm)], 1u);
    }

    CrayonBodySculptParams sculpt;
    sculpt.HeadScale = 1.6f;
    sculpt.ArmLength = 1.2f;
    EXPECT_NEAR(sculpt.ComputeBoneScale(Animation::HumanBone::Head).x, 1.6f, 1e-5f);
    EXPECT_NEAR(sculpt.ComputeBoneScale(Animation::HumanBone::LeftUpperArm).x, 1.2f, 1e-5f);
}

TEST(CrayonHumansTests, AttributionSidecarRoundTrips)
{
    CrayonAttributionInfo info;
    info.Title = "Stylized Heroic";
    info.Author = "Lucia Studio";
    info.License = "CC BY 4.0";
    info.SourceUrl = "https://example.org/stylized";
    info.Notes = "Proportion modified";
    info.Modified = true;

    const std::string json = WriteAttributionSidecar(info);
    CrayonAttributionInfo parsed;
    std::string err;
    ASSERT_TRUE(ReadAttributionSidecar(json, parsed, &err)) << err;
    EXPECT_EQ(parsed.Title, info.Title);
    EXPECT_EQ(parsed.Author, info.Author);
    EXPECT_EQ(parsed.License, "CC BY 4.0");
    EXPECT_TRUE(parsed.Modified);
    EXPECT_NE(FormatAttributionNotice(parsed).find("CC BY 4.0"), std::string::npos);
}

TEST(CrayonHumansTests, ComponentSchemaAndSystemDriveSkeletonStoreAndTransform)
{
    static_assert(std::is_trivially_copyable_v<Components::CrayonCharacter>);
    RegisterCrayonHumansSceneSchemas();
    EXPECT_TRUE(Scene::SceneSchemaRegistry::HasRegistered("CrayonCharacter"));

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::Transform{});

    auto& skStore = Engine::Renderer::SkeletonStore::Instance();
    const uint32 skelId = skStore.CreateSkeleton(2u);
    auto* skel = skStore.Get(skelId);
    ASSERT_NE(skel, nullptr);
    skel->BoneNames = {"Hips", "Head"};
    skel->Parent = {-1, 0};
    skel->RestTranslation = {0.0f, 0.96f, 0.0f, 0.0f, 0.65f, 0.0f};
    skel->RestRotation = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    skel->RestScale = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    skel->InverseBind.assign(2u * 16u, 0.0f);
    skel->InverseBind[0] = skel->InverseBind[5] = skel->InverseBind[10] = skel->InverseBind[15] = 1.0f;
    skel->InverseBind[16] = skel->InverseBind[21] = skel->InverseBind[26] = skel->InverseBind[31] = 1.0f;
    skel->BuildBoneNameLookup();
    skel->ComputeTopologicalSort();
    skStore.SkeletonWritten(skelId);

    const uint32 rtId = skStore.CreateRuntime(skelId);
    Components::SkeletonRef sref{};
    sref.skeletonId = skelId;
    sref.runtimeId = rtId;
    sref.runtimeGeneration = skStore.GetRuntimeGeneration(rtId);
    world.AddComponentImmediate(entity, sref);

    Components::CrayonCharacter comp{};
    comp.HeightMeters = 1.26f;
    comp.HeadScale = 1.55f;
    comp.PreviewPose = static_cast<std::uint8_t>(CrayonPreviewPose::Victory);
    world.AddComponentImmediate(entity, comp);

    CrayonCharacterSystem system;
    EXPECT_TRUE(system.HasScheduledWork(world));
    system.Update(world, 0.016f);

    const auto* rt = skStore.GetRuntime(rtId);
    ASSERT_NE(rt, nullptr);
    EXPECT_TRUE(rt->ExternalPoseActive);
    EXPECT_EQ(rt->CompactSkinMatrices.size(), 2u * 16u);

    const auto* xf = world.GetComponent<Components::Transform>(entity);
    ASSERT_NE(xf, nullptr);
    EXPECT_NEAR(xf->GetScale().y, 1.26f / 1.68f, 1e-3f);

    CrayonCharacterSystem::ReleaseEntity(world.GetWorldId(), entity);
    skStore.ReleaseRuntime(rtId);
}
