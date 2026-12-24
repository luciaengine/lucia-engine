#include "LocalizationReferenceScanner.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>

namespace GameEngine::Editor
{
namespace
{

constexpr uintmax_t kMaxScannedFileBytes = 2u * 1024u * 1024u;

bool ShouldSkipDirectory(const std::filesystem::path& name)
{
    const std::string s = name.string();
    return s == ".git" || s == "build" || s == "Library" || s == "Temp" || s == "obj" || s == "bin" ||
           s == "node_modules";
}

bool HasScannableExtension(const std::filesystem::path& path)
{
    const std::string ext = path.extension().string();
    return ext == ".uxml" || ext == ".scene" || ext == ".cs" || ext == ".cpp" || ext == ".h" || ext == ".hpp";
}

void ScanTextForKeys(const std::string& content,
                     const std::string& relativePath,
                     std::map<std::string, std::vector<LocalizationKeyUsage>>& usages)
{
    static const std::regex kAttrPattern(
        R"RX((?:loc-key|loc|LocalizationKey)\s*=\s*"([^"]+)")RX");
    static const std::regex kCallPattern(
        R"RX((?:Resolve|Localize|GetLocalizedString)\s*\(\s*"([^"]+)")RX");

    std::istringstream stream(content);
    std::string line;
    int lineNumber = 0;
    while (std::getline(stream, line))
    {
        ++lineNumber;
        for (const std::regex* pattern : {&kAttrPattern, &kCallPattern})
        {
            for (auto it = std::sregex_iterator(line.begin(), line.end(), *pattern);
                 it != std::sregex_iterator(); ++it)
            {
                const std::string key = (*it)[1].str();
                if (!key.empty())
                    usages[key].push_back({relativePath, lineNumber});
            }
        }
    }
}

} // namespace

LocalizationScanResult ScanLocalizationReferences(const std::filesystem::path& workspaceRoot,
                                                  const Localization::LocalizationDocument& document)
{
    LocalizationScanResult result;
    std::error_code ec;
    if (workspaceRoot.empty() || !std::filesystem::is_directory(workspaceRoot, ec))
        return result;

    for (const char* subdir : {"Assets", "Scripts", "Source"})
    {
        const std::filesystem::path root = workspaceRoot / subdir;
        if (!std::filesystem::is_directory(root, ec))
            continue;
        std::filesystem::recursive_directory_iterator it(
            root, std::filesystem::directory_options::skip_permission_denied, ec);
        std::filesystem::recursive_directory_iterator end;
        for (; !ec && it != end; it.increment(ec))
        {
            if (it->is_directory(ec))
            {
                if (ShouldSkipDirectory(it->path().filename()))
                    it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec) || !HasScannableExtension(it->path()))
                continue;
            const uintmax_t size = it->file_size(ec);
            if (ec || size > kMaxScannedFileBytes)
            {
                ec.clear();
                continue;
            }
            std::ifstream input(it->path(), std::ios::binary);
            if (!input)
                continue;
            const std::string bytes{std::istreambuf_iterator<char>(input), {}};
            const std::string relative = std::filesystem::relative(it->path(), workspaceRoot, ec).generic_string();
            ScanTextForKeys(bytes, ec ? it->path().filename().string() : relative, result.Usages);
            ec.clear();
        }
        ec.clear();
    }

    std::set<std::string> catalogKeys;
    for (const auto& [id, entry] : document.Entries())
        catalogKeys.insert(entry.Key);

    for (const std::string& key : catalogKeys)
    {
        if (!result.Usages.contains(key))
            result.UnusedCatalogKeys.push_back(key);
    }
    for (const auto& [key, locations] : result.Usages)
    {
        if (!catalogKeys.contains(key))
            result.MissingCatalogKeys.push_back(key);
    }
    return result;
}

std::vector<std::filesystem::path> DiscoverLocalizationCatalogs(const std::filesystem::path& workspaceRoot)
{
    std::vector<std::filesystem::path> catalogs;
    std::error_code ec;
    const std::filesystem::path assetsRoot = workspaceRoot / "Assets";
    if (workspaceRoot.empty() || !std::filesystem::is_directory(assetsRoot, ec))
        return catalogs;

    std::filesystem::recursive_directory_iterator it(
        assetsRoot, std::filesystem::directory_options::skip_permission_denied, ec);
    std::filesystem::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        if (it->is_directory(ec))
        {
            if (ShouldSkipDirectory(it->path().filename()))
                it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec) && it->path().extension() == ".localization")
            catalogs.push_back(it->path());
    }
    std::sort(catalogs.begin(), catalogs.end());
    return catalogs;
}

} // namespace GameEngine::Editor
