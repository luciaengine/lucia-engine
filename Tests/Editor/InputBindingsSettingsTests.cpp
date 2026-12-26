#include "Core/Engine.h"
#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Settings/InputBindingsSettingsPage.h"
#include "Editor/Settings/SettingsStore.h"
#include "Input/GamepadCodes.h"
#include "Input/InputSystem.h"
#include "TestTempDir.h"
#include "../../Engine/Modules/Rendering/Tests/ScopedEnvVar.h"

#include <gtest/gtest.h>

namespace GameEngine::Editor
{
namespace
{
class InputBindingsSettingsTest : public testing::Test
{
protected:
    void SetUp() override { EngineCore::GetInstance().SetRuntimeInput(&m_Gameplay); }
    void TearDown() override { EngineCore::GetInstance().SetRuntimeInput(nullptr); }

    TestUtils::ScopedTempDir m_Root{TestUtils::MakeUniqueTempDirectory("input-preferences")};
    Rendering::Tests::ScopedEnvVar m_Override{"GE_EDITOR_USER_DATA_ROOT", m_Root.Path().string().c_str()};
    Input::InputSystem m_Gameplay{Input::SinkRole::Gameplay};
};

TEST_F(InputBindingsSettingsTest, SavedPreferencesLiveEditsAndResetReachGameplay)
{
    SettingsStore prefs = OpenEditorPreferences();
    ASSERT_TRUE(prefs.Load());
    prefs.SetString("inputBindings.conflictPolicy", "reject");
    prefs.SetBool("inputBindings.autoSwitchDevicePrompts", false);
    prefs.SetDouble("inputBindings.gamepadStickThreshold", 0.6);
    ASSERT_TRUE(prefs.Save());

    RegisterInputBindingsSettingsCategory();
    SettingsCategoryDescriptor category;
    ASSERT_TRUE(EditorSettingsRegistry::Get().TryGet("inputBindings", category));
    ASSERT_EQ(category.Fields.size(), 4u);
    using Field = SettingsFieldDescriptor;
    const auto& policy = std::get<Field::DropdownField>(category.Fields[0].Control);
    const auto& automatic = std::get<Field::ToggleField>(category.Fields[1].Control);
    const auto& threshold = std::get<Field::SliderField>(category.Fields[2].Control);
    const auto& reset = std::get<Field::ButtonField>(category.Fields[3].Control);

    Input::ActionBinding binding{};
    binding.device = Input::DeviceType::Keyboard;
    binding.code = 65;
    Input::ActionDesc action{};
    action.id = 1;
    action.bindings.push_back(binding);
    m_Gameplay.RegisterAction(1, action);
    action.id = 2;
    action.bindings.front().code = 66;
    m_Gameplay.RegisterAction(1, action);
    EXPECT_FALSE(m_Gameplay.RebindAction(1, 2, binding).Applied);
    policy.Set("overwrite");
    EXPECT_TRUE(m_Gameplay.RebindAction(1, 2, binding).Applied);
    EXPECT_TRUE(m_Gameplay.GetBindings(1, 1).empty());

    float axes[Input::kGamepadAxisCount] = {0.8f};
    m_Gameplay.OnGamepadState(0, axes, Input::kGamepadAxisCount, true);
    EXPECT_EQ(m_Gameplay.GetActiveInputDevice(), Input::InputDeviceKind::Unknown);
    automatic.Set(true);
    axes[0] = 0.5f;
    m_Gameplay.OnGamepadState(0, axes, Input::kGamepadAxisCount, true);
    EXPECT_EQ(m_Gameplay.GetActiveInputDevice(), Input::InputDeviceKind::Unknown);
    threshold.Set(0.45f);
    m_Gameplay.OnGamepadState(0, axes, Input::kGamepadAxisCount, true);
    EXPECT_EQ(m_Gameplay.GetActiveInputDevice(), Input::InputDeviceKind::Gamepad);

    reset.OnClick();
    EXPECT_EQ(policy.Get(), "swap");
    EXPECT_TRUE(automatic.Get());
    EXPECT_FLOAT_EQ(threshold.Get(), 0.25f);
    RegisterInputBindingsSettingsCategory();
    EXPECT_EQ(policy.Get(), "swap");
    EXPECT_TRUE(automatic.Get());
    EXPECT_FLOAT_EQ(threshold.Get(), 0.25f);
}
} // namespace
} // namespace GameEngine::Editor
