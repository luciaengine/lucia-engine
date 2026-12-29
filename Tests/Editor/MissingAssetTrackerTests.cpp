// The missing-asset tracker queues one rescan per frame for a changed-file batch that names a GUID
// the scene references or a deleted file, and notifies only when the set of missing assets changed.
// Play and Stop walk no scene, unless a scan ran during Play. A built-in primitive mesh or material is never missing.

#include <gtest/gtest.h>

#include "AssetCore/Asset.h"
#include "AssetCore/AssetTypes.h"
#include "AssetCore/GUID.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Assets/ModelAsset.h"
#include "Components/GameLogicGraphRef.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/RuntimeOnlyEntity.h"
#include "Components/SceneEntityTag.h"
#include "Core/DeferredActionQueue.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "Editor/Hierarchy/HierarchyEnableState.h"
#include "EditorChangeNotifications.h"
#include "EditorContext.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/MeshGPURegistry.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "MissingAssetTracker.h"
#include "PlayMode/PlayModeManager.h"
#include "Rendering/Materials/MaterialDocument.h"
#include "SharedHeadlessDevice.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

using namespace GameEngine;

namespace
{

EngineCore& StartedEngine()
{
    EngineCore& engine = EngineCore::GetInstance();
    if (!engine.IsInitialized())
    {
        ApplicationConfig config{};
        config.AssetDirectory = ".";
        config.WorkspaceDirectory = ".";
        config.EnableEditor = true;
        EXPECT_TRUE(engine.Initialize(config));
    }
    return engine;
}

// A graph in the registry, with no file behind it: the tracker reads metadata only.
GUID RegisterGraph(AssetRegistry& registry, const std::string& name)
{
    AssetMetadata meta{};
    meta.Guid = GUID::Generate();
    meta.Type = AssetType::Graph;
    meta.Name = name;
    meta.Extension = ".graph";
    meta.Path = registry.GetAssetRoot() / "Graphs" / (name + ".graph");
    EXPECT_TRUE(registry.RegisterAssetMetadata(meta));
    return meta.Guid;
}

ECS::EntityHandle AddReferrer(ECS::World& world, const GUID& graph)
{
    Components::GameLogicGraphRef reference{};
    reference.graphGuid = Components::AssetRef<AssetType::Graph>(graph);
    const ECS::EntityHandle referrer = world.CreateEntity();
    world.AddComponentImmediate(referrer, reference);
    return referrer;
}

// A scene with one entity that references `graph`, and a tracker bound to it after one scan.
struct ScannedScene
{
    ECS::World World;
    ECS::EntityHandle ReferencingEntity{};
    DeferredActionQueue PreUiActions;
    Editor::EditorChangeNotifications Changes;
    EditorContext Context{};
    MissingAssetTracker Tracker;
    ECS::EntityHandle Referrer{};
    int Notifications = 0;
    MissingAssetTracker::Subscription Subscription;

    ScannedScene(AssetManager& assets, const GUID& graph)
    {
        Referrer = AddReferrer(World, graph);
        ReferencingEntity = Referrer;
        Context.World = &World;
        Context.Assets = &assets;
        Context.ChangeNotifications = &Changes;
        Tracker.Bind(&Context, &PreUiActions);
        Tracker.RescanActive();
        Subscription = Tracker.AddListener([this]() { ++Notifications; });
    }
};

// The play-mode manager on `scene`'s world: Play and Stop as the toolbar runs them.
struct PlaySession
{
    Editor::UndoRedoService Undo;
    Editor::PlayModeManager PlayMode;

    explicit PlaySession(ScannedScene& scene) { Attach(scene); }

    // `resolveManagedHooks` binds the managed Play hooks in place of the script runtime.
    PlaySession(ScannedScene& scene, Editor::PlayModeManager::ManagedHookResolver resolveManagedHooks)
        : PlayMode(&Editor::ReadScriptBuildSnapshot, std::move(resolveManagedHooks))
    {
        Attach(scene);
    }

