#include "SceneView/Moss/MossBrush.h"

#include "Assets/AssetManager.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/DecalProjector.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/MossPatch.h"
#include "Components/Transform.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "Picking/ScenePick.h"
#include "Scene/SceneRaycast.h"
#include "Input/KeyCodes.h"
#include "SceneView/Moss/MossBakeQueue.h"
#include "SceneView/Moss/MossDistribution.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewEvents.h"
#include "SceneView/SceneViewGizmos.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "SceneView/SceneViewTools.h"

#include "Types/FlatSet.h"
#include "Types/FlatMap.h"
#include "Types/StringId.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/PictureChoiceField.h"
#include "UI/Controls/Slider.h"
#include "UndoRedo/EntityComponentsEdit.h"
#include "UndoRedo/DeleteEntitiesCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <random>
#include <vector>

namespace GameEngine::Editor
{
namespace
{
using namespace SceneTools;
using Components::DecalProjector;
using Mathematics::Vector3;
using Mathematics::WorldPosition;

constexpr float kMinRadius = 0.05f;
constexpr float kMaxRadius = 5.0f;
constexpr float kPreviewDecalAlpha = 0.65f;
constexpr float kPreviewEdgeFeather = 0.65f;

ColorLinear PreviewDecalTint(size_t preset, bool mossOnly)
{
    const float alpha = mossOnly ? 0.0f : kPreviewDecalAlpha;
    return preset == 0 ? ColorLinear{0.49f, 0.77f, 0.23f, alpha} : ColorLinear{1.0f, 1.0f, 1.0f, alpha};
}

std::string FormatDensityPercent(float density)
{
    return std::to_string(static_cast<int>(std::lround(100.0f * density))) + "%";
}

enum class BrushMode
{
    Paint,
    Wear,
    Erase,
    Auto,
    Resize,
    Replace,
    Randomize
};
constexpr std::array kActionNames{"Paint moss", "Wear moss", "Erase moss", "Auto place moss and wear",
                                  "Resize moss", "Replace moss", "Randomize moss"};
struct MossPreset
{
    const char* Name;
    const char* File;
    const char* PictureClass;
};
constexpr std::array<MossPreset, 5> kPresets{{
    {"Cushion", "Brush.png", "moss-cushion"},
    {"Feather", "Feather.png", "moss-feather"},
    {"Star", "Star.png", "moss-star"},
    {"Gold", "Gold.png", "moss-gold"},
    {"Silver", "Silver.png", "moss-silver"},
}};

struct BrushSettings
{
    BrushMode Mode = BrushMode::Paint;
    float Radius = 0.25f;
    float Density = kMossBrushDefaultDensity;
    bool MossOnly = false;
    unsigned Seed = 1;
    size_t Preset = 0;
};

GUID InstallBrushAsset(const std::filesystem::path& relative)
{
    auto& engine = EngineCore::GetInstance();
    const auto target = engine.GetResolvedAssetRoot() / relative;
    auto& registry = engine.GetAssetManager().GetRegistry();
    std::error_code error;
    if (!std::filesystem::exists(target, error))
    {
        std::filesystem::create_directories(target.parent_path(), error);
        if (error)
            return {};
        std::filesystem::copy_file(ApplicationPaths::GetInstallAssetsRoot() / relative, target,
                                   std::filesystem::copy_options::skip_existing, error);
        if (error)
            return {};
    }
    const auto registered = registry.RegisterAssetByPath(target);
    return registered.IsOk() ? registered.Value() : GUID{};
}

class MossStampCommand final : public IEditorCommand
{
  public:
    MossStampCommand(ECS::World& world, EditorChangeNotifications* changes, ECS::EntityHandle parent,
                     Components::Transform local, DecalProjector projector, Components::MossPatch patch, GUID model)
        : m_World(world), m_Changes(changes), m_Parent(parent), m_Local(local), m_Projector(projector), m_Patch(patch),
          m_Model(model) {}
    const char* GetName() const override { return "Paint moss"; }
    void Do() override
    {
        if (!m_World.GetComponent<Components::WorldTransform>(m_Parent))
            return;
        if (!m_Stamp.IsValid())
            m_Stamp = m_World.CreateEntity();
        else if (!m_World.ReviveEntityImmediatePreserveHandle(m_Stamp))
            return;
        m_World.AddComponentImmediate(m_Stamp, Components::MakeName("Moss patch"));
        m_World.AddComponentImmediate(m_Stamp, Components::Parent{m_Parent});
        m_World.AddComponentImmediate(m_Stamp, m_Local);
        m_World.AddComponentImmediate(m_Stamp, m_Projector);
        m_World.AddComponentImmediate(m_Stamp, m_Patch);
        Components::MeshRenderer mesh;
        mesh.modelAssetGuid.Guid = m_Model;
        mesh.shadowCasting = Components::ShadowCasting::Off;
        m_World.AddComponentImmediate(m_Stamp, mesh);
        NotifyWorldStructure(m_Changes, &m_World);
    }
    void Undo() override
    {
        m_World.DestroyEntityImmediatePreserveHandle(m_Stamp);
        NotifyWorldStructure(m_Changes, &m_World);
    }

