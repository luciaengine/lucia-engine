#include "AjianMotionInspector.h"

#include "AjianExport.h"
#include "AjianGaitController.h"
#include "AjianMotionComponent.h"
#include "AjianMotionLibrary.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorSceneCommands.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Platform/Clipboard.h"
#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/CollapsibleInfoCard.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/SearchFieldWithFilter.h"
#include "UI/Controls/TextField.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::AjianMotion
{
namespace
{

using Comp = Components::AjianMotion;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

constexpr std::array<float, 5> kSpeedPresets = {0.25f, 0.5f, 0.75f, 1.0f, 1.5f};

int NearestSpeedPresetIndex(float speed)
{
    int bestIdx = 3;
    float bestDist = 1e9f;
    for (int i = 0; i < static_cast<int>(kSpeedPresets.size()); ++i)
    {
        const float d = std::abs(speed - kSpeedPresets[static_cast<std::size_t>(i)]);
        if (d < bestDist)
        {
            bestDist = d;
            bestIdx = i;
        }
    }
    return bestIdx;
}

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
    const std::string fullKey = "AjianMotion/" + std::string(key);
    bool& expanded = SectionExpandedState(fullKey, expandedByDefault);
    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (key == "library") raw->SetIconClass("ajian-sec-icon-library");
    else if (key == "playback") raw->SetIconClass("ajian-sec-icon-playback");
    else if (key == "locomotion") raw->SetIconClass("ajian-sec-icon-stride");
    else if (key == "gesture") raw->SetIconClass("ajian-sec-icon-gestures");
    else if (key == "sparse") raw->SetIconClass("ajian-sec-icon-sparse");
    else if (key == "stage") raw->SetIconClass("ajian-sec-icon-stage");
    else if (key == "export") raw->SetIconClass("ajian-sec-icon-io");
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

    static bool Capture(const EditTarget& target, Snapshot& bytes)
    {
        if (!target.IsValid())
            return false;
        const Comp* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const EditTarget& target, const Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        target.World->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const EditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
        if (target.OnAfterChange)
            target.OnAfterChange();
    }
};

void ApplyImmediate(const InspectorContext& ctx,
                    const std::string& label,
                    const std::function<void(Comp&)>& mutate,
                    const std::function<void()>& refresh)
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
        if (refresh)
            refresh();
        return;
    }

    EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refresh};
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
                    std::function<void(Comp&, float)> setter,
                    std::function<void()> refresh)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter, refresh](float value, bool commit) {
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
            if (refresh)
                refresh();
            return;
        }
        EditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refresh};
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

std::string FormatMotionCardText(const Comp& comp)
{
    std::string note;
    if (comp.SparseReconstructionMode)
    {
        note = "Sparse Pose Reconstruction (" + std::to_string(static_cast<int>(comp.SparsePoseCount)) +
               " input poses): analytical full-body IK from live Head/Hands/Feet targets.";
    }
    else if (comp.UseClipPlayback && !comp.GetClipPathView().empty())
    {
        note = "Imported Motion: " + std::string(comp.GetClipPathView()) + ".";
    }
    else if (comp.UseSkillPreset)
    {
        if (const AjianSkillPreset* p = FindAjianSkillByIndex(comp.SkillPresetIndex))
            note = std::string(p->Title) + " (" + p->Id + "): " + p->Caption + " — " + p->Note;
    }
    else
    {
        const auto mode = static_cast<AjianGaitMode>(
            std::clamp(static_cast<int>(comp.Mode), 0, static_cast<int>(AjianGaitMode::Turn)));
        note = std::string("Procedural Gait (") + AjianGaitModeToString(mode) + ", " +
               AjianTravelDirectionToString(static_cast<AjianTravelDirection>(comp.TravelDirection)) + ").";
    }
    return note + " MIT character-free runtime; external character packs are not bundled.";
}

std::filesystem::path ResolveImportFilePath(std::string_view rawPath)
{
    const std::string_view trimmed = TrimWhitespaceView(rawPath);
    const std::filesystem::path p(trimmed);
    std::error_code ec;
    if (std::filesystem::exists(p, ec))
        return p;
    const std::filesystem::path assetRoot = EngineCore::GetInstance().GetAssetManager().GetAssetRoot();
    const std::filesystem::path underAssets = assetRoot / p;
    if (std::filesystem::exists(underAssets, ec))
        return underAssets;
    if (assetRoot.has_parent_path())
    {
        const std::filesystem::path underProj = assetRoot.parent_path() / p;
        if (std::filesystem::exists(underProj, ec))
            return underProj;
    }
    return underAssets;
}

