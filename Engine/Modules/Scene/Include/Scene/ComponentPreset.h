#pragma once

#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <nlohmann/json.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Scene
{

/// Captures a reusable subset of component properties as a `.preset` document.
/// Scene-local entity references are stripped on capture so applying a preset preserves per-object links.
struct ComponentPreset
{
    static constexpr uint32 kFormatVersion = 1;

    std::string Name;
    std::string ComponentType;
    nlohmann::json Properties = nlohmann::json::object();
    FlatMap<std::string, bool> IncludedFields;
    std::vector<std::string> AssetGuids;

    /// Populates the preset from a serialized component JSON object, dropping scene-local entity reference fields.
    static ComponentPreset Capture(std::string_view name,
                                   std::string_view componentType,
                                   const nlohmann::json& componentValues,
                                   const std::vector<std::string>& sceneEntityRefFields = {},
                                   const std::vector<std::string>& assetGuidFields = {});

    /// Applies included fields from this preset onto `targetComponentValues`.
    /// Returns the number of fields written.
    size_t ApplyTo(nlohmann::json& targetComponentValues) const;

    /// Toggles whether `fieldName` participates when applying this preset.
    void SetFieldIncluded(std::string_view fieldName, bool included);
    bool IsFieldIncluded(std::string_view fieldName) const;

    std::string ToJsonString() const;
    static bool FromJsonString(std::string_view jsonText,
                               ComponentPreset& outPreset,
                               std::string* outError = nullptr);
};

/// Rule mapping a component type and object-name glob pattern (`*`, `?`) to a default preset.
struct DefaultPresetRule
{
    std::string ComponentType;
    std::string NameFilter;
    std::string PresetId;
};

/// Stores `.preset` assets and resolves the first matching default preset when a component is created.
class PresetManager
{
  public:
    void RegisterPreset(const std::string& presetId, ComponentPreset preset);
    bool RemovePreset(std::string_view presetId);
    const ComponentPreset* FindPreset(std::string_view presetId) const;

    void AddDefaultRule(DefaultPresetRule rule);
    void ClearDefaultRules();
    const std::vector<DefaultPresetRule>& DefaultRules() const { return m_DefaultRules; }

    /// Returns the first registered preset matching `componentType` and `objectName` glob filter, or nullptr.
    const ComponentPreset* ResolveDefaultPreset(std::string_view componentType,
                                                std::string_view objectName) const;

    /// Applies the resolved default preset to `targetComponentValues`, keeping keys listed in `preserveKeys`.
    size_t ApplyDefaultPreset(std::string_view componentType,
                              std::string_view objectName,
                              nlohmann::json& targetComponentValues,
                              const std::vector<std::string>& preserveKeys = {}) const;

    /// Matches `text` against a case-insensitive glob pattern supporting `*` and `?`.
    static bool MatchesGlob(std::string_view text, std::string_view pattern);

  private:
    FlatMap<std::string, ComponentPreset> m_Presets;
    std::vector<DefaultPresetRule> m_DefaultRules;
};

} // namespace GameEngine::Scene
