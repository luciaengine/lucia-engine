#pragma once

#include "ECS/ModuleRegistration.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor
{
class EditorModuleRegistries;

/// Editor-installed bridge to open the AI Assistant panel with a prefilled prompt.
/// Packages register the concrete handler; core editor surfaces call OpenWithPrompt
/// without linking against the AI Assistant package.
class EditorAssistantBridge
{
public:
    using PromptHandler = std::function<void(std::string prompt)>;

    static EditorAssistantBridge& Get();

    EditorAssistantBridge(const EditorAssistantBridge&) = delete;
    EditorAssistantBridge& operator=(const EditorAssistantBridge&) = delete;

    void SetPromptHandler(PromptHandler handler);
    bool HasPromptHandler() const;
    bool OpenWithPrompt(std::string prompt) const;

    void AppendModulePins(std::string_view moduleId, std::vector<std::string>& outPins) const;

private:
    friend class EditorModuleRegistries;

    EditorAssistantBridge() = default;

    std::size_t PurgeModuleRegistrations(std::string_view moduleId, std::uint64_t generation);

    PromptHandler m_PromptHandler;
    ECS::ModuleRegistrationStamp m_Module{};
};

} // namespace GameEngine::Editor
