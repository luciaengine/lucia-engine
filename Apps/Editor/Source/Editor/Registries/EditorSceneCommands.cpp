#include "Editor/Registries/EditorSceneCommands.h"

#include "Logger/Logger.h"
#include "UndoRedo/IEditorCommand.h"

#include <utility>

namespace GameEngine::Editor
{

EditorSceneCommands& EditorSceneCommands::Get()
{
    static EditorSceneCommands s_Instance;
    return s_Instance;
}

void EditorSceneCommands::SetOpenSceneHandler(OpenSceneHandler handler)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_OpenScene = std::move(handler);
}

void EditorSceneCommands::SetRegisterAssetsHandler(RegisterAssetsHandler handler)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_RegisterAssets = std::move(handler);
}

void EditorSceneCommands::SetAssetPreviewHandler(AssetPreviewHandler handler)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_SetAssetPreview = std::move(handler);
}

void EditorSceneCommands::SetWorldStructureChangedHandler(WorldStructureChangedHandler handler)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_NotifyWorldStructureChanged = std::move(handler);
}

void EditorSceneCommands::SetEntityHistoryFactory(EntityHistoryFactory factory)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_EntityHistory = std::move(factory);
}

EditorSceneCommands::EntityHistoryFactory EditorSceneCommands::GetEntityHistoryFactory() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_EntityHistory;
}

void EditorSceneCommands::SetSelectEntityHandler(SelectEntityHandler handler)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_SelectEntity = std::move(handler);
}

void EditorSceneCommands::OpenScene(const std::filesystem::path& scenePath) const
{
    OpenSceneHandler handler;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        handler = m_OpenScene;
    }
    if (!handler)
    {
        Logger::Log::Error("EditorSceneCommands: OpenScene('{}') before the editor installed a "
                           "handler; ignored",
                           scenePath.string());
        return;
    }
    handler(scenePath);
}

size_t EditorSceneCommands::RegisterImportedAssets(
    const std::vector<std::filesystem::path>& files) const
{
    RegisterAssetsHandler handler;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        handler = m_RegisterAssets;
    }
    if (!handler)
    {
        Logger::Log::Warning("EditorSceneCommands: RegisterImportedAssets({} file(s)) before the "
                             "editor installed a handler; they resolve after the next scan",
                             files.size());
        return files.size();
    }
    return handler(files);
}

void EditorSceneCommands::SetAssetPreview(const std::filesystem::path& assetPath, bool enabled) const
{
    AssetPreviewHandler handler;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        handler = m_SetAssetPreview;
    }
    if (!handler)
    {
        Logger::Log::Warning("EditorSceneCommands: SetAssetPreview('{}') before the editor installed a "
                             "handler; ignored",
                             assetPath.string());
        return;
    }
    handler(assetPath, enabled);
}

void EditorSceneCommands::NotifyWorldStructureChanged(ECS::World* world) const
{
    WorldStructureChangedHandler handler;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        handler = m_NotifyWorldStructureChanged;
    }
    if (!handler)
    {
        Logger::Log::Warning("EditorSceneCommands: NotifyWorldStructureChanged() before the "
                             "editor installed a handler; ignored");
        return;
    }
    handler(world);
}

void EditorSceneCommands::SelectEntity(ECS::EntityHandle entity) const
{
    SelectEntityHandler handler;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        handler = m_SelectEntity;
    }
    if (!handler)
    {
        Logger::Log::Warning("EditorSceneCommands: SelectEntity() before the editor installed a "
                             "handler; ignored");
        return;
    }
    handler(entity);
}

void EditorSceneCommands::SetApplyComponentPatchHandler(ApplyComponentPatchHandler handler)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_ApplyComponentPatch = std::move(handler);
}

void EditorSceneCommands::SetAssetJobEventHandler(AssetJobEventHandler handler)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_AssetJobEvent = std::move(handler);
}

bool EditorSceneCommands::ApplyComponentPatch(std::string_view entityId, std::string_view componentName,
                                              const std::string& patchJson, std::string& outError) const
{
    ApplyComponentPatchHandler handler;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        handler = m_ApplyComponentPatch;
    }
    if (!handler)
    {
        outError = "No live ECS patch handler installed.";
        return false;
    }
    return handler(entityId, componentName, patchJson, outError);
}

void EditorSceneCommands::PublishAssetJobEvent(const AssetJobEvent& event) const
{
    AssetJobEventHandler handler;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        handler = m_AssetJobEvent;
    }
    if (!handler)
        return;
    handler(event);
}

} // namespace GameEngine::Editor
