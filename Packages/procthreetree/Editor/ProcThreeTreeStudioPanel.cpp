#include "ProcThreeTreeStudioPanel.h"
#include "ECS/ECSTemplates.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Editor/EditorPaths.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"
#include "EditorChangeNotifications.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "ProcThreeTreeAssetExporter.h"
#include "ProcThreeTreeCommands.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeDragPayload.h"
#include "ProcThreeTreeEditorPlugin.h"
#include "ProcThreeTreeMatsynth.h"
#include "ProcThreeTreeRuntime.h"
#include "ProcThreeTreeThumbnails.h"
#include "ProcThreeTreeVirtualLibrary.h"
#include "Stylized/Vegetation.h"
#include "Stylized/VegetationPage.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/FloatField.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/SearchFieldWithFilter.h"
#include "UI/Controls/TextArea.h"
#include "UI/Controls/TextField.h"
#include "UI/EditorSearchBars.h"
#include "UI/Interaction/DragDrop/DragDropManager.h"
#include "UI/Interaction/Payload.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "UI/UIStyle.h"
#include "UI/UiPostHandle.h"
#include "UndoRedo/UndoRedoService.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace GameEngine::ProcThreeTreeEditor
{
namespace
{

constexpr size_t kLibraryOverscanRows = 3u;
constexpr size_t kLibraryPrewarmMaxQueued = 24u;
constexpr size_t kLibraryPrewarmLookahead = 12u;
constexpr auto kLibraryPrewarmDebounce = std::chrono::milliseconds(350);
constexpr float kLibraryGridCardW = 112.0f;
constexpr float kLibraryGridCardH = 174.0f;
constexpr float kLibraryGridGapPx = 6.0f;
constexpr float kLibraryListRowH = 64.0f;
constexpr float kLibraryDragThresholdPx = 5.0f;

std::string BuildVariantOverridesJson(const std::string& variant)
{
    return variant.empty()
        ? std::string("{}")
        : nlohmann::json({{"habit", variant}, {"variant", variant}}).dump();
}

ECS::World* ResolveActiveWorld(const ActiveSelectionSnapshot& sel)
{
    return sel.World ? sel.World : EngineCore::GetInstance().GetPrimaryWorld();
}

EntityMutationCallbacks MakeSpawnCallbacks(ECS::World* world)
{
    EntityMutationCallbacks cb{};
    cb.NotifyWorldStructureChanged = [world]() {
        Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    };
    cb.SelectEntity = [](ECS::EntityHandle entity) {
        Editor::EditorSceneCommands::Get().SelectEntity(entity);
    };
    return cb;
}

bool IsInsideActionsContainer(UIElement* target)
{
    for (UIElement* cur = target; cur; cur = cur->GetParent())
    {
        if (cur->HasClass("ptt-card-actions") || cur->HasClass("ptt-row-actions"))
            return true;
    }
    return false;
}

std::filesystem::path ResolveProjectAssetsDir()
{
    const Editor::EditorProjectPaths pp = Editor::GetCurrentEditorProjectPaths();
    std::error_code ec;
    if (std::filesystem::exists(pp.projectRoot / "Assets", ec))
        return pp.projectRoot / "Assets";
    return pp.projectRoot / "assets";
}

void SetDropdownLabels(Dropdown* dd, const std::vector<std::string>& labels, int selectedIndex = 0)
{
    if (!dd)
        return;
    dd->SetOptionsFromLabels(labels, selectedIndex);
}

void AdoptScrollViewContent(ScrollView* sv)
{
    if (!sv)
        return;
    std::vector<UIElement*> toMove;
    UIElement* hbar = sv->GetHorizontalScrollbar();
    for (const auto& child : sv->GetChildren())
    {
        if (!child || child.get() == hbar || child->HasClass("scroll-row"))
            continue;
        toMove.push_back(child.get());
    }
    for (UIElement* child : toMove)
        sv->AddContent(sv->TakeChild(child));
}

void SetPresetDropdownOptions(Dropdown* dd, const std::vector<std::string>& keys,
                              const ProcThreeTree::PresetVisualInfo* (*lookup)(std::string_view))
{
    if (!dd)
        return;
    std::vector<Dropdown::Option> options;
    options.reserve(keys.size());
    for (const std::string& key : keys)
    {
        Dropdown::Option opt{};
        opt.value = key;
        opt.label = key;
        if (const ProcThreeTree::PresetVisualInfo* visual = lookup(key))
        {
            opt.label = std::string(visual->Label);
            opt.pictureClass = std::string(visual->PictureClass);
            opt.description = std::string(visual->Description);
        }
        options.push_back(std::move(opt));
    }
    dd->SetOptions(options, options.empty() ? -1 : 0);
}

} // namespace

ProcThreeTreeStudioPanel::ProcThreeTreeStudioPanel()
    : AssetBoundDockPanel("Preset Library",
                          "procthreetree",
                          "Editor/UI/panels/ProcThreeTreeStudioPanel.uxml",
                          "Editor/UI/panels/ProcThreeTreeStudioPanel.css")
{
    AddClass("procthreetree-studio-panel");
}

ProcThreeTreeStudioPanel::~ProcThreeTreeStudioPanel()
{
    StopPreviewWorker();
    StopMaterialWorker();
    if (auto* sb = m_LibSearchBar.Get())
        EditorSearchBars::Unregister(sb);
}

void ProcThreeTreeStudioPanel::OnPostLayout()
{
    AssetBoundDockPanel::OnPostLayout();
    if (IsLayoutBound())
        ConsumePendingFocusPreset();
    if (m_ActiveTab != "library")
        return;
    UpdateLibraryVirtualWindow(false);
}

void ProcThreeTreeStudioPanel::OnLayoutBound()
{
    BindControls();
    PopulateDropdowns();
    ConsumePendingFocusPreset();
    SwitchTab(m_ActiveTab);
    RefreshCatalog();
    RefreshMaterials();
}

void ProcThreeTreeStudioPanel::OnLayoutReconciled()
{
    BindControls();
    PopulateDropdowns();
    ConsumePendingFocusPreset();
    SwitchTab(m_ActiveTab);
    RefreshCatalog();
    RefreshMaterials();
}

void ProcThreeTreeStudioPanel::SetStatus(const std::string& msg)
{
    if (m_ActiveTab == "stylized" && m_Vegetation)
        m_Vegetation->SetStatus(msg);
}

void ProcThreeTreeStudioPanel::BindControls()
{
    static constexpr const char* kPageScrollIds[] = {
        "ptt-page-library",
        "ptt-page-stylized",
        "ptt-page-materials",
        "ptt-page-describe",
        "ptt-page-forest",
        "ptt-page-branches",
        "ptt-page-surface",
        "ptt-page-export",
    };
    for (const char* pageId : kPageScrollIds)
        AdoptScrollViewContent(FindById<ScrollView>(HashStringId(pageId)).Get());

    BindVegetationPage();

    m_LibCountLabel = FindById<Label>("ptt-lib-count"_sid);
    m_LibScroll = FindById<ScrollView>("ptt-page-library"_sid);
    m_LibSearchBar = FindById<SearchFieldWithFilter>("ptt-lib-search-bar"_sid);
    m_LibVariant = FindById<Dropdown>("ptt-lib-variant"_sid);
    m_LibCategory = FindById<Dropdown>("ptt-lib-category"_sid);
    m_LibSort = FindById<Dropdown>("ptt-lib-sort"_sid);
    m_LibFavToggle = FindById<Button>("ptt-lib-fav-toggle"_sid);
    m_LibViewToggle = FindById<Button>("ptt-lib-view-toggle"_sid);
    m_LibSection = FindById<UIElement>("ptt-lib-section"_sid);
    m_LibList = FindById<UIElement>("ptt-lib-list"_sid);
    // Reset pooled raw pointers across layout binds/reconciliations.
    m_CatalogPool.clear();
    m_VisibleStart = 0;
    m_VisibleEnd = 0;
    m_VisibleColumns = 0;
    m_VisibleAvailW = 0.0f;
    EndCatalogGesture();
    if (auto* list = m_LibList.Get())
    {
        list->SetFocusable(true);
        list->RegisterEventHandler(kEventKeyDown, [this](UIEvent& e) { HandleCatalogKeyDown(e); });
    }

    m_DescInput = FindById<TextArea>("ptt-desc-input"_sid);
    m_DescOutput = FindById<Label>("ptt-desc-output"_sid);

    m_ForestSeed = FindById<IntField>("ptt-forest-seed"_sid);
    m_ForestCount = FindById<IntField>("ptt-forest-count"_sid);
    m_ForestSpecies = FindById<IntField>("ptt-forest-species"_sid);
    m_ForestSpacing = FindById<FloatField>("ptt-forest-spacing"_sid);
    m_ForestStatus = FindById<Label>("ptt-forest-status"_sid);

    m_RootSlope = FindById<FloatField>("ptt-root-slope"_sid);

    m_GrassPreset = FindById<Dropdown>("ptt-grass-preset"_sid);
    m_GrassSize = FindById<FloatField>("ptt-grass-size"_sid);
    m_GrassDensity = FindById<FloatField>("ptt-grass-density"_sid);
    m_GrassSeed = FindById<IntField>("ptt-grass-seed"_sid);
    m_HangSpecies = FindById<Dropdown>("ptt-hang-species"_sid);
    m_HangWidth = FindById<FloatField>("ptt-hang-width"_sid);
    m_HangHeight = FindById<FloatField>("ptt-hang-height"_sid);
    m_HangClimb = FindById<FloatField>("ptt-hang-climb"_sid);
    m_HangSpread = FindById<FloatField>("ptt-hang-spread"_sid);

    m_ShaderPreset = FindById<Dropdown>("ptt-shader-preset"_sid);
    m_ShaderJson = FindById<TextArea>("ptt-shader-json"_sid);
    m_ExportStatus = FindById<Label>("ptt-exp-status"_sid);

    m_MatCategory = FindById<Dropdown>("ptt-mat-category"_sid);
    m_MatRes = FindById<Dropdown>("ptt-mat-res"_sid);
    m_MatSeed = FindById<IntField>("ptt-mat-seed"_sid);
    m_MatChannel = FindById<Dropdown>("ptt-mat-channel"_sid);
    m_MatCount = FindById<Label>("ptt-mat-count"_sid);
    m_MatStatus = FindById<Label>("ptt-mat-status"_sid);
    m_MatGrid = FindById<UIElement>("ptt-mat-grid"_sid);
    m_MatCards.clear();
    m_MatThumbs.clear();

    if (auto* host = FindById<UIElement>("ptt-package-presets"_sid).Get())
    {
        host->RemoveAllChildren();
        const auto folders = Editor::EditorAssetsVirtualLibraryRegistry::Get().GetPresetFolders();
        if (folders.empty())
            host->AddClass("ptt-hidden");
        else
            host->RemoveClass("ptt-hidden");
        for (const auto& folder : folders)
        {
            auto dropdown = std::make_unique<Dropdown>();
            dropdown->SetId("ptt-presets-" + folder->Path);
            dropdown->AddClass("inspector-dropdown");
            dropdown->SetMode(Dropdown::Mode::Ui);
            dropdown->SetMaxPopupHeight(464.0f);
            std::vector<Dropdown::Option> options;
            Dropdown::Option title{};
            title.label = folder->Label;
            options.push_back(title);
            for (const auto& item : folder->Items)
            {
                Dropdown::Option opt{};
                opt.value = item.Key;
                opt.label = item.Label;
                opt.pictureClass = item.PictureClass;
                opt.description = item.Description;
                opt.action = true;
                options.push_back(std::move(opt));
            }
            dropdown->SetOptions(options, 0);
            dropdown->SetOnAction([folder](const std::string& key) {
                for (const auto& item : folder->Items)
                    if (item.Key == key && item.Open)
                        item.Open();
            });
            host->AddChild(std::move(dropdown));
        }
    }

    // Tab buttons
    const std::pair<const char*, const char*> tabs[] = {
        {"ptt-tab-library", "library"},
        {"ptt-tab-stylized", "stylized"},
        {"ptt-tab-materials", "materials"},
        {"ptt-tab-describe", "describe"},
        {"ptt-tab-forest", "forest"},
        {"ptt-tab-branches", "branches"},
        {"ptt-tab-surface", "surface"},
        {"ptt-tab-export", "export"},
    };
    for (const auto& [btnId, tabId] : tabs)
    {
        if (auto* btn = FindById<Button>(HashStringId(btnId)).Get())
        {
            const std::string target = tabId;
            btn->SetOnClick([this, target](UIEvent&) { SwitchTab(target); });
        }
    }

    // Library controls
    if (auto* sb = m_LibSearchBar.Get())
    {
        if (auto* field = sb->GetField())
            field->AddClass("panel-search-field");
        if (auto* icon = sb->GetSearchIcon())
            icon->AddClass("panel-search-icon");
        if (auto* filter = sb->GetFilter())
            filter->AddClass("panel-search-filter");
        if (auto* clear = sb->GetClearButton())
            clear->AddClass("panel-search-clear");
        EditorSearchBars::RegisterInToolbar(sb);
        EditorSearchBars::RegisterHintTarget(sb);
        sb->SetOnQueryChanging([this](const std::string&) {
            if (m_ActiveTab == "materials") RefreshMaterials();
            else RefreshCatalog();
        });
        sb->SetOnQueryChanged([this](const std::string&) {
            if (m_ActiveTab == "materials") RefreshMaterials();
            else RefreshCatalog();
        });
        sb->SetOnFilterChanged([this](const std::string& val) {
            m_SelectedKind = (val == "all") ? std::string{} : val;
            RefreshCatalog();
        });
    }
    if (auto* sv = m_LibScroll.Get())
        sv->SetOnScrollChanged([this](float, float) { UpdateLibraryVirtualWindow(false); });
    if (auto* dd = m_LibVariant.Get())
    {
        dd->SetAutoWidthPopup(true);
        dd->SetOnValueChanged([this](const std::string&) { RefreshCatalog(); });
    }
    if (auto* dd = m_LibCategory.Get())
    {
        dd->SetAutoWidthPopup(true);
        dd->SetOnValueChanged([this](const std::string&) { RefreshCatalog(); });
    }
    if (auto* dd = m_LibSort.Get())
    {
        dd->SetAutoWidthPopup(true);
        dd->SetOnValueChanged([this](const std::string&) { RefreshCatalog(); });
    }
    if (auto* dd = m_GrassPreset.Get())
        dd->SetAutoWidthPopup(true);
    if (auto* dd = m_HangSpecies.Get())
        dd->SetAutoWidthPopup(true);
    if (auto* dd = m_ShaderPreset.Get())
        dd->SetAutoWidthPopup(true);

    // Materials tab (Matsynth)
    if (auto* dd = m_MatCategory.Get())
    {
        dd->SetAutoWidthPopup(true);
        std::vector<Dropdown::Option> catOpts = {
            {"", "All Categories"},
            {"core", "Core"},
            {"bark", "Bark"},
            {"rock", "Rock & Cliff"},
            {"ground", "Ground & Litter"},
            {"masonry", "Masonry & Paving"},
            {"snow", "Snow & Ice"},
        };
        dd->SetOptions(catOpts, 0);
        dd->SetOnValueChanged([this](const std::string&) { RefreshMaterials(); });
    }
    if (auto* dd = m_MatRes.Get())
    {
        dd->SetAutoWidthPopup(true);
        std::vector<Dropdown::Option> resOpts = {
            {"256", "256 px"},
            {"512", "512 px"},
            {"1024", "1024 px"},
            {"2048", "2048 px"},
        };
        dd->SetOptions(resOpts, 1);
    }
    if (auto* f = m_MatSeed.Get())
        f->SetValueWithoutNotify(1);
    if (auto* btn = FindById<Button>("ptt-mat-shuffle"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            static std::mt19937 rng{std::random_device{}()};
            std::uniform_int_distribution<int> dist(1, 999999);
            if (auto* f = m_MatSeed.Get())
                f->SetValueWithoutNotify(dist(rng));
            if (!m_SelectedMaterial.empty())
                RequestMaterialPreview(m_SelectedMaterial);
        });
    }
    if (auto* dd = m_MatChannel.Get())
    {
        dd->SetAutoWidthPopup(true);
        std::vector<Dropdown::Option> chOpts = {
            {"material", "3D Material"},
            {"albedo", "Albedo"},
            {"normal", "Normal"},
            {"roughness", "Roughness"},
            {"ao", "AO"},
            {"height", "Height"},
        };
        dd->SetOptions(chOpts, 0);
        dd->SetOnValueChanged([this](const std::string&) {
            if (!m_SelectedMaterial.empty())
                RequestMaterialPreview(m_SelectedMaterial);
        });
    }
    if (auto* btn = FindById<Button>("ptt-mat-bake"_sid).Get())
    {
        btn->SetTooltip("Generate PBR textures (Albedo, Normal, ORM, Height) and save a .material asset to Assets/PresetLibrary/Materials/.");
        btn->SetOnClick([this](UIEvent&) {
            if (m_SelectedMaterial.empty())
            {
                SetMaterialStatus("Select a material preset first.");
                return;
            }
            const auto summary = ProcThreeTreeAssetExporter::BakeMatsynthMaterial(
                ResolveProjectAssetsDir(),
                m_SelectedMaterial,
                GetSelectedMaterialResolution(),
                GetSelectedMaterialSeed());
            SetMaterialStatus(summary.Message);
        });
    }
    if (auto* btn = FindById<Button>("ptt-mat-apply"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            if (m_SelectedMaterial.empty())
            {
                SetMaterialStatus("Select a material preset first.");
                return;
            }
            nlohmann::json patch;
            patch["matsynthMaterial"] = m_SelectedMaterial;
            patch["matsynthSize"] = GetSelectedMaterialResolution();
            patch["matsynthSeed"] = GetSelectedMaterialSeed();
            ApplySelectedRecipePatch(patch.dump(), "Apply Matsynth Material");
            SetMaterialStatus("Applied " + m_SelectedMaterial + " to selected entity.");
        });
    }
    if (auto* btn = m_LibFavToggle.Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            m_OnlyFavourites = !m_OnlyFavourites;
            RefreshCatalog();
        });
    }
    if (auto* btn = m_LibViewToggle.Get())
    {
        btn->SetText(m_GridView ? "List view" : "Grid view");
        btn->SetOnClick([this](UIEvent&) {
            m_GridView = !m_GridView;
            if (auto* b = m_LibViewToggle.Get())
                b->SetText(m_GridView ? "List view" : "Grid view");
            RefreshCatalog();
        });
    }
    if (auto* btn = FindById<Button>("ptt-lib-clear"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            if (auto* sb = m_LibSearchBar.Get())
            {
                sb->SetValue("");
                if (auto* f = sb->GetFilter())
                    f->SetSelectedIndexWithoutNotify(0);
            }
            m_SelectedKind.clear();
            if (auto* dd = m_LibVariant.Get()) dd->SetSelectedIndexWithoutNotify(0);
            if (auto* dd = m_LibCategory.Get()) dd->SetSelectedIndexWithoutNotify(0);
            m_OnlyFavourites = false;
            RefreshCatalog();
        });
    }

    // Describe tab
    auto bindExample = [&](const char* btnId, const char* prompt) {
        if (auto* btn = FindById<Button>(HashStringId(btnId)).Get())
        {
            const std::string p = prompt;
            btn->SetOnClick([this, p](UIEvent&) {
                if (auto* ta = m_DescInput.Get()) ta->SetValueWithoutNotify(p);
            });
        }
    };
    bindExample("ptt-desc-ex1", "A 12 m English Oak with Silver Birch bark and Japanese Maple leaves, seed 42");
    bindExample("ptt-desc-ex2", "An ancient oak with twisted branches, a wide crown and exposed roots");
    bindExample("ptt-desc-ex3", "A tall Scots Pine with snow on the branches, a narrow crown and cones");

    auto runDescribe = [this](bool spawnNew) {
        auto* ta = m_DescInput.Get();
        if (!ta) return;
        ProcThreeTree::DescribeResult res{};
        std::string err;
        if (!ProcThreeTree::ProcThreeTreeRuntime::Get().DescribeTree(ta->GetValue(), res, err))
        {
            if (auto* out = m_DescOutput.Get()) out->SetText("Could not parse: " + err);
            SetStatus("Describe failed: " + err);
            return;
        }
        std::string summary = "Matched: " + res.Species;
        for (const auto& line : res.Interpretation)
            summary += " | " + line;
        if (auto* out = m_DescOutput.Get()) out->SetText(summary);
        if (spawnNew) SpawnSpecies(res.Species, res.RecipeJson);
        else ApplyRecipeToSelected(res.RecipeJson, "Describe Tree");
        SetStatus(summary);
    };
    if (auto* btn = FindById<Button>("ptt-desc-spawn"_sid).Get())
        btn->SetOnClick([runDescribe](UIEvent&) { runDescribe(true); });
    if (auto* btn = FindById<Button>("ptt-desc-apply"_sid).Get())
        btn->SetOnClick([runDescribe](UIEvent&) { runDescribe(false); });

    // Forest tab
    if (auto* f = m_ForestSeed.Get()) f->SetValueWithoutNotify(734);
    if (auto* f = m_ForestCount.Get()) f->SetValueWithoutNotify(24);
    if (auto* f = m_ForestSpecies.Get()) f->SetValueWithoutNotify(4);
    if (auto* f = m_ForestSpacing.Get()) f->SetValueWithoutNotify(1.0f);
    if (auto* btn = FindById<Button>("ptt-forest-shuffle"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            static std::mt19937 rng{std::random_device{}()};
            std::uniform_int_distribution<int> dist(0, 999999);
            if (auto* f = m_ForestSeed.Get()) f->SetValueWithoutNotify(dist(rng));
        });
    }
    auto bindBiome = [&](const char* btnId, const char* biome) {
        if (auto* btn = FindById<Button>(HashStringId(btnId)).Get())
        {
            const std::string b = biome;
            btn->SetOnClick([this, b](UIEvent&) {
                m_ForestBiome = b;
                SetStatus(b.empty() ? "Forest biome: All" : ("Forest biome: " + b));
            });
        }
    };
    bindBiome("ptt-forest-biome-all", "");
    bindBiome("ptt-forest-biome-temp", "temperate");
    bindBiome("ptt-forest-biome-bor", "boreal");
    bindBiome("ptt-forest-biome-trop", "tropical");
    if (auto* btn = FindById<Button>("ptt-forest-scatter"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            nlohmann::json cfg;
            cfg["seed"] = m_ForestSeed.Get() ? m_ForestSeed.Get()->GetValue() : 734;
            cfg["count"] = std::clamp(m_ForestCount.Get() ? m_ForestCount.Get()->GetValue() : 24, 1, 200);
            cfg["speciesLimit"] = std::clamp(m_ForestSpecies.Get() ? m_ForestSpecies.Get()->GetValue() : 4, 1, 16);
            cfg["spacing"] = std::clamp(m_ForestSpacing.Get() ? m_ForestSpacing.Get()->GetValue() : 1.0f, 0.6f, 2.0f);
            if (!m_ForestBiome.empty())
                cfg["query"] = nlohmann::json{{"tags", nlohmann::json::array({m_ForestBiome})}};

            ProcThreeTree::ForestPlanResult plan{};
            std::string err;
            if (!ProcThreeTree::ProcThreeTreeRuntime::Get().PlanForest(cfg.dump(), plan, err))
            {
                if (auto* l = m_ForestStatus.Get()) l->SetText("Failed: " + err);
                return;
            }
            const auto sel = GetLastActiveSelection();
            ECS::World* world = ResolveActiveWorld(sel);
            if (!world)
            {
                if (auto* l = m_ForestStatus.Get()) l->SetText("No active scene world.");
                return;
            }
            const size_t count = plan.Placements.size();
            auto cmd = std::make_unique<ScatterProcThreeTreeForestCommand>(
                world, std::move(plan.Placements), MakeSpawnCallbacks(world));
            if (sel.Undo) sel.Undo->Execute(std::move(cmd));
            else cmd->Do();
            const std::string msg = "Scattered " + std::to_string(count) + " trees (seed " + std::to_string(plan.Seed) + ").";
            if (auto* l = m_ForestStatus.Get()) l->SetText(msg);
            SetStatus(msg);
        });
    }

    // Branches & Roots tab
    if (auto* btn = FindById<Button>("ptt-br-leafy"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ApplySelectedRecipePatch(R"({"density":1.35,"forks":8})", "Boost leafy branches"); });
    if (auto* btn = FindById<Button>("ptt-br-twig"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ApplySelectedRecipePatch(R"({"branches":24,"tipRadius":0.015})", "Add fine twigs"); });
    if (auto* btn = FindById<Button>("ptt-br-bare"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ApplySelectedRecipePatch(R"({"density":0.0,"habit":"winter"})", "Bare fork silhouette"); });
    if (auto* btn = FindById<Button>("ptt-br-crown"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ApplySelectedRecipePatch(R"({"spread":0.62,"lift":0.52,"density":1.2})", "Grow crown"); });
    if (auto* btn = FindById<Button>("ptt-br-clear"_sid).Get())
        btn->SetOnClick([this](UIEvent&) { ApplySelectedRecipePatch(R"({"habit":"natural","density":1.0})", "Reset sketch"); });
    if (auto* btn = FindById<Button>("ptt-root-apply"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            const float slope = m_RootSlope.Get() ? std::clamp(m_RootSlope.Get()->GetValue(), 0.0f, 45.0f) : 12.0f;
            nlohmann::json patch;
            patch["surfaceRoots"] = std::min(1.0f, slope / 30.0f);
            patch["flare"] = 0.75f + (slope / 90.0f);
            patch["rootSite"] = nlohmann::json{{"slope", slope}, {"props", nlohmann::json::array()}};
            ApplySelectedRecipePatch(patch.dump(), "Apply root slope");
        });
    }
    if (auto* btn = FindById<Button>("ptt-root-clear"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            const auto sel = GetLastActiveSelection();
            if (!sel.World || !sel.Entity.IsValid() || !sel.World->IsValid(sel.Entity))
                return;
            auto* comp = sel.World->GetComponent<Components::ProcThreeTree>(sel.Entity);
            if (!comp)
                return;
            nlohmann::json r = nlohmann::json::parse(ProcThreeTree::GetRecipeJson(*comp), nullptr, false);
            if (!r.is_object())
                return;
            r["surfaceRoots"] = 0;
            r["flare"] = 0.65;
            r.erase("rootSite");
            ApplyRecipeToSelected(r.dump(), "Clear root site");
        });
    }
    if (auto* btn = FindById<Button>("ptt-cut-toggle"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            const auto sel = GetLastActiveSelection();
            if (!sel.World || !sel.Entity.IsValid() || !sel.World->IsValid(sel.Entity))
                return;
            auto* comp = sel.World->GetComponent<Components::ProcThreeTree>(sel.Entity);
            if (!comp)
                return;
            nlohmann::json r = nlohmann::json::parse(ProcThreeTree::GetRecipeJson(*comp), nullptr, false);
            if (!r.is_object())
                return;
            const double currentCut = r.value("cutHeight", 0.0);
            if (currentCut > 0.0)
            {
                r.erase("cutHeight");
                ApplyRecipeToSelected(r.dump(), "Restore full trunk");
            }
            else
            {
                const double height = r.value("height", 10.0);
                r["cutHeight"] = std::max(0.5, height * 0.35);
                ApplyRecipeToSelected(r.dump(), "Cut trunk");
            }
        });
    }

    if (auto* btn = FindById<Button>("ptt-sculpt-tool"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            SetStatus("Click the TreeGen Sculpt leaf button in the Scene View tool strip (keys 1: Branch, 2: Root, 3: Saw).");
        });
    }

    // Grass & Hanging tab
    if (auto* f = m_GrassSize.Get()) f->SetValueWithoutNotify(4.0f);
    if (auto* f = m_GrassDensity.Get()) f->SetValueWithoutNotify(24.0f);
    if (auto* f = m_GrassSeed.Get()) f->SetValueWithoutNotify(42);
    if (auto* f = m_HangWidth.Get()) f->SetValueWithoutNotify(4.0f);
    if (auto* f = m_HangHeight.Get()) f->SetValueWithoutNotify(3.0f);
    if (auto* f = m_HangClimb.Get()) f->SetValueWithoutNotify(0.0f);
    if (auto* f = m_HangSpread.Get()) f->SetValueWithoutNotify(1.2f);

    if (auto* btn = FindById<Button>("ptt-grass-spawn"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            const auto sel = GetLastActiveSelection();
            ECS::World* world = ResolveActiveWorld(sel);
            if (!world)
            {
                SetStatus("No active scene world.");
                return;
            }
            const int idx = m_GrassPreset.Get() ? m_GrassPreset.Get()->GetSelectedIndex() : 0;
            const std::string preset = (idx >= 0 && static_cast<size_t>(idx) < m_Meta.GrassPresets.size())
                                           ? m_Meta.GrassPresets[idx]
                                           : "meadow";
            nlohmann::json cfg;
            cfg["asset"] = "grassTile";
            cfg["preset"] = preset;
            cfg["size"] = m_GrassSize.Get() ? m_GrassSize.Get()->GetValue() : 4.0f;
            cfg["density"] = m_GrassDensity.Get() ? m_GrassDensity.Get()->GetValue() : 24.0f;
            cfg["seed"] = m_GrassSeed.Get() ? m_GrassSeed.Get()->GetValue() : 42;
            auto cmd = std::make_unique<CreateProcThreeTreeCommand>(
                world, ECS::EntityHandle{}, 0, "Grass Tile (" + preset + ")", cfg.dump(),
                MakeSpawnCallbacks(world));
            if (sel.Undo) sel.Undo->Execute(std::move(cmd));
            else cmd->Do();
            SetStatus("Spawned live grass tile: " + preset);
        });
    }
    if (auto* btn = FindById<Button>("ptt-grass-export"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            const int idx = m_GrassPreset.Get() ? m_GrassPreset.Get()->GetSelectedIndex() : 0;
            const std::string preset = (idx >= 0 && static_cast<size_t>(idx) < m_Meta.GrassPresets.size())
                                           ? m_Meta.GrassPresets[idx]
                                           : "meadow";
            nlohmann::json cfg;
            cfg["preset"] = preset;
            cfg["size"] = m_GrassSize.Get() ? m_GrassSize.Get()->GetValue() : 4.0f;
            cfg["density"] = m_GrassDensity.Get() ? m_GrassDensity.Get()->GetValue() : 24.0f;
            cfg["seed"] = m_GrassSeed.Get() ? m_GrassSeed.Get()->GetValue() : 42;
            const auto summary = ProcThreeTreeAssetExporter::BakeGrassTile(ResolveProjectAssetsDir(), preset, cfg.dump());
            SetStatus(summary.Message);
        });
    }
    const auto hangingRecipe = [this]() {
        const int idx = m_HangSpecies.Get() ? m_HangSpecies.Get()->GetSelectedIndex() : 0;
        const std::string sp = (idx >= 0 && static_cast<size_t>(idx) < m_Meta.HangingPlants.size())
                                   ? m_Meta.HangingPlants[idx]
                                   : "English Ivy";
        nlohmann::json cfg;
        cfg["asset"] = "hangingPlant";
        cfg["species"] = sp;
        cfg["width"] = m_HangWidth.Get() ? m_HangWidth.Get()->GetValue() : 4.0f;
        cfg["height"] = m_HangHeight.Get() ? m_HangHeight.Get()->GetValue() : 3.0f;
        cfg["climb"] = m_HangClimb.Get() ? m_HangClimb.Get()->GetValue() : 0.0f;
        cfg["spread"] = m_HangSpread.Get() ? m_HangSpread.Get()->GetValue() : 1.2f;
        cfg["seed"] = 42;
        return std::pair{sp, cfg.dump()};
    };
    if (auto* btn = FindById<Button>("ptt-hang-spawn"_sid).Get())
    {
        btn->SetOnClick([this, hangingRecipe](UIEvent&) {
            const auto sel = GetLastActiveSelection();
            ECS::World* world = ResolveActiveWorld(sel);
            if (!world)
            {
                SetStatus("No active scene world.");
                return;
            }
            const auto [sp, recipe] = hangingRecipe();
            auto cmd = std::make_unique<CreateProcThreeTreeCommand>(
                world, ECS::EntityHandle{}, 0, sp, recipe,
                MakeSpawnCallbacks(world));
            if (sel.Undo) sel.Undo->Execute(std::move(cmd));
            else cmd->Do();
            SetStatus("Spawned live hanging plant: " + sp);
        });
    }
    if (auto* btn = FindById<Button>("ptt-hang-export"_sid).Get())
    {
        btn->SetOnClick([this, hangingRecipe](UIEvent&) {
            const auto [sp, recipe] = hangingRecipe();
            const auto summary = ProcThreeTreeAssetExporter::BakeHangingPlant(ResolveProjectAssetsDir(), sp, recipe);
            SetStatus(summary.Message);
        });
    }

    // Shader & Export tab
    if (auto* btn = FindById<Button>("ptt-shader-apply"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            const int idx = m_ShaderPreset.Get() ? m_ShaderPreset.Get()->GetSelectedIndex() : 0;
            if (idx >= 0 && static_cast<size_t>(idx) < m_ShaderPresets.size())
            {
                const auto& preset = m_ShaderPresets[idx];
                if (auto* ta = m_ShaderJson.Get()) ta->SetValueWithoutNotify(preset.GraphJson);
                nlohmann::json patch;
                patch["shader"] = nlohmann::json::parse(preset.GraphJson, nullptr, false);
                ApplySelectedRecipePatch(patch.dump(), "Apply shader preset");
                SetStatus("Applied shader preset: " + preset.Name);
            }
        });
    }
    if (auto* btn = FindById<Button>("ptt-shader-clear"_sid).Get())
    {
        btn->SetOnClick([this](UIEvent&) {
            const auto sel = GetLastActiveSelection();
            if (!sel.World || !sel.Entity.IsValid() || !sel.World->IsValid(sel.Entity))
                return;
            auto* comp = sel.World->GetComponent<Components::ProcThreeTree>(sel.Entity);
            if (!comp)
                return;
            nlohmann::json r = nlohmann::json::parse(ProcThreeTree::GetRecipeJson(*comp), nullptr, false);
            if (!r.is_object()) return;
            r.erase("shader");
            ApplyRecipeToSelected(r.dump(), "Clear shader graph");
            SetStatus("Cleared shader graph.");
        });
    }

    auto bindExport = [&](const char* btnId, const char* fmt) {
        if (auto* btn = FindById<Button>(HashStringId(btnId)).Get())
        {
            const std::string format = fmt;
            btn->SetOnClick([this, format](UIEvent&) {
                const auto sel = GetLastActiveSelection();
                std::string species = "English Oak";
                std::string recipe = R"({"species":"English Oak","seed":334})";
                if (sel.World && sel.Entity.IsValid() && sel.World->IsValid(sel.Entity))
                {
                    if (const auto* comp = sel.World->GetComponent<Components::ProcThreeTree>(sel.Entity))
                    {
                        species = ProcThreeTree::GetSpecies(*comp);
                        recipe = ProcThreeTree::GetRecipeJson(*comp);
                    }
                }
                const auto summary = (format == "bake")
                                         ? ProcThreeTreeAssetExporter::BakeToProjectAssets(ResolveProjectAssetsDir(), species, recipe)
                                         : ProcThreeTreeAssetExporter::ExportFormat(ResolveProjectAssetsDir(), species, recipe, format);
                if (auto* l = m_ExportStatus.Get()) l->SetText(summary.Message);
                SetStatus(summary.Message);
            });
        }
    };
    bindExport("ptt-exp-json", "json");
    bindExport("ptt-exp-obj", "obj");
    bindExport("ptt-exp-ply", "ply");
    bindExport("ptt-exp-stl", "stl");
    bindExport("ptt-exp-leaves", "leaftransforms");
    bindExport("ptt-exp-glsl", "glsl");
    bindExport("ptt-exp-bake", "bake");
}

