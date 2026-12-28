#include "AbilityGraph.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "GameplayAbilities.h"
#include "GameplayAbilitiesComponent.h"
#include "GameplayAbilitiesSceneSchema.h"
#include "GameplayAbilitiesSystem.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/ScopedSubscription.h"

#include <algorithm>
#include <cstring>

#include <gtest/gtest.h>

#include <limits>
#include <string>

namespace GameEngine::GameplayAbilities
{
namespace
{

TEST(GameplayAbilitiesTags, HierarchicalMatchingAndContainerQueries)
{
    const GameplayTag stun("  Status.Debuff..Stun.  ");
    EXPECT_TRUE(stun.IsValid());
    EXPECT_EQ(stun.GetName(), "Status.Debuff.Stun");

    const GameplayTag debuff("Status.Debuff");
    const GameplayTag status("Status");
    const GameplayTag lookalike("Status.Debuffering");

    EXPECT_TRUE(stun.MatchesExact(GameplayTag("Status.Debuff.Stun")));
    EXPECT_FALSE(stun.MatchesExact(debuff));
    EXPECT_TRUE(stun.MatchesTag(stun));
    EXPECT_TRUE(stun.MatchesTag(debuff));
    EXPECT_TRUE(stun.MatchesTag(status));
    EXPECT_FALSE(lookalike.MatchesTag(debuff));
    EXPECT_EQ(stun.GetParent(), debuff);
    EXPECT_EQ(debuff.GetParent(), status);
    EXPECT_FALSE(status.GetParent().IsValid());

    GameplayTagContainer tags;
    tags.AddTag("Status.Debuff.Stun");
    tags.AddTag("Role.Arcanist");
    tags.AddTag("Status.Debuff.Stun"); // Duplicate ignored.
    EXPECT_EQ(tags.Size(), 2u);

    EXPECT_TRUE(tags.HasTag("Status.Debuff"));
    EXPECT_FALSE(tags.HasTagExact("Status.Debuff"));
    EXPECT_TRUE(tags.HasTagExact("Status.Debuff.Stun"));

    const GameplayTagContainer required{"Status", "Role.Arcanist"};
    const GameplayTagContainer blocked{"Status.Buff"};
    const GameplayTagContainer stunQuery{"Status.Debuff"};
    const GameplayTagContainer emptyQuery;

    EXPECT_TRUE(tags.HasAll(required));
    EXPECT_FALSE(tags.HasAllExact(required));
    EXPECT_TRUE(tags.HasAll(emptyQuery));
    EXPECT_TRUE(tags.HasAny(stunQuery));
    EXPECT_FALSE(tags.HasAny(emptyQuery));
    EXPECT_TRUE(tags.HasNone(blocked));
    EXPECT_FALSE(tags.HasNone(stunQuery));

    tags.RemoveMatchingTags(debuff);
    EXPECT_FALSE(tags.HasTag("Status.Debuff"));
    EXPECT_TRUE(tags.HasTagExact("Role.Arcanist"));
}

TEST(GameplayAbilitiesAttributes, StackingOrderPriorityAndClamping)
{
    AttributeSet attrs;
    attrs.DefineAttribute("Attack", 20.0f, 0.0f, 150.0f);

    // Override (priority 1, value 50) beats earlier Override (priority 0, value 90),
    // and latest sequence breaks equal-priority ties (priority 1, value 40).
    // Strict order: Override (40) -> Add (+10) -> Multiply (*2.0) = 100.
    const std::vector<EvaluatedModifier> mods = {
        {{"Attack", AttributeModifierOp::Override, 90.0f, 0}, 1},
        {{"Attack", AttributeModifierOp::Override, 50.0f, 1}, 2},
        {{"Attack", AttributeModifierOp::Override, 40.0f, 1}, 3},
        {{"Attack", AttributeModifierOp::Add, 10.0f, 0}, 4},
        {{"Attack", AttributeModifierOp::Multiply, 2.0f, 0}, 5},
    };
    attrs.RecalculateCurrentValues(mods);
    EXPECT_FLOAT_EQ(attrs.GetBaseValue("Attack"), 20.0f);
    EXPECT_FLOAT_EQ(attrs.GetCurrentValue("Attack"), 100.0f);

    // Clamping to MaxValue and NaN safety.
    const std::vector<EvaluatedModifier> hugeMods = {
        {{"Attack", AttributeModifierOp::Add, 500.0f, 0}, 6},
        {{"Attack", AttributeModifierOp::Add, std::numeric_limits<float>::quiet_NaN(), 0}, 7},
    };
    attrs.RecalculateCurrentValues(hugeMods);
    EXPECT_FLOAT_EQ(attrs.GetCurrentValue("Attack"), 150.0f);

    // Removing modifiers cleanly restores BaseValue.
    attrs.RecalculateCurrentValues({});
    EXPECT_FLOAT_EQ(attrs.GetCurrentValue("Attack"), 20.0f);
}

TEST(GameplayAbilitiesEffects, InstantDurationPeriodicInfiniteAndRemoval)
{
    AbilitySystemComponent asc;
    asc.Attributes.DefineAttribute("Health", 100.0f, 0.0f, 120.0f);
    asc.Attributes.DefineAttribute("Armor", 10.0f, 0.0f, 100.0f);

    // Instant effect mutates BaseValue.
    GameplayEffect damage;
    damage.Id = "effect.slash";
    damage.DurationPolicy = GameplayEffectDurationPolicy::Instant;
    damage.Modifiers.push_back({"Health", AttributeModifierOp::Add, -25.0f, 0});
    EXPECT_NE(asc.ApplyGameplayEffect(damage), 0u);
    EXPECT_FLOAT_EQ(asc.Attributes.GetBaseValue("Health"), 75.0f);
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Health"), 75.0f);

    // Duration effect grants temporary armor modifier + tag and cleans up on expiry.
    GameplayEffect buff;
    buff.Id = "effect.stone_skin";
    buff.DurationPolicy = GameplayEffectDurationPolicy::Duration;
    buff.DurationSeconds = 3.0f;
    buff.Modifiers.push_back({"Armor", AttributeModifierOp::Add, 20.0f, 0});
    buff.Modifiers.push_back({"Armor", AttributeModifierOp::Multiply, 1.5f, 0});
    buff.GrantedTags.AddTag("Status.Buff.Armor");
    EXPECT_NE(asc.ApplyGameplayEffect(buff), 0u);
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Armor"), 45.0f); // (10 + 20) * 1.5
    EXPECT_TRUE(asc.GetCombinedTags().HasTag("Status.Buff"));

    // Periodic effect executes on application and on every elapsed period.
    GameplayEffect regen;
    regen.Id = "effect.regen";
    regen.DurationPolicy = GameplayEffectDurationPolicy::Duration;
    regen.DurationSeconds = 2.5f;
    regen.PeriodSeconds = 1.0f;
    regen.ExecutePeriodicOnApplication = true;
    regen.Modifiers.push_back({"Health", AttributeModifierOp::Add, 5.0f, 0});
    regen.GrantedTags.AddTag("Status.Buff.Regen");
    EXPECT_NE(asc.ApplyGameplayEffect(regen), 0u);
    EXPECT_FLOAT_EQ(asc.Attributes.GetBaseValue("Health"), 80.0f); // Initial tick +5

    // Infinite effect persists until dispelled by tag.
    GameplayEffect aura;
    aura.Id = "effect.iron_aura";
    aura.DurationPolicy = GameplayEffectDurationPolicy::Infinite;
    aura.Modifiers.push_back({"Armor", AttributeModifierOp::Add, 5.0f, 0});
    aura.GrantedTags.AddTag("Status.Aura.Iron");
    const std::uint64_t auraHandle = asc.ApplyGameplayEffect(aura);
    EXPECT_NE(auraHandle, 0u);
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Armor"), 52.5f); // (10 + 20 + 5) * 1.5

    // Tick 3.0s: regen triggers 2 more ticks (t=1, t=2) then expires; buff expires; aura stays.
    asc.Tick(3.0f);
    EXPECT_FLOAT_EQ(asc.Attributes.GetBaseValue("Health"), 90.0f); // 80 + 5 + 5
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Armor"), 15.0f); // 10 + 5
    EXPECT_FALSE(asc.GetCombinedTags().HasTag("Status.Buff"));
    EXPECT_TRUE(asc.GetCombinedTags().HasTag("Status.Aura.Iron"));

    EXPECT_EQ(asc.DispelEffectsWithTag(GameplayTag("Status.Aura")), 1u);
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Armor"), 10.0f);
    EXPECT_FALSE(asc.GetCombinedTags().HasTag("Status.Aura.Iron"));
}

TEST(GameplayAbilitiesEffects, StackPoliciesEnforceMaxStacks)
{
    AbilitySystemComponent asc;
    asc.Attributes.DefineAttribute("Power", 10.0f, 0.0f, 100.0f);

    GameplayEffect stackReject;
    stackReject.Id = "effect.fury";
    stackReject.DurationPolicy = GameplayEffectDurationPolicy::Duration;
    stackReject.DurationSeconds = 5.0f;
    stackReject.MaxStacks = 2;
    stackReject.StackPolicy = EffectStackPolicy::RejectAtMax;
    stackReject.MultiplyModifiersByStacks = true;
    stackReject.Modifiers.push_back({"Power", AttributeModifierOp::Add, 5.0f, 0});

    EXPECT_NE(asc.ApplyGameplayEffect(stackReject), 0u);
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Power"), 15.0f);
    EXPECT_NE(asc.ApplyGameplayEffect(stackReject), 0u);
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Power"), 20.0f);
    EXPECT_EQ(asc.ApplyGameplayEffect(stackReject), 0u); // Rejected at max stacks.
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Power"), 20.0f);

    // RefreshDuration policy extends remaining duration without exceeding max stacks.
    asc.Tick(3.0f);
    ASSERT_EQ(asc.GetActiveEffects().size(), 1u);
    EXPECT_NEAR(asc.GetActiveEffects().front().RemainingSeconds, 2.0f, 1e-3f);

    GameplayEffect stackRefresh = stackReject;
    stackRefresh.StackPolicy = EffectStackPolicy::RefreshDuration;
    EXPECT_NE(asc.ApplyGameplayEffect(stackRefresh), 0u);
    EXPECT_EQ(asc.GetActiveEffects().front().StackCount, 2);
    EXPECT_NEAR(asc.GetActiveEffects().front().RemainingSeconds, 5.0f, 1e-3f);

    // ReplaceOldest replaces payload while keeping stack capped.
    GameplayEffect stackReplace = stackReject;
    stackReplace.StackPolicy = EffectStackPolicy::ReplaceOldest;
    stackReplace.Modifiers[0].Magnitude = 8.0f;
    EXPECT_NE(asc.ApplyGameplayEffect(stackReplace), 0u);
    EXPECT_EQ(asc.GetActiveEffects().front().StackCount, 2);
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Power"), 26.0f); // 10 + 2 * 8
}

TEST(GameplayAbilitiesSystem, CostCooldownTagGatingAndCancellation)
{
    AbilitySystemComponent asc;
    asc.Attributes.DefineAttribute("Mana", 30.0f, 0.0f, 100.0f);
    asc.OwnedTags.AddTag("State.Ready");

    AbilitySpec cast;
    cast.Id = "ability.channel_bolt";
    cast.DisplayName = "Channel Bolt";
    cast.AbilityTags.AddTag("Ability.Channel");
    cast.ActivationRequiredTags.AddTag("State.Ready");
    cast.ActivationBlockedTags.AddTag("Status.Debuff");
    cast.CooldownTags.AddTag("Cooldown.Bolt");
    cast.ActiveDurationSeconds = 2.0f;
    cast.CostEffect = GameplayEffect{
        "cost.bolt", "Bolt Cost", GameplayEffectDurationPolicy::Instant,
        0.0f, 0.0f, false, {{"Mana", AttributeModifierOp::Add, -20.0f, 0}},
        {}, {}, {}, {}, 1, EffectStackPolicy::RefreshDuration, false};
    cast.CooldownEffect = GameplayEffect{
        "cd.bolt", "Bolt Cooldown", GameplayEffectDurationPolicy::Duration,
        3.0f, 0.0f, false, {}, {"Cooldown.Bolt"}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false};
    asc.GrantAbility(cast);

    AbilitySpec interrupt;
    interrupt.Id = "ability.dodge";
    interrupt.DisplayName = "Dodge";
    interrupt.CancelAbilitiesWithTags.AddTag("Ability.Channel");
    asc.GrantAbility(interrupt);

    // First activation succeeds, pays mana, starts cooldown and active state.
    const AbilityActivationResult first = asc.TryActivateAbility("ability.channel_bolt");
    EXPECT_TRUE(first.Succeeded);
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Mana"), 10.0f);
    EXPECT_TRUE(asc.IsAbilityActive("ability.channel_bolt"));
    EXPECT_NEAR(asc.GetAbilityCooldownRemaining("ability.channel_bolt"), 3.0f, 1e-3f);

    // Immediate re-activation blocked by cooldown.
    const AbilityActivationResult onCooldown = asc.TryActivateAbility("ability.channel_bolt");
    EXPECT_FALSE(onCooldown.Succeeded);
    EXPECT_EQ(onCooldown.Reason, "On cooldown");

    // Dodge cancels the active channeled ability via cancel tags.
    EXPECT_TRUE(asc.TryActivateAbility("ability.dodge").Succeeded);
    EXPECT_FALSE(asc.IsAbilityActive("ability.channel_bolt"));

    // After cooldown expires, activation is blocked by insufficient mana.
    asc.Tick(3.5f);
    const AbilityActivationResult lowMana = asc.TryActivateAbility("ability.channel_bolt");
    EXPECT_FALSE(lowMana.Succeeded);
    EXPECT_EQ(lowMana.Reason, "Insufficient Mana");

    // Hierarchical blocked tag prevents activation even with enough mana.
    asc.Attributes.SetBaseValue("Mana", 60.0f);
    asc.RecalculateAttributes();
    asc.OwnedTags.AddTag("Status.Debuff.Silence");
    const AbilityActivationResult silenced = asc.TryActivateAbility("ability.channel_bolt");
    EXPECT_FALSE(silenced.Succeeded);
    EXPECT_EQ(silenced.Reason, "Blocked by active tag");

    EXPECT_FALSE(asc.GetEventLog().empty());
}

TEST(AbilityGraphCompiler, RejectsCyclesAndIncompatiblePinTypes)
{
    // Data cycle: A -> B -> A.
    AbilityGraphAsset cyclic;
    cyclic.Id = "graph.cycle";
    cyclic.AddNode("entry", AbilityNodeKind::Entry);
    cyclic.AddNode("add_a", AbilityNodeKind::AddFloat);
    cyclic.AddNode("add_b", AbilityNodeKind::AddFloat);
    cyclic.AddEdge("add_a", "Result", "add_b", "A");
    cyclic.AddEdge("add_b", "Result", "add_a", "A");

    const CompiledAbilityGraph cyclicResult = CompileAbilityGraph(cyclic);
    EXPECT_FALSE(cyclicResult.Success);
    EXPECT_TRUE(cyclicResult.ContainsCycle);
    EXPECT_FALSE(cyclicResult.Errors.empty());

    // Incompatible type wire: String -> Float.
    AbilityGraphAsset mismatched;
    mismatched.Id = "graph.mismatch";
    mismatched.AddNode("entry", AbilityNodeKind::Entry);
    mismatched.AddNode("str", AbilityNodeKind::ConstString);
    mismatched.AddNode("add", AbilityNodeKind::AddFloat);
    mismatched.AddEdge("str", "Value", "add", "A");

    const CompiledAbilityGraph mismatchResult = CompileAbilityGraph(mismatched);
    EXPECT_FALSE(mismatchResult.Success);
    EXPECT_FALSE(mismatchResult.ContainsCycle);
    ASSERT_FALSE(mismatchResult.Errors.empty());
    EXPECT_NE(mismatchResult.Errors.front().find("Incompatible"), std::string::npos);
}

TEST(AbilityGraphCompiler, AutoInsertsNumericConversionAdapters)
{
    AbilityGraphAsset graph = BuildSampleFireballAbilityGraph();
    graph.FloatConversionMode = FloatToIntMode::Round;

    const CompiledAbilityGraph compiled = CompileAbilityGraph(graph);
    ASSERT_TRUE(compiled.Success) << compiled.Summary();
    EXPECT_FALSE(compiled.ContainsCycle);
    ASSERT_EQ(compiled.InsertedConversions.size(), 3u);

    EXPECT_EQ(compiled.InsertedConversions[0].Kind, NumericConversionKind::IntToFloat);
    EXPECT_EQ(compiled.InsertedConversions[1].Kind, NumericConversionKind::BoolToFloat);
    EXPECT_EQ(compiled.InsertedConversions[2].Kind, NumericConversionKind::FloatToIntRound);

    // Truncate mode emits Float -> Int (Truncate).
    graph.FloatConversionMode = FloatToIntMode::Truncate;
    const CompiledAbilityGraph truncated = CompileAbilityGraph(graph);
    ASSERT_TRUE(truncated.Success);
    ASSERT_EQ(truncated.InsertedConversions.size(), 3u);
    EXPECT_EQ(truncated.InsertedConversions[2].Kind, NumericConversionKind::FloatToIntTruncate);

    // Direct Bool -> Int conversion classification check.
    const PinConversionDecision boolToInt = ClassifyPinConversion(AbilityPinType::Bool, AbilityPinType::Int);
    EXPECT_TRUE(boolToInt.Compatible);
    EXPECT_EQ(boolToInt.Conversion, NumericConversionKind::BoolToInt);
}

TEST(AbilityGraphVm, ExecutesCompiledGraphAgainstAbilitySystem)
{
    AbilitySystemComponent asc;
    LoadCharacterPreset(asc, CharacterPreset::Arcanist); // Health=90, Mana=180

    AbilityGraphAsset asset = BuildSampleFireballAbilityGraph();
    const CompiledAbilityGraph compiled = CompileAbilityGraph(asset);
    ASSERT_TRUE(compiled.Success);

    AbilityGraphVm vm;
    vm.Bind(compiled);

    // High mana branch: scale = 1.5 + 1.0 = 2.5, Ember Burst = -12 * 2.5 = -30 Health,
    // StacksApplied = round(2.5) = 3.
    const AbilityGraphExecResult highMana = vm.Execute(compiled, asc);
    EXPECT_TRUE(highMana.Succeeded);
    EXPECT_EQ(highMana.EffectsApplied, 1u);
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Health"), 60.0f);
    ASSERT_NE(vm.GetVariable("StacksApplied"), nullptr);
    EXPECT_EQ(vm.GetVariable("StacksApplied")->IntValue, 3);

    // Verify Truncate mode produces 2 instead of 3.
    asset.FloatConversionMode = FloatToIntMode::Truncate;
    const CompiledAbilityGraph truncCompiled = CompileAbilityGraph(asset);
    ASSERT_TRUE(truncCompiled.Success);
    vm.Bind(truncCompiled);
    EXPECT_TRUE(vm.Execute(truncCompiled, asc).Succeeded);
    EXPECT_EQ(vm.GetVariable("StacksApplied")->IntValue, 2);

    // Low mana branch: skips ApplyEffect and logs fallback event instead.
    asc.Attributes.SetBaseValue("Mana", 10.0f);
    asc.RecalculateAttributes();
    const float healthBefore = asc.Attributes.GetCurrentValue("Health");
    const AbilityGraphExecResult lowMana = vm.Execute(compiled, asc);
    EXPECT_TRUE(lowMana.Succeeded);
    EXPECT_EQ(lowMana.EffectsApplied, 0u);
    EXPECT_FLOAT_EQ(asc.Attributes.GetCurrentValue("Health"), healthBefore);
}

TEST(GameplayAbilitiesComponentTests, RegistryFactoryWorldAndSchemaRoundTrip)
{
    using Comp = Components::GameplayAbilities;
    RegisterGameplayAbilitiesSceneSchemas();
    const Comp defaults{};
    ECS::ComponentFactory::RegisterDefaultBytes(
        ECS::GetComponentTypeId<Comp>(), &defaults, sizeof(defaults), /*addable=*/true);

    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Comp>();
    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    EXPECT_EQ(ECS::ComponentFactory::GetDefaultByteSize(typeId), sizeof(Comp));
    const auto registered = ECS::ComponentFactory::RegisteredTypes();
    EXPECT_NE(std::find(registered.begin(), registered.end(), typeId), registered.end());

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(world.HasComponent<Comp>(entity));

    Comp* comp = world.GetComponentForWrite<Comp>(entity);
    ASSERT_NE(comp, nullptr);
    comp->Preset = Components::GameplayAbilitiesPreset::Ranger;
    comp->GraphFloatConversionMode = Components::GameplayAbilitiesFloatToIntMode::Round;
    comp->AutoExecuteSampleGraph = true;
    comp->MaxHealthOverride = 220.0f;
    comp->MaxManaOverride = 90.0f;
    comp->MaxStaminaOverride = 160.0f;
    comp->BaseArmorOverride = 25.0f;
    std::strncpy(comp->InitialTags, "State.Ready, Role.Ranger", sizeof(comp->InitialTags) - 1u);
    std::strncpy(comp->AbilityLoadoutId, "loadout.ranger.default", sizeof(comp->AbilityLoadoutId) - 1u);

    const auto* schema = Scene::SceneSchemaRegistry::Find("GameplayAbilities");
    ASSERT_NE(schema, nullptr);
    EXPECT_TRUE(schema->IsPresent(world, entity));

    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    EXPECT_FALSE(lines.empty());

    const ECS::EntityHandle restored = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::string_view fullKey(line.data(), eq);
        const std::size_t dot = fullKey.find('.');
        ASSERT_NE(dot, std::string_view::npos);
        const std::string_view prop = fullKey.substr(dot + 1);
        const std::string_view val(line.data() + eq + 3, line.size() - eq - 3);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, restored, readCtx, prop, val, &err)) << line << ": " << err;
    }

    const Comp* loaded = world.GetComponent<Comp>(restored);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->Preset, Components::GameplayAbilitiesPreset::Ranger);
    EXPECT_EQ(loaded->GraphFloatConversionMode, Components::GameplayAbilitiesFloatToIntMode::Round);
    EXPECT_TRUE(loaded->AutoExecuteSampleGraph);
    EXPECT_FLOAT_EQ(loaded->MaxHealthOverride, 220.0f);
    EXPECT_FLOAT_EQ(loaded->MaxManaOverride, 90.0f);
    EXPECT_FLOAT_EQ(loaded->MaxStaminaOverride, 160.0f);
    EXPECT_FLOAT_EQ(loaded->BaseArmorOverride, 25.0f);
    EXPECT_STREQ(loaded->InitialTags, "State.Ready, Role.Ranger");
    EXPECT_STREQ(loaded->AbilityLoadoutId, "loadout.ranger.default");
}

