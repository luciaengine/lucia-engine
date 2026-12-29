#include "GameplayAbilitiesSystem.h"

#include "AbilityGraph.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "GameplayAbilitiesComponent.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

namespace GameEngine::GameplayAbilities
{
namespace
{

struct EntityKey
{
    std::uint64_t WorldId = 0;
    std::uint64_t EntityBits = 0;

    bool operator==(const EntityKey& other) const = default;
};

struct EntityKeyHash
{
    std::size_t operator()(const EntityKey& k) const noexcept
    {
        std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, k.WorldId);
        h = Hashing::HashCombine(h, k.EntityBits);
        return static_cast<std::size_t>(h);
    }
};

struct EntityRuntimeState
{
    AbilitySystemComponent Asc;
    bool Initialized = false;
};

struct RuntimeStore
{
    std::mutex Mutex;
    std::unordered_map<EntityKey, EntityRuntimeState, EntityKeyHash> Entities;
};

RuntimeStore& GetStore()
{
    static RuntimeStore s_Store;
    return s_Store;
}

CharacterPreset ToCharacterPreset(Components::GameplayAbilitiesPreset preset)
{
    switch (preset)
    {
    case Components::GameplayAbilitiesPreset::Vanguard: return CharacterPreset::Vanguard;
    case Components::GameplayAbilitiesPreset::Arcanist: return CharacterPreset::Arcanist;
    case Components::GameplayAbilitiesPreset::Ranger: return CharacterPreset::Ranger;
    }
    return CharacterPreset::Arcanist;
}

FloatToIntMode ToFloatToIntMode(Components::GameplayAbilitiesFloatToIntMode mode)
{
    switch (mode)
    {
    case Components::GameplayAbilitiesFloatToIntMode::Truncate: return FloatToIntMode::Truncate;
    case Components::GameplayAbilitiesFloatToIntMode::Round: return FloatToIntMode::Round;
    }
    return FloatToIntMode::Truncate;
}

std::string_view ReadFixedString(const char* src, std::size_t maxLen)
{
    const void* nul = std::memchr(src, '\0', maxLen);
    return std::string_view(src, nul ? static_cast<std::size_t>(static_cast<const char*>(nul) - src) : maxLen);
}

void ApplyCommaSeparatedTags(GameplayTagContainer& tags, std::string_view raw)
{
    std::size_t start = 0;
    while (start < raw.size())
    {
        const std::size_t comma = raw.find(',', start);
        const std::string_view token = (comma == std::string_view::npos)
            ? raw.substr(start)
            : raw.substr(start, comma - start);
        tags.AddTag(token);
        if (comma == std::string_view::npos)
            break;
        start = comma + 1;
    }
}

void InitializeFromComponent(EntityRuntimeState& state, const Components::GameplayAbilities& comp)
{
    LoadCharacterPreset(state.Asc, ToCharacterPreset(comp.Preset));

    if (std::isfinite(comp.MaxHealthOverride) && comp.MaxHealthOverride > 0.0f)
        state.Asc.Attributes.DefineAttribute("Health", comp.MaxHealthOverride, 0.0f, comp.MaxHealthOverride);
    if (std::isfinite(comp.MaxManaOverride) && comp.MaxManaOverride > 0.0f)
        state.Asc.Attributes.DefineAttribute("Mana", comp.MaxManaOverride, 0.0f, comp.MaxManaOverride);
    if (std::isfinite(comp.MaxStaminaOverride) && comp.MaxStaminaOverride > 0.0f)
        state.Asc.Attributes.DefineAttribute("Stamina", comp.MaxStaminaOverride, 0.0f, comp.MaxStaminaOverride);
    if (std::isfinite(comp.BaseArmorOverride) && comp.BaseArmorOverride > 0.0f)
    {
        const float maxArmor = std::max(150.0f, comp.BaseArmorOverride);
        state.Asc.Attributes.DefineAttribute("Armor", comp.BaseArmorOverride, 0.0f, maxArmor);
    }

    ApplyCommaSeparatedTags(state.Asc.OwnedTags, ReadFixedString(comp.InitialTags, sizeof(comp.InitialTags)));
    state.Asc.RecalculateAttributes();

    if (comp.AutoExecuteSampleGraph)
    {
        AbilityGraphAsset graph = BuildSampleFireballAbilityGraph();
        graph.FloatConversionMode = ToFloatToIntMode(comp.GraphFloatConversionMode);
        const CompiledAbilityGraph compiled = CompileAbilityGraph(graph);
        if (compiled.Success)
        {
            AbilityGraphVm vm;
            vm.Bind(compiled);
            (void)vm.Execute(compiled, state.Asc);
        }
    }

    state.Initialized = true;
}

} // namespace

