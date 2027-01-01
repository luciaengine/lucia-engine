// Play and Stop are no edit of the scene: a clean scene stays clean, and a dirty scene stays dirty,
// and the undo of the last edit before Play returns the scene to its saved state.

#include <gtest/gtest.h>

#include "Core/Application.h"
#include "Core/Engine.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "ECS/ECSTemplates.h"
#include "ECS/UnresolvedComponentStore.h"
#include "ECS/World.h"
#include "Scene/KeptComponentResolver.h"
#include "UI/UIElement.h"

#include "EditorChangeNotifications.h"
#include "PlayMode/PlayModeManager.h"
#include "Scene/SceneDocumentManager.h"
#include "Scene/SceneEditorController.h"
#include "UndoRedo/DeleteEntitiesCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <vector>
namespace GameEngine::Editor
{
namespace
{
// A saved scene with one entity, its scene editor, its history and the play-mode manager on its world.
// Play takes its snapshot through the scene editor, as in the editor.
class PlayModeSceneDirtyTest : public ::testing::Test
{
protected:
    static void SetUpTestSuite()
    {
        EngineCore& engine = EngineCore::GetInstance();
        if (!engine.IsInitialized())
        {
            ApplicationConfig config{};
            config.AssetDirectory = ".";
            config.WorkspaceDirectory = ".";
            config.EnableEditor = true;
            ASSERT_TRUE(engine.Initialize(config));
        }
    }

    void SetUp() override
    {
        m_Entity = m_World.CreateEntity();
        m_World.AddComponentImmediate(m_Entity, Components::Name{"Crate"});
        m_SceneEditor.AttachToRoot(m_Root, m_World, m_Notifications, &m_History);
        m_SceneEditor.SetPlayModeProbe([this]() { return m_PlayMode.GetState() != PlayModeState::Edit; });
        m_Document = m_SceneEditor.GetDocument();
        ASSERT_NE(m_Document, nullptr);
        m_Document->MarkClean();
        m_PlayMode.SetWorld(&m_World);
        m_PlayMode.SetUndoRedo(&m_History);
        m_PlayMode.SetChangeNotifications(&m_Notifications);
        m_PlayMode.SetSceneEditor(&m_SceneEditor);
    }

    void DeleteEntity()
    {
        m_History.Execute(std::make_unique<DeleteEntitiesCommand>("Delete Entity", &m_World, &m_Notifications,
                                                                  std::vector<ECS::EntityHandle>{m_Entity}));
    }
    ECS::World m_World;
    ECS::EntityHandle m_Entity;
    EditorChangeNotifications m_Notifications;
    UndoRedoService m_History;
    UIElement m_Root{"PlayModeSceneDirtyRoot"};
    SceneEditorController m_SceneEditor;
    SceneDocumentManager* m_Document = nullptr;
    PlayModeManager m_PlayMode;
};

TEST_F(PlayModeSceneDirtyTest, PlayAndStopLeaveACleanSceneClean)
{
    m_PlayMode.EnterPlayMode();
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::Play);
    EXPECT_FALSE(m_Document->IsDirty()) << "Play marked the clean scene dirty";

    m_PlayMode.ExitPlayMode();
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::Edit);
    EXPECT_FALSE(m_Document->IsDirty()) << "Stop marked the clean scene dirty";
}

TEST_F(PlayModeSceneDirtyTest, StopRestoresTheAuthoredValueOfAComponentFirstResolvedDuringPlay)
{
    // Browser scripts register their scene types on first Play, after the snapshot.
    m_World.GetUnresolvedComponents().Add(m_Entity, {.Name = "HierarchyOrder", .Props = {{"order", "37"}}});
    m_PlayMode.EnterPlayMode();
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::Play);
    ASSERT_EQ(Scene::ResolveKeptComponents(m_World), 1u);
    auto* order = m_World.GetComponentForWrite<Components::HierarchyOrder>(m_Entity);
    ASSERT_NE(order, nullptr);
    ASSERT_EQ(order->order, 37);
    order->order = 99;

    m_PlayMode.ExitPlayMode();
    const auto* restored = m_World.GetComponent<Components::HierarchyOrder>(m_Entity);
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->order, 37);
    EXPECT_TRUE(m_World.GetUnresolvedComponents().Empty());
    EXPECT_FALSE(m_Document->IsDirty());
}

