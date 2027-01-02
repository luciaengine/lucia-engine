#include "Audio2FaceComponent.h"
#include "Audio2FaceDemoSpawner.h"
#include "Audio2FaceGizmo.h"
#include "Audio2FaceInspector.h"
#include "Audio2FacePanel.h"

#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "Types/ScopedSubscription.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <functional>
#include <memory>

namespace GameEngine::Audio2Face
{
namespace
{

constexpr uint32_t kCreateTalkingFaceCommand = 0x51A10005u;
constexpr const char* kAudio2FaceIconPath = "audio2face:Editor/Icons/audio2face.svg";

std::unique_ptr<UIElement> MakeAudio2FacePanel()
{
    return std::make_unique<Audio2FacePanel>();
}

class CreateTalkingFaceCommand final : public Editor::IEditorCommand
{
  public:
    CreateTalkingFaceCommand(ECS::World* world,
                             ECS::EntityHandle parent,
                             Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Audio2Face Talking Face"; }
    std::string GetDescription() const override { return "Create Audio2Face Talking Face"; }

    void Do() override
    {
        if (!m_World)
            return;

        const Audio2FaceSpawnReport report =
            SpawnTalkingFaceDemo(*m_World, Mathematics::Vector3(0.0f, 0.0f, 0.0f));
        m_Created = report.RootEntity;

        if (m_Created.IsValid() && m_Parent.IsValid() && m_World->IsValid(m_Parent))
            m_World->AddComponentImmediate<Components::Parent>(m_Created, Components::Parent{m_Parent});

        if (m_NotifyEntityCreated && m_Created.IsValid())
            m_NotifyEntityCreated(m_Created);
        if (m_NotifyWorldStructureChanged)
            m_NotifyWorldStructureChanged();
        if (m_SelectEntity && m_Created.IsValid())
            m_SelectEntity(m_Created);
    }

    void Undo() override
    {
        if (!m_World || !m_Created.IsValid() || !m_World->IsValid(m_Created))
            return;
        Components::DestroySubtree(*m_World, m_Created);
        m_Created = {};
        if (m_NotifyWorldStructureChanged)
            m_NotifyWorldStructureChanged();
    }

  private:
    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Parent{};
    ECS::EntityHandle m_Created{};
    std::function<void(ECS::EntityHandle)> m_SelectEntity;
    std::function<void(ECS::EntityHandle)> m_NotifyEntityCreated;
    std::function<void()> m_NotifyWorldStructureChanged;
};

class Audio2FaceEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.audio2face.editor",
            "Audio2Face Editor",
            "0.2.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::Audio2Face>(
            [](const InspectorContext& ctx) { BuildAudio2FaceInspector(ctx); });
    }

    void OnEditorShutdown() override
    {
        Editor::SceneTools::ComponentGizmoRegistry::Get().Unregister(
            ECS::GetComponentTypeId<Components::Audio2Face>());
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Animation/Audio2Face Talking Face",
                        kCreateTalkingFaceCommand,
                        MenuItemFlag_None,
                        -77,
                        kAudio2FaceIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateTalkingFaceCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateTalkingFaceCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

Audio2FaceEditorPlugin& GetPlugin()
{
    static Audio2FaceEditorPlugin plugin;
    return plugin;
}

struct Audio2FaceEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    Audio2FaceEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {Audio2FacePanel::kAssetSourceAlias, Audio2FacePanel::kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::Audio2Face>();

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Audio2Face";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "audio2face-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-audio2face";
        traits.InspectorTooltip =
            "Audio-driven 52-channel facial animation with formant viseme analysis, 10-axis Audio2Emotion post-processing, Skin/Eyes/Tongue/Teeth controls, and PGD blendshape solving.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::SceneTools::ComponentGizmoRegistry::Get().Register(typeId, &DrawAudio2FaceGizmo);

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = Audio2FacePanel::kPanelId;
        panel.Title = "Audio2Face";
        panel.TabIconClass = Audio2FacePanel::kTabIconClass;
        panel.AssetSourceAlias = Audio2FacePanel::kAssetSourceAlias;
        panel.LayoutAssetPath = Audio2FacePanel::kLayoutAssetPath;
        panel.StyleAssetPath = Audio2FacePanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeAudio2FacePanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Audio2Face",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(Audio2FacePanel::kPanelId); }
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

Audio2FaceEditorRegistrar s_Audio2FaceEditorRegistrar;

} // namespace
} // namespace GameEngine::Audio2Face
