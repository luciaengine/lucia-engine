#pragma once

#include "Core/EngineAPI.h"

#include <cstdint>
#include <format>
#include <string>
#include <string_view>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
}

namespace GameEngine::PageResources
{

inline constexpr int32_t kOk = 0;
inline constexpr int32_t kFailed = -1;
inline constexpr uint32_t kInvalidAsset = 0;

/// Records `message` as the last error; GetLastError returns it until the next failure.
GE_API void SetLastError(std::string message);

template <class... Args>
void SetLastError(std::format_string<Args...> format, Args&&... args)
{
    SetLastError(std::format(format, std::forward<Args>(args)...));
}

/// Last error message recorded in GameEngine::PageResources.
GE_API const std::string& GetLastError();

/// Keeps `text` alive until the next call and returns its NUL-terminated pointer.
GE_API const char* ReturnString(std::string text);

/// True when `renderServices` is not null; otherwise records that `call` needs a renderer.
GE_API bool RequireRenderer(const Engine::Renderer::RenderServices* renderServices, std::string_view call);

} // namespace GameEngine::PageResources
