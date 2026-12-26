#include "GameplayAbilities.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace GameEngine::GameplayAbilities
{
namespace
{

constexpr float kEpsilon = 1e-5f;
constexpr std::uint32_t kMaxPeriodicTicksPerFrame = 64;

float SanitizeFinite(float value, float fallback = 0.0f)
{
    return std::isfinite(value) ? value : fallback;
}

std::string TrimWhitespace(std::string_view input)
{
    std::size_t start = 0;
    while (start < input.size() && (input[start] == ' ' || input[start] == '\t' || input[start] == '\r' || input[start] == '\n'))
        ++start;
    std::size_t end = input.size();
    while (end > start && (input[end - 1] == ' ' || input[end - 1] == '\t' || input[end - 1] == '\r' || input[end - 1] == '\n'))
        --end;
    return std::string(input.substr(start, end - start));
}

bool MatchesTagPrefix(std::string_view candidate, std::string_view ancestorOrExact)
{
    if (ancestorOrExact.empty() || candidate.empty())
        return false;
    if (candidate == ancestorOrExact)
        return true;
    if (candidate.size() <= ancestorOrExact.size())
        return false;
    return candidate.compare(0, ancestorOrExact.size(), ancestorOrExact) == 0 &&
           candidate[ancestorOrExact.size()] == '.';
}

} // namespace

// --- GameplayTag ---

GameplayTag::GameplayTag(std::string_view rawName)
    : m_Name(NormalizeName(rawName)),
      m_Hash(ComputeHash(m_Name))
{
}

std::string GameplayTag::NormalizeName(std::string_view rawName)
{
    const std::string trimmed = TrimWhitespace(rawName);
    if (trimmed.empty())
        return {};

    std::string normalized;
    normalized.reserve(trimmed.size());
    bool previousWasDot = true; // Strip leading dots.
    for (const char ch : trimmed)
    {
        if (ch == '.')
        {
            if (!previousWasDot)
            {
                normalized.push_back('.');
                previousWasDot = true;
            }
            continue;
        }
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
            continue;
        normalized.push_back(ch);
        previousWasDot = false;
    }
    while (!normalized.empty() && normalized.back() == '.')
        normalized.pop_back();
    return normalized;
}

std::uint64_t GameplayTag::ComputeHash(std::string_view normalizedName)
{
    if (normalizedName.empty())
        return 0;
    constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;
    constexpr std::uint64_t kFnvPrime = 1099511628211ULL;
    std::uint64_t hash = kFnvOffset;
    for (const char ch : normalizedName)
    {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(ch));
        hash *= kFnvPrime;
    }
    return hash;
}

bool GameplayTag::MatchesExact(const GameplayTag& other) const
{
    return IsValid() && other.IsValid() && m_Hash == other.m_Hash && m_Name == other.m_Name;
}

bool GameplayTag::MatchesTag(const GameplayTag& ancestorOrExact) const
{
    if (!IsValid() || !ancestorOrExact.IsValid())
        return false;
    if (MatchesExact(ancestorOrExact))
        return true;
    return MatchesTagPrefix(m_Name, ancestorOrExact.m_Name);
}

GameplayTag GameplayTag::GetParent() const
{
    const std::size_t lastDot = m_Name.rfind('.');
    if (lastDot == std::string::npos || lastDot == 0)
        return {};
    return GameplayTag(std::string_view(m_Name).substr(0, lastDot));
}

// --- GameplayTagContainer ---

GameplayTagContainer::GameplayTagContainer(std::initializer_list<std::string_view> tags)
{
    for (const std::string_view tag : tags)
        AddTag(tag);
}

void GameplayTagContainer::AddTag(const GameplayTag& tag)
{
    if (!tag.IsValid())
        return;
    const auto it = std::lower_bound(m_Tags.begin(), m_Tags.end(), tag);
    if (it != m_Tags.end() && *it == tag)
        return;
    m_Tags.insert(it, tag);
}

void GameplayTagContainer::AddTag(std::string_view tagName)
{
    AddTag(GameplayTag(tagName));
}

void GameplayTagContainer::AppendTags(const GameplayTagContainer& other)
{
    for (const GameplayTag& tag : other.m_Tags)
        AddTag(tag);
}

bool GameplayTagContainer::RemoveTag(const GameplayTag& tag)
{
    if (!tag.IsValid())
        return false;
    const auto it = std::lower_bound(m_Tags.begin(), m_Tags.end(), tag);
    if (it == m_Tags.end() || !(*it == tag))
        return false;
    m_Tags.erase(it);
    return true;
}

bool GameplayTagContainer::RemoveTag(std::string_view tagName)
{
    return RemoveTag(GameplayTag(tagName));
}

void GameplayTagContainer::RemoveTags(const GameplayTagContainer& other)
{
    for (const GameplayTag& tag : other.m_Tags)
        RemoveTag(tag);
}

void GameplayTagContainer::RemoveMatchingTags(const GameplayTag& ancestorOrExact)
{
    if (!ancestorOrExact.IsValid())
        return;
    std::erase_if(m_Tags, [&ancestorOrExact](const GameplayTag& candidate) {
        return candidate.MatchesTag(ancestorOrExact);
    });
}

void GameplayTagContainer::Clear()
{
    m_Tags.clear();
}

