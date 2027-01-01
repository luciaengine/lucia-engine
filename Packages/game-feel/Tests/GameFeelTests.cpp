#include "GameFeel.h"
#include "GameFeelComponent.h"
#include "GameFeelSceneSchema.h"
#include "GameFeelSystem.h"

#include "Components/Transform.h"

#include "ECS/Component/ComponentFieldRegistry.h"
#include "ECS/Component/ComponentFactory.h"
#include "ECS/Component/ComponentRegistry.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Scene/SceneIOContext.h"
#include "Scene/SceneSchemaRegistry.h"
#include "Types/ScopedSubscription.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GameFeel
{
namespace
{

bool IsFiniteVector(const Mathematics::Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

void ExpectOutputFinite(const GameFeelOutput& out)
{
    EXPECT_TRUE(std::isfinite(out.EffectiveDt));
    EXPECT_TRUE(std::isfinite(out.TimeScale));
    EXPECT_TRUE(std::isfinite(out.HitstopRemainingSeconds));
    EXPECT_TRUE(IsFiniteVector(out.VisualScale));
    EXPECT_TRUE(std::isfinite(out.VisualVolume));
    EXPECT_TRUE(IsFiniteVector(out.RecoilOffset));
    EXPECT_TRUE(IsFiniteVector(out.ShakeOffset));
    EXPECT_TRUE(std::isfinite(out.ShakeTrauma));
    EXPECT_TRUE(std::isfinite(out.ShakeIntensity));
    EXPECT_TRUE(std::isfinite(out.FlashIntensity));
    EXPECT_TRUE(std::isfinite(out.CoyoteRemainingSeconds));
}

TEST(GameFeelHitstop, StackPoliciesExtendMaxAndReplace)
{
    HitstopController hitstop;

    hitstop.Trigger(0.05f, 0.0f, 0.0f, HitstopStackPolicy::Extend);
    EXPECT_TRUE(hitstop.IsActive());
    EXPECT_NEAR(hitstop.GetFreezeRemainingSeconds(), 0.05f, 1e-5f);

    // Extend adds durations together.
    hitstop.Trigger(0.04f, 0.0f, 0.0f, HitstopStackPolicy::Extend);
    EXPECT_NEAR(hitstop.GetFreezeRemainingSeconds(), 0.09f, 1e-5f);

    // Max ignores a shorter trigger and keeps the longer remaining freeze.
    hitstop.Trigger(0.03f, 0.0f, 0.0f, HitstopStackPolicy::Max);
    EXPECT_NEAR(hitstop.GetFreezeRemainingSeconds(), 0.09f, 1e-5f);

    // Max upgrades when the new trigger is longer.
    hitstop.Trigger(0.12f, 0.0f, 0.0f, HitstopStackPolicy::Max);
    EXPECT_NEAR(hitstop.GetFreezeRemainingSeconds(), 0.12f, 1e-5f);

    // Replace overwrites remaining duration and freeze time scale directly.
    hitstop.Trigger(0.02f, 0.01f, 0.25f, HitstopStackPolicy::Replace);
    EXPECT_NEAR(hitstop.GetFreezeRemainingSeconds(), 0.02f, 1e-5f);
    EXPECT_NEAR(hitstop.GetRecoveryRemainingSeconds(), 0.01f, 1e-5f);
    EXPECT_NEAR(hitstop.GetTimeScale(), 0.25f, 1e-5f);
}

TEST(GameFeelHitstop, FreezeAndUnscaledRecoveryRampToOne)
{
    HitstopController hitstop;
    hitstop.Trigger(0.03f, 0.08f, 0.05f, HitstopStackPolicy::Replace);

    // During freeze, effective dt is scaled by freezeTimeScale (0.05).
    const float firstDt = hitstop.Tick(0.016f);
    EXPECT_NEAR(firstDt, 0.016f * 0.05f, 1e-6f);
    EXPECT_TRUE(hitstop.IsFrozen());

    // Finish freeze; transition into recovery ramp.
    const float secondDt = hitstop.Tick(0.014f);
    EXPECT_NEAR(secondDt, 0.014f * 0.05f, 1e-6f);
    EXPECT_FALSE(hitstop.IsFrozen());
    EXPECT_TRUE(hitstop.IsActive());

    // Verify recovery ramp rises monotonically from freeze scale back to 1.0.
    float previousScale = hitstop.GetTimeScale();
    for (int i = 0; i < 6; ++i)
    {
        hitstop.Tick(0.016f);
        const float nextScale = hitstop.GetTimeScale();
        EXPECT_GE(nextScale, previousScale - 1e-6f);
        previousScale = nextScale;
    }

    EXPECT_FALSE(hitstop.IsActive());
    EXPECT_NEAR(hitstop.GetTimeScale(), 1.0f, 1e-5f);
    EXPECT_NEAR(hitstop.Tick(0.016f), 0.016f, 1e-6f);
}

TEST(GameFeelCoyoteTime, GraceWindowAndSingleConsumption)
{
    CoyoteTimeTracker coyote;
    coyote.SetGraceDuration(0.10f);

    coyote.Update(true, 0.016f);
    EXPECT_TRUE(coyote.CanJump());
    EXPECT_NEAR(coyote.GetRemainingSeconds(), 0.10f, 1e-5f);

    // Walk off ledge: still jumpable within grace duration.
    coyote.Update(false, 0.04f);
    EXPECT_TRUE(coyote.CanJump());
    EXPECT_NEAR(coyote.GetRemainingSeconds(), 0.06f, 1e-5f);

    // Jump consumes coyote window immediately and blocks a second mid-air jump.
    EXPECT_TRUE(coyote.ConsumeJump());
    EXPECT_FALSE(coyote.CanJump());
    EXPECT_FALSE(coyote.ConsumeJump());
    EXPECT_TRUE(coyote.WasConsumed());

    // Advancing while airborne keeps it consumed until landing.
    coyote.Update(false, 0.01f);
    EXPECT_FALSE(coyote.CanJump());

    // Landing restores the grace window.
    coyote.Update(true, 0.016f);
    EXPECT_TRUE(coyote.CanJump());
    EXPECT_FALSE(coyote.WasConsumed());

    // Leaving ground and waiting past grace duration expires eligibility.
    coyote.Update(false, 0.12f);
    EXPECT_FALSE(coyote.CanJump());
    EXPECT_FALSE(coyote.ConsumeJump());
}

TEST(GameFeelInputBuffer, BuffersConsumesAndExpiresActions)
{
    InputBuffer buffer;
    buffer.SetDefaultWindow(0.12f);

    buffer.BufferAction("jump");
    buffer.BufferAction("dash", 0.05f);
    EXPECT_EQ(buffer.Size(), 2u);
    EXPECT_TRUE(buffer.HasBufferedAction("jump"));
    EXPECT_TRUE(buffer.HasBufferedAction("dash"));

    // Shorter tick expires dash while keeping jump alive.
    buffer.Tick(0.06f);
    EXPECT_FALSE(buffer.HasBufferedAction("dash"));
    EXPECT_FALSE(buffer.ConsumeBufferedAction("dash"));
    EXPECT_TRUE(buffer.HasBufferedAction("jump"));
    EXPECT_NEAR(buffer.GetRemainingTime("jump"), 0.06f, 1e-5f);

    // Consuming jump removes it immediately so it cannot fire twice.
    EXPECT_TRUE(buffer.ConsumeBufferedAction("jump"));
    EXPECT_FALSE(buffer.ConsumeBufferedAction("jump"));
    EXPECT_TRUE(buffer.Empty());

    // Re-buffering with a shorter window keeps the longer active remaining window.
    buffer.BufferAction("attack", 0.10f);
    buffer.BufferAction("attack", 0.04f);
    EXPECT_NEAR(buffer.GetRemainingTime("attack"), 0.10f, 1e-5f);

    // Empty action names are ignored safely.
    buffer.BufferAction("");
    EXPECT_FALSE(buffer.HasBufferedAction(""));
    EXPECT_FALSE(buffer.ConsumeBufferedAction(""));
}

TEST(GameFeelSquashStretch, PreservesVolumeAndDecaysToRest)
{
    SquashStretchSpring spring;
    spring.Configure(260.0f, 20.0f, 0.45f, 1.95f);

    // Jump impulse stretches Y > 1 and narrows X/Z < 1 while preserving unit volume.
    spring.AddImpulse(6.0f);
    for (int frame = 0; frame < 4; ++frame)
    {
        const Mathematics::Vector3 s = spring.Tick(1.0f / 60.0f);
        EXPECT_NEAR(s.x * s.y * s.z, 1.0f, 1e-4f);
        EXPECT_GE(s.y, spring.GetMinScale() - 1e-4f);
        EXPECT_LE(s.y, spring.GetMaxScale() + 1e-4f);
    }
    EXPECT_GT(spring.GetScale().y, 1.05f);
    EXPECT_LT(spring.GetScale().x, 0.98f);

    // Extreme negative impulse clamps cleanly at min scale without breaking volume conservation.
    spring.AddImpulse(-100.0f);
    const Mathematics::Vector3 clamped = spring.Tick(0.05f);
    EXPECT_GE(clamped.y, spring.GetMinScale() - 1e-4f);
    EXPECT_NEAR(clamped.x * clamped.y * clamped.z, 1.0f, 1e-4f);

    // Over time, the damped spring settles cleanly back to (1, 1, 1).
    for (int frame = 0; frame < 90; ++frame)
    {
        spring.Tick(1.0f / 60.0f);
    }
    const Mathematics::Vector3 settled = spring.GetScale();
    EXPECT_NEAR(settled.x, 1.0f, 1e-2f);
    EXPECT_NEAR(settled.y, 1.0f, 1e-2f);
    EXPECT_NEAR(settled.z, 1.0f, 1e-2f);
    EXPECT_NEAR(spring.GetVolume(), 1.0f, 1e-4f);
}

TEST(GameFeelImpactJuice, TraumaSquaredShakeBoundsAndFlashEnvelope)
{
    GameFeelSettings settings = MakePresetSettings(GameFeelPreset::HeavyBrawler);
    settings.ShakeAmplitude = 0.40f;
    settings.ShakeTrauma = 1.0f;
    settings.FlashDurationMs = 100.0f;
    ImpactJuiceController controller(settings);

    controller.TriggerImpact(1.0f, Mathematics::Vector3(-1.0f, 0.0f, 0.0f), 1.0f);
    const GameFeelOutput initial = controller.Evaluate();
    ExpectOutputFinite(initial);
    EXPECT_NEAR(initial.ShakeIntensity, initial.ShakeTrauma * initial.ShakeTrauma, 1e-5f);
    EXPECT_GT(initial.FlashIntensity, 0.5f);
    EXPECT_LE(std::abs(initial.ShakeOffset.x), settings.ShakeAmplitude + 1e-5f);
    EXPECT_LE(std::abs(initial.ShakeOffset.y), settings.ShakeAmplitude + 1e-5f);
    EXPECT_LE(std::abs(initial.ShakeOffset.z), settings.ShakeAmplitude + 1e-5f);

    // Verify shake stays bounded and flash decays monotonically to zero.
    float previousFlash = initial.FlashIntensity;
    for (int frame = 0; frame < 40; ++frame)
    {
        const GameFeelOutput step = controller.Tick(1.0f / 60.0f);
        ExpectOutputFinite(step);
        EXPECT_LE(std::abs(step.ShakeOffset.x), settings.ShakeAmplitude + 1e-5f);
        EXPECT_LE(std::abs(step.ShakeOffset.y), settings.ShakeAmplitude + 1e-5f);
        EXPECT_LE(std::abs(step.ShakeOffset.z), settings.ShakeAmplitude + 1e-5f);
        EXPECT_NEAR(step.VisualVolume, 1.0f, 1e-4f);
        EXPECT_LE(step.FlashIntensity, previousFlash + 1e-5f);
        previousFlash = step.FlashIntensity;
    }

    EXPECT_NEAR(controller.Evaluate().FlashIntensity, 0.0f, 1e-5f);
    EXPECT_NEAR(controller.Evaluate().ShakeTrauma, 0.0f, 1e-5f);
    EXPECT_NEAR(controller.Evaluate().ShakeOffset.Length(), 0.0f, 1e-5f);
}

TEST(GameFeelSafety, HandlesNaNInfAndNegativeDeltaTime)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const float negInf = -std::numeric_limits<float>::infinity();

    EXPECT_EQ(SanitizeDt(nan), 0.0f);
    EXPECT_EQ(SanitizeDt(inf), 0.0f);
    EXPECT_EQ(SanitizeDt(negInf), 0.0f);
    EXPECT_EQ(SanitizeDt(-0.016f), 0.0f);

    GameFeelSettings badSettings;
    badSettings.HitstopMs = nan;
    badSettings.CoyoteMs = -50.0f;
    badSettings.BufferMs = inf;
    badSettings.SpringStiffness = nan;
    badSettings.SpringDamping = negInf;
    badSettings.MinScale = 2.0f;
    badSettings.MaxScale = 0.2f;
    badSettings.ShakeTrauma = 99.0f;
    badSettings.ShakeAmplitude = nan;
    badSettings.FlashDurationMs = -10.0f;
    badSettings.Sanitize();

    EXPECT_TRUE(std::isfinite(badSettings.HitstopMs));
    EXPECT_GE(badSettings.CoyoteMs, 0.0f);
    EXPECT_TRUE(std::isfinite(badSettings.BufferMs));
    EXPECT_TRUE(std::isfinite(badSettings.SpringStiffness));
    EXPECT_TRUE(std::isfinite(badSettings.SpringDamping));
    EXPECT_LT(badSettings.MinScale, badSettings.MaxScale);
    EXPECT_LE(badSettings.ShakeTrauma, 1.0f);
    EXPECT_TRUE(std::isfinite(badSettings.ShakeAmplitude));
    EXPECT_GE(badSettings.FlashDurationMs, 0.0f);

    ImpactJuiceController controller(badSettings);
    controller.TriggerImpact(nan, Mathematics::Vector3(nan, inf, negInf), nan);
    ExpectOutputFinite(controller.Tick(nan));
    ExpectOutputFinite(controller.Tick(inf));
    ExpectOutputFinite(controller.Tick(-1.0f));
}

TEST(GameFeelPresets, AllPresetsAreDistinctAndProduceResponsiveJuice)
{
    const GameFeelSettings crisp = MakePresetSettings(GameFeelPreset::CrispAction);
    const GameFeelSettings heavy = MakePresetSettings(GameFeelPreset::HeavyBrawler);
    const GameFeelSettings platformer = MakePresetSettings(GameFeelPreset::SnappyPlatformer);

    EXPECT_NE(crisp, heavy);
    EXPECT_NE(crisp, platformer);
    EXPECT_NE(heavy, platformer);

    // Heavy brawler hits harder with longer hitstop than snappy platformer.
    EXPECT_GT(heavy.HitstopMs, crisp.HitstopMs);
    EXPECT_GT(crisp.HitstopMs, platformer.HitstopMs);
    // Snappy platformer grants a wider coyote window than heavy brawler.
    EXPECT_GT(platformer.CoyoteMs, heavy.CoyoteMs);

    ImpactJuiceController controller;
    controller.ApplyPreset(GameFeelPreset::HeavyBrawler);
    controller.TriggerHeavyCrit();
    const GameFeelOutput critOut = controller.Tick(1.0f / 60.0f);
    ExpectOutputFinite(critOut);
    EXPECT_TRUE(critOut.HitstopActive);
    EXPECT_GT(critOut.ShakeIntensity, 0.0f);
    EXPECT_GT(critOut.FlashIntensity, 0.0f);
    EXPECT_GT(critOut.RecoilOffset.Length(), 0.0f);

    controller.Reset();
    const GameFeelOutput resetOut = controller.Evaluate();
    ExpectOutputFinite(resetOut);
    EXPECT_FALSE(resetOut.HitstopActive);
    EXPECT_NEAR(resetOut.ShakeTrauma, 0.0f, 1e-5f);
    EXPECT_NEAR(resetOut.FlashIntensity, 0.0f, 1e-5f);
    EXPECT_NEAR(resetOut.VisualVolume, 1.0f, 1e-5f);
}

TEST(GameFeelComponent, ComponentFactoryAndSceneSchemaRoundTrip)
{
    RegisterGameFeelSceneSchemas();
    const Components::GameFeel defaults{};
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::GameFeel>();
    ECS::ComponentFactory::RegisterDefaultBytes(typeId, &defaults, sizeof(defaults), /*addable=*/true);

    ASSERT_NE(ECS::ComponentRegistry::GetComponentInfo(typeId), nullptr);
    EXPECT_TRUE(ECS::ComponentFactory::Has(typeId));
    EXPECT_EQ(ECS::ComponentFactory::GetDefaultByteSize(typeId), sizeof(Components::GameFeel));

    const auto* schema = Scene::SceneSchemaRegistry::Find("GameFeel");
    ASSERT_NE(schema, nullptr);
    EXPECT_EQ(schema->GetOwnedComponentType(), typeId);

    ECS::World world;
    const ECS::EntityHandle entity = world.CreateEntity();
    ASSERT_TRUE(ECS::ComponentFactory::Create(world, entity, typeId));
    ASSERT_TRUE(schema->IsPresent(world, entity));

    auto* comp = world.GetComponentForWrite<Components::GameFeel>(entity);
    ASSERT_NE(comp, nullptr);
    ApplySettings(*comp, MakePresetSettings(GameFeelPreset::HeavyBrawler));
    comp->HitstopPolicy = HitstopStackPolicy::Replace;
    comp->FlashDurationMs = 150.0f;

    std::vector<std::string> lines;
    schema->Serialize(world, entity, Scene::SceneWriteContext::WithoutWorld(), lines);
    ASSERT_FALSE(lines.empty());

    const ECS::EntityHandle loadedEntity = world.CreateEntity();
    const Scene::SceneReadContext readCtx{};
    for (const std::string& line : lines)
    {
        const std::size_t eq = line.find(" = ");
        ASSERT_NE(eq, std::string::npos);
        const std::size_t dot = line.find('.');
        ASSERT_NE(dot, std::string::npos);
        const std::string_view prop = std::string_view(line).substr(dot + 1, eq - (dot + 1));
        const std::string_view val = std::string_view(line).substr(eq + 3);
        std::string err;
        EXPECT_TRUE(schema->ApplyProperty(world, loadedEntity, readCtx, prop, val, &err)) << err;
    }

    const auto* loaded = world.GetComponent<Components::GameFeel>(loadedEntity);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->Preset, GameFeelPreset::HeavyBrawler);
    EXPECT_EQ(loaded->HitstopPolicy, HitstopStackPolicy::Replace);
    EXPECT_FLOAT_EQ(loaded->HitstopMs, comp->HitstopMs);
    EXPECT_FLOAT_EQ(loaded->HitstopRecoveryMs, comp->HitstopRecoveryMs);
    EXPECT_FLOAT_EQ(loaded->HitstopTimeScale, comp->HitstopTimeScale);
    EXPECT_FLOAT_EQ(loaded->CoyoteMs, comp->CoyoteMs);
    EXPECT_FLOAT_EQ(loaded->BufferMs, comp->BufferMs);
    EXPECT_FLOAT_EQ(loaded->SpringStiffness, comp->SpringStiffness);
    EXPECT_FLOAT_EQ(loaded->SpringDamping, comp->SpringDamping);
    EXPECT_FLOAT_EQ(loaded->MinScale, comp->MinScale);
    EXPECT_FLOAT_EQ(loaded->MaxScale, comp->MaxScale);
    EXPECT_FLOAT_EQ(loaded->ShakeTrauma, comp->ShakeTrauma);
    EXPECT_FLOAT_EQ(loaded->ShakeAmplitude, comp->ShakeAmplitude);
    EXPECT_FLOAT_EQ(loaded->ShakeDecayPerSecond, comp->ShakeDecayPerSecond);
    EXPECT_FLOAT_EQ(loaded->ShakeFrequencyHz, comp->ShakeFrequencyHz);
    EXPECT_FLOAT_EQ(loaded->RecoilStiffness, comp->RecoilStiffness);
    EXPECT_FLOAT_EQ(loaded->RecoilDamping, comp->RecoilDamping);
    EXPECT_FLOAT_EQ(loaded->FlashDurationMs, 150.0f);

    EXPECT_TRUE(schema->Remove(world, loadedEntity));
    EXPECT_FALSE(schema->IsPresent(world, loadedEntity));
}

TEST(GameFeelSystemTests, HitstopIsAnEditableFloatAndTheNextImpactUsesTheNewSetting)
{
    RegisterGameFeelSceneSchemas();
    const auto type = ECS::ComponentFieldRegistry::FindByName("GameFeel");
    ASSERT_EQ(type, ECS::GetComponentTypeId<Components::GameFeel>());
    const auto* field = ECS::ComponentFieldRegistry::FindField(type, "HitstopMs");
    ASSERT_NE(field, nullptr);
    EXPECT_EQ(field->Type, ECS::FieldTypeId::Float);
    EXPECT_EQ(field->Offset, offsetof(Components::GameFeel, HitstopMs));

    ECS::World world;
    const auto entity = world.CreateHandle(Components::GameFeel{}, Components::Transform{});
    GameFeelSystem system;
    for (const float milliseconds : {65.0f, 160.0f, 65.0f})
    {
        world.GetComponentForWrite<Components::GameFeel>(entity)->HitstopMs = milliseconds;
        system.Update(world, 0.01f);
        GameFeelSystem::TriggerImpact(world, entity);
        auto output = GameFeelSystem::GetLastOutput(world, entity);
        ASSERT_TRUE(output);
        const float recovery = world.GetComponent<Components::GameFeel>(entity)->HitstopRecoveryMs;
        EXPECT_NEAR(output->HitstopRemainingSeconds, (milliseconds + recovery) * 0.001f, 0.00001f);
        for (int tick = 0; tick < 60; ++tick)
            system.Update(world, 0.01f);
        EXPECT_FLOAT_EQ(GameFeelSystem::GetActiveTimeScale(world, entity), 1.0f);
    }
    GameFeelSystem::ReleaseEntity(world, entity);
}

TEST(GameFeelSystemTests, ATrialSamplesTheRealFreezeSeparatelyFromRecoveryAndRejectsAnOverlappingEdit)
{
    ECS::World world;
    const auto entity = world.CreateHandle(Components::GameFeel{}, Components::Transform{});
    GameFeelSystem system;
    const auto run = [&](float milliseconds) {
        world.GetComponentForWrite<Components::GameFeel>(entity)->HitstopMs = milliseconds;
        auto trial = std::make_shared<ImpactTrial>();
        trial->Run = world.GetEntityHandleRun();
        trial->Generation = world.GetLifecycleResetGeneration();
        trial->Entity = entity;
        trial->RequestedMs = milliseconds;
        EXPECT_TRUE(system.StartTrial(trial));
        EXPECT_FALSE(system.StartTrial(std::make_shared<ImpactTrial>()));
        for (int tick = 0; tick < 60 && !trial->Complete; ++tick)
            system.Update(world, 0.01f);
        EXPECT_TRUE(trial->Complete);
        EXPECT_NEAR(trial->ObservedMs, milliseconds, 0.0001f);
        EXPECT_FLOAT_EQ(trial->RecoveryMs, 45);
        EXPECT_GT(trial->PeakDeformation, 0);
        EXPECT_LT(trial->MinimumScale, 0.05f);
        return trial->FrozenTicks;
    };
    EXPECT_EQ(run(65), 7u);
    EXPECT_EQ(run(155), 16u);
    auto stale = std::make_shared<ImpactTrial>();
    stale->Run = world.GetEntityHandleRun();
    stale->Generation = world.GetLifecycleResetGeneration();
    stale->Entity = entity;
    stale->RequestedMs = 65;
    ASSERT_TRUE(system.StartTrial(stale));
    system.Update(world, 0.01f);
    EXPECT_TRUE(stale->Interrupted);
    EXPECT_FALSE(stale->Complete);
    GameFeelSystem::ReleaseEntity(world, entity);
}

TEST(GameFeelSystemTests, SimulationTicksTransformScaleRelativeToRestAndRespectsEnabled)
{
    GameFeelSystem::ReleaseAll();

    ECS::World world;
    const ScopedSubscription removeHook = world.SubscribeOnRemove<Components::GameFeel>(
        [](const ECS::World& w, ECS::EntityHandle e, Components::GameFeel&) {
            GameFeelSystem::ReleaseEntity(w.GetWorldId(), e.Bits());
        });

    const ECS::EntityHandle entity = world.CreateEntity();
    Components::GameFeel comp{};
    comp.Enabled = true;
    comp.HitstopMs = 80.0f;
    comp.HitstopRecoveryMs = 40.0f;
    comp.HitstopTimeScale = 0.05f;
    world.AddComponentImmediate(entity, comp);

    const Mathematics::Vector3 restScale(2.0f, 3.0f, 4.0f);
    const Mathematics::WorldPosition restPos = Mathematics::WorldPosition::FromVector3(
        Mathematics::Vector3(1.0f, 2.0f, 3.0f));
    world.AddComponentImmediate(
        entity,
        Components::Transform::FromTRS(restPos, Mathematics::Quaternion{}, restScale));

    GameFeelSystem system;
    system.Update(world, 1.0f / 60.0f);
    EXPECT_FLOAT_EQ(GameFeelSystem::GetActiveTimeScale(world, entity), 1.0f);

    GameFeelSystem::TriggerHeavyCrit(world, entity);
    EXPECT_LT(GameFeelSystem::GetActiveTimeScale(world, entity), 0.2f);

    system.Update(world, 1.0f / 60.0f);
    const auto out = GameFeelSystem::GetLastOutput(world, entity);
    ASSERT_TRUE(out.has_value());
    EXPECT_TRUE(out->HitstopActive);
    EXPECT_NEAR(out->VisualVolume, 1.0f, 1e-4f);

    const auto* tr = world.GetComponent<Components::Transform>(entity);
    ASSERT_NE(tr, nullptr);
    const Mathematics::Vector3 currentScale = tr->GetScale();
    EXPECT_NEAR(currentScale.x, restScale.x * out->VisualScale.x, 1e-4f);
    EXPECT_NEAR(currentScale.y, restScale.y * out->VisualScale.y, 1e-4f);
    EXPECT_NEAR(currentScale.z, restScale.z * out->VisualScale.z, 1e-4f);

    // Disabling pauses updates, restores rest scale, and reports neutral time scale.
    world.GetComponentForWrite<Components::GameFeel>(entity)->Enabled = false;
    system.Update(world, 1.0f / 60.0f);
    EXPECT_FLOAT_EQ(GameFeelSystem::GetActiveTimeScale(world, entity), 1.0f);
    const Mathematics::Vector3 restoredScale = world.GetComponent<Components::Transform>(entity)->GetScale();
    EXPECT_NEAR(restoredScale.x, restScale.x, 1e-4f);
    EXPECT_NEAR(restoredScale.y, restScale.y, 1e-4f);
    EXPECT_NEAR(restoredScale.z, restScale.z, 1e-4f);

    // Removing the component releases per-entity runtime state.
    world.RemoveComponentImmediate<Components::GameFeel>(entity);
    EXPECT_FALSE(GameFeelSystem::GetLastOutput(world, entity).has_value());

    GameFeelSystem::ReleaseAll();
}

} // namespace
} // namespace GameEngine::GameFeel
