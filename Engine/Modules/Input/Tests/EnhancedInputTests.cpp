#include "Input/GamepadCodes.h"
#include "Input/HapticEffects.h"
#include "Input/InputMappingContext.h"
#include "Input/InputModifiers.h"
#include "Input/InputSystem.h"
#include "Input/InputTriggers.h"
#include "Input/KeyCodes.h"

#include <gtest/gtest.h>

#include <memory>
#include <vector>

namespace
{

using namespace GameEngine::Input;
using GameEngine::Mathematics::Vector2;

constexpr ContextId kGameplayCtxId = HashInput("Enhanced.Gameplay");
constexpr ContextId kVehicleCtxId = HashInput("Enhanced.Vehicle");
constexpr ContextId kModalCtxId = HashInput("Enhanced.UIModal");
constexpr ContextId kPauseCtxId = HashInput("Enhanced.Pause");

constexpr ActionId kJumpId = HashInput("Enhanced.Jump");
constexpr ActionId kHornId = HashInput("Enhanced.Horn");
constexpr ActionId kConfirmId = HashInput("Enhanced.Confirm");
constexpr ActionId kPauseId = HashInput("Enhanced.TogglePause");
constexpr ActionId kShiftModId = HashInput("Enhanced.Modifier");
constexpr ActionId kUltimateId = HashInput("Enhanced.Ultimate");
constexpr ActionId kMoveStickId = HashInput("Enhanced.MoveStick");

class RecordingHapticSink final : public IHapticOutputSink
{
  public:
    explicit RecordingHapticSink(HapticHardwareCapabilities caps) : m_Caps(caps) {}

    HapticHardwareCapabilities GetCapabilities() const noexcept override { return m_Caps; }

    void ApplyDualChannelRumble(float lowFrequency, float highFrequency) override
    {
        ++RumbleCalls;
        LastLow = lowFrequency;
        LastHigh = highFrequency;
    }

    void ApplyAdaptiveTriggers(const AdaptiveTriggerParams& left, const AdaptiveTriggerParams& right) override
    {
        ++TriggerCalls;
        LastLeft = left;
        LastRight = right;
    }

    void Stop() override
    {
        ++StopCalls;
        LastLow = 0.0f;
        LastHigh = 0.0f;
        LastLeft = {};
        LastRight = {};
    }

    int RumbleCalls = 0;
    int TriggerCalls = 0;
    int StopCalls = 0;
    float LastLow = 0.0f;
    float LastHigh = 0.0f;
    AdaptiveTriggerParams LastLeft{};
    AdaptiveTriggerParams LastRight{};