void ProcThreeTreeStudioPanel::BindVegetationPage()
{
    if (!m_Vegetation)
        m_Vegetation = std::make_unique<VegetationPage>(*this);
    m_Vegetation->Bind();
    if (auto* button = FindById<Button>("ptt-veg-load"_sid).Get())
        button->SetOnClick([this](UIEvent&) { LoadSelectedVegetation(); });
    if (auto* button = FindById<Button>("ptt-veg-save"_sid).Get())
        button->SetOnClick([this](UIEvent&) {
            std::string error;
            const bool saved = ProcThreeTreeVirtualLibrary::SaveVegetationPreset(m_Vegetation->Recipe(), m_Undo, error);
            SetStatus(saved ? "Saved to Stylized vegetation / Saved." : error);
        });
    if (auto* button = FindById<Button>("ptt-veg-spawn"_sid).Get())
        button->SetOnClick([this](UIEvent&) { SpawnSpecies(m_Vegetation->Species(), m_Vegetation->Recipe()); });
    if (auto* button = FindById<Button>("ptt-veg-apply"_sid).Get())
        button->SetOnClick([this](UIEvent&) {
            ApplyRecipeToSelected(m_Vegetation->Recipe(), "Apply " + m_Vegetation->Species());
        });
    if (auto* button = FindById<Button>("ptt-veg-preview"_sid).Get())
        button->SetOnClick([this](UIEvent&) {
            SetStatus("Preparing preview…");
            RequestPresetPreview(m_Vegetation->Species(), m_Vegetation->Recipe());
        });
}

