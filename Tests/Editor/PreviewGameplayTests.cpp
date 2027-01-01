#include "DebugServer/Preview/PreviewGameplay.h"
#include "DebugServer/Preview/PreviewPrimitive.h"
#include "DebugServer/Preview/PreviewScriptDrafts.h"
#include "DebugServer/WebPreview/WebPreviewRecord.h"
#include "../TestTempDir.h"

#include "Components/Animation/AnimatorRef.h"
#include "Components/GameplayTags.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/Camera.h"
#include "Components/Rendering/Light.h"
#include "Components/SceneEntityTag.h"
#include "Components/Transform.h"
#include "ECS/Entity.h"
#include "ECS/Query.h"
#include "ECSModules/Rendering/ClipStore.h"
#include "Engine/Rendering/RenderServices.h"
#include "Physics/PhysicsBackend.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "PhysicsECS/Components/MovingPlatform.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/PhysicsWorldSettingsComponent.h"
#include "TestDeviceHelper.h"

#include <fstream>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace GameEngine::Editor
{
namespace
{
using PauseSource = ECS::SimulationClock::PauseSource;

ECS::EntityHandle Add(ECS::World& world, Components::SceneEntityTag tag, double x)
{
    auto entity = world.CreateEntity();
    world.AddComponentImmediate(entity, tag);
    Components::Transform local{};
    local.Position.X = x;
    world.AddComponentImmediate(entity, local);
    return entity;
}

class PreviewGameplayTests : public testing::Test
{
protected:
    ECS::World Source;
    ECS::World Target;
    nlohmann::json State;
    std::string Error;
    ECS::EntityHandle SourceA, SourceB, A, B;

    void SetUp() override
    {
        SourceA = Add(Source, {"a"}, 3.125);
        SourceB = Add(Source, {"b"}, 60000001.25);
        B = Add(Target, {"b"}, 8);
        A = Add(Target, {"a"}, 7);
        Source.GetSimulationClock().Pause(PauseSource::Editor);
        Source.GetSimulationClock().Pause(PauseSource::Game);
        Target.GetSimulationClock().Pause(PauseSource::Editor);
        Source.GetSimulationClock().Restore(4567890123ull);
        Source.GetSimulationClock().SetTimeScale(.75);
    }

    void UseEarlierFormat(size_t count)
    {
        auto& keys = State.at("extensions");
        ASSERT_GT(keys.size(), count);
        keys.erase(keys.begin() + count, keys.end());
    }

    void TearDown() override { Engine::Renderer::ClipStore::Instance().ClearForTest(); }

    bool Restore() { return RestorePreviewGameplay(Target, nullptr, State, Error); }
};

#include "PreviewContactsTests.inc"

TEST(PreviewDraftTests, RestoresUnopenedAndBoundDocumentsWithoutWritingOrCompiling)
{
    TestUtils::ScopedTempDir source{TestUtils::MakeUniqueTempDirectory("DraftFrom")};
    TestUtils::ScopedTempDir target{TestUtils::MakeUniqueTempDirectory("DraftTo")};
    for (const auto& root : {source.Path(), target.Path()})
    {
        ASSERT_TRUE(std::ofstream(root / "Player.cs") << "first");
        ASSERT_TRUE(std::ofstream(root / "Clock.cs") << "second");
    }
    const auto player = ScriptHistoryDocument::Open(source.Path() / "Player.cs", "first");
    const auto clock = ScriptHistoryDocument::Open(source.Path() / "Clock.cs", "second");
    const auto bound = ScriptHistoryDocument::Open(target.Path() / "Player.cs", "first");
    int updates = 0;
    auto subscription = bound->Changed().Subscribe([&] { ++updates; });
    EXPECT_EQ(WebPreview::ScriptDrafts::Capture(source.Path()), "[]");
    player->SetText("player draft");
    clock->SetText("");
    auto record = WebPreview::ScriptDrafts::Capture(source.Path());
    ASSERT_FALSE(record.empty());
    WebPreview::ScriptDrafts restored;
    ASSERT_TRUE(restored.Restore(target.Path(), record));
    EXPECT_EQ(updates, 1);
    EXPECT_EQ(bound->GetText(), "player draft");
    EXPECT_EQ(bound->GetSavedText(), "first");
    EXPECT_TRUE(bound->IsDirty());
    EXPECT_FALSE(restored.Restore(target.Path(), record));
    const auto recovered = ScriptHistoryDocument::Open(target.Path() / "Clock.cs", "second");
    EXPECT_EQ(recovered->GetText(), "");
    EXPECT_TRUE(recovered->IsDirty());
    std::string disk;
    ASSERT_TRUE(ReadFileTextShared(target.Path() / "Clock.cs", disk));
    EXPECT_EQ(disk, "second");
}

TEST(PreviewDraftTests, RejectsStaleDuplicateAndEscapingPathsBeforeChangingAnyDocument)
{
    TestUtils::ScopedTempDir source{TestUtils::MakeUniqueTempDirectory("DraftSource")};
    TestUtils::ScopedTempDir target{TestUtils::MakeUniqueTempDirectory("DraftTarget")};
    for (const auto& root : {source.Path(), target.Path()})
        ASSERT_TRUE(std::ofstream(root / "A.cs") << "base");
    const auto local = ScriptHistoryDocument::Open(source.Path() / "A.cs", "base");
    const auto remote = ScriptHistoryDocument::Open(target.Path() / "A.cs", "base");
    local->SetText("source");
    auto record = WebPreview::ScriptDrafts::Capture(source.Path());
    auto data = nlohmann::json::parse(record);
    WebPreview::ScriptDrafts restored;
    for (const auto* path : {"A.cs", "a.txt", "../A.cs", "a/../A.cs", "/A.cs", "missing.cs"})
    {
        auto bad = data;
        bad.push_back(data.front());
        bad.back()["path"] = path;
        EXPECT_FALSE(restored.Restore(target.Path(), bad.dump()));
        EXPECT_FALSE(remote->IsDirty());
    }
    remote->SetText("mine");
    EXPECT_FALSE(restored.Restore(target.Path(), record));
    EXPECT_EQ(remote->GetText(), "mine");
    remote->SetText("base");
    ASSERT_TRUE(std::ofstream(target.Path() / "A.cs") << "changed");
    EXPECT_FALSE(restored.Restore(target.Path(), record));
    ASSERT_TRUE(std::ofstream(source.Path() / "A.cs") << "changed");
    EXPECT_TRUE(WebPreview::ScriptDrafts::Capture(source.Path()).empty());
}

TEST_F(PreviewGameplayTests, WebTransferChecksDraftIdentityBeforeMutatingTheWorld)
{
    TestUtils::ScopedTempDir folder{TestUtils::MakeUniqueTempDirectory("PreviewDraft")};
    const auto scene = folder.Path() / "Main.scene";
    ASSERT_TRUE(std::ofstream(scene) << "[entity id=\"a\"]");
    std::string bytes;
    bool paused = false;
    const std::string draft(64, 'a');
    ASSERT_TRUE(WebPreview::Capture(Source, nullptr, scene, bytes, Error, draft)) << Error;
    EXPECT_FALSE(WebPreview::Restore(Target, nullptr, scene, bytes, paused, Error, std::string(64, 'b')));
    EXPECT_FALSE(WebPreview::Restore(Target, nullptr, scene, bytes, paused, Error));
    EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 7);
    ASSERT_TRUE(WebPreview::Restore(Target, nullptr, scene, bytes, paused, Error, draft)) << Error;
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 3.125);
}

ECS::EntityHandle RuntimeEntity(ECS::World& world, std::string_view name, double x)
{
    Components::Transform local{};
    local.Position.X = x;
    const auto entity = world.CreateEntity();
    world.AddComponentImmediate(entity, Components::MakeName(name));
    world.AddComponentImmediate(entity, local);
    return entity;
}

ECS::EntityHandle FindRuntime(ECS::World& world, std::string_view name)
{
    ECS::EntityHandle found{};
    world.Query<ECS::Read<Components::Name>>().IncludeDisabled().Each(
        [&](ECS::EntityHandle entity, const Components::Name& current)
        {
            if (current.View() == name)
                found = entity;
        });
    return found;
}

