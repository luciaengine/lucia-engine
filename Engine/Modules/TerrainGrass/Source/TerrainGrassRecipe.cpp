#include "TerrainGrass/TerrainGrassRecipe.h"

#include "Mathematics/Interpolation.h"
#include "TerrainGrass/TerrainGrassClamps.h"
#include "TerrainGrass/TerrainGrassPresets.h"
#include "Types/Color.h"
#include "Types/FlatMap.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <system_error>

namespace GameEngine::TerrainGrass
{
namespace
{

std::string CanonicalKey(std::string_view key)
{
    std::string out;
    out.reserve(key.size());
    for (unsigned char c : key)
    {
        if (c == '_' || c == '-' || c == '.' || c == ' ' || c == '\t' || c == '\r' || c == '\n')
            continue;
        out.push_back(ToLowerAsciiChar(static_cast<char>(c)));
    }
    return out;
}

std::string FormatHexColor(uint32 argb)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out(9, '#');
    for (int i = 0; i < 8; ++i)
        out[1 + i] = kHex[(argb >> ((7 - i) * 4)) & 0xFu];
    return out;
}

const char* RenderModeToString(Components::TerrainGrassRenderMode mode)
{
    return mode == Components::TerrainGrassRenderMode::Blend ? "Blend" : "Dither";
}

const char* PresetToString(Components::TerrainGrassPreset preset)
{
    switch (preset)
    {
    case Components::TerrainGrassPreset::Meadow: return "Meadow";
    case Components::TerrainGrassPreset::Lawn: return "Lawn";
    case Components::TerrainGrassPreset::Steppe: return "Steppe";
    case Components::TerrainGrassPreset::Stylized: return "Stylized";
    case Components::TerrainGrassPreset::Custom:
    default: return "Custom";
    }
}

bool TryParsePresetName(std::string_view token, Components::TerrainGrassPreset& out)
{
    const std::string lower = CanonicalKey(token);
    if (lower == "custom" || lower == "0") { out = Components::TerrainGrassPreset::Custom; return true; }
    if (lower == "meadow" || lower == "1") { out = Components::TerrainGrassPreset::Meadow; return true; }
    if (lower == "lawn" || lower == "2") { out = Components::TerrainGrassPreset::Lawn; return true; }
    if (lower == "steppe" || lower == "3") { out = Components::TerrainGrassPreset::Steppe; return true; }
    if (lower == "stylized" || lower == "4") { out = Components::TerrainGrassPreset::Stylized; return true; }
    return false;
}

bool TryParseRenderMode(std::string_view token, Components::TerrainGrassRenderMode& out)
{
    const std::string lower = CanonicalKey(token);
    if (lower == "dither" || lower == "0") { out = Components::TerrainGrassRenderMode::Dither; return true; }
    if (lower == "blend" || lower == "1") { out = Components::TerrainGrassRenderMode::Blend; return true; }
    return false;
}

uint32 PackSrgbFloatArray(float r, float g, float b, float a = 1.0f)
{
    const auto toByte = [](float v) -> uint32
    {
        return static_cast<uint32>(Math::Clamp01(v) * 255.0f + 0.5f);
    };
    return (toByte(a) << 24) | (toByte(r) << 16) | (toByte(g) << 8) | toByte(b);
}

bool TryParseColorJson(const nlohmann::json& val, bool allowAuto, uint32& outArgb)
{
    if (val.is_number_unsigned())
    {
        outArgb = static_cast<uint32>(val.get<uint64>());
        return true;
    }
    if (val.is_number_integer())
    {
        outArgb = static_cast<uint32>(val.get<int64>());
        return true;
    }
    if (val.is_array() && (val.size() == 3 || val.size() == 4))
    {
        const float r = val[0].get<float>();
        const float g = val[1].get<float>();
        const float b = val[2].get<float>();
        const float a = val.size() == 4 ? val[3].get<float>() : 1.0f;
        outArgb = PackSrgbFloatArray(r, g, b, a);
        return true;
    }
    if (val.is_string())
    {
        std::string_view s = TrimWhitespaceView(val.get_ref<const std::string&>());
        if (allowAuto && ToLowerAscii(s) == "auto")
        {
            outArgb = Components::kTerrainGrassAutoRootColor;
            return true;
        }
        if (s.starts_with("#"))
            s.remove_prefix(1);
        else if (s.starts_with("0x") || s.starts_with("0X"))
            s.remove_prefix(2);
        else
            return false;

        if (s.size() != 6 && s.size() != 8)
            return false;
        const auto parsedOpt = ParseUnsigned(s, 16);
        if (!parsedOpt || *parsedOpt > 0xFFFFFFFFull)
            return false;
        uint32 parsed = static_cast<uint32>(*parsedOpt);
        if (s.size() == 6)
            parsed |= 0xFF000000u;
        outArgb = parsed;
        return true;
    }
    return false;
}

bool TryParseFloat(const nlohmann::json& val, float32& out)
{
    if (!val.is_number())
        return false;
    const float32 v = val.get<float32>();
    if (!std::isfinite(v))
        return false;
    out = v;
    return true;
}

bool TryParseUInt32(const nlohmann::json& val, uint32& out)
{
    if (val.is_number_unsigned())
    {
        out = val.get<uint32>();
        return true;
    }
    if (val.is_number_integer())
    {
        const int64 signedVal = val.get<int64>();
        if (signedVal < 0)
            return false;
        out = static_cast<uint32>(signedVal);
        return true;
    }
    return false;
}

bool TryParseBool(const nlohmann::json& val, bool& out)
{
    if (val.is_boolean())
    {
        out = val.get<bool>();
        return true;
    }
    if (val.is_string())
    {
        const std::string lower = ToLowerAscii(TrimWhitespaceView(val.get_ref<const std::string&>()));
        if (lower == "true" || lower == "1") { out = true; return true; }
        if (lower == "false" || lower == "0") { out = false; return true; }
    }
    return false;
}

void FlattenJson(const nlohmann::json& node, const std::string& prefix,
                 std::vector<std::pair<std::string, nlohmann::json>>& outEntries)
{
    if (!node.is_object())
        return;
    for (const auto& [key, val] : node.items())
    {
        const std::string combined = prefix.empty() ? key : (prefix + "." + key);
        if (val.is_object())
            FlattenJson(val, combined, outEntries);
        else
            outEntries.emplace_back(combined, val);
    }
}

nlohmann::json ParseKeyValueToken(std::string_view raw)
{
    std::string_view v = TrimWhitespaceView(raw);
    if (v.size() >= 2 && ((v.front() == '"' && v.back() == '"') || (v.front() == '\'' && v.back() == '\'')))
    {
        return std::string(v.substr(1, v.size() - 2));
    }
    if (v.size() >= 2 && v.front() == '[' && v.back() == ']')
    {
        nlohmann::json arr = nlohmann::json::array();
        std::string_view inner = v.substr(1, v.size() - 2);
        std::size_t pos = 0;
        while (pos <= inner.size())
        {
            const std::size_t comma = inner.find(',', pos);
            const std::string_view item = TrimWhitespaceView(comma == std::string_view::npos
                                                                 ? inner.substr(pos)
                                                                 : inner.substr(pos, comma - pos));
            if (!item.empty())
                arr.push_back(ParseKeyValueToken(item));
            if (comma == std::string_view::npos)
                break;
            pos = comma + 1;
        }
        return arr;
    }
    const std::string lower = ToLowerAscii(v);
    if (lower == "true")
        return true;
    if (lower == "false")
        return false;
    if (!v.starts_with("#") && !v.starts_with("0x") && !v.starts_with("0X"))
    {
        double num = 0.0;
        size_t consumed = 0;
        if (ParseDouble(v, num, consumed) == ParseNumberStatus::Ok &&
            consumed == v.size() && std::isfinite(num))
        {
            if (v.find('.') == std::string_view::npos && v.find('e') == std::string_view::npos &&
                v.find('E') == std::string_view::npos && num >= 0.0 && num <= 4294967295.0)
                return static_cast<uint64>(num);
            return num;
        }
    }
    return std::string(v);
}

bool ParseKeyValueText(std::string_view text,
                       std::vector<std::pair<std::string, nlohmann::json>>& outEntries,
                       std::string* outError)
{
    std::string currentSection;
    std::size_t pos = 0;
    std::size_t lineNo = 0;
    while (pos < text.size())
    {
        ++lineNo;
        const std::size_t nl = text.find('\n', pos);
        std::string_view line = nl == std::string_view::npos ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        line = TrimWhitespaceView(line);
        pos = (nl == std::string_view::npos) ? text.size() : (nl + 1);

        if (line.empty() || line.starts_with('#') || line.starts_with(';') || line.starts_with("//"))
            continue;
        if (line.size() >= 2 && line.front() == '[' && line.back() == ']')
        {
            currentSection = std::string(TrimWhitespaceView(line.substr(1, line.size() - 2)));
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos)
        {
            if (outError)
                *outError = "Malformed line " + std::to_string(lineNo) + " in .grass recipe (expected key = value)";
            return false;
        }
        std::string key(TrimWhitespaceView(line.substr(0, eq)));
        std::string_view valText = line.substr(eq + 1);
        const std::string_view trimmedVal = TrimWhitespaceView(valText);
        if (const std::size_t commentPos = valText.find('#');
            commentPos != std::string_view::npos && !trimmedVal.empty() && trimmedVal.front() != '#' &&
            trimmedVal.front() != '"')
        {
            valText = valText.substr(0, commentPos);
        }
        if (!currentSection.empty() && key.find('.') == std::string::npos)
            key = currentSection + "." + key;
        outEntries.emplace_back(std::move(key), ParseKeyValueToken(valText));
    }
    return true;
}

template <typename FieldT>
FlatMap<std::string, FieldT> MakeFieldMap(std::initializer_list<std::pair<const char*, FieldT>> entries)
{
    FlatMap<std::string, FieldT> map;
    map.Reserve(entries.size());
    for (const auto& [name, field] : entries)
        map.InsertOrAssign(name, field);
    return map;
}

using GrassFloatMember = float32 Components::TerrainGrass::*;
using GrassUintMember = uint32 Components::TerrainGrass::*;
using GrassBoolMember = bool Components::TerrainGrass::*;

const FlatMap<std::string, GrassFloatMember>& FloatFieldMap()
{
    static const FlatMap<std::string, GrassFloatMember> kMap =
        MakeFieldMap<GrassFloatMember>({
        {"bladespersquaremeter", &Components::TerrainGrass::BladesPerSquareMeter},
        {"densitybladespersquaremeter", &Components::TerrainGrass::BladesPerSquareMeter},
        {"density", &Components::TerrainGrass::BladesPerSquareMeter},
        {"range", &Components::TerrainGrass::Range},
        {"densityrange", &Components::TerrainGrass::Range},
        {"densityfalloff", &Components::TerrainGrass::DensityFalloff},
        {"farthinning", &Components::TerrainGrass::FarThinning},
        {"placementseed", &Components::TerrainGrass::PlacementSeed},
        {"clumpsize", &Components::TerrainGrass::ClumpSize},
        {"clumpheightvariance", &Components::TerrainGrass::ClumpHeightVariance},
        {"clumpalignment", &Components::TerrainGrass::ClumpAlignment},
        {"clumptaper", &Components::TerrainGrass::ClumpTaper},
        {"clumppull", &Components::TerrainGrass::ClumpPull},
        {"bladeheight", &Components::TerrainGrass::BladeHeight},
        {"bladewidth", &Components::TerrainGrass::BladeWidth},
        {"bladetilt", &Components::TerrainGrass::BladeTilt},
        {"bladebend", &Components::TerrainGrass::BladeBend},
        {"bladetwist", &Components::TerrainGrass::BladeTwist},
        {"bladetaperstart", &Components::TerrainGrass::BladeTaperStart},
        {"bladetipwidth", &Components::TerrainGrass::BladeTipWidth},
        {"tuftfan", &Components::TerrainGrass::TuftFan},
        {"groomingstrength", &Components::TerrainGrass::GroomingStrength},
        {"groomingdirection", &Components::TerrainGrass::GroomingDirection},
        {"randomscale", &Components::TerrainGrass::RandomScale},
        {"maskthreshold", &Components::TerrainGrass::MaskThreshold},
        {"winddirection", &Components::TerrainGrass::WindDirection},
        {"windgustspeed", &Components::TerrainGrass::WindGustSpeed},
        {"windgustscale", &Components::TerrainGrass::WindGustScale},
        {"windstrength", &Components::TerrainGrass::WindStrength},
        {"windrestinglean", &Components::TerrainGrass::WindRestingLean},
        {"stormflatten", &Components::TerrainGrass::StormFlatten},
        {"windflutteramount", &Components::TerrainGrass::WindFlutterAmount},
        {"windflutterspeed", &Components::TerrainGrass::WindFlutterSpeed},
        {"windseed", &Components::TerrainGrass::WindSeed},
        {"brightness", &Components::TerrainGrass::Brightness},
        {"colorbrightness", &Components::TerrainGrass::Brightness},
        {"randombrightness", &Components::TerrainGrass::RandomBrightness},
        {"colorrandombrightness", &Components::TerrainGrass::RandomBrightness},
        {"huevariation", &Components::TerrainGrass::HueVariation},
        {"colorhuevariation", &Components::TerrainGrass::HueVariation},
        {"rootfadestart", &Components::TerrainGrass::RootFadeStart},
        {"rootfadeend", &Components::TerrainGrass::RootFadeEnd},
        {"groundingstrength", &Components::TerrainGrass::GroundingStrength},
        {"groundtintheight", &Components::TerrainGrass::GroundTintHeight},
        {"canopyshade", &Components::TerrainGrass::CanopyShade},
        {"grounddarkening", &Components::TerrainGrass::GroundDarkening},
        {"translucency", &Components::TerrainGrass::Translucency},
        {"texturecardspersquaremeter", &Components::TerrainGrass::TextureCardsPerSquareMeter},
        {"texturesize", &Components::TerrainGrass::TextureSize},
        {"alphacutoff", &Components::TerrainGrass::AlphaCutoff},
        {"normalstrength", &Components::TerrainGrass::NormalStrength},
    });
    return kMap;
}

const FlatMap<std::string, GrassUintMember>& UintFieldMap()
{
    static const FlatMap<std::string, GrassUintMember> kMap =
        MakeFieldMap<GrassUintMember>({
            {"bladesegments", &Components::TerrainGrass::BladeSegments},
        {"layerindex", &Components::TerrainGrass::LayerIndex},
        {"atlascolumns", &Components::TerrainGrass::AtlasColumns},
        {"atlasrows", &Components::TerrainGrass::AtlasRows},
        {"atlastilecount", &Components::TerrainGrass::AtlasTileCount},
    });
    return kMap;
}

const FlatMap<std::string, GrassBoolMember>& BoolFieldMap()
{
    static const FlatMap<std::string, GrassBoolMember> kMap =
        MakeFieldMap<GrassBoolMember>({
        {"texturegrass", &Components::TerrainGrass::TextureGrass},
        {"distantgrass", &Components::TerrainGrass::DistantGrass},
        {"usesplatrootcolor", &Components::TerrainGrass::UseSplatRootColor},
        {"colorusesplatrootcolor", &Components::TerrainGrass::UseSplatRootColor},
    });
    return kMap;
}

const FlatMap<std::string, GrassUintMember>& ColorFieldMap()
{
    static const FlatMap<std::string, GrassUintMember> kMap =
        MakeFieldMap<GrassUintMember>({
            {"rootcolor", &Components::TerrainGrass::RootColor},
        {"colorrootcolor", &Components::TerrainGrass::RootColor},
        {"tipcolor", &Components::TerrainGrass::TipColor},
        {"colortipcolor", &Components::TerrainGrass::TipColor},
        {"backlightcolor", &Components::TerrainGrass::BacklightColor},
        {"colorbacklightcolor", &Components::TerrainGrass::BacklightColor},
        {"soilcolor", &Components::TerrainGrass::SoilColor},
        {"colorsoilcolor", &Components::TerrainGrass::SoilColor},
    });
    return kMap;
}

} // namespace