void ProcThreeTreeStudioPanel::LoadSelectedVegetation()
{
    const auto selection = GetStudioSelection(m_Undo);
    if (selection.World && selection.Entity.IsValid() && selection.World->IsValid(selection.Entity))
    {
        if (const auto* plant = selection.World->GetComponent<Components::ProcThreeTree>(selection.Entity))
        {
            const std::string recipe = ProcThreeTree::GetRecipeJson(*plant);
            if (ProcThreeTree::IsVegetationRecipe(recipe))
            {
                m_Vegetation->Load(recipe);
                return;
            }
        }
    }
    SetStatus("Select one stylized plant or rock in the Hierarchy.");
}

void ProcThreeTreeStudioPanel::PopulateDropdowns()
{
    std::string err;
    ProcThreeTree::ProcThreeTreeRuntime::Get().GetCatalogMeta(m_Meta, err);
    ProcThreeTree::ProcThreeTreeRuntime::Get().GetShaderPresets(m_ShaderPresets, err);

    std::vector<Dropdown::Option> kindOptions;
    kindOptions.reserve(m_Meta.Kinds.size() + 1u);
    kindOptions.push_back(Dropdown::Option{"all", "All types"});
    for (const auto& k : m_Meta.Kinds)
        kindOptions.push_back(Dropdown::Option{k, k});
    if (auto* sb = m_LibSearchBar.Get())
        sb->SetFilterOptions(kindOptions, 0);

    SetDropdownLabels(m_LibVariant.Get(), {
        "All variants", "old", "winter", "dead", "charred", "lightning",
        "storm", "snow", "moss", "pollarded", "pruned", "uprooted"}, 0);

    std::vector<std::string> cats;
    cats.reserve(m_Meta.Collections.size());
    for (const auto& c : m_Meta.Collections)
        cats.push_back(c.Label + " (" + std::to_string(c.Count) + ")");
    SetDropdownLabels(m_LibCategory.Get(), cats, 0);

    SetDropdownLabels(m_LibSort.Get(), {"Library order", "Name (A-Z)"}, 0);
    SetPresetDropdownOptions(m_GrassPreset.Get(), m_Meta.GrassPresets, &ProcThreeTree::FindGrassPresetVisual);
    SetPresetDropdownOptions(m_HangSpecies.Get(), m_Meta.HangingPlants, &ProcThreeTree::FindHangingPlantVisual);

    if (auto* dd = m_ShaderPreset.Get())
    {
        std::vector<Dropdown::Option> shaderOptions;
        shaderOptions.reserve(m_ShaderPresets.size());
        for (const auto& p : m_ShaderPresets)
        {
            Dropdown::Option opt{};
            opt.value = p.Id;
            opt.label = p.Name;
            const ProcThreeTree::PresetVisualInfo* visual = ProcThreeTree::FindShaderPresetVisual(p.Id);
            if (!visual)
                visual = ProcThreeTree::FindShaderPresetVisual(p.Name);
            if (visual)
            {
                opt.pictureClass = std::string(visual->PictureClass);
                opt.description = std::string(visual->Description);
            }
            shaderOptions.push_back(std::move(opt));
        }
        dd->SetOptions(shaderOptions, shaderOptions.empty() ? -1 : 0);
    }
}