TEST_F(PreviewGameplayTests, RecreatesNamedSpawnsAndKeepsExistingStartHandlesWithoutSavingRuntimeTags)
{
    auto child = RuntimeEntity(Source, "orb", 15);
    Source.AddComponentImmediate(child, Components::Parent{SourceB});
    Components::GameplayTags tags{};
    ASSERT_TRUE(tags.TryAdd("Loot.Orb"));
    Source.AddComponentImmediate(child, tags);
    ASSERT_TRUE(Source.SetEntityEnabledImmediate(child, false));
    RuntimeEntity(Source, "startup", 17);
    const auto existing = RuntimeEntity(Target, "startup", 8);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    EXPECT_FALSE(Source.HasComponent<Components::SceneEntityTag>(child));
    State = nlohmann::json::parse(State.dump());
    ASSERT_TRUE(Restore()) << Error;
    const auto restored = FindRuntime(Target, "orb");
    ASSERT_TRUE(restored);
    EXPECT_TRUE(Target.HasComponent<ECS::Disabled>(restored));
    EXPECT_FALSE(Target.HasComponent<Components::SceneEntityTag>(restored));
    EXPECT_EQ(Target.GetComponent<Components::Parent>(restored)->Entity, B);
    EXPECT_EQ(Target.GetComponent<Components::Transform>(restored)->Position.X, 15);
    EXPECT_TRUE(Target.GetComponent<Components::GameplayTags>(restored)->Contains("Loot.Orb"));
    EXPECT_EQ(Target.GetComponent<Components::Transform>(existing)->Position.X, 17);
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_EQ(Target.GetEntityCount(), 4u);
    EXPECT_EQ(FindRuntime(Target, "orb"), restored);
}

TEST_F(PreviewGameplayTests, RebuildsNestedSpawnsInParentOrderAndRetainsStartupRoot)
{
    const auto root = RuntimeEntity(Source, "ship", 17);
    const auto mast = RuntimeEntity(Source, "mast", 4);
    const auto lamp = RuntimeEntity(Source, "lamp", 1);
    Source.AddComponentImmediate(root, Components::Parent{SourceB});
    Source.AddComponentImmediate(mast, Components::Parent{root});
    Source.AddComponentImmediate(lamp, Components::Parent{mast});
    const auto ship = RuntimeEntity(Target, "ship", 8);
    Target.AddComponentImmediate(ship, Components::Parent{B});
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    State = nlohmann::json::parse(State.dump());
    ASSERT_TRUE(Restore()) << Error;
    const auto targetLamp = FindRuntime(Target, "lamp");
    const auto targetMast = FindRuntime(Target, "mast");
    ASSERT_TRUE(targetLamp && targetMast);
    EXPECT_EQ(Target.GetComponent<Components::Parent>(targetLamp)->Entity, targetMast);
    EXPECT_EQ(Target.GetComponent<Components::Parent>(targetMast)->Entity, ship);
    EXPECT_EQ(Target.GetComponent<Components::Transform>(targetLamp)->Position.X, 1);
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_EQ(FindRuntime(Target, "lamp"), targetLamp);
    EXPECT_EQ(Target.GetEntityCount(), 5u);
}

TEST_F(PreviewGameplayTests, RejectsMissingAndCyclicRuntimeParentsWithoutChangingEitherWorld)
{
    const auto root = RuntimeEntity(Source, "parent", 7);
    const auto leaf = RuntimeEntity(Source, "child", 8);
    Source.AddComponentImmediate(leaf, Components::Parent{root});
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    for (const auto* parent : {"@spawn/child", "@spawn/parent", "@spawn/missing", "missing"})
    {
        State["entities"]["@spawn/parent"]["parent"] = parent;
        EXPECT_FALSE(Restore());
        EXPECT_EQ(Target.GetEntityCount(), 2u);
        EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
    }
    Source.AddComponentImmediate(root, Components::Parent{leaf});
    EXPECT_FALSE(CapturePreviewGameplay(Source, nullptr, State, Error));
}

TEST_F(PreviewGameplayTests, RefusesAmbiguousOrDamagedSpawnsAndRollsBackBeforeApplyingAnyRow)
{
    RuntimeEntity(Source, "orb", 15);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    const auto valid = State;
    State["entities"]["b"]["basis"] = 0;
    EXPECT_FALSE(Restore());
    EXPECT_FALSE(FindRuntime(Target, "orb"));
    EXPECT_EQ(Target.GetEntityCount(), 2u);
    State = valid;
    State["spawns"]["@spawn/orb"]["name"] = "other";
    EXPECT_FALSE(Restore());
    State = valid;
    UseEarlierFormat(5);
    EXPECT_FALSE(Restore());
    State = valid;
    auto conflict = RuntimeEntity(Target, "orb", 19);
    Target.AddComponentImmediate(conflict, Components::GameplayTags{});
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetComponent<Components::Transform>(conflict)->Position.X, 19);
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 7);
    EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
    RuntimeEntity(Source, "orb", 17);
    EXPECT_FALSE(CapturePreviewGameplay(Source, nullptr, State, Error));
}

TEST_F(PreviewGameplayTests, KeepsAnonymousRecordsLocalButRejectsUnsupportedNamedSpawnsAndComponents)
{
    Source.CreateEntity();
    RuntimeEntity(Source, "marker", 8);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    EXPECT_EQ(State.at("untagged"), 1u);
    EXPECT_EQ(State.at("spawns").size(), 1u);
    EXPECT_EQ(State.at("entities").size(), 3u);
    State["entities"]["a"]["unsupportedComponent"] = true;
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetEntityCount(), 2u);
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 7);
    State["entities"]["a"].erase("unsupportedComponent");
    auto conflict = RuntimeEntity(Target, "marker", 4);
    Target.AddComponentImmediate(conflict, Components::AnimatorRef{});
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetComponent<Components::Transform>(conflict)->Position.X, 4);
    const auto unsupported = RuntimeEntity(Source, "custom", 5);
    Source.AddComponentImmediate(unsupported, Components::AnimatorRef{});
    EXPECT_FALSE(CapturePreviewGameplay(Source, nullptr, State, Error));
}

TEST_F(PreviewGameplayTests, PreviousExtendedRecordsStillTransferWhenNoRuntimeFeaturesAreNeeded)
{
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    State["extensions"] = {"platform", "disabled", "componentSwitches", "gameplayTags", "clipPlayback"};
    State.erase("spawns");
    State.erase("contacts");
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 3.125);
}

TEST_F(PreviewGameplayTests, RuntimeLimitRejectsOverflowAndUnrecognizedRecipeFields)
{
    for (size_t i = 0; i < 512; ++i)
        RuntimeEntity(Source, "orb" + std::to_string(i), i);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    EXPECT_EQ(State.at("spawns").size(), 512u);
    State["spawns"]["@spawn/orb0"]["script"] = "unexpected";
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetEntityCount(), 2u);
    RuntimeEntity(Source, "extra", 1);
    EXPECT_FALSE(CapturePreviewGameplay(Source, nullptr, State, Error));
}

