// Play and Stop are no edit of the scene: a clean scene stays clean, and a dirty scene stays dirty.

#include <gtest/gtest.h>

#include "Core/Application.h"
#include "Core/Engine.h"

#include "Components/Name.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "UI/UIElement.h"

#include "EditorChangeNotifications.h"
#include "PlayMode/PlayModeManager.h"
#include "Scene/SceneDocumentManager.h"
#include "Scene/SceneEditorController.h"
#include "UndoRedo/UndoRedoService.h"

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

TEST_F(PlayModeSceneDirtyTest, ThePlayEntryChangeLeavesACleanSceneClean)
{
    // Play entry sends the PlayBegan event. The test sends it alone, without a Play session.
    NotifyWorldStructure(&m_Notifications, &m_World, WorldStructureChange::PlayBegan);
    EXPECT_FALSE(m_Document->IsDirty()) << "the Play entry change marked the clean scene dirty";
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

} // namespace
} // namespace GameEngine::Editor
