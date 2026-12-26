#include "Input/GamepadCodes.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <string>
#include <vector>

using namespace GameEngine::Input;
using GameEngine::Mathematics::Vector2;

namespace
{

constexpr ContextId kGameplayContext = HashInput("Rebind.Gameplay");
constexpr ContextId kMenuContext = HashInput("Rebind.Menu");
constexpr ActionId kJumpAction = HashInput("Rebind.Jump");
constexpr ActionId kInteractAction = HashInput("Rebind.Interact");
constexpr ActionId kHostOverlayAction = HashInput("Rebind.HostOverlay");
constexpr ActionId kMoveAxisAction = HashInput("Rebind.MoveAxis");

constexpr KeyCode kKeySpace = kKeyCode_Space;
constexpr KeyCode kKeyE = 69;
constexpr KeyCode kKeyF = 70;
constexpr KeyCode kKeyR = 82;
constexpr KeyCode kKeyA = 65;
constexpr KeyCode kKeyD = 68;
constexpr KeyCode kKeyEscape = kKeyCode_Escape;

ActionBinding MakeKeyBinding(KeyCode key,
                             float scale = 1.0f,
                             ModifierFlags requiredMods = ModifierFlags::None,
                             ModifierFlags forbiddenMods = ModifierFlags::None)
{
    ActionBinding binding{};
    binding.device = DeviceType::Keyboard;
    binding.code = key;
    binding.scale = scale;
    binding.requiredMods = requiredMods;
    binding.forbiddenMods = forbiddenMods;
    return binding;
}

void RegisterSimpleKeyAction(InputSystem& input,
                             ContextId context,
                             ActionId action,
                             KeyCode key,
                             bool hostReserved = false)
{
    ActionDesc desc{};
    desc.id = action;
    desc.hostReserved = hostReserved;
    desc.bindings.push_back(MakeKeyBinding(key));
    input.RegisterAction(context, desc);
}

} // namespace

TEST(InputRebindingTests, SwapExchangesConflictingBindingsAndSupportsSingleStepUndo)
{
    InputSystem input;
    RegisterSimpleKeyAction(input, kGameplayContext, kJumpAction, kKeySpace);
    RegisterSimpleKeyAction(input, kGameplayContext, kInteractAction, kKeyE);

    const RebindResult result = input.RebindAction(
        kGameplayContext, kJumpAction, MakeKeyBinding(kKeyE), ConflictPolicy::Swap, 0);

    EXPECT_TRUE(result.Applied);
    EXPECT_TRUE(result.ConflictDetected);
    EXPECT_TRUE(result.Swapped);
    EXPECT_EQ(result.PreviousBinding.device, DeviceType::Keyboard);
    EXPECT_EQ(result.PreviousBinding.code, kKeySpace);
    EXPECT_EQ(result.Conflict.Context, kGameplayContext);
    EXPECT_EQ(result.Conflict.Action, kInteractAction);
    EXPECT_EQ(result.Conflict.BindingIndex, 0u);
    EXPECT_EQ(result.Conflict.Binding.code, kKeyE);

    const auto jumpBindings = input.GetBindings(kGameplayContext, kJumpAction);
    const auto interactBindings = input.GetBindings(kGameplayContext, kInteractAction);
    ASSERT_EQ(jumpBindings.size(), 1u);
    ASSERT_EQ(interactBindings.size(), 1u);
    EXPECT_EQ(jumpBindings[0].code, kKeyE);
    EXPECT_EQ(interactBindings[0].code, kKeySpace);

    // Undo in a single step using PreviousBinding.
    const RebindResult undoResult = input.RebindAction(
        kGameplayContext, kJumpAction, result.PreviousBinding, ConflictPolicy::Swap, 0);
    EXPECT_TRUE(undoResult.Applied);
    EXPECT_TRUE(undoResult.Swapped);

    EXPECT_EQ(input.GetBindings(kGameplayContext, kJumpAction)[0].code, kKeySpace);
    EXPECT_EQ(input.GetBindings(kGameplayContext, kInteractAction)[0].code, kKeyE);
}

