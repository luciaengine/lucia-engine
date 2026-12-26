#pragma once

#include "Assets/Packages/PackageVersion.h"

namespace GameEngine::PackageUpstream
{
inline bool TryParseSemverTag(std::string_view text, PackageVersion& out)
{
    if (text.starts_with('v') || text.starts_with('V'))
        text.remove_prefix(1);
    return PackageVersion::TryParse(text, out);
}

inline std::string DeriveUpstreamLabel(std::string_view url)
{
    while (!url.empty() && url.back() == '/')
        url.remove_suffix(1);
    const size_t slash = url.rfind('/');
    std::string_view name = slash == std::string_view::npos ? url : url.substr(slash + 1);
    if (name.ends_with(".git"))
        name.remove_suffix(4);
    return name.empty() ? std::string(url) : std::string(name);
}
} // namespace GameEngine::PackageUpstream