bool GameplayAbilitiesSystem::HasScheduledWork(ECS::World& world)
{
    return world.Query<ECS::Read<Components::GameplayAbilities>>().Count() != 0u;
}

void GameplayAbilitiesSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    const float safeDt = (std::isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;
    auto& store = GetStore();

    world.Query<ECS::Read<Components::GameplayAbilities>>().Each(
        [&](ECS::EntityHandle entity, const Components::GameplayAbilities& comp)
        {
            std::lock_guard<std::mutex> lock(store.Mutex);
            EntityRuntimeState& state = store.Entities[EntityKey{worldId, entity.Bits()}];
            if (!state.Initialized)
                InitializeFromComponent(state, comp);
            state.Asc.Tick(safeDt);
        });
}

void GameplayAbilitiesSystem::EnsureInitialized(const ECS::World& world,
                                                ECS::EntityHandle entity,
                                                const Components::GameplayAbilities& comp)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    EntityRuntimeState& state = store.Entities[EntityKey{world.GetWorldId(), entity.Bits()}];
    if (!state.Initialized)
        InitializeFromComponent(state, comp);
}

void GameplayAbilitiesSystem::GrantAbility(std::uint64_t worldId,
                                           std::uint64_t entityBits,
                                           const AbilitySpec& spec)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    EntityRuntimeState& state = store.Entities[EntityKey{worldId, entityBits}];
    state.Asc.GrantAbility(spec);
}

AbilityActivationResult GameplayAbilitiesSystem::TryActivateAbility(std::uint64_t worldId,
                                                                    std::uint64_t entityBits,
                                                                    std::string_view abilityId)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return {false, "Entity not initialized", 0};
    return it->second.Asc.TryActivateAbility(abilityId);
}

std::uint64_t GameplayAbilitiesSystem::ApplyEffect(std::uint64_t worldId,
                                                   std::uint64_t entityBits,
                                                   const GameplayEffect& effect)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    EntityRuntimeState& state = store.Entities[EntityKey{worldId, entityBits}];
    return state.Asc.ApplyGameplayEffect(effect);
}

float GameplayAbilitiesSystem::GetAttributeValue(std::uint64_t worldId,
                                                 std::uint64_t entityBits,
                                                 std::string_view attributeName,
                                                 float fallback)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return fallback;
    return it->second.Asc.Attributes.GetCurrentValue(attributeName, fallback);
}

bool GameplayAbilitiesSystem::HasTag(std::uint64_t worldId,
                                     std::uint64_t entityBits,
                                     std::string_view tagName)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    const auto it = store.Entities.find(EntityKey{worldId, entityBits});
    if (it == store.Entities.end())
        return false;
    return it->second.Asc.GetCombinedTags().HasTag(tagName);
}

void GameplayAbilitiesSystem::ReleaseEntity(std::uint64_t worldId, std::uint64_t entityBits)
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Entities.erase(EntityKey{worldId, entityBits});
}

void GameplayAbilitiesSystem::ReleaseAll()
{
    auto& store = GetStore();
    std::lock_guard<std::mutex> lock(store.Mutex);
    store.Entities.clear();
}

void GameplayAbilitiesSystem::GrantAbility(const ECS::World& world,
                                           ECS::EntityHandle entity,
                                           const AbilitySpec& spec)
{
    GrantAbility(world.GetWorldId(), entity.Bits(), spec);
}

AbilityActivationResult GameplayAbilitiesSystem::TryActivateAbility(const ECS::World& world,
                                                                    ECS::EntityHandle entity,
                                                                    std::string_view abilityId)
{
    return TryActivateAbility(world.GetWorldId(), entity.Bits(), abilityId);
}

std::uint64_t GameplayAbilitiesSystem::ApplyEffect(const ECS::World& world,
                                                   ECS::EntityHandle entity,
                                                   const GameplayEffect& effect)
{
    return ApplyEffect(world.GetWorldId(), entity.Bits(), effect);
}

float GameplayAbilitiesSystem::GetAttributeValue(const ECS::World& world,
                                                 ECS::EntityHandle entity,
                                                 std::string_view attributeName,
                                                 float fallback)
{
    return GetAttributeValue(world.GetWorldId(), entity.Bits(), attributeName, fallback);
}

bool GameplayAbilitiesSystem::HasTag(const ECS::World& world,
                                     ECS::EntityHandle entity,
                                     std::string_view tagName)
{
    return HasTag(world.GetWorldId(), entity.Bits(), tagName);
}

void GameplayAbilitiesSystem::ReleaseEntity(const ECS::World& world, ECS::EntityHandle entity)
{
    ReleaseEntity(world.GetWorldId(), entity.Bits());
}

} // namespace GameEngine::GameplayAbilities
