#include "Rendering/ShaderGraph/SgGraphFileIO.h"

#include "Rendering/Core/HotReloadIntegration.h"
#include "Rendering/ShaderGraph/SgGraphCompiler.h"
#include "Rendering/ShaderGraph/SgNodeReflector.h"
#include "Rendering/ShaderGraph/SgPseudoNodes.h"
#include "Rendering/ShaderGraph/SgTagParser.h"

#include <atomic>
#include <fstream>
#include <mutex>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <climits>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace GameEngine::ShaderGraph
{
namespace
{

std::mutex g_SharedLibraryMutex;
std::shared_ptr<const SgNodeLibraryIndex> g_SharedLibrary;
std::filesystem::path g_SharedLibraryProjectRoot;
std::atomic<std::uint64_t> g_AssetRevision{0};
std::filesystem::path g_RegisteredEngineGraphNodesRoot;
std::filesystem::path g_ProjectGraphAssetsRoot;

} // namespace

std::filesystem::path ReferencedGraphAsset(std::string_view typeId)
{
    std::string_view extension;
    if (typeId.starts_with("Function/"))
    {
        typeId.remove_prefix(std::string_view("Function/").size());
        extension = ".function.glsl";
    }
    else if (typeId.starts_with("Collection/"))
    {
        typeId.remove_prefix(std::string_view("Collection/").size());
        extension = ".collection.glsl";
    }
    else
        return {};
    const std::filesystem::path name(typeId);
    if (name.empty() || name.has_root_path() || name != name.lexically_normal() ||
        *name.begin() == "..")
        return {};
    return name.generic_string() + std::string(extension);
}

void SetProjectGraphAssetsRoot(std::filesystem::path root)
{
    std::lock_guard lock(g_SharedLibraryMutex);
    if (g_ProjectGraphAssetsRoot != root)
    {
        g_ProjectGraphAssetsRoot = std::move(root);
        ++g_AssetRevision;
        g_SharedLibrary.reset();
    }
}

std::filesystem::path FindProjectNodesRoot(const std::filesystem::path& graphPath)
{
    std::lock_guard lock(g_SharedLibraryMutex);
    if (!g_ProjectGraphAssetsRoot.empty())
    {
        const auto relative = graphPath.lexically_relative(g_ProjectGraphAssetsRoot);
        if (graphPath.empty() || (!relative.empty() && *relative.begin() != ".."))
            return g_ProjectGraphAssetsRoot;
    }
    auto dir = graphPath.parent_path();
    while (!dir.empty() && dir != dir.root_path())
    {
        if (dir.filename() == "Assets")
            return dir;
        dir = dir.parent_path();
    }
    // Preview materializations live under the workspace cache, outside the asset mount.
    return g_ProjectGraphAssetsRoot;
}

std::shared_ptr<const SgNodeLibraryIndex> GetSharedNodeLibraryIndex(const std::filesystem::path& projectNodesRoot)
{
    std::lock_guard<std::mutex> lock(g_SharedLibraryMutex);
    if (g_SharedLibrary && g_SharedLibraryProjectRoot == projectNodesRoot)
        return g_SharedLibrary;

    g_SharedLibrary = std::make_shared<SgNodeLibraryIndex>(
        SgNodeReflector::BuildIndex(GetEngineGraphNodesRoot(), projectNodesRoot));
    g_SharedLibraryProjectRoot = projectNodesRoot;
    return g_SharedLibrary;
}

std::uint64_t GetShaderGraphAssetRevision()
{
    return g_AssetRevision.load(std::memory_order_relaxed);
}

void InvalidateSharedNodeLibraryIndex()
{
    std::lock_guard<std::mutex> lock(g_SharedLibraryMutex);
    ++g_AssetRevision;
    g_SharedLibrary.reset();
    g_SharedLibraryProjectRoot.clear();
}

SgGraphFile LoadGraphFile(const std::filesystem::path& path)
{
    SgGraphFile file;
    const SgParsedFile parsed = ParseShaderGraphFile(path);
    file.TagBlock = parsed.TagBlock;
    file.Body = parsed.Body;
    file.Document = ParseGraphDocumentFromTags(parsed.TagBlock);
    return file;
}

std::string SerializeGraphFileText(const SgGraphDocument& doc, const std::string& body)
{
    std::string serialized = SerializeGraphDocumentTags(doc);
    if (!body.empty() && body[0] != '\n')
        serialized += '\n';
    serialized += body;
    return serialized;
}

bool WriteGraphFileTextIfChanged(const std::filesystem::path& path, const std::string& text)
{
    try
    {
        // Text-mode read matches the text-mode write below (CRLF-normalized on
        // Windows), so an unchanged file compares equal on every platform.
        std::ifstream in(path);
        if (in)
        {
            const std::string existing((std::istreambuf_iterator<char>(in)),
                                       std::istreambuf_iterator<char>());
            if (existing == text)
                return true;
        }

        {
            std::ofstream out(path);
            if (!(out << text) || !out.flush())
                return false;
        }
        // Generated surfaces live under the shader cache root, which no file watcher
        // reports, so the writer announces its own edit to the compile path's source cache.
        if (path.stem().extension() == ".function" || path.stem().extension() == ".collection")
            InvalidateSharedNodeLibraryIndex();
        Rendering::NotifyShaderSourcesChanged();
        return true;
    }
    catch (...)
    {
        return false;
    }
}

bool SaveGraphFile(const std::filesystem::path& path, const SgGraphDocument& doc, const std::string& body)
{
    return WriteGraphFileTextIfChanged(path, SerializeGraphFileText(doc, body));
}

bool SaveCompiledGraphFile(const std::filesystem::path& path, const SgGraphDocument& doc,
                           const SgNodeLibraryIndex& library)
{
    const SgCompileResult compiled = SgGraphCompiler::Compile(doc, library);
    if (!compiled.Success)
        return false;
    return SaveGraphFile(path, doc, compiled.Body);
}

namespace
{

std::filesystem::path GetExecutableDirectoryForGraphNodes()
{
#if defined(__APPLE__)
    char exePath[PATH_MAX]{};
    uint32_t size = static_cast<uint32_t>(sizeof(exePath));
    if (_NSGetExecutablePath(exePath, &size) != 0)
        return {};
    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(exePath, ec);
    return ec ? std::filesystem::path(exePath).parent_path() : canonical.parent_path();
#elif defined(_WIN32)
    wchar_t buffer[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
        return {};
    return std::filesystem::path(buffer).parent_path();
#elif defined(__linux__)
    std::error_code ec;
    const std::filesystem::path executable = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::filesystem::path{} : executable.parent_path();
#else
    return {};
#endif
}

// The install-assets layout rule, as ApplicationPaths::InstallAssetsRootFor states it: inside a macOS
// app bundle (<App>.app/Contents/MacOS) the root is Contents/Resources/Assets, and <exe>/Assets
// everywhere else. This is a copy, not the owner: GameEngineRendering is linked standalone by its
// own test executables and cannot call ApplicationPaths. A host that can registers the owner's answer
// through SetEngineGraphNodesRoot, and this copy is then never asked. ShaderGraphNodesRootTests
// pins it to the owner's answer.
std::filesystem::path InstallAssetsRootForGraphNodes(const std::filesystem::path& exeDir)
{
#if defined(__APPLE__)
    if (exeDir.filename() == "MacOS" && exeDir.parent_path().filename() == "Contents")
        return exeDir.parent_path() / "Resources" / "Assets";
#endif
    return exeDir / "Assets";
}

} // namespace

void SetEngineGraphNodesRoot(std::filesystem::path root)
{
    std::lock_guard<std::mutex> lock(g_SharedLibraryMutex);
    if (g_RegisteredEngineGraphNodesRoot == root)
        return;
    g_RegisteredEngineGraphNodesRoot = std::move(root);
    // A library indexed before the root was known is empty; rebuild on next use.
    ++g_AssetRevision;
    g_SharedLibrary.reset();
    g_SharedLibraryProjectRoot.clear();
}

std::filesystem::path GetEngineGraphNodesRoot()
{
    if (!g_RegisteredEngineGraphNodesRoot.empty())
        return g_RegisteredEngineGraphNodesRoot;
    // Anchored to the executable directory, never derived from __FILE__ or the working
    // directory — a source-tree path is absent the moment the build output is shipped or
    // relocated, and a relative __FILE__ (clang through a ccache base_dir) resolves against
    // whatever directory the process happens to be in.
    const std::filesystem::path exeDir = GetExecutableDirectoryForGraphNodes();
    if (exeDir.empty())
        return {};

    const std::filesystem::path nodesRoot =
        (InstallAssetsRootForGraphNodes(exeDir) / "Shaders" / "Graph" / "Nodes").lexically_normal();
    std::error_code ec;
    return std::filesystem::exists(nodesRoot, ec) ? nodesRoot : std::filesystem::path{};
}

std::filesystem::path GetDefaultNodeLibraryCachePath(const std::filesystem::path& projectRoot)
{
    return projectRoot / ".cache" / "shadergraph" / "nodes.json";
}

} // namespace GameEngine::ShaderGraph
