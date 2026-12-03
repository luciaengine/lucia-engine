#pragma once

#include "AssetCore/Asset.h"
#include "Rendering/Materials/MaterialDocument.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine {

// Serialize a MaterialDocument to JSON (schemaVersion 3).
nlohmann::json SerializeMaterialDocument(const MaterialDocument& doc);

// Text-based material asset (.material JSON, schemaVersion 2 or 3).
class MaterialAsset : public Asset
{
public:
    MaterialAsset(const GUID& guid, const std::filesystem::path& path)
        : Asset(guid, AssetType::Material, path)
    {
    }

    bool Load() override;
    bool LoadFromData(std::span<const uint8> data) override;
    void Unload() override;

    /// Serialize edits while preserving the child's authored overrides.
    nlohmann::json SerializeForSave(const MaterialDocument& edited) const;
    const std::vector<std::string>& GetStaticSwitchNames() const { return m_StaticSwitchNames; }
    const nlohmann::json* GetAuthoredOverrides() const { return m_AuthoredOverrides.get(); }
    const std::vector<std::filesystem::path>& GetParentChain() const { return m_ParentChain; }

    const MaterialDocument& GetDocument() const { return m_Doc; }
    const std::vector<std::string>& GetErrors() const { return m_Errors; }

private:
    bool ResolveJson(std::string_view text, const std::filesystem::path& path, nlohmann::json& resolved);
    bool ApplyStaticSwitches(const nlohmann::json& resolved);
    bool ReloadFromData(std::span<const uint8> data) override;
    bool ParseFromText(std::string_view text, const std::filesystem::path& sourcePathForRelativeErrors);

private:
    std::vector<std::string> m_StaticSwitchNames;
    std::shared_ptr<const nlohmann::json> m_AuthoredOverrides;
    std::vector<std::filesystem::path> m_ParentChain;
    MaterialDocument m_Doc{};
    std::vector<std::string> m_Errors;
};

} // namespace GameEngine