  private:
    ECS::World& m_World;
    EditorChangeNotifications* m_Changes;
    ECS::EntityHandle m_Parent, m_Stamp{};
    Components::Transform m_Local;
    DecalProjector m_Projector;
    Components::MossPatch m_Patch;
    GUID m_Model;
};

class MossBrush final : public ISceneTool, public IGizmo
{
  public:
    MossBrush(SceneViewController& view, std::shared_ptr<BrushSettings> settings)
        : m_View(view), m_Settings(std::move(settings)) {}
    std::shared_ptr<BrushSettings> Settings() const { return m_Settings; }
    const char* GetName() const override { return "Moss Brush"; }
    std::string_view StatusText() const override
    {
        switch (m_Settings->Mode)
        {
        case BrushMode::Paint:
            return "Drag to paint moss.";
        case BrushMode::Wear:
            return "Drag over existing moss to thin it.";
        case BrushMode::Erase:
            return "Drag over patches to erase them.";
        case BrushMode::Resize:
            return "Drag to set existing patch radii to the brush radius.";
        case BrushMode::Replace:
            return "Drag to replace existing patches with the selected species.";
        case BrushMode::Randomize:
            return "Drag to choose a different random species for each patch.";
        case BrushMode::Auto:
            return "Click a surface to grow patches and wear exposed areas.";
        }
        return {};
    }
    void BindToolbar(UIElement& toolbar) { m_Toolbar = UIElement::MakeWeakRef(&toolbar); }
    bool OnKeyEvent(const SceneKeyEvent& event) override
    {
        if (!event.pressed || event.primary || event.ctrl || event.alt || event.shift || m_StrokeSurface.IsValid())
            return false;
        switch (event.keyCode)
        {
        case Input::kKeyCode_1: m_Settings->Mode = BrushMode::Paint; break;
        case Input::kKeyCode_2: m_Settings->Mode = BrushMode::Wear; break;
        case Input::kKeyCode_3: m_Settings->Mode = BrushMode::Erase; break;
        case Input::kKeyCode_4: m_Settings->Mode = BrushMode::Auto; break;
        case Input::kKeyCode_5: m_Settings->Mode = BrushMode::Resize; break;
        case Input::kKeyCode_6: m_Settings->Mode = BrushMode::Replace; break;
        case Input::kKeyCode_7: m_Settings->Mode = BrushMode::Randomize; break;
        case Input::kKeyCode_LeftBracket: m_Settings->Radius = std::max(kMinRadius, m_Settings->Radius / 1.25f); break;
        case Input::kKeyCode_RightBracket: m_Settings->Radius = std::min(kMaxRadius, m_Settings->Radius * 1.25f); break;
        default: return false;
        }
        if (auto* toolbar = m_Toolbar.Get())
            UpdateMossBrushPalette(*toolbar, m_View);
        return true;
    }
    void GatherGizmos(GizmoCollector& collector) override { collector.AddGizmo(this); }
    void Render(GizmoRenderContext& context) override
    {
        if (m_Hover)
            context.DrawWireCircle(context.ToDrawFrame(m_Hover->Point + m_Hover->WorldNormal * 0.005f), m_Hover->WorldNormal,
                                   m_Settings->Radius, {0.80f, 0.92f, 0.52f, 1.0f}, 1.5f);
    }
    void OnPointerLeave() override
    {
        m_Hover.reset();
        FinishStroke();
    }
    void OnActivated() override
    {
        auto& engine = EngineCore::GetInstance();
        const auto root = engine.GetResolvedAssetRoot() / "Textures/Moss";
        for (size_t i = 0; i < kPresets.size(); ++i)
            m_BrushTextures[i] = engine.GetAssetManager().GetRegistry().FindRegisteredGuid(root / kPresets[i].File);
    }
    void OnDeactivated() override { OnPointerLeave(); }
    void OnPointerEvent(const ScenePointerEvent& event) override
    {
        if (event.phase == PointerPhase::Up)
            FinishStroke();
        if (event.alt || event.button == PointerButton::Right)
            return;
        Scene::PickOptions options;
        options.WaitForMeshBvh = event.phase == PointerPhase::Down;
        auto& world = m_View.GetWorld();
        auto result = Editor::Picking::PickScene(event.Ray, world, options);
        // Trace through shoots already painted here so an overlapping stroke keeps its original host.
        std::vector<ECS::EntityHandle> painted;
        while (result.Hit)
        {
            const auto* patch = world.GetComponent<DecalProjector>(result.Best.Entity);
            if (!patch)
            {
                const auto* parent = world.GetComponent<Components::Parent>(result.Best.Entity);
                if (parent) patch = world.GetComponent<DecalProjector>(parent->Entity);
            }
            if (!patch || !IsBrushTexture(patch->Texture.Guid))
                break;
            painted.push_back(result.Best.Entity);
            options.IgnoreEntities = painted;
            result = Editor::Picking::PickScene(event.Ray, world, options);
        }
        if (!result.Hit || result.Best.MeshBvhPending)
        {
            m_Hover.reset();
            return;
        }
        m_Hover = result.Best;
        if (event.phase == PointerPhase::Down && event.button == PointerButton::Left)
        {
            auto* undo = m_View.GetUndoRedoService();
            if (!undo || m_StrokeSurface.IsValid())
                return;
            const auto mode = m_Settings->Mode;
            if (mode == BrushMode::Randomize)
            {
                for (size_t i = 0; i < kPresets.size(); ++i)
                    if (!PreparePreset(i))
                        return;
            }
            else if ((mode == BrushMode::Paint || mode == BrushMode::Auto || mode == BrushMode::Replace) &&
                     !PreparePreset(m_Settings->Preset))
                return;
            m_StrokeSurface = m_Hover->Entity;
            undo->BeginCompound(kActionNames[static_cast<size_t>(mode)]);
            m_Last.reset();
        }
        if (!m_StrokeSurface.IsValid() || event.phase == PointerPhase::Up)
            return;
        const auto& hit = *m_Hover;
        if (m_Last && (m_Settings->Mode == BrushMode::Auto ||
                       (hit.Entity == m_StrokeSurface && (hit.Point - *m_Last).Length() < m_Settings->Radius * 0.55f)))
            return;
        m_StrokeSurface = hit.Entity;
        m_Last = hit.Point;
        if (m_Settings->Mode == BrushMode::Auto)
            AutoPlace(hit);
        else if (m_Settings->Mode != BrushMode::Paint)
            EditPatches(hit, m_Settings->Radius, 0.45f);
        else
            Paint(hit, m_Settings->Radius, 0.95f);
    }