bool GameplayTagContainer::HasTagExact(const GameplayTag& tag) const
{
    if (!tag.IsValid())
        return false;
    const auto it = std::lower_bound(m_Tags.begin(), m_Tags.end(), tag);
    return it != m_Tags.end() && *it == tag;
}

bool GameplayTagContainer::HasTagExact(std::string_view tagName) const
{
    return HasTagExact(GameplayTag(tagName));
}

bool GameplayTagContainer::HasTag(const GameplayTag& ancestorOrExact) const
{
    if (!ancestorOrExact.IsValid())
        return false;
    for (const GameplayTag& candidate : m_Tags)
    {
        if (candidate.MatchesTag(ancestorOrExact))
            return true;
    }
    return false;
}

bool GameplayTagContainer::HasTag(std::string_view tagName) const
{
    return HasTag(GameplayTag(tagName));
}

bool GameplayTagContainer::HasAll(const GameplayTagContainer& required) const
{
    for (const GameplayTag& tag : required.m_Tags)
    {
        if (!HasTag(tag))
            return false;
    }
    return true;
}

bool GameplayTagContainer::HasAllExact(const GameplayTagContainer& required) const
{
    for (const GameplayTag& tag : required.m_Tags)
    {
        if (!HasTagExact(tag))
            return false;
    }
    return true;
}

bool GameplayTagContainer::HasAny(const GameplayTagContainer& query) const
{
    for (const GameplayTag& tag : query.m_Tags)
    {
        if (HasTag(tag))
            return true;
    }
    return false;
}

bool GameplayTagContainer::HasAnyExact(const GameplayTagContainer& query) const
{
    for (const GameplayTag& tag : query.m_Tags)
    {
        if (HasTagExact(tag))
            return true;
    }
    return false;
}

std::string GameplayTagContainer::ToJoinedString(std::string_view separator) const
{
    std::string out;
    for (std::size_t i = 0; i < m_Tags.size(); ++i)
    {
        if (i > 0)
            out.append(separator);
        out.append(m_Tags[i].GetName());
    }
    return out;
}

// --- Labels ---

const char* AttributeModifierOpLabel(AttributeModifierOp operation)
{
    switch (operation)
    {
    case AttributeModifierOp::Override: return "Override";
    case AttributeModifierOp::Add: return "Add";
    case AttributeModifierOp::Multiply: return "Multiply";
    }
    return "Add";
}

const char* EffectDurationPolicyLabel(GameplayEffectDurationPolicy policy)
{
    switch (policy)
    {
    case GameplayEffectDurationPolicy::Instant: return "Instant";
    case GameplayEffectDurationPolicy::Duration: return "Duration";
    case GameplayEffectDurationPolicy::Infinite: return "Infinite";
    }
    return "Instant";
}

const char* EffectStackPolicyLabel(EffectStackPolicy policy)
{
    switch (policy)
    {
    case EffectStackPolicy::RejectAtMax: return "Reject At Max";
    case EffectStackPolicy::RefreshDuration: return "Refresh Duration";
    case EffectStackPolicy::ReplaceOldest: return "Replace Oldest";
    }
    return "Refresh Duration";
}

const char* AbilityEventKindLabel(AbilityEventKind kind)
{
    switch (kind)
    {
    case AbilityEventKind::EffectApplied: return "Effect Applied";
    case AbilityEventKind::EffectStacked: return "Effect Stacked";
    case AbilityEventKind::EffectPeriodicTick: return "Periodic Tick";
    case AbilityEventKind::EffectExpired: return "Effect Expired";
    case AbilityEventKind::EffectRemoved: return "Effect Removed";
    case AbilityEventKind::AbilityGranted: return "Ability Granted";
    case AbilityEventKind::AbilityActivated: return "Ability Activated";
    case AbilityEventKind::AbilityBlocked: return "Ability Blocked";
    case AbilityEventKind::AbilityCancelled: return "Ability Cancelled";
    case AbilityEventKind::AbilityEnded: return "Ability Ended";
    case AbilityEventKind::GraphExecuted: return "Graph Executed";
    case AbilityEventKind::TagChanged: return "Tag Changed";
    case AbilityEventKind::PresetLoaded: return "Preset Loaded";
    }
    return "Event";
}

const char* CharacterPresetLabel(CharacterPreset preset)
{
    switch (preset)
    {
    case CharacterPreset::Vanguard: return "Vanguard";
    case CharacterPreset::Arcanist: return "Arcanist";
    case CharacterPreset::Ranger: return "Ranger";
    }
    return "Vanguard";
}

// --- GameplayAttribute ---

void GameplayAttribute::Sanitize()
{
    MinValue = SanitizeFinite(MinValue, 0.0f);
    MaxValue = SanitizeFinite(MaxValue, MinValue);
    if (MinValue > MaxValue)
        std::swap(MinValue, MaxValue);
    BaseValue = ClampValue(SanitizeFinite(BaseValue, MinValue));
    CurrentValue = ClampValue(SanitizeFinite(CurrentValue, BaseValue));
}

float GameplayAttribute::ClampValue(float value) const
{
    const float safe = SanitizeFinite(value, BaseValue);
    if (!ClampToBounds)
        return safe;
    return std::clamp(safe, MinValue, MaxValue);
}

// --- AttributeSet ---

