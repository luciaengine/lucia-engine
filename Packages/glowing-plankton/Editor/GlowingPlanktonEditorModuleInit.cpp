#include "GlowingPlanktonComponent.h"
#include "GlowingPlanktonGizmo.h"
#include "GlowingPlanktonInspector.h"
#include "GlowingPlanktonPanel.h"
#include "GlowingPlanktonViewportTools.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Transform.h"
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

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <numbers>

namespace GameEngine::GlowingPlanktonEditor
{
namespace
{

constexpr std::uint32_t kCreateGlowingPlanktonCommand = 0x51A10007u;
constexpr const char* kIconPath = "glowing-plankton:Icons/glowing-plankton.svg";
constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;

using SetCameraPoseFn =
    std::function<void(uint64_t, double, double, double, float, float, float)>;

SetCameraPoseFn& HostCameraPoseSetter()
{
    static SetCameraPoseFn setter;
    return setter;
}

std::unique_ptr<UIElement> MakePanel()
{
    return std::make_unique<GlowingPlanktonPanel>();
}

class CreateGlowingPlanktonCommand final : public Editor::IEditorCommand
{
public:
    CreateGlowingPlanktonCommand(ECS::World* world,
                                 ECS::EntityHandle parent,
                                 Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Glowing Plankton Cove"; }

    void Do() override
    {
        if (!m_World)
            return;
        m_Created = m_World->CreateEntity();
        Components::Name name{};
        std::strncpy(name.value, "Glowing Plankton Cove", sizeof(name.value) - 1u);
        m_World->AddComponent<Components::Name>(m_Created, name);
        m_World->AddComponent<Components::Transform>(m_Created, Components::Transform{});
        if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
            m_World->AddComponent<Components::Parent>(m_Created, Components::Parent{m_Parent});
        m_World->AddComponent<Components::GlowingPlankton>(m_Created, Components::GlowingPlankton{});

        if (m_NotifyEntityCreated)
            m_NotifyEntityCreated(m_Created);
        if (m_NotifyWorldStructureChanged)
            m_NotifyWorldStructureChanged();
        if (m_SelectEntity)
            m_SelectEntity(m_Created);
    }

    void Undo() override
    {
        if (!m_World || !m_Created.IsValid() || !m_World->IsValid(m_Created))
            return;
        m_World->DestroyEntity(m_Created);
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

class GlowingPlanktonEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.glowing-plankton.editor",
            "Glowing Plankton Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::GlowingPlankton>(
            [](const InspectorContext& ctx) { BuildGlowingPlanktonInspector(ctx); });
    }

    void OnEditorAttach(const Editor::EditorHostServices& host) override
    {
        HostCameraPoseSetter() = host.SetSceneViewCameraPose;
    }

    void OnEditorShutdown() override
    {
        UnregisterGlowingPlanktonViewportTools();
        Editor::SceneTools::ComponentGizmoRegistry::Get().Unregister(
            ECS::GetComponentTypeId<Components::GlowingPlankton>());
        HostCameraPoseSetter() = {};
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Glowing Plankton Cove",
                        kCreateGlowingPlanktonCommand,
                        MenuItemFlag_None,
                        -82,
                        kIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateGlowingPlanktonCommand || !context.World)
            return false;
        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateGlowingPlanktonCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

GlowingPlanktonEditorPlugin& GetPlugin()
{
    static GlowingPlanktonEditorPlugin plugin;
    return plugin;
}

struct GlowingPlanktonEditorRegistrar
{
    ScopedSubscription MenuSub;

    GlowingPlanktonEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {GlowingPlanktonPanel::kAssetSourceAlias, GlowingPlanktonPanel::kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::GlowingPlankton>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Glowing Plankton";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "glowing-plankton-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-glowing-plankton";
        traits.InspectorTooltip =
            "Bioluminescent night sea simulation with FFT swell, dispersive ripples, 2D fluid current, GPU sparks, fleeing fish, scanned rocks, and night sky.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::SceneTools::ComponentGizmoRegistry::Get().Register(typeId, &DrawGlowingPlanktonGizmo);
        RegisterGlowingPlanktonViewportTools();

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = GlowingPlanktonPanel::kPanelId;
        panel.Title = "Glowing Plankton";
        panel.TabIconClass = GlowingPlanktonPanel::kTabIconClass;
        panel.AssetSourceAlias = GlowingPlanktonPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = GlowingPlanktonPanel::kLayoutAssetPath;
        panel.StyleAssetPath = GlowingPlanktonPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakePanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSub = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Environment/Glowing Plankton",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(GlowingPlanktonPanel::kPanelId); },
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GlowingPlanktonEditorRegistrar s_Registrar;

} // namespace

void FocusGlowingPlanktonCove(const ECS::World& world, ECS::EntityHandle entity)
{
    const auto& setPose = HostCameraPoseSetter();
    if (!setPose || !entity.IsValid() || !world.IsValid(entity))
        return;

    Mathematics::WorldPosition basePos{};
    Mathematics::Quaternion rot = Mathematics::Quaternion::Identity();
    float scale = 1.0f;
    if (const auto* wxf = world.GetComponent<Components::WorldTransform>(entity);
        wxf && wxf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        basePos = wxf->Position;
        const glm::mat3& m = wxf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        scale = std::max(0.01f, (sx + sy + sz) / 3.0f);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
            rot = Mathematics::Quaternion(glm::normalize(glm::quat_cast(glm::mat3(m[0] / sx, m[1] / sy, m[2] / sz))));
    }
    else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        basePos = xf->Position;
        rot = xf->GetRotation().Normalized();
        const Mathematics::Vector3 s = xf->GetScale();
        scale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
    }

    // Upstream cove vantage: (0, 1.38, 0) looking at pitch -0.235 rad toward Plankton -Z (Lucia +Z).
    const Mathematics::Vector3 eyeOff = rot.Rotate({0.0f, 1.38f * scale, 0.0f});
    const Mathematics::Vector3 dir = rot.Rotate({0.0f, std::sin(-0.235f), std::cos(-0.235f)}).NormalizeOr({0.0f, -0.23f, 0.97f});
    const float yawDeg = std::atan2(dir.z, dir.x) * kRadToDeg;
    const float pitchDeg = std::asin(std::clamp(dir.y, -0.999f, 0.999f)) * kRadToDeg;
    setPose(0u,
            basePos.X + static_cast<double>(eyeOff.x),
            basePos.Y + static_cast<double>(eyeOff.y),
            basePos.Z + static_cast<double>(eyeOff.z),
            yawDeg, pitchDeg, 4.5f * scale);
}

} // namespace GameEngine::GlowingPlanktonEditor
