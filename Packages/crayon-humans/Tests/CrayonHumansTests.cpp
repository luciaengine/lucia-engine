#include <gtest/gtest.h>

#include "Animation/Facial/FacialChannel.h"
#include "Animation/Facial/FacialPose.h"
#include "Animation/HumanBone.h"
#include "Components/Animation/SkeletonRef.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Transform.h"
#include "CrayonCharacterComponent.h"
#include "CrayonCharacterPreset.h"
#include "CrayonCharacterSceneSchema.h"
#include "CrayonCharacterSystem.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/StringUtils.h"

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

using namespace GameEngine;
using namespace GameEngine::CrayonHumans;

TEST(CrayonHumansTests, BuiltInPresetsValidateAndScaleSafely)
{
    const auto presets = GetBuiltInCrayonPresets();
    ASSERT_EQ(presets.size(), 8u);
    for (const CrayonCharacterPreset& preset : presets)
    {
        EXPECT_TRUE(preset.IsValid());
        EXPECT_TRUE(preset.RequiresAttribution);
        EXPECT_EQ(preset.AttributionLicense, "CC BY 4.0");
        EXPECT_FALSE(preset.PersonaName.empty());
    }

    EXPECT_NE(FindCrayonPreset("athlete"), nullptr);
    const CrayonCharacterPreset* adult = FindCrayonPreset("stylized_adult");
    ASSERT_NE(adult, nullptr);
    EXPECT_NEAR(adult->ComputeUniformScale(1.68f), 1.0f, 1e-5f);
    EXPECT_NEAR(adult->ComputeUniformScale(0.84f), 2.0f, 1e-5f);
    EXPECT_NEAR(adult->ComputeUniformScale(0.0f), 1.0f, 1e-5f);
    EXPECT_NEAR(adult->ComputeUniformScale(std::numeric_limits<float>::quiet_NaN()), 1.0f, 1e-5f);
    EXPECT_NE(FindCrayonPreset("stylized_compact"), nullptr);
    EXPECT_NE(FindCrayonPreset("stylized_tall"), nullptr);
    EXPECT_NE(FindCrayonPreset("stylized_heroic"), nullptr);
    EXPECT_NE(FindCrayonPreset("stylized_chibi"), nullptr);
    EXPECT_NE(FindCrayonPreset("stylized_slender"), nullptr);
    EXPECT_NE(FindCrayonPreset("stylized_heavy"), nullptr);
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
    // In glTF right-handed coordinates (Left = +X), T-Pose -> A-Pose must drop the left arm downward (-Y).
    const Mathematics::Vector3 loweredLeft = tToA.Rotate(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    EXPECT_LT(loweredLeft.y, -0.4f);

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

    // Base build, muscle, and weight modifiers must differentiate body proportions.
    CrayonBodySculptParams fem = sculpt;
    fem.BaseBuild = CrayonBaseBuild::Feminine;
    CrayonBodySculptParams masc = sculpt;
    masc.BaseBuild = CrayonBaseBuild::Masculine;
    EXPECT_GT(masc.ComputeBoneScale(Animation::HumanBone::Chest).x,
              fem.ComputeBoneScale(Animation::HumanBone::Chest).x);
    EXPECT_GT(fem.ComputeBoneScale(Animation::HumanBone::Hips).x,
              masc.ComputeBoneScale(Animation::HumanBone::Hips).x);
}

TEST(CrayonHumansTests, MotionCatalogCoversAllCategoriesSearchAndMirror)
{
    const auto clips = GetBuiltInCrayonMotionClips();
    ASSERT_GE(clips.size(), 28u);

    // Every one of the 14 upstream motion categories must have at least one clip.
    for (std::size_t cat = 0; cat < kCrayonMotionCategoryCount; ++cat)
    {
        const auto inCat = SearchCrayonMotionClips("", static_cast<int>(cat));
        EXPECT_FALSE(inCat.empty()) << "Missing clips in category " << cat;
    }

    // Case-insensitive search matches clip display names and category names.
    const auto sprintHits = SearchCrayonMotionClips("SPRINT", -1);
    ASSERT_FALSE(sprintHits.empty());
    EXPECT_STREQ(sprintHits.front()->Id, "sprint_cycle");

    const auto parkourHits = SearchCrayonMotionClips("parkour", -1);
    EXPECT_GE(parkourHits.size(), 2u);

    // Synthesize every clip and verify finite unit quaternions.
    for (const CrayonMotionClipInfo& clip : clips)
    {
        Animation::CanonicalHumanoidPose pose;
        BuildCrayonMotionPose(clip.Index, 0.35f, false, pose);
        EXPECT_EQ(pose.HasRotation[static_cast<std::size_t>(Animation::HumanBone::Spine)], 1u);
        const glm::quat q = pose.GetRotation(Animation::HumanBone::LeftUpperArm).GetGLM();
        EXPECT_NEAR(glm::length(q), 1.0f, 1e-4f);
    }

    // Mirroring Casual Wave transfers the raised waving arm from RightUpperArm to LeftUpperArm.
    Animation::CanonicalHumanoidPose unmirrored;
    Animation::CanonicalHumanoidPose mirrored;
    BuildCrayonMotionPose(static_cast<std::uint8_t>(CrayonPreviewPose::CasualWave), 0.25f, false, unmirrored);
    BuildCrayonMotionPose(static_cast<std::uint8_t>(CrayonPreviewPose::CasualWave), 0.25f, true, mirrored);

    const glm::quat origRight = unmirrored.GetRotation(Animation::HumanBone::RightUpperArm).GetGLM();
    const glm::quat mirLeft = mirrored.GetRotation(Animation::HumanBone::LeftUpperArm).GetGLM();
    EXPECT_NEAR(origRight.w, mirLeft.w, 1e-4f);
    EXPECT_NEAR(origRight.z, -mirLeft.z, 1e-4f);
}

TEST(CrayonHumansTests, FacialExpressionsAndRegionsDriveMorphTargetWeights)
{
    Components::CrayonCharacter comp{};
    comp.ExpressionPreset = static_cast<std::uint8_t>(CrayonExpressionPreset::Laugh);
    comp.ExpressionStrength = 1.0f;
    comp.BrowHeight = 0.6f;
    comp.TongueOut = 0.5f;

    Animation::FacialPose facial;
    EvaluateCrayonFacialPose(ExtractCrayonFaceParams(comp), 0.0f, facial);
    EXPECT_GT(facial.GetWeight(Animation::FacialChannel::MouthSmileLeft), 0.8f);
    EXPECT_GT(facial.GetWeight(Animation::FacialChannel::JawOpen), 0.5f);
    EXPECT_GT(facial.GetWeight(Animation::FacialChannel::BrowInnerUp), 0.5f);
    EXPECT_NEAR(facial.GetWeight(Animation::FacialChannel::TongueOut), 0.5f, 1e-4f);

    // Live ECS system writes value-gated MorphTargetWeights and bumps version.
    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::Transform{});
    Components::MorphTargetWeights morph{};
    morph.weightCount = static_cast<uint32>(Animation::FacialPose::kChannelCount);
    const uint32 initialVersion = morph.version;
    world.AddComponentImmediate(entity, morph);
    world.AddComponentImmediate(entity, comp);

    CrayonCharacterSystem system;
    system.Update(world, 0.016f);

    const auto* updatedMorph = world.GetComponent<Components::MorphTargetWeights>(entity);
    ASSERT_NE(updatedMorph, nullptr);
    EXPECT_GT(updatedMorph->version, initialVersion);
    EXPECT_GT(updatedMorph->weights[static_cast<std::size_t>(Animation::FacialChannel::MouthSmileLeft)], 0.8f);
    EXPECT_NEAR(updatedMorph->weights[static_cast<std::size_t>(Animation::FacialChannel::TongueOut)], 0.5f, 1e-4f);

    CrayonCharacterSystem::ReleaseEntity(world.GetWorldId(), entity);
}