void AttributeSet::DefineAttribute(std::string_view name,
                                   float baseValue,
                                   float minValue,
                                   float maxValue,
                                   bool clampToBounds)
{
    std::string key(name);
    GameplayAttribute attr;
    attr.Name = key;
    attr.MinValue = minValue;
    attr.MaxValue = maxValue;
    attr.ClampToBounds = clampToBounds;
    attr.BaseValue = baseValue;
    attr.CurrentValue = baseValue;
    attr.Sanitize();
    m_Attributes.InsertOrAssign(key, std::move(attr));
}

void AttributeSet::Clear()
{
    m_Attributes.Clear();
}

bool AttributeSet::HasAttribute(std::string_view name) const
{
    return FindAttribute(name) != nullptr;
}

GameplayAttribute* AttributeSet::FindAttribute(std::string_view name)
{
    return m_Attributes.Find(std::string(name));
}

const GameplayAttribute* AttributeSet::FindAttribute(std::string_view name) const
{
    return m_Attributes.Find(std::string(name));
}

std::vector<std::string> AttributeSet::GetAttributeNames() const
{
    std::vector<std::string> names;
    names.reserve(m_Attributes.Size());
    m_Attributes.ForEach([&names](const std::string& key, const GameplayAttribute&) {
        names.push_back(key);
    });
    return names;
}

float AttributeSet::GetBaseValue(std::string_view name, float fallback) const
{
    const GameplayAttribute* attr = FindAttribute(name);
    return attr ? attr->BaseValue : fallback;
}

float AttributeSet::GetCurrentValue(std::string_view name, float fallback) const
{
    const GameplayAttribute* attr = FindAttribute(name);
    return attr ? attr->CurrentValue : fallback;
}

bool AttributeSet::SetBaseValue(std::string_view name, float value)
{
    GameplayAttribute* attr = FindAttribute(name);
    if (!attr)
        return false;
    attr->BaseValue = attr->ClampValue(value);
    attr->CurrentValue = attr->ClampValue(attr->CurrentValue);
    return true;
}

bool AttributeSet::ApplyInstantModifier(const AttributeModifier& modifier)
{
    GameplayAttribute* attr = FindAttribute(modifier.AttributeName);
    if (!attr)
        return false;

    const float mag = SanitizeFinite(modifier.Magnitude, 0.0f);
    switch (modifier.Operation)
    {
    case AttributeModifierOp::Override:
        attr->BaseValue = attr->ClampValue(mag);
        break;
    case AttributeModifierOp::Add:
        attr->BaseValue = attr->ClampValue(attr->BaseValue + mag);
        break;
    case AttributeModifierOp::Multiply:
        attr->BaseValue = attr->ClampValue(attr->BaseValue * mag);
        break;
    }
    return true;
}

void AttributeSet::RecalculateCurrentValues(const std::vector<EvaluatedModifier>& activeModifiers)
{
    struct Accumulator
    {
        bool HasOverride = false;
        std::int32_t OverridePriority = std::numeric_limits<std::int32_t>::min();
        std::uint64_t OverrideSequence = 0;
        float OverrideValue = 0.0f;
        float AddSum = 0.0f;
        float MultiplyProduct = 1.0f;
    };

    std::unordered_map<std::string, Accumulator> accumulators;
    for (const EvaluatedModifier& entry : activeModifiers)
    {
        const AttributeModifier& mod = entry.Modifier;
        if (!HasAttribute(mod.AttributeName))
            continue;
        Accumulator& acc = accumulators[mod.AttributeName];
        const float mag = SanitizeFinite(mod.Magnitude, mod.Operation == AttributeModifierOp::Multiply ? 1.0f : 0.0f);
        switch (mod.Operation)
        {
        case AttributeModifierOp::Override:
            if (!acc.HasOverride ||
                mod.Priority > acc.OverridePriority ||
                (mod.Priority == acc.OverridePriority && entry.Sequence >= acc.OverrideSequence))
            {
                acc.HasOverride = true;
                acc.OverridePriority = mod.Priority;
                acc.OverrideSequence = entry.Sequence;
                acc.OverrideValue = mag;
            }
            break;
        case AttributeModifierOp::Add:
            acc.AddSum += mag;
            break;
        case AttributeModifierOp::Multiply:
            acc.MultiplyProduct *= mag;
            break;
        }
    }

    for (auto& [name, attr] : m_Attributes)
    {
        float value = attr.BaseValue;
        const auto it = accumulators.find(name);
        if (it != accumulators.end())
        {
            const Accumulator& acc = it->second;
            if (acc.HasOverride)
                value = acc.OverrideValue;
            value += acc.AddSum;
            value *= acc.MultiplyProduct;
        }
        attr.CurrentValue = attr.ClampValue(value);
    }
}

// --- AbilitySystemComponent ---

GameplayTagContainer AbilitySystemComponent::GetCombinedTags() const
{
    GameplayTagContainer combined = OwnedTags;
    for (const ActiveGameplayEffect& active : m_ActiveEffects)
        combined.AppendTags(active.Effect.GrantedTags);
    return combined;
}

std::uint64_t AbilitySystemComponent::AllocateHandle()
{
    return m_NextHandle++;
}

std::uint64_t AbilitySystemComponent::AllocateSequence()
{
    return m_NextSequence++;
}