void ProcThreeTreeStudioPanel::SwitchTab(const std::string& tabId)
{
    if (m_ActiveTab != tabId)
        ++m_PreviewRequestSeq;
    m_ActiveTab = tabId;
    const std::pair<const char*, const char*> pages[] = {
        {"ptt-page-library", "library"},
        {"ptt-page-stylized", "stylized"},
        {"ptt-page-materials", "materials"},
        {"ptt-page-describe", "describe"},
        {"ptt-page-forest", "forest"},
        {"ptt-page-branches", "branches"},
        {"ptt-page-surface", "surface"},
        {"ptt-page-export", "export"},
    };
    const std::pair<const char*, const char*> btns[] = {
        {"ptt-tab-library", "library"},
        {"ptt-tab-stylized", "stylized"},
        {"ptt-tab-materials", "materials"},
        {"ptt-tab-describe", "describe"},
        {"ptt-tab-forest", "forest"},
        {"ptt-tab-branches", "branches"},
        {"ptt-tab-surface", "surface"},
        {"ptt-tab-export", "export"},
    };
    for (const auto& [pageId, id] : pages)
    {
        if (auto* p = FindById<UIElement>(HashStringId(pageId)).Get())
        {
            if (tabId == id) p->RemoveClass("ptt-hidden");
            else p->AddClass("ptt-hidden");
        }
    }
    for (const auto& [btnId, id] : btns)
    {
        if (auto* b = FindById<Button>(HashStringId(btnId)).Get())
        {
            if (tabId == id) { b->RemoveClass("ptt-tab-btn"); b->AddClass("ptt-tab-btn-active"); }
            else { b->RemoveClass("ptt-tab-btn-active"); b->AddClass("ptt-tab-btn"); }
        }
    }
    if (auto* sb = m_LibSearchBar.Get())
    {
        if (tabId == "library" || tabId == "materials")
            sb->RemoveClass("ptt-hidden");
        else
            sb->AddClass("ptt-hidden");
    }
    if (tabId == "materials")
        RefreshMaterials();
}

std::string ProcThreeTreeStudioPanel::GetActiveVariant() const
{
    if (auto* dd = m_LibVariant.Get(); dd && dd->GetSelectedIndex() > 0)
    {
        static const char* kVars[] = {
            "old", "winter", "dead", "charred", "lightning", "storm",
            "snow", "moss", "pollarded", "pruned", "uprooted"};
        const size_t i = static_cast<size_t>(dd->GetSelectedIndex() - 1);
        if (i < std::size(kVars))
            return kVars[i];
    }
    return {};
}

void ProcThreeTreeStudioPanel::RefreshCatalog()
{
    auto* list = m_LibList.Get();
    if (!list)
        return;
    m_FilteredItems.clear();
    m_VisibleStart = 0;
    m_VisibleEnd = 0;
    m_VisibleColumns = 0;
    m_VisibleAvailW = 0.0f;
    EndCatalogGesture();
    {
        std::lock_guard<std::mutex> lock(m_PreviewMutex);
        m_PrewarmQueue.clear();
    }

    ProcThreeTree::CatalogFilterQuery q{};
    if (auto* sb = m_LibSearchBar.Get())
        q.Search = sb->GetValue();
    q.Kind = m_SelectedKind;
    q.Variant = GetActiveVariant();
    if (auto* dd = m_LibCategory.Get(); dd && dd->GetSelectedIndex() >= 0)
    {
        const size_t i = static_cast<size_t>(dd->GetSelectedIndex());
        if (i < m_Meta.Collections.size()) q.Category = m_Meta.Collections[i].Id;
    }
    if (auto* dd = m_LibSort.Get(); dd && dd->GetSelectedIndex() == 1)
        q.Sort = "name";
    q.OnlyFavourites = m_OnlyFavourites;
    q.Favourites.assign(m_Favourites.begin(), m_Favourites.end());
    q.Offset = 0u;
    q.Limit = 0u;

    ProcThreeTree::CatalogFilterResult res{};
    std::string err;
    if (!ProcThreeTree::ProcThreeTreeRuntime::Get().FilterCatalog(q, res, err))
    {
        if (auto* label = m_LibCountLabel.Get())
            label->SetText("Catalog error: " + err);
        return;
    }

    m_FilteredItems = std::move(res.Items);
    if (auto* c = m_LibCountLabel.Get())
        c->SetText(std::to_string(m_FilteredItems.size()) + " models");

    if (auto* btn = m_LibFavToggle.Get())
    {
        if (m_OnlyFavourites)
            btn->AddClass("ptt-action-btn-active");
        else
            btn->RemoveClass("ptt-action-btn-active");
    }

    // Preserve selection for items that remain visible after filtering/re-sorting.
    std::unordered_set<std::string> surviving;
    m_SelectedIndex = -1;
    for (size_t i = 0; i < m_FilteredItems.size(); ++i)
    {
        const std::string& name = m_FilteredItems[i].Name;
        if (m_SelectedSpeciesSet.count(name) != 0)
            surviving.insert(name);
        if (name == m_SelectedSpecies)
            m_SelectedIndex = static_cast<int>(i);
    }
    m_SelectedSpeciesSet = std::move(surviving);
    if (m_SelectedIndex < 0)
    {
        if (!m_SelectedSpeciesSet.empty())
        {
            for (size_t i = 0; i < m_FilteredItems.size(); ++i)
            {
                if (m_SelectedSpeciesSet.count(m_FilteredItems[i].Name) != 0)
                {
                    m_SelectedIndex = static_cast<int>(i);
                    m_SelectedSpecies = m_FilteredItems[i].Name;
                    break;
                }
            }
        }
        else
        {
            m_SelectedSpecies.clear();
            m_ShiftAnchorIndex = -1;
        }
    }

    if (auto* sv = m_LibScroll.Get())
        sv->SetScrollY(0.0f);

    UpdateLibraryVirtualWindow(true);
}

void ProcThreeTreeStudioPanel::ComputeLibraryGridMetrics(float& outAvailW,
                                                         float& outViewportH,
                                                         float& outListOffsetY,
                                                         size_t& outColumns,
                                                         float& outRowStrideY,
                                                         float& outItemW,
                                                         float& outItemH) const
{
    auto* list = m_LibList.Get();
    auto* sv = m_LibScroll.Get();
    auto* section = m_LibSection.Get();

    outAvailW = list ? list->GetLayoutWidth() : 0.0f;
    if (outAvailW <= 1.0f && sv)
        outAvailW = std::max(120.0f, sv->GetViewportWidth() - 14.0f);
    if (outAvailW <= 1.0f)
        outAvailW = 960.0f;

    outViewportH = sv ? sv->GetViewportHeight() : 0.0f;
    if (outViewportH <= 1.0f)
        outViewportH = 400.0f;

    outListOffsetY = 0.0f;
    if (list && section)
        outListOffsetY = std::max(0.0f, list->GetLayoutY() - section->GetLayoutY());

    if (m_GridView)
    {
        const float cardStrideX = kLibraryGridCardW + kLibraryGridGapPx;
        outColumns = std::max<size_t>(
            1u, static_cast<size_t>(std::floor((outAvailW + kLibraryGridGapPx) / cardStrideX)));
        outItemW = kLibraryGridCardW;
        outItemH = kLibraryGridCardH;
        outRowStrideY = kLibraryGridCardH + kLibraryGridGapPx;
    }
    else
    {
        outColumns = 1u;
        outItemW = std::max(120.0f, outAvailW);
        outItemH = kLibraryListRowH;
        outRowStrideY = kLibraryListRowH;
    }
}

