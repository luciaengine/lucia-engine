#include "Startup/EditorPathPolicy.h"

#include "Startup/BuiltinAssetSync.h"

#include "Editor/EditorPaths.h"
#include "Platform/Shell.h"

#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace GameEngine::Editor::Startup
{
namespace
{
bool ForceBuiltinAssetSync()
{
    const char* env = std::getenv("GE_FORCE_BUILTIN_ASSET_SYNC");
    return env != nullptr && env[0] == '1' && env[1] == '\0';
}

bool HasRequiredEditorMirrorFiles(const std::filesystem::path& dst)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto existsFile = [&ec](const fs::path& p) -> bool {
        ec.clear();
        return fs::is_regular_file(p, ec) && !ec;
    };
    return existsFile(BuiltinManifestPathFor(dst)) &&
           existsFile(dst / "UI" / "theme.css") &&
           existsFile(dst / "UI" / "layout.uxml") &&
           existsFile(dst / "UI" / "theme" / "core.css");
}
} // namespace

std::filesystem::path GetEditorInstallAssetsRoot()
{
    return GameEngine::Editor::GetEditorGlobalPaths().installAssetsRoot;
}

std::filesystem::path GetDefaultProjectRoot()
{
    return GameEngine::Editor::GetEditorGlobalPaths().defaultProjectRoot;
}

std::filesystem::path GetEditorUserAssetsRoot()
{
    return GameEngine::Editor::GetEditorGlobalPaths().userAssetsRoot;
}

bool EnsureEditorUserAssetsSeeded(std::string* outError, BuiltinSyncStats* outStats)
{
    const auto src = GetEditorInstallAssetsRoot();
    const auto dst = GetEditorUserAssetsRoot();
    const auto stampPath = BuiltinStampPathFor(dst);
    const std::string expectedSignature =
        ComputeInstallTreeSignature(src, Platform::GetExecutablePath());

    BuiltinSyncStats stats;
    if (!ForceBuiltinAssetSync() &&
        !expectedSignature.empty() &&
        IsBuiltinMirrorStampCurrent(stampPath, expectedSignature) &&
        HasRequiredEditorMirrorFiles(dst))
    {
        if (outStats)
            *outStats = stats;
        return true;
    }

    // If the user assets root already exists, copy new defaults without removing
    // custom extra files. Shipped render pipelines and shaders are engine-owned and
    // force-refreshed (byte-identical copies are skipped so unchanged assets keep
    // their mtimes). On macOS, the whole mirror is engine-owned so a single pass
    // covers missing files, updates, and shipped tracking. Files a previous install
    // shipped that the current one no longer does are pruned via the manifest beside
    // the mirror, so removed builtins cannot linger in the mirror and shadow current
    // behavior.
    std::vector<std::string> shipped;
#if defined(__APPLE__)
    /* The whole mirror is engine-owned: when the bundle stamp changes, one pass
       byte-compares it against the freshly built bundle, so a build is enough to
       make the next editor session current — no "delete Application Support"
       hammer needed. Files the user added that the bundle never shipped are
       untouched (the prune removes only manifest-listed builtins). */
    bool ok = RefreshOwnedTree(src, dst,
                               {.RelativeRoot = "", .AssetKind = "editor asset"},
                               shipped, stats, outError);
#else
    bool ok = CopyMissingFilesRecursive(src, dst, outError) &&
              RefreshOwnedTree(src, dst,
                               {.RelativeRoot = "RenderPipelines",
                                .AssetKind = "render pipeline",
                                .Recursive = false,
                                .Extensions = {".rendergraph", ".renderpipeline"}},
                               shipped, stats, outError) &&
              RefreshOwnedTree(src, dst,
                               {.RelativeRoot = "Shaders", .AssetKind = "shader"},
                               shipped, stats, outError);
#endif
    if (ok)
    {
        ok = PruneStaleOwnedFiles(dst, BuiltinManifestPathFor(dst), shipped, stats, outError);
    }
    if (ok && !expectedSignature.empty())
    {
        (void)WriteBuiltinMirrorStamp(stampPath, expectedSignature, nullptr);
    }
    if (outStats)
    {
        *outStats = stats;
    }
    return ok;
}
} // namespace GameEngine::Editor::Startup