bool ParseTerrainGrassRecipe(std::string_view text,
                             Components::TerrainGrass& outGrass,
                             GrassRecipeMetadata* outMeta,
                             std::string* outError)
{
    const std::string_view trimmed = TrimWhitespaceView(text);
    if (trimmed.empty())
    {
        if (outError)
            *outError = "Empty .grass recipe";
        return false;
    }

    std::vector<std::pair<std::string, nlohmann::json>> entries;
    if (trimmed.front() == '{')
    {
        try
        {
            const nlohmann::json root = nlohmann::json::parse(trimmed);
            if (!root.is_object())
            {
                if (outError)
                    *outError = "JSON .grass recipe root must be an object";
                return false;
            }
            FlattenJson(root, {}, entries);
        }
        catch (const std::exception& e)
        {
            if (outError)
                *outError = std::string("Invalid JSON in .grass recipe: ") + e.what();
            return false;
        }
    }
    else
    {
        if (!ParseKeyValueText(trimmed, entries, outError))
            return false;
    }

    Components::TerrainGrass result{};
    GrassRecipeMetadata meta{};

    // Pass 1: apply basePreset / preset inheritance first so individual dials override it cleanly.
    for (const auto& [rawKey, val] : entries)
    {
        const std::string key = CanonicalKey(rawKey);
        if (key == "basepreset" || key == "preset")
        {
            if (!val.is_string())
            {
                if (outError)
                    *outError = "Preset field in .grass recipe must be a string";
                return false;
            }
            const std::string& presetName = val.get_ref<const std::string&>();
            Components::TerrainGrassPreset preset = Components::TerrainGrassPreset::Meadow;
            if (!TryParsePresetName(presetName, preset))
            {
                if (outError)
                    *outError = "Unknown TerrainGrass preset '" + presetName + "'";
                return false;
            }
            if (key == "basepreset")
                meta.BasePreset = presetName;
            ApplyTerrainGrassPreset(result, preset);
        }
    }

    // Pass 2: apply metadata and component dials.
    const auto& floats = FloatFieldMap();
    const auto& uints = UintFieldMap();
    const auto& bools = BoolFieldMap();
    const auto& colors = ColorFieldMap();

    for (const auto& [rawKey, val] : entries)
    {
        const std::string key = CanonicalKey(rawKey);
        if (key == "name")
        {
            if (val.is_string())
                meta.Name = val.get<std::string>();
            continue;
        }
        if (key == "description")
        {
            if (val.is_string())
                meta.Description = val.get<std::string>();
            continue;
        }
        if (key == "basepreset" || key == "preset" || key == "format" || key == "version")
            continue;

        const std::size_t dotPos = rawKey.rfind('.');
        const std::string leafKey =
            dotPos == std::string::npos ? key : CanonicalKey(std::string_view(rawKey).substr(dotPos + 1));

        auto findField = [&]<typename V>(const FlatMap<std::string, V>& map) -> const V*
        {
            if (const V* found = map.Find(key))
                return found;
            if (leafKey != key)
                return map.Find(leafKey);
            return nullptr;
        };

        if (key == "rendermode" || leafKey == "rendermode")
        {
            if (!val.is_string() || !TryParseRenderMode(val.get_ref<const std::string&>(), result.RenderMode))
            {
                if (outError)
                    *outError = "Invalid renderMode in .grass recipe";
                return false;
            }
            continue;
        }

        if (const auto* field = findField(floats))
        {
            if (!TryParseFloat(val, result.*(*field)))
            {
                if (outError)
                    *outError = "Expected numeric value for .grass field '" + rawKey + "'";
                return false;
            }
            continue;
        }
        if (const auto* field = findField(uints))
        {
            if (!TryParseUInt32(val, result.*(*field)))
            {
                if (outError)
                    *outError = "Expected non-negative integer for .grass field '" + rawKey + "'";
                return false;
            }
            continue;
        }
        if (const auto* field = findField(bools))
        {
            if (!TryParseBool(val, result.*(*field)))
            {
                if (outError)
                    *outError = "Expected boolean for .grass field '" + rawKey + "'";
                return false;
            }
            continue;
        }
        if (const auto* field = findField(colors))
        {
            const bool isRoot = (*field == &Components::TerrainGrass::RootColor);
            if (!TryParseColorJson(val, isRoot, result.*(*field)))
            {
                if (outError)
                    *outError = "Expected color (#RRGGBB, 0xAARRGGBB, or [r,g,b]) for .grass field '" + rawKey + "'";
                return false;
            }
            continue;
        }
    }

    ClampFields(result);
    ReconcileTerrainGrassPreset(result);
    outGrass = result;
    if (outMeta)
        *outMeta = std::move(meta);
    return true;
}