  private:
    HapticHardwareCapabilities m_Caps;
};

EnhancedActionDesc MakeKeyAction(ActionId id, KeyCode key, bool consume = true)
{
    EnhancedActionDesc desc;
    desc.Id = id;
    desc.ConsumeInput = consume;
    EnhancedActionBinding binding;
    binding.RawBinding.device = DeviceType::Keyboard;
    binding.RawBinding.code = key;
    desc.Bindings.push_back(std::move(binding));
    return desc;
}

TEST(EnhancedInputTests, LayeredContextsEnforcePriorityConsumptionAndModalBlocking)
{
    auto gameplay = std::make_shared<InputMappingContext>(
        kGameplayCtxId, static_cast<std::int32_t>(InputContextPriority::Gameplay), "Gameplay");
    gameplay->AddAction(MakeKeyAction(kJumpId, kKeyCode_Space, true));

    auto vehicle = std::make_shared<InputMappingContext>(
        kVehicleCtxId, static_cast<std::int32_t>(InputContextPriority::Vehicle), "Vehicle");
    vehicle->AddAction(MakeKeyAction(kHornId, kKeyCode_Space, true));

    auto modal = std::make_shared<InputMappingContext>(
        kModalCtxId, static_cast<std::int32_t>(InputContextPriority::UIModal), "UIModal");
    modal->AddAction(MakeKeyAction(kConfirmId, kKeyCode_Enter, true));
    modal->SetBlocksLowerContexts(true);

    auto pause = std::make_shared<InputMappingContext>(
        kPauseCtxId, static_cast<std::int32_t>(InputContextPriority::Pause), "Pause");
    pause->AddAction(MakeKeyAction(kPauseId, kKeyCode_Escape, true));
    pause->AddBlockedAction(kConfirmId);

    InputContextStack stack;
    stack.PushContext(gameplay);
    stack.PushContext(vehicle);

    const auto ordered = stack.GetOrderedContexts();
    ASSERT_EQ(ordered.size(), 2u);
    EXPECT_EQ(ordered[0]->GetId(), kVehicleCtxId);
    EXPECT_EQ(ordered[1]->GetId(), kGameplayCtxId);

    InputSystem input;
    input.OnKey(kKeyCode_Space, kKeyActionPress, 0);
    stack.Evaluate(input, 0.016f);

    // Vehicle consumes Space so Gameplay Jump must not fire.
    EXPECT_TRUE(stack.IsActionTriggered(kHornId));
    EXPECT_FALSE(stack.IsActionTriggered(kJumpId));

    // Disabling Vehicle lets Space fall through to Gameplay.
    ASSERT_TRUE(stack.SetContextEnabled(kVehicleCtxId, false));
    stack.Evaluate(input, 0.016f);
    EXPECT_FALSE(stack.IsActionTriggered(kHornId));
    EXPECT_TRUE(stack.IsActionTriggered(kJumpId));

    // Pushing UIModal blocks all lower contexts regardless of key.
    stack.PushContext(modal);
    input.OnKey(kKeyCode_Enter, kKeyActionPress, 0);
    stack.Evaluate(input, 0.016f);
    EXPECT_TRUE(stack.IsActionTriggered(kConfirmId));
    EXPECT_FALSE(stack.IsActionTriggered(kJumpId));
    EXPECT_TRUE(stack.WasActionConsumed(kJumpId));

    // Pushing Pause explicitly blocks Confirm even while Escape isn't Enter.
    stack.PushContext(pause);
    input.OnKey(kKeyCode_Escape, kKeyActionPress, 0);
    stack.Evaluate(input, 0.016f);
    EXPECT_TRUE(stack.IsActionTriggered(kPauseId));
    EXPECT_FALSE(stack.IsActionTriggered(kConfirmId));
    EXPECT_TRUE(stack.WasActionConsumed(kConfirmId));

    // Popping Pause and UIModal restores Gameplay immediately.
    ASSERT_TRUE(stack.PopContext(kPauseCtxId));
    ASSERT_TRUE(stack.PopContext(kModalCtxId));
    stack.Evaluate(input, 0.016f);
    EXPECT_TRUE(stack.IsActionTriggered(kJumpId));
}

TEST(EnhancedInputTests, ModifiersTransformScalarAnd2DStickValues)
{
    DeadZoneModifier axial(0.2f, 1.0f, DeadZoneKind::Axial);
    EXPECT_FLOAT_EQ(axial.Apply(InputValue{Vector2{0.1f, -0.19f}}, 0.016f).Value.x, 0.0f);
    EXPECT_FLOAT_EQ(axial.Apply(InputValue{Vector2{0.1f, -0.19f}}, 0.016f).Value.y, 0.0f);
    EXPECT_NEAR(axial.Apply(InputValue{Vector2{0.6f, 0.0f}}, 0.016f).Value.x, 0.5f, 1e-4f);

    DeadZoneModifier radial(0.25f, 1.0f, DeadZoneKind::Radial);
    EXPECT_FLOAT_EQ(radial.Apply(InputValue{Vector2{0.15f, 0.15f}}, 0.016f).Value.x, 0.0f);
    const InputValue radialOut = radial.Apply(InputValue{Vector2{0.625f, 0.0f}}, 0.016f);
    EXPECT_NEAR(radialOut.Value.x, 0.5f, 1e-4f);

    InputModifierStack stack;
    stack.Add(std::make_shared<SwizzleModifier>(SwizzleOrder::YX));
    stack.Add(std::make_shared<InvertModifier>(true, false));
    stack.Add(std::make_shared<ScaleModifier>(Vector2{2.0f, 3.0f}));
    stack.Add(std::make_shared<ClampModifier>(Vector2{-1.0f, -1.0f}, Vector2{1.0f, 1.0f}));

    const InputValue transformed = stack.Apply(InputValue{Vector2{0.2f, 0.8f}}, 0.016f);
    EXPECT_FLOAT_EQ(transformed.Value.x, -1.0f); // swizzle(0.8) -> invert(-0.8) -> scale(-1.6) -> clamp(-1.0)
    EXPECT_NEAR(transformed.Value.y, 0.6f, 1e-4f);

    SmoothModifier smooth(10.0f);
    const InputValue first = smooth.Apply(InputValue::FromScalar(0.0f), 0.016f);
    EXPECT_FLOAT_EQ(first.Scalar(), 0.0f);
    const InputValue mid = smooth.Apply(InputValue::FromScalar(1.0f), 0.05f);
    EXPECT_GT(mid.Scalar(), 0.0f);
    EXPECT_LT(mid.Scalar(), 1.0f);
    smooth.Reset();
    EXPECT_FLOAT_EQ(smooth.Apply(InputValue::FromScalar(0.5f), 0.016f).Scalar(), 0.5f);

    // Verify 2D gamepad stick modifier chain through InputContextStack.
    auto ctx = std::make_shared<InputMappingContext>(kGameplayCtxId);
    EnhancedActionDesc move;
    move.Id = kMoveStickId;
    move.IsAxis = true;
    EnhancedActionBinding stickBind;
    stickBind.RawBinding.device = DeviceType::Gamepad;
    stickBind.RawBinding.code = static_cast<int>(GamepadAxis::LeftX);
    stickBind.UseGamepadStick2D = true;
    stickBind.SecondaryAxisCode = static_cast<int>(GamepadAxis::LeftY);
    stickBind.ActuationThreshold = 0.2f;
    stickBind.Modifiers.Add(std::make_shared<DeadZoneModifier>(0.2f, 1.0f, DeadZoneKind::Radial));
    move.Bindings.push_back(std::move(stickBind));
    ctx->AddAction(std::move(move));

    InputContextStack ctxStack;
    ctxStack.PushContext(ctx);
    InputSystem input;
    const float axes[kGamepadAxisCount] = {0.6f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    input.OnGamepadState(0, axes, kGamepadAxisCount, true);
    ctxStack.Evaluate(input, 0.016f);
    EXPECT_NEAR(ctxStack.GetActionState(kMoveStickId).Value2D.x, 0.5f, 1e-4f);
}

TEST(EnhancedInputTests, EvaluatesPressedReleasedDownHoldTapAndDoubleTapTriggers)
{
    PressedTrigger pressed;
    EXPECT_EQ(pressed.Evaluate({0.016f, true, 1.0f, {}}).State, TriggerState::Triggered);
    EXPECT_EQ(pressed.Evaluate({0.016f, true, 1.0f, {}}).State, TriggerState::None);
    EXPECT_EQ(pressed.Evaluate({0.016f, false, 0.0f, {}}).State, TriggerState::None);

    ReleasedTrigger released;
    EXPECT_EQ(released.Evaluate({0.016f, true, 1.0f, {}}).State, TriggerState::None);
    EXPECT_EQ(released.Evaluate({0.016f, false, 0.0f, {}}).State, TriggerState::Triggered);

    DownTrigger down;
    EXPECT_EQ(down.Evaluate({0.016f, true, 1.0f, {}}).State, TriggerState::Triggered);
    EXPECT_EQ(down.Evaluate({0.016f, false, 0.0f, {}}).State, TriggerState::None);

    HoldTrigger hold(0.5f, true);
    EXPECT_EQ(hold.Evaluate({0.2f, true, 1.0f, {}}).State, TriggerState::Ongoing);
    EXPECT_EQ(hold.Evaluate({0.3f, true, 1.0f, {}}).State, TriggerState::Triggered);
    EXPECT_EQ(hold.Evaluate({0.2f, true, 1.0f, {}}).State, TriggerState::None);
    EXPECT_EQ(hold.Evaluate({0.016f, false, 0.0f, {}}).State, TriggerState::None);
    // Early release cancels ongoing hold.
    EXPECT_EQ(hold.Evaluate({0.2f, true, 1.0f, {}}).State, TriggerState::Ongoing);
    EXPECT_EQ(hold.Evaluate({0.016f, false, 0.0f, {}}).State, TriggerState::Canceled);

    TapTrigger tap(0.25f);
    EXPECT_EQ(tap.Evaluate({0.1f, true, 1.0f, {}}).State, TriggerState::Ongoing);
    EXPECT_EQ(tap.Evaluate({0.05f, false, 0.0f, {}}).State, TriggerState::Triggered);
    // Holding past max duration cancels the tap.
    EXPECT_EQ(tap.Evaluate({0.3f, true, 1.0f, {}}).State, TriggerState::Canceled);
    EXPECT_EQ(tap.Evaluate({0.05f, false, 0.0f, {}}).State, TriggerState::None);

    DoubleTapTrigger doubleTap(0.35f, 0.2f);
    EXPECT_EQ(doubleTap.Evaluate({0.05f, true, 1.0f, {}}).State, TriggerState::Ongoing);
    EXPECT_EQ(doubleTap.Evaluate({0.05f, false, 0.0f, {}}).State, TriggerState::Ongoing);
    EXPECT_EQ(doubleTap.Evaluate({0.1f, false, 0.0f, {}}).State, TriggerState::Ongoing);
    EXPECT_EQ(doubleTap.Evaluate({0.05f, true, 1.0f, {}}).State, TriggerState::Ongoing);
    EXPECT_EQ(doubleTap.Evaluate({0.05f, false, 0.0f, {}}).State, TriggerState::Triggered);
    // Expired window cancels the pending double-tap.
    EXPECT_EQ(doubleTap.Evaluate({0.05f, true, 1.0f, {}}).State, TriggerState::Ongoing);
    EXPECT_EQ(doubleTap.Evaluate({0.05f, false, 0.0f, {}}).State, TriggerState::Ongoing);
    EXPECT_EQ(doubleTap.Evaluate({0.4f, false, 0.0f, {}}).State, TriggerState::Canceled);
}

TEST(EnhancedInputTests, ChordAndCompositeTriggersRespectCoRequiredActions)
{
    auto ctx = std::make_shared<InputMappingContext>(kGameplayCtxId);
    ctx->AddAction(MakeKeyAction(kShiftModId, kKeyCode_LeftShift, false));

    EnhancedActionDesc ultimate = MakeKeyAction(kUltimateId, kKeyCode_Q, true);
    ultimate.Bindings[0].Triggers.push_back(std::make_shared<ChordTrigger>(std::vector<ActionId>{kShiftModId}));
    ctx->AddAction(std::move(ultimate));

    InputContextStack stack;
    stack.PushContext(ctx);
    InputSystem input;

    // Pressing Q alone must not satisfy the chord.
    input.OnKey(kKeyCode_Q, kKeyActionPress, 0);
    stack.Evaluate(input, 0.016f);
    EXPECT_FALSE(stack.IsActionTriggered(kUltimateId));

    // Holding Shift with Q fires the chord regardless of map iteration order.
    input.OnKey(kKeyCode_LeftShift, kKeyActionPress, kModShift);
    stack.Evaluate(input, 0.016f);
    EXPECT_TRUE(stack.IsActionTriggered(kUltimateId));

    // Releasing Shift cancels the active chord.
    input.OnKey(kKeyCode_LeftShift, kKeyActionRelease, 0);
    stack.Evaluate(input, 0.016f);
    EXPECT_EQ(stack.GetActionState(kUltimateId).Trigger, TriggerState::Canceled);

    AnyOfTrigger anyOf({std::make_shared<PressedTrigger>(), std::make_shared<ReleasedTrigger>()});
    EXPECT_EQ(anyOf.Evaluate({0.016f, true, 1.0f, {}}).State, TriggerState::Triggered);
    EXPECT_EQ(anyOf.Evaluate({0.016f, true, 1.0f, {}}).State, TriggerState::None);
    EXPECT_EQ(anyOf.Evaluate({0.016f, false, 0.0f, {}}).State, TriggerState::Triggered);

    AllOfTrigger allOf({std::make_shared<DownTrigger>(), std::make_shared<HoldTrigger>(0.2f, true)});
    EXPECT_EQ(allOf.Evaluate({0.1f, true, 1.0f, {}}).State, TriggerState::Ongoing);
    EXPECT_EQ(allOf.Evaluate({0.15f, true, 1.0f, {}}).State, TriggerState::Triggered);
}

TEST(EnhancedInputTests, HapticCurvesAndPlayerDispatchDualChannelTriggersAndFallback)
{
    HapticEffectCurve ramp = HapticEffectCurve::MakeRamp(0.0f, 1.0f, 1.0f, 0.0f, 1.0f);
    ramp.RightTrigger = AdaptiveTriggerParams{AdaptiveTriggerMode::Weapon, 0.2f, 0.8f, 0.8f, 0.0f};
    ramp.RightTriggerStrengthCurve.Keys = {
        GameEngine::Math::CurveKey{0.0f, 1.0f},
        GameEngine::Math::CurveKey{1.0f, 0.5f},
    };

    const HapticSample mid = ramp.Sample(0.5f);
    EXPECT_NEAR(mid.LowFrequency, 0.5f, 1e-4f);
    EXPECT_NEAR(mid.HighFrequency, 0.5f, 1e-4f);
    EXPECT_EQ(mid.RightTrigger.Mode, AdaptiveTriggerMode::Weapon);
    EXPECT_NEAR(mid.RightTrigger.Strength, 0.6f, 1e-4f);

    // Looping curve wraps cleanly past DurationSeconds.
    HapticEffectCurve loopRamp = ramp;
    loopRamp.Looping = true;
    EXPECT_NEAR(loopRamp.Sample(1.25f).LowFrequency, 0.25f, 1e-4f);

    // Hardware sink supporting both dual-channel rumble and adaptive triggers receives both channels.
    InputSystem input;
    RecordingHapticSink fullSink({true, true});
    DualChannelHapticPlayer player;
    player.SetMasterGain(0.5f);
    player.Play(ramp, 1.0f);

    player.Update(0.5f, input, &fullSink);
    EXPECT_EQ(fullSink.RumbleCalls, 1);
    EXPECT_EQ(fullSink.TriggerCalls, 1);
    EXPECT_NEAR(fullSink.LastLow, 0.25f, 1e-4f);
    EXPECT_NEAR(fullSink.LastHigh, 0.25f, 1e-4f);
    EXPECT_NEAR(fullSink.LastRight.Strength, 0.3f, 1e-4f);
    EXPECT_FLOAT_EQ(input.GetGamepadRumbleIntensity(), 0.0f);

    // Advancing past duration finishes the effect and sends zero/off commands to both channels.
    player.Update(0.6f, input, &fullSink);
    EXPECT_EQ(player.GetActiveEffectCount(), 0u);
    EXPECT_FLOAT_EQ(fullSink.LastLow, 0.0f);
    EXPECT_FLOAT_EQ(fullSink.LastHigh, 0.0f);
    EXPECT_FALSE(fullSink.LastRight.IsActive());

    // Without a capable sink, DualChannelHapticPlayer gracefully falls back to InputSystem::SetGamepadRumble.
    RecordingHapticSink basicSink({false, false});
    player.SetMasterGain(1.0f);
    player.Play(HapticEffectCurve::MakePulse(0.3f, 0.7f, 0.2f));
    player.Update(0.1f, input, &basicSink);
    EXPECT_EQ(basicSink.RumbleCalls, 0);
    EXPECT_EQ(basicSink.TriggerCalls, 0);
    EXPECT_NEAR(input.GetGamepadRumbleIntensity(), 0.7f, 1e-4f);

    player.Update(0.2f, input, &basicSink);
    EXPECT_FLOAT_EQ(input.GetGamepadRumbleIntensity(), 0.0f);
}

} // namespace
