#pragma once

#include "Input/InputSystem.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace GameEngine::Input
{

/// Activation phase produced by evaluating an IInputTrigger on the current frame.
enum class TriggerState : std::uint8_t
{
    None = 0,
    Ongoing = 1,
    Triggered = 2,
    Canceled = 3,
};

/// Per-frame inputs provided to trigger evaluators.
struct TriggerEvaluationContext
{
    float DeltaTime = 0.0f;
    bool IsActuated = false;
    float ActuationValue = 0.0f;
    /// Optional predicate queried by ChordTrigger to inspect co-required actions.
    std::function<bool(ActionId)> IsActionDown;
};

/// Result returned from a single trigger evaluation step.
struct TriggerResult
{
    TriggerState State = TriggerState::None;
    float ElapsedSeconds = 0.0f;
};

/// Stateful trigger rule controlling when an actuated binding fires an action.
class IInputTrigger
{
  public:
    virtual ~IInputTrigger() = default;
    virtual TriggerResult Evaluate(const TriggerEvaluationContext& ctx) = 0;
    virtual void Reset() = 0;
    virtual std::shared_ptr<IInputTrigger> Clone() const = 0;
};

/// Fires on the rising edge when input transitions from unactuated to actuated.
class PressedTrigger final : public IInputTrigger
{
  public:
    TriggerResult Evaluate(const TriggerEvaluationContext& ctx) override;
    void Reset() override;
    std::shared_ptr<IInputTrigger> Clone() const override;

  private:
    bool m_WasActuated = false;
};

/// Fires on the falling edge when input transitions from actuated back to unactuated.
class ReleasedTrigger final : public IInputTrigger
{
  public:
    TriggerResult Evaluate(const TriggerEvaluationContext& ctx) override;
    void Reset() override;
    std::shared_ptr<IInputTrigger> Clone() const override;

  private:
    bool m_WasActuated = false;
};

/// Fires every frame while input remains actuated.
class DownTrigger final : public IInputTrigger
{
  public:
    TriggerResult Evaluate(const TriggerEvaluationContext& ctx) override;
    void Reset() override;
    std::shared_ptr<IInputTrigger> Clone() const override;
};

/// Fires after input stays continuously actuated for `holdDurationSeconds`.
/// When `oneShot` is true, fires once per press and waits for release before re-arming.
class HoldTrigger final : public IInputTrigger
{
  public:
    explicit HoldTrigger(float holdDurationSeconds = 0.5f, bool oneShot = true) noexcept;

    TriggerResult Evaluate(const TriggerEvaluationContext& ctx) override;
    void Reset() override;
    std::shared_ptr<IInputTrigger> Clone() const override;

    float GetHoldDurationSeconds() const noexcept { return m_HoldDurationSeconds; }
    bool IsOneShot() const noexcept { return m_OneShot; }

  private:
    float m_HoldDurationSeconds = 0.5f;
    bool m_OneShot = true;
    float m_ElapsedSeconds = 0.0f;
    bool m_FiredThisHold = false;
};

/// Fires on release when the press duration did not exceed `maxDurationSeconds`.
class TapTrigger final : public IInputTrigger
{
  public:
    explicit TapTrigger(float maxDurationSeconds = 0.25f) noexcept;

    TriggerResult Evaluate(const TriggerEvaluationContext& ctx) override;
    void Reset() override;
    std::shared_ptr<IInputTrigger> Clone() const override;

    float GetMaxDurationSeconds() const noexcept { return m_MaxDurationSeconds; }

  private:
    float m_MaxDurationSeconds = 0.25f;
    float m_HeldSeconds = 0.0f;
    bool m_WasActuated = false;
    bool m_ExceededLimit = false;
};

/// Fires when two valid taps occur within `doubleTapWindowSeconds`.
class DoubleTapTrigger final : public IInputTrigger
{
  public:
    explicit DoubleTapTrigger(float doubleTapWindowSeconds = 0.35f, float maxTapDurationSeconds = 0.25f) noexcept;

    TriggerResult Evaluate(const TriggerEvaluationContext& ctx) override;
    void Reset() override;
    std::shared_ptr<IInputTrigger> Clone() const override;

  private:
    float m_WindowSeconds = 0.35f;
    float m_MaxTapDurationSeconds = 0.25f;
    float m_CurrentPressSeconds = 0.0f;
    float m_TimeSinceFirstTap = 0.0f;
    bool m_WasActuated = false;
    bool m_PressExceededLimit = false;
    bool m_WaitingForSecondTap = false;
};

/// Fires while input is actuated and every required co-action is simultaneously held down.
class ChordTrigger final : public IInputTrigger
{
  public:
    explicit ChordTrigger(std::vector<ActionId> requiredActions);

    TriggerResult Evaluate(const TriggerEvaluationContext& ctx) override;
    void Reset() override;
    std::shared_ptr<IInputTrigger> Clone() const override;

    const std::vector<ActionId>& GetRequiredActions() const noexcept { return m_RequiredActions; }

  private:
    std::vector<ActionId> m_RequiredActions;
    bool m_WasTriggered = false;
};

/// Composite trigger requiring every child trigger to evaluate to Triggered simultaneously.
class AllOfTrigger final : public IInputTrigger
{
  public:
    explicit AllOfTrigger(std::vector<std::shared_ptr<IInputTrigger>> children);

    TriggerResult Evaluate(const TriggerEvaluationContext& ctx) override;
    void Reset() override;
    std::shared_ptr<IInputTrigger> Clone() const override;

  private:
    std::vector<std::shared_ptr<IInputTrigger>> m_Children;
};

/// Composite trigger firing when any child trigger evaluates to Triggered.
class AnyOfTrigger final : public IInputTrigger
{
  public:
    explicit AnyOfTrigger(std::vector<std::shared_ptr<IInputTrigger>> children);

    TriggerResult Evaluate(const TriggerEvaluationContext& ctx) override;
    void Reset() override;
    std::shared_ptr<IInputTrigger> Clone() const override;

  private:
    std::vector<std::shared_ptr<IInputTrigger>> m_Children;
};

} // namespace GameEngine::Input