TEST(CrayonHumansTests, WardrobeLooksFabricPhysicsAndBvhExport)
{
    EXPECT_EQ(GetBuiltInCrayonSkinTones().size(), 8u);
    EXPECT_EQ(GetBuiltInCrayonOutfitLooks().size(), 9u);
    EXPECT_EQ(GetBuiltInCrayonFabricPhysics().size(), 6u);

    Components::CrayonCharacter comp{};
    EXPECT_EQ(comp.TargetRestPose, 1u); // TPose default preserved

    ApplyCrayonOutfitLookToComponent(comp, CrayonOutfitLook::Workwear);
    EXPECT_EQ(comp.TopGarment, static_cast<std::uint8_t>(CrayonTopGarment::Jacket));
    EXPECT_EQ(comp.BottomGarment, static_cast<std::uint8_t>(CrayonBottomGarment::Cargos));
    EXPECT_EQ(comp.FabricType, static_cast<std::uint8_t>(CrayonFabricType::Denim));
    EXPECT_GT(comp.ClothStiffness, 0.7f);

    ApplyCrayonFabricPhysicsToComponent(comp, CrayonFabricType::Silk);
    EXPECT_LT(comp.ClothStiffness, 0.25f);
    EXPECT_GT(comp.ClothDrape, 0.85f);

    comp.PreviewPose = static_cast<std::uint8_t>(CrayonPreviewPose::WalkPreview);
    const std::string bvh = BuildCrayonBvhExport(comp, 30u);
    EXPECT_NE(bvh.find("HIERARCHY"), std::string::npos);
    EXPECT_NE(bvh.find("ROOT Hips"), std::string::npos);
    EXPECT_NE(bvh.find("MOTION"), std::string::npos);

    CrayonAttributionInfo attr;
    const std::string manifest = BuildCrayonExportManifest(comp, attr);
    EXPECT_NE(manifest.find("lucia.crayon.export"), std::string::npos);
    EXPECT_NE(manifest.find("Made with Crayon Humans"), std::string::npos);
}

