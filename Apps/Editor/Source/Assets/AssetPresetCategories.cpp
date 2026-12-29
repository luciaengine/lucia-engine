#include "Assets/AssetPresetCategories.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <mutex>
#include <string_view>
#include <unordered_map>

namespace GameEngine {
namespace {

constexpr std::array<const char*, 10> kAllPresetIconClasses = {
    "icon-preset",
    "icon-preset-grass",
    "icon-preset-ocean",
    "icon-preset-terrain-materials",
    "icon-preset-day-cycle",
    "icon-preset-particles",
    "icon-preset-graph",
    "icon-preset-procedural-graph",
    "icon-preset-anim-graph",
    "icon-preset-vfx-graph",
};

struct KnownCategorySpec
{
    const char* Id;
    const char* Label;
    const char* IconClass;
};

constexpr std::array<KnownCategorySpec, 6> kKnownCategories = {{
    { "grass",             "Grass Presets",     "icon-preset-grass" },
    { "ocean",             "Ocean Presets",     "icon-preset-ocean" },
    { "terrain-materials", "Terrain Materials", "icon-preset-terrain-materials" },
    { "day-cycle",         "Day Cycles",        "icon-preset-day-cycle" },
    { "particles",         "Particle Stacks",   "icon-preset-particles" },
    { "graph",             "Graphs",            "icon-preset-graph" },
}};

std::string ToLowerAscii(std::string_view input)
{
    std::string out;
    out.reserve(input.size());
    for (unsigned char ch : input)
        out.push_back(static_cast<char>(std::tolower(ch)));
    return out;
}

bool EndsWith(std::string_view text, std::string_view suffix)
{
    return text.size() >= suffix.size() &&
           text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string NormalizeSlug(std::string_view raw)
{
    std::string out;
    out.reserve(raw.size());
    bool lastWasDash = false;
    for (unsigned char ch : raw)
    {
        if (std::isalnum(ch))
        {
            out.push_back(static_cast<char>(std::tolower(ch)));
            lastWasDash = false;
        }
        else if (!out.empty() && !lastWasDash)
        {
            out.push_back('-');
            lastWasDash = true;
        }
    }
    while (!out.empty() && out.back() == '-')
        out.pop_back();
    return out;
}

std::string TitleCaseWords(std::string_view slug)
{
    std::string out;
    out.reserve(slug.size());
    bool capitalizeNext = true;
    for (unsigned char ch : slug)
    {
        if (ch == '-' || ch == '_' || ch == '.' || std::isspace(ch))
        {
            if (!out.empty() && out.back() != ' ')
                out.push_back(' ');
            capitalizeNext = true;
            continue;
        }
        if (capitalizeNext)
        {
            out.push_back(static_cast<char>(std::toupper(ch)));
            capitalizeNext = false;
        }
        else
        {
            out.push_back(static_cast<char>(std::tolower(ch)));
        }
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

std::string NormalizePresetVirtualPath(const std::filesystem::path& path)
{
    std::string s = path.generic_string();
    if (s.rfind("preset:/", 0) == 0 && s.rfind("preset://", 0) != 0)
        s.insert(7, "/");
    return s;
}

const KnownCategorySpec* FindKnownCategory(std::string_view id)
{
    for (const auto& spec : kKnownCategories)
    {
        if (id == spec.Id)
            return &spec;
    }
    return nullptr;
}

std::string MakeCustomPresetLabelFromPrefix(std::string_view prefix)
{
    const std::string slug = NormalizeSlug(prefix);
    if (slug.empty())
        return "Presets";
    std::string title = TitleCaseWords(slug);
    if (title.empty())
        return "Presets";
    return title + " Presets";
}

} // namespace

std::span<const char* const> AllPresetIconClasses()
{
    return kAllPresetIconClasses;
}

bool TryClassifyPresetPath(const std::filesystem::path& path,
                           std::string& outCategoryId,
                           std::string& outLabel,
                           std::string& outIconClass)
{
    outCategoryId.clear();
    outLabel.clear();
    outIconClass.clear();

    if (path.empty())
        return false;

    const std::string virtualPath = NormalizePresetVirtualPath(path);
    if (virtualPath.rfind("preset://", 0) == 0)
    {
        const std::string rawId = ToLowerAscii(virtualPath.substr(9));
        if (rawId.empty())
            return false;
        if (const KnownCategorySpec* known = FindKnownCategory(rawId))
        {
            outCategoryId = known->Id;
            outLabel = known->Label;
            outIconClass = known->IconClass;
            return true;
        }
        outCategoryId = rawId;
        std::string_view labelSource = rawId;
        if (labelSource.rfind("custom-", 0) == 0)
            labelSource.remove_prefix(7);
        outLabel = MakeCustomPresetLabelFromPrefix(labelSource);
        outIconClass = "icon-preset";
        return true;
    }

    const std::string fileName = ToLowerAscii(path.filename().string());
    if (fileName.empty())
        return false;

    const auto assignKnown = [&](const char* id) -> bool {
        if (const KnownCategorySpec* known = FindKnownCategory(id))
        {
            outCategoryId = known->Id;
            outLabel = known->Label;
            outIconClass = known->IconClass;
            return true;
        }
        return false;
    };

    if (EndsWith(fileName, ".daycycle.json"))
        return assignKnown("day-cycle");

    const std::string ext = ToLowerAscii(path.extension().string());
    if (ext == ".grass")
        return assignKnown("grass");
    if (ext == ".oceanpreset" || ext == ".oceansettings" || ext == ".oceanspectrum")
        return assignKnown("ocean");
    if (ext == ".terrainmatlib")
        return assignKnown("terrain-materials");
    if (ext == ".particlestack")
        return assignKnown("particles");
    if (ext == ".graph" || ext == ".animgraph")
        return assignKnown("graph");

    // Auto-discovery fallback for compound "*.<type>.preset.json" and simple "*.preset" / "*preset" extensions.
    if (EndsWith(fileName, ".preset.json"))
    {
        const std::string_view base = std::string_view(fileName).substr(0, fileName.size() - 12);
        const size_t dotPos = base.rfind('.');
        if (dotPos != std::string_view::npos && dotPos + 1 < base.size())
        {
            const std::string prefix = NormalizeSlug(base.substr(dotPos + 1));
            if (!prefix.empty())
            {
                outCategoryId = "custom-" + prefix;
                outLabel = MakeCustomPresetLabelFromPrefix(prefix);
                outIconClass = "icon-preset";
                return true;
            }
        }
        outCategoryId = "custom-preset";
        outLabel = "Presets";
        outIconClass = "icon-preset";
        return true;
    }

    if (ext == ".preset")
    {
        outCategoryId = "custom-preset";
        outLabel = "Presets";
        outIconClass = "icon-preset";
        return true;
    }

    if (ext.size() > 1 && ext[0] == '.' && ext.find("preset") != std::string::npos)
    {
        std::string_view stem = std::string_view(ext).substr(1);
        const size_t pos = stem.find("preset");
        std::string prefix;
        if (pos > 0)
            prefix = NormalizeSlug(stem.substr(0, pos));
        if (prefix.empty())
        {
            const std::string after = NormalizeSlug(stem.substr(pos + 6));
            prefix = after;
        }
        if (prefix.empty())
        {
            outCategoryId = "custom-preset";
            outLabel = "Presets";
        }
        else
        {
            outCategoryId = "custom-" + prefix;
            outLabel = MakeCustomPresetLabelFromPrefix(prefix);
        }
        outIconClass = "icon-preset";
        return true;
    }

    return false;
}

std::string PeekGraphKindIconClass(const std::filesystem::path& path)
{
    struct CachedGraphIcon
    {
        std::uintmax_t fileSize = 0;
        std::filesystem::file_time_type mtime{};
        std::string iconClass;
    };

    static std::mutex s_CacheMutex;
    static std::unordered_map<std::string, CachedGraphIcon> s_Cache;

    std::error_code ec;
    const auto status = std::filesystem::status(path, ec);
    if (ec || !std::filesystem::is_regular_file(status))
        return "icon-preset-graph";

    const std::uintmax_t fileSize = std::filesystem::file_size(path, ec);
    if (ec)
        return "icon-preset-graph";
    const auto mtime = std::filesystem::last_write_time(path, ec);
    if (ec)
        return "icon-preset-graph";

    const std::string key = path.string();
    {
        std::lock_guard lock(s_CacheMutex);
        if (const auto it = s_Cache.find(key);
            it != s_Cache.end() && it->second.fileSize == fileSize && it->second.mtime == mtime)
        {
            return it->second.iconClass;
        }
    }

    std::string iconClass = "icon-preset-graph";
    std::ifstream in(path, std::ios::binary);
    if (in)
    {
        std::string prefix(2048, '\0');
        in.read(prefix.data(), static_cast<std::streamsize>(prefix.size()));
        prefix.resize(static_cast<size_t>(in.gcount()));

        const size_t keyPos = prefix.find("\"kind\"");
        if (keyPos != std::string::npos)
        {
            size_t pos = keyPos + 6;
            while (pos < prefix.size() && std::isspace(static_cast<unsigned char>(prefix[pos])))
                ++pos;
            if (pos < prefix.size() && prefix[pos] == ':')
            {
                ++pos;
                while (pos < prefix.size() && std::isspace(static_cast<unsigned char>(prefix[pos])))
                    ++pos;
                if (pos < prefix.size() && prefix[pos] == '"')
                {
                    ++pos;
                    const size_t endPos = prefix.find('"', pos);
                    if (endPos != std::string::npos)
                    {
                        const std::string_view kind(prefix.data() + pos, endPos - pos);
                        if (kind == "procedural_geometry")
                            iconClass = "icon-preset-procedural-graph";
                        else if (kind == "animation")
                            iconClass = "icon-preset-anim-graph";
                        else if (kind == "vfx")
                            iconClass = "icon-preset-vfx-graph";
                    }
                }
            }
        }
    }

    {
        std::lock_guard lock(s_CacheMutex);
        s_Cache[key] = CachedGraphIcon{fileSize, mtime, iconClass};
    }
    return iconClass;
}

std::string PresetIconClassForPath(const std::filesystem::path& path)
{
    const std::string virtualPath = NormalizePresetVirtualPath(path);
    if (virtualPath.rfind("preset://", 0) != 0)
    {
        const std::string ext = ToLowerAscii(path.extension().string());
        if (ext == ".animgraph")
            return "icon-preset-anim-graph";
        if (ext == ".vfxgraph")
            return "icon-preset-vfx-graph";
        if (ext == ".graph")
            return PeekGraphKindIconClass(path);
    }

    std::string categoryId;
    std::string label;
    std::string iconClass;
    if (!TryClassifyPresetPath(path, categoryId, label, iconClass))
        return {};
    return iconClass;
}

std::vector<PresetCategoryInfo> DiscoverPresetCategories(const std::filesystem::path& assetsRoot)
{
    std::vector<PresetCategoryInfo> result;
    if (assetsRoot.empty())
        return result;

    std::error_code ec;
    if (!std::filesystem::exists(assetsRoot, ec) || !std::filesystem::is_directory(assetsRoot, ec))
        return result;

    std::unordered_map<std::string, PresetCategoryInfo> byId;
    std::filesystem::recursive_directory_iterator it(
        assetsRoot,
        std::filesystem::directory_options::skip_permission_denied,
        ec);
    const std::filesystem::recursive_directory_iterator end;

    for (; !ec && it != end; it.increment(ec))
    {
        if (ec)
        {
            ec.clear();
            continue;
        }

        const auto& entry = *it;
        const std::filesystem::path& entryPath = entry.path();
        std::error_code statusEc;

        if (entry.is_directory(statusEc) && !statusEc)
        {
            const std::string name = entryPath.filename().string();
            if (!name.empty() && name[0] == '.')
                it.disable_recursion_pending();
            continue;
        }

        if (statusEc || !entry.is_regular_file(statusEc) || statusEc)
            continue;

        std::string catId;
        std::string catLabel;
        std::string iconClass;
        if (!TryClassifyPresetPath(entryPath, catId, catLabel, iconClass))
            continue;

        auto& category = byId[catId];
        if (category.Id.empty())
        {
            category.Id = std::move(catId);
            category.Label = std::move(catLabel);
            category.IconClass = std::move(iconClass);
        }
        category.Files.push_back(entryPath);
    }

    auto sortFiles = [](std::vector<std::filesystem::path>& files) {
        std::sort(files.begin(), files.end(), [](const std::filesystem::path& a, const std::filesystem::path& b) {
            const std::string nameA = ToLowerAscii(a.filename().string());
            const std::string nameB = ToLowerAscii(b.filename().string());
            if (nameA != nameB)
                return nameA < nameB;
            return a.generic_string() < b.generic_string();
        });
    };

    // Known categories first in canonical order.
    for (const auto& spec : kKnownCategories)
    {
        auto found = byId.find(spec.Id);
        if (found != byId.end() && !found->second.Files.empty())
        {
            sortFiles(found->second.Files);
            result.push_back(std::move(found->second));
            byId.erase(found);
        }
    }

    // Auto-discovered custom categories sorted alphabetically by label.
    std::vector<PresetCategoryInfo> custom;
    custom.reserve(byId.size());
    for (auto& [id, category] : byId)
    {
        if (category.Files.empty())
            continue;
        sortFiles(category.Files);
        custom.push_back(std::move(category));
    }
    std::sort(custom.begin(), custom.end(), [](const PresetCategoryInfo& a, const PresetCategoryInfo& b) {
        const std::string labelA = ToLowerAscii(a.Label);
        const std::string labelB = ToLowerAscii(b.Label);
        if (labelA != labelB)
            return labelA < labelB;
        return a.Id < b.Id;
    });

    for (auto& category : custom)
        result.push_back(std::move(category));

    return result;
}

} // namespace GameEngine