void AbilitySystemComponent::AppendEvent(AbilityEventKind kind, std::string subjectId, std::string detail)
{
    AbilityEvent evt;
    evt.Sequence = AllocateSequence();
    evt.TimestampSeconds = m_ElapsedTimeSeconds;
    evt.Kind = kind;
    evt.SubjectId = std::move(subjectId);
    evt.Detail = std::move(detail);
    m_EventLog.push_back(std::move(evt));
    if (m_EventLog.size() > kMaxEventLogEntries)
        m_EventLog.erase(m_EventLog.begin());
}

void AbilitySystemComponent::RecordEvent(AbilityEventKind kind, std::string subjectId, std::string detail)
{
    AppendEvent(kind, std::move(subjectId), std::move(detail));
}

void AbilitySystemComponent::ApplyInstantModifiers(const GameplayEffect& effect, std::int32_t stackScale)
{
    const float scale = static_cast<float>(std::max(1, stackScale));
    for (const AttributeModifier& rawMod : effect.Modifiers)
    {
        AttributeModifier mod = rawMod;
        if (effect.MultiplyModifiersByStacks && mod.Operation == AttributeModifierOp::Add)
            mod.Magnitude *= scale;
        else if (effect.MultiplyModifiersByStacks && mod.Operation == AttributeModifierOp::Multiply && scale > 1.0f)
            mod.Magnitude = std::pow(SanitizeFinite(mod.Magnitude, 1.0f), scale);
        Attributes.ApplyInstantModifier(mod);
    }
}

std::uint64_t AbilitySystemComponent::ApplyGameplayEffect(const GameplayEffect& effect)
{
    const GameplayTagContainer combined = GetCombinedTags();
    if (!combined.HasAll(effect.RequireTags) || !combined.HasNone(effect.BlockTags))
    {
        AppendEvent(AbilityEventKind::AbilityBlocked, effect.Id, "Effect blocked by tag requirements");
        return 0;
    }

    if (!effect.RemoveTagsOnApply.Empty())
    {
        for (const GameplayTag& removeTag : effect.RemoveTagsOnApply.GetTags())
        {
            OwnedTags.RemoveMatchingTags(removeTag);
            DispelEffectsWithTag(removeTag);
        }
    }

    if (effect.DurationPolicy == GameplayEffectDurationPolicy::Instant)
    {
        ApplyInstantModifiers(effect, 1);
        RecalculateAttributes();
        const std::uint64_t handle = AllocateHandle();
        AppendEvent(AbilityEventKind::EffectApplied, effect.Id, "Instant effect applied");
        return handle;
    }

    const std::int32_t maxStacks = std::max(1, effect.MaxStacks);
    const float safeDuration = effect.DurationPolicy == GameplayEffectDurationPolicy::Duration
        ? std::max(0.0f, SanitizeFinite(effect.DurationSeconds, 0.0f))
        : 0.0f;

    if (!effect.Id.empty())
    {
        const auto existingIt = std::find_if(m_ActiveEffects.begin(), m_ActiveEffects.end(),
                                             [&effect](const ActiveGameplayEffect& active) {
                                                 return active.Effect.Id == effect.Id;
                                             });
        if (existingIt != m_ActiveEffects.end())
        {
            if (existingIt->StackCount >= maxStacks)
            {
                if (effect.StackPolicy == EffectStackPolicy::RejectAtMax)
                {
                    AppendEvent(AbilityEventKind::AbilityBlocked, effect.Id, "Max stack limit reached");
                    return 0;
                }
                if (effect.StackPolicy == EffectStackPolicy::RefreshDuration)
                {
                    existingIt->RemainingSeconds = safeDuration;
                    existingIt->Sequence = AllocateSequence();
                    AppendEvent(AbilityEventKind::EffectStacked, effect.Id,
                                "Duration refreshed at max stack " + std::to_string(existingIt->StackCount));
                    RecalculateAttributes();
                    return existingIt->Handle;
                }
                // ReplaceOldest: replace effect payload, reset duration, keep stack capped.
                existingIt->Effect = effect;
                existingIt->RemainingSeconds = safeDuration;
                existingIt->PeriodElapsedSeconds = 0.0f;
                existingIt->Sequence = AllocateSequence();
                AppendEvent(AbilityEventKind::EffectStacked, effect.Id,
                            "Replaced oldest stack at " + std::to_string(existingIt->StackCount));
                RecalculateAttributes();
                return existingIt->Handle;
            }

            existingIt->StackCount += 1;
            existingIt->RemainingSeconds = safeDuration;
            existingIt->Sequence = AllocateSequence();
            if (effect.PeriodSeconds > kEpsilon && effect.ExecutePeriodicOnApplication)
            {
                ApplyInstantModifiers(existingIt->Effect, existingIt->StackCount);
                existingIt->PeriodicTicksExecuted += 1;
            }
            AppendEvent(AbilityEventKind::EffectStacked, effect.Id,
                        "Stacked to " + std::to_string(existingIt->StackCount) + "/" + std::to_string(maxStacks));
            RecalculateAttributes();
            return existingIt->Handle;
        }
    }

    ActiveGameplayEffect active;
    active.Handle = AllocateHandle();
    active.Effect = effect;
    active.Effect.MaxStacks = maxStacks;
    active.RemainingSeconds = safeDuration;
    active.PeriodElapsedSeconds = 0.0f;
    active.StackCount = 1;
    active.Sequence = AllocateSequence();

    if (active.Effect.PeriodSeconds > kEpsilon && active.Effect.ExecutePeriodicOnApplication)
    {
        ApplyInstantModifiers(active.Effect, active.StackCount);
        active.PeriodicTicksExecuted += 1;
        AppendEvent(AbilityEventKind::EffectPeriodicTick, active.Effect.Id, "Initial periodic tick");
    }

    m_ActiveEffects.push_back(std::move(active));
    const std::uint64_t handle = m_ActiveEffects.back().Handle;
    AppendEvent(AbilityEventKind::EffectApplied, effect.Id, EffectDurationPolicyLabel(effect.DurationPolicy));
    RecalculateAttributes();
    return handle;
}

