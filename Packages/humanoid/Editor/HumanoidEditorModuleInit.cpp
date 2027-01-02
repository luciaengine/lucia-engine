#include "HumanoidPanel.h"
#include "../Native/HairDynamics.h"

#include "Assets/AssetManager.h"
#include "Assets/ModelAsset.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Core/Engine.h"
#include "ECS/Components.h"
#include "ECS/World.h"
#include "ECS/ECSTemplates.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "DebugServer/DebugServerReply.h"
#include "Editor/Registries/AssetOpenerRegistry.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Logger/Logger.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/PathUtils.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>

namespace GameEngine::Humanoid
{
namespace
{
using Weights = Components::MorphTargetWeights;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

// A history step owns one weight. The renderer owns the mesh handles and applied weights.
struct MorphEdit
{
    ECS::World* World;
    ECS::EntityHandle Entity;
    Editor::EditorChangeNotifications* Notifications;
    uint32 Index;

    bool Write(float value) const
    {
        auto* weights = World->GetComponentForWrite<Weights>(Entity);
        if (!weights || Index >= weights->weightCount)
            return false;
        if (weights->weights[Index] != value)
        {
            weights->weights[Index] = value;
            ++weights->version;
        }
        return true;
    }

    static bool Capture(const MorphEdit& target, Snapshot& bytes)
    {
        const auto* weights = target.World->GetComponent<Weights>(target.Entity);
        if (!weights || target.Index >= weights->weightCount)
            return false;
        bytes.resize(sizeof(float));
        std::memcpy(bytes.data(), &weights->weights[target.Index], bytes.size());
        return true;
    }

    static bool Restore(const MorphEdit& target, const Snapshot& bytes)
    {
        if (bytes.size() != sizeof(float))
            return false;
        float value;
        std::memcpy(&value, bytes.data(), bytes.size());
        return target.Write(value);
    }

    static void Notify(const MorphEdit& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Weights>(target.World, target.Entity, kind);
    }
};

void AddMorph(const InspectorContext& context, uint32 index, const std::string& name, float current, float initial,
              std::string_view subject, float low = 0.f)
{
    const MorphEdit target{context.World, context.Entity, context.ChangeNotifications, index};
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [target, edit, undo = context.Undo, name](float value, bool commit) {
        if (!undo)
        {
            if (target.Write(value))
                MorphEdit::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (!*edit)
            *edit = undo->BeginInteractiveEdit("Change " + name,
                History::SnapshotTarget(target, MorphEdit::Capture, MorphEdit::Restore, MorphEdit::Notify));
        if (!*edit)
            return;
        if (commit)
        {
            target.Write(value);
            edit->Commit();
        }
        else
            edit->Preview([target, value] { target.Write(value); });
    };
    auto row = InspectorDrag::AddFloatSliderRow(context.Parent, name, current, std::min({low, current, initial}),
        std::max({1.f, current, initial}), [apply](float v) { apply(v, false); }, [apply](float v) { apply(v, true); });
    AddPropertyIcon(*row.Label, subject);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, initial);
}

void InspectMorphs(const InspectorContext& context);

class HumanoidEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{"humanoid", "Humanoid", "0.1.0", true};
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Weights>(InspectMorphs);
    }

    void SetPanel(UIElement::WeakRef<HumanoidPanel> panel)
    {
        m_Panel = std::move(panel);
        if (!m_PendingOpenPath.empty())
        {
            if (auto* current = m_Panel.Get())
            {
                const std::filesystem::path pending = std::move(m_PendingOpenPath);
                m_PendingOpenPath.clear();
                const bool isProject = LowerCaseExtension(pending) == ".humanoid";
                const std::string err = current->OpenFile(pending, isProject);
                if (!err.empty())
                    Logger::Log::Warning("Humanoid: could not open '{}': {}", PathToUtf8(pending), err);
            }
        }
    }

    bool OpenInPanel(const std::filesystem::path& path)
    {
        if (path.empty())
            return false;
        const std::string ext = LowerCaseExtension(path);
        if (ext != ".humanoid" && ext != ".glb")
            return false;
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error) || error)
            return false;
        Editor::EditorPanelRegistry::Get().OpenPanel("Humanoid");
        if (auto* panel = m_Panel.Get())
        {
            const std::string err = panel->OpenFile(path, ext == ".humanoid");
            if (!err.empty())
            {
                Logger::Log::Warning("Humanoid: could not open '{}': {}", PathToUtf8(path), err);
                return false;
            }
            return true;
        }
        m_PendingOpenPath = path;
        return true;
    }

    bool TryInvokeCommand(std::string_view method, const nlohmann::json& parameters,
                          nlohmann::json& result) override
    {
        if (method != "humanoid_open_glb")
            return false;
        auto* panel = m_Panel.Get();
        if (!panel)
        {
            result = Editor::RefuseRequest("Open the Humanoid panel first.");
            return true;
        }
        const std::string requested = parameters.is_object() ? parameters.value("path", std::string()) : std::string();
        if (requested.empty())
        {
            result = Editor::RefuseRequest("Provide path: a GLB file inside Assets/.");
            return true;
        }
        const std::filesystem::path assetRoot = EngineCore::GetInstance().GetResolvedAssetRoot();
        std::error_code error;
        const std::filesystem::path canonicalRoot = std::filesystem::weakly_canonical(assetRoot, error);
        std::filesystem::path input = PathFromUtf8(requested);
        if (!input.is_absolute() && requested.starts_with("Assets/"))
            input = input.lexically_relative("Assets");
        const std::filesystem::path resolved =
            input.is_absolute() ? std::filesystem::weakly_canonical(input, error)
                                : std::filesystem::weakly_canonical(canonicalRoot / input, error);
        if (error || RelativePathUnderRoot(resolved, canonicalRoot).empty())
        {
            result = Editor::RefuseRequest("path must resolve to a file inside the project's Assets folder.");
            return true;
        }
        const bool isProject = LowerCaseExtension(resolved) == ".humanoid";
        const std::string err = panel->OpenFile(resolved, isProject);
        if (!err.empty())
        {
            result = Editor::RefuseRequest(err);
            return true;
        }
        result = {{"opened", true},
                  {"path", PathToUtf8(RelativePathUnderRoot(resolved, canonicalRoot))},
                  {"skins", panel->GetSkinCount()},
                  {"animations", panel->GetAnimationNames()}};
        return true;
    }

