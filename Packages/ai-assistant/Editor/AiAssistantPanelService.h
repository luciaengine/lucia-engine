#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#if defined(__EMSCRIPTEN__)
namespace JobSystem
{
class JobChannel;
}
#endif

namespace GameEngine
{
/// Hands text to the AI Assistant panel's prompt from outside the panel ("Ask the AI
/// Assistant" on a mark-up). Main thread only.
class AiAssistantPanelService
{
public:
    using Preview = std::shared_ptr<const std::vector<uint8_t>>;
    struct Origin
    {
        std::string Author, Source, Parent;
    };

    /// Text the open panel adds to its prompt at its next update, the field focused; a second
    /// call before then replaces it.
    static void Prefill(std::string text, std::filesystem::path project = {}, Preview image = {}, Origin origin = {});
    /// The text waiting for the prompt, once: empty when none waits.
    static std::string TakePrefill(const std::filesystem::path& project = {}, Preview* image = nullptr,
                                   Origin* origin = nullptr);

    /// Plain text for manual review in the same project. Nothing is sent to a guest here.
    static void RememberReply(std::filesystem::path project, std::string text);
    static std::string ReplyFor(const std::filesystem::path& project);
#if defined(__EMSCRIPTEN__)
    /// Available while the browser editor host is attached. Main thread only.
    static JobSystem::JobChannel* BrowserRequests();
    /// Run an input action during the editor frame, where browser storage can yield.
    static void QueueBrowserFrameAction(std::function<void()> action);
#endif
};
} // namespace GameEngine
