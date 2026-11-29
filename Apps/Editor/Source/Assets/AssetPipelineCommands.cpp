#include "Assets/AssetPipelineCommands.h"

#include "Assets/ProjectLodReimport.h"
#include "Automation/UiReplayCommandIds.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Scene/SceneDocumentManager.h"

#include <string>
#include <utility>

namespace GameEngine::Editor
{
namespace
{

bool InvokeReimportProjectLods(std::string*)
{
    ReimportProjectLods(EngineCore::GetInstance().GetAssetManager());
    return true;
}

} // namespace

void RegisterAssetPipelineCommands(std::function<SceneDocumentManager*()> activeDocument)
{
    auto& registry = EditorMenuRegistry::Get();
    registry.RegisterCommand({UiReplayCommandIds::ReimportProjectLODs, &InvokeReimportProjectLods});
    registry.RegisterCommand(
        {UiReplayCommandIds::BakeHlodProject,
         [activeDocument = std::move(activeDocument)](std::string* outError)
         {
             if (auto* document = activeDocument ? activeDocument() : nullptr)
                 return document->BakeHlod(outError);
             if (outError)
                 *outError = "Open a scene first.";
             return false;
         }});
}

} // namespace GameEngine::Editor
