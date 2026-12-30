#include "Scene/ComponentPreset.h"

#include <algorithm>
#include <cctype>

namespace GameEngine::Scene
{
namespace
{

bool ContainsString(const std::vector<std::string>& list, std::string_view value)
{
    for (const auto& entry : list)
    {
        if (entry == value)
            return true;
    }
    return false;
}

bool LowerEqual(char a, char b)
{
    return std::tolower(static_cast<unsigned char>(a)) ==
           std::tolower(static_cast<unsigned char>(b));
}

} // namespace

ComponentPreset ComponentPreset::Capture(std::string_view name,
                                         std::string_view componentType,
                                         const nlohmann::json& componentValues,
                                         const std::vector<std::string>& sceneEntityRefFields,
                                         const std::vector<std::string>& assetGuidFields)
{
    ComponentPreset preset{};
    preset.Name = std::string(name);
    preset.ComponentType = std::string(componentType);
    preset.Properties = nlohmann::json::object();

    if (!componentValues.is_object())
        return preset;

    for (auto it = componentValues.begin(); it != componentValues.end(); ++it)
    {
        if (ContainsString(sceneEntityRefFields, it.key()))
            continue;

        preset.Properties[it.key()] = it.value();
        preset.IncludedFields.InsertOrAssign(it.key(), true);

        if (ContainsString(assetGuidFields, it.key()) && it.value().is_string())
        {
            const std::string guid = it.value().get<std::string>();
            if (!guid.empty() && !ContainsString(preset.AssetGuids, guid))
                preset.AssetGuids.push_back(guid);
        }
    }
    return preset;
}

size_t ComponentPreset::ApplyTo(nlohmann::json& targetComponentValues) const
{
    if (!targetComponentValues.is_object())
        targetComponentValues = nlohmann::json::object();

    size_t applied = 0;
    for (auto it = Properties.begin(); it != Properties.end(); ++it)
    {
        if (!IsFieldIncluded(it.key()))
            continue;
        targetComponentValues[it.key()] = it.value();
        ++applied;
    }
    return applied;
}

void ComponentPreset::SetFieldIncluded(std::string_view fieldName, bool included)
{
    IncludedFields.InsertOrAssign(std::string(fieldName), included);
}

bool ComponentPreset::IsFieldIncluded(std::string_view fieldName) const
{
    const bool* found = IncludedFields.Find(std::string(fieldName));
    return found ? *found : true;
}

std::string ComponentPreset::ToJsonString() const
{
    nlohmann::json doc;
    doc["version"] = kFormatVersion;
    doc["name"] = Name;
    doc["componentType"] = ComponentType;
    doc["properties"] = Properties;

    nlohmann::json excluded = nlohmann::json::array();
    for (const auto& [field, included] : IncludedFields)
    {
        if (!included)
            excluded.push_back(field);
    }
    doc["excluded"] = excluded;
    doc["assetGuids"] = AssetGuids;
    return doc.dump(2);
}

bool ComponentPreset::FromJsonString(std::string_view jsonText,
                                     ComponentPreset& outPreset,
                                     std::string* outError)
{
    nlohmann::json doc;
    try
    {
        doc = nlohmann::json::parse(jsonText.begin(), jsonText.end());
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return false;
    }

    if (!doc.is_object() || !doc.contains("componentType") || !doc["componentType"].is_string())
    {
        if (outError)
            *outError = "Preset document missing string field 'componentType'.";
        return false;
    }

    ComponentPreset parsed{};
    parsed.Name = doc.value("name", std::string{});
    parsed.ComponentType = doc["componentType"].get<std::string>();
    if (doc.contains("properties") && doc["properties"].is_object())
        parsed.Properties = doc["properties"];
    else
        parsed.Properties = nlohmann::json::object();

    for (auto it = parsed.Properties.begin(); it != parsed.Properties.end(); ++it)
        parsed.IncludedFields.InsertOrAssign(it.key(), true);

    if (doc.contains("excluded") && doc["excluded"].is_array())
    {
        for (const auto& item : doc["excluded"])
        {
            if (item.is_string())
                parsed.IncludedFields.InsertOrAssign(item.get<std::string>(), false);
        }
    }

    if (doc.contains("assetGuids") && doc["assetGuids"].is_array())
    {
        for (const auto& item : doc["assetGuids"])
        {
            if (item.is_string())
                parsed.AssetGuids.push_back(item.get<std::string>());
        }
    }

    outPreset = std::move(parsed);
    return true;
}

void PresetManager::RegisterPreset(const std::string& presetId, ComponentPreset preset)
{
    m_Presets.InsertOrAssign(presetId, std::move(preset));
}

bool PresetManager::RemovePreset(std::string_view presetId)
{
    return m_Presets.Erase(std::string(presetId));
}

const ComponentPreset* PresetManager::FindPreset(std::string_view presetId) const
{
    return m_Presets.Find(std::string(presetId));
}

void PresetManager::AddDefaultRule(DefaultPresetRule rule)
{
    m_DefaultRules.push_back(std::move(rule));
}

void PresetManager::ClearDefaultRules()
{
    m_DefaultRules.clear();
}

const ComponentPreset* PresetManager::ResolveDefaultPreset(std::string_view componentType,
                                                           std::string_view objectName) const
{
    for (const auto& rule : m_DefaultRules)
    {
        if (rule.ComponentType != componentType)
            continue;
        if (rule.NameFilter.empty() || MatchesGlob(objectName, rule.NameFilter))
            return FindPreset(rule.PresetId);
    }
    return nullptr;
}

size_t PresetManager::ApplyDefaultPreset(std::string_view componentType,
                                         std::string_view objectName,
                                         nlohmann::json& targetComponentValues,
                                         const std::vector<std::string>& preserveKeys) const
{
    const ComponentPreset* preset = ResolveDefaultPreset(componentType, objectName);
    if (!preset)
        return 0;

    nlohmann::json saved = nlohmann::json::object();
    if (targetComponentValues.is_object())
    {
        for (const auto& key : preserveKeys)
        {
            if (targetComponentValues.contains(key))
                saved[key] = targetComponentValues[key];
        }
    }

    const size_t written = preset->ApplyTo(targetComponentValues);
    for (auto it = saved.begin(); it != saved.end(); ++it)
        targetComponentValues[it.key()] = it.value();

    return written;
}

bool PresetManager::MatchesGlob(std::string_view text, std::string_view pattern)
{
    size_t ti = 0;
    size_t pi = 0;
    size_t starIdx = std::string_view::npos;
    size_t matchIdx = 0;

    while (ti < text.size())
    {
        if (pi < pattern.size() && (pattern[pi] == '?' || LowerEqual(text[ti], pattern[pi])))
        {
            ++ti;
            ++pi;
        }
        else if (pi < pattern.size() && pattern[pi] == '*')
        {
            starIdx = pi++;
            matchIdx = ti;
        }
        else if (starIdx != std::string_view::npos)
        {
            pi = starIdx + 1;
            ti = ++matchIdx;
        }
        else
        {
            return false;
        }
    }

    while (pi < pattern.size() && pattern[pi] == '*')
        ++pi;

    return pi == pattern.size();
}

} // namespace GameEngine::Scene