bool AbilitySystemComponent::RemoveGameplayEffectByHandle(std::uint64_t handle)
{
    const auto it = std::find_if(m_ActiveEffects.begin(), m_ActiveEffects.end(),
                                 [handle](const ActiveGameplayEffect& active) {
                                     return active.Handle == handle;
                                 });
    if (it == m_ActiveEffects.end())
        return false;
    const std::string removedId = it->Effect.Id;
    m_ActiveEffects.erase(it);
    RecalculateAttributes();
    AppendEvent(AbilityEventKind::EffectRemoved, removedId, "Removed by handle");
    return true;
}

std::size_t AbilitySystemComponent::RemoveGameplayEffectsById(std::string_view effectId)
{
    const std::size_t removed = std::erase_if(m_ActiveEffects, [effectId](const ActiveGameplayEffect& active) {
        return active.Effect.Id == effectId;
    });
    if (removed > 0)
    {
        RecalculateAttributes();
        AppendEvent(AbilityEventKind::EffectRemoved, std::string(effectId),
                    "Removed " + std::to_string(removed) + " instance(s)");
    }
    return removed;
}

std::size_t AbilitySystemComponent::DispelEffectsWithTag(const GameplayTag& ancestorOrExact)
{
    if (!ancestorOrExact.IsValid())
        return 0;
    const std::size_t removed = std::erase_if(m_ActiveEffects, [&ancestorOrExact](const ActiveGameplayEffect& active) {
        return active.Effect.GrantedTags.HasTag(ancestorOrExact);
    });
    if (removed > 0)
    {
        RecalculateAttributes();
        AppendEvent(AbilityEventKind::EffectRemoved, ancestorOrExact.GetName(),
                    "Dispelled " + std::to_string(removed) + " effect(s)");
    }
    return removed;
}

void AbilitySystemComponent::GrantAbility(const AbilitySpec& spec)
{
    const auto it = std::find_if(m_Abilities.begin(), m_Abilities.end(),
                                 [&spec](const AbilitySpec& existing) {
                                     return existing.Id == spec.Id;
                                 });
    if (it != m_Abilities.end())
        *it = spec;
    else
        m_Abilities.push_back(spec);
    AppendEvent(AbilityEventKind::AbilityGranted, spec.Id, spec.DisplayName);
}

bool AbilitySystemComponent::RevokeAbility(std::string_view abilityId)
{
    CancelAbility(abilityId);
    const std::size_t removed = std::erase_if(m_Abilities, [abilityId](const AbilitySpec& spec) {
        return spec.Id == abilityId;
    });
    return removed > 0;
}

const AbilitySpec* AbilitySystemComponent::FindAbility(std::string_view abilityId) const
{
    const auto it = std::find_if(m_Abilities.begin(), m_Abilities.end(),
                                 [abilityId](const AbilitySpec& spec) {
                                     return spec.Id == abilityId;
                                 });
    return it != m_Abilities.end() ? &(*it) : nullptr;
}

bool AbilitySystemComponent::CanAffordCost(const AbilitySpec& spec, std::string* outReason) const
{
    if (!spec.CostEffect.has_value())
        return true;

    for (const AttributeModifier& mod : spec.CostEffect->Modifiers)
    {
        if (mod.Operation != AttributeModifierOp::Add || mod.Magnitude >= 0.0f)
            continue;
        const GameplayAttribute* attr = Attributes.FindAttribute(mod.AttributeName);
        if (!attr)
            continue;
        const float costAmount = -mod.Magnitude;
        if (attr->CurrentValue + kEpsilon < costAmount)
        {
            if (outReason)
                *outReason = "Insufficient " + mod.AttributeName;
            return false;
        }
    }
    return true;
}

float AbilitySystemComponent::GetAbilityCooldownRemaining(std::string_view abilityId) const
{
    const AbilitySpec* spec = FindAbility(abilityId);
    if (!spec)
        return 0.0f;

    float maxRemaining = 0.0f;
    for (const ActiveGameplayEffect& active : m_ActiveEffects)
    {
        if (active.Effect.DurationPolicy != GameplayEffectDurationPolicy::Duration)
            continue;
        const bool matchesCooldownTag = !spec->CooldownTags.Empty() &&
                                        active.Effect.GrantedTags.HasAny(spec->CooldownTags);
        const bool matchesCooldownEffect = spec->CooldownEffect.has_value() &&
                                           !spec->CooldownEffect->Id.empty() &&
                                           active.Effect.Id == spec->CooldownEffect->Id;
        if (matchesCooldownTag || matchesCooldownEffect)
            maxRemaining = std::max(maxRemaining, active.RemainingSeconds);
    }
    return maxRemaining;
}

