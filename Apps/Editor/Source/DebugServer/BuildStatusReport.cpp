#include "DebugServer/BuildStatusReport.h"

#include "Types/PathUtils.h"

#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

// The distinct lines of `lines` in first-seen order.
std::vector<std::string> UniqueLines(const std::vector<std::string>& lines)
{
    std::vector<std::string> unique;
    std::unordered_set<std::string> seen;
    for (const std::string& line : lines)
        if (seen.insert(line).second)
            unique.push_back(line);
    return unique;
}

nlohmann::json FirstLines(const std::vector<std::string>& lines, std::size_t maxLines)
{
    nlohmann::json first = nlohmann::json::array();
    for (std::size_t i = 0; i < lines.size() && i < maxLines; ++i)
        first.push_back(lines[i]);
    return first;
}

nlohmann::json DescribeProgress(const BuildProgress& progress, bool includeWarnings)
{
    const std::vector<std::string> errors = UniqueLines(progress.errors);
    const std::vector<std::string> warnings = UniqueLines(progress.warnings);
    nlohmann::json reply{{"cancelled", progress.cancelled},
                         {"progress", progress.progress},
                         {"message", progress.statusMessage},
                         {"errors", errors.size()},
                         {"errorLines", FirstLines(errors, kBuildStatusMaxErrorLines)},
                         {"warnings", warnings.size()}};
    if (includeWarnings)
        reply["warningLines"] = FirstLines(warnings, kBuildStatusMaxWarningLines);
    return reply;
}

} // namespace

nlohmann::json DescribeBuildStatus(const BuildPanel::StatusSnapshot& status, bool includeWarnings)
{
    nlohmann::json reply = DescribeProgress(status.progress, includeWarnings);
    reply["running"] = status.running;
    reply["succeeded"] = status.succeeded;
    reply["generation"] = status.generation;
    reply["outputDirectory"] = PathToUtf8(status.outputDirectory);
    auto& platforms = reply["platforms"] = nlohmann::json::array();
    for (const auto& platform : status.platforms)
    {
        nlohmann::json entry = DescribeProgress(platform.progress, includeWarnings);
        entry["platform"] = platform.platform;
        entry["running"] = platform.running;
        entry["succeeded"] = platform.succeeded;
        entry["outputDirectory"] = PathToUtf8(platform.outputDirectory);
        platforms.push_back(std::move(entry));
    }
    return reply;
}

} // namespace GameEngine::Editor