TEST_F(PreviewGameplayTests, RuntimePrimitiveCarriesItsBuiltinIdentityAndFreshBoundsOnly)
{
    using Generator = Engine::Renderer::PrimitiveGenerator;
    const auto actor = RuntimeEntity(Source, "capsule", 5);
    const auto guid = Generator::CapsuleGuid();
    Source.AddComponentImmediate(actor, Generator::MakePrimitiveMeshRenderer(nullptr, guid, Generator::DefaultMaterialGuid()));
    Source.AddComponentImmediate(actor, Generator::MakePrimitiveLocalBounds(guid));
    auto* settings = Source.GetComponentForWrite<Components::MeshRenderer>(actor);
    settings->RenderLayers.Bits = 0x80000001u;
    settings->shadowCasting = Components::ShadowCasting::ShadowsOnly;
    settings->receiveShadows = settings->motionVectors = false;
    Source.GetComponentForWrite<Components::MeshGPUData>(actor)->meshIndex = 122;
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    const auto packet = State.dump();
    const auto& primitive = State.at("spawns").at("@spawn/capsule").at("primitive");
    EXPECT_EQ(primitive.at("mesh"), "Capsule");
    EXPECT_FALSE(primitive.contains("handle"));
    State["spawns"]["@spawn/capsule"]["primitive"]["extent"][1] = 77;
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetEntityCount(), 2u);
    State = nlohmann::json::parse(packet);
    ASSERT_TRUE(Restore()) << Error;
    const auto copy = FindRuntime(Target, "capsule");
    ASSERT_TRUE(copy);
    const auto* mesh = Target.GetComponent<Components::MeshRenderer>(copy);
    ASSERT_TRUE(mesh);
    EXPECT_EQ(mesh->RenderLayers.Bits, 0x80000001u);
    EXPECT_EQ(mesh->shadowCasting, Components::ShadowCasting::ShadowsOnly);
    EXPECT_FALSE(mesh->receiveShadows);
    EXPECT_FALSE(mesh->motionVectors);
    EXPECT_EQ(mesh->modelAssetGuid.ToGuid(), guid);
    EXPECT_EQ(mesh->materialAssetGuid.ToGuid(), Generator::DefaultMaterialGuid());
    EXPECT_EQ(Target.GetComponent<Components::LocalBounds>(copy)->Box.halfExtents.y, 1);
    EXPECT_NE(Target.GetComponent<Components::MeshGPUData>(copy)->meshIndex, 122u);
    Source.GetComponentForWrite<Components::MeshRenderer>(actor)->materialAssetGuid.Clear();
    EXPECT_FALSE(CapturePreviewGameplay(Source, nullptr, State, Error));
}

TEST_F(PreviewGameplayTests, MeshSettingsRequireDeclaredSupportAndKeepLocalBindings)
{
    Components::MeshRenderer mesh{};
    mesh.RenderLayers.Bits = 0;
    mesh.shadowCasting = Components::ShadowCasting::Off;
    Source.AddComponentImmediate(SourceB, mesh);
    mesh.meshGpuHandleId = 987;
    mesh.RenderLayers.Bits = 7;
    Target.AddComponentImmediate(B, mesh);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    const auto packet = nlohmann::json::parse(State.dump());
    const auto& settings = packet.at("entities").at("b").at("mesh");
    EXPECT_EQ(settings.size(), 4u);
    const nlohmann::json invalid = {{"layers", 1ull << 32}, {"casting", 3u},
                                    {"receive", 1}, {"motion", "false"}, {"gpu", 17}};
    for (const auto& [key, value] : invalid.items())
    {
        State = packet;
        State["entities"]["b"]["mesh"][key] = value;
        EXPECT_FALSE(Restore()) << key;
    }
    State = packet;
    State["entities"]["b"].erase("mesh");
    EXPECT_FALSE(Restore());
    State = packet;
    UseEarlierFormat(9);
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
    State["entities"]["b"].erase("mesh");
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_EQ(Target.GetComponent<Components::MeshRenderer>(B)->RenderLayers.Bits, 7u);
    State = packet;
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_EQ(Target.GetComponent<Components::MeshRenderer>(B)->RenderLayers.Bits, 0u);
    EXPECT_EQ(Target.GetComponent<Components::MeshRenderer>(B)->meshGpuHandleId, 987u);
}

TEST(PreviewPrimitiveTests, RebindsAnAbiMeshHandleToAnotherGpuRegistrySlot)
{
    using Generator = Engine::Renderer::PrimitiveGenerator;
    auto device = CreateVulkanDeviceFast();
    if (!device)
        GTEST_SKIP() << "No Vulkan device available.";
    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device.get()));
    auto& registry = services.GetMeshGPURegistry();
    const Rendering::MeshGPUKey key{Generator::CubeGuid(), 0};
    const auto original = registry.RegisterSubmesh(key, Generator::GenerateCube());
    ASSERT_TRUE(original.IsValid());
    auto mesh = Generator::MakePrimitiveMeshRenderer(&services, key.assetGuid, Generator::DefaultMaterialGuid());
    mesh.modelAssetGuid.Clear(); // World.CreatePrimitive supplies only the live handle.
    auto bounds = Generator::MakePrimitiveLocalBounds(&services, key.assetGuid);
    nlohmann::json recipe;
    ASSERT_TRUE(Preview::Primitive::Save(&services, mesh, &bounds, recipe));
    EXPECT_EQ(recipe.at("mesh"), "Cube");
    ASSERT_TRUE(registry.UnregisterSubmesh(key));
    EXPECT_FALSE(Preview::Primitive::Resolve(&services, recipe, mesh, bounds));
    const auto replacement = registry.RegisterSubmesh(key, Generator::GenerateCube());
    ASSERT_TRUE(replacement.IsValid());
    ASSERT_NE(static_cast<uint64>(original), static_cast<uint64>(replacement));
    ASSERT_TRUE(Preview::Primitive::Resolve(&services, recipe, mesh, bounds));
    EXPECT_EQ(mesh.meshGpuHandleId, static_cast<uint64>(replacement));
    EXPECT_EQ(mesh.modelAssetGuid.ToGuid(), Generator::CubeGuid());
    services.Shutdown();
    device->Shutdown();
}

TEST_F(PreviewGameplayTests, RebuildsScaledVerticalCapsulesAndRefusesLossyOrUndeclaredShapes)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    Physics::PhysicsWorld source(settings, nullptr), target(settings, nullptr);
    const auto actor = RuntimeEntity(Source, "post", 3);
    Source.GetComponentForWrite<Components::Transform>(actor)->SetScale(2, 4, 3);
    Source.AddComponentImmediate(actor, Components::CapsuleColliderShape{.2f, .6f});
    Components::PhysicsBody body{};
    body.shape = source.CreateShape(Physics::CapsuleShapeDef{.2f, .6f}, Vector3(2, 4, 3));
    Physics::BodySettings spawn{};
    spawn.position.X = 3;
    spawn.shape = body.shape;
    spawn.userData = actor.Bits();
    body.body = source.CreateBody(spawn);
    ASSERT_TRUE(source.IsBodyValid(body.body));
    body.initialized = true;
    Source.AddComponentImmediate(actor, body);
    source.AddTorque(body.body, {0, 7, 0});
    ASSERT_TRUE(CapturePreviewGameplay(Source, &source, State, Error)) << Error;
    const auto packet = nlohmann::json::parse(State.dump());
    const auto invalid = nlohmann::json::array({{0, 1}, {1, -2}, {1}, {1, 2, 3}, {1, "bad"}});
    for (const auto& data : invalid)
    {
        State = packet;
        State["spawns"]["@spawn/post"]["rigid"]["capsuleY"] = data;
        EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    }
    State = packet;
    UseEarlierFormat(11);
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    State = packet;
    State["spawns"]["@spawn/post"]["rigid"]["sphere"] = .25;
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    EXPECT_EQ(Target.GetEntityCount(), 2u);
    EXPECT_EQ(target.GetBodyCount(), 0u);
    ASSERT_TRUE(RestorePreviewGameplay(Target, &target, packet, Error)) << Error;
    const auto replica = FindRuntime(Target, "post");
    ASSERT_TRUE(replica);
    const auto* capsule = Target.GetComponent<Components::CapsuleColliderShape>(replica);
    ASSERT_TRUE(capsule);
    EXPECT_FLOAT_EQ(capsule->radius, .2f);
    EXPECT_FLOAT_EQ(capsule->halfHeight, .6f);
    EXPECT_EQ(capsule->axis, 1u);
    const auto* copy = Target.GetComponent<Components::PhysicsBody>(replica);
    ASSERT_TRUE(copy && target.IsBodyValid(copy->body));
    Vector3 force, torque;
    ASSERT_TRUE(target.ReadPendingForces(copy->body, force, torque));
    EXPECT_EQ(torque.y, 7);
    // A second capture checks actual Jolt dimensions against the scaled ECS collider.
    ASSERT_TRUE(CapturePreviewGameplay(Target, &target, State, Error)) << Error;
    EXPECT_EQ(State.at("spawns"), packet.at("spawns"));
    State["entities"]["@spawn/post"]["basis"][4] = 2.f;
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    EXPECT_EQ(target.GetBodyCount(), 1u);
    auto* shape = Source.GetComponentForWrite<Components::CapsuleColliderShape>(actor);
    shape->axis = 2;
    EXPECT_FALSE(CapturePreviewGameplay(Source, &source, State, Error));
    shape->axis = 1;
    shape->halfHeight = .7f;
    EXPECT_FALSE(CapturePreviewGameplay(Source, &source, State, Error));
    shape->halfHeight = .6f;
    Source.AddComponentImmediate(actor, Components::SphereColliderShape{.4f});
    EXPECT_FALSE(CapturePreviewGameplay(Source, &source, State, Error));
}

