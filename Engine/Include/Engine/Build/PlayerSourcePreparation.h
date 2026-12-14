#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{

/// Each platform keeps its own generated sources and incremental CMake tree.
std::filesystem::path GetPlayerBuildProjectDirectory(const std::filesystem::path& projectRoot,
                                                     std::string_view platformName);

struct PlayerCMakeTemplateValues
{
    std::string_view FileSafeGameName;
    std::string_view GameName;
    std::string_view SdkCMakeDir;
    std::string_view DiscoveredSources;
    std::string_view UserIncludeDirs;
    std::string_view AppIconSection;
};

/// Expands the SDK Player CMake template. Values are literal text and can contain marker names.
std::string ExpandPlayerCMakeTemplate(std::string_view source, const PlayerCMakeTemplateValues& values);

/// The Editor's conventional custom Player source tree. Native gameplay sources
/// elsewhere in Assets belong to the separately staged user module.
std::vector<std::filesystem::path> CollectCustomPlayerSources(const std::filesystem::path& assetRoot);

/// Prepares the desktop executable's source list. Custom sources are read-only;
/// a custom main.cpp or PlayerApplication.cpp replaces the default application.
/// Otherwise DesktopSources.txt in the SDK selects templates to refresh ONLY in
/// generatedSourceDir (normally <project>/.Build/Player/<platform>/Source).
/// Old Assets/Source template copies have no ownership marker and remain custom
/// project files; exporting never overwrites or deletes them.
bool PreparePlayerSources(const std::filesystem::path& templateDir,
                          const std::filesystem::path& generatedSourceDir,
                          const std::vector<std::filesystem::path>& customSources,
                          std::vector<std::filesystem::path>& sources,
                          std::string& error);

} // namespace GameEngine