    void Attach(ScannedScene& scene)
    {
        PlayMode.SetUndoRedo(&Undo);
        PlayMode.SetChangeNotifications(&scene.Changes);
        PlayMode.SetWorld(&scene.World);
    }
};

// Managed Play hooks that do nothing and report success, as a game with no start code.
int32_t ManagedHookSucceeds()
{
    return 0;
}

int32_t ManagedTickSucceeds(float)
{
    return 0;
}

Editor::PlayModeManager::ManagedPlayModeHooks BoundManagedHooks()
{
    Editor::PlayModeManager::ManagedPlayModeHooks hooks;
    hooks.Enter = reinterpret_cast<void*>(&ManagedHookSucceeds);
    hooks.Exit = reinterpret_cast<void*>(&ManagedHookSucceeds);
    hooks.Tick = reinterpret_cast<void*>(&ManagedTickSucceeds);
    return hooks;
}

} // namespace

TEST(MissingAssetTrackerTests, ABatchOfUnreferencedFilesNeitherRescansNorNotifies)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    ScannedScene scene(assets, RegisterGraph(assets.GetRegistry(), "Patrol"));
    const uint32_t version = scene.Tracker.GetVersion();

    const GUID unrelated = RegisterGraph(assets.GetRegistry(), "Unrelated");
    assets.FilesChanged.Invoke(std::span<const GUID>(&unrelated, 1));
    scene.PreUiActions.FlushOnce();

    EXPECT_EQ(scene.Notifications, 0);
    EXPECT_EQ(scene.Tracker.GetVersion(), version) << "an unrelated batch does not walk the scene";
}

TEST(MissingAssetTrackerTests, RemovingAReferencedAssetNotifiesOnce)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    const GUID graph = RegisterGraph(assets.GetRegistry(), "Guard");
    ScannedScene scene(assets, graph);

    assets.GetRegistry().UnregisterAsset(graph);
    assets.FilesChanged.Invoke(std::span<const GUID>(&graph, 1));
    scene.PreUiActions.FlushOnce();
    assets.FilesChanged.Invoke(std::span<const GUID>(&graph, 1));
    scene.PreUiActions.FlushOnce();

    EXPECT_EQ(scene.Notifications, 1) << "the second batch leaves the missing set as it is";
    EXPECT_TRUE(scene.Tracker.IsAssetMissing(graph));
}

TEST(MissingAssetTrackerTests, TwoBatchesInOneFrameRescanOnce)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    const GUID graph = RegisterGraph(assets.GetRegistry(), "Sentry");
    ScannedScene scene(assets, graph);
    const uint32_t version = scene.Tracker.GetVersion();

    assets.GetRegistry().UnregisterAsset(graph);
    assets.FilesChanged.Invoke(std::span<const GUID>(&graph, 1));
    assets.FilesChanged.Invoke(std::span<const GUID>(&graph, 1));
    EXPECT_EQ(scene.Tracker.GetVersion(), version) << "the rescan waits for the frame's queue";
    scene.PreUiActions.FlushOnce();

    EXPECT_EQ(scene.Tracker.GetVersion(), version + 1);
    EXPECT_EQ(scene.Notifications, 1);
}

TEST(MissingAssetTrackerTests, AReferenceAddedAfterTheScanIsFoundWhenItsAssetIsDeleted)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    ScannedScene scene(assets, RegisterGraph(assets.GetRegistry(), "Watch"));

    // A reference assigned in the Inspector changes no world structure, so no rescan runs.
    const GUID assigned = RegisterGraph(assets.GetRegistry(), "Assigned");
    AddReferrer(scene.World, assigned);

    assets.GetRegistry().UnregisterAsset(assigned);
    assets.FilesChanged.Invoke(std::span<const GUID>(&assigned, 1));
    scene.PreUiActions.FlushOnce();

    EXPECT_EQ(scene.Notifications, 1);
    EXPECT_TRUE(scene.Tracker.IsAssetMissing(assigned));
}

