#include "Editor/Settings/InputBindingsSettingsPage.h"

#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Settings/SettingsStore.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

constexpr const char* kConflictPolicyPrefKey = "inputBindings.conflictPolicy";
constexpr const char* kAutoSwitchDevicePromptsPrefKey = "inputBindings.autoSwitchDevicePrompts";
constexpr const char* kGamepadStickThresholdPrefKey = "inputBindings.gamepadStickThreshold";

constexpr const char* kPolicySwap = "swap";
constexpr const char* kPolicyOverwrite = "overwrite";
constexpr const char* kPolicyReject = "reject";

constexpr Input::ConflictPolicy kDefaultConflictPolicy = Input::ConflictPolicy::Swap;
constexpr bool kDefaultAutoSwitchDevicePrompts = true;
constexpr float kDefaultGamepadStickThreshold = 0.25f;
constexpr float kMinGamepadStickThreshold = 0.05f;
constexpr float kMaxGamepadStickThreshold = 0.90f;
constexpr float kGamepadStickThresholdStep = 0.05f;

Input::ConflictPolicy s_ConflictPolicy = kDefaultConflictPolicy;
bool s_AutoSwitchDevicePrompts = kDefaultAutoSwitchDevicePrompts;
float s_GamepadStickThreshold = kDefaultGamepadStickThreshold;

const char* PolicyToValue(Input::ConflictPolicy policy)
{
    switch (policy)
    {
    case Input::ConflictPolicy::Swap:      return kPolicySwap;
    case Input::ConflictPolicy::Overwrite: return kPolicyOverwrite;
    case Input::ConflictPolicy::Reject:    return kPolicyReject;
    default:                               return kPolicySwap;
    }
}

Input::ConflictPolicy PolicyFromValue(const std::string& value)
{
    if (value == kPolicyOverwrite)
        return Input::ConflictPolicy::Overwrite;
    if (value == kPolicyReject)
        return Input::ConflictPolicy::Reject;
    return Input::ConflictPolicy::Swap;
}

float ClampThreshold(float value)
{
    return std::clamp(value, kMinGamepadStickThreshold, kMaxGamepadStickThreshold);
}

void ApplyStoredValues()
{
    SettingsStore prefs = OpenEditorPreferences();
    std::string error;
    prefs.Load(&error);

    std::string policyValue;
    if (prefs.TryGetString(kConflictPolicyPrefKey, policyValue))
        s_ConflictPolicy = PolicyFromValue(policyValue);

    bool autoSwitch = kDefaultAutoSwitchDevicePrompts;
    if (prefs.TryGetBool(kAutoSwitchDevicePromptsPrefKey, autoSwitch))
        s_AutoSwitchDevicePrompts = autoSwitch;

    double threshold = static_cast<double>(kDefaultGamepadStickThreshold);
    if (prefs.TryGetDouble(kGamepadStickThresholdPrefKey, threshold))
        s_GamepadStickThreshold = ClampThreshold(static_cast<float>(threshold));
}

void ResetDefaults()
{
    s_ConflictPolicy = kDefaultConflictPolicy;
    s_AutoSwitchDevicePrompts = kDefaultAutoSwitchDevicePrompts;
    s_GamepadStickThreshold = kDefaultGamepadStickThreshold;

    SettingsStore prefs = OpenEditorPreferences();
    std::string error;
    prefs.Load(&error);
    prefs.SetString(kConflictPolicyPrefKey, PolicyToValue(kDefaultConflictPolicy));
    prefs.SetBool(kAutoSwitchDevicePromptsPrefKey, kDefaultAutoSwitchDevicePrompts);
    prefs.SetDouble(kGamepadStickThresholdPrefKey, static_cast<double>(kDefaultGamepadStickThreshold));
    prefs.Save(&error);
}

} // namespace

Input::ConflictPolicy GetInputConflictPolicy()
{
    return s_ConflictPolicy;
}

bool GetAutoSwitchDevicePrompts()
{
    return s_AutoSwitchDevicePrompts;
}

float GetGamepadStickThreshold()
{
    return s_GamepadStickThreshold;
}

