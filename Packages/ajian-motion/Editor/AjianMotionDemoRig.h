#pragma once

#include "AjianMotionComponent.h"
#include "AjianMotionPreview.h"
#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Engine/Rendering/ModelEntityFactory.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <vector>

namespace GameEngine::AjianMotion
{

struct AjianDemoSpawnReport
{
    ECS::EntityHandle RootEntity{};
    std::uint32_t BoneCount = 0u;
    std::uint32_t PartCount = 0u;
    std::string Message;
};

namespace Detail
{

inline std::vector<std::uint8_t> BuildAjianHumanoidGlb(std::uint32_t& outBones, std::uint32_t& outParts)
{
    return Preview::BuildAjianHumanoidGlb(outBones, outParts);
}

} // namespace Detail

inline AjianDemoSpawnReport SpawnAjianDemoEntity(ECS::World& world,
                                                 const Components::Transform& rootTransform = {},
                                                 const Components::AjianMotion& initialComp = {})
{
    AjianDemoSpawnReport report;
    auto* rs = EngineCore::GetInstance().GetRenderServices();
    if (!rs)
    {
        report.Message = "RenderServices unavailable; cannot spawn skinned demo rig.";
        return report;
    }

    const std::vector<std::uint8_t> glbBytes = Detail::BuildAjianHumanoidGlb(report.BoneCount, report.PartCount);
    auto& am = EngineCore::GetInstance().GetAssetManager();
    const std::filesystem::path glbPath =
        am.GetAssetRoot() / "AnimationDemos" / "AjianMotion" / "ajian_demo_humanoid.glb";

    std::error_code ec;
    std::filesystem::create_directories(glbPath.parent_path(), ec);
    {
        std::ofstream out(glbPath, std::ios::binary | std::ios::trunc);
        if (out.is_open())
            out.write(reinterpret_cast<const char*>(glbBytes.data()),
                      static_cast<std::streamsize>(glbBytes.size()));
    }
    Editor::EditorSceneCommands::Get().RegisterImportedAssets({glbPath});
    const GUID modelGuid = am.GetRegistry().GetOrCreateAssetGUID(glbPath);

    auto model = std::make_shared<ModelAsset>(modelGuid, glbPath);
    if (!model->LoadFromData(std::span<const uint8>(glbBytes.data(), glbBytes.size())) || !model->IsLoaded())
    {
        report.Message = "Failed to load generated Ajian Motion GLB rig.";
        return report;
    }

    Engine::Renderer::ModelEntityFactoryOptions opts{};
    opts.SpawnImportedCameras = false;
    opts.SpawnImportedLights = false;
    opts.SpawnImportedHelperNodes = false;

    const Engine::Renderer::ModelEntityResult spawned =
        Engine::Renderer::ModelEntityFactory::CreateFromModel(
            *rs, world, *model, modelGuid, "Ajian Motion Humanoid", opts);
    if (!spawned.IsValid())
    {
        report.Message = "ModelEntityFactory returned an invalid entity.";
        return report;
    }

    world.AddComponentImmediate(spawned.rootEntity, Components::MakeName("Ajian Motion Humanoid"));
    world.AddComponentImmediate(spawned.rootEntity, rootTransform);
    world.AddComponentImmediate(spawned.rootEntity, initialComp);

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(&world);
    Editor::EditorSceneCommands::Get().SelectEntity(spawned.rootEntity);

    report.RootEntity = spawned.rootEntity;
    report.Message = "Spawned Ajian Motion humanoid (" + std::to_string(report.BoneCount) +
                     " bones, " + std::to_string(report.PartCount) + " segments).";
    return report;
}

} // namespace GameEngine::AjianMotion