TEST_F(PreviewGameplayTests, ReconstructsDynamicBoxAndSphereSpawnsUsingTheLocalPhysicsWorld)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    Physics::PhysicsWorld source(settings, nullptr), target(settings, nullptr);
    for (const bool box : {true, false})
    {
        const auto entity = RuntimeEntity(Source, box ? "crate" : "ball", box ? 3 : 7);
        Components::PhysicsBody body{};
        if (box)
        {
            Source.AddComponentImmediate(entity, Components::BoxColliderShape{.2f, .4f, .6f});
            body.shape = source.CreateShape(Physics::BoxShapeDef{{.2f, .4f, .6f}});
        }
        else
        {
            Source.AddComponentImmediate(entity, Components::SphereColliderShape{.35f});
            body.shape = source.CreateShape(Physics::SphereShapeDef{.35f});
        }
        Physics::BodySettings spawn{};
        spawn.position.X = box ? 3 : 7;
        spawn.shape = body.shape;
        spawn.userData = entity.Bits();
        spawn.gravityScale = body.gravityScale = .2f;
        spawn.mass = body.mass = 2.5f;
        body.body = source.CreateBody(spawn);
        ASSERT_TRUE(source.IsBodyValid(body.body));
        body.initialized = true;
        source.SetLinearVelocity(body.body, Vector3(4, 0, 0));
        source.SetAngularVelocity(body.body, Vector3(0, 1, 0));
        Source.AddComponentImmediate(entity, body);
    }
    ASSERT_TRUE(CapturePreviewGameplay(Source, &source, State, Error)) << Error;
    const auto bytes = State.dump();
    State["spawns"]["@spawn/crate"]["rigid"]["box"][2] = -1;
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    EXPECT_EQ(Target.GetEntityCount(), 2u);
    EXPECT_EQ(target.GetBodyCount(), 0u);
    State = nlohmann::json::parse(bytes);
    // Contact validation runs after body construction. Rejection must release both
    // freshly built bodies and both world entities, ready for a second attempt.
    State["contacts"].push_back({{"a", "@spawn/ball"}, {"b", "missing"}});
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    EXPECT_EQ(Target.GetEntityCount(), 2u);
    EXPECT_EQ(target.GetBodyCount(), 0u);
    EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
    State = nlohmann::json::parse(bytes);
    ASSERT_TRUE(RestorePreviewGameplay(Target, &target, State, Error)) << Error;
    EXPECT_EQ(target.GetBodyCount(), 2u);
    const auto ball = FindRuntime(Target, "ball");
    const auto crate = FindRuntime(Target, "crate");
    ASSERT_TRUE(ball && crate);
    EXPECT_FLOAT_EQ(Target.GetComponent<Components::SphereColliderShape>(ball)->radius, .35f);
    EXPECT_FLOAT_EQ(Target.GetComponent<Components::BoxColliderShape>(crate)->halfExtentsZ, .6f);
    const auto* body = Target.GetComponent<Components::PhysicsBody>(crate);
    ASSERT_TRUE(body && body->initialized && target.IsBodyValid(body->body));
    EXPECT_FLOAT_EQ(body->mass, 2.5f);
    EXPECT_EQ(target.GetBodyTransform(body->body).position.X, 3);
    EXPECT_FLOAT_EQ(target.GetLinearVelocity(body->body).x, 4.f);
    EXPECT_FLOAT_EQ(target.GetAngularVelocity(body->body).y, 1.f);
    target.Step(1.f / 60.f);
    const auto advancedX = target.GetBodyTransform(body->body).position.X;
    EXPECT_GT(advancedX, 3);

    // Both names now resolve to live bodies. A scale change cannot silently
    // reuse an incompatible collider or rewind the other body's simulation.
    for (const char* id : {"@spawn/crate", "@spawn/ball"})
    {
        State["entities"][id]["basis"][4] = 2.f;
        EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
        EXPECT_EQ(target.GetBodyCount(), 2u);
        EXPECT_EQ(target.GetBodyTransform(body->body).position.X, advancedX);
        EXPECT_FLOAT_EQ(Target.GetComponent<Components::Transform>(crate)->GetScale().y, 1.f);
        EXPECT_FLOAT_EQ(Target.GetComponent<Components::Transform>(ball)->GetScale().y, 1.f);
        State["entities"][id]["basis"][4] = 1.f;
    }
    // Jolt bakes the largest axis of a sphere, so shrinking only Y is safe.
    State["entities"]["@spawn/ball"]["basis"][4] = .5f;
    ASSERT_TRUE(RestorePreviewGameplay(Target, &target, State, Error)) << Error;
    EXPECT_FLOAT_EQ(Target.GetComponent<Components::Transform>(ball)->GetScale().y, .5f);
    EXPECT_EQ(target.GetBodyTransform(body->body).position.X, 3);

    // The local scales agree here, but the live box still has its original size.
    Target.GetComponentForWrite<Components::Transform>(crate)->Basis.Data()[4] = 2.f;
    State["entities"]["@spawn/crate"]["basis"][4] = 2.f;
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    EXPECT_FALSE(CapturePreviewGameplay(Target, &target, State, Error));
}

TEST_F(PreviewGameplayTests, WebTransferLeavesTheClockRunningAndPreservesBothPauseOwners)
{
    TestUtils::ScopedTempDir folder{TestUtils::MakeUniqueTempDirectory("WebPreview")};
    const auto scene = folder.Path() / "Main.scene";
    ASSERT_TRUE(std::ofstream(scene) << "[entity id=\"a\"]");
    Add(Source, {"récif"}, 17);
    const auto reef = Add(Target, {"récif"}, 23);
    auto& source = Source.GetSimulationClock();
    auto& target = Target.GetSimulationClock();
    source.Resume(PauseSource::Editor);
    source.Resume(PauseSource::Game);
    target.Resume(PauseSource::Editor);
    std::string bytes;
    bool paused = true;
    ASSERT_TRUE(WebPreview::Capture(Source, nullptr, scene, bytes, Error)) << Error;
    EXPECT_FALSE(source.IsPaused());
    EXPECT_NE(bytes.find("r\\u00e9cif"), std::string::npos);
    ASSERT_TRUE(WebPreview::Restore(Target, nullptr, scene, bytes, paused, Error)) << Error;
    EXPECT_FALSE(paused);
    EXPECT_FALSE(target.IsPaused());
    EXPECT_EQ(target.GetTick(), source.GetTick());
    EXPECT_EQ(Target.GetComponent<Components::Transform>(reef)->Position.X, 17);

    source.Pause(PauseSource::Game);
    ASSERT_TRUE(WebPreview::Capture(Source, nullptr, scene, bytes, Error)) << Error;
    ASSERT_TRUE(WebPreview::Restore(Target, nullptr, scene, bytes, paused, Error)) << Error;
    EXPECT_FALSE(paused);
    EXPECT_TRUE(target.IsPaused());
    target.Resume(PauseSource::Game);
    EXPECT_FALSE(target.IsPaused());
    source.Resume(PauseSource::Game);
    source.Pause(PauseSource::Editor);
    ASSERT_TRUE(WebPreview::Capture(Source, nullptr, scene, bytes, Error)) << Error;
    EXPECT_TRUE(source.IsPaused());
    ASSERT_TRUE(WebPreview::Restore(Target, nullptr, scene, bytes, paused, Error)) << Error;
    EXPECT_TRUE(paused); // The receiving toolbar owns this pause.
    EXPECT_FALSE(target.IsPaused());
}

