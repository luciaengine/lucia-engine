// Native C++ preset loader for @dgreenheck/ez-tree JSON presets.
// Portions adapted from EZ-Tree, MIT License.
// Copyright (c) 2024 Daniel Greenheck.

#include "EZTree/EZTreeOptions.h"

#include "Core/ApplicationPaths.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <sstream>
#include <system_error>

namespace GameEngine::EZTree
{
namespace
{

const std::array<PresetInfo, 16> kPresets{{
    {"ash_large", "Ash Large"},
    {"ash_medium", "Ash Medium"},
    {"ash_small", "Ash Small"},
    {"aspen_large", "Aspen Large"},
    {"aspen_medium", "Aspen Medium"},
    {"aspen_small", "Aspen Small"},
    {"bush_1", "Bush 1"},
    {"bush_2", "Bush 2"},
    {"bush_3", "Bush 3"},
    {"oak_large", "Oak Large"},
    {"oak_medium", "Oak Medium"},
    {"oak_small", "Oak Small"},
    {"pine_large", "Pine Large"},
    {"pine_medium", "Pine Medium"},
    {"pine_small", "Pine Small"},
    {"trellis", "Trellis"},
}};

bool IsKnownPreset(std::string_view name)
{
    for (const auto& preset : kPresets)
    {
        if (preset.name == name)
            return true;
    }
    return false;
}

template <typename T>
void AssignIfPresent(const nlohmann::json& j, const char* key, T& out)
{
    if (auto it = j.find(key); it != j.end() && !it->is_null())
        out = it->get<T>();
}

void AssignColorIfPresent(const nlohmann::json& j, const char* key, uint32& out)
{
    auto it = j.find(key);
    if (it == j.end() || it->is_null())
        return;
    if (it->is_number_unsigned())
    {
        out = static_cast<uint32>(it->get<uint64_t>()) & 0xFFFFFFu;
    }
    else if (it->is_number_integer())
    {
        out = static_cast<uint32>(it->get<int64_t>()) & 0xFFFFFFu;
    }
    else if (it->is_array() && it->size() >= 3)
    {
        const auto toByte = [](float v) -> uint32
        {
            return static_cast<uint32>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        };
        out = (toByte((*it)[0].get<float>()) << 16) |
              (toByte((*it)[1].get<float>()) << 8) |
              toByte((*it)[2].get<float>());
    }
    else if (it->is_string())
    {
        std::string_view s = it->get_ref<const std::string&>();
        if (s.starts_with("#"))
            s.remove_prefix(1);
        else if (s.starts_with("0x") || s.starts_with("0X"))
            s.remove_prefix(2);
        else
            return;
        if (s.size() != 6 && s.size() != 8)
            return;
        uint32 parsed = 0;
        const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), parsed, 16);
        if (ec == std::errc{} && ptr == s.data() + s.size())
            out = parsed & 0xFFFFFFu;
    }
}

template <typename T, size_t N>
void AssignMapArray(const nlohmann::json& j, const char* key, std::array<T, N>& out)
{
    const auto it = j.find(key);
    if (it == j.end())
        return;
    if (it->is_array())
    {
        const size_t count = std::min(N, it->size());
        for (size_t i = 0; i < count; ++i)
        {
            if (!(*it)[i].is_null())
                out[i] = (*it)[i].get<T>();
        }
        return;
    }
    if (!it->is_object())
        return;
    for (size_t i = 0; i < N; ++i)
    {
        const std::string idx = std::to_string(i);
        if (auto item = it->find(idx); item != it->end() && !item->is_null())
            out[i] = item->get<T>();
    }
}

Mathematics::Vector3 ReadVec3(const nlohmann::json& j, const Mathematics::Vector3& fallback)
{
    Mathematics::Vector3 out = fallback;
    AssignIfPresent(j, "x", out.x);
    AssignIfPresent(j, "y", out.y);
    AssignIfPresent(j, "z", out.z);
    return out;
}