void ProcThreeTreeStudioPanel::EnsureCatalogPoolSize(size_t desired)
{
    auto* list = m_LibList.Get();
    if (!list)
        return;

    if (m_CatalogPoolIsGrid != m_GridView)
    {
        EndCatalogGesture();
        list->RemoveAllChildren();
        m_CatalogPool.clear();
        m_CatalogPoolIsGrid = m_GridView;
    }

    while (m_CatalogPool.size() < desired)
    {
        const size_t slotIdx = m_CatalogPool.size();
        CatalogSlot slot{};

        auto makeButtons = [&](UIElement& target) {
            auto applyBtn = std::make_unique<Button>();
            applyBtn->AddClass("icon-button");
            applyBtn->AddClass("ptt-icon-btn");
            applyBtn->AddClass("ptt-icon-apply");
            applyBtn->SetOnClick([this, slotIdx](UIEvent&) {
                if (slotIdx >= m_CatalogPool.size())
                    return;
                const int idx = m_CatalogPool[slotIdx].BoundIndex;
                if (idx < 0 || static_cast<size_t>(idx) >= m_FilteredItems.size())
                    return;
                const std::string species = m_FilteredItems[static_cast<size_t>(idx)].Name;
                std::string json;
                std::string e;
                if (ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(
                        species, BuildVariantOverridesJson(GetActiveVariant()), json, e))
                    ApplyRecipeToSelected(json, "Change Species to " + species);
            });
            slot.ApplyBtn = applyBtn.get();
            target.AddChild(std::move(applyBtn));

            auto spawnBtn = std::make_unique<Button>();
            spawnBtn->AddClass("icon-button");
            spawnBtn->AddClass("ptt-icon-btn");
            spawnBtn->AddClass("ptt-icon-spawn");
            spawnBtn->SetOnClick([this, slotIdx](UIEvent&) {
                if (slotIdx >= m_CatalogPool.size())
                    return;
                const int idx = m_CatalogPool[slotIdx].BoundIndex;
                if (idx < 0 || static_cast<size_t>(idx) >= m_FilteredItems.size())
                    return;
                const std::string species = m_FilteredItems[static_cast<size_t>(idx)].Name;
                std::string json;
                std::string e;
                if (ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(
                        species, BuildVariantOverridesJson(GetActiveVariant()), json, e))
                    SpawnSpecies(species, json);
            });
            slot.SpawnBtn = spawnBtn.get();
            target.AddChild(std::move(spawnBtn));

            auto favBtn = std::make_unique<Button>();
            favBtn->AddClass("icon-button");
            favBtn->AddClass("ptt-icon-btn");
            favBtn->AddClass("ptt-icon-fav");
            favBtn->SetOnClick([this, slotIdx](UIEvent&) {
                if (slotIdx >= m_CatalogPool.size())
                    return;
                const int idx = m_CatalogPool[slotIdx].BoundIndex;
                if (idx < 0 || static_cast<size_t>(idx) >= m_FilteredItems.size())
                    return;
                const std::string species = m_FilteredItems[static_cast<size_t>(idx)].Name;
                if (m_Favourites.count(species)) m_Favourites.erase(species);
                else m_Favourites.insert(species);
                if (m_OnlyFavourites)
                    RefreshCatalog();
                else
                    UpdateLibraryVirtualWindow(true);
            });
            slot.FavBtn = favBtn.get();
            target.AddChild(std::move(favBtn));
        };

        std::unique_ptr<UIElement> root;
        if (m_GridView)
        {
            root = std::make_unique<UIElement>();
            root->AddClass("ptt-catalog-card");

            auto frame = std::make_unique<UIElement>();
            frame->AddClass("ptt-card-thumb-frame");
            auto sprite = std::make_unique<UIElement>();
            sprite->AddClass("ptt-thumb-sprite");
            slot.ThumbSprite = sprite.get();
            frame->AddChild(std::move(sprite));
            root->AddChild(std::move(frame));

            auto name = std::make_unique<Label>();
            name->AddClass("ptt-card-name");
            slot.NameLabel = name.get();
            auto sub = std::make_unique<Label>();
            sub->AddClass("ptt-card-sub");
            slot.SubLabel = sub.get();
            root->AddChild(std::move(name));
            root->AddChild(std::move(sub));

            auto actions = std::make_unique<UIElement>();
            actions->AddClass("ptt-card-actions");
            makeButtons(*actions);
            root->AddChild(std::move(actions));
        }
        else
        {
            root = std::make_unique<UIElement>();
            root->AddClass("ptt-catalog-row");

            auto frame = std::make_unique<UIElement>();
            frame->AddClass("ptt-thumb-frame");
            auto sprite = std::make_unique<UIElement>();
            sprite->AddClass("ptt-thumb-sprite");
            slot.ThumbSprite = sprite.get();
            frame->AddChild(std::move(sprite));
            root->AddChild(std::move(frame));

            auto info = std::make_unique<UIElement>();
            info->AddClass("ptt-catalog-info");
            auto name = std::make_unique<Label>();
            name->AddClass("ptt-catalog-name");
            slot.NameLabel = name.get();
            auto sub = std::make_unique<Label>();
            sub->AddClass("ptt-catalog-sub");
            slot.SubLabel = sub.get();
            info->AddChild(std::move(name));
            info->AddChild(std::move(sub));
            root->AddChild(std::move(info));

            auto actions = std::make_unique<UIElement>();
            actions->AddClass("ptt-row-actions");
            makeButtons(*actions);
            root->AddChild(std::move(actions));
        }

        slot.Root = root.get();
        slot.Root->RegisterEventHandler(kEventMouseDown, [this, slotIdx](UIEvent& e) {
            HandleCatalogSlotMouseDown(slotIdx, e);
        });
        slot.Root->RegisterEventHandler(kEventMouseMove, [this, slotIdx](UIEvent& e) {
            HandleCatalogSlotMouseMove(slotIdx, e);
        });
        slot.Root->RegisterEventHandler(kEventMouseCancel, [this](UIEvent&) {
            EndCatalogGesture();
        });
        slot.Root->RegisterEventHandler(kEventMouseUp, [this, slotIdx](UIEvent& e) {
            HandleCatalogSlotMouseUp(slotIdx, e);
        });

        UI::Layout::SetAbsolutePosition(
            *slot.Root,
            Mathematics::Rect{0.0f, 0.0f, m_GridView ? kLibraryGridCardW : 240.0f,
                              m_GridView ? kLibraryGridCardH : kLibraryListRowH});
        UI::Layout::SetElementInvisible(*slot.Root, true);
        list->AddChild(std::move(root));
        m_CatalogPool.push_back(std::move(slot));
    }
}

void ProcThreeTreeStudioPanel::BindCatalogSlot(size_t slotIdx, int itemIdx,
                                               float x, float y, float w, float h,
                                               bool forceRebind)
{
    if (slotIdx >= m_CatalogPool.size() || itemIdx < 0 ||
        static_cast<size_t>(itemIdx) >= m_FilteredItems.size())
        return;

    CatalogSlot& slot = m_CatalogPool[slotIdx];
    const bool bindingChanged = (slot.BoundIndex != itemIdx);
    if (bindingChanged && slot.BoundIndex >= 0)
    {
        if (UIManager* ui = slot.Root ? slot.Root->GetOwnerManager() : nullptr)
            ui->ClearHoverForSubtree(slot.Root);
    }

    if (!slot.Visible)
    {
        UI::Layout::SetElementInvisible(*slot.Root, false);
        slot.Visible = true;
    }

    UI::Layout::SetAbsolutePosition(
        *slot.Root,
        Mathematics::Rect{
            static_cast<float>(std::lround(x)),
            static_cast<float>(std::lround(y)),
            static_cast<float>(std::lround(w)),
            static_cast<float>(std::lround(h)),
        },
        /*positionOnlyFastPath=*/true);

    const auto& item = m_FilteredItems[static_cast<size_t>(itemIdx)];
    const std::string& species = item.Name;

    if (bindingChanged || forceRebind)
    {
        slot.BoundIndex = itemIdx;
        if (m_GridView)
        {
            if (slot.NameLabel)
                slot.NameLabel->SetText(species);
            if (slot.SubLabel)
                slot.SubLabel->SetText(item.Kind);
            if (!item.BotanicalName.empty())
                slot.Root->SetTooltip(item.Name + " (" + item.BotanicalName + ")");
            else
                slot.Root->SetTooltip(std::string{});
        }
        else
        {
            if (slot.NameLabel)
                slot.NameLabel->SetText(species);
            if (slot.SubLabel)
                slot.SubLabel->SetText(item.BotanicalName.empty() ? item.Kind : (item.BotanicalName + " · " + item.Kind));
            slot.Root->SetTooltip(std::string{});
        }

        if (slot.ThumbSprite)
        {
            if (const auto thumbSlot = ProcThreeTree::TryResolveCatalogThumbSlot(item.Id))
            {
                const std::string atlasClass(thumbSlot->AtlasClass);
                if (slot.BoundAtlasClass != atlasClass)
                {
                    if (!slot.BoundAtlasClass.empty())
                        slot.ThumbSprite->RemoveClass(slot.BoundAtlasClass);
                    slot.ThumbSprite->AddClass(atlasClass);
                    slot.BoundAtlasClass = atlasClass;
                }
                slot.ThumbSprite->Style().Set(
                    Style::BackgroundPosition,
                    BackgroundPositionValue::Percent(thumbSlot->PosXPercent, thumbSlot->PosYPercent));
            }
            else if (!slot.BoundAtlasClass.empty())
            {
                slot.ThumbSprite->RemoveClass(slot.BoundAtlasClass);
                slot.BoundAtlasClass.clear();
            }
        }

        if (slot.ApplyBtn)
            slot.ApplyBtn->SetTooltip("Apply " + species + " to selected");
        if (slot.SpawnBtn)
            slot.SpawnBtn->SetTooltip("Spawn " + species + " in scene");
    }

    const bool selected = (m_SelectedSpeciesSet.count(species) != 0);
    if (selected != slot.BoundSelected || forceRebind)
    {
        slot.BoundSelected = selected;
        const char* selClass = m_GridView ? "ptt-catalog-card-selected" : "ptt-catalog-row-selected";
        if (selected)
            slot.Root->AddClass(selClass);
        else
            slot.Root->RemoveClass(selClass);
    }

    const bool isFav = (m_Favourites.count(species) != 0);
    if (isFav != slot.BoundFav || bindingChanged || forceRebind)
    {
        slot.BoundFav = isFav;
        if (slot.FavBtn)
        {
            if (isFav)
                slot.FavBtn->AddClass("ptt-icon-fav-active");
            else
                slot.FavBtn->RemoveClass("ptt-icon-fav-active");
            slot.FavBtn->SetTooltip(isFav ? ("Remove " + species + " from favorites")
                                          : ("Add " + species + " to favorites"));
        }
    }
}

void ProcThreeTreeStudioPanel::UpdateLibraryVirtualWindow(bool forceRebind)
{
    auto* list = m_LibList.Get();
    auto* sv = m_LibScroll.Get();
    if (!list || !sv)
        return;

    const size_t total = m_FilteredItems.size();
    if (total == 0u)
    {
        UI::Layout::SetForcedHeight(*list, 0);
        for (CatalogSlot& slot : m_CatalogPool)
        {
            if (slot.Visible)
            {
                UI::Layout::SetElementInvisible(*slot.Root, true);
                slot.Visible = false;
                slot.BoundIndex = -1;
            }
        }
        m_VisibleStart = 0;
        m_VisibleEnd = 0;
        m_VisibleColumns = 0;
        m_VisibleAvailW = 0.0f;
        return;
    }

    float availW = 0.0f;
    float viewportH = 0.0f;
    float listOffsetY = 0.0f;
    size_t columns = 1u;
    float rowStrideY = kLibraryListRowH;
    float itemW = kLibraryGridCardW;
    float itemH = kLibraryGridCardH;
    ComputeLibraryGridMetrics(availW, viewportH, listOffsetY, columns, rowStrideY, itemW, itemH);

    const size_t totalRows = (total + columns - 1u) / columns;
    const float totalH = m_GridView
        ? (static_cast<float>(totalRows) * kLibraryGridCardH +
           static_cast<float>(totalRows > 0 ? totalRows - 1u : 0u) * kLibraryGridGapPx)
        : (static_cast<float>(totalRows) * kLibraryListRowH);
    UI::Layout::SetForcedHeight(*list, static_cast<int>(std::ceil(totalH)));

    const float localScrollY = std::max(0.0f, sv->GetScrollY() - listOffsetY);
    const size_t firstVisRow = static_cast<size_t>(std::floor(localScrollY / rowStrideY));
    const size_t visRows = static_cast<size_t>(std::ceil(viewportH / rowStrideY)) + 1u;
    const size_t startRow = (firstVisRow > kLibraryOverscanRows) ? (firstVisRow - kLibraryOverscanRows) : 0u;
    const size_t endRow = std::min(totalRows, firstVisRow + visRows + kLibraryOverscanRows);
    const size_t startIdx = std::min(total, startRow * columns);
    const size_t endIdx = std::min(total, endRow * columns);

    if (!forceRebind && startIdx == m_VisibleStart && endIdx == m_VisibleEnd &&
        columns == m_VisibleColumns && m_GridView == m_VisibleGridView &&
        std::fabs(availW - m_VisibleAvailW) < 1.0f)
        return;

    const size_t needed = (endIdx > startIdx) ? (endIdx - startIdx) : 0u;
    EnsureCatalogPoolSize(needed);

    const size_t poolSize = m_CatalogPool.size();
    std::vector<bool> used(poolSize, false);
    const float colStrideX = m_GridView ? (kLibraryGridCardW + kLibraryGridGapPx) : 0.0f;

    for (size_t idx = startIdx; idx < endIdx && poolSize > 0u; ++idx)
    {
        const size_t slotIdx = idx % poolSize;
        used[slotIdx] = true;
        const size_t row = idx / columns;
        const size_t col = idx % columns;
        const float x = m_GridView ? (static_cast<float>(col) * colStrideX) : 0.0f;
        const float y = static_cast<float>(row) * rowStrideY;
        BindCatalogSlot(slotIdx, static_cast<int>(idx), x, y, itemW, itemH, forceRebind);
    }

    for (size_t s = 0; s < poolSize; ++s)
    {
        if (!used[s] && m_CatalogPool[s].Visible)
        {
            if (m_CatalogPool[s].BoundIndex >= 0)
            {
                if (UIManager* ui = m_CatalogPool[s].Root ? m_CatalogPool[s].Root->GetOwnerManager() : nullptr)
                    ui->ClearHoverForSubtree(m_CatalogPool[s].Root);
            }
            UI::Layout::SetElementInvisible(*m_CatalogPool[s].Root, true);
            m_CatalogPool[s].Visible = false;
            m_CatalogPool[s].BoundIndex = -1;
        }
    }

    m_VisibleStart = startIdx;
    m_VisibleEnd = endIdx;
    m_VisibleColumns = columns;
    m_VisibleAvailW = availW;
    m_VisibleGridView = m_GridView;
    QueuePrewarmForWindow(startIdx, endIdx);
}

