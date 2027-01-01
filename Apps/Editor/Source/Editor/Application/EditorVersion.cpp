#include "Editor/Application/EditorVersion.h"

#if defined(GE_WEB_PREVIEW_BUILD_COMMIT)
#include <emscripten/emscripten.h>
#else
#include "BuildInfo/BuildCommit.h"
#endif
#include "Core/EngineVersion.h"

namespace GameEngine::Editor
{
#if defined(GE_WEB_PREVIEW_BUILD_COMMIT)
// Set once by the staged browser host, before GeStartEditor creates the editor.
static std::string s_PreviewCommit;

extern "C" EMSCRIPTEN_KEEPALIVE void GeSetEditorBuildCommit(const char* commit)
{
    s_PreviewCommit = commit;
}
#endif

std::string EditorVersionText()
{
    std::string text = kEngineVersion;
    const std::string_view commit = EditorBuildCommit();
    if (!commit.empty())
    {
        text += " (";
        text += commit;
        text += ')';
    }
    return text;
}

std::string_view EditorBuildCommit()
{
#if defined(GE_WEB_PREVIEW_BUILD_COMMIT)
    return s_PreviewCommit;
#else
    return BuildInfo::kBuildCommit;
#endif
}
} // namespace GameEngine::Editor