void ApplyPresetJson(const nlohmann::json& json, TreeOptions& out)
{
    AssignIfPresent(json, "seed", out.seed);
    if (auto it = json.find("type"); it != json.end() && it->is_string())
        out.type = TreeTypeFromString(it->get<std::string>(), out.type);

    if (auto bark = json.find("bark"); bark != json.end() && bark->is_object())
    {
        if (auto it = bark->find("type"); it != bark->end() && it->is_string())
            out.bark.type = BarkTypeFromString(it->get<std::string>(), out.bark.type);
        AssignColorIfPresent(*bark, "tint", out.bark.tint);
        AssignIfPresent(*bark, "flatShading", out.bark.flatShading);
        AssignIfPresent(*bark, "textured", out.bark.textured);
        if (auto scale = bark->find("textureScale"); scale != bark->end() && scale->is_object())
        {
            AssignIfPresent(*scale, "x", out.bark.textureScale.x);
            AssignIfPresent(*scale, "y", out.bark.textureScale.y);
        }
    }

    if (auto branch = json.find("branch"); branch != json.end() && branch->is_object())
    {
        AssignIfPresent(*branch, "levels", out.branch.levels);
        out.branch.levels = std::min<uint32>(out.branch.levels, 3u);
        AssignMapArray(*branch, "angle", out.branch.angle);
        AssignMapArray(*branch, "children", out.branch.children);
        if (auto force = branch->find("force"); force != branch->end() && force->is_object())
        {
            if (auto direction = force->find("direction"); direction != force->end() && direction->is_object())
                out.branch.forceDirection = ReadVec3(*direction, out.branch.forceDirection);
            AssignIfPresent(*force, "strength", out.branch.forceStrength);
        }
        AssignMapArray(*branch, "gnarliness", out.branch.gnarliness);
        AssignMapArray(*branch, "length", out.branch.length);
        AssignMapArray(*branch, "radius", out.branch.radius);
        AssignMapArray(*branch, "sections", out.branch.sections);
        AssignMapArray(*branch, "segments", out.branch.segments);
        AssignMapArray(*branch, "start", out.branch.start);
        AssignMapArray(*branch, "taper", out.branch.taper);
        AssignMapArray(*branch, "twist", out.branch.twist);
    }

    if (auto leaves = json.find("leaves"); leaves != json.end() && leaves->is_object())
    {
        if (auto it = leaves->find("type"); it != leaves->end() && it->is_string())
            out.leaves.type = LeafTypeFromString(it->get<std::string>(), out.leaves.type);
        if (auto it = leaves->find("billboard"); it != leaves->end() && it->is_string())
            out.leaves.billboard = BillboardModeFromString(it->get<std::string>(), out.leaves.billboard);
        AssignIfPresent(*leaves, "angle", out.leaves.angle);
        AssignIfPresent(*leaves, "count", out.leaves.count);
        AssignIfPresent(*leaves, "start", out.leaves.start);
        AssignIfPresent(*leaves, "size", out.leaves.size);
        AssignIfPresent(*leaves, "sizeVariance", out.leaves.sizeVariance);
        AssignColorIfPresent(*leaves, "tint", out.leaves.tint);
        AssignIfPresent(*leaves, "alphaTest", out.leaves.alphaTest);
        AssignIfPresent(*leaves, "roundedNormals", out.leaves.roundedNormals);
    }

    if (auto wind = json.find("wind"); wind != json.end() && wind->is_object())
    {
        AssignIfPresent(*wind, "enabled", out.wind.enabled);
        if (auto strength = wind->find("strength"); strength != wind->end() && strength->is_object())
            out.wind.strength = ReadVec3(*strength, out.wind.strength);
        AssignIfPresent(*wind, "frequency", out.wind.frequency);
        AssignIfPresent(*wind, "scale", out.wind.scale);
    }

    if (auto trellis = json.find("trellis"); trellis != json.end() && trellis->is_object())
    {
        AssignIfPresent(*trellis, "enabled", out.trellis.enabled);
        if (auto position = trellis->find("position"); position != trellis->end() && position->is_object())
            out.trellis.position = ReadVec3(*position, out.trellis.position);
        AssignIfPresent(*trellis, "width", out.trellis.width);
        AssignIfPresent(*trellis, "height", out.trellis.height);
        AssignIfPresent(*trellis, "spacing", out.trellis.spacing);
        if (auto force = trellis->find("force"); force != trellis->end() && force->is_object())
        {
            AssignIfPresent(*force, "strength", out.trellis.forceStrength);
            AssignIfPresent(*force, "maxDistance", out.trellis.forceMaxDistance);
            AssignIfPresent(*force, "falloff", out.trellis.forceFalloff);
        }
        AssignIfPresent(*trellis, "cylinderRadius", out.trellis.cylinderRadius);
        AssignIfPresent(*trellis, "visible", out.trellis.visible);
        AssignColorIfPresent(*trellis, "color", out.trellis.color);
    }
}