private:
    UIElement::WeakRef<HumanoidPanel> m_Panel;
    std::filesystem::path m_PendingOpenPath;
};

HumanoidEditorPlugin s_Plugin;

void InspectMorphs(const InspectorContext& context)
{
    if (!context.World || !context.Parent)
        return;
    if (context.Entities.size() > 1)
    {
        auto hint = std::make_unique<Label>();
        hint->SetText("Select one mesh to edit its shape keys.");
        context.Parent->AddChild(std::move(hint));
        return;
    }
    const auto* weights = context.World->GetComponent<Weights>(context.Entity);
    const auto* renderer = context.World->GetComponent<Components::MeshRenderer>(context.Entity);
    if (!weights || !renderer)
        return;
    auto asset = EngineCore::GetInstance().GetAssetManager().GetAsset(renderer->modelAssetGuid.ToGuid());
    auto* model = dynamic_cast<ModelAsset*>(asset.get());
    const Mesh* mesh = model && renderer->meshId < model->GetMeshCount() ? &model->GetMesh(renderer->meshId) : nullptr;
    const bool hair = mesh && HairChannels::Matches(mesh->MorphTargets);
    const auto count = hair ? uint32(HairChannels::Left) : Weights::kMaxWeights;
    for (uint32 i = 0; i < std::min(weights->weightCount, count); ++i)
    {
        std::string name = mesh && i < mesh->MorphTargets.size() ? mesh->MorphTargets[i].Name : "";
        if (name.empty())
            name = "Target " + std::to_string(i + 1);
        const float initial = mesh && i < mesh->MorphTargetDefaultWeights.size() ? mesh->MorphTargetDefaultWeights[i] : 0.f;
        AddMorph(context, i, name, weights->weights[i], initial, mesh ? mesh->Name : name,
                 hair && i == HairChannels::Wind ? -1.f : 0.f);
    }
    if (model)
    {
        const std::filesystem::path modelPath = model->GetPath();
        const std::string ext = LowerCaseExtension(modelPath);
        if (ext == ".glb" || ext == ".humanoid")
        {
            InspectorUI::AddActionButton(
                context.Parent, "humanoid-open-row", "Open in Humanoid",
                [modelPath] { (void)s_Plugin.OpenInPanel(modelPath); },
                "Open this character model in the Humanoid panel.");
        }
    }
}

struct Registrar
{
    Registrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet({"humanoid", "Editor/UI/HumanoidIcons.css"});
        Editor::EditorPanelDescriptor panel;
        panel.TabIconClass = "humanoid-tab-icon";
        panel.PanelId = "Humanoid";
        panel.Title = "Humanoid";
        panel.AssetSourceAlias = "humanoid";
        panel.LayoutAssetPath = HumanoidPanel::kLayout;
        panel.StyleAssetPath = HumanoidPanel::kStyle;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = true;
        panel.Factory = [] {
            auto created = std::make_unique<HumanoidPanel>();
            s_Plugin.SetPanel(UIElement::MakeWeakRef(created.get()));
            return created;
        };
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));
        Editor::AssetOpenerRegistry::Get().Register(
            {"humanoid.project",
             [](std::string_view ext) { return ext == ".humanoid"; },
             [](const std::filesystem::path& path) { return s_Plugin.OpenInPanel(path); }});
        Editor::AssetOpenerRegistry::Get().Register(
            {"humanoid.glb",
             [](std::string_view ext) { return ext == ".glb"; },
             [](const std::filesystem::path& path) { return s_Plugin.OpenInPanel(path); }});
        Editor::EditorMenuRegistry::Get().RegisterAssetFileMenuItem(
            {"Open in Humanoid",
             10,
             {},
             [](const std::filesystem::path& file)
             {
                 const std::string ext = LowerCaseExtension(file);
                 return ext == ".humanoid" || ext == ".glb";
             },
             [](const std::filesystem::path& file) { (void)s_Plugin.OpenInPanel(file); }});
        Editor::EditorPluginRegistry::Get().RegisterPlugin(s_Plugin);
    }
};

Registrar s_Registrar;
}
}