void ProcThreeTreeStudioPanel::EndCatalogGesture()
{
    m_DragCandidate = false;
    m_DragStartedThisGesture = false;
    m_PendingPreviewOnMouseUp = false;
    m_PendingCollapseToSingle = false;
    m_PendingCollapseIndex = -1;
    m_DragSpecies.clear();
    m_DragKind.clear();
    m_DragCatalogId = -1;
    m_DragVariant.clear();
}

void ProcThreeTreeStudioPanel::HandleCatalogSlotMouseDown(size_t slotIdx, UIEvent& e)
{
    if (e.Button != 0 || IsInsideActionsContainer(e.Target) || slotIdx >= m_CatalogPool.size())
        return;
    const int itemIdx = m_CatalogPool[slotIdx].BoundIndex;
    if (itemIdx < 0 || static_cast<size_t>(itemIdx) >= m_FilteredItems.size())
        return;

    const auto& item = m_FilteredItems[static_cast<size_t>(itemIdx)];
    const std::string species = item.Name;
    const bool shift = (e.Mods & Input::kModShift) != 0;
    const bool primaryMod = Input::IsPrimaryShortcutModifier(e.Mods);
    bool shouldPreviewOnMouseUp = false;

    if (shift)
    {
        m_PendingCollapseToSingle = false;
        m_PendingCollapseIndex = -1;
        if (m_ShiftAnchorIndex < 0)
            m_ShiftAnchorIndex = (m_SelectedIndex >= 0) ? m_SelectedIndex : itemIdx;
        const int lo = std::clamp(std::min(m_ShiftAnchorIndex, itemIdx), 0,
                                  static_cast<int>(m_FilteredItems.size()) - 1);
        const int hi = std::clamp(std::max(m_ShiftAnchorIndex, itemIdx), 0,
                                  static_cast<int>(m_FilteredItems.size()) - 1);
        if (!primaryMod)
            m_SelectedSpeciesSet.clear();
        for (int i = lo; i <= hi; ++i)
            m_SelectedSpeciesSet.insert(m_FilteredItems[static_cast<size_t>(i)].Name);
        m_SelectedIndex = itemIdx;
        m_SelectedSpecies = species;
        UpdateSelectedCatalogClasses();
        shouldPreviewOnMouseUp = true;
    }
    else if (primaryMod)
    {
        m_PendingCollapseToSingle = false;
        m_PendingCollapseIndex = -1;
        if (m_SelectedSpeciesSet.count(species) != 0)
            m_SelectedSpeciesSet.erase(species);
        else
            m_SelectedSpeciesSet.insert(species);
        m_ShiftAnchorIndex = itemIdx;
        m_SelectedIndex = itemIdx;
        m_SelectedSpecies = species;
        UpdateSelectedCatalogClasses();
        shouldPreviewOnMouseUp = (m_SelectedSpeciesSet.count(species) != 0);
    }
    else
    {
        if (m_SelectedSpeciesSet.count(species) != 0 && m_SelectedSpeciesSet.size() > 1u)
        {
            // Keep multi-selection intact in case this turns into a drag; collapse on mouse-up if not.
            m_PendingCollapseToSingle = true;
            m_PendingCollapseIndex = itemIdx;
            m_SelectedIndex = itemIdx;
            m_SelectedSpecies = species;
        }
        else
        {
            m_PendingCollapseToSingle = false;
            m_PendingCollapseIndex = -1;
            m_SelectedSpeciesSet.clear();
            m_SelectedSpeciesSet.insert(species);
            m_ShiftAnchorIndex = itemIdx;
            m_SelectedIndex = itemIdx;
            m_SelectedSpecies = species;
            UpdateSelectedCatalogClasses();
            shouldPreviewOnMouseUp = true;
        }
    }

    // Snapshot drag payload data and avoid synchronous focus/GLB preview mutations on MouseDown
    // so the very first drag gesture always captures cleanly without losing pointer state.
    const float px = (e.WindowX != 0.0f || e.WindowY != 0.0f) ? e.WindowX : e.X;
    const float py = (e.WindowX != 0.0f || e.WindowY != 0.0f) ? e.WindowY : e.Y;
    m_DragCandidate = true;
    m_DragStartedThisGesture = false;
    m_PendingPreviewOnMouseUp = shouldPreviewOnMouseUp;
    m_DragSlotIndex = slotIdx;
    m_DragStartX = px;
    m_DragStartY = py;
    m_DragSpecies = item.Name;
    m_DragKind = item.Kind;
    m_DragCatalogId = item.Id;
    m_DragVariant = GetActiveVariant();
    e.Capture(m_CatalogPool[slotIdx].Root);
    e.Stop();
}

void ProcThreeTreeStudioPanel::HandleCatalogSlotMouseMove(size_t slotIdx, UIEvent& e)
{
    if (!m_DragCandidate || m_DragStartedThisGesture || m_DragSlotIndex != slotIdx ||
        slotIdx >= m_CatalogPool.size() || m_DragSpecies.empty())
        return;
    const float px = (e.WindowX != 0.0f || e.WindowY != 0.0f) ? e.WindowX : e.X;
    const float py = (e.WindowX != 0.0f || e.WindowY != 0.0f) ? e.WindowY : e.Y;
    const float dx = px - m_DragStartX;
    const float dy = py - m_DragStartY;
    if (dx * dx + dy * dy < kLibraryDragThresholdPx * kLibraryDragThresholdPx)
        return;

    UIElement* root = m_CatalogPool[slotIdx].Root;
    UIManager* ui = root ? root->GetOwnerManager() : nullptr;
    UI::Interaction::DragDropManager* dd = ui ? ui->GetDragDropManager() : nullptr;
    if (!dd || dd->IsDragging())
        return;

    ProcThreeTreeLibraryDragPayload payload{};
    payload.Species = m_DragSpecies;
    payload.Kind = m_DragKind;
    payload.CatalogId = m_DragCatalogId;
    payload.Variant = m_DragVariant;

    if (m_SelectedSpeciesSet.size() > 1u && m_SelectedSpeciesSet.count(m_DragSpecies) != 0)
    {
        for (const auto& entry : m_FilteredItems)
        {
            if (m_SelectedSpeciesSet.count(entry.Name) != 0)
                payload.SpeciesList.push_back(entry.Name);
        }
    }

    const size_t dragCount = payload.SpeciesList.size();
    const std::string displayLabel = (dragCount > 1u)
        ? (std::to_string(dragCount) + " items")
        : m_DragSpecies;
    UI::Interaction::DragPayload dragPayload = UI::Interaction::DragPayload::Create(std::move(payload));
    dragPayload.DisplayLabel = displayLabel;
    dragPayload.GhostIconKind = UI::Interaction::DragGhostIconKind::AssetFile;
    if (m_DragCatalogId >= 0)
    {
        std::filesystem::path thumb = ProcThreeTreeAssetExporter::ResolveSpeciesThumbPath(m_DragCatalogId);
        std::error_code ec;
        if (!std::filesystem::exists(thumb, ec) || ec || std::filesystem::file_size(thumb, ec) == 0 || ec)
            (void)ProcThreeTreeAssetExporter::EnsureSpeciesThumbnail(m_DragCatalogId, thumb);
        ec.clear();
        if (!thumb.empty() && std::filesystem::exists(thumb, ec) && !ec &&
            std::filesystem::file_size(thumb, ec) > 0 && !ec)
        {
            dragPayload.GhostThumbnailEngineName = "file:" + thumb.string();
        }
    }

    UI::Interaction::DragSessionContext ctx{};
    ctx.SourceWidgetId = root->GetInstanceId();
    dd->BeginDrag(std::move(dragPayload), ctx);
    m_DragCandidate = false;
    m_DragStartedThisGesture = true;
    m_PendingPreviewOnMouseUp = false;
    m_PendingCollapseToSingle = false;
    m_PendingCollapseIndex = -1;
    e.Stop();
}

void ProcThreeTreeStudioPanel::HandleCatalogSlotMouseUp(size_t slotIdx, UIEvent& e)
{
    if (m_DragStartedThisGesture)
    {
        EndCatalogGesture();
        e.Stop();
        return;
    }

    const bool collapse = m_PendingCollapseToSingle && m_DragSlotIndex == slotIdx &&
                          m_PendingCollapseIndex >= 0 &&
                          static_cast<size_t>(m_PendingCollapseIndex) < m_FilteredItems.size();
    const int collapseIdx = m_PendingCollapseIndex;
    const bool triggerPreview = m_PendingPreviewOnMouseUp && m_DragSlotIndex == slotIdx &&
                                !m_DragSpecies.empty();
    const std::string previewSpecies = m_DragSpecies;
    EndCatalogGesture();

    if (auto* list = m_LibList.Get())
    {
        if (UIManager* ui = list->GetOwnerManager())
            ui->FocusElement(list);
    }
    if (collapse)
        SelectCatalogIndex(collapseIdx, /*extendRange=*/false, /*scrollIntoView=*/false, /*triggerPreview=*/true);
    else if (triggerPreview)
        RequestPresetPreview(previewSpecies);
}

void ProcThreeTreeStudioPanel::HandleCatalogKeyDown(UIEvent& e)
{
    const int count = static_cast<int>(m_FilteredItems.size());
    if (count <= 0)
        return;

    const bool primaryMod = Input::IsPrimaryShortcutModifier(e.Mods);
    const bool shift = (e.Mods & Input::kModShift) != 0;

    if (primaryMod && e.Key == Input::kKeyCode_A)
    {
        m_SelectedSpeciesSet.clear();
        for (const auto& entry : m_FilteredItems)
            m_SelectedSpeciesSet.insert(entry.Name);
        m_SelectedIndex = 0;
        m_ShiftAnchorIndex = 0;
        m_SelectedSpecies = m_FilteredItems[0].Name;
        UpdateSelectedCatalogClasses();
        e.Stop();
        return;
    }

    if (e.Key == Input::kKeyCode_Escape)
    {
        m_SelectedSpeciesSet.clear();
        m_SelectedSpecies.clear();
        m_SelectedIndex = -1;
        m_ShiftAnchorIndex = -1;
        UpdateSelectedCatalogClasses();
        e.Stop();
        return;
    }

    if (!primaryMod &&
        (e.Key == Input::kKeyCode_Left || e.Key == Input::kKeyCode_Right ||
         e.Key == Input::kKeyCode_Up || e.Key == Input::kKeyCode_Down))
    {
        if (!m_GridView && (e.Key == Input::kKeyCode_Left || e.Key == Input::kKeyCode_Right))
            return;

        float availW = 0.0f, viewportH = 0.0f, listOffsetY = 0.0f, rowStrideY = 0.0f, itemW = 0.0f, itemH = 0.0f;
        size_t cols = 1u;
        ComputeLibraryGridMetrics(availW, viewportH, listOffsetY, cols, rowStrideY, itemW, itemH);
        const int colCount = static_cast<int>(std::max<size_t>(1u, cols));

        const int cur = (m_SelectedIndex >= 0 && m_SelectedIndex < count) ? m_SelectedIndex : 0;
        int delta = 0;
        if (m_SelectedIndex < 0)
            delta = 0;
        else if (e.Key == Input::kKeyCode_Left)
            delta = -1;
        else if (e.Key == Input::kKeyCode_Right)
            delta = 1;
        else if (e.Key == Input::kKeyCode_Up)
            delta = -colCount;
        else
            delta = colCount;

        SelectCatalogIndex(std::clamp(cur + delta, 0, count - 1), shift, /*scrollIntoView=*/true);
        e.Stop();
        return;
    }

    if (!primaryMod &&
        (e.Key == Input::kKeyCode_PageUp || e.Key == Input::kKeyCode_PageDown ||
         e.Key == Input::kKeyCode_Home || e.Key == Input::kKeyCode_End))
    {
        int targetIndex = 0;
        if (e.Key == Input::kKeyCode_End)
        {
            targetIndex = count - 1;
        }
        else if (e.Key != Input::kKeyCode_Home)
        {
            float availW = 0.0f, viewportH = 0.0f, listOffsetY = 0.0f, rowStrideY = 0.0f, itemW = 0.0f, itemH = 0.0f;
            size_t cols = 1u;
            ComputeLibraryGridMetrics(availW, viewportH, listOffsetY, cols, rowStrideY, itemW, itemH);
            const int colCount = static_cast<int>(std::max<size_t>(1u, cols));
            const int pageRows = (rowStrideY > 0.0f) ? std::max(1, static_cast<int>(viewportH / rowStrideY) - 1) : 1;
            const int cur = (m_SelectedIndex >= 0 && m_SelectedIndex < count) ? m_SelectedIndex : 0;
            targetIndex = (e.Key == Input::kKeyCode_PageUp) ? (cur - pageRows * colCount)
                                                            : (cur + pageRows * colCount);
            targetIndex = std::clamp(targetIndex, 0, count - 1);
        }
        SelectCatalogIndex(targetIndex, shift, /*scrollIntoView=*/true);
        e.Stop();
    }
}