TEST_F(PreviewGameplayTests, WebTransferRejectsWrongPathChangedSceneAndDamagedRecordsWithoutMutation)
{
    TestUtils::ScopedTempDir folder{TestUtils::MakeUniqueTempDirectory("WebPreview")};
    const auto scene = folder.Path() / "First.scene";
    const auto other = folder.Path() / "Second.scene";
    ASSERT_TRUE(std::ofstream(scene) << "saved");
    ASSERT_TRUE(std::ofstream(other) << "saved");
    auto& target = Target.GetSimulationClock();
    target.Resume(PauseSource::Editor);
    std::string bytes;
    bool paused = false;
    ASSERT_TRUE(WebPreview::Capture(Source, nullptr, scene, bytes, Error)) << Error;
    EXPECT_FALSE(WebPreview::Restore(Target, nullptr, other, bytes, paused, Error));
    EXPECT_FALSE(WebPreview::Restore(Target, nullptr, scene, "{", paused, Error));
    auto damaged = nlohmann::json::parse(bytes);
    damaged["gameplay"]["entities"]["b"]["basis"] = 0;
    EXPECT_FALSE(WebPreview::Restore(Target, nullptr, scene, damaged.dump(), paused, Error));
    ASSERT_TRUE(std::ofstream(scene) << "changed");
    EXPECT_FALSE(WebPreview::Restore(Target, nullptr, scene, bytes, paused, Error));
    std::filesystem::remove(scene);
    EXPECT_FALSE(WebPreview::Restore(Target, nullptr, scene, bytes, paused, Error));
    EXPECT_FALSE(WebPreview::Capture(Source, nullptr, scene, bytes, Error));
    EXPECT_TRUE(bytes.empty());
    EXPECT_FALSE(paused);
    EXPECT_FALSE(target.IsPaused());
    EXPECT_EQ(target.GetTick(), 0u);
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 7);
}

TEST_F(PreviewGameplayTests, MapsReorderedEntitiesAndPreservesGamePause)
{
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    State = nlohmann::json::parse(State.dump());
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 3.125);
    EXPECT_EQ(Target.GetComponent<Components::Transform>(B)->Position.X, 60000001.25);
    auto& clock = Target.GetSimulationClock();
    EXPECT_EQ(clock.GetTick(), 4567890123ull);
    EXPECT_EQ(clock.GetTimeScale(), .75);
    clock.Resume(PauseSource::Editor);
    EXPECT_TRUE(clock.IsPaused());
    clock.Resume(PauseSource::Game);
    EXPECT_FALSE(clock.IsPaused());
}

TEST_F(PreviewGameplayTests, MatchesTemplatePhysicsSettingsWithoutInventingATransform)
{
    const auto settings = [](ECS::World& world)
    {
        const auto id = world.CreateEntity();
        world.AddComponentImmediate(id, Components::SceneEntityTag{"physics_settings"});
        world.AddComponentImmediate(id, Components::PhysicsWorldSettingsComponent{});
        return id;
    };
    const auto source = settings(Source);
    const auto target = settings(Target);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    State = nlohmann::json::parse(State.dump());
    auto& row = State.at("entities").at("physics_settings");
    ASSERT_TRUE(row.at("position").is_null());
    ASSERT_TRUE(row.at("basis").is_null());
    row["position"] = {0, 0, 0};
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 7);
    row["position"] = nullptr;
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_FALSE(Target.HasComponent<Components::Transform>(target));
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 3.125);
    Target.AddComponentImmediate(target, Components::Transform{});
    EXPECT_FALSE(Restore());
    Source.AddComponentImmediate(source, Components::MovingPlatform{});
    EXPECT_FALSE(CapturePreviewGameplay(Source, nullptr, State, Error));
    EXPECT_EQ(Error, "Missing transform on physics_settings");
}

TEST_F(PreviewGameplayTests, RefusesAnUnpausedEditorEvenWhenTheGamePausedItself)
{
    Source.GetSimulationClock().Resume(PauseSource::Editor);
    EXPECT_FALSE(CapturePreviewGameplay(Source, nullptr, State, Error));
}

TEST_F(PreviewGameplayTests, RejectsInvalidLastRecordBeforeChangingAnyPoseOrClock)
{
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    auto valid = State;
    State["entities"]["b"]["basis"][8] = 1.0e120;
    EXPECT_FALSE(Restore());
    State = valid;
    State["entities"]["b"]["position"][0] = false;
    EXPECT_FALSE(Restore());
    State = valid;
    State["schema"] = 2;
    EXPECT_FALSE(Restore());
    State = valid;
    State["tick"] = -1;
    EXPECT_FALSE(Restore());
    State = valid;
    State["entities"].erase("b");
    EXPECT_FALSE(Restore());
    State = valid;
    Target.GetSimulationClock().SetFixedDeltaSeconds(.05);
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 7);
    EXPECT_EQ(Target.GetComponent<Components::Transform>(B)->Position.X, 8);
    EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
}

TEST_F(PreviewGameplayTests, RefusesDuplicateTagsAndDifferentParentLinks)
{
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    Target.AddComponentImmediate(B, Components::Parent{A});
    EXPECT_FALSE(Restore());
    Add(Source, {"a"}, 1);
    EXPECT_FALSE(CapturePreviewGameplay(Source, nullptr, State, Error));
}

TEST_F(PreviewGameplayTests, DoesNotSubstituteAuthoredVelocityForAMissingLiveBody)
{
    auto body = Add(Source, {"actor"}, 8);
    Source.AddComponentImmediate(body, Components::PhysicsBody{});
    EXPECT_FALSE(CapturePreviewGameplay(Source, nullptr, State, Error));
}

TEST_F(PreviewGameplayTests, CollectedObjectsStayHiddenAndReactivatedObjectsComeBack)
{
    auto hidden = Add(Source, {"key"}, 1);
    auto target = Add(Target, {"key"}, 1);
    ASSERT_TRUE(Source.SetEntityEnabledImmediate(hidden, false));
    ASSERT_TRUE(Target.SetEntityEnabledImmediate(A, false));
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_TRUE(Target.HasComponent<ECS::Disabled>(target));
    EXPECT_FALSE(Target.HasComponent<ECS::Disabled>(A));
}

TEST_F(PreviewGameplayTests, RestoresComponentSwitchesAndGameplayTagsWithoutChangingUnrelatedValues)
{
    const auto type = ECS::GetComponentTypeId<Components::GameplayTags>();
    Components::GameplayTags progress{};
    ASSERT_TRUE(progress.TryAssign("Quest.DoorOpen Inventory.Keys.Two"));
    Source.AddComponentImmediate(SourceA, progress);
    Source.AddComponentImmediate(SourceB, Components::GameplayTags{});
    Target.AddComponentImmediate(A, Components::GameplayTags{});
    Target.AddComponentImmediate(B, progress);
    ASSERT_TRUE(Source.SetComponentEnabledImmediate(SourceA, type, false));
    ASSERT_TRUE(Source.SetEntityEnabledImmediate(SourceA, false));
    ASSERT_TRUE(Target.SetComponentEnabledImmediate(B, type, false));
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    State = nlohmann::json::parse(State.dump());
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_TRUE(Target.HasComponent<ECS::Disabled>(A));
    EXPECT_FALSE(Target.IsComponentEnabled(A, type));
    EXPECT_TRUE(Target.IsComponentEnabled(B, type));
    EXPECT_TRUE(Target.GetComponent<Components::GameplayTags>(A)->Contains("Quest.DoorOpen", true));
    EXPECT_TRUE(Target.GetComponent<Components::GameplayTags>(A)->Contains("Inventory.Keys"));
    EXPECT_FALSE(Target.GetComponent<Components::GameplayTags>(B)->Contains("Quest"));
    ASSERT_TRUE(Restore()) << Error;
}

