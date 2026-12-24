#pragma once

#include "Localization/LocalizationDocument.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace GameEngine::Editor
{

struct LocalizationKeyUsage
{
    std::string RelativePath;
    int Line = 0;
};

struct LocalizationScanResult
{
    std::map<std::string, std::vector<LocalizationKeyUsage>> Usages;
    std::vector<std::string> UnusedCatalogKeys;
    std::vector<std::string> MissingCatalogKeys;
};

// Scans a workspace's Assets/, Scripts/, and Source/ trees for localization key references
// in .uxml, .scene, .cs, .cpp, and .h files, and compares them against `document`.
LocalizationScanResult ScanLocalizationReferences(const std::filesystem::path& workspaceRoot,
                                                  const Localization::LocalizationDocument& document);

// Discovers all *.localization catalog files under `workspaceRoot / "Assets"`, sorted by path.
std::vector<std::filesystem::path> DiscoverLocalizationCatalogs(const std::filesystem::path& workspaceRoot);

} // namespace GameEngine::Editor