std::string WriteExportFile(const Comp& comp, bool asJson)
{
    const AjianGaitParams params = ExtractGaitParamsFromComponent(comp);
    std::string stem;
    AjianMotionClip clip;
    if (comp.SparseReconstructionMode)
    {
        stem = "ajian_sparse_" + std::to_string(static_cast<int>(comp.SparsePoseCount));
        clip.Name = stem;
        clip.Looping = comp.Looping;
        const float duration = std::clamp(comp.DurationSeconds, 0.25f, 15.0f);
        const float fps = std::clamp(comp.ExportFps, 12.0f, 120.0f);
        const int frames = std::max(2, static_cast<int>(std::round(duration * fps)) + 1);
        const float dt = duration / static_cast<float>(frames - 1);
        clip.Frames.reserve(static_cast<std::size_t>(frames));
        for (int i = 0; i < frames; ++i)
        {
            AjianMotionFrame f;
            f.TimeSeconds = static_cast<float>(i) * dt;
            EvaluateComponentPose(comp, f.TimeSeconds, f.Pose);
            clip.Frames.push_back(std::move(f));
        }
    }
    else if (comp.UseSkillPreset && FindAjianSkillByIndex(comp.SkillPresetIndex))
    {
        const AjianSkillPreset* preset = FindAjianSkillByIndex(comp.SkillPresetIndex);
        stem = "ajian_" + ReplaceAll(std::string(preset->Id), "/", "_");
        clip = BuildClipFromSkill(*preset, params, comp.ExportFps);
    }
    else
    {
        const auto mode = static_cast<AjianGaitMode>(
            std::clamp(static_cast<int>(comp.Mode), 0, static_cast<int>(AjianGaitMode::Turn)));
        stem = std::string("ajian_") + AjianGaitModeToString(mode);
        clip = BuildClipFromGait(mode, params, std::clamp(comp.DurationSeconds, 0.5f, 15.0f),
                                 comp.ExportFps, stem);
    }

    const std::filesystem::path dir =
        EngineCore::GetInstance().GetAssetManager().GetAssetRoot() / "Exports" / "AjianMotion";
    const std::filesystem::path outPath = dir / (stem + (asJson ? ".json" : ".bvh"));
    std::string err;
    if (!SaveAjianClipToFile(clip, outPath, asJson, comp.ExportFps, &err))
        return "Export failed: " + err;
    return "Exported " + outPath.filename().string() + " (" + std::to_string(clip.Frames.size()) + " frames)";
}

} // namespace

void BuildAjianMotionInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp comp = *compPtr;

    struct Readouts
    {
        EditorUI::CollapsibleInfoCard* TopCard = nullptr;
        Label* LibraryCount = nullptr;
        Label* CatalogCount = nullptr;
        Label* Elapsed = nullptr;
        Label* MappedBones = nullptr;
        Label* PromptSummary = nullptr;
        Label* ExportStatus = nullptr;
        std::string SearchQuery;
        std::string CategoryFilter = "all";
        std::string CatalogSearchQuery;
        std::string CatalogCategoryFilter = "all";
        std::string PathDraft;
    };
    auto state = std::make_shared<Readouts>();
    state->PathDraft = std::string(comp.GetClipPathView());

    auto refresh = [ctx, state]() {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;
        const Comp* c = w->GetComponent<Comp>(ctx.Entity);
        if (!c)
            return;
        if (state->TopCard)
            state->TopCard->SetText(FormatMotionCardText(*c));
        if (state->Elapsed)
        {
            state->Elapsed->SetText(FormatFixed(c->ElapsedSeconds, 2) + " / " +
                                    FormatFixed(std::max(0.25f, c->DurationSeconds), 2) + " s");
        }
        if (state->MappedBones)
            state->MappedBones->SetText(std::to_string(c->MappedBoneCount) + " bones");
        if (state->PromptSummary)
            state->PromptSummary->SetText(BuildAjianPromptSummary(*c));
    };

    state->TopCard = InspectorUI::AddInfoCard(ctx.Parent, FormatMotionCardText(comp));

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Enabled", comp.Enabled,
        [ctx, refresh](bool v) {
            ApplyImmediate(ctx, "Toggle Ajian Motion", [v](Comp& c) { c.Enabled = v; }, refresh);
        },
        "Enable or disable Ajian Motion evaluation on this entity.");

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Playing", comp.Playing,
        [ctx, refresh](bool v) {
            ApplyImmediate(ctx, "Toggle Ajian Playback", [v](Comp& c) { c.Playing = v; }, refresh);
        },
        "Advance motion playback continuously.");

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Loop", comp.Looping,
        [ctx, refresh](bool v) {
            ApplyImmediate(ctx, "Toggle Ajian Loop", [v](Comp& c) { c.Looping = v; }, refresh);
        },
        "Wrap playback continuously when reaching clip duration.");

    // 1. Searchable Motion & Skills65 Library
    if (Foldout* sec = AddSection(ctx.Parent, "library", "Motion & Skills Library", true))
    {
        UIElement* body = sec->GetContentContainer();
        auto search = std::make_unique<SearchFieldWithFilter>();
        SearchFieldWithFilter* searchRaw = search.get();
        searchRaw->AddClass("ajian-inspector-search");
        searchRaw->SetPlaceholder("Search 35 motions and skills");
        std::vector<Dropdown::Option> catOpts;
        catOpts.push_back({"all", "All Categories"});
        for (int i = 0; i <= static_cast<int>(AjianSkillCategory::SittingAndIdle); ++i)
            catOpts.push_back({std::to_string(i), AjianSkillCategoryToString(static_cast<AjianSkillCategory>(i))});
        searchRaw->SetFilterOptions(catOpts, 0);
        body->AddChild(std::move(search));

        state->LibraryCount = InspectorUI::AddReadoutRow(
            body, "Library Matches", nullptr,
            std::to_string(GetAjianSkillLibrary().size()) + " motions", nullptr);

        auto listScroll = std::make_unique<ScrollView>();
        listScroll->AddClass("ajian-inspector-scroll");
        auto listHost = std::make_unique<UIElement>();
        listHost->AddClass("ajian-inspector-list");
        UIElement* listRaw = listHost.get();
        listScroll->AddContent(std::move(listHost));
        body->AddChild(std::move(listScroll));

        auto rebuildList = [ctx, state, listRaw, refresh]() {
            if (!listRaw)
                return;
            listRaw->RemoveAllChildren();
            ECS::World* w = ResolveWorld(ctx);
            const Comp* cur = (w && ctx.Entity.IsValid() && w->IsValid(ctx.Entity))
                                  ? w->GetComponent<Comp>(ctx.Entity)
                                  : nullptr;
            const auto lib = GetAjianSkillLibrary();
            std::size_t visible = 0u;
            const std::string_view q = TrimWhitespaceView(state->SearchQuery);
            for (const AjianSkillPreset& preset : lib)
            {
                if (state->CategoryFilter != "all" &&
                    state->CategoryFilter != std::to_string(static_cast<int>(preset.Category)))
                    continue;
                if (!q.empty() &&
                    !ContainsIgnoreCase(preset.Id, q) &&
                    !ContainsIgnoreCase(preset.Title, q) &&
                    !ContainsIgnoreCase(AjianSkillCategoryToString(preset.Category), q) &&
                    !ContainsIgnoreCase(preset.SolverTag, q) &&
                    !ContainsIgnoreCase(preset.Caption, q) &&
                    !ContainsIgnoreCase(preset.Note, q))
                    continue;
                ++visible;

                auto btn = std::make_unique<Button>();
                btn->AddClass("small");
                btn->AddClass("secondary");
                btn->AddClass("ajian-inspector-item");
                if (cur && cur->UseSkillPreset && cur->SkillPresetIndex == preset.Index)
                    btn->AddClass("ajian-inspector-item-active");
                btn->SetText("[" + std::string(AjianSkillCategoryToString(preset.Category)) + "] " +
                             preset.Title + " · " + FormatFixed(preset.DurationSeconds, 1) + "s");
                btn->SetTooltip(std::string(preset.Id) + " — " + preset.Note);
                const std::int32_t idx = preset.Index;
                Button* btnRaw = btn.get();
                btn->SetOnClick([ctx, idx, listRaw, btnRaw, refresh](UIEvent&) {
                    if (const AjianSkillPreset* p = FindAjianSkillByIndex(idx))
                    {
                        if (listRaw)
                        {
                            for (const auto& child : listRaw->GetChildren())
                                child->RemoveClass("ajian-inspector-item-active");
                            if (btnRaw)
                                btnRaw->AddClass("ajian-inspector-item-active");
                        }
                        ApplyImmediate(ctx, std::string("Select Skill ") + p->Title,
                                       [p](Comp& c) { ApplySkillPresetToComponent(*p, c); }, refresh);
                    }
                });
                listRaw->AddChild(std::move(btn));
            }
            if (state->LibraryCount)
                state->LibraryCount->SetText(std::to_string(visible) + " / " + std::to_string(lib.size()) + " motions");
        };

        searchRaw->SetOnQueryChanging([state, rebuildList](const std::string& q) {
            state->SearchQuery = q;
            rebuildList();
        });
        searchRaw->SetOnQueryChanged([state, rebuildList](const std::string& q) {
            state->SearchQuery = q;
            rebuildList();
        });
        searchRaw->SetOnFilterChanged([state, rebuildList](const std::string& cat) {
            state->CategoryFilter = cat.empty() ? "all" : cat;
            rebuildList();
        });
        rebuildList();
    }

    // 1b. Upstream 500-Motion MIT Library
    if (Foldout* sec = AddSection(ctx.Parent, "catalog", "Motion Library (500 MIT Motions)", false))
    {
        sec->SetIconClass("ajian-sec-icon-library");
        UIElement* body = sec->GetContentContainer();
        InspectorUI::AddInfoCard(
            body,
            "All 500 standalone BVH clips are MIT-licensed (commercial use allowed). Clicking downloads once to Assets/Exports/AjianMotion/Library/ and plays immediately.");
        auto search = std::make_unique<SearchFieldWithFilter>();
        SearchFieldWithFilter* searchRaw = search.get();
        searchRaw->AddClass("ajian-inspector-search");
        searchRaw->SetPlaceholder("Search 500 MIT motions");
        searchRaw->SetFilterOptions(BuildAjianCatalogCategoryOptions(), 0);
        body->AddChild(std::move(search));

        state->CatalogCount = InspectorUI::AddReadoutRow(
            body, "Catalog Matches", nullptr,
            std::to_string(GetAjianCatalogMotions().size()) + " motions", nullptr);

        auto listScroll = std::make_unique<ScrollView>();
        listScroll->AddClass("ajian-inspector-scroll");
        auto listHost = std::make_unique<UIElement>();
        listHost->AddClass("ajian-inspector-list");
        UIElement* listRaw = listHost.get();
        listScroll->AddContent(std::move(listHost));
        body->AddChild(std::move(listScroll));

        auto postTarget = ctx.Parent->GetPostHandle();
        auto rebuildCatalog = std::make_shared<std::function<void()>>();
        *rebuildCatalog = [ctx, state, listRaw, postTarget, refresh, rebuildCatalog]() {
            if (!listRaw)
                return;
            listRaw->RemoveAllChildren();
            const auto& catalog = GetAjianCatalogMotions();
            constexpr std::size_t kMaxShown = 60u;
            std::size_t matches = 0u;
            std::size_t shown = 0u;
            for (const AjianCatalogMotion& item : catalog)
            {
                if (!MatchesAjianCatalogFilter(item, state->CatalogSearchQuery, state->CatalogCategoryFilter))
                    continue;
                ++matches;
                if (shown >= kMaxShown)
                    continue;
                ++shown;
                const bool cached = IsAjianLibraryMotionCached(item);
                auto btn = std::make_unique<Button>();
                btn->AddClass("small");
                btn->AddClass("secondary");
                btn->AddClass("ajian-inspector-item");
                std::string text = "[" + item.Category + "] " + item.Title + " · " +
                                   FormatFixed(item.DurationSeconds, 1) + "s";
                if (cached)
                    text += " [Cached]";
                btn->SetText(text);
                btn->SetTooltip(item.Id + " (MIT) — " + item.Description);
                btn->SetOnClick([ctx, state, item, postTarget, refresh, rebuildCatalog](UIEvent&) {
                    auto activateFile = [ctx, state, item, refresh](const std::filesystem::path& filePath) {
                        AjianMotionClip clip;
                        std::string err;
                        if (!LoadAjianClipFromFile(filePath, clip, &err))
                        {
                            if (state->ExportStatus)
                                state->ExportStatus->SetText("Load failed: " + err);
                            return;
                        }
                        std::string stored = filePath.generic_string();
                        const std::filesystem::path assetRoot =
                            EngineCore::GetInstance().GetAssetManager().GetAssetRoot();
                        std::error_code relEc;
                        const std::filesystem::path rel = std::filesystem::relative(filePath, assetRoot, relEc);
                        if (!relEc && !rel.empty() && !rel.generic_string().starts_with(".."))
                            stored = rel.generic_string();
                        const float dur = std::max(0.25f, clip.GetDurationSeconds());
                        ApplyImmediate(ctx, "Load MIT Motion " + item.Title, [stored, dur](Comp& c) {
                            c.SetClipPath(stored);
                            c.UseClipPlayback = true;
                            c.UseSkillPreset = false;
                            c.SparseReconstructionMode = false;
                            c.DurationSeconds = dur;
                            c.RequestSeek(0.0f);
                        }, refresh);
                        if (state->ExportStatus)
                            state->ExportStatus->SetText("Loaded " + item.Title);
                    };

                    if (IsAjianLibraryMotionCached(item))
                    {
                        activateFile(GetAjianLibraryCachePath(item));
                        return;
                    }
                    if (state->CatalogCount)
                        state->CatalogCount->SetText("Downloading " + item.Title + "…");
                    FetchAjianLibraryMotionAsync(
                        item,
                        [postTarget, activateFile, state, rebuildCatalog](
                            bool ok, const std::filesystem::path& localPath, const std::string& error) {
                            postTarget.Post([ok, localPath, error, activateFile, state, rebuildCatalog] {
                                if (!ok)
                                {
                                    if (state->CatalogCount)
                                        state->CatalogCount->SetText("Download failed: " + error);
                                    return;
                                }
                                Editor::EditorSceneCommands::Get().RegisterImportedAssets({localPath});
                                activateFile(localPath);
                                (*rebuildCatalog)();
                            });
                        });
                });
                listRaw->AddChild(std::move(btn));
            }
            if (state->CatalogCount)
            {
                std::string label = std::to_string(matches) + " / " + std::to_string(catalog.size()) + " motions";
                if (matches > kMaxShown)
                    label += " (showing first " + std::to_string(kMaxShown) + ")";
                state->CatalogCount->SetText(label);
            }
        };

        searchRaw->SetOnQueryChanging([state, rebuildCatalog](const std::string& q) {
            state->CatalogSearchQuery = q;
            (*rebuildCatalog)();
        });
        searchRaw->SetOnQueryChanged([state, rebuildCatalog](const std::string& q) {
            state->CatalogSearchQuery = q;
            (*rebuildCatalog)();
        });
        searchRaw->SetOnFilterChanged([state, rebuildCatalog](const std::string& cat) {
            state->CatalogCategoryFilter = cat.empty() ? "all" : cat;
            (*rebuildCatalog)();
        });
        (*rebuildCatalog)();
    }

    // 2. Transport & Playback
    if (Foldout* sec = AddSection(ctx.Parent, "playback", "Transport & Playback", true))
    {
        UIElement* body = sec->GetContentContainer();
        if (UIElement* cell = InspectorUI::AddActionRowButtons(
            body, "ajian-transport-row",
            {
                {"Restart", "Seek playback back to 0.00 s", [ctx, refresh] {
                    ApplyImmediate(ctx, "Restart Playback", [](Comp& c) {
                        c.RequestSeek(0.0f);
                        c.ElapsedSeconds = 0.0f;
                    }, refresh);
                }},
                {"Prev Frame", "Pause and step backward one frame", [ctx, refresh] {
                    ApplyImmediate(ctx, "Step Previous Frame", [](Comp& c) {
                        const float step = 1.0f / std::clamp(c.ExportFps, 12.0f, 120.0f);
                        const float dur = std::max(0.25f, c.DurationSeconds);
                        float t = c.ElapsedSeconds - step;
                        t = c.Looping ? (t < 0.0f ? t + dur : t) : std::max(0.0f, t);
                        c.Playing = false;
                        c.RequestSeek(t);
                        c.ElapsedSeconds = t;
                    }, refresh);
                }},
                {"Play / Pause", "Toggle continuous playback", [ctx, refresh] {
                    ApplyImmediate(ctx, "Toggle Playback", [](Comp& c) { c.Playing = !c.Playing; }, refresh);
                }},
                {"Next Frame", "Pause and step forward one frame", [ctx, refresh] {
                    ApplyImmediate(ctx, "Step Next Frame", [](Comp& c) {
                        const float step = 1.0f / std::clamp(c.ExportFps, 12.0f, 120.0f);
                        const float dur = std::max(0.25f, c.DurationSeconds);
                        float t = c.ElapsedSeconds + step;
                        t = c.Looping ? std::fmod(t, dur) : std::min(dur, t);
                        c.Playing = false;
                        c.RequestSeek(t);
                        c.ElapsedSeconds = t;
                    }, refresh);
                }},
            }))
            cell->AddClass("ajian-button-group");

        const std::vector<Dropdown::Option> speedOptions = {
            {"0.25", "0.25x"},
            {"0.50", "0.5x"},
            {"0.75", "0.75x"},
            {"1.00", "1.0x"},
            {"1.50", "1.5x"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Speed", speedOptions, NearestSpeedPresetIndex(comp.PlaybackSpeed),
                "Playback speed multiplier preset."))
        {
            dd->SetOnValueChanged([ctx, refresh](const std::string& val) {
                float s = 1.0f;
                try { s = std::stof(val); } catch (...) { s = 1.0f; }
                ApplyImmediate(ctx, "Change Playback Speed", [s](Comp& c) { c.PlaybackSpeed = s; }, refresh);
            });
        }

        const float maxDur = std::max(0.25f, comp.DurationSeconds);
        AddFloatSlider(body, ctx, "Scrub", std::clamp(comp.ElapsedSeconds, 0.0f, maxDur), 0.0f, maxDur, 0.0f,
                       "Seek playback timestamp along the motion.", "s",
                       [](Comp& c, float v) {
                           c.RequestSeek(v);
                           c.ElapsedSeconds = v;
                       },
                       refresh);

        state->Elapsed = InspectorUI::AddReadoutRow(body, "Elapsed / Length", nullptr, "0.00 / 4.00 s", nullptr);
        state->MappedBones = InspectorUI::AddReadoutRow(body, "Mapped Bones", nullptr, "0 bones", nullptr);
    }

    // 3. Stride & Steering
    if (Foldout* sec = AddSection(ctx.Parent, "locomotion", "Stride & Steering", true))
    {
        UIElement* body = sec->GetContentContainer();
        const std::vector<Dropdown::Option> travelOptions = {
            {"0", "Straight"},
            {"1", "Turn Left"},
            {"2", "Turn Right"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Travel Direction", travelOptions, static_cast<int>(comp.TravelDirection),
                "Upstream strideBar travel direction steering."))
        {
            dd->SetOnValueChanged([ctx, refresh](const std::string& val) {
                int idx = 0;
                try { idx = std::stoi(val); } catch (...) { idx = 0; }
                const auto dir = static_cast<Components::AjianTravelDirection>(std::clamp(idx, 0, 2));
                ApplyImmediate(ctx, "Change Travel Direction", [dir](Comp& c) { c.TravelDirection = dir; }, refresh);
            });
        }

        const std::vector<Dropdown::Option> modeOptions = {
            {"0", "Idle"}, {"1", "Walk"}, {"2", "Run"}, {"3", "Sprint"},
            {"4", "Wave"}, {"5", "Reach"}, {"6", "Turn"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Gait Mode", modeOptions, static_cast<int>(comp.Mode),
                "Locomotion or gesture mode synthesized onto the humanoid rig."))
        {
            dd->SetOnValueChanged([ctx, refresh](const std::string& val) {
                int idx = 0;
                try { idx = std::stoi(val); } catch (...) { idx = 0; }
                const auto mode = static_cast<Components::AjianGaitModeId>(std::clamp(idx, 0, 6));
                ApplyImmediate(ctx, "Change Gait Mode", [mode](Comp& c) {
                    c.Mode = mode;
                    c.UseSkillPreset = false;
                    c.UseClipPlayback = false;
                    c.SparseReconstructionMode = false;
                    c.SkillPresetIndex = -1;
                }, refresh);
            });
        }

        AddFloatSlider(body, ctx, "Stride Length", comp.StrideLength, 0.0f, 1.8f, 0.72f,
                       "Forward stride scaling.", "m", [](Comp& c, float v) { c.StrideLength = v; }, refresh);
        AddFloatSlider(body, ctx, "Cadence", comp.CadenceHz, 0.1f, 4.5f, 1.65f,
                       "Cycle frequency of the gait loop.", "Hz", [](Comp& c, float v) { c.CadenceHz = v; }, refresh);
        AddFloatSlider(body, ctx, "Step Height", comp.StepHeight, 0.0f, 0.45f, 0.14f,
                       "Peak knee lift during swing phase.", "m", [](Comp& c, float v) { c.StepHeight = v; }, refresh);
        AddFloatSlider(body, ctx, "Arm Swing", comp.ArmSwing, 0.0f, 1.8f, 0.65f,
                       "Counter-phase arm swing amplitude.", "", [](Comp& c, float v) { c.ArmSwing = v; }, refresh);
        AddFloatSlider(body, ctx, "Hip Bounce", comp.HipBounce, 0.0f, 0.15f, 0.04f,
                       "Vertical pelvis oscillation amplitude.", "m", [](Comp& c, float v) { c.HipBounce = v; }, refresh);
        AddFloatSlider(body, ctx, "Hip Sway", comp.HipSway, 0.0f, 0.15f, 0.03f,
                       "Lateral pelvis shift amplitude.", "m", [](Comp& c, float v) { c.HipSway = v; }, refresh);
        AddFloatSlider(body, ctx, "Torso Lean", comp.TorsoLeanDegrees, -20.0f, 35.0f, 6.0f,
                       "Forward spine lean angle.", "deg", [](Comp& c, float v) { c.TorsoLeanDegrees = v; }, refresh);
        AddFloatSlider(body, ctx, "Turn Rate", comp.TurnRateDegreesPerSec, -180.0f, 180.0f, 45.0f,
                       "Yaw angular velocity in Turn mode and curved travel.", "deg/s",
                       [](Comp& c, float v) { c.TurnRateDegreesPerSec = v; }, refresh);
    }

    // 4. Editable Gestures
    if (Foldout* sec = AddSection(ctx.Parent, "gesture", "Editable Gestures", true))
    {
        UIElement* body = sec->GetContentContainer();
        const std::vector<Dropdown::Option> gestures = {
            {"0", "None"},
            {"1", "Wave"},
            {"2", "Point"},
            {"3", "Beckon"},
            {"4", "Salute"},
            {"5", "Chop / Cut"},
            {"6", "Cheer"},
            {"7", "Think"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Gesture Preset", gestures, static_cast<int>(comp.GesturePreset),
                "Editable upper-body gesture overlay."))
        {
            dd->SetOnValueChanged([ctx, refresh](const std::string& val) {
                int idx = 0;
                try { idx = std::stoi(val); } catch (...) { idx = 0; }
                const auto preset = static_cast<Components::AjianGesturePreset>(std::clamp(idx, 0, 7));
                ApplyImmediate(ctx, "Change Gesture Preset", [preset](Comp& c) {
                    c.GesturePreset = preset;
                    if (preset != Components::AjianGesturePreset::None && c.GestureWeight <= 0.01f)
                        c.GestureWeight = 0.85f;
                }, refresh);
            });
        }

        AddFloatSlider(body, ctx, "Gesture Weight", comp.GestureWeight, 0.0f, 1.0f, 0.0f,
                       "Blend weight of editable gesture overlay.", "",
                       [](Comp& c, float v) { c.GestureWeight = v; }, refresh);
        AddFloatSlider(body, ctx, "Gesture Speed", comp.GestureSpeed, 0.2f, 4.0f, 1.25f,
                       "Oscillation speed of the gesture overlay.", "Hz",
                       [](Comp& c, float v) { c.GestureSpeed = v; }, refresh);
    }

    // 5. Sparse Pose Reconstruction (7 / 13 / 21)
    if (Foldout* sec = AddSection(ctx.Parent, "sparse", "Sparse Pose Reconstruction (7 / 13 / 21)", false))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Sparse Mode", comp.SparseReconstructionMode,
            [ctx, refresh](bool v) {
                ApplyImmediate(ctx, "Toggle Sparse Reconstruction", [v](Comp& c) {
                    c.SparseReconstructionMode = v;
                    if (v)
                    {
                        c.UseSkillPreset = false;
                        c.UseClipPlayback = false;
                    }
                }, refresh);
            },
            "Reconstruct full-body pose from sparse Head, Hands, and Feet targets.");

        const std::vector<Dropdown::Option> densityOptions = {
            {"7", "7 Input Poses"},
            {"13", "13 Input Poses"},
            {"21", "21 Input Poses"},
        };
        const int densityIdx = (comp.SparsePoseCount == Components::AjianSparseInputDensity::Poses7)
                                   ? 0
                                   : (comp.SparsePoseCount == Components::AjianSparseInputDensity::Poses13 ? 1 : 2);
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Input Poses", densityOptions, densityIdx,
                "Sparse reconstruction conditioning density (7, 13, or 21 poses)."))
        {
            dd->SetOnValueChanged([ctx, refresh](const std::string& val) {
                auto density = Components::AjianSparseInputDensity::Poses21;
                if (val == "7") density = Components::AjianSparseInputDensity::Poses7;
                else if (val == "13") density = Components::AjianSparseInputDensity::Poses13;
                ApplyImmediate(ctx, "Change Sparse Input Poses",
                               [density](Comp& c) { c.SparsePoseCount = density; }, refresh);
            });
        }

        AddFloatSlider(body, ctx, "Head X", comp.SparseHeadTarget.x, -0.6f, 0.6f, 0.0f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseHeadTarget.x = v; }, refresh);
        AddFloatSlider(body, ctx, "Head Y", comp.SparseHeadTarget.y, 0.9f, 2.1f, 1.62f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseHeadTarget.y = v; }, refresh);
        AddFloatSlider(body, ctx, "Head Z", comp.SparseHeadTarget.z, -0.6f, 0.8f, 0.0f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseHeadTarget.z = v; }, refresh);

        AddFloatSlider(body, ctx, "Left Hand X", comp.SparseLeftHandTarget.x, -1.0f, 0.5f, -0.35f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseLeftHandTarget.x = v; }, refresh);
        AddFloatSlider(body, ctx, "Left Hand Y", comp.SparseLeftHandTarget.y, 0.2f, 2.1f, 1.12f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseLeftHandTarget.y = v; }, refresh);
        AddFloatSlider(body, ctx, "Left Hand Z", comp.SparseLeftHandTarget.z, -0.6f, 0.9f, 0.25f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseLeftHandTarget.z = v; }, refresh);

        AddFloatSlider(body, ctx, "Right Hand X", comp.SparseRightHandTarget.x, -0.5f, 1.0f, 0.35f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseRightHandTarget.x = v; }, refresh);
        AddFloatSlider(body, ctx, "Right Hand Y", comp.SparseRightHandTarget.y, 0.2f, 2.1f, 1.12f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseRightHandTarget.y = v; }, refresh);
        AddFloatSlider(body, ctx, "Right Hand Z", comp.SparseRightHandTarget.z, -0.6f, 0.9f, 0.25f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseRightHandTarget.z = v; }, refresh);

        AddFloatSlider(body, ctx, "Left Foot X", comp.SparseLeftFootTarget.x, -0.6f, 0.3f, -0.10f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseLeftFootTarget.x = v; }, refresh);
        AddFloatSlider(body, ctx, "Left Foot Y", comp.SparseLeftFootTarget.y, 0.0f, 0.7f, 0.06f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseLeftFootTarget.y = v; }, refresh);
        AddFloatSlider(body, ctx, "Left Foot Z", comp.SparseLeftFootTarget.z, -0.6f, 0.6f, 0.0f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseLeftFootTarget.z = v; }, refresh);

        AddFloatSlider(body, ctx, "Right Foot X", comp.SparseRightFootTarget.x, -0.3f, 0.6f, 0.10f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseRightFootTarget.x = v; }, refresh);
        AddFloatSlider(body, ctx, "Right Foot Y", comp.SparseRightFootTarget.y, 0.0f, 0.7f, 0.06f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseRightFootTarget.y = v; }, refresh);
        AddFloatSlider(body, ctx, "Right Foot Z", comp.SparseRightFootTarget.z, -0.6f, 0.6f, 0.0f, nullptr, "m",
                       [](Comp& c, float v) { c.SparseRightFootTarget.z = v; }, refresh);
    }

    // 6. Stage View & Display
    if (Foldout* sec = AddSection(ctx.Parent, "stage", "Stage View & Display", true))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Show Skeleton", comp.ShowSkeleton,
            [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Show Skeleton", [v](Comp& c) { c.ShowSkeleton = v; }, refresh); },
            "Draw 3D skeleton gizmo lines in Scene View.");
        InspectorDrag::AddToggleRow(
            body, "Show Actor", comp.ShowActor,
            [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Show Actor", [v](Comp& c) { c.ShowActor = v; }, refresh); },
            "Toggle actor mesh presentation metadata.");
        InspectorDrag::AddToggleRow(
            body, "Show Scenery / Path", comp.ShowSceneryPath,
            [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Scenery Path", [v](Comp& c) { c.ShowSceneryPath = v; }, refresh); },
            "Draw stride path curve and footstep strike rings.");
        InspectorDrag::AddToggleRow(
            body, "Show Prop Trail", comp.ShowPropTrail,
            [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Prop Trail", [v](Comp& c) { c.ShowPropTrail = v; }, refresh); },
            "Draw live wrist/prop motion arc in Scene View.");
        InspectorDrag::AddToggleRow(
            body, "Focus Mode", comp.FocusMode,
            [ctx, refresh](bool v) { ApplyImmediate(ctx, "Toggle Focus Mode", [v](Comp& c) { c.FocusMode = v; }, refresh); },
            "Stage focus presentation flag.");

        const std::vector<Dropdown::Option> camOptions = {
            {"0", "Front 0 deg"},
            {"1", "Angle 42 deg"},
            {"2", "Side 90 deg"},
            {"3", "Back 180 deg"},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Camera Angle", camOptions, static_cast<int>(comp.CameraPreset),
                "Stage camera preset azimuth metadata."))
        {
            dd->SetOnValueChanged([ctx, refresh](const std::string& val) {
                int idx = 1;
                try { idx = std::stoi(val); } catch (...) { idx = 1; }
                const auto preset = static_cast<Components::AjianCameraPreset>(std::clamp(idx, 0, 3));
                ApplyImmediate(ctx, "Change Camera Preset", [preset](Comp& c) { c.CameraPreset = preset; }, refresh);
            });
        }
    }

    // 7. Import, Export & Prompt
    if (Foldout* sec = AddSection(ctx.Parent, "export", "Import, Export & Prompt", true))
    {
        UIElement* body = sec->GetContentContainer();
        if (TextField* pathField = InspectorUI::AddTextRow(
                body, "Open Motion Path", state->PathDraft,
                "Path to a 51-joint .json or .bvh clip (absolute or relative to Assets/)."))
        {
            pathField->SetPlaceholder("Exports/AjianMotion/ajian_Walk.json");
            pathField->SetOnValueChanging([state](const std::string& v) { state->PathDraft = v; });
            pathField->SetOnValueChanged([state](const std::string& v) { state->PathDraft = v; });
        }

        if (UIElement* cell = InspectorUI::AddActionRowButtons(
            body, "ajian-import-row",
            {
                {"Load Motion", "Import the specified .json or .bvh motion clip", [ctx, state, refresh] {
                    const std::filesystem::path resolved = ResolveImportFilePath(state->PathDraft);
                    AjianMotionClip clip;
                    std::string err;
                    if (!LoadAjianClipFromFile(resolved, clip, &err))
                    {
                        if (state->ExportStatus)
                            state->ExportStatus->SetText("Load failed: " + err);
                        return;
                    }
                    std::string stored = resolved.generic_string();
                    const std::filesystem::path assetRoot =
                        EngineCore::GetInstance().GetAssetManager().GetAssetRoot();
                    std::error_code relEc;
                    const std::filesystem::path rel = std::filesystem::relative(resolved, assetRoot, relEc);
                    if (!relEc && !rel.empty() && !rel.generic_string().starts_with(".."))
                        stored = rel.generic_string();
                    const float dur = std::max(0.25f, clip.GetDurationSeconds());
                    ApplyImmediate(ctx, "Load Motion Clip", [stored, dur](Comp& c) {
                        c.SetClipPath(stored);
                        c.UseClipPlayback = true;
                        c.UseSkillPreset = false;
                        c.SparseReconstructionMode = false;
                        c.DurationSeconds = dur;
                        c.RequestSeek(0.0f);
                    }, refresh);
                    if (state->ExportStatus)
                        state->ExportStatus->SetText("Loaded " + resolved.filename().string());
                }},
                {"Clear Clip", "Return to procedural evaluation", [ctx, state, refresh] {
                    state->PathDraft.clear();
                    ApplyImmediate(ctx, "Clear Imported Motion", [](Comp& c) {
                        c.SetClipPath("");
                        c.UseClipPlayback = false;
                    }, refresh);
                    if (state->ExportStatus)
                        state->ExportStatus->SetText("Cleared imported clip.");
                }},
            }))
            cell->AddClass("ajian-button-group");

        AddFloatSlider(body, ctx, "Export FPS", comp.ExportFps, 12.0f, 120.0f, 30.0f,
                       "Sampling rate used when exporting BVH or 51-joint JSON.", "fps",
                       [](Comp& c, float v) { c.ExportFps = v; }, refresh);

        if (UIElement* cell = InspectorUI::AddActionRowButtons(
            body, "ajian-export-row",
            {
                {"Export 51-Joint JSON", "Write a 51-joint JSON clip under Assets/Exports/AjianMotion/", [ctx, state] {
                    ECS::World* w = ResolveWorld(ctx);
                    if (w && ctx.Entity.IsValid() && w->IsValid(ctx.Entity))
                        if (const Comp* c = w->GetComponent<Comp>(ctx.Entity); c && state->ExportStatus)
                            state->ExportStatus->SetText(WriteExportFile(*c, true));
                }},
                {"Export BVH", "Write a BVH clip under Assets/Exports/AjianMotion/", [ctx, state] {
                    ECS::World* w = ResolveWorld(ctx);
                    if (w && ctx.Entity.IsValid() && w->IsValid(ctx.Entity))
                        if (const Comp* c = w->GetComponent<Comp>(ctx.Entity); c && state->ExportStatus)
                            state->ExportStatus->SetText(WriteExportFile(*c, false));
                }},
                {"Copy Prompt Summary", "Copy structured motion prompt summary to clipboard", [ctx, state] {
                    ECS::World* w = ResolveWorld(ctx);
                    if (w && ctx.Entity.IsValid() && w->IsValid(ctx.Entity))
                    {
                        if (const Comp* c = w->GetComponent<Comp>(ctx.Entity))
                        {
                            const std::string prompt = BuildAjianPromptSummary(*c);
                            Platform::SetClipboardText(prompt.c_str());
                            if (state->PromptSummary)
                                state->PromptSummary->SetText(prompt);
                            if (state->ExportStatus)
                                state->ExportStatus->SetText("Copied prompt summary to clipboard.");
                        }
                    }
                }},
            }))
            cell->AddClass("ajian-button-group");

        state->PromptSummary = InspectorUI::AddReadoutRow(
            body, "Prompt Summary", nullptr, BuildAjianPromptSummary(comp), nullptr);
        state->ExportStatus = InspectorUI::AddReadoutRow(body, "I/O Status", nullptr, "Ready", nullptr);
        refresh();
    }
}

} // namespace GameEngine::AjianMotion
