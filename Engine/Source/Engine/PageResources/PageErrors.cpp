#include "Engine/PageResources/PageErrors.h"

#include <utility>

namespace GameEngine::PageResources
{

namespace
{

std::string g_LastError;
std::string g_ReturnedString;

} // namespace

void SetLastError(std::string message)
{
    g_LastError = std::move(message);
}

const std::string& GetLastError()
{
    return g_LastError;
}

const char* ReturnString(std::string text)
{
    g_ReturnedString = std::move(text);
    return g_ReturnedString.c_str();
}

bool RequireRenderer(const Engine::Renderer::RenderServices* renderServices, std::string_view call)
{
    if (!renderServices)
        SetLastError("{} needs the renderer that ge_create brings up.", call);
    return renderServices != nullptr;
}

} // namespace GameEngine::PageResources