std::string_view TrimAscii(std::string_view s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
        s.remove_suffix(1);
    return s;
}

std::string LowerAscii(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

std::string FormatRgbHex(uint32 rgb)
{
    std::ostringstream oss;
    oss << "#" << std::uppercase << std::hex << std::setfill('0') << std::setw(6) << (rgb & 0xFFFFFFu);
    return oss.str();
}

nlohmann::json ParseSpeciesScalarOrArray(std::string_view raw)
{
    const std::string_view v = TrimAscii(raw);
    if (v.size() >= 2 && ((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\'')))
        return std::string(v.substr(1, v.size() - 2));
    if (v.size() >= 2 && v.front() == '[' && v.back() == ']')
    {
        nlohmann::json arr = nlohmann::json::array();
        const std::string_view inner = v.substr(1, v.size() - 2);
        size_t pos = 0;
        while (pos <= inner.size())
        {
            const size_t comma = inner.find(',', pos);
            const std::string_view item = TrimAscii(comma == std::string_view::npos
                                                        ? inner.substr(pos)
                                                        : inner.substr(pos, comma - pos));
            if (!item.empty())
                arr.push_back(ParseSpeciesScalarOrArray(item));
            if (comma == std::string_view::npos)
                break;
            pos = comma + 1;
        }
        return arr;
    }
    const std::string lower = LowerAscii(v);
    if (lower == "true")
        return true;
    if (lower == "false")
        return false;
    if (!v.starts_with("#") && !v.starts_with("0x") && !v.starts_with("0X"))
    {
        char* end = nullptr;
        const std::string copy(v);
        const double num = std::strtod(copy.c_str(), &end);
        if (end != copy.c_str() && *end == '\0' && std::isfinite(num))
        {
            if (v.find('.') == std::string_view::npos && v.find('e') == std::string_view::npos &&
                v.find('E') == std::string_view::npos && num >= 0.0 && num <= 4294967295.0)
                return static_cast<uint64_t>(num);
            return num;
        }
    }
    return std::string(v);
}

void SetNestedJsonPath(nlohmann::json& root, std::string_view dottedKey, nlohmann::json value)
{
    if (dottedKey == "trunk.height")
        dottedKey = "branch.length.0";
    else if (dottedKey == "trunk.radius")
        dottedKey = "branch.radius.0";

    nlohmann::json* cur = &root;
    size_t pos = 0;
    while (pos <= dottedKey.size())
    {
        const size_t dot = dottedKey.find('.', pos);
        const std::string part(dottedKey.substr(pos, dot == std::string_view::npos ? dot : dot - pos));
        if (dot == std::string_view::npos)
        {
            (*cur)[part] = std::move(value);
            return;
        }
        if (!cur->contains(part) || !(*cur)[part].is_object())
            (*cur)[part] = nlohmann::json::object();
        cur = &((*cur)[part]);
        pos = dot + 1;
    }
}

bool ParseSpeciesKeyValueToJson(std::string_view text, nlohmann::json& outJson, std::string* outError)
{
    outJson = nlohmann::json::object();
    std::string currentSection;
    size_t pos = 0;
    size_t lineNo = 0;
    while (pos < text.size())
    {
        ++lineNo;
        const size_t nl = text.find('\n', pos);
        std::string_view line = nl == std::string_view::npos ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        line = TrimAscii(line);
        pos = (nl == std::string_view::npos) ? text.size() : (nl + 1);

        if (line.empty() || line.starts_with('#') || line.starts_with(';') || line.starts_with("//"))
            continue;
        if (line.size() >= 2 && line.front() == '[' && line.back() == ']')
        {
            currentSection = std::string(TrimAscii(line.substr(1, line.size() - 2)));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos)
        {
            if (outError)
                *outError = "Malformed line " + std::to_string(lineNo) + " in .species recipe (expected key = value)";
            return false;
        }
        std::string key(TrimAscii(line.substr(0, eq)));
        std::string_view valText = line.substr(eq + 1);
        if (const size_t commentPos = valText.find('#');
            commentPos != std::string_view::npos && TrimAscii(valText).front() != '#' && TrimAscii(valText).front() != '"')
        {
            valText = valText.substr(0, commentPos);
        }
        if (!currentSection.empty() && key.find('.') == std::string::npos)
            key = currentSection + "." + key;
        SetNestedJsonPath(outJson, key, ParseSpeciesScalarOrArray(valText));
    }
    return true;
}

template <typename T, size_t N>
nlohmann::json MapArrayToJson(const std::array<T, N>& arr)
{
    nlohmann::json j = nlohmann::json::object();
    for (size_t i = 0; i < N; ++i)
        j[std::to_string(i)] = arr[i];
    return j;
}

} // namespace