TEST(InputRebindingTests, SwapFromEmptyActionTransfersConflictingBinding)
{
    InputSystem input;
    ActionDesc emptyDesc{};
    emptyDesc.id = kJumpAction;
    input.RegisterAction(kGameplayContext, emptyDesc);
    RegisterSimpleKeyAction(input, kGameplayContext, kInteractAction, kKeyE);

    const RebindResult result = input.RebindAction(
        kGameplayContext, kJumpAction, MakeKeyBinding(kKeyE), ConflictPolicy::Swap, 0);

    EXPECT_TRUE(result.Applied);
    EXPECT_TRUE(result.ConflictDetected);
    EXPECT_FALSE(result.Swapped);
    ASSERT_EQ(input.GetBindings(kGameplayContext, kJumpAction).size(), 1u);
    EXPECT_EQ(input.GetBindings(kGameplayContext, kJumpAction)[0].code, kKeyE);
    EXPECT_TRUE(input.GetBindings(kGameplayContext, kInteractAction).empty());
}

TEST(InputRebindingTests, OverwriteRemovesConflictingBindingAndAssignsNewOne)
{
    InputSystem input;
    RegisterSimpleKeyAction(input, kGameplayContext, kJumpAction, kKeySpace);
    RegisterSimpleKeyAction(input, kGameplayContext, kInteractAction, kKeyE);

    const RebindResult result = input.RebindAction(
        kGameplayContext, kJumpAction, MakeKeyBinding(kKeyE), ConflictPolicy::Overwrite, 0);

    EXPECT_TRUE(result.Applied);
    EXPECT_TRUE(result.ConflictDetected);
    EXPECT_FALSE(result.Swapped);
    EXPECT_EQ(result.PreviousBinding.code, kKeySpace);
    EXPECT_EQ(result.Conflict.Action, kInteractAction);

    const auto jumpBindings = input.GetBindings(kGameplayContext, kJumpAction);
    const auto interactBindings = input.GetBindings(kGameplayContext, kInteractAction);
    ASSERT_EQ(jumpBindings.size(), 1u);
    EXPECT_EQ(jumpBindings[0].code, kKeyE);
    EXPECT_TRUE(interactBindings.empty());
}

TEST(InputRebindingTests, RejectLeavesBothActionsUnchangedAndReportsConflict)
{
    InputSystem input;
    RegisterSimpleKeyAction(input, kGameplayContext, kJumpAction, kKeySpace);
    RegisterSimpleKeyAction(input, kGameplayContext, kInteractAction, kKeyE);

    const RebindResult result = input.RebindAction(
        kGameplayContext, kJumpAction, MakeKeyBinding(kKeyE), ConflictPolicy::Reject, 0);

    EXPECT_FALSE(result.Applied);
    EXPECT_TRUE(result.ConflictDetected);
    EXPECT_FALSE(result.Swapped);
    EXPECT_EQ(result.PreviousBinding.code, kKeySpace);
    EXPECT_EQ(result.Conflict.Action, kInteractAction);
    EXPECT_EQ(result.Conflict.BindingIndex, 0u);
    EXPECT_EQ(result.Conflict.Binding.code, kKeyE);

    EXPECT_EQ(input.GetBindings(kGameplayContext, kJumpAction)[0].code, kKeySpace);
    EXPECT_EQ(input.GetBindings(kGameplayContext, kInteractAction)[0].code, kKeyE);
}

TEST(InputRebindingTests, HostReservedActionsCannotBeSwappedOrOverwritten)
{
    InputSystem input;
    RegisterSimpleKeyAction(input, kGameplayContext, kJumpAction, kKeySpace);
    RegisterSimpleKeyAction(input, kGameplayContext, kHostOverlayAction, kKeyEscape, /*hostReserved=*/true);

    const RebindResult swapAttempt = input.RebindAction(
        kGameplayContext, kJumpAction, MakeKeyBinding(kKeyEscape), ConflictPolicy::Swap, 0);
    EXPECT_FALSE(swapAttempt.Applied);
    EXPECT_TRUE(swapAttempt.ConflictDetected);
    EXPECT_FALSE(swapAttempt.Swapped);
    EXPECT_EQ(swapAttempt.Conflict.Action, kHostOverlayAction);

    const RebindResult overwriteAttempt = input.RebindAction(
        kGameplayContext, kJumpAction, MakeKeyBinding(kKeyEscape), ConflictPolicy::Overwrite, 0);
    EXPECT_FALSE(overwriteAttempt.Applied);
    EXPECT_TRUE(overwriteAttempt.ConflictDetected);
    EXPECT_FALSE(overwriteAttempt.Swapped);
    EXPECT_EQ(overwriteAttempt.Conflict.Action, kHostOverlayAction);

    EXPECT_EQ(input.GetBindings(kGameplayContext, kJumpAction)[0].code, kKeySpace);
    EXPECT_EQ(input.GetBindings(kGameplayContext, kHostOverlayAction)[0].code, kKeyEscape);
    EXPECT_TRUE(input.IsHostReservedKey(kKeyEscape, 0));
}

