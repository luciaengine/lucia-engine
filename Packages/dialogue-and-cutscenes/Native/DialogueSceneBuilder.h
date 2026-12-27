#pragma once

#include "AssetCore/GUID.h"
#include "Components/Transform.h"
#include "CutsceneSequencer.h"
#include "ECS/ECS.h"
#include "SalientSelector.h"

#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{
class AssetRegistry;
}

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::DialogueAndCutscenes
{

struct DialogueStageOverrides
{
    GUID SpeakerAsset;
    GUID ListenerAsset;
    GUID StageMaterialAsset;
    float StageScale = 1.0f;
    bool ReplacePrevious = true;

    bool operator==(const DialogueStageOverrides&) const = default;
    void Sanitize();
};

struct DialogueStageSpawnReport
{
    ECS::EntityHandle RootEntity{};
    ECS::EntityHandle SpeakerEntity{};
    ECS::EntityHandle ListenerEntity{};
    ECS::EntityHandle CameraEntity{};
    ECS::EntityHandle KeyLightEntity{};
    std::filesystem::path ScriptPath;
    std::filesystem::path CuesPath;
    std::filesystem::path SalientPath;
    std::vector<std::filesystem::path> WrittenFiles;
    std::string Summary;
};

using RegisterAssetsFn = std::function<void(const std::vector<std::filesystem::path>&)>;

// Writes <stem>.dialogue.txt, <stem>.cues.json, and <stem>.salient.json under outputAssetDir.
std::vector<std::filesystem::path> ExportDialogueAssets(
    std::string_view scriptSource,
    std::span<const CueDefinition> cues,
    std::span<const SalientCandidate> salient,
    const std::string& assetStem,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets = {});

bool LoadDialogueScriptFromFile(const std::filesystem::path& scriptPath, std::string& outScriptSource);

// Exports dialogue/cue/salient assets and spawns a live cutscene stage with DialogueActor,
// Listener, CutsceneCamera, and StageKeyLight entities.
DialogueStageSpawnReport SpawnDialogueStageInWorld(
    ECS::World& world,
    std::string_view scriptSource,
    const std::string& entryNode,
    const std::string& speakerName,
    std::span<const CueDefinition> cues,
    std::span<const SalientCandidate> salient,
    const DialogueStageOverrides& overrides,
    const std::filesystem::path& outputAssetDir,
    const RegisterAssetsFn& registerAssets,
    AssetRegistry* registry,
    const Components::Transform& rootTransform = {});

// Applies live camera or lighting updates on a spawned dialogue stage when cues/commands fire.
bool ApplyDialogueCueToStage(
    ECS::World& world,
    ECS::EntityHandle cameraEntity,
    ECS::EntityHandle lightEntity,
    std::string_view cueType,
    std::string_view payload);

} // namespace GameEngine::DialogueAndCutscenes
