#include "NekoAnimatorComponent.h"
#include "NekoAnimatorDemoRig.h"
#include "NekoAnimatorGizmo.h"
#include "NekoAnimatorInspector.h"
#include "NekoAnimatorPanel.h"

#include "Components/HierarchyQueries.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/World.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "PluginAPI/EnginePlugin.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "Types/ScopedSubscription.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <numbers>

namespace GameEngine::NekoAnimator
{
namespace
{

constexpr std::uint32_t kCreateNekoAnimatorRigCommand = 0x51A10001u;
constexpr const char* kNekoHierarchyIconPath = "neko-animator:Editor/Icons/neko-animator.svg";
constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;

using SetCameraPoseFn =
    std::function<void(uint64_t, double, double, double, float, float, float)>;

SetCameraPoseFn& HostCameraPoseSetter()
{
    static SetCameraPoseFn setter;
    return setter;
}

std::unique_ptr<UIElement> MakeNekoAnimatorPanel()
{
    return std::make_unique<NekoAnimatorPanel>();
}

class CreateNekoAnimatorRigCommand final : public Editor::IEditorCommand
{
  public:
    CreateNekoAnimatorRigCommand(ECS::World* world,
                                 ECS::EntityHandle parent,
                                 Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Neko Animator Rig"; }

    void Do() override
    {
        if (!m_World)
            return;
        const NekoDemoSpawnReport report = SpawnNekoDemoEntity(*m_World, {}, Components::NekoAnimator{}, m_Parent);
        m_Created = report.RootEntity;
        if (!m_Created.IsValid())
            return;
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

class NekoAnimatorEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.neko-animator.editor",
            "Neko Animator Editor",
            "0.3.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::NekoAnimator>(
            [](const InspectorContext& ctx) { BuildNekoAnimatorInspector(ctx); });
    }

    void OnEditorAttach(const Editor::EditorHostServices& host) override
    {
        HostCameraPoseSetter() = host.SetSceneViewCameraPose;
    }

    void OnEditorShutdown() override
    {
        HostCameraPoseSetter() = nullptr;
        Editor::SceneTools::ComponentGizmoRegistry::Get().Unregister(
            ECS::GetComponentTypeId<Components::NekoAnimator>());
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Animation/Neko Animator Rig",
                        kCreateNekoAnimatorRigCommand,
                        MenuItemFlag_None,
                        -81,
                        kNekoHierarchyIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateNekoAnimatorRigCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateNekoAnimatorRigCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

NekoAnimatorEditorPlugin& GetPlugin()
{
    static NekoAnimatorEditorPlugin plugin;
    return plugin;
}

struct NekoAnimatorEditorModuleRegistrar
{
    ScopedSubscription MenuSubscription;

    NekoAnimatorEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {NekoAnimatorPanel::kAssetSourceAlias, NekoAnimatorPanel::kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::NekoAnimator>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Neko Animator";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "neko-animator-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-neko-animator";
        traits.InspectorTooltip =
            "Multi-keyframe pose timeline, analytical 2-bone limb IK, world-space spatial pinning, "
            "per-bone joint limits, hand shapes, springs, helper bones, and clip action tools.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::EditorComponentTraits bridgeTraits;
        bridgeTraits.DisplayName = "Neko Animator Runtime Bridge";
        bridgeTraits.HideInInspector = true;
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::NekoAnimatorRuntimeBridge>(), std::move(bridgeTraits));

        Editor::SceneTools::ComponentGizmoRegistry::Get().Register(typeId, &DrawNekoAnimatorGizmo);

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = NekoAnimatorPanel::kPanelId;
        panel.Title = "Neko Animator";
        panel.TabIconClass = NekoAnimatorPanel::kTabIconClass;
        panel.AssetSourceAlias = NekoAnimatorPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = NekoAnimatorPanel::kLayoutAssetPath;
        panel.StyleAssetPath = NekoAnimatorPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeNekoAnimatorPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Neko Animator",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(NekoAnimatorPanel::kPanelId); },
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

NekoAnimatorEditorModuleRegistrar s_NekoAnimatorEditorRegistrar;

} // namespace

void FocusNekoRigInSceneView(const ECS::World& world,
                             ECS::EntityHandle entity,
                             NekoAnimatorPanel::CameraPreset preset)
{
    const auto& setPose = HostCameraPoseSetter();
    if (!setPose || !entity.IsValid() || !world.IsValid(entity))
        return;

    Mathematics::WorldPosition basePos{};
    Mathematics::Quaternion rot = Mathematics::Quaternion::Identity();
    if (const auto* wxf = world.GetComponent<Components::WorldTransform>(entity);
        wxf && wxf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        basePos = wxf->Position;
        const glm::mat3& m = wxf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
            rot = Mathematics::Quaternion(glm::normalize(glm::quat_cast(glm::mat3(m[0] / sx, m[1] / sy, m[2] / sz))));
    }
    else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        basePos = xf->Position;
        rot = xf->GetRotation().Normalized();
    }

    const double targetX = static_cast<double>(basePos.X);
    const double targetY = static_cast<double>(basePos.Y) + 0.96;
    const double targetZ = static_cast<double>(basePos.Z);
    Mathematics::Vector3 localOffset(0.0f, 0.2f, 3.0f);
    float dist = 3.0f;
    switch (preset)
    {
    case NekoAnimatorPanel::CameraPreset::Front:
        localOffset = {0.0f, 0.15f, 2.8f};
        dist = 2.8f;
        break;
    case NekoAnimatorPanel::CameraPreset::Side:
        localOffset = {2.8f, 0.15f, 0.0f};
        dist = 2.8f;
        break;
    case NekoAnimatorPanel::CameraPreset::Back:
        localOffset = {0.0f, 0.15f, -2.8f};
        dist = 2.8f;
        break;
    case NekoAnimatorPanel::CameraPreset::Top:
        localOffset = {0.0f, 3.2f, 0.35f};
        dist = 3.2f;
        break;
    case NekoAnimatorPanel::CameraPreset::Fit:
    default:
        localOffset = {1.8f, 0.65f, 2.8f};
        dist = 3.4f;
        break;
    }
    const Mathematics::Vector3 worldOff = rot.Rotate(localOffset);
    const double eyeX = targetX + static_cast<double>(worldOff.x);
    const double eyeY = targetY + static_cast<double>(worldOff.y);
    const double eyeZ = targetZ + static_cast<double>(worldOff.z);
    const Mathematics::Vector3 dir = Mathematics::Vector3(
        static_cast<float>(targetX - eyeX),
        static_cast<float>(targetY - eyeY),
        static_cast<float>(targetZ - eyeZ)).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, -1.0f));
    const float yawDeg = std::atan2(dir.z, dir.x) * kRadToDeg;
    const float pitchDeg = std::asin(std::clamp(dir.y, -0.999f, 0.999f)) * kRadToDeg;
    setPose(0u, eyeX, eyeY, eyeZ, yawDeg, pitchDeg, dist);
}

} // namespace GameEngine::NekoAnimator