  private:
    bool PreparePreset(size_t index)
    {
        const auto& preset = kPresets[index];
        m_BrushTextures[index] = InstallBrushAsset(std::filesystem::path("Textures/Moss") / preset.File);
        m_Models[index] = InstallBrushAsset(std::filesystem::path("Models/Moss") / (std::string(preset.Name) + ".glb"));
        return !m_BrushTextures[index].IsNull() && !m_Models[index].IsNull();
    }
    bool IsBrushTexture(const GUID& texture) const
    {
        return !texture.IsNull() && std::find(m_BrushTextures.begin(), m_BrushTextures.end(), texture) != m_BrushTextures.end();
    }
    void FinishStroke()
    {
        if (m_StrokeSurface.IsValid())
        {
            for (const auto& [receiver, regions] : m_Receivers)
                BakeMossSurface(m_View, receiver, m_BrushTextures, regions);
            m_View.GetUndoRedoService()->EndCompound();
        }
        m_Receivers.Clear();
        m_StrokeSurface = {};
        m_Edited.Clear();
        m_Last.reset();
    }
    void Paint(const Scene::PickHit& hit, float radius, float opacity, bool bakeImmediately = true)
    {
        auto& world = m_View.GetWorld();
        const auto* parent = world.GetComponent<Components::WorldTransform>(hit.Entity);
        if (!parent || std::abs(glm::determinant(parent->Basis.GetGLM())) < 1e-8f)
            return;
        if (m_Settings->Mode == BrushMode::Auto)
        {
            const float minSpacing = MossAutoPatchSpacing(radius, m_Settings->Density);
            bool occupied = false;
            world.Query<ECS::Read<DecalProjector>, ECS::Read<Components::Parent>, ECS::Read<Components::Transform>>()
                .Each([&](ECS::EntityHandle, const DecalProjector& stamp, const Components::Parent& owner,
                          const Components::Transform& local)
                      {
                    if (owner.Entity != hit.Entity || !IsBrushTexture(stamp.Texture.Guid) || stamp.Opacity <= 0.0f) return;
                    Components::WorldTransform pose;
                    Components::ComposeWorldPose(*parent, local, pose);
                    occupied |= (pose.Position - hit.Point).Length() < minSpacing; });
            if (occupied)
                return;
        }
        const auto& normal = hit.WorldNormal;
        const Vector3 tangent = Vector3::Cross(std::abs(normal.y) > 0.9f ? Vector3(1, 0, 0) : Vector3(0, 1, 0), normal).Normalize();
        const Vector3 bitangent = Vector3::Cross(tangent, normal);
        const glm::mat3 basis(glm::vec3(tangent * (2 * radius)), glm::vec3(normal * (0.35f * radius)),
                              glm::vec3(bitangent * (2 * radius)));
        Components::Transform local;
        local.Position = Components::LocalPositionUnder(*parent, hit.Point);
        local.Basis = Mathematics::Matrix3x3(glm::inverse(parent->Basis.GetGLM()) * basis);
        DecalProjector decal;
        decal.Texture.Guid = m_BrushTextures[m_Settings->Preset];
        decal.Opacity = opacity;
        decal.Tint = PreviewDecalTint(m_Settings->Preset, m_Settings->MossOnly);
        decal.EdgeFeather = kPreviewEdgeFeather;
        decal.ModulateSurface = true;
        decal.Intensity = 3.0f;
        decal.AngleFade = true;
        Components::MossPatch patch;
        patch.Density = ClampMossDensity(m_Settings->Density);
        patch.MossOnly = m_Settings->MossOnly;
        const MossBrushRegion region{hit.Point, radius};
        m_View.GetUndoRedoService()->Execute(std::make_unique<MossStampCommand>(world, m_View.GetChangeNotifications(),
                                                                                hit.Entity, local, decal, patch,
                                                                                m_Models[m_Settings->Preset]));
        if (bakeImmediately)
        {
            if (!BakeMossSurface(m_View, hit.Entity, m_BrushTextures, std::span<const MossBrushRegion>(&region, 1), false))
                m_Receivers.GetOrInsert(hit.Entity).push_back(region);
        }
        else
        {
            m_Receivers.GetOrInsert(hit.Entity).push_back(region);
        }
    }
    bool ChangePatch(ECS::World& world, ECS::EntityHandle entity)
    {
        const auto mode = m_Settings->Mode;
        if (mode == BrushMode::Resize)
        {
            auto local = *world.GetComponent<Components::Transform>(entity);
            const auto& pose = *world.GetComponent<Components::WorldTransform>(entity);
            const float diameter = glm::length(pose.Basis.GetGLM()[0]);
            if (diameter <= 0.00001f || std::abs(diameter - 2 * m_Settings->Radius) < 0.00001f)
                return false;
            local.Basis.GetGLM() *= (2 * m_Settings->Radius / diameter);
            world.AddComponentImmediate(entity, local);
            return true;
        }
        auto decal = *world.GetComponent<DecalProjector>(entity);
        size_t index = m_Settings->Preset;
        if (mode == BrushMode::Randomize)
        {
            const size_t current = std::find(m_BrushTextures.begin(), m_BrushTextures.end(), decal.Texture.Guid) - m_BrushTextures.begin();
            index = (current + std::uniform_int_distribution<size_t>(1, kPresets.size() - 1)(m_Random)) % kPresets.size();
        }
        const auto* patch = world.GetComponent<Components::MossPatch>(entity);
        const bool mossOnly = patch ? patch->MossOnly : false;
        const auto* existing = world.GetComponent<Components::MeshRenderer>(entity);
        if (existing && decal.Texture.Guid == m_BrushTextures[index] &&
            (decal.Tint.a == 0 || existing->modelAssetGuid.Guid == m_Models[index]))
            return false;
        Components::MeshRenderer mesh = existing ? *existing : Components::MeshRenderer{};
        if (!existing)
            mesh.shadowCasting = Components::ShadowCasting::Off;
        mesh.modelAssetGuid.Guid = m_Models[index];
        mesh.meshGpuHandleId = 0;
        mesh.RenderLayers = Components::MeshRenderer{}.RenderLayers;
        decal.Texture.Guid = m_BrushTextures[index];
        decal.Tint = PreviewDecalTint(index, mossOnly);
        decal.EdgeFeather = kPreviewEdgeFeather;
        decal.ModulateSurface = true;
        decal.Intensity = 3.0f;
        world.AddComponentImmediate(entity, decal);
        world.AddComponentImmediate(entity, mesh);
        return true;
    }
    void EditPatches(const Scene::PickHit& hit, float radius, float factor)
    {
        auto& world = m_View.GetWorld();
        std::vector<ECS::EntityHandle> affected;
        world.Query<ECS::Read<DecalProjector>, ECS::Read<Components::Parent>, ECS::Read<Components::WorldTransform>>()
            .Each([&](ECS::EntityHandle entity, const DecalProjector& decal, const Components::Parent& parent,
                      const Components::WorldTransform& pose)
                  {
                if (parent.Entity == hit.Entity && IsBrushTexture(decal.Texture.Guid) &&
                    (decal.Opacity > 0.0f || (m_Settings->Mode != BrushMode::Wear && m_Settings->Mode != BrushMode::Auto)) &&
                    (pose.Position - hit.Point).Length() <= radius) affected.push_back(entity); });
        if (affected.empty()) return;
        // Snapshot the completed coat and its children for undo before changing the patch.
        SettleMossBakes(world.GetWorldId(), true);
        auto& regions = m_Receivers.GetOrInsert(hit.Entity);
        for (auto entity : affected)
        {
            const auto& pose = *world.GetComponent<Components::WorldTransform>(entity);
            const float previous = glm::length(pose.Basis.GetGLM()[0]) * 0.5f;
            regions.push_back({pose.Position, std::max(previous, radius)});
        }
        if (m_Settings->Mode == BrushMode::Erase)
        {
            std::vector<ECS::EntityHandle> erased;
            for (auto entity : affected)
            {
                auto subtree = DeleteEntitiesCommand::CollectSubtree(world, entity);
                erased.insert(erased.end(), subtree.begin(), subtree.end());
            }
            m_View.GetUndoRedoService()->Execute(std::make_unique<DeleteEntitiesCommand>(
                "Erase moss", &world, m_View.GetChangeNotifications(), std::move(erased)));
            return;
        }
        const auto mode = m_Settings->Mode;
        if (mode == BrushMode::Resize || mode == BrushMode::Replace || mode == BrushMode::Randomize)
        {
            for (auto entity : affected)
                if (world.HasComponent<Components::Transform>(entity) && m_Edited.Insert(entity))
                    CommitEntityComponentsEdit(world, entity, m_View.GetUndoRedoService(), m_View.GetChangeNotifications(),
                                               kActionNames[static_cast<size_t>(mode)], [&] { return ChangePatch(world, entity); });
            return;
        }
        const bool automatic = m_Settings->Mode == BrushMode::Auto;
        for (auto entity : affected)
            CommitEntityComponentsEdit(world, entity, m_View.GetUndoRedoService(), m_View.GetChangeNotifications(),
                                       "Wear moss", [&world, entity, factor, automatic]
                                       {
                const auto* decal = world.GetComponent<DecalProjector>(entity);
                if (!decal) return false;
                auto worn = *decal;
                worn.Opacity = automatic ? std::min(worn.Opacity, std::max(0.0f, 0.34f - factor))
                                         : std::max(0.0f, worn.Opacity - factor);
                if (worn.Opacity == decal->Opacity) return false;
                if (const auto* transform = world.GetComponent<Components::Transform>(entity);
                    transform && world.HasComponent<Components::MeshRenderer>(entity))
                {
                    auto flattened = *transform;
                    // Compress along the local growth axis and keep the footprint rooted. The small
                    // remaining thickness keeps a fully worn projector invertible for undo.
                    flattened.Basis.GetGLM()[1] *= std::max(0.01f, worn.Opacity) / std::max(0.01f, decal->Opacity);
                    world.AddComponentImmediate(entity, flattened);
                }
                world.AddComponentImmediate(entity, worn);
                return true; });
    }
    void AutoPlace(const Scene::PickHit& center)
    {
        const auto& normal = center.WorldNormal;
        const auto tangent = Vector3::Cross(std::abs(normal.y) > 0.9f ? Vector3(1, 0, 0) : Vector3(0, 1, 0), normal).Normalize();
        const auto side = Vector3::Cross(normal, tangent);
        const float radius = m_Settings->Radius;
        Scene::PickOptions options;
        options.RestrictToEntity = center.Entity;
        options.MaxDistance = 2 * radius;
        const auto* parent = m_View.GetWorld().GetComponent<Components::WorldTransform>(center.Entity);
        if (!parent)
            return;
        const auto origin = parent->Position;
        const int samples = MossAutoSampleCount(m_Settings->Density);
        for (int sample = 0; sample < samples; ++sample)
        {
            const float distance = radius * std::sqrt((sample + 0.5f) / static_cast<float>(samples));
            const float angle = (sample + m_Settings->Seed % 4096u) * 2.399963f;
            const auto offset = tangent * (distance * std::cos(angle)) + side * (distance * std::sin(angle));
            const auto hit = Editor::Picking::PickScene({center.Point + offset + normal * radius, normal * -1.0f}, m_View.GetWorld(), options);
            if (!hit.Hit || hit.Best.MeshBvhPending || Vector3::Dot(hit.Best.WorldNormal, normal) < 0.25f)
                continue;
            const auto local = hit.Best.Point - origin;
            const float coverage = MossCoverage(hit.Best.WorldNormal.y, local.x, local.y, local.z, m_Settings->Seed);
            if (coverage > 0.34f)
                Paint(hit.Best, radius * 0.26f, coverage, false);
            else
                EditPatches(hit.Best, radius * 0.28f, 0.34f - coverage);
        }
        // Batch all AutoPlace dabs into a single native bake call.
        if (auto* regions = m_Receivers.Find(center.Entity); regions && !regions->empty())
        {
            if (BakeMossSurface(m_View, center.Entity, m_BrushTextures, *regions, false))
                m_Receivers.Erase(center.Entity);
        }
    }