bool LoadTerrainGrassRecipeFile(const std::filesystem::path& path,
                                Components::TerrainGrass& outGrass,
                                GrassRecipeMetadata* outMeta,
                                std::string* outError)
{
    std::ifstream in(path);
    if (!in)
    {
        if (outError)
            *outError = "Unable to open .grass recipe: " + path.string();
        return false;
    }
    const std::string content((std::istreambuf_iterator<char>(in)),
                              std::istreambuf_iterator<char>());
    if (!ParseTerrainGrassRecipe(content, outGrass, outMeta, outError))
        return false;
    if (outMeta && outMeta->Name.empty())
        outMeta->Name = path.stem().string();
    return true;
}

std::string SerializeTerrainGrassRecipe(const Components::TerrainGrass& grass, const GrassRecipeMetadata& meta)
{
    nlohmann::json j = nlohmann::json::object();
    if (!meta.Name.empty())
        j["name"] = meta.Name;
    if (!meta.Description.empty())
        j["description"] = meta.Description;
    if (!meta.BasePreset.empty())
        j["basePreset"] = meta.BasePreset;
    j["preset"] = PresetToString(grass.Preset);
    j["renderMode"] = RenderModeToString(grass.RenderMode);

    j["density"] = {
        {"bladesPerSquareMeter", grass.BladesPerSquareMeter},
        {"range", grass.Range},
        {"densityFalloff", grass.DensityFalloff},
        {"farThinning", grass.FarThinning},
        {"distantGrass", grass.DistantGrass},
        {"placementSeed", grass.PlacementSeed},
        {"layerIndex", grass.LayerIndex},
        {"maskThreshold", grass.MaskThreshold},
    };
    j["clump"] = {
        {"clumpSize", grass.ClumpSize},
        {"clumpHeightVariance", grass.ClumpHeightVariance},
        {"clumpAlignment", grass.ClumpAlignment},
        {"clumpTaper", grass.ClumpTaper},
        {"clumpPull", grass.ClumpPull},
    };
    j["blade"] = {
        {"bladeHeight", grass.BladeHeight},
        {"bladeWidth", grass.BladeWidth},
        {"bladeTilt", grass.BladeTilt},
        {"bladeBend", grass.BladeBend},
        {"bladeTwist", grass.BladeTwist},
        {"bladeTaperStart", grass.BladeTaperStart},
        {"bladeTipWidth", grass.BladeTipWidth},
        {"tuftFan", grass.TuftFan},
        {"groomingStrength", grass.GroomingStrength},
        {"groomingDirection", grass.GroomingDirection},
        {"bladeSegments", grass.BladeSegments},
        {"randomScale", grass.RandomScale},
    };
    j["wind"] = {
        {"windDirection", grass.WindDirection},
        {"windGustSpeed", grass.WindGustSpeed},
        {"windGustScale", grass.WindGustScale},
        {"windStrength", grass.WindStrength},
        {"windRestingLean", grass.WindRestingLean},
        {"stormFlatten", grass.StormFlatten},
        {"windFlutterAmount", grass.WindFlutterAmount},
        {"windFlutterSpeed", grass.WindFlutterSpeed},
        {"windSeed", grass.WindSeed},
    };
    j["color"] = {
        {"brightness", grass.Brightness},
        {"randomBrightness", grass.RandomBrightness},
        {"hueVariation", grass.HueVariation},
        {"rootFadeStart", grass.RootFadeStart},
        {"rootFadeEnd", grass.RootFadeEnd},
        {"groundingStrength", grass.GroundingStrength},
        {"groundTintHeight", grass.GroundTintHeight},
        {"canopyShade", grass.CanopyShade},
        {"groundDarkening", grass.GroundDarkening},
        {"translucency", grass.Translucency},
        {"useSplatRootColor", grass.UseSplatRootColor},
        {"rootColor", grass.RootColor == Components::kTerrainGrassAutoRootColor
                          ? std::string("auto")
                          : FormatHexColor(grass.RootColor)},
        {"tipColor", FormatHexColor(grass.TipColor)},
        {"backlightColor", FormatHexColor(grass.BacklightColor)},
        {"soilColor", FormatHexColor(grass.SoilColor)},
    };
    return j.dump(2) + "\n";
}

std::vector<GrassRecipeInfo> ListTerrainGrassRecipes(const std::filesystem::path& directory)
{
    std::vector<GrassRecipeInfo> out;
    std::error_code ec;
    if (!std::filesystem::is_directory(directory, ec))
        return out;
    for (const auto& entry : std::filesystem::directory_iterator(directory, ec))
    {
        if (ec || !entry.is_regular_file(ec))
            continue;
        if (ToLowerAscii(entry.path().extension().string()) == ".grass")
            out.push_back(GrassRecipeInfo{entry.path().stem().string(), entry.path()});
    }
    std::sort(out.begin(), out.end(),
              [](const GrassRecipeInfo& a, const GrassRecipeInfo& b) { return a.Name < b.Name; });
    return out;
}

} // namespace GameEngine::TerrainGrass