void RegisterInputBindingsSettingsCategory()
{
    SettingsCategoryDescriptor category;
    category.CategoryId = "inputBindings";
    category.Title = "Input Bindings";
    category.Group = SettingsCategoryGroup::UserSettings;
    category.TreeRowClass = "input-bindings-row";
    category.SearchKeywords =
        "input bindings rebind conflict swap overwrite reject device prompt gamepad stick deadzone threshold";
    category.Description =
        "Configure runtime input rebinding conflict behavior, automatic device prompt switching, "
        "and the gamepad analog stick noise threshold.";

    SettingsFieldDescriptor policyField;
    policyField.Label = "Conflict Policy";
    policyField.Tooltip =
        "How rebinding handles a key or button already assigned to another action in the same context. "
        "Swap exchanges both bindings, Overwrite clears the previous owner, and Reject cancels the change. "
        "Host-reserved shortcuts are always protected.";
    policyField.SearchKeywords = "conflict policy swap overwrite reject rebind keybind";
    policyField.PrefKey = kConflictPolicyPrefKey;
    SettingsFieldDescriptor::DropdownField policyDropdown;
    policyDropdown.OptionsProvider = []
    {
        return std::vector<SettingsFieldDescriptor::DropdownField::Option>{
            {kPolicySwap, "Swap"},
            {kPolicyOverwrite, "Overwrite"},
            {kPolicyReject, "Reject"},
        };
    };
    policyDropdown.DefaultValue = PolicyToValue(kDefaultConflictPolicy);
    policyDropdown.Get = [] { return std::string(PolicyToValue(s_ConflictPolicy)); };
    policyDropdown.Set = [](const std::string& value) { s_ConflictPolicy = PolicyFromValue(value); };
    policyField.Control = std::move(policyDropdown);
    category.Fields.push_back(std::move(policyField));

    SettingsFieldDescriptor autoSwitchField;
    autoSwitchField.Label = "Auto-Switch Device Prompts";
    autoSwitchField.Tooltip =
        "Automatically switch input glyphs when moving between keyboard/mouse, gamepad, and touch input.";
    autoSwitchField.SearchKeywords = "auto switch device prompt glyphs keyboard mouse gamepad touch";
    autoSwitchField.PrefKey = kAutoSwitchDevicePromptsPrefKey;
    SettingsFieldDescriptor::ToggleField autoSwitchToggle;
    autoSwitchToggle.DefaultValue = kDefaultAutoSwitchDevicePrompts;
    autoSwitchToggle.Get = GetAutoSwitchDevicePrompts;
    autoSwitchToggle.Set = [](bool enabled)
    {
        if (s_AutoSwitchDevicePrompts == enabled)
            return;
        s_AutoSwitchDevicePrompts = enabled;
    };
    autoSwitchField.Control = std::move(autoSwitchToggle);
    category.Fields.push_back(std::move(autoSwitchField));

    SettingsFieldDescriptor thresholdField;
    thresholdField.Label = "Gamepad Stick Threshold";
    thresholdField.Tooltip =
        "Minimum analog stick deflection required to treat a gamepad as the active input device. "
        "Higher values prevent resting stick drift from overriding keyboard/mouse prompts.";
    thresholdField.SearchKeywords = "gamepad stick deadzone threshold drift active device";
    thresholdField.PrefKey = kGamepadStickThresholdPrefKey;
    SettingsFieldDescriptor::SliderField thresholdSlider;
    thresholdSlider.DefaultValue = kDefaultGamepadStickThreshold;
    thresholdSlider.MinValue = kMinGamepadStickThreshold;
    thresholdSlider.MaxValue = kMaxGamepadStickThreshold;
    thresholdSlider.Step = kGamepadStickThresholdStep;
    thresholdSlider.Get = GetGamepadStickThreshold;
    thresholdSlider.Set = [](float value) { s_GamepadStickThreshold = ClampThreshold(value); };
    thresholdField.Control = std::move(thresholdSlider);
    category.Fields.push_back(std::move(thresholdField));

    SettingsFieldDescriptor resetField;
    resetField.SearchKeywords = "reset default input bindings preferences";
    SettingsFieldDescriptor::ButtonField resetButton;
    resetButton.ButtonText = "Reset Defaults";
    resetButton.OnClick = ResetDefaults;
    resetField.Control = std::move(resetButton);
    category.Fields.push_back(std::move(resetField));

    EditorSettingsRegistry::Get().RegisterCategory(std::move(category));
    ApplyStoredValues();
}

} // namespace GameEngine::Editor
