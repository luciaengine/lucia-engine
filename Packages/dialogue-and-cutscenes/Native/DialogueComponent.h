#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace GameEngine::Components
{

struct DialogueActor
{
    char ScriptAssetPath[160] = "";
    char CuesAssetPath[160] = "";
    char EntryNode[64] = "arrival";
    char SpeakerName[64] = "Dispatch";
    float InteractionRadius = 4.0f;
    bool AutoStartOnApproach = false;
    bool TriggerCutsceneCues = true;
};

static_assert(std::is_trivially_copyable_v<DialogueActor>,
              "DialogueActor must remain trivially copyable for ECS");
static_assert(sizeof(DialogueActor) <= 512,
              "DialogueActor must stay <= 512 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components

namespace GameEngine::DialogueAndCutscenes
{

template <std::size_t N>
inline void CopyFixedString(char (&dst)[N], std::string_view src)
{
    const std::size_t len = std::min(src.size(), N - 1u);
    if (len > 0u)
        std::memcpy(dst, src.data(), len);
    dst[len] = '\0';
}

inline std::string_view ReadFixedString(const char* src, std::size_t maxLen)
{
    const void* nul = std::memchr(src, '\0', maxLen);
    return std::string_view(src, nul ? static_cast<std::size_t>(static_cast<const char*>(nul) - src) : maxLen);
}

} // namespace GameEngine::DialogueAndCutscenes