std::vector<PresetInfo> ListPresets()
{
    return {kPresets.begin(), kPresets.end()};
}

bool LoadPreset(std::string_view name, TreeOptions& outOptions, std::string* outError)
{
    if (!IsKnownPreset(name))
    {
        if (outError)
            *outError = "Unknown EZ-Tree preset";
        return false;
    }

    // Presets are staged into the consumer's runtime Assets by the build
    // (StageEditorAssets / the EZTree test staging step). Resolve them relative
    // to the executable, never to the source or vcpkg tree — a shipped or
    // relocated build has neither.
    std::filesystem::path presetsDir =
        ApplicationPaths::GetExecutableDirectory() / "Assets" / "EZTree" / "Presets";
#if defined(__APPLE__)
    {
        // macOS app bundle: staged assets live under Contents/Resources/Assets,
        // a sibling of the Contents/MacOS executable directory.
        std::error_code ec;
        if (!std::filesystem::is_directory(presetsDir, ec))
            presetsDir = ApplicationPaths::GetExecutableDirectory() / ".." / "Resources" / "Assets" /
                         "EZTree" / "Presets";
    }
#endif
    const std::filesystem::path path = presetsDir / (std::string(name) + ".json");

    std::ifstream file(path);
    if (!file)
    {
        if (outError)
            *outError = "Unable to open EZ-Tree preset: " + path.string();
        return false;
    }

    try
    {
        nlohmann::json json = nlohmann::json::parse(file);
        outOptions = MakeDefaultOptions();
        ApplyPresetJson(json, outOptions);
        return true;
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return false;
    }
}

