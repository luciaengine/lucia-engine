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

TEST(CrayonHumansTests, AutoImportedHumanoidStaysUprightWithLegsDown)
{
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::Transform{});

    auto& skStore = Engine::Renderer::SkeletonStore::Instance();
    constexpr uint32 kBoneCount = 22u;
    const uint32 skelId = skStore.CreateSkeleton(kBoneCount);
    auto* skel = skStore.Get(skelId);
    ASSERT_NE(skel, nullptr);
    struct BoneDef { const char* Name; int32 Parent; float Tx, Ty, Tz; };
    const BoneDef defs[kBoneCount] = {
        {"Hips",          -1,  0.00f,  0.96f, 0.00f},
        {"Spine",          0,  0.00f,  0.10f, 0.00f},
        {"Chest",          1,  0.00f,  0.18f, 0.00f},
        {"UpperChest",     2,  0.00f,  0.12f, 0.00f},
        {"Neck",           3,  0.00f,  0.15f, 0.00f},
        {"Head",           4,  0.00f,  0.10f, 0.00f},
        {"LeftShoulder",   3, -0.05f,  0.10f, 0.00f},
        {"LeftUpperArm",   6, -0.13f,  0.00f, 0.00f},
        {"LeftLowerArm",   7, -0.28f,  0.00f, 0.00f},
        {"LeftHand",       8, -0.27f,  0.00f, 0.00f},
        {"RightShoulder",  3,  0.05f,  0.10f, 0.00f},
        {"RightUpperArm", 10,  0.13f,  0.00f, 0.00f},
        {"RightLowerArm", 11,  0.28f,  0.00f, 0.00f},
        {"RightHand",     12,  0.27f,  0.00f, 0.00f},
        {"LeftUpperLeg",   0, -0.10f,  0.00f, 0.00f},
        {"LeftLowerLeg",  14,  0.00f, -0.45f, 0.00f},
        {"LeftFoot",      15,  0.00f, -0.45f, 0.00f},
        {"LeftToes",      16,  0.00f, -0.04f, 0.11f},
        {"RightUpperLeg",  0,  0.10f,  0.00f, 0.00f},
        {"RightLowerLeg", 18,  0.00f, -0.45f, 0.00f},
        {"RightFoot",     19,  0.00f, -0.45f, 0.00f},
        {"RightToes",     20,  0.00f, -0.04f, 0.11f},
    };
    skel->BoneNames.clear();
    skel->Parent.clear();
    skel->RestTranslation.clear();
    skel->BoneNames.reserve(kBoneCount);
    skel->Parent.reserve(kBoneCount);
    skel->RestTranslation.reserve(kBoneCount * 3u);
    skel->RestRotation.assign(kBoneCount * 4u, 0.0f);
    skel->RestScale.assign(kBoneCount * 3u, 1.0f);
    skel->InverseBind.assign(kBoneCount * 16u, 0.0f);
    float worldRest[kBoneCount][3]{};
    for (uint32 i = 0; i < kBoneCount; ++i)
    {
        skel->BoneNames.emplace_back(defs[i].Name);
        skel->Parent.push_back(defs[i].Parent);
        skel->RestTranslation.push_back(defs[i].Tx);
        skel->RestTranslation.push_back(defs[i].Ty);
        skel->RestTranslation.push_back(defs[i].Tz);
        skel->RestRotation[i * 4u + 3u] = 1.0f;
        const float px = (defs[i].Parent >= 0) ? worldRest[defs[i].Parent][0] : 0.0f;
        const float py = (defs[i].Parent >= 0) ? worldRest[defs[i].Parent][1] : 0.0f;
        const float pz = (defs[i].Parent >= 0) ? worldRest[defs[i].Parent][2] : 0.0f;
        worldRest[i][0] = px + defs[i].Tx;
        worldRest[i][1] = py + defs[i].Ty;
        worldRest[i][2] = pz + defs[i].Tz;
        skel->InverseBind[i * 16u + 0u] = skel->InverseBind[i * 16u + 5u] =
            skel->InverseBind[i * 16u + 10u] = skel->InverseBind[i * 16u + 15u] = 1.0f;
        skel->InverseBind[i * 16u + 12u] = -worldRest[i][0];
        skel->InverseBind[i * 16u + 13u] = -worldRest[i][1];
        skel->InverseBind[i * 16u + 14u] = -worldRest[i][2];
    }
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
    comp.HeightMeters = 1.68f;
    comp.PreviewPose = static_cast<std::uint8_t>(CrayonPreviewPose::Idle);
    world.AddComponentImmediate(entity, comp);

    CrayonCharacterSystem system;
    system.Update(world, 0.016f);

    const auto* rt = skStore.GetRuntime(rtId);
    ASSERT_NE(rt, nullptr);
    ASSERT_EQ(rt->CompactSkinMatrices.size(), kBoneCount * 16u);

    auto transformByBone = [&](size_t boneIdx, float x, float y, float z) {
        const float* m = rt->CompactSkinMatrices.data() + boneIdx * 16u;
        return Mathematics::Vector3(
            m[0] * x + m[4] * y + m[8] * z + m[12],
            m[1] * x + m[5] * y + m[9] * z + m[13],
            m[2] * x + m[6] * y + m[10] * z + m[14]);
    };

    const Mathematics::Vector3 chestFromSpine = transformByBone(1u, worldRest[2][0], worldRest[2][1], worldRest[2][2]);
    EXPECT_GT(chestFromSpine.y, 1.20f);
    EXPECT_LT(std::abs(chestFromSpine.z), 0.08f);

    const Mathematics::Vector3 kneeFromHip = transformByBone(14u, worldRest[15][0], worldRest[15][1], worldRest[15][2]);
    EXPECT_LT(kneeFromHip.y, 0.60f);
    EXPECT_LT(std::abs(kneeFromHip.z), 0.12f);

    const Mathematics::Vector3 elbowFromUpperArm = transformByBone(7u, worldRest[8][0], worldRest[8][1], worldRest[8][2]);
    EXPECT_LT(elbowFromUpperArm.x, -0.20f);
    EXPECT_LT(std::abs(elbowFromUpperArm.z), 0.12f);

    CrayonCharacterSystem::ReleaseEntity(world.GetWorldId(), entity);
    skStore.ReleaseRuntime(rtId);
}