void ProcThreeTreeStudioPanel::ScrollCatalogIndexIntoView(int index)
{
    auto* sv = m_LibScroll.Get();
    if (!sv || index < 0 || static_cast<size_t>(index) >= m_FilteredItems.size())
        return;

    float availW = 0.0f, viewportH = 0.0f, listOffsetY = 0.0f, rowStrideY = 0.0f, itemW = 0.0f, itemH = 0.0f;
    size_t cols = 1u;
    ComputeLibraryGridMetrics(availW, viewportH, listOffsetY, cols, rowStrideY, itemW, itemH);

    const size_t row = static_cast<size_t>(index) / std::max<size_t>(1u, cols);
    const float rowTop = listOffsetY + static_cast<float>(row) * rowStrideY;
    const float rowBottom = rowTop + itemH;
    const float scrollY = sv->GetScrollY();
    if (rowTop < scrollY)
        sv->SetScrollY(rowTop);
    else if (rowBottom > scrollY + viewportH)
        sv->SetScrollY(std::max(0.0f, rowBottom - viewportH));
}

void ProcThreeTreeStudioPanel::SelectCatalogIndex(int index, bool extendRange,
                                                  bool scrollIntoView, bool triggerPreview)
{
    const int count = static_cast<int>(m_FilteredItems.size());
    if (count <= 0)
        return;

    const int clamped = std::clamp(index, 0, count - 1);
    const std::string& species = m_FilteredItems[static_cast<size_t>(clamped)].Name;
    if (extendRange)
    {
        if (m_ShiftAnchorIndex < 0)
            m_ShiftAnchorIndex = (m_SelectedIndex >= 0) ? m_SelectedIndex : 0;
        const int lo = std::clamp(std::min(m_ShiftAnchorIndex, clamped), 0, count - 1);
        const int hi = std::clamp(std::max(m_ShiftAnchorIndex, clamped), 0, count - 1);
        m_SelectedSpeciesSet.clear();
        for (int i = lo; i <= hi; ++i)
            m_SelectedSpeciesSet.insert(m_FilteredItems[static_cast<size_t>(i)].Name);
    }
    else
    {
        m_SelectedSpeciesSet.clear();
        m_SelectedSpeciesSet.insert(species);
        m_ShiftAnchorIndex = clamped;
    }

    m_SelectedIndex = clamped;
    m_SelectedSpecies = species;
    UpdateSelectedCatalogClasses();
    if (scrollIntoView)
        ScrollCatalogIndexIntoView(clamped);
    if (triggerPreview)
        RequestPresetPreview(species);
}

void ProcThreeTreeStudioPanel::SpawnSpecies(const std::string& species, const std::string& recipeJson)
{
    const auto sel = GetStudioSelection(m_Undo);
    ECS::World* world = sel.World;
    if (!world)
    {
        SetStatus("Open an editable scene first.");
        return;
    }
    auto cmd = std::make_unique<CreateProcThreeTreeCommand>(
        world, ECS::EntityHandle{}, 0, species, recipeJson, MakeSpawnCallbacks(world));
    if (sel.Undo) sel.Undo->Execute(std::move(cmd));
    else cmd->Do();
    SetStatus("Spawned " + species);
}

void ProcThreeTreeStudioPanel::ApplyRecipeToSelected(const std::string& recipeJson,
                                                     const std::string& description)
{
    const auto sel = m_ActiveTab == "stylized" ? GetStudioSelection(m_Undo) : GetLastActiveSelection();
    if (!sel.World || !sel.Entity.IsValid() || !sel.World->IsValid(sel.Entity))
    {
        SetStatus("Select one Preset Library object in the Hierarchy.");
        return;
    }
    auto* comp = sel.World->GetComponent<Components::ProcThreeTree>(sel.Entity);
    if (!comp)
    {
        SetStatus("Select an object with a Preset Library component.");
        return;
    }
    const std::string old = ProcThreeTree::GetRecipeJson(*comp);
    if (old == recipeJson)
    {
        SetStatus("The selected object already uses these settings.");
        return;
    }
    if (sel.Undo)
        sel.Undo->Execute(std::make_unique<ModifyProcThreeTreeRecipeCommand>(
            sel.World, sel.Entity, old, recipeJson, description, sel.Notifications));
    else
    {
        Components::ProcThreeTree updated = *comp;
        ProcThreeTree::SetRecipeJson(updated, recipeJson);
        sel.World->AddComponentImmediate(sel.Entity, updated);
        NotifyProcThreeTreeChanged(sel.Notifications, sel.World, sel.Entity);
    }
    if (sel.Notifications)
        sel.Notifications->NotifyComponentChange<Components::ProcThreeTree>(
            sel.World, sel.Entity, Editor::EditChangeKind::InspectorRebuild);
    SetStatus(description);
}

void ProcThreeTreeStudioPanel::ApplySelectedRecipePatch(const std::string& jsonPatch,
                                                        const std::string& description)
{
    const auto sel = GetLastActiveSelection();
    if (!sel.World || !sel.Entity.IsValid() || !sel.World->IsValid(sel.Entity))
    {
        SetStatus("Select an entity with a ProcThreeTree component first.");
        return;
    }
    auto* comp = sel.World->GetComponent<Components::ProcThreeTree>(sel.Entity);
    if (!comp)
        return;
    nlohmann::json base = nlohmann::json::parse(ProcThreeTree::GetRecipeJson(*comp), nullptr, false);
    const nlohmann::json patch = nlohmann::json::parse(jsonPatch, nullptr, false);
    if (!base.is_object() || !patch.is_object())
        return;
    for (auto it = patch.begin(); it != patch.end(); ++it)
        base[it.key()] = it.value();
    ApplyRecipeToSelected(base.dump(), description);
}

void ProcThreeTreeStudioPanel::UpdateSelectedCatalogClasses()
{
    const char* selClass = m_GridView ? "ptt-catalog-card-selected" : "ptt-catalog-row-selected";
    for (CatalogSlot& slot : m_CatalogPool)
    {
        if (!slot.Visible || !slot.Root || slot.BoundIndex < 0 ||
            static_cast<size_t>(slot.BoundIndex) >= m_FilteredItems.size())
            continue;
        const std::string& species = m_FilteredItems[static_cast<size_t>(slot.BoundIndex)].Name;
        const bool selected = (m_SelectedSpeciesSet.count(species) != 0);
        if (selected != slot.BoundSelected)
        {
            slot.BoundSelected = selected;
            if (selected)
                slot.Root->AddClass(selClass);
            else
                slot.Root->RemoveClass(selClass);
        }
    }
}

void ProcThreeTreeStudioPanel::EnsurePreviewSourceRegistered()
{
    if (!m_PreviewCachePruned)
    {
        m_PreviewCachePruned = true;
        ProcThreeTreeAssetExporter::PrunePreviewCacheIfNeeded();
    }

    AssetManager& assets = EngineCore::GetInstance().GetAssetManager();
    constexpr const char* kPreviewSourceAlias = "procthreetree_preview";
    if (assets.GetSourceRoot(kPreviewSourceAlias).empty())
    {
        AssetSourceDesc source{};
        source.Alias = kPreviewSourceAlias;
        source.Root = ProcThreeTreeAssetExporter::ResolvePreviewCacheDir();
        source.DerivedIdentity = true;
        source.RequiresScan = false;
        source.RegisterFileWatcher = false;
        source.TracksTombstones = false;
        source.CooksDerivedArtifactsOnMiss = false;
        source.AutoGenerateModelLods = false;
        (void)assets.RegisterSource(source);
    }
}

void ProcThreeTreeStudioPanel::QueuePrewarmForWindow(size_t startIdx, size_t endIdx)
{
    if (m_ActiveTab != "library" || m_FilteredItems.empty())
        return;

    const std::string variant = GetActiveVariant();
    const size_t lookaheadEnd = std::min(m_FilteredItems.size(), endIdx + kLibraryPrewarmLookahead);
    std::deque<PreviewRequest> nextQueue;
    for (size_t i = startIdx; i < lookaheadEnd && nextQueue.size() < kLibraryPrewarmMaxQueued; ++i)
        nextQueue.push_back(PreviewRequest{0u, m_FilteredItems[i].Name, variant, {}});

    if (nextQueue.empty())
        return;

    EnsurePreviewWorkerStarted();
    {
        std::lock_guard<std::mutex> lock(m_PreviewMutex);
        m_PrewarmQueue = std::move(nextQueue);
        m_PrewarmNotBefore = std::chrono::steady_clock::now() + kLibraryPrewarmDebounce;
    }
    m_PreviewCv.notify_one();
}

void ProcThreeTreeStudioPanel::EnsurePreviewWorkerStarted()
{
    if (m_PreviewWorker.joinable())
        return;
    m_PreviewStop = false;
    m_PreviewWorker = std::thread([this, post = GetPostHandle()]() {
        for (;;)
        {
            PreviewRequest req{};
            {
                std::unique_lock<std::mutex> lock(m_PreviewMutex);
                for (;;)
                {
                    if (m_PreviewStop)
                        return;
                    // Always prioritize explicit user click previews immediately.
                    if (m_PendingPreview.has_value())
                    {
                        req = std::move(*m_PendingPreview);
                        m_PendingPreview.reset();
                        break;
                    }
                    if (m_PrewarmQueue.empty())
                    {
                        m_PreviewCv.wait(lock, [this]() {
                            return m_PreviewStop || m_PendingPreview.has_value() || !m_PrewarmQueue.empty();
                        });
                        continue;
                    }
                    const auto now = std::chrono::steady_clock::now();
                    if (now < m_PrewarmNotBefore)
                    {
                        m_PreviewCv.wait_until(lock, m_PrewarmNotBefore, [this]() {
                            return m_PreviewStop || m_PendingPreview.has_value();
                        });
                        continue;
                    }
                    req = std::move(m_PrewarmQueue.front());
                    m_PrewarmQueue.pop_front();
                    break;
                }
            }

            // Skip already-cached entries on the worker thread (zero filesystem I/O on UI thread).
            if (req.Seq == 0u)
            {
                const std::filesystem::path cached =
                    ProcThreeTreeAssetExporter::ResolvePresetPreviewGlbPath(req.Species, req.Variant);
                std::error_code ec;
                if (std::filesystem::exists(cached, ec) && !ec &&
                    std::filesystem::file_size(cached, ec) > 0 && !ec)
                    continue;
            }

            if (req.RecipeJson.empty())
            {
                std::string err;
                if (!ProcThreeTree::ProcThreeTreeRuntime::Get().GetRecipeDefaults(
                        req.Species, BuildVariantOverridesJson(req.Variant), req.RecipeJson, err))
                    continue;
            }

            std::filesystem::path glbPath;
            std::string err;
            if (!ProcThreeTreeAssetExporter::EnsurePresetPreviewGlb(
                    req.Species, req.Variant, req.RecipeJson, glbPath, &err))
            {
                if (req.Seq > 0u)
                    post.Post([this, seq = req.Seq, err]() {
                        if (seq == m_PreviewRequestSeq)
                            SetStatus("Preview failed. " + err);
                    });
                continue;
            }

            // Pre-warming only populates the disk cache; never churn the UI thread while scrolling.
            if (req.Seq > 0u)
            {
                post.Post([this, seq = req.Seq, glbPath]() {
                    ApplyPreviewGlbOnUiThread(seq, glbPath);
                });
            }
        }
    });
}

