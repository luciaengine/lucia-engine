#include "Input/InputMappingContext.h"

#include "Input/KeyCodes.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace GameEngine::Input
{

namespace
{

struct RawInputToken
{
    DeviceType Device = DeviceType::Unknown;
    int Code = 0;

    bool operator==(const RawInputToken&) const = default;
};

bool ContainsToken(const std::vector<RawInputToken>& tokens, DeviceType device, int code)
{
    return std::find(tokens.begin(), tokens.end(), RawInputToken{device, code}) != tokens.end();
}

bool ContainsAction(const std::vector<ActionId>& ids, ActionId id)
{
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

int DeriveShortcutMods(const InputSystem& input)
{
    int mods = 0;
    if (input.IsKeyDown(kKeyCode_LeftShift) || input.IsKeyDown(kKeyCode_RightShift))
        mods |= kModShift;
    if (input.IsKeyDown(kKeyCode_LeftControl) || input.IsKeyDown(kKeyCode_RightControl))
        mods |= kModControl;
    if (input.IsKeyDown(kKeyCode_LeftAlt) || input.IsKeyDown(kKeyCode_RightAlt))
        mods |= kModAlt;
    if (input.IsKeyDown(kKeyCode_LeftSuper) || input.IsKeyDown(kKeyCode_RightSuper))
        mods |= kModSuper;
    return mods;
}

bool MatchesModifiers(int activeMods, const ActionBinding& binding)
{
    const int required = static_cast<int>(binding.requiredMods);
    if ((activeMods & required) != required)
        return false;
    if ((activeMods & static_cast<int>(binding.forbiddenMods)) != 0)
        return false;
    return true;
}

InputValue SampleRawBinding(const InputSystem& input,
                            const EnhancedActionBinding& binding,
                            bool isAxis,
                            int activeMods,
                            bool& outPhysicallyDown)
{
    outPhysicallyDown = false;
    const ActionBinding& raw = binding.RawBinding;
    if (!MatchesModifiers(activeMods, raw))
        return InputValue{};

    if (raw.device == DeviceType::Keyboard)
    {
        if (input.IsKeyDown(raw.code))
        {
            outPhysicallyDown = true;
            return InputValue::FromScalar(isAxis ? raw.scale : 1.0f);
        }
        return InputValue{};
    }

    if (raw.device == DeviceType::Mouse)
    {
        if (isAxis)
        {
            const Mathematics::Vector2 mouseDelta = input.GetMouseDelta();
            if (raw.code == kMouseAxisX)
            {
                outPhysicallyDown = std::fabs(mouseDelta.x) > 0.0f;
                return InputValue::FromScalar(mouseDelta.x * raw.scale);
            }
            if (raw.code == kMouseAxisY)
            {
                outPhysicallyDown = std::fabs(mouseDelta.y) > 0.0f;
                return InputValue::FromScalar(mouseDelta.y * raw.scale);
            }
        }
        if (input.IsMouseButtonDown(raw.code))
        {
            outPhysicallyDown = true;
            return InputValue::FromScalar(isAxis ? raw.scale : 1.0f);
        }
        return InputValue{};
    }

    if (raw.device == DeviceType::Gamepad)
    {
        if (!input.IsGamepadConnected(0))
            return InputValue{};
        if (isAxis)
        {
            const float x = input.GetGamepadAxis(0, static_cast<GamepadAxis>(raw.code));
            if (binding.UseGamepadStick2D && binding.SecondaryAxisCode >= 0 &&
                binding.SecondaryAxisCode < kGamepadAxisCount)
            {
                const float y = input.GetGamepadAxis(0, static_cast<GamepadAxis>(binding.SecondaryAxisCode));
                outPhysicallyDown = std::sqrt(x * x + y * y) >= binding.ActuationThreshold;
                return InputValue{Mathematics::Vector2{x * raw.scale, y * raw.scale}};
            }
            outPhysicallyDown = std::fabs(x) >= binding.ActuationThreshold;
            return InputValue::FromScalar(x * raw.scale);
        }

        if (raw.code >= 0 && raw.code < kGamepadButtonCount &&
            input.IsGamepadButtonDown(0, static_cast<GamepadButton>(raw.code)))
        {
            outPhysicallyDown = true;
            return InputValue::FromScalar(1.0f);
        }
    }

    return InputValue{};
}

TriggerResult EvaluateBindingTriggers(const EnhancedActionBinding& binding,
                                      const TriggerEvaluationContext& ctx)
{
    if (binding.Triggers.empty())
        return TriggerResult{ctx.IsActuated ? TriggerState::Triggered : TriggerState::None, 0.0f};

    bool allTriggered = true;
    bool anyOngoing = false;
    bool anyCanceled = false;
    float maxElapsed = 0.0f;
    for (const auto& trigger : binding.Triggers)
    {
        if (!trigger)
            continue;
        const TriggerResult res = trigger->Evaluate(ctx);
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

void ResetBindingState(EnhancedActionBinding& binding)
{
    binding.Modifiers.Reset();
    for (const auto& trigger : binding.Triggers)
    {
        if (trigger)
            trigger->Reset();
    }
}

void ResetActionState(EnhancedActionDesc& desc)
{
    for (EnhancedActionBinding& binding : desc.Bindings)
        ResetBindingState(binding);
}

int TriggerPriority(TriggerState state) noexcept
{
    switch (state)
    {
    case TriggerState::Triggered: return 3;
    case TriggerState::Ongoing: return 2;
    case TriggerState::Canceled: return 1;
    case TriggerState::None: return 0;
    }
    return 0;
}

} // namespace

InputMappingContext::InputMappingContext(ContextId id, std::int32_t priority, std::string name)
    : m_Id(id)
    , m_Priority(priority)
    , m_Name(std::move(name))
{
}

void InputMappingContext::AddAction(EnhancedActionDesc desc)
{
    const ActionId id = desc.Id;
    m_Actions.InsertOrAssign(id, std::move(desc));
}

bool InputMappingContext::RemoveAction(ActionId id)
{
    return m_Actions.Erase(id);
}

EnhancedActionDesc* InputMappingContext::FindAction(ActionId id)
{
    return m_Actions.Find(id);
}

const EnhancedActionDesc* InputMappingContext::FindAction(ActionId id) const
{
    return m_Actions.Find(id);
}

void InputMappingContext::AddBlockedAction(ActionId id)
{
    if (!ContainsAction(m_BlockedActions, id))
        m_BlockedActions.push_back(id);
}

void InputMappingContext::RemoveBlockedAction(ActionId id)
{
    std::erase(m_BlockedActions, id);
}

bool InputMappingContext::IsActionBlocked(ActionId id) const
{
    return ContainsAction(m_BlockedActions, id);
}

void InputMappingContext::ResetRuntimeState()
{
    for (auto& [id, desc] : m_Actions)
    {
        (void)id;
        ResetActionState(desc);
    }
}

void InputContextStack::PushContext(std::shared_ptr<InputMappingContext> context)
{
    if (!context)
        return;

    const ContextId id = context->GetId();
    for (StackEntry& entry : m_Entries)
    {
        if (entry.Context->GetId() == id)
        {
            entry.Context = std::move(context);
            entry.PushSequence = m_NextSequence++;
            SortEntries();
            return;
        }
    }

    m_Entries.push_back(StackEntry{std::move(context), m_NextSequence++});
    SortEntries();
}

bool InputContextStack::PopContext(ContextId id)
{
    const auto it = std::find_if(m_Entries.begin(), m_Entries.end(),
                                 [id](const StackEntry& entry) { return entry.Context->GetId() == id; });
    if (it == m_Entries.end())
        return false;
    it->Context->ResetRuntimeState();
    m_Entries.erase(it);
    return true;
}

bool InputContextStack::SetContextEnabled(ContextId id, bool enabled)
{
    const auto ctx = FindContext(id);
    if (!ctx)
        return false;
    if (ctx->IsEnabled() && !enabled)
        ctx->ResetRuntimeState();
    ctx->SetEnabled(enabled);
    return true;
}

void InputContextStack::RefreshPriorities()
{
    SortEntries();
}

std::shared_ptr<InputMappingContext> InputContextStack::FindContext(ContextId id) const
{
    for (const StackEntry& entry : m_Entries)
    {
        if (entry.Context->GetId() == id)
            return entry.Context;
    }
    return nullptr;
}

std::vector<std::shared_ptr<InputMappingContext>> InputContextStack::GetOrderedContexts() const
{
    std::vector<std::shared_ptr<InputMappingContext>> ordered;
    ordered.reserve(m_Entries.size());
    for (const StackEntry& entry : m_Entries)
        ordered.push_back(entry.Context);
    return ordered;
}

void InputContextStack::SortEntries()
{
    std::sort(m_Entries.begin(), m_Entries.end(), [](const StackEntry& a, const StackEntry& b) {
        if (a.Context->GetPriority() != b.Context->GetPriority())
            return a.Context->GetPriority() > b.Context->GetPriority();
        return a.PushSequence > b.PushSequence;
    });
}

void InputContextStack::Evaluate(const InputSystem& input, float deltaTime)
{
    const int activeMods = DeriveShortcutMods(input);

    FlatMap<ActionId, EnhancedActionState> nextStates;
    std::vector<ActionId> consumedActions;
    std::vector<RawInputToken> consumedInputs;
    bool lowerBlocked = false;

    for (StackEntry& entry : m_Entries)
    {
        InputMappingContext& context = *entry.Context;
        if (!context.IsEnabled())
            continue;

        if (lowerBlocked)
        {
            // Mark every action in suppressed contexts as consumed and reset triggers/smoothing.
            const auto& actions = context.GetActions();
            for (const auto& [actionId, desc] : actions)
            {
                (void)desc;
                if (!nextStates.Contains(actionId))
                {
                    EnhancedActionState blocked{};
                    blocked.ConsumedByHigherPriority = true;
                    nextStates.InsertOrAssign(actionId, blocked);
                }
            }
            context.ResetRuntimeState();
            continue;
        }

        // Mutable view via FindAction so modifiers/triggers advance cleanly without copying descriptors.
        struct SampledBinding
        {
            EnhancedActionBinding* Binding = nullptr;
            InputValue ModifiedValue{};
            bool Actuated = false;
            float Magnitude = 0.0f;
            bool BlockedByRawConsumption = false;
        };

        struct PreparedAction
        {
            ActionId Id = 0u;
            EnhancedActionDesc* Desc = nullptr;
            bool Blocked = false;
            std::vector<SampledBinding> Bindings;
            bool AnyActuated = false;
        };

        std::vector<PreparedAction> prepared;
        prepared.reserve(context.GetActions().Size());
        FlatMap<ActionId, bool> physicalDownMap;

        // Pass 1: sample raw input and run modifiers so ChordTrigger queries are order-independent.
        for (const auto& [actionId, constDesc] : context.GetActions())
        {
            (void)constDesc;
            EnhancedActionDesc* desc = context.FindAction(actionId);
            if (desc == nullptr)
                continue;

            PreparedAction prep;
            prep.Id = actionId;
            prep.Desc = desc;
            prep.Blocked = ContainsAction(consumedActions, actionId);
            if (prep.Blocked)
            {
                ResetActionState(*desc);
                prepared.push_back(std::move(prep));
                continue;
            }

            prep.Bindings.reserve(desc->Bindings.size());
            for (EnhancedActionBinding& binding : desc->Bindings)
            {
                SampledBinding sb;
                sb.Binding = &binding;
                const bool primaryBlocked = ContainsToken(consumedInputs, binding.RawBinding.device, binding.RawBinding.code);
                const bool secondaryBlocked = binding.UseGamepadStick2D && binding.SecondaryAxisCode >= 0 &&
                                              ContainsToken(consumedInputs, binding.RawBinding.device, binding.SecondaryAxisCode);
                if (primaryBlocked || secondaryBlocked)
                {
                    sb.BlockedByRawConsumption = true;
                    ResetBindingState(binding);
                    prep.Bindings.push_back(sb);
                    continue;
                }

                bool rawDown = false;
                const InputValue rawValue = SampleRawBinding(input, binding, desc->IsAxis, activeMods, rawDown);
                sb.ModifiedValue = binding.Modifiers.Apply(rawValue, deltaTime);
                const float mag2D = std::sqrt(sb.ModifiedValue.Value.x * sb.ModifiedValue.Value.x +
                                              sb.ModifiedValue.Value.y * sb.ModifiedValue.Value.y);
                sb.Magnitude = desc->IsAxis ? mag2D : std::fabs(sb.ModifiedValue.Scalar());
                sb.Actuated = rawDown || sb.Magnitude >= binding.ActuationThreshold;
                if (sb.Actuated)
                    prep.AnyActuated = true;
                prep.Bindings.push_back(sb);
            }

            physicalDownMap.InsertOrAssign(actionId, prep.AnyActuated);
            prepared.push_back(std::move(prep));
        }

        // Pass 2: evaluate triggers and commit consumption.
        std::vector<ActionId> contextConsumedActions;
        std::vector<RawInputToken> contextConsumedInputs;
        for (PreparedAction& prep : prepared)
        {
            if (prep.Blocked)
            {
                if (!nextStates.Contains(prep.Id))
                {
                    EnhancedActionState blocked{};
                    blocked.ConsumedByHigherPriority = true;
                    nextStates.InsertOrAssign(prep.Id, blocked);
                }
                continue;
            }

            EnhancedActionState state{};
            float bestMagnitude = -1.0f;
            bool anyTriggered = false;
            bool anyConsumedActivity = false;

            for (const SampledBinding& sb : prep.Bindings)
            {
                if (sb.BlockedByRawConsumption || sb.Binding == nullptr)
                    continue;

                TriggerEvaluationContext triggerCtx;
                triggerCtx.DeltaTime = deltaTime;
                triggerCtx.IsActuated = sb.Actuated;
                triggerCtx.ActuationValue = sb.Magnitude;
                triggerCtx.IsActionDown = [&physicalDownMap](ActionId requiredId) {
                    const bool* down = physicalDownMap.Find(requiredId);
                    return down != nullptr && *down;
                };

                const TriggerResult triggerResult = EvaluateBindingTriggers(*sb.Binding, triggerCtx);
                if (TriggerPriority(triggerResult.State) > TriggerPriority(state.Trigger))
                {
                    state.Trigger = triggerResult.State;
                    state.ElapsedSeconds = triggerResult.ElapsedSeconds;
                }
                else if (triggerResult.State == state.Trigger)
                {
                    state.ElapsedSeconds = std::max(state.ElapsedSeconds, triggerResult.ElapsedSeconds);
                }

                if (triggerResult.State == TriggerState::Triggered)
                    anyTriggered = true;

                if (sb.Magnitude > bestMagnitude)
                {
                    bestMagnitude = sb.Magnitude;
                    state.Value2D = sb.ModifiedValue.Value;
                    state.Base.value = sb.ModifiedValue.Scalar();
                }

                if (prep.Desc->ConsumeInput &&
                    (sb.Actuated || triggerResult.State == TriggerState::Ongoing ||
                     triggerResult.State == TriggerState::Triggered))
                {
                    anyConsumedActivity = true;
                    const RawInputToken primary{sb.Binding->RawBinding.device, sb.Binding->RawBinding.code};
                    if (!ContainsToken(contextConsumedInputs, primary.Device, primary.Code))
                        contextConsumedInputs.push_back(primary);
                    if (sb.Binding->UseGamepadStick2D && sb.Binding->SecondaryAxisCode >= 0)
                    {
                        const RawInputToken secondary{sb.Binding->RawBinding.device, sb.Binding->SecondaryAxisCode};
                        if (!ContainsToken(contextConsumedInputs, secondary.Device, secondary.Code))
                            contextConsumedInputs.push_back(secondary);
                    }
                }
            }

            const bool* prevPressedPtr = m_PreviousPressed.Find(prep.Id);
            const bool prevPressed = prevPressedPtr != nullptr && *prevPressedPtr;
            const bool nowPressed = anyTriggered;
            state.Base.pressed = nowPressed;
            state.Base.justPressed = nowPressed && !prevPressed;
            state.Base.justReleased = !nowPressed && prevPressed;

            if (!nextStates.Contains(prep.Id))
                nextStates.InsertOrAssign(prep.Id, state);

            if (prep.Desc->ConsumeInput && (anyConsumedActivity || nowPressed))
            {
                if (!ContainsAction(contextConsumedActions, prep.Id))
                    contextConsumedActions.push_back(prep.Id);
            }
        }

        for (const ActionId id : contextConsumedActions)
        {
            if (!ContainsAction(consumedActions, id))
                consumedActions.push_back(id);
        }
        for (const RawInputToken& token : contextConsumedInputs)
        {
            if (!ContainsToken(consumedInputs, token.Device, token.Code))
                consumedInputs.push_back(token);
        }
        for (const ActionId blockedId : context.GetBlockedActions())
        {
            if (!ContainsAction(consumedActions, blockedId))
                consumedActions.push_back(blockedId);
        }
        if (context.BlocksLowerContexts())
            lowerBlocked = true;
    }

    m_PreviousPressed.Clear();
    for (const auto& [actionId, state] : nextStates)
        m_PreviousPressed.InsertOrAssign(actionId, state.Base.pressed);
    m_ResolvedStates = std::move(nextStates);
}

EnhancedActionState InputContextStack::GetActionState(ActionId id) const
{
    if (const EnhancedActionState* state = m_ResolvedStates.Find(id))
        return *state;
    return EnhancedActionState{};
}

bool InputContextStack::IsActionTriggered(ActionId id) const
{
    return GetActionState(id).Trigger == TriggerState::Triggered;
}

bool InputContextStack::IsActionDown(ActionId id) const
{
    return GetActionState(id).Base.pressed;
}

bool InputContextStack::WasActionConsumed(ActionId id) const
{
    return GetActionState(id).ConsumedByHigherPriority;
}

void InputContextStack::Reset()
{
    for (StackEntry& entry : m_Entries)
        entry.Context->ResetRuntimeState();
    m_ResolvedStates.Clear();
    m_PreviousPressed.Clear();
}

void InputContextStack::Clear()
{
    Reset();
    m_Entries.clear();
}

} // namespace GameEngine::Input
