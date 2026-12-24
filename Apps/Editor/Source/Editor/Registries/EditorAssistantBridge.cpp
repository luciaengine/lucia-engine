#include "Editor/Registries/EditorAssistantBridge.h"

#include "Editor/Registries/EditorModuleActivation.h"

#include <utility>

namespace GameEngine::Editor
{

EditorAssistantBridge& EditorAssistantBridge::Get()
{
    static EditorAssistantBridge s_Instance;
    return s_Instance;
}

void EditorAssistantBridge::SetPromptHandler(PromptHandler handler)
{
    m_PromptHandler = std::move(handler);
    m_Module = m_PromptHandler ? ECS::GetActiveRegistrationModule() : ECS::ModuleRegistrationStamp{};
}

bool EditorAssistantBridge::HasPromptHandler() const
{
    return static_cast<bool>(m_PromptHandler) && IsEditorModuleActive(m_Module);
}

bool EditorAssistantBridge::OpenWithPrompt(std::string prompt) const
{
    if (!m_PromptHandler || !IsEditorModuleActive(m_Module))
        return false;
    m_PromptHandler(std::move(prompt));
    return true;
}

std::size_t EditorAssistantBridge::PurgeModuleRegistrations(std::string_view moduleId, std::uint64_t generation)
{
    if (moduleId.empty() || !m_PromptHandler || !m_Module.Matches(moduleId, generation))
        return 0;
    m_PromptHandler = {};
    m_Module = {};
    return 1;
}

void EditorAssistantBridge::AppendModulePins(std::string_view moduleId, std::vector<std::string>& outPins) const
{
    if (moduleId.empty() || !m_PromptHandler || m_Module.ModuleId != moduleId)
        return;
    outPins.push_back("assistant prompt handler");
}

} // namespace GameEngine::Editor