TEST_F(PreviewGameplayTests, RejectsIncompatibleComponentSwitchesOrCorruptTagsBeforeWritingAnyRow)
{
    Components::GameplayTags tags{};
    ASSERT_TRUE(tags.TryAdd("Race.Lap1"));
    Source.AddComponentImmediate(SourceA, tags);
    Source.AddComponentImmediate(SourceB, tags);
    Target.AddComponentImmediate(A, Components::GameplayTags{});
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    EXPECT_FALSE(Restore());
    Target.AddComponentImmediate(B, Components::GameplayTags{});
    const auto valid = State;
    auto& row = State["entities"]["b"];
    row["switches"]["UnknownComponent"] = false;
    EXPECT_FALSE(Restore());
    row = valid.at("entities").at("b");
    row["switches"] = nlohmann::json::object();
    EXPECT_FALSE(Restore());
    row = valid.at("entities").at("b");
    row["gameplayTags"] = "Bad..Tag";
    EXPECT_FALSE(Restore());
    row["gameplayTags"] = "Race.Lap1 Race.Lap1";
    EXPECT_FALSE(Restore());
    row["gameplayTags"] = std::string(256, 'x');
    EXPECT_FALSE(Restore());
    State = valid;
    const auto originalExtensions = State.at("extensions");
    for (const size_t length : {0, 1, 2, 3, 4, 6, 8, 14})
    {
        State["extensions"] = originalExtensions;
        UseEarlierFormat(length);
        EXPECT_FALSE(Restore()) << length;
    }
    State["extensions"] = originalExtensions;
    std::swap(State["extensions"][9], State["extensions"][10]);
    EXPECT_FALSE(Restore());
    State["extensions"] = originalExtensions;
    State["extensions"].push_back("unsupported");
    EXPECT_FALSE(Restore());
    EXPECT_FALSE(Target.GetComponent<Components::GameplayTags>(A)->Contains("Race"));
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 7);
    EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
}

TEST_F(PreviewGameplayTests, OlderSnapshotKeepsReceiverSwitchesTagsAndClipState)
{
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    State.erase("extensions");
    for (auto& row : State.at("entities"))
        row.erase("switches");
    const auto type = ECS::GetComponentTypeId<Components::GameplayTags>();
    Components::GameplayTags tags{};
    ASSERT_TRUE(tags.TryAdd("Waiting"));
    Target.AddComponentImmediate(A, tags);
    ASSERT_TRUE(Target.SetComponentEnabledImmediate(A, type, false));
    Components::AnimatorRef clip{};
    clip.Speed = .25f;
    Target.AddComponentImmediate(B, clip);
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_FALSE(Target.IsComponentEnabled(A, type));
    EXPECT_TRUE(Target.GetComponent<Components::GameplayTags>(A)->Contains("Waiting"));
    EXPECT_EQ(Target.GetComponent<Components::AnimatorRef>(B)->Speed, .25f);
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 3.125);
}

using Clips = Engine::Renderer::ClipStore;

uint32 RegisterClip(const GUID& guid, float duration)
{
    auto clip = MakeShared<AnimationClip>(guid, "preview.anim");
    clip->SetChannelsAndDurationForTest({}, duration);
    return Clips::Instance().RegisterRuntimeClip(guid, clip);
}

TEST_F(PreviewGameplayTests, RemapsClipCrossfadeAndPlaybackSectionByGuid)
{
    const auto from = GUID::Generate();
    const auto to = GUID::Generate();
    Components::AnimatorRef outgoing{};
    outgoing.ClipIndex = RegisterClip(from, 3);
    outgoing.Time = 1.25f;
    outgoing.CrossFadeSeconds(RegisterClip(to, 5), .5f);
    outgoing.BlendTime = .125f;
    outgoing.Time = 2.25f;
    outgoing.SectionStart = 2;
    outgoing.SectionEnd = 4;
    outgoing.Speed = .75f;
    outgoing.Flags = Components::AnimatorRef::kFlag_Loop | Components::AnimatorRef::kFlag_Paused |
                     Components::AnimatorRef::kFlag_Section;
    Source.AddComponentImmediate(SourceB, outgoing);
    Target.AddComponentImmediate(B, Components::AnimatorRef{});
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    State = nlohmann::json::parse(State.dump());
    Clips::Instance().ClearForTest();
    const auto incomingIndex = RegisterClip(to, 5);
    const auto previousIndex = RegisterClip(from, 3);
    ASSERT_NE(incomingIndex, outgoing.ClipIndex);
    ASSERT_TRUE(Restore()) << Error;
    const auto* result = Target.GetComponent<Components::AnimatorRef>(B);
    EXPECT_EQ(result->ClipIndex, incomingIndex);
    EXPECT_EQ(result->PrevClipIndex, previousIndex);
    EXPECT_EQ(result->Time, 2.25f);
    EXPECT_EQ(result->PrevTime, 1.25f);
    EXPECT_EQ(result->Speed, .75f);
    EXPECT_EQ(result->BlendAlpha(), .25f);
    EXPECT_TRUE(result->IsSectionPlayback());
    EXPECT_EQ(result->SectionStart, 2);
    EXPECT_EQ(result->SectionEnd, 4);
    EXPECT_TRUE(result->IsLooping());
    EXPECT_TRUE(result->IsPaused());
}

TEST_F(PreviewGameplayTests, RefusesMissingOrChangedClipsAndInvalidCrossfadesBeforeWriting)
{
    const auto guid = GUID::Generate();
    Components::AnimatorRef clip{};
    clip.ClipIndex = RegisterClip(guid, 3);
    Source.AddComponentImmediate(SourceB, clip);
    Target.AddComponentImmediate(B, Components::AnimatorRef{});
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    const auto valid = State;
    State["entities"]["b"]["clip"]["speed"] = -1;
    EXPECT_FALSE(Restore());
    State = valid;
    State["entities"]["b"]["clip"]["blendTime"] = .25f;
    EXPECT_FALSE(Restore());
    State = valid;
    State["entities"]["b"]["clip"]["flags"] = 4294967296ull;
    EXPECT_FALSE(Restore());
    State = valid;
    Clips::Instance().ClearForTest();
    EXPECT_FALSE(Restore());
    RegisterClip(guid, 7);
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetComponent<Components::Transform>(A)->Position.X, 7);
    EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
    Clips::Instance().ClearForTest();
    EXPECT_FALSE(CapturePreviewGameplay(Source, nullptr, State, Error));
}

TEST_F(PreviewGameplayTests, RestoresPlatformProgressAndRetainsTheLocalPathHandle)
{
    auto deck = Add(Source, {"deck"}, 7);
    auto receiver = Add(Target, {"deck"}, 0);
    auto path = Add(Source, {"rail"}, 5);
    Add(Target, {"extra"}, 1);
    auto localPath = Add(Target, {"rail"}, 5);
    Add(Source, {"extra"}, 1);
    ASSERT_NE(path, localPath);
    Components::MovingPlatform source{};
    source.path = path;
    source.distance = 6.25f;
    source.direction = -1;
    source.pauseRemaining = .25f;
    Source.AddComponentImmediate(deck, source);
    Components::MovingPlatform target{};
    target.path = localPath;
    Target.AddComponentImmediate(receiver, target);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    auto& encoded = State["entities"]["deck"]["platform"];
    encoded["path"] = "extra";
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetComponent<Components::MovingPlatform>(receiver)->distance, 0);
    encoded["path"] = "rail";
    ASSERT_TRUE(Restore()) << Error;
    const auto* resumed = Target.GetComponent<Components::MovingPlatform>(receiver);
    EXPECT_EQ(resumed->path, localPath);
    EXPECT_EQ(resumed->distance, 6.25f);
    EXPECT_EQ(resumed->direction, -1);
    EXPECT_EQ(resumed->pauseRemaining, .25f);
}