TEST(CrayonHumansTests, AttributionSidecarRoundTrips)
{
    CrayonAttributionInfo info;
    info.Title = "Stylized Heroic";
    info.Author = "Lucia Studio";
    info.License = "CC BY 4.0";
    info.SourceUrl = "https://example.org/stylized";
    info.Notes = "Made with Crayon Humans.";
    info.ExportFormat = "VRM";
    info.LodQuality = "LOD 0";
    info.Modified = true;

    const std::string json = WriteAttributionSidecar(info);
    CrayonAttributionInfo parsed;
    std::string err;
    ASSERT_TRUE(ReadAttributionSidecar(json, parsed, &err)) << err;
    EXPECT_EQ(parsed.Title, info.Title);
    EXPECT_EQ(parsed.Author, info.Author);
    EXPECT_EQ(parsed.License, "CC BY 4.0");
    EXPECT_EQ(parsed.ExportFormat, "VRM");
    EXPECT_EQ(parsed.LodQuality, "LOD 0");
    EXPECT_TRUE(parsed.Modified);
    EXPECT_NE(FormatAttributionNotice(parsed).find("CC BY 4.0"), std::string::npos);
}

TEST(CrayonHumansTests, SceneSchemaSerializesAndParsesAllFields)
{
    RegisterCrayonHumansSceneSchemas();
    const Scene::ISceneComponentSchema* schema = Scene::SceneSchemaRegistry::Find("CrayonCharacter");
    ASSERT_NE(schema, nullptr);

    ECS::World srcWorld;
    const ECS::EntityHandle srcEntity = srcWorld.CreateEntity();
    Components::CrayonCharacter src{};
    src.AnimatePreview = false;
    src.LoopAnimation = false;
    src.MirrorPose = true;
    src.ShowSkeleton = true;
    src.MovingHair = false;
    src.MovingCloth = true;
    src.ArchetypeIndex = 4u;
    src.BaseBuild = 2u;
    src.DisplayMode = 1u;
    src.SkinTonePreset = 5u;
    src.LodQuality = 0u;
    src.ExpressionPreset = 4u;
    src.HairStyle = 6u;
    src.OutfitLook = 7u;
    src.TopGarment = 6u;
    src.BottomGarment = 1u;
    src.Footwear = 3u;
    src.FabricType = 3u;
    src.PreviewPose = 16u;
    src.ExportFormat = 4u;
    src.CameraFocus = 1u;
    src.ScrubTime = 0.65f;
    src.Age = 0.55f;
    src.Weight = 0.72f;
    src.Muscle = 0.85f;
    src.BrowHeight = 0.4f;
    src.MouthSmile = -0.3f;
    src.TongueOut = 0.25f;
    src.HairLength = 0.8f;
    src.GarmentFit = 0.35f;
    src.ClothWindStrength = 1.25f;
    src.ClothWindDirectionDeg = -60.0f;
    srcWorld.AddComponentImmediate(srcEntity, src);

    std::vector<std::string> lines;
    const Scene::SceneWriteContext writeCtx = Scene::SceneWriteContext::WithoutWorld();
    schema->Serialize(srcWorld, srcEntity, writeCtx, lines);
    ASSERT_GE(lines.size(), 50u);

    ECS::World dstWorld;
    const ECS::EntityHandle dstEntity = dstWorld.CreateEntity();
    Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t dot = line.find('.');
        const std::size_t eq = line.find('=');
        ASSERT_NE(dot, std::string::npos);
        ASSERT_NE(eq, std::string::npos);
        const std::string_view prop = TrimWhitespaceView(std::string_view(line).substr(dot + 1u, eq - dot - 1u));
        const std::string_view val = TrimWhitespaceView(std::string_view(line).substr(eq + 1u));
        std::string err;
        ASSERT_TRUE(schema->ApplyProperty(dstWorld, dstEntity, readCtx, prop, val, &err))
            << "Failed on " << prop << "=" << val << ": " << err;
    }

    const auto* dst = dstWorld.GetComponent<Components::CrayonCharacter>(dstEntity);
    ASSERT_NE(dst, nullptr);
    EXPECT_EQ(dst->MirrorPose, src.MirrorPose);
    EXPECT_EQ(dst->ShowSkeleton, src.ShowSkeleton);
    EXPECT_EQ(dst->ArchetypeIndex, src.ArchetypeIndex);
    EXPECT_EQ(dst->BaseBuild, src.BaseBuild);
    EXPECT_EQ(dst->DisplayMode, src.DisplayMode);
    EXPECT_EQ(dst->ExpressionPreset, src.ExpressionPreset);
    EXPECT_EQ(dst->HairStyle, src.HairStyle);
    EXPECT_EQ(dst->OutfitLook, src.OutfitLook);
    EXPECT_EQ(dst->PreviewPose, src.PreviewPose);
    EXPECT_EQ(dst->ExportFormat, src.ExportFormat);
    EXPECT_NEAR(dst->ScrubTime, src.ScrubTime, 1e-3f);
    EXPECT_NEAR(dst->Muscle, src.Muscle, 1e-3f);
    EXPECT_NEAR(dst->TongueOut, src.TongueOut, 1e-3f);
    EXPECT_NEAR(dst->ClothWindStrength, src.ClothWindStrength, 1e-3f);
    EXPECT_NEAR(dst->ClothWindDirectionDeg, src.ClothWindDirectionDeg, 1e-3f);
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
        {"LeftShoulder",   3,  0.05f,  0.10f, 0.00f},
        {"LeftUpperArm",   6,  0.13f,  0.00f, 0.00f},
        {"LeftLowerArm",   7,  0.28f,  0.00f, 0.00f},
        {"LeftHand",       8,  0.27f,  0.00f, 0.00f},
        {"RightShoulder",  3, -0.05f,  0.10f, 0.00f},
        {"RightUpperArm", 10, -0.13f,  0.00f, 0.00f},
        {"RightLowerArm", 11, -0.28f,  0.00f, 0.00f},
        {"RightHand",     12, -0.27f,  0.00f, 0.00f},
        {"LeftUpperLeg",   0,  0.10f,  0.00f, 0.00f},
        {"LeftLowerLeg",  14,  0.00f, -0.45f, 0.00f},
        {"LeftFoot",      15,  0.00f, -0.45f, 0.00f},
        {"LeftToes",      16,  0.00f, -0.04f, 0.11f},
        {"RightUpperLeg",  0, -0.10f,  0.00f, 0.00f},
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
    EXPECT_GT(elbowFromUpperArm.x, 0.20f);
    EXPECT_LT(elbowFromUpperArm.y, worldRest[7][1] - 0.15f);
    EXPECT_LT(std::abs(elbowFromUpperArm.z), 0.12f);

    // Victory Cheer must lift both elbows above shoulder height (not drop them down).
    comp.PreviewPose = static_cast<std::uint8_t>(CrayonPreviewPose::Victory);
    world.AddComponentImmediate(entity, comp);
    system.Update(world, 0.016f);
    const Mathematics::Vector3 cheerLeftElbow = transformByBone(7u, worldRest[8][0], worldRest[8][1], worldRest[8][2]);
    const Mathematics::Vector3 cheerRightElbow = transformByBone(11u, worldRest[12][0], worldRest[12][1], worldRest[12][2]);
    EXPECT_GT(cheerLeftElbow.y, worldRest[7][1] + 0.10f);
    EXPECT_GT(cheerRightElbow.y, worldRest[11][1] + 0.10f);

    CrayonCharacterSystem::ReleaseEntity(world.GetWorldId(), entity);
    skStore.ReleaseRuntime(rtId);
}
