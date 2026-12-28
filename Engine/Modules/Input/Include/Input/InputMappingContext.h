#pragma once

#include "Input/InputModifiers.h"
#include "Input/InputSystem.h"
#include "Input/InputTriggers.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Input
{

/// Standard priority tiers for layered InputMappingContext stacks (higher values evaluate first).
enum class InputContextPriority : std::int32_t
{
    Default = 0,
    Gameplay = 100,
    Vehicle = 200,
    UIModal = 500,
    Pause = 1000,
};

/// Single binding inside an EnhancedActionDesc with optional modifier pipeline and trigger rules.
struct EnhancedActionBinding
{
    ActionBinding RawBinding{};
    /// When true for a Gamepad axis binding, reads `RawBinding.code` as X and `SecondaryAxisCode` as Y.
    bool UseGamepadStick2D = false;
    int SecondaryAxisCode = -1;
    /// Threshold at which a continuous or scalar input counts as actuated for trigger evaluation.
    float ActuationThreshold = 0.25f;
    InputModifierStack Modifiers;
    /// Empty means implicit Down semantics (triggered every frame while actuated).
    std::vector<std::shared_ptr<IInputTrigger>> Triggers;
};

/// Action definition registered inside an InputMappingContext.
struct EnhancedActionDesc
{
    ActionId Id = 0u;
    bool IsAxis = false;
    /// When true, blocks matching action IDs and actuated raw inputs from reaching lower-priority contexts.
    bool ConsumeInput = true;
    std::vector<EnhancedActionBinding> Bindings;
};

/// Evaluated per-frame state for an enhanced input action.
struct EnhancedActionState
{
    ActionState Base{};
    Mathematics::Vector2 Value2D{0.0f, 0.0f};
    TriggerState Trigger = TriggerState::None;
    float ElapsedSeconds = 0.0f;
    bool ConsumedByHigherPriority = false;
};

/// Priority-layered mapping context owning enhanced actions, modifiers, triggers, and explicit action blocks.
class InputMappingContext
{
  public:
    explicit InputMappingContext(ContextId id,
                                 std::int32_t priority = static_cast<std::int32_t>(InputContextPriority::Gameplay),
                                 std::string name = {});

    ContextId GetId() const noexcept { return m_Id; }
    const std::string& GetName() const noexcept { return m_Name; }

    std::int32_t GetPriority() const noexcept { return m_Priority; }
    void SetPriority(std::int32_t priority) noexcept { m_Priority = priority; }

    bool IsEnabled() const noexcept { return m_Enabled; }
    void SetEnabled(bool enabled) noexcept { m_Enabled = enabled; }

    /// When true and enabled, suppresses every lower-priority context (for modal menus or pause layers).
    bool BlocksLowerContexts() const noexcept { return m_BlocksLowerContexts; }
    void SetBlocksLowerContexts(bool blocks) noexcept { m_BlocksLowerContexts = blocks; }

    void AddAction(EnhancedActionDesc desc);
    bool RemoveAction(ActionId id);
    EnhancedActionDesc* FindAction(ActionId id);
    const EnhancedActionDesc* FindAction(ActionId id) const;
    const FlatMap<ActionId, EnhancedActionDesc>& GetActions() const noexcept { return m_Actions; }

    /// Explicitly prevents `id` from firing in lower-priority contexts while this context is enabled.
    void AddBlockedAction(ActionId id);
    void RemoveBlockedAction(ActionId id);
    bool IsActionBlocked(ActionId id) const;
    const std::vector<ActionId>& GetBlockedActions() const noexcept { return m_BlockedActions; }

    /// Resets stateful triggers and smoothing modifiers across every action in this context.
    void ResetRuntimeState();

  private:
    ContextId m_Id = 0u;
    std::int32_t m_Priority = static_cast<std::int32_t>(InputContextPriority::Gameplay);
    std::string m_Name;
    bool m_Enabled = true;
    bool m_BlocksLowerContexts = false;
    FlatMap<ActionId, EnhancedActionDesc> m_Actions;
    std::vector<ActionId> m_BlockedActions;
};

/// Evaluates a priority-ordered stack of InputMappingContext layers against an InputSystem each frame.
class InputContextStack
{
  public:
    /// Pushes (or updates) a context and re-sorts layers descending by priority (ties favor most recent push).
    void PushContext(std::shared_ptr<InputMappingContext> context);
    /// Removes a context by ID. Returns true if found and removed.
    bool PopContext(ContextId id);
    /// Enables or disables a pushed context by ID.
    bool SetContextEnabled(ContextId id, bool enabled);
    /// Re-sorts layers after a context's priority has been changed at runtime.
    void RefreshPriorities();

    std::shared_ptr<InputMappingContext> FindContext(ContextId id) const;
    /// Returns pushed contexts ordered from highest priority to lowest.
    std::vector<std::shared_ptr<InputMappingContext>> GetOrderedContexts() const;
    std::size_t Size() const noexcept { return m_Entries.size(); }

    /// Evaluates every context layer from highest priority to lowest, applying modifiers, triggers, and consumption.
    void Evaluate(const InputSystem& input, float deltaTime);

    EnhancedActionState GetActionState(ActionId id) const;
    bool IsActionTriggered(ActionId id) const;
    bool IsActionDown(ActionId id) const;
    bool WasActionConsumed(ActionId id) const;

    /// Clears evaluated states and resets every pushed context's stateful modifiers and triggers.
    void Reset();
    void Clear();

  private:
    struct StackEntry
    {
        std::shared_ptr<InputMappingContext> Context;
        std::uint64_t PushSequence = 0u;
    };

    void SortEntries();

    std::vector<StackEntry> m_Entries;
    std::uint64_t m_NextSequence = 1u;
    FlatMap<ActionId, EnhancedActionState> m_ResolvedStates;
    FlatMap<ActionId, bool> m_PreviousPressed;
};

} // namespace GameEngine::Input