TEST(InputRebindingTests, RebindingHostReservedActionPreservesFlag)
{
    InputSystem input;
    RegisterSimpleKeyAction(input, kGameplayContext, kHostOverlayAction, kKeyEscape, /*hostReserved=*/true);

    const RebindResult result = input.RebindAction(
        kGameplayContext, kHostOverlayAction, MakeKeyBinding(kKeyF), ConflictPolicy::Swap, 0);
    EXPECT_TRUE(result.Applied);
    EXPECT_FALSE(result.ConflictDetected);
    EXPECT_FALSE(input.IsHostReservedKey(kKeyEscape, 0));
    EXPECT_TRUE(input.IsHostReservedKey(kKeyF, 0));
}

TEST(InputRebindingTests, FindBindingConflictRespectsModifiersAndExcludeAction)
{
    InputSystem input;
    ActionDesc plain{};
    plain.id = kJumpAction;
    plain.bindings.push_back(MakeKeyBinding(kKeyE, 1.0f, ModifierFlags::None, ModifierFlags::Shift));
    input.RegisterAction(kGameplayContext, plain);

    // Same key with Shift required does not conflict with plain binding forbidding Shift.
    const auto shiftConflict = input.FindBindingConflict(
        kGameplayContext, kInteractAction, MakeKeyBinding(kKeyE, 1.0f, ModifierFlags::Shift, ModifierFlags::None));
    EXPECT_FALSE(shiftConflict.has_value());

    // Exact match conflicts (even when scale differs).
    const auto exactConflict = input.FindBindingConflict(
        kGameplayContext, kInteractAction, MakeKeyBinding(kKeyE, -1.0f, ModifierFlags::None, ModifierFlags::Shift));
    ASSERT_TRUE(exactConflict.has_value());
    EXPECT_EQ(exactConflict->Action, kJumpAction);
    EXPECT_EQ(exactConflict->BindingIndex, 0u);

    // Excluding the owning action suppresses self-conflict.
    const auto selfConflict = input.FindBindingConflict(
        kGameplayContext, kJumpAction, MakeKeyBinding(kKeyE, 1.0f, ModifierFlags::None, ModifierFlags::Shift));
    EXPECT_FALSE(selfConflict.has_value());

    // Unknown context/action returns empty results.
    EXPECT_TRUE(input.GetBindings(HashInput("Rebind.Missing"), kJumpAction).empty());
    EXPECT_TRUE(input.GetBindings(kGameplayContext, HashInput("Rebind.MissingAction")).empty());
}

TEST(InputRebindingTests, SecondaryBindingSlotAndOutOfRangeIndex)
{
    InputSystem input;
    ActionDesc jump{};
    jump.id = kJumpAction;
    jump.bindings.push_back(MakeKeyBinding(kKeySpace));
    jump.bindings.push_back(MakeKeyBinding(kKeyR));
    input.RegisterAction(kGameplayContext, jump);
    RegisterSimpleKeyAction(input, kGameplayContext, kInteractAction, kKeyF);

    // Out-of-range index fails cleanly without modifying state.
    const RebindResult invalidResult = input.RebindAction(
        kGameplayContext, kJumpAction, MakeKeyBinding(kKeyE), ConflictPolicy::Swap, 5);
    EXPECT_FALSE(invalidResult.Applied);

    // Swap secondary binding slot with interact's primary binding.
    const RebindResult result = input.RebindAction(
        kGameplayContext, kJumpAction, MakeKeyBinding(kKeyF), ConflictPolicy::Swap, 1);
    EXPECT_TRUE(result.Applied);
    EXPECT_TRUE(result.Swapped);
    EXPECT_EQ(input.GetBindings(kGameplayContext, kJumpAction)[0].code, kKeySpace);
    EXPECT_EQ(input.GetBindings(kGameplayContext, kJumpAction)[1].code, kKeyF);
    EXPECT_EQ(input.GetBindings(kGameplayContext, kInteractAction)[0].code, kKeyR);
}

