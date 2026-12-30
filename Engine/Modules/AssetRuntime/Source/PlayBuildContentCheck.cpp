#include "AssetRuntime/PlayBuildContentCheck.h"

#include <algorithm>
#include <cctype>

namespace GameEngine::Assets
{
namespace
{

std::string NormalizePath(std::string_view path)
{
    std::string out(path);
    std::replace(out.begin(), out.end(), '\\', '/');
    return out;
}

bool CharEqualFold(char a, char b)
{
    return std::tolower(static_cast<unsigned char>(a)) ==
           std::tolower(static_cast<unsigned char>(b));
}

} // namespace

void PlayBuildContentChecker::SetPlan(BuildContentPlan plan)
{
    m_Plan = std::move(plan);
    m_ReportedAssets.Clear();
    m_Warnings.clear();
}

void PlayBuildContentChecker::ResetSession()
{
    m_ReportedAssets.Clear();
    m_Warnings.clear();
}

void PlayBuildContentChecker::AddAlwaysInclude(std::string_view assetPath)
{
    m_Plan.AlwaysIncludeAssets.Insert(NormalizePath(assetPath));
}

BuildStripReason PlayBuildContentChecker::ClassifyAsset(std::string_view assetPath) const
{
    const std::string normalized = NormalizePath(assetPath);

    if (m_Plan.AlwaysIncludeAssets.Contains(normalized))
        return BuildStripReason::Included;

    for (const auto& glob : m_Plan.ExcludeGlobs)
    {
        if (MatchesPathGlob(normalized, glob))
            return BuildStripReason::ExcludedByPattern;
    }

    if (m_Plan.StripUnreferenced && !m_Plan.ReferencedAssets.Contains(normalized))
        return BuildStripReason::Unreferenced;

    return BuildStripReason::Included;
}

bool PlayBuildContentChecker::RecordAssetLoad(std::string_view assetPath,
                                              std::string_view sceneName,
                                              std::string_view callstack,
                                              PlayContentWarning& outWarning)
{
    const std::string normalized = NormalizePath(assetPath);
    const BuildStripReason reason = ClassifyAsset(normalized);
    if (reason == BuildStripReason::Included)
        return false;

    if (m_ReportedAssets.Contains(normalized))
        return false;

    m_ReportedAssets.Insert(normalized);

    PlayContentWarning warning{};
    warning.AssetPath = normalized;
    warning.Reason = reason;
    warning.SceneName = std::string(sceneName);
    warning.Callstack = std::string(callstack);
    warning.RemediationAction = (reason == BuildStripReason::ExcludedByPattern)
                                    ? "Show Exclude From Build"
                                    : "Add to Always Include";

    outWarning = warning;
    m_Warnings.push_back(std::move(warning));
    return true;
}

bool PlayBuildContentChecker::MatchesPathGlob(std::string_view path, std::string_view glob)
{
    const std::string p = NormalizePath(path);
    const std::string g = NormalizePath(glob);

    size_t pi = 0;
    size_t gi = 0;
    size_t starIdx = std::string::npos;
    size_t matchIdx = 0;

    while (pi < p.size())
    {
        if (gi < g.size() && (g[gi] == '?' || CharEqualFold(p[pi], g[gi])))
        {
            ++pi;
            ++gi;
        }
        else if (gi < g.size() && g[gi] == '*')
        {
            starIdx = gi++;
            matchIdx = pi;
        }
        else if (starIdx != std::string::npos)
        {
            gi = starIdx + 1;
            pi = ++matchIdx;
        }
        else
        {
            return false;
        }
    }

    while (gi < g.size() && g[gi] == '*')
        ++gi;

    return gi == g.size();
}

} // namespace GameEngine::Assets