bool AbilitySystemComponent::CanActivateAbility(std::string_view abilityId, std::string* outReason) const
{
    const AbilitySpec* spec = FindAbility(abilityId);
    if (!spec)
    {
        if (outReason)
            *outReason = "Ability not granted";
        return false;
    }

    const GameplayTagContainer combined = GetCombinedTags();
    if (!combined.HasAll(spec->ActivationRequiredTags))
    {
        if (outReason)
            *outReason = "Missing required tag";
        return false;
    }
    if (!combined.HasNone(spec->ActivationBlockedTags))
    {
        if (outReason)
            *outReason = "Blocked by active tag";
        return false;
    }
    if (GetAbilityCooldownRemaining(abilityId) > kEpsilon)
    {
        if (outReason)
            *outReason = "On cooldown";
        return false;
    }
    if (!CanAffordCost(*spec, outReason))
        return false;

    return true;
}

AbilityActivationResult AbilitySystemComponent::TryActivateAbility(std::string_view abilityId)
{
    AbilityActivationResult result;
    std::string reason;
    if (!CanActivateAbility(abilityId, &reason))
    {
        result.Succeeded = false;
        result.Reason = reason;
        AppendEvent(AbilityEventKind::AbilityBlocked, std::string(abilityId), reason);
        return result;
    }

    const AbilitySpec* specPtr = FindAbility(abilityId);
    if (!specPtr)
    {
        result.Reason = "Ability not found";
        return result;
    }
    const AbilitySpec spec = *specPtr; // Copy so callbacks/modifications cannot invalidate.

    if (!spec.CancelAbilitiesWithTags.Empty())
        CancelAbilitiesWithTags(spec.CancelAbilitiesWithTags);

    if (spec.CostEffect.has_value())
        ApplyGameplayEffect(*spec.CostEffect);

    if (spec.CooldownEffect.has_value())
        ApplyGameplayEffect(*spec.CooldownEffect);

    for (const GameplayEffect& effect : spec.OnActivateEffects)
        ApplyGameplayEffect(effect);

    if (spec.ActiveDurationSeconds > kEpsilon)
    {
        ActiveAbilityState state;
        state.AbilityId = spec.Id;
        state.RemainingSeconds = spec.ActiveDurationSeconds;
        state.Sequence = AllocateSequence();
        m_ActiveAbilities.push_back(std::move(state));
    }

    result.Succeeded = true;
    result.Reason = "Activated";
    result.Sequence = AllocateSequence();
    AppendEvent(AbilityEventKind::AbilityActivated, spec.Id, spec.DisplayName);
    return result;
}

bool AbilitySystemComponent::CancelAbility(std::string_view abilityId)
{
    const std::size_t removed = std::erase_if(m_ActiveAbilities, [abilityId](const ActiveAbilityState& state) {
        return state.AbilityId == abilityId;
    });
    if (removed > 0)
    {
        AppendEvent(AbilityEventKind::AbilityCancelled, std::string(abilityId), "Cancelled");
        return true;
    }
    return false;
}

std::size_t AbilitySystemComponent::CancelAbilitiesWithTags(const GameplayTagContainer& cancelTags)
{
    if (cancelTags.Empty())
        return 0;
    std::vector<std::string> cancelledIds;
    for (const ActiveAbilityState& state : m_ActiveAbilities)
    {
        const AbilitySpec* spec = FindAbility(state.AbilityId);
        if (spec && spec->AbilityTags.HasAny(cancelTags))
            cancelledIds.push_back(state.AbilityId);
    }
    for (const std::string& id : cancelledIds)
        CancelAbility(id);
    return cancelledIds.size();
}

bool AbilitySystemComponent::IsAbilityActive(std::string_view abilityId) const
{
    return std::any_of(m_ActiveAbilities.begin(), m_ActiveAbilities.end(),
                       [abilityId](const ActiveAbilityState& state) {
                           return state.AbilityId == abilityId;
                       });
}

void AbilitySystemComponent::RecalculateAttributes()
{
    std::vector<EvaluatedModifier> evaluated;
    for (const ActiveGameplayEffect& active : m_ActiveEffects)
    {
        // Periodic effects mutate BaseValue on each tick rather than continuously modifying CurrentValue.
        if (active.Effect.PeriodSeconds > kEpsilon)
            continue;
        const float scale = static_cast<float>(std::max(1, active.StackCount));
        for (const AttributeModifier& rawMod : active.Effect.Modifiers)
        {
            AttributeModifier mod = rawMod;
            if (active.Effect.MultiplyModifiersByStacks && mod.Operation == AttributeModifierOp::Add)
                mod.Magnitude *= scale;
            else if (active.Effect.MultiplyModifiersByStacks && mod.Operation == AttributeModifierOp::Multiply && scale > 1.0f)
                mod.Magnitude = std::pow(SanitizeFinite(mod.Magnitude, 1.0f), scale);
            evaluated.push_back({mod, active.Sequence});
        }
    }
    Attributes.RecalculateCurrentValues(evaluated);
}