TEST(InputRebindingTests, ActiveDeviceDetectionTransitionsAndFiresListener)
{
    InputSystem input;
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::Unknown);

    std::vector<InputDeviceKind> events;
    const auto handle = input.AddDeviceChangeListener(
        [&events](InputDeviceKind kind) { events.push_back(kind); });

    // Key press switches to KeyboardMouse.
    input.OnKey(kKeyA, kKeyActionPress, 0);
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::KeyboardMouse);

    // Repeated mouse/key input does not fire duplicate notifications.
    input.OnMouseButton(0, true, 0);
    input.OnMouseMove(Vector2{50.0f, 60.0f});
    EXPECT_EQ(events.size(), 1u);

    // Gamepad button switches to Gamepad.
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::A), true);
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::Gamepad);

    // Duplicate mouse move at exact same position does not switch back.
    input.OnMouseMove(Vector2{50.0f, 60.0f});
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::Gamepad);

    // Actual mouse movement switches back to KeyboardMouse.
    input.OnMouseMove(Vector2{75.0f, 60.0f});
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::KeyboardMouse);

    // Touch Began switches to Touch; Ended alone does not re-trigger.
    input.SetTouchPoint(1, Vector2{10.0f, 20.0f}, TouchPhase::Began, 1.0f);
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::Touch);

    // Unsubscribing stops further events.
    input.RemoveDeviceChangeListener(handle);
    input.OnKey(kKeyD, kKeyActionPress, 0);
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::KeyboardMouse);

    ASSERT_EQ(events.size(), 4u);
    EXPECT_EQ(events[0], InputDeviceKind::KeyboardMouse);
    EXPECT_EQ(events[1], InputDeviceKind::Gamepad);
    EXPECT_EQ(events[2], InputDeviceKind::KeyboardMouse);
    EXPECT_EQ(events[3], InputDeviceKind::Touch);
}

TEST(InputRebindingTests, GamepadStickDriftBelowDeadzoneIsIgnored)
{
    InputSystem input;
    std::vector<InputDeviceKind> events;
    input.AddDeviceChangeListener([&events](InputDeviceKind kind) { events.push_back(kind); });

    input.OnKey(kKeyA, kKeyActionPress, 0);
    ASSERT_EQ(input.GetActiveInputDevice(), InputDeviceKind::KeyboardMouse);

    // Small resting drift below 0.25f must not switch active device.
    const float driftAxes[kGamepadAxisCount] = {0.10f, -0.24f, 0.05f, 0.249f, 0.0f, 0.1f};
    input.OnGamepadState(0, driftAxes, kGamepadAxisCount, true);
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::KeyboardMouse);
    EXPECT_EQ(events.size(), 1u);

    // Deflection at or above 0.25f switches to Gamepad.
    const float activeAxes[kGamepadAxisCount] = {0.0f, -0.25f, 0.0f, 0.0f, 0.0f, 0.0f};
    input.OnGamepadState(0, activeAxes, kGamepadAxisCount, true);
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::Gamepad);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[1], InputDeviceKind::Gamepad);
}

TEST(InputRebindingTests, DeviceChangeListenerCanRemoveItselfSafely)
{
    InputSystem input;
    InputSystem::ListenerHandle selfHandle{};
    int callCount = 0;

    selfHandle = input.AddDeviceChangeListener(
        [&](InputDeviceKind)
        {
            ++callCount;
            input.RemoveDeviceChangeListener(selfHandle);
        });

    input.OnKey(kKeyA, kKeyActionPress, 0);
    input.OnGamepadButton(0, static_cast<int>(GamepadButton::B), true);
    EXPECT_EQ(callCount, 1);
}