void ProcThreeTreeStudioPanel::StopPreviewWorker()
{
    {
        std::lock_guard<std::mutex> lock(m_PreviewMutex);
        m_PreviewStop = true;
        m_PendingPreview.reset();
        m_PrewarmQueue.clear();
    }
    m_PreviewCv.notify_all();
    if (m_PreviewWorker.joinable())
        m_PreviewWorker.join();
}

void ProcThreeTreeStudioPanel::ApplyPreviewGlbOnUiThread(uint64_t seq, const std::filesystem::path& glbPath)
{
    if (seq != m_PreviewRequestSeq)
        return;

    EnsurePreviewSourceRegistered();
    Editor::EditorSceneCommands::Get().RegisterImportedAssets({glbPath});
    Editor::EditorSceneCommands::Get().SetAssetPreview(glbPath, true);
    SetStatus("Preview sent to Asset View.");
}

void ProcThreeTreeStudioPanel::RequestPresetPreview(const std::string& species, const std::string& recipeJson)
{
    const std::string variant =
        recipeJson.empty() ? GetActiveVariant() : ProcThreeTreeAssetExporter::VegetationPreviewVariant(recipeJson);
    const uint64_t seq = ++m_PreviewRequestSeq;
    const std::filesystem::path cached =
        ProcThreeTreeAssetExporter::ResolvePresetPreviewGlbPath(species, variant);
    std::error_code ec;
    if (std::filesystem::exists(cached, ec) && !ec && std::filesystem::file_size(cached, ec) > 0 && !ec)
    {
        ApplyPreviewGlbOnUiThread(seq, cached);
        return;
    }

    EnsurePreviewWorkerStarted();
    {
        std::lock_guard<std::mutex> lock(m_PreviewMutex);
        m_PendingPreview = PreviewRequest{seq, species, variant, recipeJson};
    }
    m_PreviewCv.notify_one();
}

void ProcThreeTreeStudioPanel::SelectCatalogPreset(const std::string& species)
{
    m_SelectedSpeciesSet.clear();
    m_SelectedSpeciesSet.insert(species);
    m_SelectedSpecies = species;
    m_SelectedIndex = -1;
    for (size_t i = 0; i < m_FilteredItems.size(); ++i)
    {
        if (m_FilteredItems[i].Name == species)
        {
            m_SelectedIndex = static_cast<int>(i);
            m_ShiftAnchorIndex = m_SelectedIndex;
            break;
        }
    }
    UpdateSelectedCatalogClasses();
    RequestPresetPreview(species);
}

namespace
{
std::mutex g_FocusMutex;
std::string g_PendingFocusTab;
std::string g_PendingFocusPreset;
} // namespace

void ProcThreeTreeStudioPanel::RequestFocusPreset(const std::string& tabId, const std::string& presetName)
{
    std::lock_guard<std::mutex> lock(g_FocusMutex);
    g_PendingFocusTab = tabId;
    g_PendingFocusPreset = presetName;
}

void ProcThreeTreeStudioPanel::ConsumePendingFocusPreset()
{
    std::string tabId;
    std::string presetName;
    {
        std::lock_guard<std::mutex> lock(g_FocusMutex);
        if (g_PendingFocusTab.empty() && g_PendingFocusPreset.empty())
            return;
        tabId = std::move(g_PendingFocusTab);
        presetName = std::move(g_PendingFocusPreset);
        g_PendingFocusTab.clear();
        g_PendingFocusPreset.clear();
    }
    if (!tabId.empty())
        SwitchTab(tabId);
    if (tabId == "stylized")
    {
        if (!presetName.empty())
            m_Vegetation->Load(presetName);
        return;
    }
    if (tabId == "materials" && !presetName.empty())
        m_SelectedMaterial = presetName;
    else if (!presetName.empty())
        m_SelectedSpecies = presetName;
}

uint32_t ProcThreeTreeStudioPanel::GetSelectedMaterialResolution() const
{
    if (auto* dd = m_MatRes.Get())
    {
        static constexpr uint32_t kRes[] = {256u, 512u, 1024u, 2048u};
        const int idx = dd->GetSelectedIndex();
        if (idx >= 0 && static_cast<size_t>(idx) < std::size(kRes))
            return kRes[idx];
    }
    return 512u;
}

uint64_t ProcThreeTreeStudioPanel::GetSelectedMaterialSeed() const
{
    if (auto* f = m_MatSeed.Get())
        return static_cast<uint64_t>(std::max(0, f->GetValue()));
    return 1u;
}

std::string ProcThreeTreeStudioPanel::GetSelectedMaterialChannel() const
{
    if (auto* dd = m_MatChannel.Get())
    {
        static constexpr const char* kChannels[] = {"material", "albedo", "normal", "roughness", "ao", "height"};
        const int idx = dd->GetSelectedIndex();
        if (idx >= 0 && static_cast<size_t>(idx) < std::size(kChannels))
            return kChannels[idx];
    }
    return "material";
}

void ProcThreeTreeStudioPanel::SetMaterialStatus(const std::string& msg)
{
    if (auto* lbl = m_MatStatus.Get())
        lbl->SetText(msg);
}

void ProcThreeTreeStudioPanel::RefreshMaterials()
{
    auto* grid = m_MatGrid.Get();
    if (!grid)
        return;

    std::string catFilter;
    if (auto* dd = m_MatCategory.Get())
    {
        static constexpr const char* kCats[] = {"", "core", "bark", "rock", "ground", "masonry", "snow"};
        const int idx = dd->GetSelectedIndex();
        if (idx >= 0 && static_cast<size_t>(idx) < std::size(kCats))
            catFilter = kCats[idx];
    }

    std::string queryLower;
    if (auto* sb = m_LibSearchBar.Get())
    {
        queryLower = sb->GetValue();
        std::transform(queryLower.begin(), queryLower.end(), queryLower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    }

    m_FilteredMaterials.clear();
    for (const auto& info : ProcThreeTree::ListMatsynthPresets())
    {
        if (!catFilter.empty() && info.Category != catFilter)
            continue;
        if (!queryLower.empty())
        {
            std::string hay = info.DisplayName + " " + info.Name + " " + info.Category;
            std::transform(hay.begin(), hay.end(), hay.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (hay.find(queryLower) == std::string::npos)
                continue;
        }
        m_FilteredMaterials.push_back(info);
    }

    if (auto* lbl = m_MatCount.Get())
    {
        lbl->SetText(std::to_string(m_FilteredMaterials.size()) + " materials" +
                     (ProcThreeTree::IsMatsynthAvailable() ? "" : " (Rust FFI unavailable)"));
    }

    grid->RemoveAllChildren();
    m_MatCards.clear();
    m_MatThumbs.clear();

    if (m_ActiveTab == "materials" && !m_FilteredMaterials.empty())
        EnsureMaterialWorkerStarted();

    for (const auto& info : m_FilteredMaterials)
    {
        auto card = std::make_unique<UIElement>();
        card->AddClass("ptt-mat-card");
        if (info.Name == m_SelectedMaterial)
            card->AddClass("ptt-mat-card-selected");

        auto thumb = std::make_unique<UIElement>();
        thumb->AddClass("ptt-mat-thumb");
        UIElement* thumbPtr = thumb.get();

        const std::filesystem::path cached = ProcThreeTreeAssetExporter::ResolveMatsynthThumbPath(info.Name, 1u);
        std::error_code ec;
        if (std::filesystem::exists(cached, ec) && !ec && std::filesystem::file_size(cached, ec) > 0 && !ec)
        {
            UI::Layout::SetBackgroundPath(*thumbPtr, cached.string());
        }
        else if (m_ActiveTab == "materials")
        {
            MaterialWorkItem w{};
            w.IsPreview = false;
            w.PresetName = info.Name;
            w.Seed = 1u;
            std::lock_guard<std::mutex> lock(m_MatMutex);
            if (m_MatQueue.size() < 256)
                m_MatQueue.push_back(std::move(w));
            m_MatCv.notify_one();
        }

        auto nameLbl = std::make_unique<Label>();
        nameLbl->AddClass("ptt-mat-name");
        nameLbl->SetText(info.DisplayName);

        auto catLbl = std::make_unique<Label>();
        catLbl->AddClass("ptt-mat-cat");
        catLbl->SetText(info.Category);

        const std::string presetName = info.Name;
        card->RegisterEventHandler(kEventMouseDown, [this, presetName](UIEvent& e) {
            if (e.Button == 0)
            {
                SelectMaterialPreset(presetName);
                e.Handled = true;
            }
        });

        UIElement* cardPtr = card.get();
        card->AddChild(std::move(thumb));
        card->AddChild(std::move(nameLbl));
        card->AddChild(std::move(catLbl));
        grid->AddChild(std::move(card));

        m_MatCards.emplace_back(info.Name, cardPtr);
        m_MatThumbs.emplace_back(info.Name, thumbPtr);
    }
}

void ProcThreeTreeStudioPanel::SelectMaterialPreset(const std::string& presetName)
{
    m_SelectedMaterial = presetName;
    for (const auto& [name, card] : m_MatCards)
    {
        if (!card)
            continue;
        if (name == presetName)
            card->AddClass("ptt-mat-card-selected");
        else
            card->RemoveClass("ptt-mat-card-selected");
    }
    SetMaterialStatus("Selected: " + presetName);
    RequestMaterialPreview(presetName);
}

void ProcThreeTreeStudioPanel::RequestMaterialPreview(const std::string& presetName)
{
    EnsureMaterialWorkerStarted();
    MaterialWorkItem w{};
    w.IsPreview = true;
    w.Seq = ++m_MatPreviewSeq;
    w.PresetName = presetName;
    w.Size = std::min(GetSelectedMaterialResolution(), 512u);
    w.Seed = GetSelectedMaterialSeed();
    w.Channel = GetSelectedMaterialChannel();
    {
        std::lock_guard<std::mutex> lock(m_MatMutex);
        m_MatQueue.erase(
            std::remove_if(m_MatQueue.begin(), m_MatQueue.end(),
                           [](const MaterialWorkItem& item) { return item.IsPreview; }),
            m_MatQueue.end());
        m_MatQueue.push_front(std::move(w));
    }
    m_MatCv.notify_one();
}

void ProcThreeTreeStudioPanel::EnsureMaterialWorkerStarted()
{
    std::lock_guard<std::mutex> lock(m_MatMutex);
    if (m_MatWorker.joinable() || m_MatStop)
        return;
    m_MatWorker = std::thread([this]() {
        for (;;)
        {
            MaterialWorkItem item{};
            {
                std::unique_lock<std::mutex> lk(m_MatMutex);
                m_MatCv.wait(lk, [this]() { return m_MatStop || !m_MatQueue.empty(); });
                if (m_MatStop)
                    return;
                item = std::move(m_MatQueue.front());
                m_MatQueue.pop_front();
            }

            if (item.IsPreview)
            {
                if (item.Seq != m_MatPreviewSeq)
                    continue;
                std::filesystem::path previewPath;
                bool ok = false;
                if (item.Channel == "material")
                    ok = ProcThreeTreeAssetExporter::EnsureMatsynthPreviewMaterial(
                        item.PresetName, item.Size, item.Seed, previewPath);
                else
                    ok = ProcThreeTreeAssetExporter::EnsureMatsynthChannelPreview(
                        item.PresetName, item.Size, item.Seed, item.Channel, previewPath);
                if (ok && item.Seq == m_MatPreviewSeq)
                {
                    GetPostHandle().Post([this, seq = item.Seq, previewPath]() {
                        if (seq != m_MatPreviewSeq)
                            return;
                        EnsurePreviewSourceRegistered();
                        Editor::EditorSceneCommands::Get().RegisterImportedAssets({previewPath});
                        Editor::EditorSceneCommands::Get().SetAssetPreview(previewPath, true);
                    });
                }
            }
            else
            {
                std::filesystem::path thumbPath;
                if (ProcThreeTreeAssetExporter::EnsureMatsynthThumbnail(item.PresetName, item.Seed, thumbPath))
                {
                    GetPostHandle().Post([this, presetName = item.PresetName, thumbPath]() {
                        for (const auto& [name, thumb] : m_MatThumbs)
                        {
                            if (name == presetName && thumb)
                            {
                                UI::Layout::SetBackgroundPath(*thumb, thumbPath.string());
                                break;
                            }
                        }
                    });
                }
            }
        }
    });
}

void ProcThreeTreeStudioPanel::StopMaterialWorker()
{
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lock(m_MatMutex);
        m_MatStop = true;
        m_MatQueue.clear();
        toJoin = std::move(m_MatWorker);
    }
    m_MatCv.notify_all();
    if (toJoin.joinable())
        toJoin.join();
}

} // namespace GameEngine::ProcThreeTreeEditor