void AbilitySystemComponent::Tick(float deltaSeconds)
{
    const float dt = std::max(0.0f, SanitizeFinite(deltaSeconds, 0.0f));
    if (dt <= 0.0f)
        return;

    m_ElapsedTimeSeconds += static_cast<double>(dt);

    // Advance active abilities.
    std::erase_if(m_ActiveAbilities, [this, dt](ActiveAbilityState& state) {
        state.RemainingSeconds -= dt;
        if (state.RemainingSeconds <= kEpsilon)
        {
            AppendEvent(AbilityEventKind::AbilityEnded, state.AbilityId, "Completed");
            return true;
        }
        return false;
    });

    // Advance active effects and execute periodic ticks.
    bool effectsChanged = false;
    std::vector<std::string> expiredIds;
    std::erase_if(m_ActiveEffects, [this, dt, &effectsChanged, &expiredIds](ActiveGameplayEffect& active) {
        const bool isDuration = active.Effect.DurationPolicy == GameplayEffectDurationPolicy::Duration;
        const float effectiveDt = isDuration ? std::min(dt, std::max(0.0f, active.RemainingSeconds)) : dt;

        if (active.Effect.PeriodSeconds > kEpsilon)
        {
            active.PeriodElapsedSeconds += effectiveDt;
            std::uint32_t ticksThisFrame = 0;
            while (active.PeriodElapsedSeconds + kEpsilon >= active.Effect.PeriodSeconds &&
                   ticksThisFrame < kMaxPeriodicTicksPerFrame)
            {
                active.PeriodElapsedSeconds -= active.Effect.PeriodSeconds;
                ApplyInstantModifiers(active.Effect, active.StackCount);
                active.PeriodicTicksExecuted += 1;
                ticksThisFrame += 1;
                effectsChanged = true;
                AppendEvent(AbilityEventKind::EffectPeriodicTick, active.Effect.Id,
                            "Tick #" + std::to_string(active.PeriodicTicksExecuted));
            }
        }

        if (isDuration)
        {
            active.RemainingSeconds -= dt;
            if (active.RemainingSeconds <= kEpsilon)
            {
                expiredIds.push_back(active.Effect.Id);
                effectsChanged = true;
                return true;
            }
        }
        return false;
    });

    for (const std::string& id : expiredIds)
        AppendEvent(AbilityEventKind::EffectExpired, id, "Expired");

    if (effectsChanged)
        RecalculateAttributes();
}

void AbilitySystemComponent::ClearAll()
{
    Attributes.Clear();
    OwnedTags.Clear();
    m_ActiveEffects.clear();
    m_Abilities.clear();
    m_ActiveAbilities.clear();
    m_EventLog.clear();
    m_ElapsedTimeSeconds = 0.0;
    m_NextHandle = 1;
    m_NextSequence = 1;
}

// --- Character Presets ---