TEST(MissingAssetTrackerTests, EntityEnableChangesDoNotRescanReferences)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    const GUID graph = RegisterGraph(assets.GetRegistry(), "Toggle");
    ScannedScene scene(assets, graph);
    Editor::EditorChangeNotifications notifications;
    const auto subscription = notifications.SubscribeWorldStructureChanged(
        [&tracker = scene.Tracker](const Editor::EditorChangeNotifications::WorldStructureChangedEvent& event)
        {
            tracker.OnWorldStructureChanged(event);
        });
    Editor::UndoRedoService undo;
    const ECS::Entity entity(&scene.World, scene.ReferencingEntity);
    const ECS::EntityHandle targets[] = {scene.ReferencingEntity};
    const uint32_t version = scene.Tracker.GetVersion();

    Editor::CommitEntityEnabledToggle(scene.World, &undo, &notifications, targets, false);
    EXPECT_FALSE(entity.IsEnabled());
    EXPECT_EQ(scene.Tracker.GetVersion(), version);

    undo.Undo();
    EXPECT_TRUE(entity.IsEnabled());
    EXPECT_EQ(scene.Tracker.GetVersion(), version);

    undo.Redo();
    EXPECT_FALSE(entity.IsEnabled());
    EXPECT_EQ(scene.Tracker.GetVersion(), version);

    assets.GetRegistry().UnregisterAsset(graph);
    Editor::NotifyWorldStructure(&notifications, &scene.World);
    EXPECT_EQ(scene.Tracker.GetVersion(), version + 1);
    EXPECT_TRUE(scene.Tracker.IsAssetMissing(graph)) << "the rescan includes disabled entities";
    notifications.Unsubscribe(subscription);
}

TEST(MissingAssetTrackerTests, AStagedReferenceBecomesMissingOnlyAfterPublication)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    ScannedScene scene(assets, RegisterGraph(assets.GetRegistry(), "Visible"));
    const GUID missing = GUID::Generate();
    Components::GameLogicGraphRef reference{};
    reference.graphGuid = Components::AssetRef<AssetType::Graph>(missing);
    const auto staged = scene.World.CreateHandle(reference, ECS::PendingActivation{});

    scene.Tracker.RescanActive();
    EXPECT_FALSE(scene.Tracker.IsAssetMissing(missing));

    scene.World.RemoveComponentImmediate<ECS::PendingActivation>(staged);
    scene.Tracker.RescanActive();
    EXPECT_TRUE(scene.Tracker.IsAssetMissing(missing));
}

// An entity switched off or on keeps its components and so its asset references: the switch, undo
// included, walks no scene. An entity created through the editor walks it once.
TEST(MissingAssetTrackerTests, SwitchingAnEntityWalksNoSceneAndCreatingOneWalksItOnce)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    ScannedScene scene(assets, RegisterGraph(assets.GetRegistry(), "Lookout"));
    const uint32_t version = scene.Tracker.GetVersion();
    Editor::UndoRedoService undo;

    const ECS::EntityHandle switched[] = {scene.Referrer};
    Editor::CommitEntityEnabledToggle(scene.World, &undo, &scene.Changes, switched, false);
    undo.Undo();
    EXPECT_EQ(scene.Tracker.GetVersion(), version) << "a switch rescanned the scene";

    scene.World.CreateEntity();
    Editor::NotifyWorldStructure(&scene.Changes, &scene.World);
    EXPECT_EQ(scene.Tracker.GetVersion(), version + 1) << "a created entity did not rescan the scene once";
}

// Play runs on the scene's world and Stop restores that world: neither walks the scene, and the list
// stays. After Stop a reference added to the scene is found at once.
TEST(MissingAssetTrackerTests, PlayAndStopWalkNoSceneAndKeepTheList)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    const GUID deleted = GUID::Generate();
    ScannedScene scene(assets, deleted);
    ASSERT_TRUE(scene.Tracker.IsAssetMissing(deleted));
    const uint32_t version = scene.Tracker.GetVersion();
    PlaySession session(scene);

    session.PlayMode.EnterPlayMode();
    ASSERT_EQ(session.PlayMode.GetState(), Editor::PlayModeState::Play);
    EXPECT_EQ(scene.Tracker.GetVersion(), version) << "Play walked the scene";
    session.PlayMode.ExitPlayMode();
    ASSERT_EQ(session.PlayMode.GetState(), Editor::PlayModeState::Edit);
    EXPECT_EQ(scene.Tracker.GetVersion(), version) << "Stop walked the scene that it restored";
    EXPECT_EQ(scene.Notifications, 0);
    EXPECT_TRUE(scene.Tracker.IsAssetMissing(deleted));

    const GUID added = GUID::Generate();
    AddReferrer(scene.World, added);
    Editor::NotifyWorldStructure(&scene.Changes, &scene.World);
    EXPECT_EQ(scene.Tracker.GetVersion(), version + 1) << "a reference added after Stop did not rescan the scene once";
    EXPECT_TRUE(scene.Tracker.IsAssetMissing(added));
    EXPECT_EQ(scene.Tracker.GetMissingCount(), 2u) << "the restored scene holds the reference it had before Play";
}