    UIElement::WeakRef<UIElement> m_Toolbar;
    SceneViewController& m_View;
    std::shared_ptr<BrushSettings> m_Settings;
    std::optional<Scene::PickHit> m_Hover;
    std::optional<WorldPosition> m_Last;
    ECS::EntityHandle m_StrokeSurface{};
    FlatSet<ECS::EntityHandle> m_Edited;
    FlatMap<ECS::EntityHandle, std::vector<MossBrushRegion>> m_Receivers;
    std::mt19937 m_Random{std::random_device{}()};
    std::array<GUID, kPresets.size()> m_Models{};
    std::array<GUID, kPresets.size()> m_BrushTextures{};
};
} // namespace

void UpdateMossBrushPalette(UIElement& toolbar, SceneViewController& view)
{
    auto* palette = toolbar.FindById("MossBrushPalette"_sid);
    if (view.GetActiveRegisteredToolId() != "mossPaint")
    {
        if (!toolbar.HasClass("hidden"))
            toolbar.AddClass("hidden");
        return;
    }
    auto* tool = dynamic_cast<MossBrush*>(view.GetRegisteredTool("mossPaint"));
    if (!tool)
        return;
    tool->BindToolbar(toolbar);
    const auto settings = tool->Settings();
    const bool firstMount = !palette;
    if (firstMount)
        palette = ControlLayoutLoader::Mount(toolbar, "UI/controls/MossBrush/MossBrush.uxml");
    if (!palette)
        return;
    toolbar.RemoveClass("hidden");
    auto* mode = dynamic_cast<Dropdown*>(palette->FindById("MossBrushMode"_sid));
    auto* radius = dynamic_cast<Slider*>(palette->FindById("MossBrushRadius"_sid));
    auto* size = dynamic_cast<Label*>(palette->FindById("MossBrushSize"_sid));
    auto* density = dynamic_cast<Slider*>(palette->FindById("MossBrushDensity"_sid));
    auto* densityValue = dynamic_cast<Label*>(palette->FindById("MossBrushDensityValue"_sid));
    auto* mossOnly = dynamic_cast<Checkbox*>(palette->FindById("MossBrushMossOnly"_sid));
    auto* seed = dynamic_cast<Dropdown*>(palette->FindById("MossBrushSeed"_sid));
    auto* caption = palette->FindById("MossBrushSeedCaption"_sid);
    if (!mode || !radius || !size || !density || !densityValue || !mossOnly || !seed || !caption)
        return;
    auto showSeed = [seed, caption](bool show)
    {
        for (UIElement* control : {static_cast<UIElement*>(seed), caption})
        {
            if (show)
                control->RemoveClass("hidden");
            else
                control->AddClass("hidden");
        }
    };
    if (firstMount)
    {
        auto* strip = dynamic_cast<EditorUI::PictureChoiceField*>(palette->FindById("MossBrushSwatches"_sid));
        if (!strip)
            return;
        std::vector<EditorUI::PictureChoiceField::Choice> choices;
        for (const auto& preset : kPresets)
            choices.push_back({preset.Name, {}, preset.PictureClass});
        strip->SetChoices(choices, settings->Preset);
        auto* panel = toolbar.GetParent();
        auto* toggle = panel ? panel->FindById("PinnedToolStrip.mossPaint"_sid) : nullptr;
        if (toggle)
            toggle->AddClass(kPresets[settings->Preset].PictureClass);
        strip->SetOnSelected([settings, toggleRef = UIElement::MakeWeakRef(toggle)](size_t index)
        {
            if (auto* button = toggleRef.Get())
            {
                button->RemoveClass(kPresets[settings->Preset].PictureClass);
                button->AddClass(kPresets[index].PictureClass);
            }
            settings->Preset = index;
        });
        mode->SetOptionsFromLabels({"Paint (1)", "Wear (2)", "Erase (3)", "Auto (4)", "Resize (5)", "Replace (6)", "Randomize (7)"});
        seed->SetOptionsFromLabels({"1", "2", "3", "4"});
        mode->SetOnValueChanged([mode, settings, showSeed](const std::string&)
                                {
            const int index = mode->GetSelectedIndex();
            settings->Mode = static_cast<BrushMode>(index);
            showSeed(settings->Mode == BrushMode::Auto); });
        seed->SetOnValueChanged([seed, settings](const std::string&)
                                { settings->Seed = seed->GetSelectedIndex() + 1; });
        radius->SetTooltip("Brush radius. Press [ to shrink or ] to grow in Scene View.");
        radius->SetMin(kMinRadius);
        radius->SetMax(kMaxRadius);
        auto updateRadius = [settings, size](const float& value)
        {
            settings->Radius = value;
            size->SetText(std::to_string(static_cast<int>(std::lround(100 * value))) + " cm");
        };
        radius->SetOnValueChanging(updateRadius);
        radius->SetOnValueChanged(updateRadius);
        density->SetTooltip("Moss tuft density multiplier (25% to 250%).");
        density->SetMin(kMossBrushMinDensity);
        density->SetMax(kMossBrushMaxDensity);
        auto updateDensity = [settings, densityValue](const float& value)
        {
            settings->Density = ClampMossDensity(value);
            densityValue->SetText(FormatDensityPercent(settings->Density));
        };
        density->SetOnValueChanging(updateDensity);
        density->SetOnValueChanged(updateDensity);
        mossOnly->SetTooltip("Paint 3D moss tufts only without baking or projecting the surface texture coat.");
        mossOnly->SetOnValueChanged([settings](const bool& value)
                                    { settings->MossOnly = value; });
    }
    const int index = static_cast<int>(settings->Mode);
    mode->SetSelectedIndexWithoutNotify(index);
    seed->SetSelectedIndexWithoutNotify(static_cast<int>(settings->Seed - 1));
    radius->SetValueWithoutNotify(settings->Radius);
    size->SetText(std::to_string(static_cast<int>(std::lround(100 * settings->Radius))) + " cm");
    density->SetValueWithoutNotify(settings->Density);
    densityValue->SetText(FormatDensityPercent(settings->Density));
    mossOnly->SetValueWithoutNotify(settings->MossOnly);
    showSeed(settings->Mode == BrushMode::Auto);
}

void RegisterMossBrush()
{
    SceneViewToolStripEntry entry;
    entry.Id = "mossPaint";
    entry.PinToToolbar = true;
    entry.ButtonClass = "moss-tool-toggle";
    entry.Tooltip = "Toggle moss painting and its bottom toolbar.";
    entry.CreateTool = [](SceneViewController& view)
    { return std::make_unique<MossBrush>(view, std::make_shared<BrushSettings>()); };
    SceneViewToolStripRegistry::Get().Register(std::move(entry));
}
} // namespace GameEngine::Editor