TEST_F(PlayModeSceneDirtyTest, StopRestoresUnknownComponentsOfDestroyedEntitiesAndDropsPlayOnlyData)
{
    m_World.GetUnresolvedComponents().Add(m_Entity, {.Name = "UnloadedScript", .Props = {{"speed", "6"}}});
    m_PlayMode.EnterPlayMode();
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::Play);
    m_World.DestroyEntityImmediate(m_Entity);
    m_World.GetUnresolvedComponents().NoteUnresolvedReference("transient", "DuringPlay.png");

    m_PlayMode.ExitPlayMode();
    const auto& kept = m_World.GetUnresolvedComponents();
    EXPECT_EQ(kept.FindUnresolvedReference("transient"), nullptr);
    const auto found = kept.Map().find(m_Entity);
    ASSERT_NE(found, kept.Map().end());
    ASSERT_EQ(found->second.size(), 1u);
    EXPECT_EQ(found->second.front().Name, "UnloadedScript");
    ASSERT_EQ(found->second.front().Props.size(), 1u);
    EXPECT_EQ(found->second.front().Props.front().second, "6");
    EXPECT_FALSE(m_Document->IsDirty());
}

TEST_F(PlayModeSceneDirtyTest, ThePlayEntryChangeLeavesACleanSceneClean)
{
    // Play entry sends this change; here it is sent alone, without a Play session.
    NotifyWorldStructure(&m_Notifications, &m_World, EditorChangeNotifications::StructureChange::PlayBegan);
    EXPECT_FALSE(m_Document->IsDirty()) << "the Play entry change marked the clean scene dirty";
}

TEST_F(PlayModeSceneDirtyTest, PlayAndStopKeepAnEditDirtyAndItsUndoCleansTheScene)
{
    DeleteEntity();
    ASSERT_TRUE(m_Document->IsDirty());

    m_PlayMode.EnterPlayMode();
    m_PlayMode.ExitPlayMode();
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::Edit);
    EXPECT_TRUE(m_Document->IsDirty()) << "Stop lost the edit made before Play";

    m_History.Undo();
    EXPECT_TRUE(m_World.IsValid(m_Entity));
    EXPECT_FALSE(m_Document->IsDirty()) << "the undo of the only edit left the scene marked unsaved";
}

TEST_F(PlayModeSceneDirtyTest, AStructureChangeOutsideTheHistoryDuringPlayIsGoneAfterStop)
{
    m_PlayMode.EnterPlayMode();
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::Play);
    const ECS::EntityHandle madeInPlay = m_World.CreateEntity();
    NotifyWorldStructure(&m_Notifications, &m_World);
    EXPECT_TRUE(m_Document->IsDirty()) << "a change in Play that no history holds did not mark the scene";

    m_PlayMode.ExitPlayMode();
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::Edit);
    EXPECT_FALSE(m_World.IsValid(madeInPlay));
    EXPECT_FALSE(m_Document->IsDirty()) << "Stop restored the world but kept the mark of the change in Play";
}
TEST_F(PlayModeSceneDirtyTest, AChangeOutsideTheHistoryBeforePlayStaysMarkedAfterStop)
{
    m_World.CreateEntity();
    NotifyWorldStructure(&m_Notifications, &m_World);
    ASSERT_TRUE(m_Document->IsDirty());

    m_PlayMode.EnterPlayMode();
    m_PlayMode.ExitPlayMode();
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::Edit);
    EXPECT_TRUE(m_Document->IsDirty()) << "Stop cleared the mark of a change made before Play";
}

TEST_F(PlayModeSceneDirtyTest, AnEditKeptAtTheChangeReviewMarksTheSceneAndItsUndoCleansIt)
{
    m_PlayMode.EnterPlayMode();
    DeleteEntity();
    m_PlayMode.ExitPlayMode();
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::ChangeReview);
    EXPECT_TRUE(m_World.IsValid(m_Entity));

    m_PlayMode.ApplyPendingChanges({});
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::Edit);
    EXPECT_FALSE(m_World.IsValid(m_Entity));
    EXPECT_TRUE(m_Document->IsDirty()) << "the edit kept at the change review did not mark the scene";

    m_History.Undo();
    EXPECT_TRUE(m_World.IsValid(m_Entity));
    EXPECT_FALSE(m_Document->IsDirty()) << "the undo of the kept edit left the scene marked unsaved";
}

TEST_F(PlayModeSceneDirtyTest, AnEditDroppedAtTheChangeReviewLeavesTheSceneClean)
{
    m_PlayMode.EnterPlayMode();
    DeleteEntity();
    m_PlayMode.ExitPlayMode();
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::ChangeReview);

    m_PlayMode.ApplyPendingChanges({false});
    ASSERT_EQ(m_PlayMode.GetState(), PlayModeState::Edit);
    EXPECT_TRUE(m_World.IsValid(m_Entity));
    EXPECT_FALSE(m_Document->IsDirty()) << "the edit dropped at the change review marked the scene";
}
} // namespace
} // namespace GameEngine::Editor