// With the managed Play hooks bound, as in the editor, the start of Play still walks no scene.
TEST(MissingAssetTrackerTests, PlayWithManagedHooksBoundWalksNoScene)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    ScannedScene scene(assets, GUID::Generate());
    const uint32_t version = scene.Tracker.GetVersion();
    PlaySession session(scene, &BoundManagedHooks);

    session.PlayMode.EnterPlayMode();
    ASSERT_EQ(session.PlayMode.GetState(), Editor::PlayModeState::Play);
    EXPECT_EQ(scene.Tracker.GetVersion(), version) << "Play walked the scene";
    session.PlayMode.ExitPlayMode();
}

// A scan that runs during Play reads the Play world, so Stop scans the scene that it restores: an asset
// deleted during Play is listed for the entity that the game destroyed and Stop brought back.
TEST(MissingAssetTrackerTests, StopScansTheRestoredSceneAfterAScanDuringPlay)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    const GUID graph = RegisterGraph(assets.GetRegistry(), "Ambush");
    ScannedScene scene(assets, graph);
    PlaySession session(scene);
    session.PlayMode.EnterPlayMode();
    ASSERT_EQ(session.PlayMode.GetState(), Editor::PlayModeState::Play);

    scene.World.DestroyEntityImmediate(scene.Referrer);
    assets.GetRegistry().UnregisterAsset(graph);
    assets.FilesChanged.Invoke(std::span<const GUID>(&graph, 1));
    scene.PreUiActions.FlushOnce();
    EXPECT_FALSE(scene.Tracker.IsAssetMissing(graph)) << "no entity of the Play world references the deleted asset";

    session.PlayMode.ExitPlayMode();
    ASSERT_EQ(session.PlayMode.GetState(), Editor::PlayModeState::Edit);
    EXPECT_TRUE(scene.Tracker.IsAssetMissing(graph)) << "Stop brought the entity back with its reference";
    EXPECT_EQ(scene.Notifications, 1);
}

// A primitive mesh and the default material are built into the engine and have no row in the registry:
// a scene that uses them misses only the asset that is really gone.
TEST(MissingAssetTrackerTests, BuiltInPrimitiveMeshAndMaterialAreNotMissing)
{
    using Engine::Renderer::PrimitiveGenerator;
    AssetManager& assets = StartedEngine().GetAssetManager();
    const GUID deleted = GUID::Generate();
    ScannedScene scene(assets, deleted);

    const ECS::EntityHandle primitive = scene.World.CreateEntity();
    scene.World.AddComponentImmediate(primitive, PrimitiveGenerator::MakePrimitiveMeshRenderer(
                                                     nullptr, PrimitiveGenerator::CubeGuid(),
                                                     PrimitiveGenerator::DefaultMaterialGuid()));
    scene.Tracker.RescanActive();

    EXPECT_FALSE(scene.Tracker.IsAssetMissing(PrimitiveGenerator::CubeGuid()));
    EXPECT_FALSE(scene.Tracker.IsAssetMissing(PrimitiveGenerator::DefaultMaterialGuid()));
    EXPECT_TRUE(scene.Tracker.IsAssetMissing(deleted));
    EXPECT_EQ(scene.Tracker.GetMissingCount(), 1u);
}

TEST(MissingAssetTrackerTests, RuntimeOnlyEntitiesAreSkipped)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    const GUID realMissing = GUID::Generate();
    const GUID runtimeOnlyMissing = GUID::Generate();
    ScannedScene scene(assets, realMissing);

    const ECS::EntityHandle runtimeEntity = AddReferrer(scene.World, runtimeOnlyMissing);
    scene.World.AddComponentImmediate(runtimeEntity, Components::RuntimeOnlyEntity{.Active = true, .VisibleInHierarchy = true});
    scene.Tracker.RescanActive();

    EXPECT_FALSE(scene.Tracker.IsAssetMissing(runtimeOnlyMissing));
    EXPECT_TRUE(scene.Tracker.IsAssetMissing(realMissing));
    EXPECT_EQ(scene.Tracker.GetMissingCount(), 1u);
}