TEST_F(PreviewGameplayTests, RestoresInterpolationPhaseWithoutAdvancingOrReplayingTheWarmupFrame)
{
    auto& from = Source.GetSimulationClock();
    auto& to = Target.GetSimulationClock();
    from.Resume(PauseSource::Editor);
    from.Resume(PauseSource::Game);
    from.SetTimeScale(1);
    const auto step = from.GetFixedDeltaSeconds();
    from.Advance(.75 * step);
    from.Pause(PauseSource::Editor);
    to.SetMaxStepsPerFrame(2);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    State["alpha"] = 1;
    EXPECT_FALSE(Restore());
    EXPECT_EQ(to.GetTick(), 0u);
    EXPECT_EQ(to.GetAlpha(), 0);
    State["alpha"] = .75;
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_TRUE(to.IsPaused());
    EXPECT_EQ(to.GetAlpha(), .75f);
    EXPECT_EQ(to.GetMaxStepsPerFrame(), 2u);
    EXPECT_EQ(to.GetTick(), from.GetTick());
    EXPECT_FALSE(to.BeginStep());
    to.Resume(PauseSource::Editor);
    to.Advance(.25 * step);
    EXPECT_TRUE(to.BeginStep());
    EXPECT_EQ(to.GetTick(), from.GetTick() + 1);
    EXPECT_FALSE(to.BeginStep());

    from.SetFixedDeltaSeconds(1);
    from.Resume(PauseSource::Editor);
    from.Advance(.25);
    from.Advance(.25);
    from.Pause(PauseSource::Editor);
    to.Pause(PauseSource::Editor);
    to.SetFixedDeltaSeconds(1);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_EQ(to.GetAlpha(), from.GetAlpha());
}

TEST_F(PreviewGameplayTests, CameraLayerMasksAreExactAndLegacyViewsKeepTheirOwnMasks)
{
    Components::Camera camera{};
    camera.VisibleLayers.Bits = 0x80000001u;
    camera.VolumeLayers.Bits = 0;
    Source.AddComponentImmediate(SourceA, camera);
    camera.VisibleLayers.Bits = 3;
    camera.VolumeLayers.Bits = 9;
    Target.AddComponentImmediate(A, camera);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    const auto packet = nlohmann::json::parse(State.dump());
    State["entities"]["a"]["camera"]["volumeLayers"] = -1;
    EXPECT_FALSE(Restore());
    State = packet;
    State["entities"]["a"]["camera"]["visibleLayers"] = 1ull << 32;
    EXPECT_FALSE(Restore());
    State = packet;
    UseEarlierFormat(12);
    EXPECT_FALSE(Restore());
    State["entities"]["a"]["camera"].erase("visibleLayers");
    State["entities"]["a"]["camera"].erase("volumeLayers");
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_EQ(Target.GetComponent<Components::Camera>(A)->VisibleLayers.Bits, 3u);
    EXPECT_EQ(Target.GetComponent<Components::Camera>(A)->VolumeLayers.Bits, 9u);
    State = packet;
    ASSERT_TRUE(Restore()) << Error;
    EXPECT_EQ(Target.GetComponent<Components::Camera>(A)->VisibleLayers.Bits, 0x80000001u);
    EXPECT_EQ(Target.GetComponent<Components::Camera>(A)->VolumeLayers.Bits, 0u);
}

TEST_F(PreviewGameplayTests, TransfersLensAndLightValuesButKeepsLocalResourceIds)
{
    Components::Camera camera{};
    camera.FovY = 38;
    camera.NearZ = .3f;
    camera.FarZ = 250;
    camera.FocusDistance = 11;
    camera.ExposureCompensation = -.75f;
    Source.AddComponentImmediate(SourceA, camera);
    camera.FovY = 90;
    camera.PostProcessProfileId = 42;
    Target.AddComponentImmediate(A, camera);
    Components::Light lamp{};
    lamp.Type = Components::LightType::Point;
    lamp.Color[1] = .25f;
    lamp.Intensity = 4;
    lamp.Range = 9;
    lamp.CastsShadows = true;
    Source.AddComponentImmediate(SourceB, lamp);
    lamp.Color[1] = 1;
    lamp.Intensity = 1;
    lamp.CastsShadows = false;
    lamp.LightFunctionId = 7;
    Target.AddComponentImmediate(B, lamp);
    ASSERT_TRUE(CapturePreviewGameplay(Source, nullptr, State, Error)) << Error;
    const auto packet = nlohmann::json::parse(State.dump());
    State["entities"]["b"]["light"]["color"][2] = "bad";
    EXPECT_FALSE(Restore());
    State = packet;
    State["entities"]["b"]["light"]["type"] = 2;
    EXPECT_FALSE(Restore());
    State = packet;
    State["entities"]["a"]["camera"]["near"] = 300;
    EXPECT_FALSE(Restore());
    State = packet;
    State["entities"]["b"].erase("light");
    EXPECT_FALSE(Restore());
    State = packet;
    UseEarlierFormat(7);
    EXPECT_FALSE(Restore());
    EXPECT_EQ(Target.GetComponent<Components::Camera>(A)->FovY, 90);
    EXPECT_EQ(Target.GetComponent<Components::Light>(B)->Intensity, 1);
    EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);
    State = packet;
    ASSERT_TRUE(Restore()) << Error;
    const auto* view = Target.GetComponent<Components::Camera>(A);
    EXPECT_EQ(view->FovY, 38);
    EXPECT_EQ(view->ExposureCompensation, -.75f);
    EXPECT_EQ(view->PostProcessProfileId, 42u);
    const auto* light = Target.GetComponent<Components::Light>(B);
    EXPECT_EQ(light->Intensity, 4);
    EXPECT_EQ(light->Color[1], .25f);
    EXPECT_TRUE(light->CastsShadows);
    EXPECT_EQ(light->LightFunctionId, 7u);
}

TEST_F(PreviewGameplayTests, PendingForcesReplaceWarmupOnceAndAdvanceLikeTheSource)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    Physics::PhysicsWorld source(settings, nullptr), target(settings, nullptr);
    auto create = [](Physics::PhysicsWorld& physics, ECS::World& world, ECS::EntityHandle entity)
    {
        Physics::BodySettings spawn{};
        spawn.shape = physics.CreateShape(Physics::SphereShapeDef{.5f});
        spawn.userData = entity.Bits();
        spawn.gravityScale = 0;
        Components::PhysicsBody body{};
        body.shape = spawn.shape;
        body.body = physics.CreateBody(spawn);
        body.initialized = true;
        world.AddComponentImmediate(entity, body);
        return body.body;
    };
    const auto original = create(source, Source, SourceB);
    const auto copy = create(target, Target, B);
    ASSERT_TRUE(source.IsBodyValid(original) && target.IsBodyValid(copy));
    source.AddForce(original, {6, 0, 0});
    source.AddForceAtPosition(original, {0, 3, 0}, {2, 0, 0});
    source.AddTorque(original, {0, 0, -2});
    target.AddForce(copy, {-9, 0, 0});
    target.AddTorque(copy, {0, 0, 42});
    ASSERT_TRUE(CapturePreviewGameplay(Source, &source, State, Error)) << Error;
    const auto packet = nlohmann::json::parse(State.dump());
    const auto& pending = packet.at("entities").at("b").at("body").at("pending");
    EXPECT_EQ(pending.at("force"), nlohmann::json({6, 3, 0}));
    EXPECT_EQ(pending.at("torque"), nlohmann::json({0, 0, 4}));

    State["entities"]["b"]["body"]["pending"]["force"] = {1, 2};
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    State = packet;
    State["entities"]["b"]["body"]["pending"]["torque"][2] = 1e100;
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    State = packet;
    State["entities"]["b"]["body"].erase("pending");
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    Vector3 force, torque;
    ASSERT_TRUE(target.ReadPendingForces(copy, force, torque));
    EXPECT_EQ(force.x, -9);
    EXPECT_EQ(torque.z, 42);
    EXPECT_EQ(Target.GetSimulationClock().GetTick(), 0u);

    State = packet;
    UseEarlierFormat(10);
    EXPECT_FALSE(RestorePreviewGameplay(Target, &target, State, Error));
    State["entities"]["b"]["body"].erase("pending");
    ASSERT_TRUE(RestorePreviewGameplay(Target, &target, State, Error)) << Error;
    ASSERT_TRUE(target.ReadPendingForces(copy, force, torque));
    EXPECT_EQ(force.x, 0);
    EXPECT_EQ(torque.z, 0);
    for (int attempt = 0; attempt < 2; ++attempt)
        ASSERT_TRUE(RestorePreviewGameplay(Target, &target, packet, Error)) << Error;
    ASSERT_TRUE(target.ReadPendingForces(copy, force, torque));
    EXPECT_EQ(force.x, 6);
    EXPECT_EQ(torque.z, 4);
    for (int step = 0; step < 2; ++step)
    {
        source.Step(1.f / 60.f);
        target.Step(1.f / 60.f);
        ASSERT_TRUE(target.ReadPendingForces(copy, force, torque));
        EXPECT_EQ(force.x, 0);
        EXPECT_EQ(torque.z, 0);
        EXPECT_GT(target.GetLinearVelocity(copy).x, 0);
        EXPECT_GT(target.GetAngularVelocity(copy).z, 0);
        EXPECT_FLOAT_EQ(target.GetLinearVelocity(copy).x, source.GetLinearVelocity(original).x);
        EXPECT_FLOAT_EQ(target.GetLinearVelocity(copy).y, source.GetLinearVelocity(original).y);
        EXPECT_FLOAT_EQ(target.GetAngularVelocity(copy).z, source.GetAngularVelocity(original).z);
    }
}