TEST(GameplayAbilitiesSystemTests, InitializesFromComponentTicksEffectsAndReleasesEntity)
{
    GameplayAbilitiesSystem::ReleaseAll();

    ECS::World world;
    const ScopedSubscription removeHook = world.SubscribeOnRemove<Components::GameplayAbilities>(
        [](const ECS::World& w, ECS::EntityHandle e, Components::GameplayAbilities&) {
            GameplayAbilitiesSystem::ReleaseEntity(w.GetWorldId(), e.Bits());
        });

    const ECS::EntityHandle entity = world.CreateEntity();
    Components::GameplayAbilities comp{};
    comp.Preset = Components::GameplayAbilitiesPreset::Vanguard;
    comp.MaxHealthOverride = 200.0f;
    comp.BaseArmorOverride = 55.0f;
    std::strncpy(comp.InitialTags, "State.Ready, Team.Alpha", sizeof(comp.InitialTags) - 1u);
    world.AddComponentImmediate(entity, comp);

    GameplayAbilitiesSystem system;
    system.Update(world, 0.0f);

    EXPECT_FLOAT_EQ(GameplayAbilitiesSystem::GetAttributeValue(world, entity, "Health"), 200.0f);
    EXPECT_FLOAT_EQ(GameplayAbilitiesSystem::GetAttributeValue(world, entity, "Armor"), 55.0f);
    EXPECT_TRUE(GameplayAbilitiesSystem::HasTag(world, entity, "State.Ready"));
    EXPECT_TRUE(GameplayAbilitiesSystem::HasTag(world, entity, "Role.Vanguard"));
    EXPECT_TRUE(GameplayAbilitiesSystem::HasTag(world, entity, "Team"));

    AbilitySpec strike;
    strike.Id = "ability.shield_bash";
    strike.DisplayName = "Shield Bash";
    strike.CooldownTags.AddTag("Cooldown.ShieldBash");
    strike.CooldownEffect = GameplayEffect{
        "cd.shield_bash", "Shield Bash Cooldown", GameplayEffectDurationPolicy::Duration,
        2.0f, 0.0f, false, {}, {"Cooldown.ShieldBash"}, {}, {}, {}, 1,
        EffectStackPolicy::RefreshDuration, false};
    GameplayAbilitiesSystem::GrantAbility(world, entity, strike);

    EXPECT_TRUE(GameplayAbilitiesSystem::TryActivateAbility(world, entity, "ability.shield_bash").Succeeded);
    EXPECT_TRUE(GameplayAbilitiesSystem::HasTag(world, entity, "Cooldown.ShieldBash"));
    EXPECT_FALSE(GameplayAbilitiesSystem::TryActivateAbility(world, entity, "ability.shield_bash").Succeeded);

    // Apply periodic damage-over-time effect and advance simulation clock past cooldown & tick interval.
    GameplayEffect burn;
    burn.Id = "effect.burn";
    burn.DurationPolicy = GameplayEffectDurationPolicy::Duration;
    burn.DurationSeconds = 2.5f;
    burn.PeriodSeconds = 1.0f;
    burn.Modifiers.push_back({"Health", AttributeModifierOp::Add, -10.0f, 0});
    EXPECT_NE(GameplayAbilitiesSystem::ApplyEffect(world, entity, burn), 0u);

    system.Update(world, 2.2f);
    EXPECT_FALSE(GameplayAbilitiesSystem::HasTag(world, entity, "Cooldown.ShieldBash"));
    EXPECT_LT(GameplayAbilitiesSystem::GetAttributeValue(world, entity, "Health"), 200.0f);
    EXPECT_TRUE(GameplayAbilitiesSystem::TryActivateAbility(world, entity, "ability.shield_bash").Succeeded);

    world.RemoveComponentImmediate<Components::GameplayAbilities>(entity);
    EXPECT_FALSE(GameplayAbilitiesSystem::HasTag(world, entity, "State.Ready"));

    GameplayAbilitiesSystem::ReleaseAll();
}

} // namespace
} // namespace GameEngine::GameplayAbilities
