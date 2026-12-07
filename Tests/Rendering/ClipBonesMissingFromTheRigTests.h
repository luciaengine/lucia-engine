#pragma once

#include <gtest/gtest.h>

#include "AssetCore/GUID.h"
#include "Assets/AnimationClip.h"
#include "Components/Animation/AnimatorRef.h"
#include "Components/Animation/SkeletonRef.h"
#include "Core/Application.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECSModules/Rendering/ClipStore.h"
#include "ECSModules/Rendering/SkeletonStore.h"
#include "ECSModules/Rendering/Systems/AnimationSystem.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/RenderWorldHooks.h"
#include "EngineLogCapture.h"
#include "Logger/Logger.h"
#include "Scripting/ScriptManager.h"
#include "StagedTestPaths.h"
#include "Types/PathUtils.h"
#include "Types/StringId.h"

#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

// The two-bone rig fixture and the named channel that the clip binding tests use.
namespace GameEngine
{

// A rotation channel with one key at the rest rotation, for the bone `boneIndex` named `name`.
inline AnimChannel MakeRotationChannelByName(uint32 boneIndex, const char* name)
{
    AnimChannel ch{};
    ch.boneIndex = boneIndex;
    ch.targetName = name;
    ch.targetNameId = name && name[0] ? HashStringId(name) : 0u;
    ch.path = AnimPath::Rotation;
    ch.interp = AnimInterp::Linear;
    AnimKeyframe k{};
    k.rotation[3] = 1.0f;
    k.scale[0] = k.scale[1] = k.scale[2] = 1.0f;
    ch.keys = {k};
    return ch;
}

// A two-bone rig (Hips over Spine) at the identity bind pose.
// The engine runs for each test and shuts down also when an ASSERT ends the test early.
class ClipBonesMissingFromTheRigTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ApplicationConfig config{};
        config.AssetDirectory = PathToUtf8(TestPaths::StagedEngineAssetsDir());
        ScriptsConfig scriptsConfig{};
        scriptsConfig.disableClr = true;
        EngineCore::GetInstance().SetScriptsConfig(scriptsConfig);
        ASSERT_TRUE(EngineCore::GetInstance().Initialize(config));
        Engine::Renderer::TestHooks::ClearClipCacheForTest();
    }

    void TearDown() override { EngineCore::GetInstance().Shutdown(); }

    uint32 MakeRig(bool withBoneNames)
    {
        auto& skeletons = Engine::Renderer::SkeletonStore::Instance();
        const uint32 skeletonId = skeletons.CreateSkeleton(2);
        auto* skeleton = skeletons.Get(skeletonId);
        skeleton->BoneCount = 2;
        skeleton->Parent = {-1, 0};
        if (withBoneNames)
            skeleton->BoneNames = {"Hips", "Spine"};
        constexpr float32 kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        skeleton->InverseBind.assign(std::begin(kIdentity), std::end(kIdentity));
        skeleton->InverseBind.insert(skeleton->InverseBind.end(), std::begin(kIdentity), std::end(kIdentity));
        skeleton->BindPose = skeleton->InverseBind;
        skeleton->RestTranslation.assign(6, 0.0f);
        skeleton->RestRotation = {0, 0, 0, 1, 0, 0, 0, 1};
        skeleton->RestScale.assign(6, 1.0f);
        skeleton->SkinJointCount = 2;
        skeleton->JointNodes = {0, 1};
        skeleton->SourceModelPath = std::filesystem::path("Synthetic") / "KnightRig.fbx";
        skeleton->BuildBoneNameLookup();
        m_BindPalette = skeleton->InverseBind;
        return skeletonId;
    }

    std::vector<float32> m_BindPalette;
};

} // namespace GameEngine
