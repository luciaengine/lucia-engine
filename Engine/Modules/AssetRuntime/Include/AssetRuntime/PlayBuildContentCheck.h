#pragma once

#include "Types/FlatSet.h"
#include "Types/Types.h"

#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Assets
{

enum class BuildStripReason : uint8
{
    Included = 0,
    Unreferenced,
    ExcludedByPattern,
};

struct BuildContentPlan
{
    bool StripUnreferenced = false;
    FlatSet<std::string> ReferencedAssets;
    FlatSet<std::string> AlwaysIncludeAssets;
    std::vector<std::string> ExcludeGlobs;
};

struct PlayContentWarning
{
    std::string AssetPath;
    BuildStripReason Reason = BuildStripReason::Unreferenced;
    std::string SceneName;
    std::string Callstack;
    std::string RemediationAction;
};

/// Evaluates export asset-stripping rules during Play and emits one warning per omitted asset load.
class PlayBuildContentChecker
{
  public:
    void SetPlan(BuildContentPlan plan);
    const BuildContentPlan& Plan() const { return m_Plan; }

    void ResetSession();

    /// Adds `assetPath` to the Always Include list so subsequent checks accept it.
    void AddAlwaysInclude(std::string_view assetPath);

    /// Checks whether `assetPath` would be shipped by the active build plan.
    BuildStripReason ClassifyAsset(std::string_view assetPath) const;

    /// Records a runtime load during Play. Returns a warning the first time an omitted asset loads.
    bool RecordAssetLoad(std::string_view assetPath,
                         std::string_view sceneName,
                         std::string_view callstack,
                         PlayContentWarning& outWarning);

    const std::vector<PlayContentWarning>& Warnings() const { return m_Warnings; }

    static bool MatchesPathGlob(std::string_view path, std::string_view glob);

  private:
    BuildContentPlan m_Plan{};
    FlatSet<std::string> m_ReportedAssets;
    std::vector<PlayContentWarning> m_Warnings;
};

} // namespace GameEngine::Assets
