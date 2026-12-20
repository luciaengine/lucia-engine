#include "SceneView/Moss/MossBrush.h"

#include "Assets/AssetManager.h"
#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Rendering/DecalProjector.h"
#include "Components/Transform.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "Scene/SceneRaycast.h"
#include "SceneView/Moss/MossDistribution.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewEvents.h"
#include "SceneView/SceneViewGizmos.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "SceneView/SceneViewTools.h"

#include "Types/StringId.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/PictureChoiceField.h"
#include "UI/Controls/Slider.h"
#include "UndoRedo/EntityComponentsEdit.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

namespace GameEngine::Editor
{
namespace
{
using namespace SceneTools;
using Components::DecalProjector;
using Mathematics::Vector3;
using Mathematics::WorldPosition;

enum class BrushMode
{
    Paint,
    Wear,
    Auto
};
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
    unsigned Seed = 1;
    size_t Preset = 0;
};

class MossStampCommand final : public IEditorCommand
{
  public:
    MossStampCommand(ECS::World& world, EditorChangeNotifications* changes, ECS::EntityHandle parent,
                     Components::Transform local, DecalProjector projector)
        : m_World(world), m_Changes(changes), m_Parent(parent), m_Local(local), m_Projector(projector) {}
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
        case BrushMode::Auto:
            return "Click a surface to grow patches and wear exposed areas.";
        }
        return {};
    }
    bool OnKeyEvent(const SceneKeyEvent&) override { return false; }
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
    void OnDeactivated() override { OnPointerLeave(); }
    void OnPointerEvent(const ScenePointerEvent& event) override
    {
        if (event.phase == PointerPhase::Up)
            FinishStroke();
        if (event.alt || event.button == PointerButton::Right)
            return;
        Scene::PickOptions options;
        options.WaitForMeshBvh = event.phase == PointerPhase::Down;
        const auto result = Scene::RaycastScene(event.Ray, m_View.GetWorld(), options);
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
            auto& engine = EngineCore::GetInstance();
            const auto directory = std::filesystem::path("Textures/Moss");
            const auto relative = directory / kPresets[m_Settings->Preset].File;
            const auto target = engine.GetResolvedAssetRoot() / relative;
            std::error_code error;
            std::filesystem::create_directories(target.parent_path(), error);
            if (error)
                return;
            std::filesystem::copy_file(ApplicationPaths::GetInstallAssetsRoot() / relative, target,
                                       std::filesystem::copy_options::skip_existing, error);
            if (error)
                return;
            const auto registered = engine.GetAssetManager().GetRegistry().RegisterAssetByPath(target);
            if (!registered.IsOk())
                return;
            m_Texture = registered.Value();
            if (m_Texture.IsNull())
                return;
            const auto& registry = engine.GetAssetManager().GetRegistry();
            for (size_t i = 0; i < kPresets.size(); ++i)
                m_BrushTextures[i] = registry.GetAssetGUID(target.parent_path() / kPresets[i].File);
            m_StrokeSurface = m_Hover->Entity;
            undo->BeginCompound(m_Settings->Mode == BrushMode::Auto ? "Auto place moss and wear" : m_Settings->Mode == BrushMode::Wear ? "Wear moss"
                                                                                                                                       : "Paint moss");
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
        else if (m_Settings->Mode == BrushMode::Wear)
            Wear(hit, m_Settings->Radius, 0.45f);
        else
            Paint(hit, m_Settings->Radius, 0.95f);
    }

  private:
    bool IsBrushTexture(const GUID& texture) const
    {
        return !texture.IsNull() && std::find(m_BrushTextures.begin(), m_BrushTextures.end(), texture) != m_BrushTextures.end();
    }
    void FinishStroke()
    {
        if (m_StrokeSurface.IsValid())
            m_View.GetUndoRedoService()->EndCompound();
        m_StrokeSurface = {};
        m_Last.reset();
    }
    void Paint(const Scene::PickHit& hit, float radius, float opacity)
    {
        auto& world = m_View.GetWorld();
        const auto* parent = world.GetComponent<Components::WorldTransform>(hit.Entity);
        if (!parent || std::abs(glm::determinant(parent->Basis.GetGLM())) < 1e-8f)
            return;
        if (m_Settings->Mode == BrushMode::Auto)
        {
            bool occupied = false;
            world.Query<ECS::Read<DecalProjector>, ECS::Read<Components::Parent>, ECS::Read<Components::Transform>>()
                .Each([&](ECS::EntityHandle, const DecalProjector& stamp, const Components::Parent& owner,
                          const Components::Transform& local)
                      {
                    if (owner.Entity != hit.Entity || !IsBrushTexture(stamp.Texture.Guid) || stamp.Opacity <= 0.0f) return;
                    Components::WorldTransform pose;
                    Components::ComposeWorldPose(*parent, local, pose);
                    occupied |= (pose.Position - hit.Point).Length() < radius * 0.5f; });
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
        decal.Texture.Guid = m_Texture;
        decal.Opacity = opacity;
        if (m_Settings->Preset == 0)
            decal.Tint = ColorLinear{0.49f, 0.77f, 0.23f, 1};
        decal.AngleFade = true;
        m_View.GetUndoRedoService()->Execute(std::make_unique<MossStampCommand>(world, m_View.GetChangeNotifications(),
                                                                                hit.Entity, local, decal));
    }
    void Wear(const Scene::PickHit& hit, float radius, float factor)
    {
        auto& world = m_View.GetWorld();
        std::vector<ECS::EntityHandle> affected;
        world.Query<ECS::Read<DecalProjector>, ECS::Read<Components::Parent>, ECS::Read<Components::WorldTransform>>()
            .Each([&](ECS::EntityHandle entity, const DecalProjector& decal, const Components::Parent& parent,
                      const Components::WorldTransform& pose)
                  {
                if (parent.Entity == hit.Entity && IsBrushTexture(decal.Texture.Guid) && decal.Opacity > 0.0f &&
                    (pose.Position - hit.Point).Length() <= radius) affected.push_back(entity); });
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
                world.SetComponentDirect(entity, worn);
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
        for (int sample = 0; sample < 30; ++sample)
        {
            const float distance = radius * std::sqrt((sample + 0.5f) / 30.0f);
            const float angle = (sample + m_Settings->Seed % 4096u) * 2.399963f;
            const auto offset = tangent * (distance * std::cos(angle)) + side * (distance * std::sin(angle));
            const auto hit = Scene::RaycastScene({center.Point + offset + normal * radius, normal * -1.0f}, m_View.GetWorld(), options);
            if (!hit.Hit || hit.Best.MeshBvhPending || Vector3::Dot(hit.Best.WorldNormal, normal) < 0.25f)
                continue;
            const auto local = hit.Best.Point - origin;
            const float coverage = MossCoverage(hit.Best.WorldNormal.y, local.x, local.y, local.z, m_Settings->Seed);
            if (coverage > 0.34f)
                Paint(hit.Best, radius * 0.26f, coverage);
            else
                Wear(hit.Best, radius * 0.28f, 0.34f - coverage);
        }
    }

    SceneViewController& m_View;
    std::shared_ptr<BrushSettings> m_Settings;
    std::optional<Scene::PickHit> m_Hover;
    std::optional<WorldPosition> m_Last;
    ECS::EntityHandle m_StrokeSurface{};
    GUID m_Texture{};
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
    auto* seed = dynamic_cast<Dropdown*>(palette->FindById("MossBrushSeed"_sid));
    auto* caption = palette->FindById("MossBrushSeedCaption"_sid);
    if (!mode || !radius || !size || !seed || !caption)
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
        auto* strip = palette->FindById("MossBrushSwatches"_sid);
        if (!strip)
            return;
        std::vector<EditorUI::PictureChoiceField::Choice> choices;
        for (const auto& preset : kPresets)
            choices.push_back({preset.Name, {}, preset.PictureClass});
        auto swatches = std::make_unique<EditorUI::PictureChoiceField>(std::move(choices), settings->Preset);
        swatches->SetOnSelected([settings](size_t index) { settings->Preset = index; });
        strip->AddChild(std::move(swatches));
        mode->SetOptionsFromLabels({"Paint", "Wear", "Auto moss and wear"});
        seed->SetOptionsFromLabels({"1", "2", "3", "4"});
        mode->SetOnValueChanged([mode, settings, showSeed](const std::string&)
                                {
            const int index = mode->GetSelectedIndex();
            settings->Mode = index == 2 ? BrushMode::Auto : index == 1 ? BrushMode::Wear : BrushMode::Paint;
            showSeed(index == 2); });
        seed->SetOnValueChanged([seed, settings](const std::string&)
                                { settings->Seed = seed->GetSelectedIndex() + 1; });
        radius->SetMin(0.05f);
        radius->SetMax(5.0f);
        auto updateRadius = [settings, size](const float& value)
        {
            settings->Radius = value;
            size->SetText(std::to_string(static_cast<int>(std::lround(100 * value))) + " cm");
        };
        radius->SetOnValueChanging(updateRadius);
        radius->SetOnValueChanged(updateRadius);
    }
    const int index = settings->Mode == BrushMode::Auto ? 2 : settings->Mode == BrushMode::Wear ? 1 : 0;
    mode->SetSelectedIndexWithoutNotify(index);
    seed->SetSelectedIndexWithoutNotify(static_cast<int>(settings->Seed - 1));
    radius->SetValueWithoutNotify(settings->Radius);
    size->SetText(std::to_string(static_cast<int>(std::lround(100 * settings->Radius))) + " cm");
    showSeed(index == 2);
}

void RegisterMossBrush()
{
    SceneViewToolStripEntry entry;
    entry.Id = "mossPaint";
    entry.PinToToolbar = true;
    entry.Icon = "editor:Textures/Moss/Brush.png";
    entry.Tooltip = "Toggle moss painting and its bottom toolbar.";
    entry.CreateTool = [](SceneViewController& view)
    { return std::make_unique<MossBrush>(view, std::make_shared<BrushSettings>()); };
    SceneViewToolStripRegistry::Get().Register(std::move(entry));
}
} // namespace GameEngine::Editor