TEST(InputRebindingTests, BindingsJsonRoundTripsAllFieldsAndVersion)
{
    InputSystem source;

    ActionDesc moveDesc{};
    moveDesc.id = kMoveAxisAction;
    moveDesc.isAxis = true;
    moveDesc.hostReserved = false;
    moveDesc.bindings.push_back(MakeKeyBinding(kKeyA, -1.0f, ModifierFlags::None, ModifierFlags::Control));
    moveDesc.bindings.push_back(MakeKeyBinding(kKeyD, 1.0f, ModifierFlags::Shift, ModifierFlags::Alt));
    source.RegisterAction(kGameplayContext, moveDesc);

    ActionDesc hostDesc{};
    hostDesc.id = kHostOverlayAction;
    hostDesc.isAxis = false;
    hostDesc.hostReserved = true;
    ActionBinding gamepadBind{};
    gamepadBind.device = DeviceType::Gamepad;
    gamepadBind.code = static_cast<int>(GamepadButton::Start);
    gamepadBind.scale = 1.0f;
    hostDesc.bindings.push_back(gamepadBind);
    source.RegisterAction(kGameplayContext, hostDesc);

    source.SetContextEnabled(kMenuContext, false);
    RegisterSimpleKeyAction(source, kMenuContext, kInteractAction, kKeyE);

    std::string json;
    ASSERT_TRUE(source.SerializeBindingsToJson(json));

    const nlohmann::json parsed = nlohmann::json::parse(json, nullptr, false);
    ASSERT_FALSE(parsed.is_discarded());
    ASSERT_TRUE(parsed.contains("version"));
    EXPECT_EQ(parsed["version"].get<int>(), 1);

    InputSystem target;
    target.PushContext(kGameplayContext);
    ASSERT_TRUE(target.DeserializeBindingsFromJson(json));

    // Verify axis bindings and modifiers round-tripped faithfully.
    const auto moveBindings = target.GetBindings(kGameplayContext, kMoveAxisAction);
    ASSERT_EQ(moveBindings.size(), 2u);
    EXPECT_EQ(moveBindings[0].device, DeviceType::Keyboard);
    EXPECT_EQ(moveBindings[0].code, kKeyA);
    EXPECT_FLOAT_EQ(moveBindings[0].scale, -1.0f);
    EXPECT_EQ(moveBindings[0].requiredMods, ModifierFlags::None);
    EXPECT_EQ(moveBindings[0].forbiddenMods, ModifierFlags::Control);
    EXPECT_EQ(moveBindings[1].code, kKeyD);
    EXPECT_FLOAT_EQ(moveBindings[1].scale, 1.0f);
    EXPECT_EQ(moveBindings[1].requiredMods, ModifierFlags::Shift);
    EXPECT_EQ(moveBindings[1].forbiddenMods, ModifierFlags::Alt);

    // Verify gamepad binding and hostReserved flag round-tripped.
    const auto hostBindings = target.GetBindings(kGameplayContext, kHostOverlayAction);
    ASSERT_EQ(hostBindings.size(), 1u);
    EXPECT_EQ(hostBindings[0].device, DeviceType::Gamepad);
    EXPECT_EQ(hostBindings[0].code, static_cast<int>(GamepadButton::Start));

    RegisterSimpleKeyAction(target, kGameplayContext, kJumpAction, kKeySpace);
    const RebindResult protectedAttempt = target.RebindAction(
        kGameplayContext, kJumpAction, gamepadBind, ConflictPolicy::Overwrite, 0);
    EXPECT_FALSE(protectedAttempt.Applied);
    EXPECT_TRUE(protectedAttempt.ConflictDetected);

    // Verify disabled context remained disabled (matches do not fire for disabled context).
    EXPECT_FALSE(target.MatchesKeyBinding(kMenuContext, kInteractAction, kKeyE, 0));

    // Verify deserialized axis binding actively drives InputSystem::Update().
    target.OnKey(kKeyA, kKeyActionPress, 0);
    target.Update(0.016f);
    EXPECT_FLOAT_EQ(target.GetActionState(kMoveAxisAction).value, -1.0f);
}