TEST_F(PreviewGameplayTests, RebindsLiveBodyAndCharacterWithoutSharingHandles)
{
    if (!Physics::IsPhysicsBackendAvailable(Physics::PhysicsBackend::Jolt))
        GTEST_SKIP() << "The physics backend is unavailable.";
    Physics::PhysicsWorldSettings settings{};
    settings.backend = Physics::PhysicsBackend::Jolt;
    settings.numThreads = 1;
    Physics::PhysicsWorld physics(settings, nullptr);
    Physics::BodySettings box{};
    box.shape = physics.CreateShape(Physics::BoxShapeDef{Vector3(.5f, .5f, .5f)});
    box.motionType = Physics::MotionType::Dynamic;
    box.position.X = 11;
    auto sourceBox = Add(Source, {"ball"}, 11);
    auto targetBox = Add(Target, {"ball"}, 22);
    Components::PhysicsBody body{};
    body.initialized = true;
    body.body = physics.CreateBody(box);
    ASSERT_TRUE(physics.IsBodyValid(body.body));
    physics.SetLinearVelocity(body.body, Vector3(3, 0, 0));
    physics.SetAngularVelocity(body.body, Vector3(0, 2, 0));
    body.hasPrevPhysicsTransform = true;
    body.prevPhysicsTransform.position.X = 10.5;
    body.prevPhysicsTransform.rotation = Quaternion(0, 0, 1, 0);
    Source.AddComponentImmediate(sourceBox, body);
    body.prevPhysicsTransform.position.X = 21;
    box.position.X = 22;
    body.body = physics.CreateBody(box);
    ASSERT_TRUE(physics.IsBodyValid(body.body));
    body.hasPrevPhysicsTransform = body.WritebackRecord.Valid = true;
    Target.AddComponentImmediate(targetBox, body);

    auto player = Add(Source, {"player"}, 34);
    auto replica = Add(Target, {"player"}, 45);
    Components::CharacterController controller{};
    Physics::CharacterSettings character{};
    character.position.X = 34;
    controller.initialized = true;
    controller.character = physics.CreateCharacter(character);
    ASSERT_TRUE(physics.IsCharacterValid(controller.character));
    controller.desiredVelocityY = 3;
    physics.SetCharacterLinearVelocity(controller.character, Vector3(0, 1, 0));
    controller.hasAnimationDisplacement = true;
    controller.animationDisplacementZ = .375f;
    Source.AddComponentImmediate(player, controller);
    controller.hasAnimationDisplacement = false;
    controller.animationDisplacementZ = 0;
    character.position.X = 45;
    controller.character = physics.CreateCharacter(character);
    ASSERT_TRUE(physics.IsCharacterValid(controller.character));
    controller.desiredVelocityY = 0;
    Target.AddComponentImmediate(replica, controller);

    ASSERT_TRUE(CapturePreviewGameplay(Source, &physics, State, Error)) << Error;
    auto packet = nlohmann::json::parse(State.dump());
    packet["entities"]["ball"]["body"]["previous"]["rotation"] = {1, 1, 0, 0};
    EXPECT_FALSE(RestorePreviewGameplay(Target, &physics, packet, Error));
    packet = State;
    packet["entities"]["player"]["character"]["displacement"] = {0, 1};
    EXPECT_FALSE(RestorePreviewGameplay(Target, &physics, packet, Error));
    EXPECT_EQ(Target.GetComponent<Components::PhysicsBody>(targetBox)->prevPhysicsTransform.position.X, 21);
    packet = State;
    packet["entities"]["ball"]["body"]["rotation"] = {0, 0, 0, 0};
    EXPECT_FALSE(RestorePreviewGameplay(Target, &physics, packet, Error));
    EXPECT_EQ(physics.GetBodyTransform(body.body).position.X, 22);
    EXPECT_EQ(physics.GetCharacterTransform(controller.character).position.X, 45);
    TestUtils::ScopedTempDir folder{TestUtils::MakeUniqueTempDirectory("WebPhysics")};
    const auto scene = folder.Path() / "Bodies.scene";
    ASSERT_TRUE(std::ofstream(scene) << "bodies");
    std::string bytes;
    bool paused = false;
    ASSERT_TRUE(WebPreview::Capture(Source, &physics, scene, bytes, Error)) << Error;
    ASSERT_TRUE(WebPreview::Restore(Target, &physics, scene, bytes, paused, Error)) << Error;
    EXPECT_TRUE(paused);
    EXPECT_EQ(physics.GetBodyTransform(body.body).position.X, 11);
    EXPECT_EQ(physics.GetLinearVelocity(body.body).x, 3);
    EXPECT_EQ(physics.GetAngularVelocity(body.body).y, 2);
    const auto* restored = Target.GetComponent<Components::PhysicsBody>(targetBox);
    EXPECT_TRUE(restored->hasPrevPhysicsTransform);
    EXPECT_EQ(restored->prevPhysicsTransform.position.X, 10.5);
    EXPECT_EQ(restored->prevPhysicsTransform.rotation.GetGLM().y, 1);
    EXPECT_TRUE(Target.GetComponent<Components::CharacterController>(replica)->hasAnimationDisplacement);
    EXPECT_EQ(Target.GetComponent<Components::CharacterController>(replica)->animationDisplacementZ, .375f);
    EXPECT_FALSE(Target.GetComponent<Components::PhysicsBody>(targetBox)->WritebackRecord.Valid);
    EXPECT_EQ(physics.GetCharacterTransform(controller.character).position.X, 34);
    EXPECT_EQ(physics.GetCharacterLinearVelocity(controller.character).y, 1);
    EXPECT_EQ(Target.GetComponent<Components::CharacterController>(replica)->desiredVelocityY, 3);
    UseEarlierFormat(7);
    State["entities"]["ball"]["body"].erase("pending");
    State["entities"]["ball"]["body"].erase("previous");
    State["entities"]["player"]["character"].erase("displacement");
    ASSERT_TRUE(RestorePreviewGameplay(Target, &physics, State, Error)) << Error;
    EXPECT_FALSE(Target.GetComponent<Components::PhysicsBody>(targetBox)->hasPrevPhysicsTransform);
    EXPECT_FALSE(Target.GetComponent<Components::CharacterController>(replica)->hasAnimationDisplacement);
    EXPECT_EQ(Target.GetComponent<Components::CharacterController>(replica)->animationDisplacementZ, 0);
}
} // namespace
} // namespace GameEngine::Editor