void LoadCharacterPreset(AbilitySystemComponent& asc, CharacterPreset preset)
{
    asc.ClearAll();

    float health = 100.0f;
    float mana = 100.0f;
    float stamina = 100.0f;
    float armor = 20.0f;
    float fireballPower = 24.0f;

    switch (preset)
    {
    case CharacterPreset::Vanguard:
        health = 160.0f;
        mana = 60.0f;
        stamina = 120.0f;
        armor = 40.0f;
        fireballPower = 18.0f;
        asc.OwnedTags.AddTag("Role.Vanguard");
        break;
    case CharacterPreset::Arcanist:
        health = 90.0f;
        mana = 180.0f;
        stamina = 80.0f;
        armor = 12.0f;
        fireballPower = 38.0f;
        asc.OwnedTags.AddTag("Role.Arcanist");
        break;
    case CharacterPreset::Ranger:
        health = 120.0f;
        mana = 90.0f;
        stamina = 160.0f;
        armor = 22.0f;
        fireballPower = 26.0f;
        asc.OwnedTags.AddTag("Role.Ranger");
        break;
    }

    asc.Attributes.DefineAttribute("Health", health, 0.0f, health);
    asc.Attributes.DefineAttribute("Mana", mana, 0.0f, mana);
    asc.Attributes.DefineAttribute("Stamina", stamina, 0.0f, stamina);
    asc.Attributes.DefineAttribute("Armor", armor, 0.0f, 150.0f);
    asc.OwnedTags.AddTag("State.Alive");

    // Passive resource regeneration (Infinite + Periodic).
    GameplayEffect regen;
    regen.Id = "effect.mana_regen";
    regen.DisplayName = "Ambient Mana Regen";
    regen.DurationPolicy = GameplayEffectDurationPolicy::Infinite;
    regen.PeriodSeconds = 1.0f;
    regen.Modifiers.push_back({"Mana", AttributeModifierOp::Add, 6.0f, 0});
    regen.Modifiers.push_back({"Stamina", AttributeModifierOp::Add, 10.0f, 0});
    asc.ApplyGameplayEffect(regen);

    // Fireball: mana cost, short cooldown, applies burn DoT (stackable).
    AbilitySpec fireball;
    fireball.Id = "ability.fireball";
    fireball.DisplayName = "Fireball";
    fireball.AbilityTags.AddTag("Ability.Combat.Fireball");
    fireball.ActivationBlockedTags.AddTag("Status.Debuff.Stun");
    fireball.CooldownTags.AddTag("Cooldown.Fireball");
    fireball.CostEffect = GameplayEffect{
        "cost.fireball", "Fireball Cost", GameplayEffectDurationPolicy::Instant,
        0.0f, 0.0f, false, {{"Mana", AttributeModifierOp::Add, -25.0f, 0}}, {}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false};
    fireball.CooldownEffect = GameplayEffect{
        "cd.fireball", "Fireball Cooldown", GameplayEffectDurationPolicy::Duration,
        2.5f, 0.0f, false, {}, {"Cooldown.Fireball"}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false};
    fireball.OnActivateEffects.push_back(GameplayEffect{
        "effect.burn", "Scorch Burn", GameplayEffectDurationPolicy::Duration,
        4.0f, 1.0f, true, {{"Health", AttributeModifierOp::Add, -fireballPower * 0.2f, 0}},
        {"Status.Debuff.Burn"}, {}, {}, {}, 3, EffectStackPolicy::RefreshDuration, true});
    asc.GrantAbility(fireball);

    // Heal: restores health over instant + regen tick.
    AbilitySpec heal;
    heal.Id = "ability.heal";
    heal.DisplayName = "Heal";
    heal.AbilityTags.AddTag("Ability.Support.Heal");
    heal.ActivationBlockedTags.AddTag("Status.Debuff.Stun");
    heal.CooldownTags.AddTag("Cooldown.Heal");
    heal.CostEffect = GameplayEffect{
        "cost.heal", "Heal Cost", GameplayEffectDurationPolicy::Instant,
        0.0f, 0.0f, false, {{"Mana", AttributeModifierOp::Add, -20.0f, 0}}, {}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false};
    heal.CooldownEffect = GameplayEffect{
        "cd.heal", "Heal Cooldown", GameplayEffectDurationPolicy::Duration,
        4.0f, 0.0f, false, {}, {"Cooldown.Heal"}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false};
    heal.OnActivateEffects.push_back(GameplayEffect{
        "effect.heal_instant", "Instant Mend", GameplayEffectDurationPolicy::Instant,
        0.0f, 0.0f, false, {{"Health", AttributeModifierOp::Add, 30.0f, 0}},
        {}, {"Status.Debuff.Burn"}, {}, {}, 1, EffectStackPolicy::RefreshDuration, false});
    asc.GrantAbility(heal);

    // Shield: grants temporary armor boost and cancels active channel abilities.
    AbilitySpec shield;
    shield.Id = "ability.shield";
    shield.DisplayName = "Shield";
    shield.AbilityTags.AddTag("Ability.Defense.Shield");
    shield.ActivationBlockedTags.AddTag("Status.Debuff.Stun");
    shield.CooldownTags.AddTag("Cooldown.Shield");
    shield.CostEffect = GameplayEffect{
        "cost.shield", "Shield Cost", GameplayEffectDurationPolicy::Instant,
        0.0f, 0.0f, false, {{"Stamina", AttributeModifierOp::Add, -20.0f, 0}}, {}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false};
    shield.CooldownEffect = GameplayEffect{
        "cd.shield", "Shield Cooldown", GameplayEffectDurationPolicy::Duration,
        5.0f, 0.0f, false, {}, {"Cooldown.Shield"}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false};
    shield.OnActivateEffects.push_back(GameplayEffect{
        "effect.aegis", "Aegis Ward", GameplayEffectDurationPolicy::Duration,
        6.0f, 0.0f, false,
        {{"Armor", AttributeModifierOp::Add, 30.0f, 0}, {"Armor", AttributeModifierOp::Multiply, 1.25f, 0}},
        {"Status.Buff.Shielded"}, {}, {}, {}, 1, EffectStackPolicy::RefreshDuration, false});
    asc.GrantAbility(shield);

    // Dash: short active mobility state consuming stamina.
    AbilitySpec dash;
    dash.Id = "ability.dash";
    dash.DisplayName = "Dash";
    dash.AbilityTags.AddTag("Ability.Movement.Dash");
    dash.ActivationBlockedTags.AddTag("Status.Debuff.Root");
    dash.CancelAbilitiesWithTags.AddTag("Ability.Combat.Fireball");
    dash.CooldownTags.AddTag("Cooldown.Dash");
    dash.ActiveDurationSeconds = 0.5f;
    dash.CostEffect = GameplayEffect{
        "cost.dash", "Dash Cost", GameplayEffectDurationPolicy::Instant,
        0.0f, 0.0f, false, {{"Stamina", AttributeModifierOp::Add, -25.0f, 0}}, {}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false};
    dash.CooldownEffect = GameplayEffect{
        "cd.dash", "Dash Cooldown", GameplayEffectDurationPolicy::Duration,
        1.5f, 0.0f, false, {}, {"Cooldown.Dash"}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false};
    dash.OnActivateEffects.push_back(GameplayEffect{
        "effect.dash_haste", "Dash Momentum", GameplayEffectDurationPolicy::Duration,
        0.5f, 0.0f, false, {}, {"Status.Buff.Dashing"}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false});
    asc.GrantAbility(dash);

    asc.RecalculateAttributes();
    asc.RecordEvent(AbilityEventKind::PresetLoaded, CharacterPresetLabel(preset),
                    "Loaded preset with 4 abilities and ambient regen");
}

} // namespace GameEngine::GameplayAbilities
