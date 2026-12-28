#include "Input/InputTriggers.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Input
{

namespace
{

float SafeDeltaTime(float deltaTime) noexcept
{
    return std::isfinite(deltaTime) && deltaTime > 0.0f ? deltaTime : 0.0f;
}

} // namespace

TriggerResult PressedTrigger::Evaluate(const TriggerEvaluationContext& ctx)
{
    const bool triggered = ctx.IsActuated && !m_WasActuated;
    m_WasActuated = ctx.IsActuated;
    return TriggerResult{triggered ? TriggerState::Triggered : TriggerState::None, 0.0f};
}

void PressedTrigger::Reset()
{
    m_WasActuated = false;
}

std::shared_ptr<IInputTrigger> PressedTrigger::Clone() const
{
    return std::make_shared<PressedTrigger>();
}

TriggerResult ReleasedTrigger::Evaluate(const TriggerEvaluationContext& ctx)
{
    const bool triggered = !ctx.IsActuated && m_WasActuated;
    m_WasActuated = ctx.IsActuated;
    return TriggerResult{triggered ? TriggerState::Triggered : TriggerState::None, 0.0f};
}

void ReleasedTrigger::Reset()
{
    m_WasActuated = false;
}

std::shared_ptr<IInputTrigger> ReleasedTrigger::Clone() const
{
    return std::make_shared<ReleasedTrigger>();
}

TriggerResult DownTrigger::Evaluate(const TriggerEvaluationContext& ctx)
{
    return TriggerResult{ctx.IsActuated ? TriggerState::Triggered : TriggerState::None, 0.0f};
}

void DownTrigger::Reset() {}

std::shared_ptr<IInputTrigger> DownTrigger::Clone() const
{
    return std::make_shared<DownTrigger>();
}

HoldTrigger::HoldTrigger(float holdDurationSeconds, bool oneShot) noexcept
    : m_HoldDurationSeconds(std::isfinite(holdDurationSeconds) && holdDurationSeconds > 0.0f ? holdDurationSeconds : 0.0f)
    , m_OneShot(oneShot)
{
}

TriggerResult HoldTrigger::Evaluate(const TriggerEvaluationContext& ctx)
{
    const float dt = SafeDeltaTime(ctx.DeltaTime);
    if (!ctx.IsActuated)
    {
        const bool wasOngoing = m_ElapsedSeconds > 0.0f && !m_FiredThisHold;
        m_ElapsedSeconds = 0.0f;
        m_FiredThisHold = false;
        return TriggerResult{wasOngoing ? TriggerState::Canceled : TriggerState::None, 0.0f};
    }

    m_ElapsedSeconds += dt;
    if (m_ElapsedSeconds >= m_HoldDurationSeconds)
    {
        if (m_OneShot)
        {
            if (!m_FiredThisHold)
            {
                m_FiredThisHold = true;
                return TriggerResult{TriggerState::Triggered, m_ElapsedSeconds};
            }
            return TriggerResult{TriggerState::None, m_ElapsedSeconds};
        }
        m_FiredThisHold = true;
        return TriggerResult{TriggerState::Triggered, m_ElapsedSeconds};
    }
    return TriggerResult{TriggerState::Ongoing, m_ElapsedSeconds};
}

void HoldTrigger::Reset()
{
    m_ElapsedSeconds = 0.0f;
    m_FiredThisHold = false;
}

std::shared_ptr<IInputTrigger> HoldTrigger::Clone() const
{
    return std::make_shared<HoldTrigger>(m_HoldDurationSeconds, m_OneShot);
}

TapTrigger::TapTrigger(float maxDurationSeconds) noexcept
    : m_MaxDurationSeconds(std::isfinite(maxDurationSeconds) && maxDurationSeconds > 0.0f ? maxDurationSeconds : 0.25f)
{
}

TriggerResult TapTrigger::Evaluate(const TriggerEvaluationContext& ctx)
{
    const float dt = SafeDeltaTime(ctx.DeltaTime);
    if (ctx.IsActuated)
    {
        if (!m_WasActuated)
        {
            m_HeldSeconds = 0.0f;
            m_ExceededLimit = false;
        }
        m_WasActuated = true;
        m_HeldSeconds += dt;
        if (m_HeldSeconds > m_MaxDurationSeconds)
        {
            const bool justExceeded = !m_ExceededLimit;
            m_ExceededLimit = true;
            return TriggerResult{justExceeded ? TriggerState::Canceled : TriggerState::None, m_HeldSeconds};
        }
        return TriggerResult{TriggerState::Ongoing, m_HeldSeconds};
    }

    const bool released = m_WasActuated;
    const bool validTap = released && !m_ExceededLimit && m_HeldSeconds <= m_MaxDurationSeconds;
    const float duration = m_HeldSeconds;
    m_WasActuated = false;
    m_HeldSeconds = 0.0f;
    m_ExceededLimit = false;
    return TriggerResult{validTap ? TriggerState::Triggered : TriggerState::None, validTap ? duration : 0.0f};
}

void TapTrigger::Reset()
{
    m_HeldSeconds = 0.0f;
    m_WasActuated = false;
    m_ExceededLimit = false;
}

std::shared_ptr<IInputTrigger> TapTrigger::Clone() const
{
    return std::make_shared<TapTrigger>(m_MaxDurationSeconds);
}

DoubleTapTrigger::DoubleTapTrigger(float doubleTapWindowSeconds, float maxTapDurationSeconds) noexcept
    : m_WindowSeconds(std::isfinite(doubleTapWindowSeconds) && doubleTapWindowSeconds > 0.0f
                          ? doubleTapWindowSeconds
                          : 0.35f)
    , m_MaxTapDurationSeconds(std::isfinite(maxTapDurationSeconds) && maxTapDurationSeconds > 0.0f
                                  ? maxTapDurationSeconds
                                  : 0.25f)
{
}

TriggerResult DoubleTapTrigger::Evaluate(const TriggerEvaluationContext& ctx)
{
    const float dt = SafeDeltaTime(ctx.DeltaTime);
    if (ctx.IsActuated)
    {
        if (!m_WasActuated)
        {
            m_CurrentPressSeconds = 0.0f;
            m_PressExceededLimit = false;
        }
        m_WasActuated = true;
        m_CurrentPressSeconds += dt;
        if (m_WaitingForSecondTap)
            m_TimeSinceFirstTap += dt;

        if (m_CurrentPressSeconds > m_MaxTapDurationSeconds)
        {
            const bool justCanceled = !m_PressExceededLimit;
            m_PressExceededLimit = true;
            m_WaitingForSecondTap = false;
            m_TimeSinceFirstTap = 0.0f;
            return TriggerResult{justCanceled ? TriggerState::Canceled : TriggerState::None, m_CurrentPressSeconds};
        }
        return TriggerResult{TriggerState::Ongoing,
                             m_WaitingForSecondTap ? m_TimeSinceFirstTap : m_CurrentPressSeconds};
    }

    // Input is currently up.
    if (m_WasActuated)
    {
        m_WasActuated = false;
        const bool validTap = !m_PressExceededLimit && m_CurrentPressSeconds <= m_MaxTapDurationSeconds;
        m_CurrentPressSeconds = 0.0f;
        m_PressExceededLimit = false;

        if (!validTap)
        {
            m_WaitingForSecondTap = false;
            m_TimeSinceFirstTap = 0.0f;
            return TriggerResult{TriggerState::None, 0.0f};
        }

        if (m_WaitingForSecondTap && m_TimeSinceFirstTap <= m_WindowSeconds)
        {
            const float elapsed = m_TimeSinceFirstTap;
            m_WaitingForSecondTap = false;
            m_TimeSinceFirstTap = 0.0f;
            return TriggerResult{TriggerState::Triggered, elapsed};
        }

        m_WaitingForSecondTap = true;
        m_TimeSinceFirstTap = 0.0f;
        return TriggerResult{TriggerState::Ongoing, 0.0f};
    }

    if (m_WaitingForSecondTap)
    {
        m_TimeSinceFirstTap += dt;
        if (m_TimeSinceFirstTap > m_WindowSeconds)
        {
            m_WaitingForSecondTap = false;
            m_TimeSinceFirstTap = 0.0f;
            return TriggerResult{TriggerState::Canceled, 0.0f};
        }
        return TriggerResult{TriggerState::Ongoing, m_TimeSinceFirstTap};
    }

    return TriggerResult{TriggerState::None, 0.0f};
}

void DoubleTapTrigger::Reset()
{
    m_CurrentPressSeconds = 0.0f;
    m_TimeSinceFirstTap = 0.0f;
    m_WasActuated = false;
    m_PressExceededLimit = false;
    m_WaitingForSecondTap = false;
}

std::shared_ptr<IInputTrigger> DoubleTapTrigger::Clone() const
{
    return std::make_shared<DoubleTapTrigger>(m_WindowSeconds, m_MaxTapDurationSeconds);
}

ChordTrigger::ChordTrigger(std::vector<ActionId> requiredActions)
    : m_RequiredActions(std::move(requiredActions))
{
}

TriggerResult ChordTrigger::Evaluate(const TriggerEvaluationContext& ctx)
{
    bool chordHeld = ctx.IsActuated;
    if (chordHeld)
    {
        for (const ActionId required : m_RequiredActions)
        {
            if (!ctx.IsActionDown || !ctx.IsActionDown(required))
            {
                chordHeld = false;
                break;
            }
        }
    }

    if (chordHeld)
    {
        m_WasTriggered = true;
        return TriggerResult{TriggerState::Triggered, 0.0f};
    }
    if (m_WasTriggered)
    {
        m_WasTriggered = false;
        return TriggerResult{TriggerState::Canceled, 0.0f};
    }
    return TriggerResult{TriggerState::None, 0.0f};
}

void ChordTrigger::Reset()
{
    m_WasTriggered = false;
}

std::shared_ptr<IInputTrigger> ChordTrigger::Clone() const
{
    return std::make_shared<ChordTrigger>(m_RequiredActions);
}

AllOfTrigger::AllOfTrigger(std::vector<std::shared_ptr<IInputTrigger>> children)
    : m_Children(std::move(children))
{
}

TriggerResult AllOfTrigger::Evaluate(const TriggerEvaluationContext& ctx)
{
    if (m_Children.empty())
        return TriggerResult{ctx.IsActuated ? TriggerState::Triggered : TriggerState::None, 0.0f};

    bool allTriggered = true;
    bool anyOngoing = false;
    bool anyCanceled = false;
    float maxElapsed = 0.0f;
    for (const auto& child : m_Children)
    {
        if (!child)
            continue;
        const TriggerResult res = child->Evaluate(ctx);
        maxElapsed = std::max(maxElapsed, res.ElapsedSeconds);
        if (res.State != TriggerState::Triggered)
            allTriggered = false;
        if (res.State == TriggerState::Ongoing)
            anyOngoing = true;
        if (res.State == TriggerState::Canceled)
            anyCanceled = true;
    }

    if (allTriggered)
        return TriggerResult{TriggerState::Triggered, maxElapsed};
    if (anyCanceled)
        return TriggerResult{TriggerState::Canceled, maxElapsed};
    if (anyOngoing)
        return TriggerResult{TriggerState::Ongoing, maxElapsed};
    return TriggerResult{TriggerState::None, maxElapsed};
}

void AllOfTrigger::Reset()
{
    for (const auto& child : m_Children)
    {
        if (child)
            child->Reset();
    }
}

std::shared_ptr<IInputTrigger> AllOfTrigger::Clone() const
{
    std::vector<std::shared_ptr<IInputTrigger>> cloned;
    cloned.reserve(m_Children.size());
    for (const auto& child : m_Children)
        cloned.push_back(child ? child->Clone() : nullptr);
    return std::make_shared<AllOfTrigger>(std::move(cloned));
}

AnyOfTrigger::AnyOfTrigger(std::vector<std::shared_ptr<IInputTrigger>> children)
    : m_Children(std::move(children))
{
}

TriggerResult AnyOfTrigger::Evaluate(const TriggerEvaluationContext& ctx)
{
    bool anyTriggered = false;
    bool anyOngoing = false;
    bool anyCanceled = false;
    float maxElapsed = 0.0f;
    for (const auto& child : m_Children)
    {
        if (!child)
            continue;
        const TriggerResult res = child->Evaluate(ctx);
        maxElapsed = std::max(maxElapsed, res.ElapsedSeconds);
        if (res.State == TriggerState::Triggered)
            anyTriggered = true;
        else if (res.State == TriggerState::Ongoing)
            anyOngoing = true;
        else if (res.State == TriggerState::Canceled)
            anyCanceled = true;
    }

    if (anyTriggered)
        return TriggerResult{TriggerState::Triggered, maxElapsed};
    if (anyOngoing)
        return TriggerResult{TriggerState::Ongoing, maxElapsed};
    if (anyCanceled)
        return TriggerResult{TriggerState::Canceled, maxElapsed};
    return TriggerResult{TriggerState::None, maxElapsed};
}

void AnyOfTrigger::Reset()
{
    for (const auto& child : m_Children)
    {
        if (child)
            child->Reset();
    }
}

std::shared_ptr<IInputTrigger> AnyOfTrigger::Clone() const
{
    std::vector<std::shared_ptr<IInputTrigger>> cloned;
    cloned.reserve(m_Children.size());
    for (const auto& child : m_Children)
        cloned.push_back(child ? child->Clone() : nullptr);
    return std::make_shared<AnyOfTrigger>(std::move(cloned));
}

} // namespace GameEngine::Input
