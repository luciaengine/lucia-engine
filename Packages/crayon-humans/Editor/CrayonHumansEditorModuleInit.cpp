#include "CrayonCharacterComponent.h"
#include "CrayonCharacterPreset.h"
#include "CrayonHumansDemoRig.h"
#include "CrayonHumansGizmo.h"
#include "CrayonHumansInspector.h"
#include "CrayonHumansPanel.h"

#include "Components/Hierarchy.h"
#include "Components/HierarchyQueries.h"
#include "Components/Name.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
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
#include <cstring>
#include <functional>
#include <memory>
#include <numbers>

namespace GameEngine::CrayonHumans
{
namespace
{

constexpr uint32_t kCreateCrayonCharacterCommand = 0x51A10003u;
constexpr int kCreateCrayonCharacterPriority = -79;
constexpr const char* kCrayonHumansIconPath = "crayon-humans:Editor/Icons/crayon-humans.svg";
constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;

using SetCameraPoseFn =
    std::function<void(uint64_t, double, double, double, float, float, float)>;

SetCameraPoseFn& HostCameraPoseSetter()
{
    static SetCameraPoseFn setter;
    return setter;
}

std::unique_ptr<UIElement> MakeCrayonHumansPanel()
{
    return std::make_unique<CrayonHumansPanel>();
}

class CreateCrayonCharacterCommand final : public Editor::IEditorCommand
{
  public:
    CreateCrayonCharacterCommand(ECS::World* world,
                                 ECS::EntityHandle parent,
                                 Editor::HierarchyCommandContext callbacks)
        : m_World(world)
        , m_Parent(parent)
        , m_SelectEntity(std::move(callbacks.SelectEntity))
        , m_NotifyEntityCreated(std::move(callbacks.NotifyEntityCreated))
        , m_NotifyWorldStructureChanged(std::move(callbacks.NotifyWorldStructureChanged))
    {
    }

    const char* GetName() const override { return "Create Crayon Character"; }

    void Do() override
    {
        if (!m_World)
            return;

        const Components::Transform xf = Components::Transform::FromTRS(
            Mathematics::WorldPosition{},
            Mathematics::Quaternion::Identity(),
            Mathematics::Vector3{1.0f, 1.0f, 1.0f});
        const Components::CrayonCharacter defaults{};

        const CrayonDemoSpawnReport spawned = SpawnCrayonDemoEntity(*m_World, xf, defaults, m_Parent);
        if (spawned.RootEntity.IsValid())
        {
            m_Created = spawned.RootEntity;
            if (m_NotifyEntityCreated)
                m_NotifyEntityCreated(m_Created);
            if (m_NotifyWorldStructureChanged)
                m_NotifyWorldStructureChanged();
            if (m_SelectEntity)
                m_SelectEntity(m_Created);
            return;
        }

        // Headless fallback when RenderServices is unavailable.
        m_Created = m_World->CreateEntity();
        m_World->AddComponent<Components::Name>(m_Created, Components::MakeName("Crayon Character"));
        m_World->AddComponent<Components::Transform>(m_Created, xf);
        if (m_Parent.IsValid() && m_World->IsValid(m_Parent))
            m_World->AddComponent<Components::Parent>(m_Created, Components::Parent{m_Parent});

        Components::MorphTargetWeights morph{};
        morph.weightCount = static_cast<uint32>(Animation::FacialPose::kChannelCount);
        m_World->AddComponent<Components::MorphTargetWeights>(m_Created, morph);
        m_World->AddComponent<Components::CrayonCharacter>(m_Created, defaults);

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

class CrayonHumansEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.crayon-humans.editor",
            "Crayon Humans Editor",
            "0.3.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::CrayonCharacter>(
            [](const InspectorContext& ctx) { BuildCrayonHumansInspector(ctx); });
    }

    void OnEditorAttach(const Editor::EditorHostServices& host) override
    {
        HostCameraPoseSetter() = host.SetSceneViewCameraPose;
    }

    void OnEditorShutdown() override
    {
        HostCameraPoseSetter() = nullptr;
        Editor::SceneTools::ComponentGizmoRegistry::Get().Unregister(
            ECS::GetComponentTypeId<Components::CrayonCharacter>());
    }

    void BuildHierarchyContextMenu(ContextMenuBuilder& builder,
                                   const Editor::HierarchyContextMenuContext& /*context*/) override
    {
        builder.AddItem("Create/Animation/Crayon Character",
                        kCreateCrayonCharacterCommand,
                        MenuItemFlag_None,
                        kCreateCrayonCharacterPriority,
                        kCrayonHumansIconPath);
    }

