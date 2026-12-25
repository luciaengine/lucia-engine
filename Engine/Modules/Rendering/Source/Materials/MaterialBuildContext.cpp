#include "Rendering/Materials/MaterialBuildContext.h"

#include "AssetCore/PathNormalization.h"
#include "Types/PathUtils.h"

#include <string>
#include <string_view>

namespace GameEngine::Rendering
{
std::filesystem::path MaterialSourceIdentity(const std::filesystem::path& materialPath,
                                             const MaterialBuildContext& context)
{
    namespace fs = std::filesystem;
    const fs::path material = fs::absolute(materialPath).lexically_normal();
    fs::path identity;
    size_t matchedRootLength = 0;
    for (const MaterialBuildContext::AssetSourceRoot& source : context.AssetSourceRoots)
    {
        const fs::path root = fs::absolute(source.Root).lexically_normal();
        const size_t rootLength = root.native().size();
        std::string relative;
        if (rootLength <= matchedRootLength || !AssetPaths::TryMakeCanonicalRelativePath(root, material, relative))
            continue;
        identity = fs::path(source.Alias) / PathFromUtf8(relative);
        matchedRootLength = rootLength;
    }
    return identity;
}

std::string MaterialSourceIdentityKey(const std::filesystem::path& materialPath, const MaterialBuildContext& context)
{
    return AssetPaths::NormalizeForRegistryKey(MaterialSourceIdentity(materialPath, context));
}

namespace
{
constexpr std::string_view kEngineShaderLabel = "engine";
}

std::string ShaderSourceIdentity(const std::filesystem::path& file, const MaterialBuildContext& context)
{
    namespace fs = std::filesystem;
    const fs::path target = fs::absolute(file).lexically_normal();
    if (!context.AdapterShaderDir.empty())
    {
        const fs::path relative = target.lexically_relative(
            fs::absolute(context.AdapterShaderDir).lexically_normal());
        if (!relative.empty() && *relative.begin() != "..")
            return std::string(kEngineShaderLabel) + "/" + relative.generic_string();
    }
    if (!context.FallbackAdapterShaderDir.empty())
    {
        const fs::path relative = target.lexically_relative(
            fs::absolute(context.FallbackAdapterShaderDir).lexically_normal());
        if (!relative.empty() && *relative.begin() != "..")
            return std::string(kEngineShaderLabel) + "/" + relative.generic_string();
    }
    return MaterialSourceIdentity(file, context).generic_string();
}

std::filesystem::path ResolveShaderSourceIdentity(const std::string& identity, const MaterialBuildContext& context)
{
    const size_t slash = identity.find('/');
    if (slash == std::string::npos)
        return {};
    const std::string_view label = std::string_view(identity).substr(0, slash);
    const std::filesystem::path relative = identity.substr(slash + 1);
    if (label == kEngineShaderLabel)
    {
        std::error_code ec;
        if (!context.AdapterShaderDir.empty())
        {
            const std::filesystem::path candidate = context.AdapterShaderDir / relative;
            if (context.FallbackAdapterShaderDir.empty() || std::filesystem::exists(candidate, ec))
                return candidate;
            ec.clear();
            const std::filesystem::path fallback = context.FallbackAdapterShaderDir / relative;
            if (std::filesystem::exists(fallback, ec))
                return fallback;
            return candidate;
        }
        if (!context.FallbackAdapterShaderDir.empty())
            return context.FallbackAdapterShaderDir / relative;
        return {};
    }
    for (const MaterialBuildContext::AssetSourceRoot& source : context.AssetSourceRoots)
        if (source.Alias == label)
            return source.Root / relative;
    return {};
}
} // namespace GameEngine::Rendering
