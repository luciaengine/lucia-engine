#include "CrayonHumansInspector.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "CrayonCharacterComponent.h"
#include "CrayonCharacterPreset.h"
#include "CrayonHumansDemoRig.h"
#include "CrayonHumansPanel.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::CrayonHumans
{
namespace
{

using Comp = Components::CrayonCharacter;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;
    const std::string fullKey = "CrayonHumans/" + std::string(key);
    bool& expanded = SectionExpandedState(fullKey, expandedByDefault);
    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (key == "sculpt") raw->SetIconClass("crayon-sec-icon-sculpt");
    else if (key == "face") raw->SetIconClass("crayon-sec-icon-face");
    else if (key == "skin") raw->SetIconClass("crayon-sec-icon-skin");
    else if (key == "hair") raw->SetIconClass("crayon-sec-icon-hair");
    else if (key == "clothes") raw->SetIconClass("crayon-sec-icon-clothes");
    else if (key == "animate") raw->SetIconClass("crayon-sec-icon-animate");
    else if (key == "attribution") raw->SetIconClass("crayon-sec-icon-export");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expanded);
    raw->SetOnExpandedChanged([&expanded](Foldout&, bool nowExpanded) { expanded = nowExpanded; });
    parent->AddChild(std::move(section));
    return raw;
}

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

int ParseIntSafe(const std::string& val, int fallback = 0)
{
    try
    {
        return std::stoi(val);
    }
    catch (...)
    {
        return fallback;
    }
}

struct EditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::function<void()> OnAfterChange;

    bool IsValid() const
    {
        return World && Entity.IsValid() && World->IsValid(Entity) && World->HasComponent<Comp>(Entity);
    }

    static bool Capture(const EditTarget& t, Snapshot& bytes)
    {
        if (!t.IsValid())
            return false;
        const Comp* c = t.World->GetComponent<Comp>(t.Entity);
        if (!c)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), c, sizeof(Comp));
        return true;
    }

    static bool Restore(const EditTarget& t, const Snapshot& bytes)
    {
        if (!t.IsValid() || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        t.World->AddComponentImmediate(t.Entity, restored);
        return true;
    }

    static void Notify(const EditTarget& t, Editor::EditChangeKind kind)
    {
        if (t.Notifications)
            t.Notifications->NotifyComponentChange<Comp>(t.World, t.Entity, kind);
        if (t.OnAfterChange)
            t.OnAfterChange();
    }
};

void ApplyImmediate(const InspectorContext& ctx,
                    const std::string& label,
                    const std::function<void(Comp&)>& mutate)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* existing = world->GetComponent<Comp>(ctx.Entity);
    if (!existing)
        return;

    auto write = [&]() {
        Comp next = *existing;
        mutate(next);
        world->AddComponentImmediate(ctx.Entity, next);
    };
    if (!ctx.Undo)
    {
        write();
        if (ctx.ChangeNotifications)
            ctx.ChangeNotifications->NotifyComponentCommit<Comp>(world, ctx.Entity);
        return;
    }
    EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, {}};
    auto edit = ctx.Undo->BeginInteractiveEdit(
        label, History::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore, EditTarget::Notify));
    if (!edit)
    {
        write();
        EditTarget::Notify(target, Editor::EditChangeKind::Commit);
        return;
    }
    write();
    edit.Commit();
}

void AddFloatSlider(UIElement* parent,
                    const InspectorContext& ctx,
                    const std::string& label,
                    float initial,
                    float minVal,
                    float maxVal,
                    float defaultVal,
                    const char* tooltip,
                    const char* unit,
                    std::function<void(Comp&, float)> setter)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter](float value, bool commit) {
        ECS::World* world = ResolveWorld(ctx);
        if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
            return;
        auto writeValue = [world, entity = ctx.Entity, setter, value]() {
            if (const Comp* cur = world->GetComponent<Comp>(entity))
            {
                Comp next = *cur;
                setter(next, value);
                world->AddComponentImmediate(entity, next);
            }
        };
        if (!ctx.Undo)
        {
            writeValue();
            if (ctx.ChangeNotifications)
            {
                ctx.ChangeNotifications->NotifyComponentChange<Comp>(
                    world, ctx.Entity, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            }
            return;
        }
        EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, {}};
        if (!*edit)
        {
            *edit = ctx.Undo->BeginInteractiveEdit(
                "Change " + label,
                History::SnapshotTarget(target, EditTarget::Capture, EditTarget::Restore, EditTarget::Notify));
        }
        if (!*edit)
        {
            writeValue();
            EditTarget::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (commit)
        {
            writeValue();
            edit->Commit();
            *edit = History::InteractiveEdit{};
        }
        else
        {
            edit->Preview([writeValue] { writeValue(); });
        }
    };

    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minVal, maxVal,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultVal);
}