bool ParseSpeciesRecipe(std::string_view text,
                        TreeOptions& outOptions,
                        SpeciesRecipeMetadata* outMeta,
                        std::string* outError)
{
    const std::string_view trimmed = TrimAscii(text);
    if (trimmed.empty())
    {
        if (outError)
            *outError = "Empty .species recipe";
        return false;
    }

    nlohmann::json json;
    if (trimmed.front() == '{')
    {
        try
        {
            json = nlohmann::json::parse(trimmed);
            if (!json.is_object())
            {
                if (outError)
                    *outError = "JSON .species recipe root must be an object";
                return false;
            }
        }
        catch (const std::exception& e)
        {
            if (outError)
                *outError = std::string("Invalid JSON in .species recipe: ") + e.what();
            return false;
        }
    }
    else
    {
        if (!ParseSpeciesKeyValueToJson(trimmed, json, outError))
            return false;
    }

    TreeOptions result = MakeDefaultOptions();
    SpeciesRecipeMetadata meta{};

    AssignIfPresent(json, "name", meta.name);
    AssignIfPresent(json, "displayName", meta.displayName);
    if (auto baseIt = json.find("basePreset"); baseIt != json.end() && baseIt->is_string())
        meta.basePreset = baseIt->get<std::string>();
    else if (auto presetIt = json.find("preset"); presetIt != json.end() && presetIt->is_string())
        meta.basePreset = presetIt->get<std::string>();

    if (!meta.basePreset.empty())
    {
        if (!IsKnownPreset(meta.basePreset))
        {
            if (outError)
                *outError = "Unknown EZ-Tree basePreset '" + meta.basePreset + "'";
            return false;
        }
        std::string loadError;
        (void)LoadPreset(meta.basePreset, result, &loadError);
    }

    if (auto lodIt = json.find("clusterLod"); lodIt != json.end() && lodIt->is_object())
    {
        AssignIfPresent(*lodIt, "thinning", meta.clusterLodThinning);
        AssignIfPresent(*lodIt, "thinningAreaScale", meta.clusterLodThinningAreaScale);
        meta.clusterLodThinningAreaScale = std::clamp(meta.clusterLodThinningAreaScale, 0.25f, 4.0f);
    }

    ApplyPresetJson(json, result);
    outOptions = SanitizeOptions(result);
    if (outMeta)
        *outMeta = std::move(meta);
    return true;
}

