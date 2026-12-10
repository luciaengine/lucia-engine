#include "Assets/MaterialAsset.h"

#include "FileSystem/SharedFileRead.h"
#include "Rendering/Materials/UserKeyword.h"
#include "Serialization/JsonRead.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <nlohmann/json.hpp>

namespace GameEngine
{
namespace
{
bool ParseMaterialObject(std::string_view text, nlohmann::json& local, std::vector<std::string>& errors)
{
    std::string reason;
    if (!Serialization::ParseJson(text, local, reason))
    {
        errors.push_back("MaterialAsset: the file is not JSON (" + reason + "); fix the text at that place.");
        return false;
    }
    return true;
}

// Keep complete texture slots together. A null slot explicitly clears an inherited texture.
static bool ResolveMaterialJson(nlohmann::json local, const std::filesystem::path& path,
                                std::vector<std::filesystem::path>& chain, nlohmann::json& result,
                                std::vector<std::string>& errors)
{
    if (!local.contains("parent"))
    {
        result = std::move(local);
        return true;
    }

    if (local.contains("schemaVersion") && local.at("schemaVersion") != 3)
    {
        errors.push_back("MaterialAsset: material instances require schemaVersion 3.");
        return false;
    }
    const auto& parent = local.at("parent");
    const std::filesystem::path relative = parent.is_string() ? PathFromUtf8(parent.get_ref<const std::string&>()) : std::filesystem::path{};
    if (relative.has_root_path() || LowerCaseExtension(relative) != ".material")
    {
        errors.push_back("MaterialAsset: parent must name a relative .material file.");
        return false;
    }
    std::error_code ec;
    if (chain.empty())
        chain.push_back(std::filesystem::weakly_canonical(path, ec));
    const auto target = std::filesystem::weakly_canonical(path.parent_path() / relative, ec);
    constexpr size_t kMaxParentCount = 64;
    if (ec || chain.size() >= kMaxParentCount || std::find(chain.begin(), chain.end(), target) != chain.end())
    {
        errors.push_back("MaterialAsset: invalid parent chain (cycle or depth limit) at " + PathToUtf8(relative));
        return false;
    }
    std::string source;
    if (!ReadFileTextShared(target, source))
    {
        errors.push_back("MaterialAsset: could not read parent " + PathToUtf8(target));
        return false;
    }
    chain.push_back(target);
    nlohmann::json ancestor;
    if (!ParseMaterialObject(source, ancestor, errors) || !ResolveMaterialJson(std::move(ancestor), target, chain, result, errors))
        return false;
    if (!result.is_object())
    {
        errors.push_back("MaterialAsset: parent must contain a material object.");
        return false;
    }
    for (const char* field : {"surfaceGraph", "surfaceShader", "vertexModifier"})
    {
        auto it = result.find(field);
        if (it == result.end() || !it->is_string())
            continue;
        const auto hint = PathFromUtf8(it->get_ref<const std::string&>());
        if (hint.is_relative() && std::filesystem::is_regular_file(target.parent_path() / hint, ec))
            *it = PathToUtf8((relative.parent_path() / hint).lexically_normal());
    }
    result["materialName"] = PathToUtf8(path.stem());
    for (const auto& [field, value] : local.items())
    {
        if (field == "parent" || field == "schemaVersion")
            continue;
        if (field == "properties" || field == "textures" || field == "staticSwitches")
        {
            if (!value.is_object() || (result.contains(field) && !result[field].is_object()))
            {
                errors.push_back("MaterialAsset: expected an object for " + field);
                return false;
            }
            if (!result.contains(field))
                result[field] = nlohmann::json::object();
            result[field].update(value);
            if (field == "properties")
            {
                auto& keys = result["graphPropertyOverrides"];
                if (keys.is_null())
                    keys = nlohmann::json::array();
                if (!keys.is_array())
                {
                    errors.push_back("MaterialAsset: invalid parent graphPropertyOverrides.");
                    return false;
                }
                for (const auto& entry : value.items())
                    if (std::find(keys.begin(), keys.end(), entry.key()) == keys.end())
                        keys.push_back(entry.key());
            }
        }
        else if (value.is_null())
            result.erase(field);
        else
            result[field] = value;
    }
    return true;
}

}

bool MaterialAsset::ResolveJson(std::string_view text, const std::filesystem::path& path, nlohmann::json& resolved)
{
    nlohmann::json local;
    if (!ParseMaterialObject(text, local, m_Errors))
        return false;
    if (local.contains("parent") || local.contains("staticSwitches"))
        m_AuthoredOverrides = std::make_shared<const nlohmann::json>(local);
    const bool valid = ResolveMaterialJson(std::move(local), path, m_ParentChain, resolved, m_Errors);
    if (!m_ParentChain.empty())
        m_ParentChain.erase(m_ParentChain.begin());
    return valid;
}

bool MaterialAsset::ApplyStaticSwitches(const nlohmann::json& resolved)
{
    m_StaticSwitchNames = m_Doc.keywords;
    if (auto switches = resolved.find("staticSwitches"); switches != resolved.end())
    {
        if (!switches->is_object())
        {
            m_Errors.push_back("MaterialAsset: staticSwitches must be an object.");
            return false;
        }
        for (const auto& [name, enabled] : switches->items())
        {
            auto keyword = Rendering::SanitizeUserKeyword(name);
            if (!keyword || *keyword != name || !enabled.is_boolean())
            {
                m_Errors.push_back("MaterialAsset: invalid static switch " + name);
                return false;
            }
            if (std::find(m_StaticSwitchNames.begin(), m_StaticSwitchNames.end(), name) == m_StaticSwitchNames.end())
                m_StaticSwitchNames.push_back(name);
            std::erase(m_Doc.keywords, name);
            if (enabled.get<bool>())
                m_Doc.keywords.push_back(name);
        }
        if (m_Doc.keywords.size() > Rendering::kMaxUserKeywords)
        {
            m_Errors.push_back("MaterialAsset: too many enabled static switches.");
            return false;
        }
    }
    return true;
}

nlohmann::json MaterialAsset::SerializeForSave(const MaterialDocument& edited) const
{
    auto after = SerializeMaterialDocument(edited);
    if (!m_AuthoredOverrides)
        return after;
    auto local = *m_AuthoredOverrides;
    const auto before = SerializeMaterialDocument(m_Doc);
    for (const auto& [field, value] : after.items())
    {
        if (before.contains(field) && before.at(field) == value)
            continue;
        if (field == "properties" || field == "textures")
        {
            for (const auto& [name, slot] : value.items())
                if (!before.contains(field) || !before.at(field).contains(name) || before.at(field).at(name) != slot)
                    local[field][name] = slot;
        }
        else
            local[field] = value;
    }
    for (const auto& entry : before.items())
    {
        if (!after.contains(entry.key()))
        {
            if (m_ParentChain.empty())
                local.erase(entry.key());
            else
                local[entry.key()] = nullptr;
        }
    }
    return local;
}

}