TEST(MissingAssetTrackerTests, RuntimeRegisteredMeshAndMaterialAreNotMissing)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    Rendering::IDevice* device = SharedHeadlessDevice();
    if (!device)
        GTEST_SKIP() << "No GPU device available";

    SharedDeviceReleaseRetirement releaseRetirement;
    Engine::Renderer::RenderServices services;
    ASSERT_TRUE(services.Initialize(device));
    ASSERT_TRUE(EngineCore::GetInstance().EnableRenderingLoop(&services));

    const GUID runtimeMat = GUID::Generate();
    const GUID runtimeMesh = GUID::Generate();
    const GUID realMissingMat = GUID::Generate();

    MaterialDocument doc = MaterialDocument::CreateDefaultPBR("MirrorMat");
    ASSERT_NE(services.Materials().RegisterMaterialFromDocument(runtimeMat, doc), nullptr);

    Mesh mesh{};
    mesh.Name = "MirrorMesh";
    mesh.Vertices.resize(3);
    mesh.Vertices[0].Position[0] = 0.0f;
    mesh.Vertices[1].Position[0] = 1.0f;
    mesh.Vertices[2].Position[1] = 1.0f;
    mesh.Indices = {0u, 1u, 2u};
    ASSERT_TRUE(services.GetMeshGPURegistry().RegisterSubmesh(Rendering::MeshGPUKey{runtimeMesh, 0u}, mesh, true).IsValid());

    ScannedScene scene(assets, realMissingMat);
    const ECS::EntityHandle entity = scene.World.CreateEntity();
    Components::MeshRenderer mr{};
    mr.modelAssetGuid.Set(runtimeMesh);
    mr.materialAssetGuid.Set(runtimeMat);
    scene.World.AddComponentImmediate(entity, mr);

    scene.Tracker.RescanActive();
    EXPECT_FALSE(scene.Tracker.IsAssetMissing(runtimeMat));
    EXPECT_FALSE(scene.Tracker.IsAssetMissing(runtimeMesh));
    EXPECT_TRUE(scene.Tracker.IsAssetMissing(realMissingMat));
    EXPECT_EQ(scene.Tracker.GetMissingCount(), 1u);

    EngineCore::GetInstance().DisableRenderingLoop();
    services.Shutdown();
}

// Two entities reference one missing graph: it has one entry, which names the first reference. Clearing the
// references sets both to the null GUID and leaves nothing missing.
TEST(MissingAssetTrackerTests, ARepeatedMissingAssetHasOneEntryAndClearingItClearsEachReference)
{
    AssetManager& assets = StartedEngine().GetAssetManager();
    const GUID graph = RegisterGraph(assets.GetRegistry(), "Shared");
    ScannedScene scene(assets, graph);
    const ECS::EntityHandle second = AddReferrer(scene.World, graph);
    Components::SceneEntityTag firstTag{};
    CopyToFixedString(firstTag.value, "first");
    scene.World.AddComponentImmediate(scene.Referrer, firstTag);
    Components::SceneEntityTag secondTag{};
    CopyToFixedString(secondTag.value, "second");
    scene.World.AddComponentImmediate(second, secondTag);

    assets.GetRegistry().UnregisterAsset(graph);
    scene.Tracker.RescanActive();

    const std::vector<MissingAssetEntry> missing = scene.Tracker.GetMissing();
    ASSERT_EQ(missing.size(), 1u);
    EXPECT_EQ(missing.front().Guid, graph);
    EXPECT_EQ(missing.front().ComponentName, "GameLogicGraph");
    EXPECT_FALSE(missing.front().PropertyName.empty());
    EXPECT_EQ(missing.front().EntityTag, "first");

    EXPECT_EQ(scene.Tracker.ClearAllReferencesToActive(graph), 2u);
    EXPECT_EQ(scene.Tracker.GetMissingCount(), 0u);
    for (const ECS::EntityHandle entity : {scene.Referrer, second})
    {
        const auto* reference = scene.World.GetComponent<Components::GameLogicGraphRef>(entity);
        ASSERT_NE(reference, nullptr);
        EXPECT_TRUE(reference->graphGuid.IsNull());
    }
}
