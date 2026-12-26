#pragma once

#include "Types/FlatMap.h"

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GameplayAbilities
{

// Hierarchical dot-separated identifier (for example "Status.Debuff.Stun").
class GameplayTag
{
public:
    GameplayTag() = default;
    explicit GameplayTag(std::string_view rawName);

    bool IsValid() const { return !m_Name.empty(); }
    const std::string& GetName() const { return m_Name; }
    std::uint64_t GetHash() const { return m_Hash; }

    // True when this tag equals `other` exactly.
    bool MatchesExact(const GameplayTag& other) const;

    // True when this tag equals `ancestorOrExact` or descends from it at a dot boundary.
    // Example: "Status.Debuff.Stun".MatchesTag("Status.Debuff") is true.
    bool MatchesTag(const GameplayTag& ancestorOrExact) const;

    // Returns the parent tag (for example "Status.Debuff"), or an invalid tag at the root.
    GameplayTag GetParent() const;

    bool operator==(const GameplayTag& other) const { return m_Hash == other.m_Hash && m_Name == other.m_Name; }
    bool operator!=(const GameplayTag& other) const { return !(*this == other); }
    bool operator<(const GameplayTag& other) const { return m_Name < other.m_Name; }

    static std::string NormalizeName(std::string_view rawName);
    static std::uint64_t ComputeHash(std::string_view normalizedName);

private:
    std::string m_Name;
    std::uint64_t m_Hash = 0;
};

// Sorted unique set of hierarchical gameplay tags with fast exact and prefix queries.
class GameplayTagContainer
{
public:
    GameplayTagContainer() = default;
    GameplayTagContainer(std::initializer_list<std::string_view> tags);

    void AddTag(const GameplayTag& tag);
    void AddTag(std::string_view tagName);
    void AppendTags(const GameplayTagContainer& other);
    bool RemoveTag(const GameplayTag& tag);
    bool RemoveTag(std::string_view tagName);
    void RemoveTags(const GameplayTagContainer& other);
    void RemoveMatchingTags(const GameplayTag& ancestorOrExact);
    void Clear();

    bool Empty() const { return m_Tags.empty(); }
    std::size_t Size() const { return m_Tags.size(); }
    const std::vector<GameplayTag>& GetTags() const { return m_Tags; }

    bool HasTagExact(const GameplayTag& tag) const;
    bool HasTagExact(std::string_view tagName) const;

    // True if any stored tag matches `ancestorOrExact` hierarchically.
    bool HasTag(const GameplayTag& ancestorOrExact) const;
    bool HasTag(std::string_view tagName) const;

    // Empty `required` container trivially returns true.
    bool HasAll(const GameplayTagContainer& required) const;
    bool HasAllExact(const GameplayTagContainer& required) const;

    // Empty `query` container returns false.
    bool HasAny(const GameplayTagContainer& query) const;
    bool HasAnyExact(const GameplayTagContainer& query) const;

    bool HasNone(const GameplayTagContainer& blocked) const { return !HasAny(blocked); }
    bool HasNoneExact(const GameplayTagContainer& blocked) const { return !HasAnyExact(blocked); }

    std::string ToJoinedString(std::string_view separator = ", ") const;

private:
    std::vector<GameplayTag> m_Tags;
};

enum class AttributeModifierOp : std::uint8_t
{
    Override,
    Add,
    Multiply
};

const char* AttributeModifierOpLabel(AttributeModifierOp operation);

struct GameplayAttribute
{
    std::string Name;
    float BaseValue = 0.0f;
    float CurrentValue = 0.0f;
    float MinValue = 0.0f;
    float MaxValue = 100.0f;
    bool ClampToBounds = true;

    void Sanitize();
    float ClampValue(float value) const;
};

struct AttributeModifier
{
    std::string AttributeName;
    AttributeModifierOp Operation = AttributeModifierOp::Add;
    float Magnitude = 0.0f;
    // Higher priority wins among active Override modifiers; ties resolve by latest application sequence.
    std::int32_t Priority = 0;
};

struct EvaluatedModifier
{
    AttributeModifier Modifier;
    std::uint64_t Sequence = 0;
};

// Named attribute collection evaluating active modifiers in strict order:
// Override (highest priority, latest tie-break) -> Add (sum) -> Multiply (product) -> Clamp [Min, Max].
class AttributeSet
{
public:
    void DefineAttribute(std::string_view name,
                         float baseValue,
                         float minValue,
                         float maxValue,
                         bool clampToBounds = true);
    void Clear();

    bool HasAttribute(std::string_view name) const;
    GameplayAttribute* FindAttribute(std::string_view name);
    const GameplayAttribute* FindAttribute(std::string_view name) const;
    std::vector<std::string> GetAttributeNames() const;

    float GetBaseValue(std::string_view name, float fallback = 0.0f) const;
    float GetCurrentValue(std::string_view name, float fallback = 0.0f) const;
    bool SetBaseValue(std::string_view name, float value);

    // Mutates BaseValue directly (used by Instant effects and periodic ticks).
    bool ApplyInstantModifier(const AttributeModifier& modifier);

    // Recomputes CurrentValue for every attribute from BaseValue plus active modifiers.
    void RecalculateCurrentValues(const std::vector<EvaluatedModifier>& activeModifiers);

private:
    FlatMap<std::string, GameplayAttribute> m_Attributes;
};

enum class GameplayEffectDurationPolicy : std::uint8_t
{
    Instant,
    Duration,
    Infinite
};

const char* EffectDurationPolicyLabel(GameplayEffectDurationPolicy policy);

enum class EffectStackPolicy : std::uint8_t
{
    RejectAtMax,
    RefreshDuration,
    ReplaceOldest
};

const char* EffectStackPolicyLabel(EffectStackPolicy policy);

struct GameplayEffect
{
    std::string Id;
    std::string DisplayName;
    GameplayEffectDurationPolicy DurationPolicy = GameplayEffectDurationPolicy::Instant;
    float DurationSeconds = 0.0f;
    // When > 0 on Duration or Infinite effects, executes modifiers onto BaseValue every interval.
    float PeriodSeconds = 0.0f;
    bool ExecutePeriodicOnApplication = false;
    std::vector<AttributeModifier> Modifiers;
    GameplayTagContainer GrantedTags;
    GameplayTagContainer RemoveTagsOnApply;
    GameplayTagContainer RequireTags;
    GameplayTagContainer BlockTags;
    std::int32_t MaxStacks = 1;
    EffectStackPolicy StackPolicy = EffectStackPolicy::RefreshDuration;
    bool MultiplyModifiersByStacks = false;
};

struct ActiveGameplayEffect
{
    std::uint64_t Handle = 0;
    GameplayEffect Effect;
    float RemainingSeconds = 0.0f;
    float PeriodElapsedSeconds = 0.0f;
    std::int32_t StackCount = 1;
    std::uint64_t Sequence = 0;
    std::uint32_t PeriodicTicksExecuted = 0;
};

struct AbilitySpec
{
    std::string Id;
    std::string DisplayName;
    GameplayTagContainer AbilityTags;
    GameplayTagContainer ActivationRequiredTags;
    GameplayTagContainer ActivationBlockedTags;
    GameplayTagContainer CancelAbilitiesWithTags;
    GameplayTagContainer CooldownTags;
    std::optional<GameplayEffect> CostEffect;
    std::optional<GameplayEffect> CooldownEffect;
    std::vector<GameplayEffect> OnActivateEffects;
    float ActiveDurationSeconds = 0.0f;
};

struct ActiveAbilityState
{
    std::string AbilityId;
    float RemainingSeconds = 0.0f;
    std::uint64_t Sequence = 0;
};

enum class AbilityEventKind : std::uint8_t
{
    EffectApplied,
    EffectStacked,
    EffectPeriodicTick,
    EffectExpired,
    EffectRemoved,
    AbilityGranted,
    AbilityActivated,
    AbilityBlocked,
    AbilityCancelled,
    AbilityEnded,
    GraphExecuted,
    TagChanged,
    PresetLoaded
};

const char* AbilityEventKindLabel(AbilityEventKind kind);

struct AbilityEvent
{
    std::uint64_t Sequence = 0;
    double TimestampSeconds = 0.0;
    AbilityEventKind Kind = AbilityEventKind::EffectApplied;
    std::string SubjectId;
    std::string Detail;
};

struct AbilityActivationResult
{
    bool Succeeded = false;
    std::string Reason;
    std::uint64_t Sequence = 0;
};

// Runtime component managing attributes, hierarchical tags, effects, abilities, and telemetry.
class AbilitySystemComponent
{
public:
    static constexpr std::size_t kMaxEventLogEntries = 64;

    AttributeSet Attributes;
    GameplayTagContainer OwnedTags;

    GameplayTagContainer GetCombinedTags() const;

    // Applies an effect; returns a non-zero handle for active/applied effects, or 0 if blocked/rejected.
    std::uint64_t ApplyGameplayEffect(const GameplayEffect& effect);
    bool RemoveGameplayEffectByHandle(std::uint64_t handle);
    std::size_t RemoveGameplayEffectsById(std::string_view effectId);
    std::size_t DispelEffectsWithTag(const GameplayTag& ancestorOrExact);

    void GrantAbility(const AbilitySpec& spec);
    bool RevokeAbility(std::string_view abilityId);
    const AbilitySpec* FindAbility(std::string_view abilityId) const;
    const std::vector<AbilitySpec>& GetAbilities() const { return m_Abilities; }

    bool CanActivateAbility(std::string_view abilityId, std::string* outReason = nullptr) const;
    AbilityActivationResult TryActivateAbility(std::string_view abilityId);
    bool CancelAbility(std::string_view abilityId);
    std::size_t CancelAbilitiesWithTags(const GameplayTagContainer& cancelTags);
    bool IsAbilityActive(std::string_view abilityId) const;
    float GetAbilityCooldownRemaining(std::string_view abilityId) const;

    // Advances active abilities, active effects, periodic ticks, expirations, and recalculates attributes.
    void Tick(float deltaSeconds);
    void RecalculateAttributes();
    void ClearAll();

    const std::vector<ActiveGameplayEffect>& GetActiveEffects() const { return m_ActiveEffects; }
    const std::vector<ActiveAbilityState>& GetActiveAbilities() const { return m_ActiveAbilities; }
    const std::vector<AbilityEvent>& GetEventLog() const { return m_EventLog; }
    void ClearEventLog() { m_EventLog.clear(); }
    void RecordEvent(AbilityEventKind kind, std::string subjectId, std::string detail);
    double GetElapsedTime() const { return m_ElapsedTimeSeconds; }
    std::uint64_t GetNextSequence() const { return m_NextSequence; }

private:
    bool CanAffordCost(const AbilitySpec& spec, std::string* outReason) const;
    void ApplyInstantModifiers(const GameplayEffect& effect, std::int32_t stackScale);
    std::uint64_t AllocateHandle();
    std::uint64_t AllocateSequence();
    void AppendEvent(AbilityEventKind kind, std::string subjectId, std::string detail);

    std::vector<ActiveGameplayEffect> m_ActiveEffects;
    std::vector<AbilitySpec> m_Abilities;
    std::vector<ActiveAbilityState> m_ActiveAbilities;
    std::vector<AbilityEvent> m_EventLog;
    double m_ElapsedTimeSeconds = 0.0;
    std::uint64_t m_NextHandle = 1;
    std::uint64_t m_NextSequence = 1;
};

enum class CharacterPreset : std::uint8_t
{
    Vanguard,
    Arcanist,
    Ranger
};

const char* CharacterPresetLabel(CharacterPreset preset);
void LoadCharacterPreset(AbilitySystemComponent& asc, CharacterPreset preset);

} // namespace GameEngine::GameplayAbilities