TEST(InputRebindingTests, DeserializeRejectsMalformedAndWrongVersionJsonWithoutMutatingState)
{
    InputSystem input;
    RegisterSimpleKeyAction(input, kGameplayContext, kJumpAction, kKeySpace);

    EXPECT_FALSE(input.DeserializeBindingsFromJson("not valid json {{{"));
    EXPECT_FALSE(input.DeserializeBindingsFromJson(R"({"contexts": []})"));
    EXPECT_FALSE(input.DeserializeBindingsFromJson(R"({"version": 2, "contexts": []})"));
    EXPECT_FALSE(input.DeserializeBindingsFromJson(R"({"version": 1, "contexts": "invalid"})"));
    EXPECT_FALSE(input.DeserializeBindingsFromJson(
        R"({"version": 1, "contexts": [{"id": 1, "actions": [{"id": 2, "bindings": [{"device": "Laser", "code": 65, "scale": 1.0, "requiredMods": 0, "forbiddenMods": 0}]}]}]})"));
    EXPECT_FALSE(input.DeserializeBindingsFromJson(
        R"({"version": 1, "contexts": [{"id": 1, "actions": [{"id": 2, "bindings": [{"device": "Keyboard", "code": 65, "scale": null, "requiredMods": 0, "forbiddenMods": 0}]}]}]})"));

    // Existing bindings must remain untouched after rejected loads.
    const auto jumpBindings = input.GetBindings(kGameplayContext, kJumpAction);
    ASSERT_EQ(jumpBindings.size(), 1u);
    EXPECT_EQ(jumpBindings[0].code, kKeySpace);
}

TEST(InputRebindingTests, ConfiguredPolicyAppliesOnlyWhenCallerOmitsPolicy)
{
    InputSystem input(SinkRole::Gameplay);
    RegisterSimpleKeyAction(input, kGameplayContext, kJumpAction, kKeySpace);
    RegisterSimpleKeyAction(input, kGameplayContext, kInteractAction, kKeyE);
    input.SetBindingPreferences({ConflictPolicy::Reject, true, 0.25f});
    EXPECT_FALSE(input.RebindAction(kGameplayContext, kJumpAction, MakeKeyBinding(kKeyE)).Applied);
    EXPECT_TRUE(input.RebindAction(kGameplayContext, kJumpAction, MakeKeyBinding(kKeyE), ConflictPolicy::Swap).Swapped);
    input.SetBindingPreferences({ConflictPolicy::Overwrite, true, 0.25f});
    EXPECT_TRUE(input.RebindAction(kGameplayContext, kJumpAction, MakeKeyBinding(kKeySpace)).Applied);
    EXPECT_TRUE(input.GetBindings(kGameplayContext, kInteractAction).empty());
}

TEST(InputRebindingTests, LivePromptPreferencesLeaveRawAxesAndTriggerThresholdAlone)
{
    InputSystem input(SinkRole::Gameplay);
    RegisterSimpleKeyAction(input, kGameplayContext, kJumpAction, kKeyA);
    input.PushContext(kGameplayContext);
    ASSERT_TRUE(input.OnKey(kKeyA, kKeyActionPress, 0));
    int changes = 0;
    input.AddDeviceChangeListener([&changes](InputDeviceKind) { ++changes; });
    input.SetBindingPreferences({ConflictPolicy::Swap, false, 0.5f});
    float axes[kGamepadAxisCount] = {0.75f};
    input.OnGamepadState(0, axes, kGamepadAxisCount, true);
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::KeyboardMouse);
    EXPECT_EQ(changes, 0);
    EXPECT_FLOAT_EQ(input.GetGamepadAxis(0, GamepadAxis::LeftX), 0.75f);
    input.SetBindingPreferences({ConflictPolicy::Swap, true, 0.5f});
    axes[0] = -0.49f;
    input.OnGamepadState(0, axes, kGamepadAxisCount, true);
    EXPECT_EQ(changes, 0);
    axes[0] = -0.5f;
    input.OnGamepadState(0, axes, kGamepadAxisCount, true);
    EXPECT_EQ(changes, 1);
    input.OnKey(kKeyA, kKeyActionPress, 0);
    axes[0] = 0.0f;
    axes[static_cast<int>(GamepadAxis::LeftTrigger)] = 0.3f;
    input.OnGamepadState(0, axes, kGamepadAxisCount, true);
    EXPECT_EQ(input.GetActiveInputDevice(), InputDeviceKind::Gamepad);
}