bool LoadSpeciesRecipeFile(const std::filesystem::path& path,
                           TreeOptions& outOptions,
                           SpeciesRecipeMetadata* outMeta,
                           std::string* outError)
{
    std::ifstream file(path);
    if (!file)
    {
        if (outError)
            *outError = "Unable to open .species recipe: " + path.string();
        return false;
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    if (!ParseSpeciesRecipe(ss.str(), outOptions, outMeta, outError))
        return false;
    if (outMeta)
    {
        if (outMeta->name.empty())
            outMeta->name = path.stem().string();
        if (outMeta->displayName.empty())
            outMeta->displayName = outMeta->name;
    }
    return true;
}

std::string SerializeSpeciesRecipe(const TreeOptions& options, const SpeciesRecipeMetadata& meta)
{
    const TreeOptions safe = SanitizeOptions(options);
    nlohmann::json j = nlohmann::json::object();
    if (!meta.name.empty())
        j["name"] = meta.name;
    if (!meta.displayName.empty())
        j["displayName"] = meta.displayName;
    if (!meta.basePreset.empty())
        j["basePreset"] = meta.basePreset;
    j["clusterLod"] = {
        {"thinning", meta.clusterLodThinning},
        {"thinningAreaScale", std::clamp(meta.clusterLodThinningAreaScale, 0.25f, 4.0f)},
    };
    j["seed"] = safe.seed;
    j["type"] = LowerAscii(ToString(safe.type));
    j["bark"] = {
        {"type", LowerAscii(ToString(safe.bark.type))},
        {"tint", FormatRgbHex(safe.bark.tint)},
        {"flatShading", safe.bark.flatShading},
        {"textured", safe.bark.textured},
        {"textureScale", {{"x", safe.bark.textureScale.x}, {"y", safe.bark.textureScale.y}}},
    };
    j["branch"] = {
        {"levels", safe.branch.levels},
        {"angle", MapArrayToJson(safe.branch.angle)},
        {"children", MapArrayToJson(safe.branch.children)},
        {"force",
         {{"direction",
           {{"x", safe.branch.forceDirection.x},
            {"y", safe.branch.forceDirection.y},
            {"z", safe.branch.forceDirection.z}}},
          {"strength", safe.branch.forceStrength}}},
        {"gnarliness", MapArrayToJson(safe.branch.gnarliness)},
        {"length", MapArrayToJson(safe.branch.length)},
        {"radius", MapArrayToJson(safe.branch.radius)},
        {"sections", MapArrayToJson(safe.branch.sections)},
        {"segments", MapArrayToJson(safe.branch.segments)},
        {"start", MapArrayToJson(safe.branch.start)},
        {"taper", MapArrayToJson(safe.branch.taper)},
        {"twist", MapArrayToJson(safe.branch.twist)},
    };
    j["leaves"] = {
        {"type", LowerAscii(ToString(safe.leaves.type))},
        {"billboard", LowerAscii(ToString(safe.leaves.billboard))},
        {"angle", safe.leaves.angle},
        {"count", safe.leaves.count},
        {"start", safe.leaves.start},
        {"size", safe.leaves.size},
        {"sizeVariance", safe.leaves.sizeVariance},
        {"tint", FormatRgbHex(safe.leaves.tint)},
        {"alphaTest", safe.leaves.alphaTest},
        {"roundedNormals", safe.leaves.roundedNormals},
    };
    j["wind"] = {
        {"enabled", safe.wind.enabled},
        {"strength", {{"x", safe.wind.strength.x}, {"y", safe.wind.strength.y}, {"z", safe.wind.strength.z}}},
        {"frequency", safe.wind.frequency},
        {"scale", safe.wind.scale},
    };
    j["trellis"] = {
        {"enabled", safe.trellis.enabled},
        {"position",
         {{"x", safe.trellis.position.x}, {"y", safe.trellis.position.y}, {"z", safe.trellis.position.z}}},
        {"width", safe.trellis.width},
        {"height", safe.trellis.height},
        {"spacing", safe.trellis.spacing},
        {"force",
         {{"strength", safe.trellis.forceStrength},
          {"maxDistance", safe.trellis.forceMaxDistance},
          {"falloff", safe.trellis.forceFalloff}}},
        {"cylinderRadius", safe.trellis.cylinderRadius},
        {"visible", safe.trellis.visible},
        {"color", FormatRgbHex(safe.trellis.color)},
    };
    return j.dump(2) + "\n";
}

std::vector<SpeciesRecipeInfo> ListSpeciesRecipes(const std::filesystem::path& directory)
{
    std::vector<SpeciesRecipeInfo> out;
    std::error_code ec;
    if (!std::filesystem::is_directory(directory, ec))
        return out;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec))
    {
        if (ec || !entry.is_regular_file(ec))
            continue;
        if (LowerAscii(entry.path().extension().string()) == ".species")
        {
            SpeciesRecipeInfo info{};
            info.name = entry.path().stem().string();
            info.displayName = info.name;
            info.path = entry.path();
            TreeOptions unused{};
            SpeciesRecipeMetadata meta{};
            if (LoadSpeciesRecipeFile(entry.path(), unused, &meta, nullptr))
            {
                if (!meta.name.empty())
                    info.name = meta.name;
                if (!meta.displayName.empty())
                    info.displayName = meta.displayName;
            }
            out.push_back(std::move(info));
        }
    }
    std::sort(out.begin(), out.end(),
              [](const SpeciesRecipeInfo& a, const SpeciesRecipeInfo& b) { return a.name < b.name; });
    return out;
}

MeshClusterLODConfig BuildClusterLODConfig(const SpeciesRecipeMetadata& meta)
{
    MeshClusterLODConfig config{};
    config.PreserveThinPieceArea = meta.clusterLodThinning;
    config.ThinPieceAreaScale = std::clamp(meta.clusterLodThinningAreaScale, 0.25f, 4.0f);
    return config;
}

} // namespace GameEngine::EZTree