    bool HandleHierarchyCommand(uint32_t commandId,
                                const Editor::HierarchyCommandContext& context) override
    {
        if (commandId != kCreateCrayonCharacterCommand || !context.World)
            return false;

        const ECS::EntityHandle parent =
            context.HasTargetEntity ? context.TargetEntity : ECS::EntityHandle{};
        auto cmd = std::make_unique<CreateCrayonCharacterCommand>(context.World, parent, context);
        if (context.Undo)
            context.Undo->Execute(std::move(cmd));
        else
            cmd->Do();
        return true;
    }
};

CrayonHumansEditorPlugin& GetPlugin()
{
    static CrayonHumansEditorPlugin plugin;
    return plugin;
}

struct CrayonHumansEditorModuleRegistrar
{
    ScopedSubscription MenuSubscription;

    CrayonHumansEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {CrayonHumansPanel::kAssetSourceAlias, CrayonHumansPanel::kChromeStyleAssetPath});

        const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::CrayonCharacter>();
        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Crayon Character";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "crayon-humans-inspector-icon";
        traits.HierarchyRowClass = "hierarchy-entity-crayon-humans";
        traits.InspectorTooltip =
            "Stylized humanoid character creator: archetypes, body/face sculpting, skin/hair/wardrobe, cloth physics, motion library, and CC BY 4.0 export.";
        Editor::EditorComponentTraitsRegistry::Get().Register(typeId, std::move(traits));

        Editor::SceneTools::ComponentGizmoRegistry::Get().Register(typeId, &DrawCrayonCharacterGizmo);

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = CrayonHumansPanel::kPanelId;
        panel.Title = "Crayon Humans";
        panel.TabIconClass = CrayonHumansPanel::kTabIconClass;
        panel.AssetSourceAlias = CrayonHumansPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = CrayonHumansPanel::kLayoutAssetPath;
        panel.StyleAssetPath = CrayonHumansPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeCrayonHumansPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Crayon Humans",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(CrayonHumansPanel::kPanelId); },
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

CrayonHumansEditorModuleRegistrar s_CrayonHumansEditorRegistrar;

} // namespace

void FrameCrayonCharacterInSceneView(const ECS::World& world,
                                     ECS::EntityHandle entity,
                                     CrayonCameraFocus focus)
{
    const auto& setPose = HostCameraPoseSetter();
    if (!setPose || !entity.IsValid() || !world.IsValid(entity))
        return;

    Mathematics::WorldPosition basePos{};
    Mathematics::Quaternion rot = Mathematics::Quaternion::Identity();
    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
        worldXf && worldXf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        basePos = worldXf->Position;
        const glm::mat3& m = worldXf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
        {
            const glm::mat3 rotMat(m[0] / sx, m[1] / sy, m[2] / sz);
            rot = Mathematics::Quaternion(glm::normalize(glm::quat_cast(rotMat)));
        }
    }
    else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        basePos = xf->Position;
        rot = xf->GetRotation().Normalized();
    }

    float height = 1.68f;
    if (const auto* comp = world.GetComponent<Components::CrayonCharacter>(entity))
        height = std::clamp(comp->HeightMeters, 0.50f, 3.00f);

    float targetYFraction = 0.52f;
    float distanceFactor = 1.85f;
    float eyeLift = 0.12f;
    switch (focus)
    {
    case CrayonCameraFocus::Full:
        targetYFraction = 0.52f;
        distanceFactor = 1.85f;
        eyeLift = 0.12f;
        break;
    case CrayonCameraFocus::Face:
        targetYFraction = 0.90f;
        distanceFactor = 0.45f;
        eyeLift = 0.02f;
        break;
    case CrayonCameraFocus::Hands:
        targetYFraction = 0.62f;
        distanceFactor = 0.72f;
        eyeLift = 0.04f;
        break;
    case CrayonCameraFocus::Feet:
        targetYFraction = 0.10f;
        distanceFactor = 0.68f;
        eyeLift = 0.10f;
        break;
    }

    const Mathematics::Vector3 forward = rot.Rotate(Mathematics::Vector3(0.0f, 0.0f, 1.0f)).NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const float distance = std::max(0.35f, height * distanceFactor);
    const double targetX = static_cast<double>(basePos.X);
    const double targetY = static_cast<double>(basePos.Y) + static_cast<double>(height * targetYFraction);
    const double targetZ = static_cast<double>(basePos.Z);

    const double eyeX = targetX + static_cast<double>(forward.x * distance);
    const double eyeY = targetY + static_cast<double>(eyeLift);
    const double eyeZ = targetZ + static_cast<double>(forward.z * distance);

    const Mathematics::Vector3 lookDir(
        static_cast<float>(targetX - eyeX),
        static_cast<float>(targetY - eyeY),
        static_cast<float>(targetZ - eyeZ));
    const Mathematics::Vector3 dir = lookDir.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, -1.0f));
    const float yawDeg = std::atan2(dir.z, dir.x) * kRadToDeg;
    const float pitchDeg = std::asin(std::clamp(dir.y, -0.999f, 0.999f)) * kRadToDeg;

    setPose(0u, eyeX, eyeY, eyeZ, yawDeg, pitchDeg, distance);
}

} // namespace GameEngine::CrayonHumans