std::string WriteSidecarFile(const Comp& c, bool exportFormatAsset)
{
    const auto presets = GetBuiltInCrayonPresets();
    const auto& preset = presets[std::min<std::size_t>(c.ArchetypeIndex, presets.size() - 1u)];
    const auto format = static_cast<CrayonExportFormat>(
        std::clamp<int>(c.ExportFormat, 0, static_cast<int>(kCrayonExportFormatCount) - 1));
    const auto lod = static_cast<CrayonLodQuality>(std::clamp<int>(c.LodQuality, 0, 4));

    CrayonAttributionInfo info;
    info.Title = preset.DisplayName;
    info.License = preset.AttributionLicense;
    info.Notes = "Made with Crayon Humans.";
    info.ExportFormat = CrayonExportFormatToString(format);
    info.LodQuality = CrayonLodQualityToString(lod);
    info.Modified = true;

    const std::string json = WriteAttributionSidecar(info);
    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "CrayonHumans";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::filesystem::path outPath = dir / (preset.Id + ".attribution.json");
    {
        std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return "Export failed: could not write sidecar.";
        out.write(json.data(), static_cast<std::streamsize>(json.size()));
    }

    if (!exportFormatAsset)
        return "Exported " + outPath.filename().string();

    std::filesystem::path assetPath;
    if (format == CrayonExportFormat::Glb || format == CrayonExportFormat::Vrm)
    {
        assetPath = dir / (preset.Id + CrayonExportFormatExtension(format));
        const std::vector<std::uint8_t> bytes = BuildCrayonCharacterGlbBytes(c);
        std::ofstream out(assetPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return "Export failed: could not write binary character asset.";
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    else if (format == CrayonExportFormat::Bvh)
    {
        assetPath = dir / (preset.Id + ".bvh");
        const std::string bvh = BuildCrayonBvhExport(c, 30u);
        std::ofstream out(assetPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return "Export failed: could not write BVH motion file.";
        out.write(bvh.data(), static_cast<std::streamsize>(bvh.size()));
    }
    else
    {
        assetPath = dir / (preset.Id + "." + ToLowerAscii(CrayonExportFormatToString(format)) + ".manifest.json");
        const std::string manifest = BuildCrayonExportManifest(c, info);
        std::ofstream out(assetPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open())
            return "Export failed: could not write export manifest.";
        out.write(manifest.data(), static_cast<std::streamsize>(manifest.size()));
    }
    Editor::EditorSceneCommands::Get().RegisterImportedAssets({assetPath, outPath});
    return "Exported " + assetPath.filename().string() + " + sidecar";
}

} // namespace

void BuildCrayonHumansInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp comp = *compPtr;

    InspectorUI::AddInfoCard(
        ctx.Parent,
        "Stylized humanoid character controller driving live skeleton proportions, 52-channel facial MorphTargetWeights, wardrobe/cloth parameters, and 33 procedural motions.");

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Enabled", comp.Enabled,
        [ctx](bool v) { ApplyImmediate(ctx, "Toggle Crayon Character", [v](Comp& c) { c.Enabled = v; }); },
        "Enable or disable live stylized proportion sculpting, facial expressions, and preview posing.");

    const auto presets = GetBuiltInCrayonPresets();
    std::vector<Dropdown::Option> archetypeOpts;
    archetypeOpts.reserve(presets.size());
    for (std::size_t i = 0; i < presets.size(); ++i)
        archetypeOpts.push_back({std::to_string(i), presets[i].DisplayName});

    if (Dropdown* dd = InspectorUI::AddDropdownRow(
            ctx.Parent, "Archetype", archetypeOpts, static_cast<int>(comp.ArchetypeIndex),
            "Apply one of the 8 stylized character proportion archetypes."))
    {
        dd->SetOnValueChanged([ctx](const std::string& val) {
            const int idx = ParseIntSafe(val, 1);
            ApplyImmediate(ctx, "Apply Crayon Archetype", [idx](Comp& c) {
                ApplyCrayonArchetypeToComponent(c, static_cast<std::size_t>(std::max(0, idx)));
            });
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        });
    }

    const std::vector<Dropdown::Option> buildOpts = {
        {"0", "Neutral"}, {"1", "Feminine"}, {"2", "Masculine"},
    };
    if (Dropdown* dd = InspectorUI::AddDropdownRow(
            ctx.Parent, "Base Build", buildOpts, static_cast<int>(comp.BaseBuild),
            "Base proportion blend (Neutral, Feminine, Masculine)."))
    {
        dd->SetOnValueChanged([ctx](const std::string& val) {
            const auto b = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, 2));
            ApplyImmediate(ctx, "Change Base Build", [b](Comp& c) { c.BaseBuild = b; });
        });
    }

    const std::vector<Dropdown::Option> restOpts = {{"0", "A-Pose"}, {"1", "T-Pose"}};
    if (Dropdown* dd = InspectorUI::AddDropdownRow(
            ctx.Parent, "Target Rest Pose", restOpts, static_cast<int>(comp.TargetRestPose),
            "Normalize rest arms between A-Pose and T-Pose."))
    {
        dd->SetOnValueChanged([ctx](const std::string& val) {
            const std::uint8_t rp = (val == "1") ? 1u : 0u;
            ApplyImmediate(ctx, "Change Target Rest Pose", [rp](Comp& c) { c.TargetRestPose = rp; });
        });
    }

    if (UIElement* cell = InspectorUI::AddActionRowButtons(ctx.Parent, "crayon-inspector-studio-row", {
        {"Open Crayon Humans Studio", "Open the full Crayon Humans dockable character studio panel.", [] {
            Editor::EditorPanelRegistry::Get().OpenPanel(CrayonHumansPanel::kPanelId);
        }},
    }))
    {
        cell->AddClass("crayon-button-group");
    }

    if (Foldout* sec = AddSection(ctx.Parent, "sculpt", "Body Sculpt & Proportions", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Height", comp.HeightMeters, 0.70f, 2.50f, 1.68f, "Overall character height.", "m", [](Comp& c, float v) { c.HeightMeters = v; });
        AddFloatSlider(body, ctx, "Age", comp.Age, 0.0f, 1.0f, 0.30f, "Macro age proportion blend.", "", [](Comp& c, float v) { c.Age = v; });
        AddFloatSlider(body, ctx, "Weight", comp.Weight, 0.0f, 1.0f, 0.50f, "Macro weight proportion blend.", "", [](Comp& c, float v) { c.Weight = v; });
        AddFloatSlider(body, ctx, "Muscle", comp.Muscle, 0.0f, 1.0f, 0.45f, "Macro muscle build blend.", "", [](Comp& c, float v) { c.Muscle = v; });
        AddFloatSlider(body, ctx, "Head Scale", comp.HeadScale, 0.65f, 2.10f, 1.15f, "Stylized head scale multiplier.", "x", [](Comp& c, float v) { c.HeadScale = v; });
        AddFloatSlider(body, ctx, "Neck Length", comp.NeckLength, 0.65f, 1.50f, 1.0f, "Neck height proportion.", "x", [](Comp& c, float v) { c.NeckLength = v; });
        AddFloatSlider(body, ctx, "Shoulder Width", comp.ShoulderWidth, 0.70f, 1.45f, 0.98f, "Upper torso width scale.", "x", [](Comp& c, float v) { c.ShoulderWidth = v; });
        AddFloatSlider(body, ctx, "Chest Depth", comp.ChestDepth, 0.70f, 1.45f, 1.0f, "Chest front-to-back depth.", "x", [](Comp& c, float v) { c.ChestDepth = v; });
        AddFloatSlider(body, ctx, "Waist Width", comp.WaistWidth, 0.70f, 1.45f, 1.0f, "Mid-torso width.", "x", [](Comp& c, float v) { c.WaistWidth = v; });
        AddFloatSlider(body, ctx, "Hip Width", comp.HipWidth, 0.70f, 1.45f, 1.0f, "Pelvis width scale.", "x", [](Comp& c, float v) { c.HipWidth = v; });
        AddFloatSlider(body, ctx, "Arm Length", comp.ArmLength, 0.65f, 1.40f, 1.0f, "Upper and lower arm length.", "x", [](Comp& c, float v) { c.ArmLength = v; });
        AddFloatSlider(body, ctx, "Leg Length", comp.LegLength, 0.65f, 1.40f, 1.0f, "Upper and lower leg length.", "x", [](Comp& c, float v) { c.LegLength = v; });
        AddFloatSlider(body, ctx, "Limb Bulk", comp.LimbBulk, 0.65f, 1.55f, 1.0f, "Limb thickness multiplier.", "x", [](Comp& c, float v) { c.LimbBulk = v; });
        AddFloatSlider(body, ctx, "Hand / Foot Scale", comp.HandFootScale, 0.70f, 1.65f, 1.0f, "Extremity scale multiplier.", "x", [](Comp& c, float v) { c.HandFootScale = v; });
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Source Rest Pose", restOpts, static_cast<int>(comp.SourceRestPose),
                "Expected rest posture of the source rig."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const std::uint8_t rp = (val == "1") ? 1u : 0u;
                ApplyImmediate(ctx, "Change Source Rest Pose", [rp](Comp& c) { c.SourceRestPose = rp; });
            });
        }
    }

    if (Foldout* sec = AddSection(ctx.Parent, "face", "Face & Expressions", false))
    {
        UIElement* body = sec->GetContentContainer();
        std::vector<Dropdown::Option> exprOpts;
        for (std::size_t i = 0; i < kCrayonExpressionPresetCount; ++i)
            exprOpts.push_back({std::to_string(i), CrayonExpressionPresetToString(static_cast<CrayonExpressionPreset>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Expression", exprOpts, static_cast<int>(comp.ExpressionPreset),
                "Facial expression preset driving MorphTargetWeights."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto e = static_cast<std::uint8_t>(
                    std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonExpressionPresetCount) - 1));
                ApplyImmediate(ctx, "Change Expression Preset", [e](Comp& c) { c.ExpressionPreset = e; });
            });
        }
        AddFloatSlider(body, ctx, "Expression Strength", comp.ExpressionStrength, 0.0f, 1.0f, 1.0f, "Expression intensity weight.", "", [](Comp& c, float v) { c.ExpressionStrength = v; });
        AddFloatSlider(body, ctx, "Brow Height", comp.BrowHeight, -1.0f, 1.0f, 0.0f, "Brow elevation.", "", [](Comp& c, float v) { c.BrowHeight = v; });
        AddFloatSlider(body, ctx, "Brow Tilt", comp.BrowTilt, -1.0f, 1.0f, 0.0f, "Outer brow angle.", "", [](Comp& c, float v) { c.BrowTilt = v; });
        AddFloatSlider(body, ctx, "Eye Size", comp.EyeSize, -1.0f, 1.0f, 0.0f, "Eye aperture scale.", "", [](Comp& c, float v) { c.EyeSize = v; });
        AddFloatSlider(body, ctx, "Eye Spacing", comp.EyeSpacing, -1.0f, 1.0f, 0.0f, "Horizontal eye spacing.", "", [](Comp& c, float v) { c.EyeSpacing = v; });
        AddFloatSlider(body, ctx, "Cheek Fullness", comp.CheekFullness, -1.0f, 1.0f, 0.0f, "Cheek puff / hollow sculpt.", "", [](Comp& c, float v) { c.CheekFullness = v; });
        AddFloatSlider(body, ctx, "Nose Length", comp.NoseLength, -1.0f, 1.0f, 0.0f, "Nose bridge length.", "", [](Comp& c, float v) { c.NoseLength = v; });
        AddFloatSlider(body, ctx, "Nose Width", comp.NoseWidth, -1.0f, 1.0f, 0.0f, "Nostril flare width.", "", [](Comp& c, float v) { c.NoseWidth = v; });
        AddFloatSlider(body, ctx, "Jaw Width", comp.JawWidth, -1.0f, 1.0f, 0.0f, "Jaw prominence.", "", [](Comp& c, float v) { c.JawWidth = v; });
        AddFloatSlider(body, ctx, "Mouth Width", comp.MouthWidth, -1.0f, 1.0f, 0.0f, "Mouth corner stretch / pucker.", "", [](Comp& c, float v) { c.MouthWidth = v; });
        AddFloatSlider(body, ctx, "Mouth Smile", comp.MouthSmile, -1.0f, 1.0f, 0.0f, "Mouth frown-to-smile blend.", "", [](Comp& c, float v) { c.MouthSmile = v; });
        AddFloatSlider(body, ctx, "Tongue Out", comp.TongueOut, 0.0f, 1.0f, 0.0f, "Tongue extension channel.", "", [](Comp& c, float v) { c.TongueOut = v; });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "skin", "Skin & Surface Look", false))
    {
        UIElement* body = sec->GetContentContainer();
        const std::vector<Dropdown::Option> displayOpts = {
            {"0", "Dressed / Textured"}, {"1", "Body / Clay"}, {"2", "Weights"}, {"3", "Wireframe / Mesh"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Display Mode", displayOpts, static_cast<int>(comp.DisplayMode),
                "Surface viewport rendering mode."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto m = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, 3));
                ApplyImmediate(ctx, "Change Display Mode", [m](Comp& c) { c.DisplayMode = m; });
            });
        }

        const std::vector<Dropdown::Option> styleOpts = {
            {"0", "Matte Clay"}, {"1", "Toon Rim"}, {"2", "Crayon Hatch"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Shading Style", styleOpts, static_cast<int>(comp.ShadingStyle),
                "Surface shading look preset."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const int idx = std::clamp(ParseIntSafe(val, 0), 0, 2);
                ApplyImmediate(ctx, "Change Shading Style", [idx](Comp& c) {
                    ApplyCrayonStylePresetToComponent(c, static_cast<std::size_t>(idx));
                });
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
            });
        }

        const auto tones = GetBuiltInCrayonSkinTones();
        std::vector<Dropdown::Option> toneOpts;
        for (std::size_t i = 0; i < tones.size(); ++i)
            toneOpts.push_back({std::to_string(i), tones[i].DisplayName});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Skin Tone", toneOpts, static_cast<int>(comp.SkinTonePreset),
                "Curated skin tone palette preset."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto t = static_cast<std::uint8_t>(
                    std::clamp(ParseIntSafe(val, 2), 0, static_cast<int>(GetBuiltInCrayonSkinTones().size()) - 1));
                ApplyImmediate(ctx, "Change Skin Tone", [t](Comp& c) { c.SkinTonePreset = t; });
            });
        }

        const std::vector<Dropdown::Option> lodOpts = {
            {"0", "LOD 0"}, {"1", "LOD 1"}, {"2", "LOD 2"}, {"3", "LOD 3"}, {"4", "Source"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "LOD Quality", lodOpts, static_cast<int>(comp.LodQuality),
                "Mesh detail level."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto l = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 1), 0, 4));
                ApplyImmediate(ctx, "Change LOD Quality", [l](Comp& c) { c.LodQuality = l; });
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
            });
        }
        const auto currentLod = static_cast<CrayonLodQuality>(std::clamp<int>(comp.LodQuality, 0, 4));
        InspectorUI::AddReadoutRow(
            body, "Triangle Budget", nullptr,
            FormatGroupedInteger(CrayonLodEstimatedTriangles(currentLod)) + " tris (" +
                CrayonLodQualityDescription(currentLod) + ")",
            nullptr);

        InspectorDrag::AddToggleRow(
            body, "Show Skeleton", comp.ShowSkeleton,
            [ctx](bool v) { ApplyImmediate(ctx, "Toggle Show Skeleton", [v](Comp& c) { c.ShowSkeleton = v; }); },
            "Draw the live 3D skeleton gizmo overlay in Scene View.");
        AddFloatSlider(body, ctx, "Rim Intensity", comp.RimIntensity, 0.0f, 1.0f, 0.18f, "Stylized rim highlight strength.", "", [](Comp& c, float v) { c.RimIntensity = v; });
        AddFloatSlider(body, ctx, "Hatch Density", comp.HatchDensity, 2.0f, 32.0f, 8.0f, "Cross-hatch line density.", "", [](Comp& c, float v) { c.HatchDensity = v; });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "hair", "Hair & Groom", false))
    {
        UIElement* body = sec->GetContentContainer();
        std::vector<Dropdown::Option> hairOpts;
        for (std::size_t i = 0; i < kCrayonHairStyleCount; ++i)
            hairOpts.push_back({std::to_string(i), CrayonHairStyleToString(static_cast<CrayonHairStyle>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Hairstyle", hairOpts, static_cast<int>(comp.HairStyle),
                "Hairstyle silhouette preset."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto h = static_cast<std::uint8_t>(
                    std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonHairStyleCount) - 1));
                ApplyImmediate(ctx, "Change Hairstyle", [h](Comp& c) { c.HairStyle = h; });
            });
        }
        AddFloatSlider(body, ctx, "Strand Length", comp.HairLength, 0.0f, 1.0f, 0.45f, "Hair strand length.", "", [](Comp& c, float v) { c.HairLength = v; });
        AddFloatSlider(body, ctx, "Volume", comp.HairVolume, 0.0f, 1.0f, 0.55f, "Hair silhouette volume.", "", [](Comp& c, float v) { c.HairVolume = v; });
        AddFloatSlider(body, ctx, "Curl", comp.HairCurl, 0.0f, 1.0f, 0.20f, "Hair curl wave factor.", "", [](Comp& c, float v) { c.HairCurl = v; });
        InspectorDrag::AddToggleRow(
            body, "Moving Hair", comp.MovingHair,
            [ctx](bool v) { ApplyImmediate(ctx, "Toggle Moving Hair", [v](Comp& c) { c.MovingHair = v; }); },
            "Enable dynamic hair physics.");
        AddFloatSlider(body, ctx, "Hair Stiffness", comp.HairStiffness, 0.0f, 1.0f, 0.50f, "Hair bending stiffness.", "", [](Comp& c, float v) { c.HairStiffness = v; });
        AddFloatSlider(body, ctx, "Hair Gravity", comp.HairGravity, 0.0f, 1.0f, 0.65f, "Hair gravity weight.", "", [](Comp& c, float v) { c.HairGravity = v; });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "clothes", "Clothes & Cloth Physics", true))
    {
        UIElement* body = sec->GetContentContainer();
        const auto looks = GetBuiltInCrayonOutfitLooks();
        std::vector<Dropdown::Option> lookOpts;
        for (std::size_t i = 0; i < looks.size(); ++i)
            lookOpts.push_back({std::to_string(i), looks[i].DisplayName});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Outfit Look", lookOpts, static_cast<int>(comp.OutfitLook),
                "Apply a complete curated outfit preset."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto l = static_cast<CrayonOutfitLook>(
                    std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonOutfitLookCount) - 1));
                ApplyImmediate(ctx, "Apply Outfit Look", [l](Comp& c) { ApplyCrayonOutfitLookToComponent(c, l); });
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
            });
        }

        std::vector<Dropdown::Option> topOpts;
        for (std::size_t i = 0; i < kCrayonTopGarmentCount; ++i)
            topOpts.push_back({std::to_string(i), CrayonTopGarmentToString(static_cast<CrayonTopGarment>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(body, "Top", topOpts, static_cast<int>(comp.TopGarment), "Upper garment."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto v = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonTopGarmentCount) - 1));
                ApplyImmediate(ctx, "Change Top Garment", [v](Comp& c) { c.TopGarment = v; });
            });
        }

        std::vector<Dropdown::Option> bottomOpts;
        for (std::size_t i = 0; i < kCrayonBottomGarmentCount; ++i)
            bottomOpts.push_back({std::to_string(i), CrayonBottomGarmentToString(static_cast<CrayonBottomGarment>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(body, "Bottom", bottomOpts, static_cast<int>(comp.BottomGarment), "Lower garment."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto v = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonBottomGarmentCount) - 1));
                ApplyImmediate(ctx, "Change Bottom Garment", [v](Comp& c) { c.BottomGarment = v; });
            });
        }

        std::vector<Dropdown::Option> shoeOpts;
        for (std::size_t i = 0; i < kCrayonFootwearCount; ++i)
            shoeOpts.push_back({std::to_string(i), CrayonFootwearToString(static_cast<CrayonFootwear>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(body, "Footwear", shoeOpts, static_cast<int>(comp.Footwear), "Footwear style."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto v = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonFootwearCount) - 1));
                ApplyImmediate(ctx, "Change Footwear", [v](Comp& c) { c.Footwear = v; });
            });
        }

        std::vector<Dropdown::Option> fabricOpts;
        for (std::size_t i = 0; i < kCrayonFabricTypeCount; ++i)
            fabricOpts.push_back({std::to_string(i), CrayonFabricTypeToString(static_cast<CrayonFabricType>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(body, "Fabric", fabricOpts, static_cast<int>(comp.FabricType), "Fabric material preset."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto f = static_cast<CrayonFabricType>(
                    std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonFabricTypeCount) - 1));
                ApplyImmediate(ctx, "Change Fabric", [f](Comp& c) { ApplyCrayonFabricPhysicsToComponent(c, f); });
                if (ctx.RequestInspectorRefresh)
                    ctx.RequestInspectorRefresh();
            });
        }

        AddFloatSlider(body, ctx, "Fit / Ease", comp.GarmentFit, 0.0f, 1.0f, 0.50f, "Garment tailoring ease.", "", [](Comp& c, float v) { c.GarmentFit = v; });
        InspectorDrag::AddToggleRow(
            body, "Moving Cloth", comp.MovingCloth,
            [ctx](bool v) { ApplyImmediate(ctx, "Toggle Moving Cloth", [v](Comp& c) { c.MovingCloth = v; }); },
            "Enable cloth physics response and wind gizmo.");
        AddFloatSlider(body, ctx, "Cloth Stiffness", comp.ClothStiffness, 0.0f, 1.0f, 0.48f, "Garment stretch resistance.", "", [](Comp& c, float v) { c.ClothStiffness = v; });
        AddFloatSlider(body, ctx, "Cloth Drape", comp.ClothDrape, 0.0f, 1.0f, 0.62f, "Garment drape looseness.", "", [](Comp& c, float v) { c.ClothDrape = v; });
        AddFloatSlider(body, ctx, "Cloth Damping", comp.ClothDamping, 0.0f, 1.0f, 0.35f, "Garment motion damping.", "", [](Comp& c, float v) { c.ClothDamping = v; });
        AddFloatSlider(body, ctx, "Wind Strength", comp.ClothWindStrength, 0.0f, 2.0f, 0.25f, "Cloth wind intensity.", "m/s", [](Comp& c, float v) { c.ClothWindStrength = v; });
        AddFloatSlider(body, ctx, "Wind Direction", comp.ClothWindDirectionDeg, -180.0f, 180.0f, 45.0f, "Cloth wind horizontal angle.", "deg", [](Comp& c, float v) { c.ClothWindDirectionDeg = v; });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "animate", "Animate & Motion Library", true))
    {
        UIElement* body = sec->GetContentContainer();
        const auto clips = GetBuiltInCrayonMotionClips();
        std::vector<Dropdown::Option> clipOpts;
        clipOpts.reserve(clips.size());
        for (const auto& clip : clips)
        {
            clipOpts.push_back({std::to_string(clip.Index),
                                std::string(CrayonMotionCategoryToString(clip.Category)) + " / " + clip.DisplayName});
        }
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Motion Clip", clipOpts, static_cast<int>(comp.PreviewPose),
                "Select from 33 built-in procedural motions across 14 upstream categories."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const int maxIdx = static_cast<int>(GetBuiltInCrayonMotionClips().size()) - 1;
                const auto p = static_cast<std::uint8_t>(std::clamp(ParseIntSafe(val, 0), 0, maxIdx));
                ApplyImmediate(ctx, "Change Motion Clip", [p](Comp& c) { c.PreviewPose = p; });
            });
        }

        InspectorDrag::AddToggleRow(
            body, "Play Preview", comp.AnimatePreview,
            [ctx](bool v) { ApplyImmediate(ctx, "Toggle Play Preview", [v](Comp& c) { c.AnimatePreview = v; }); },
            "Play or pause the active motion clip.");
        InspectorDrag::AddToggleRow(
            body, "Loop", comp.LoopAnimation,
            [ctx](bool v) { ApplyImmediate(ctx, "Toggle Loop Animation", [v](Comp& c) { c.LoopAnimation = v; }); },
            "Loop the motion clip continuously.");
        InspectorDrag::AddToggleRow(
            body, "Mirror Pose", comp.MirrorPose,
            [ctx](bool v) { ApplyImmediate(ctx, "Toggle Mirror Pose", [v](Comp& c) { c.MirrorPose = v; }); },
            "Mirror left and right limbs across the sagittal plane.");
        AddFloatSlider(body, ctx, "Playback Speed", comp.PreviewSpeed, 0.0f, 3.0f, 1.0f, "Playback speed multiplier.", "x", [](Comp& c, float v) { c.PreviewSpeed = v; });
        AddFloatSlider(body, ctx, "Scrub Time", comp.ScrubTime, 0.0f, 1.0f, 0.0f, "Normalized cycle scrub position when paused.", "", [](Comp& c, float v) {
            c.AnimatePreview = false;
            c.ScrubTime = v;
        });
    }

    if (Foldout* sec = AddSection(ctx.Parent, "attribution", "Export & CC BY 4.0 Attribution", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorUI::AddInfoCard(
            body,
            "Exported characters and sidecars preserve CC BY 4.0 attribution (\"Made with Crayon Humans\") under Assets/Exports/CrayonHumans/.");

        std::vector<Dropdown::Option> fmtOpts;
        for (std::size_t i = 0; i < kCrayonExportFormatCount; ++i)
            fmtOpts.push_back({std::to_string(i), CrayonExportFormatToString(static_cast<CrayonExportFormat>(i))});
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Export Format", fmtOpts, static_cast<int>(comp.ExportFormat),
                "Target character or motion export format."))
        {
            dd->SetOnValueChanged([ctx](const std::string& val) {
                const auto f = static_cast<std::uint8_t>(
                    std::clamp(ParseIntSafe(val, 0), 0, static_cast<int>(kCrayonExportFormatCount) - 1));
                ApplyImmediate(ctx, "Change Export Format", [f](Comp& c) { c.ExportFormat = f; });
            });
        }

        const auto& preset = presets[std::min<std::size_t>(comp.ArchetypeIndex, presets.size() - 1u)];
        CrayonAttributionInfo info;
        info.Title = preset.DisplayName;
        info.License = preset.AttributionLicense;
        info.Notes = "Made with Crayon Humans.";
        info.Modified = true;
        Label* status = InspectorUI::AddReadoutRow(body, "License Notice", nullptr, FormatAttributionNotice(info), nullptr);

        if (UIElement* cell = InspectorUI::AddActionRowButtons(body, "crayon-sidecar-row", {
            {"Export Sidecar", "Write a CC BY 4.0 attribution JSON sidecar.", [ctx, status] {
                ECS::World* w = ResolveWorld(ctx);
                if (w && ctx.Entity.IsValid() && w->IsValid(ctx.Entity))
                    if (const Comp* c = w->GetComponent<Comp>(ctx.Entity); c && status)
                        status->SetText(WriteSidecarFile(*c, false));
            }},
            {"Export Asset", "Write the selected export format plus CC BY 4.0 attribution sidecar.", [ctx, status] {
                ECS::World* w = ResolveWorld(ctx);
                if (w && ctx.Entity.IsValid() && w->IsValid(ctx.Entity))
                    if (const Comp* c = w->GetComponent<Comp>(ctx.Entity); c && status)
                        status->SetText(WriteSidecarFile(*c, true));
            }},
        }))
        {
            cell->AddClass("crayon-button-group");
        }
    }
}

} // namespace GameEngine::CrayonHumans
