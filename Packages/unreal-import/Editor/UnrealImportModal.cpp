#include "UnrealImportModal.h"

#include "Editor/Assets/UnityImportHostedConverter.h"

#include "Input/KeyCodes.h"
#include "Logger/Logger.h"
#include "Platform/Shell.h"
#include "Types/PathUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextField.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <set>
#include <system_error>

namespace GameEngine {

using nlohmann::json;

namespace {

constexpr const char* kUnrealConverterType = "GameEngine.UnrealConverter.EditorHost, UnrealConverter";
constexpr const char* kUnrealConverterMethod = "Run";

constexpr uint32_t kColBackdrop = 0x99000000;
constexpr uint32_t kColWindow = 0xFF2C2C2C;
constexpr uint32_t kColBar = 0xFF1D1C1D;
constexpr uint32_t kColBorder = 0xFF444444;
constexpr uint32_t kColField = 0xFF1E1E1E;
constexpr uint32_t kColText = 0xFFFFFFFF;
constexpr uint32_t kColMuted = 0xFFB0B0B0;
constexpr uint32_t kColWarn = 0xFFFFB4A8;
constexpr uint32_t kColAccent = 0xFF4C9AFF;
constexpr float kWindowWidthPx = 660.0f;

void StyleLabel(Label* label, uint32_t color, float fontSize) {
    label->Style().Set(Style::Color, color).Set(Style::FontSize, StyleLength::Px(fontSize));
}

void StyleField(TextField* field) {
    field->Style()
        .Set(Style::Width, StyleLength::Percent(100.0f))
        .Set(Style::BackgroundColor, kColField)
        .Set(Style::BorderWidth, Box4{1, 1, 1, 1})
        .Set(Style::BorderColor, BorderColorsTRBL{0xFF555555, 0xFF555555, 0xFF555555, 0xFF555555})
        .Set(Style::BorderRadius, CornerRadiiTLTRBRBL{4, 4, 4, 4})
        .Set(Style::PaddingTop, StyleLength::Px(6.0f)).Set(Style::PaddingRight, StyleLength::Px(8.0f))
        .Set(Style::PaddingBottom, StyleLength::Px(6.0f)).Set(Style::PaddingLeft, StyleLength::Px(8.0f))
        .Set(Style::Color, kColText);
}

long long JsonInt(const json& obj, const char* key, long long fallback = 0) {
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_number()) return fallback;
    return it->get<long long>();
}

#ifdef _WIN32
std::filesystem::path LongPathSafe(const std::filesystem::path& p) {
    std::filesystem::path abs = std::filesystem::absolute(p);
    abs.make_preferred();
    const std::wstring& native = abs.native();
    if (native.rfind(LR"(\\?\)", 0) == 0 || native.rfind(LR"(\\)", 0) == 0)
        return abs;
    return std::filesystem::path(LR"(\\?\)" + native);
}
#else
const std::filesystem::path& LongPathSafe(const std::filesystem::path& p) {
    return p;
}
#endif

} // namespace

UnrealImportModal::UnrealImportModal() {
    BuildUI();
}

UnrealImportModal::~UnrealImportModal() {
    m_CancelRequested.store(true);
    if (m_Worker.joinable())
        m_Worker.join();
}

void UnrealImportModal::SetProjectContext(std::filesystem::path defaultDestination,
                                          std::filesystem::path cacheRoot,
                                          std::filesystem::path assetDbPath) {
    m_DefaultDestination = std::move(defaultDestination);
    m_CacheRoot = std::move(cacheRoot);
    m_AssetDbPath = std::move(assetDbPath);
}

void UnrealImportModal::BuildUI() {
    SetOverlayLayer(OverlayLayer::BlockingDialog);
    Style()
        .Set(Style::Position, PositionType::Absolute)
        .Set(Style::PositionLeft, StyleLength::Px(0.0f)).Set(Style::PositionTop, StyleLength::Px(0.0f))
        .Set(Style::Width, StyleLength::Percent(100.0f)).Set(Style::Height, StyleLength::Percent(100.0f))
        .Set(Style::ZIndex, 10000)
        .Set(Style::Display, DisplayMode::None)
        .Set(Style::PointerEvents, false);

    auto backdrop = std::make_unique<UIElement>();
    backdrop->Style()
        .Set(Style::Position, PositionType::Absolute)
        .Set(Style::PositionLeft, StyleLength::Px(0.0f)).Set(Style::PositionTop, StyleLength::Px(0.0f))
        .Set(Style::Width, StyleLength::Percent(100.0f)).Set(Style::Height, StyleLength::Percent(100.0f))
        .Set(Style::BackgroundColor, kColBackdrop)
        .Set(Style::Display, DisplayMode::Flex)
        .Set(Style::AlignItems, AlignItems::Center)
        .Set(Style::JustifyContent, JustifyContent::Center)
        .Set(Style::PointerEvents, true);

    auto window = std::make_unique<UIElement>();
    window->Style()
        .Set(Style::Display, DisplayMode::Flex)
        .Set(Style::FlexDir, FlexDirection::Column)
        .Set(Style::Position, PositionType::Relative)
        .Set(Style::BackgroundColor, kColWindow)
        .Set(Style::BorderWidth, Box4{1, 1, 1, 1})
        .Set(Style::BorderColor, BorderColorsTRBL{kColBorder, kColBorder, kColBorder, kColBorder})
        .Set(Style::BorderRadius, CornerRadiiTLTRBRBL{8, 8, 8, 8})
        .Set(Style::BoxShadowProp, BoxShadowValue{0.0f, 8.0f, 24.0f, 0x99000000u})
        .Set(Style::Width, StyleLength::Px(kWindowWidthPx))
        .Set(Style::MaxWidth, StyleLength::Percent(90.0f))
        .Set(Style::OverflowProp, Overflow::Hidden);

    // Header
    {
        auto header = std::make_unique<UIElement>();
        header->Style()
            .Set(Style::PaddingTop, StyleLength::Px(14.0f)).Set(Style::PaddingRight, StyleLength::Px(18.0f))
            .Set(Style::PaddingBottom, StyleLength::Px(14.0f)).Set(Style::PaddingLeft, StyleLength::Px(18.0f))
            .Set(Style::BackgroundColor, kColBar)
            .Set(Style::BorderBottomWidth, 1.0f).Set(Style::BorderBottomColor, (uint32_t)0xFF333333);
        auto title = std::make_unique<Label>();
        title->SetText("Import Unreal Assets");
        title->Style().Set(Style::Color, kColText).Set(Style::FontSize, StyleLength::Px(17.0f)).Set(Style::FontWeight, 600);
        header->AddChild(std::move(title));
        window->AddChild(std::move(header));
    }

    auto content = std::make_unique<UIElement>();
    content->Style()
        .Set(Style::Display, DisplayMode::Flex).Set(Style::FlexDir, FlexDirection::Column)
        .Set(Style::PaddingTop, StyleLength::Px(16.0f)).Set(Style::PaddingRight, StyleLength::Px(18.0f))
        .Set(Style::PaddingBottom, StyleLength::Px(16.0f)).Set(Style::PaddingLeft, StyleLength::Px(18.0f))
        .Set(Style::BackgroundColor, kColWindow);

    auto column = [](float gap) {
        auto e = std::make_unique<UIElement>();
        e->Style().Set(Style::Display, DisplayMode::Flex).Set(Style::FlexDir, FlexDirection::Column).Set(Style::Gap, StyleLength::Px(gap));
        return e;
    };
    auto row = [](float gap) {
        auto e = std::make_unique<UIElement>();
        e->Style().Set(Style::Display, DisplayMode::Flex).Set(Style::FlexDir, FlexDirection::Row)
            .Set(Style::Gap, StyleLength::Px(gap)).Set(Style::AlignItems, AlignItems::Center);
        return e;
    };
    auto captionLabel = [](const std::string& text) {
        auto l = std::make_unique<Label>();
        l->SetText(text);
        StyleLabel(l.get(), kColMuted, 12.5f);
        return l;
    };

    // ---- Config section ----
    {
        auto section = column(10.0f);
        m_ConfigSection = section.get();

        // Source path row
        {
            auto group = column(4.0f);
            group->AddChild(captionLabel("Unreal source (.uasset, .umap, .pak, .utoc, or Content folder)"));
            auto r = row(6.0f);
            auto field = std::make_unique<TextField>();
            m_SourceField = field.get();
            StyleField(field.get());
            field->Style().Set(Style::FlexGrow, 1.0f).Set(Style::FlexShrink, 1.0f);
            field->SetOnCommit([this]() {
                if (!m_SourceField) return;
                const std::string v = m_SourceField->GetValue();
                if (v.empty()) return;
                m_SourcePath = PathFromUtf8(v);
                StartListInventory(m_SourcePath);
            });
            r->AddChild(std::move(field));

            auto browseFile = std::make_unique<Button>();
            browseFile->SetText("File…");
            browseFile->AddClass("secondary");
            browseFile->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnBrowseFile(); });
            r->AddChild(std::move(browseFile));

            auto browseDir = std::make_unique<Button>();
            browseDir->SetText("Folder…");
            browseDir->AddClass("secondary");
            browseDir->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnBrowseFolder(); });
            r->AddChild(std::move(browseDir));
            group->AddChild(std::move(r));

            auto mode = std::make_unique<Label>();
            m_ModeBadgeLabel = mode.get();
            mode->SetText("");
            StyleLabel(mode.get(), kColAccent, 12.0f);
            group->AddChild(std::move(mode));
            section->AddChild(std::move(group));
        }

        // Scene list
        {
            auto group = column(4.0f);
            auto head = std::make_unique<Label>();
            m_SceneHeaderLabel = head.get();
            head->SetText("Levels (.umap) in source");
            StyleLabel(head.get(), kColText, 13.5f);
            head->Style().Set(Style::FontWeight, 600);
            group->AddChild(std::move(head));

            auto scroll = std::make_unique<ScrollView>();
            m_SceneListScroll = scroll.get();
            scroll->Style()
                .Set(Style::FlexGrow, 0.0f).Set(Style::FlexShrink, 0.0f)
                .Set(Style::MaxHeight, StyleLength::Px(150.0f))
                .Set(Style::BackgroundColor, (uint32_t)0xFF232323)
                .Set(Style::BorderRadius, CornerRadiiTLTRBRBL{4, 4, 4, 4})
                .Set(Style::OverflowProp, Overflow::Hidden);
            auto list = std::make_unique<UIElement>();
            m_SceneListContainer = list.get();
            list->Style()
                .Set(Style::Display, DisplayMode::Flex).Set(Style::FlexDir, FlexDirection::Column).Set(Style::Gap, StyleLength::Px(2.0f))
                .Set(Style::PaddingTop, StyleLength::Px(6.0f)).Set(Style::PaddingRight, StyleLength::Px(8.0f))
                .Set(Style::PaddingBottom, StyleLength::Px(6.0f)).Set(Style::PaddingLeft, StyleLength::Px(8.0f));
            scroll->AddContent(std::move(list));
            group->AddChild(std::move(scroll));

            auto counts = std::make_unique<Label>();
            m_AssetCountsLabel = counts.get();
            counts->SetText("");
            StyleLabel(counts.get(), kColMuted, 12.0f);
            group->AddChild(std::move(counts));
            section->AddChild(std::move(group));
        }

        // Unbaked procedural preference (enabled by default)
        {
            auto box = std::make_unique<Checkbox>();
            m_UnbakedCheckbox = box.get();
            box->SetText("Keep procedural assets unbaked (Spline, Terrain, ShaderGraph, PCG/GeometryScript .graph)");
            box->SetChecked(true);
            box->Style().Set(Style::Color, kColText).Set(Style::FontSize, StyleLength::Px(12.5f));
            section->AddChild(std::move(box));
        }

        // Optional Unreal version + AES key / .usmap (used for cooked .pak/.utoc)
        {
            auto optRow = row(8.0f);
            auto verCol = column(4.0f);
            verCol->Style().Set(Style::Width, StyleLength::Px(120.0f));
            verCol->AddChild(captionLabel("UE version"));
            auto verField = std::make_unique<TextField>();
            m_UeVersionField = verField.get();
            StyleField(verField.get());
            verField->SetValue("Auto");
            verCol->AddChild(std::move(verField));
            optRow->AddChild(std::move(verCol));

            auto aesCol = column(4.0f);
            aesCol->Style().Set(Style::FlexGrow, 1.0f).Set(Style::FlexShrink, 1.0f);
            aesCol->AddChild(captionLabel("AES key (optional, cooked encrypted .pak)"));
            auto aesField = std::make_unique<TextField>();
            m_AesKeyField = aesField.get();
            StyleField(aesField.get());
            aesCol->AddChild(std::move(aesField));
            optRow->AddChild(std::move(aesCol));
            section->AddChild(std::move(optRow));
        }

        {
            auto group = column(4.0f);
            group->AddChild(captionLabel("Mappings file (.usmap, optional for unversioned cooked UE5 packages)"));
            auto r = row(6.0f);
            auto field = std::make_unique<TextField>();
            m_UsmapField = field.get();
            StyleField(field.get());
            field->Style().Set(Style::FlexGrow, 1.0f).Set(Style::FlexShrink, 1.0f);
            r->AddChild(std::move(field));
            auto browse = std::make_unique<Button>();
            browse->SetText("Browse…");
            browse->AddClass("secondary");
            browse->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnBrowseUsmap(); });
            r->AddChild(std::move(browse));
            group->AddChild(std::move(r));
            section->AddChild(std::move(group));
        }

        // Destination
        {
            auto group = column(4.0f);
            group->AddChild(captionLabel("Destination (inside the current project's assets)"));
            auto r = row(8.0f);
            auto field = std::make_unique<TextField>();
            m_DestField = field.get();
            StyleField(field.get());
            field->Style().Set(Style::FlexGrow, 1.0f).Set(Style::FlexShrink, 1.0f);
            r->AddChild(std::move(field));
            auto browse = std::make_unique<Button>();
            browse->SetText("Browse…");
            browse->AddClass("secondary");
            browse->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnBrowseDestination(); });
            r->AddChild(std::move(browse));
            group->AddChild(std::move(r));
            section->AddChild(std::move(group));
        }

        // Warning label
        {
            auto l = std::make_unique<Label>();
            m_ConfigWarningLabel = l.get();
            l->SetText("");
            StyleLabel(l.get(), kColWarn, 12.5f);
            l->Style().Set(Style::Display, DisplayMode::None);
            section->AddChild(std::move(l));
        }

        // Footer
        {
            auto footer = row(8.0f);
            footer->Style().Set(Style::JustifyContent, JustifyContent::FlexEnd).Set(Style::PaddingTop, StyleLength::Px(6.0f));
            auto cancel = std::make_unique<Button>();
            cancel->SetText("Cancel");
            cancel->AddClass("secondary");
            cancel->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnCancel(); });
            footer->AddChild(std::move(cancel));
            auto importBtn = std::make_unique<Button>();
            importBtn->SetText("Import");
            importBtn->AddClass("primary");
            importBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnImport(); });
            footer->AddChild(std::move(importBtn));
            section->AddChild(std::move(footer));
        }

        content->AddChild(std::move(section));
    }

    // ---- Busy section ----
    {
        auto section = column(10.0f);
        m_BusySection = section.get();
        section->Style().Set(Style::Display, DisplayMode::None);

        auto phase = std::make_unique<Label>();
        m_PhaseLabel = phase.get();
        phase->SetText("Preparing…");
        StyleLabel(phase.get(), kColText, 13.5f);
        section->AddChild(std::move(phase));

        auto track = std::make_unique<UIElement>();
        track->Style()
            .Set(Style::Width, StyleLength::Percent(100.0f)).Set(Style::Height, StyleLength::Px(14.0f))
            .Set(Style::BackgroundColor, kColField)
            .Set(Style::BorderRadius, CornerRadiiTLTRBRBL{7, 7, 7, 7})
            .Set(Style::OverflowProp, Overflow::Hidden);
        auto fill = std::make_unique<UIElement>();
        m_ProgressFill = fill.get();
        fill->Style()
            .Set(Style::Width, StyleLength::Percent(0.0f)).Set(Style::Height, StyleLength::Percent(100.0f))
            .Set(Style::BackgroundColor, kColAccent);
        track->AddChild(std::move(fill));
        section->AddChild(std::move(track));

        auto sub = std::make_unique<Label>();
        m_SubProgressLabel = sub.get();
        sub->SetText("");
        StyleLabel(sub.get(), kColMuted, 12.0f);
        sub->Style().Set(Style::Display, DisplayMode::None);
        section->AddChild(std::move(sub));

        content->AddChild(std::move(section));
    }

    // ---- Complete section ----
    {
        auto section = column(12.0f);
        m_CompleteSection = section.get();
        section->Style().Set(Style::Display, DisplayMode::None);

        auto summary = std::make_unique<Label>();
        m_SummaryLabel = summary.get();
        summary->SetText("");
        StyleLabel(summary.get(), kColText, 13.0f);
        section->AddChild(std::move(summary));

        auto openRow = std::make_unique<UIElement>();
        m_OpenSceneRow = openRow.get();
        openRow->Style().Set(Style::Display, DisplayMode::Flex).Set(Style::FlexDir, FlexDirection::Row)
            .Set(Style::FlexWrap, true).Set(Style::Gap, StyleLength::Px(8.0f));
        section->AddChild(std::move(openRow));

        auto footer = row(8.0f);
        footer->Style().Set(Style::JustifyContent, JustifyContent::FlexEnd).Set(Style::PaddingTop, StyleLength::Px(6.0f));
        auto dismiss = std::make_unique<Button>();
        dismiss->SetText("Dismiss");
        dismiss->AddClass("primary");
        dismiss->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Dismiss(); });
        footer->AddChild(std::move(dismiss));
        section->AddChild(std::move(footer));

        content->AddChild(std::move(section));
    }

    // ---- Error section ----
    {
        auto section = column(12.0f);
        m_ErrorSection = section.get();
        section->Style().Set(Style::Display, DisplayMode::None);

        auto err = std::make_unique<Label>();
        m_ErrorLabel = err.get();
        err->SetText("");
        StyleLabel(err.get(), kColWarn, 12.5f);
        section->AddChild(std::move(err));

        auto footer = row(8.0f);
        footer->Style().Set(Style::JustifyContent, JustifyContent::FlexEnd).Set(Style::PaddingTop, StyleLength::Px(6.0f));
        auto dismiss = std::make_unique<Button>();
        dismiss->SetText("Dismiss");
        dismiss->AddClass("secondary");
        dismiss->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Dismiss(); });
        footer->AddChild(std::move(dismiss));
        section->AddChild(std::move(footer));

        content->AddChild(std::move(section));
    }

    window->AddChild(std::move(content));

    backdrop->RegisterEventHandler(kEventKeyDown, [this](UIEvent& e) {
        if (!m_Visible) return;
        if (e.Key == Input::kKeyCode_Escape && !m_Busy.load()) {
            e.Handled = true;
            OnCancel();
        }
    });

    backdrop->AddChild(std::move(window));
    AddChild(std::move(backdrop));
}

void UnrealImportModal::ShowSection(State state) {
    m_State = state;
    auto set = [](UIElement* e, bool visible) {
        if (e) e->Style().Set(Style::Display, visible ? DisplayMode::Flex : DisplayMode::None);
    };
    set(m_ConfigSection, state == State::Config);
    set(m_BusySection, state == State::Busy);
    set(m_CompleteSection, state == State::Complete);
    set(m_ErrorSection, state == State::Error);
}

void UnrealImportModal::Show(const std::filesystem::path& sourcePath) {
    if (m_Busy.load()) return;
    m_Visible = true;
    Style().Set(Style::Display, DisplayMode::Block).Set(Style::PointerEvents, false);

    m_SourcePath = sourcePath;
    if (m_SourceField) m_SourceField->SetValue(PathToUtf8(sourcePath));
    if (m_DestField) m_DestField->SetValue(PathToUtf8(m_DefaultDestination));
    if (m_ModeBadgeLabel) m_ModeBadgeLabel->SetText("");
    if (m_AssetCountsLabel) m_AssetCountsLabel->SetText("");
    if (m_SceneHeaderLabel) m_SceneHeaderLabel->SetText("Levels (.umap) in source");
    if (m_SceneListContainer) m_SceneListContainer->RemoveAllChildren();
    if (m_SceneListScroll) m_SceneListScroll->SetScrollY(0.0f);
    m_SceneRows.clear();
    m_HasAssetOnlySelection = false;
    m_RegistrationPending = false;
    if (m_ConfigWarningLabel) m_ConfigWarningLabel->Style().Set(Style::Display, DisplayMode::None);

    const bool converterReady = !m_ConverterDll.empty() && std::filesystem::exists(m_ConverterDll);
    if (!converterReady && m_ConfigWarningLabel) {
        m_ConfigWarningLabel->SetText(
            "Converter assembly is missing from Packages/unreal-import/Tools/UnrealConverter.dll. "
            "Build Tools/UnrealConverter or rebuild the Editor to stage it.");
        m_ConfigWarningLabel->Style().Set(Style::Display, DisplayMode::Block);
    }

    ShowSection(State::Config);
    if (!sourcePath.empty())
        StartListInventory(sourcePath);
}

void UnrealImportModal::Hide() {
    m_Visible = false;
    Style().Set(Style::Display, DisplayMode::None).Set(Style::PointerEvents, false);
}

void UnrealImportModal::OnCancel() {
    if (m_Busy.load()) return;
    Hide();
}

void UnrealImportModal::Dismiss() {
    Hide();
}

void UnrealImportModal::OnBrowseFile() {
    const std::filesystem::path picked =
        Platform::SelectFile(m_SourcePath, "Unreal Assets", "*.uasset;*.umap;*.pak;*.utoc");
    if (picked.empty()) return;
    m_SourcePath = picked;
    if (m_SourceField) m_SourceField->SetValue(PathToUtf8(picked));
    StartListInventory(picked);
}

void UnrealImportModal::OnBrowseFolder() {
    const std::filesystem::path picked = Platform::SelectFolder(m_SourcePath);
    if (picked.empty()) return;
    m_SourcePath = picked;
    if (m_SourceField) m_SourceField->SetValue(PathToUtf8(picked));
    StartListInventory(picked);
}

void UnrealImportModal::OnBrowseUsmap() {
    const std::filesystem::path cur = m_UsmapField ? PathFromUtf8(m_UsmapField->GetValue()) : std::filesystem::path{};
    const std::filesystem::path picked = Platform::SelectFile(cur, "Unreal Mappings", "*.usmap");
    if (picked.empty()) return;
    if (m_UsmapField) m_UsmapField->SetValue(PathToUtf8(picked));
}

void UnrealImportModal::OnBrowseDestination() {
    const std::filesystem::path picked = Platform::SelectFolder(DestinationDir());
    if (picked.empty()) return;
    if (m_DestField) m_DestField->SetValue(PathToUtf8(picked));
}

std::filesystem::path UnrealImportModal::DestinationDir() const {
    if (m_DestField) {
        const std::string v = m_DestField->GetValue();
        if (!v.empty()) return PathFromUtf8(v);
    }
    return m_DefaultDestination;
}

void UnrealImportModal::StartListInventory(const std::filesystem::path& source) {
    if (m_ConverterDll.empty() || !std::filesystem::exists(m_ConverterDll)) return;
    if (m_Busy.exchange(true)) return;
    if (m_Worker.joinable()) m_Worker.join();
    m_CancelRequested.store(false);

    if (m_SceneHeaderLabel) m_SceneHeaderLabel->SetText("Scanning Unreal source…");
    if (m_SceneListContainer) m_SceneListContainer->RemoveAllChildren();
    m_SceneRows.clear();

    std::vector<std::string> args = {"--list", PathToUtf8(source)};
    if (m_UeVersionField && !m_UeVersionField->GetValue().empty()) {
        args.push_back("--ue-version");
        args.push_back(m_UeVersionField->GetValue());
    }
    if (m_AesKeyField && !m_AesKeyField->GetValue().empty()) {
        args.push_back("--aes");
        args.push_back(m_AesKeyField->GetValue());
    }
    if (m_UsmapField && !m_UsmapField->GetValue().empty()) {
        args.push_back("--usmap");
        args.push_back(m_UsmapField->GetValue());
    }

    const std::filesystem::path dll = m_ConverterDll;
    m_Worker = std::thread([this, dll, args = std::move(args)]() {
        std::string stdoutAll;
        ConverterRunResult res = RunHostedManagedConverter(
            dll, kUnrealConverterType, kUnrealConverterMethod, args,
            [&stdoutAll](const std::string& line) { stdoutAll += line; },
            m_CancelRequested);
        std::string tail = res.StderrTail;
        const bool ok = res.Spawned && res.ExitCode == 0;
        this->PostAction([this, ok, stdoutAll, tail]() {
            m_Busy.store(false);
            if (!ok) {
                ShowError("Could not scan Unreal source.\n\n" + tail);
                return;
            }
            PopulateInventory(stdoutAll);
        });
    });
}

void UnrealImportModal::PopulateInventory(const std::string& inventoryJson) {
    json inv;
    try {
        inv = json::parse(inventoryJson);
    } catch (const std::exception&) {
        ShowError("UnrealConverter returned an unreadable inventory.");
        return;
    }

    m_SourceMode = inv.value("sourceMode", std::string("uncooked"));
    if (m_ModeBadgeLabel) {
        m_ModeBadgeLabel->SetText(
            m_SourceMode == "cooked"
                ? "Detected: Cooked archive (.pak / IoStore / .uexp) — parsed via CUE4Parse"
                : "Detected: Uncooked editor assets (.uasset / .umap) — unbaked procedural graph mode");
    }

    if (m_SceneListContainer) m_SceneListContainer->RemoveAllChildren();
    if (m_SceneListScroll) m_SceneListScroll->SetScrollY(0.0f);
    m_SceneRows.clear();

    auto scenesIt = inv.find("scenes");
    const bool hasScenes = scenesIt != inv.end() && scenesIt->is_array() && !scenesIt->empty();
    auto assetsIt = inv.find("assets");
    const size_t assetCount = (assetsIt != inv.end() && assetsIt->is_array()) ? assetsIt->size() : 0;
    m_HasAssetOnlySelection = !hasScenes && assetCount > 0;

    if (hasScenes) {
        for (const auto& s : *scenesIt) {
            SceneRow rowData;
            rowData.Name = s.value("name", std::string());
            rowData.Path = s.value("path", std::string());
            rowData.Kind = s.value("kind", std::string());

            auto box = std::make_unique<Checkbox>();
            box->SetText(rowData.Name.empty() ? rowData.Path : (rowData.Name + "   " + rowData.Path));
            box->SetChecked(true);
            box->Style().Set(Style::Color, kColText).Set(Style::FontSize, StyleLength::Px(12.5f));
            box->SetOnValueChanged([this](const bool&) { UpdateSelectedCount(); });
            rowData.Box = box.get();
            if (m_SceneListContainer) m_SceneListContainer->AddChild(std::move(box));
            m_SceneRows.push_back(std::move(rowData));
        }
        UpdateSelectedCount();
    } else if (m_SceneHeaderLabel) {
        m_SceneHeaderLabel->SetText(
            assetCount > 0
                ? ("Standalone assets (" + std::to_string(assetCount) + " asset(s), no .umap levels)")
                : "No .umap levels or supported .uasset files found");
    }

    if (m_AssetCountsLabel) {
        json counts = inv.value("assetCounts", json::object());
        const long long models = JsonInt(counts, "model");
        const long long textures = JsonInt(counts, "texture");
        const long long materials = JsonInt(counts, "material") + JsonInt(counts, "material_graph");
        const long long procGraphs = JsonInt(counts, "procedural_graph");
        m_AssetCountsLabel->SetText(
            "Assets: " + std::to_string(models) + " meshes · " +
            std::to_string(textures) + " textures · " +
            std::to_string(materials) + " materials/graphs · " +
            std::to_string(procGraphs) + " unbaked procedural graphs");
    }

    if (!hasScenes && assetCount == 0 && m_ConfigWarningLabel) {
        m_ConfigWarningLabel->SetText("No supported Unreal assets or levels were found in this source.");
        m_ConfigWarningLabel->Style().Set(Style::Display, DisplayMode::Block);
    } else if (m_ConfigWarningLabel) {
        m_ConfigWarningLabel->Style().Set(Style::Display, DisplayMode::None);
    }
}

void UnrealImportModal::UpdateSelectedCount() {
    int selected = 0;
    for (const auto& r : m_SceneRows)
        if (r.Box && r.Box->IsChecked()) ++selected;
    if (m_SceneHeaderLabel) {
        m_SceneHeaderLabel->SetText("Levels (.umap) in source  (" + std::to_string(selected) + " of " +
                                    std::to_string(m_SceneRows.size()) + " selected)");
    }
}

void UnrealImportModal::OnImport() {
    if (m_Busy.load()) return;
    if (m_ConverterDll.empty() || !std::filesystem::exists(m_ConverterDll)) {
        if (m_ConfigWarningLabel) {
            m_ConfigWarningLabel->SetText("UnrealConverter.dll is missing from Packages/unreal-import/Tools/.");
            m_ConfigWarningLabel->Style().Set(Style::Display, DisplayMode::Block);
        }
        return;
    }
    if (m_SourcePath.empty()) {
        if (m_ConfigWarningLabel) {
            m_ConfigWarningLabel->SetText("Pick an Unreal .uasset, .umap, .pak, or Content folder first.");
            m_ConfigWarningLabel->Style().Set(Style::Display, DisplayMode::Block);
        }
        return;
    }

    std::vector<std::string> sceneArgs;
    for (const auto& r : m_SceneRows) {
        if (r.Box && r.Box->IsChecked() && !r.Path.empty()) {
            sceneArgs.push_back("--scene");
            sceneArgs.push_back(r.Path);
        }
    }
    if (!m_SceneRows.empty() && sceneArgs.empty() && !m_HasAssetOnlySelection) {
        if (m_ConfigWarningLabel) {
            m_ConfigWarningLabel->SetText("Select at least one level to import.");
            m_ConfigWarningLabel->Style().Set(Style::Display, DisplayMode::Block);
        }
        return;
    }
    if (m_ConfigWarningLabel) m_ConfigWarningLabel->Style().Set(Style::Display, DisplayMode::None);

    StartConversion(sceneArgs);
}

void UnrealImportModal::StartConversion(const std::vector<std::string>& sceneArgs) {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const long long stamp = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    m_StageDir = m_CacheRoot / "UnrealImport" / ("import-" + std::to_string(stamp));
    m_StageAssetsDir = m_StageDir / "assets";
    std::error_code ec;
    std::filesystem::create_directories(m_StageDir, ec);
    if (ec) {
        ShowError("Could not create staging folder:\n" + PathToUtf8(m_StageDir));
        return;
    }

    std::vector<std::string> args = {
        "--input", PathToUtf8(m_SourcePath),
        "--project", PathToUtf8(m_StageDir),
        "--json"
    };
    for (const auto& a : sceneArgs) args.push_back(a);
    if (!m_AssetDbPath.empty() && std::filesystem::exists(m_AssetDbPath)) {
        args.push_back("--assetdb");
        args.push_back(PathToUtf8(m_AssetDbPath));
    }
    if (m_UeVersionField && !m_UeVersionField->GetValue().empty()) {
        args.push_back("--ue-version");
        args.push_back(m_UeVersionField->GetValue());
    }
    if (m_AesKeyField && !m_AesKeyField->GetValue().empty()) {
        args.push_back("--aes");
        args.push_back(m_AesKeyField->GetValue());
    }
    if (m_UsmapField && !m_UsmapField->GetValue().empty()) {
        args.push_back("--usmap");
        args.push_back(m_UsmapField->GetValue());
    }
    if (!m_UnbakedCheckbox || m_UnbakedCheckbox->IsChecked())
        args.push_back("--unbaked");

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_ProgressPhase.clear();
        m_ProgressDetail.clear();
        m_ProgressStep = 0;
        m_ProgressTotal = -1;
        m_Outputs.clear();
        m_Scenes.clear();
        m_ConversionOk = false;
        m_ConversionSpawned = false;
        m_ConversionExit = -1;
        m_StderrTail.clear();
        m_MatGenerated = m_ShaderGraphsGenerated = m_ProceduralGraphsGenerated = 0;
        m_SplinesPreserved = m_TerrainsPreserved = m_TexCopied = m_ModelsSeeded = 0;
        m_SkeletalMeshesConverted = m_AnimationsConverted = m_MorphTargetsPreserved = 0;
        m_GroomsConverted = m_HumanoidDocumentsGenerated = 0;
        m_ParticleStacksGenerated = m_TimelinesGenerated = m_AudioClipsGenerated = m_MetaSoundsSynthesized = 0;
        m_Diagnostics.clear();
        m_MovedHumanoids.clear();
    }

    if (m_ProgressFill) m_ProgressFill->Style().Set(Style::Width, StyleLength::Percent(0.0f));
    if (m_PhaseLabel) m_PhaseLabel->SetText("Starting Unreal conversion…");
    if (m_SubProgressLabel) m_SubProgressLabel->Style().Set(Style::Display, DisplayMode::None);
    ShowSection(State::Busy);

    if (m_Busy.exchange(true)) return;
    if (m_Worker.joinable()) m_Worker.join();
    m_CancelRequested.store(false);

    const std::filesystem::path dll = m_ConverterDll;
    m_Worker = std::thread([this, dll, args = std::move(args)]() {
        ConverterRunResult res = RunHostedManagedConverter(
            dll, kUnrealConverterType, kUnrealConverterMethod, args,
            [this](const std::string& line) {
                if (line.empty()) return;
                json obj;
                try { obj = json::parse(line); } catch (const std::exception&) { return; }

                const std::string phase = obj.value("phase", std::string());
                if (phase == "summary") {
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    m_ConversionOk = obj.value("ok", false);
                    m_Outputs.clear();
                    if (auto it = obj.find("outputs"); it != obj.end() && it->is_array()) {
                        for (const auto& o : *it)
                            m_Outputs.push_back({o.value("path", std::string()), o.value("kind", std::string())});
                    }
                    m_Scenes.clear();
                    if (auto it = obj.find("scenes"); it != obj.end() && it->is_array()) {
                        for (const auto& s : *it) {
                            UnrealImportSceneResult sr;
                            sr.Name = s.value("scene", std::string());
                            sr.Output = s.value("output", std::string());
                            sr.Entities = JsonInt(s, "entities");
                            sr.ResolvedMeshes = JsonInt(s, "resolvedMeshes");
                            sr.UnresolvedMeshes = JsonInt(s, "unresolvedMeshes");
                            sr.SeededMeshes = JsonInt(s, "seededMeshes");
                            sr.UnbakedProceduralEntities = JsonInt(s, "unbakedProceduralEntities");
                            if (auto dit = s.find("dropped"); dit != s.end() && dit->is_array()) {
                                for (const auto& d : *dit) {
                                    const std::string kind = d.value("kind", std::string());
                                    const std::string detail = d.value("detail", std::string());
                                    sr.Dropped.push_back(detail.empty() ? kind : (kind + ": " + detail));
                                }
                            }
                            m_Scenes.push_back(std::move(sr));
                        }
                    }
                    if (auto it = obj.find("materials"); it != obj.end() && it->is_object()) {
                        m_MatGenerated = JsonInt(*it, "generated");
                        m_ShaderGraphsGenerated = JsonInt(*it, "shaderGraphs");
                        m_TexCopied = JsonInt(*it, "texCopied");
                    }
                    if (auto it = obj.find("models"); it != obj.end() && it->is_object())
                        m_ModelsSeeded = JsonInt(*it, "seeded");
                    if (auto it = obj.find("procedural"); it != obj.end() && it->is_object()) {
                        m_ProceduralGraphsGenerated = JsonInt(*it, "graphs");
                        m_SplinesPreserved = JsonInt(*it, "splines");
                        m_TerrainsPreserved = JsonInt(*it, "terrains");
                    }
                    if (auto it = obj.find("characters"); it != obj.end() && it->is_object()) {
                        m_SkeletalMeshesConverted = JsonInt(*it, "skeletalMeshes");
                        m_AnimationsConverted = JsonInt(*it, "animations");
                        m_MorphTargetsPreserved = JsonInt(*it, "morphTargets");
                        m_GroomsConverted = JsonInt(*it, "grooms");
                        m_HumanoidDocumentsGenerated = JsonInt(*it, "humanoids");
                    }
                    if (auto it = obj.find("media"); it != obj.end() && it->is_object()) {
                        m_ParticleStacksGenerated = JsonInt(*it, "particleStacks");
                        m_TimelinesGenerated = JsonInt(*it, "timelines");
                        m_AudioClipsGenerated = JsonInt(*it, "audioClips");
                        m_MetaSoundsSynthesized = JsonInt(*it, "metaSounds");
                    }
                    m_Diagnostics.clear();
                    if (auto it = obj.find("diagnostics"); it != obj.end() && it->is_array()) {
                        for (const auto& d : *it) {
                            const std::string detail = d.value("detail", std::string());
                            if (!detail.empty()) m_Diagnostics.push_back(detail);
                        }
                    }
                    return;
                }

                {
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    m_ProgressPhase = phase;
                    m_ProgressDetail = obj.value("detail", std::string());
                    m_ProgressStep = JsonInt(obj, "step");
                    m_ProgressTotal = JsonInt(obj, "total", -1);
                }
                this->PostAction([this]() { ApplyProgressToUI(); });
            },
            m_CancelRequested);

        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_ConversionSpawned = res.Spawned;
            m_ConversionExit = res.ExitCode;
            m_StderrTail = res.StderrTail;
        }
        this->PostAction([this]() { OnConversionFinished(); });
    });
}

void UnrealImportModal::ApplyProgressToUI() {
    std::string phase, detail;
    long long step = 0, total = -1;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        phase = m_ProgressPhase;
        detail = m_ProgressDetail;
        step = m_ProgressStep;
        total = m_ProgressTotal;
    }
    if (total > 0) {
        const float pct = std::clamp(static_cast<float>(step) / static_cast<float>(total) * 100.0f, 0.0f, 100.0f);
        if (m_ProgressFill) m_ProgressFill->Style().Set(Style::Width, StyleLength::Percent(pct));
        if (m_PhaseLabel) {
            std::string text = phase;
            if (!detail.empty()) text += " · " + detail;
            text += "   " + std::to_string(step) + " / " + std::to_string(total);
            m_PhaseLabel->SetText(text);
        }
    }
}

void UnrealImportModal::OnConversionFinished() {
    bool spawned = false, ok = false;
    int exitCode = -1;
    std::string tail;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        spawned = m_ConversionSpawned;
        exitCode = m_ConversionExit;
        ok = m_ConversionOk;
        tail = m_StderrTail;
    }
    if (!spawned) {
        m_Busy.store(false);
        CleanupStage();
        ShowError("Could not start UnrealConverter on CoreCLR.\n\n" + tail);
        return;
    }
    if (exitCode != 0 || !ok) {
        m_Busy.store(false);
        CleanupStage();
        ShowError("Unreal conversion failed (exit code " + std::to_string(exitCode) + ").\n\n" + tail);
        return;
    }
    CollisionCheckAndMove();
}

std::filesystem::path UnrealImportModal::RemapStagePath(const std::string& absPath,
                                                        const std::filesystem::path& stageAssets,
                                                        const std::filesystem::path& dest) {
    const std::filesystem::path p = PathFromUtf8(absPath);
    std::filesystem::path rel = p.lexically_relative(stageAssets);
    if (rel.empty() || rel.begin() == rel.end() || *rel.begin() == "..")
        rel = p.filename();
    return dest / rel;
}

void UnrealImportModal::CollisionCheckAndMove() {
    const std::filesystem::path dest = DestinationDir();
    const std::filesystem::path stageAssets = m_StageAssetsDir;
    std::vector<UnrealImportOutput> outputs;
    std::vector<UnrealImportSceneResult> scenes;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        outputs = m_Outputs;
        scenes = m_Scenes;
    }

    if (m_PhaseLabel) m_PhaseLabel->SetText("Checking destination for existing files…");
    if (m_Worker.joinable()) m_Worker.join();
    m_Worker = std::thread([this, dest, stageAssets, outputs = std::move(outputs),
                            scenes = std::move(scenes)]() mutable {
        std::vector<std::filesystem::path> collisions;
        for (const auto& o : outputs) {
            if (o.Path.empty()) continue;
            std::filesystem::path finalPath = RemapStagePath(o.Path, stageAssets, dest);
            if (std::filesystem::exists(LongPathSafe(finalPath)))
                collisions.push_back(std::move(finalPath));
        }
        this->PostAction([this, dest, stageAssets, outputs = std::move(outputs),
                          scenes = std::move(scenes), collisions = std::move(collisions)]() mutable {
            OnCollisionScanDone(std::move(dest), std::move(stageAssets), std::move(outputs),
                                std::move(scenes), std::move(collisions));
        });
    });
}

void UnrealImportModal::OnCollisionScanDone(std::filesystem::path dest,
                                            std::filesystem::path stageAssets,
                                            std::vector<UnrealImportOutput> outputs,
                                            std::vector<UnrealImportSceneResult> scenes,
                                            std::vector<std::filesystem::path> collisions) {
    if (!collisions.empty()) {
        std::string msg = std::to_string(collisions.size()) +
                          " file(s) already exist at the destination and will be replaced:\n\n";
        const size_t shown = std::min<size_t>(collisions.size(), 12);
        for (size_t i = 0; i < shown; ++i)
            msg += "  " + PathToUtf8(collisions[i].filename()) + "\n";
        if (collisions.size() > shown)
            msg += "  … and " + std::to_string(collisions.size() - shown) + " more\n";

        const int choice = Platform::ShowNativeChoiceDialog(
            "Overwrite existing files?", msg, {"Overwrite", "Cancel"}, 1);
        if (choice != 0) {
            if (m_Worker.joinable()) m_Worker.join();
            m_Worker = std::thread([this]() {
                CleanupStage();
                this->PostAction([this]() {
                    m_Busy.store(false);
                    ShowSection(State::Config);
                });
            });
            return;
        }
    }

    if (m_PhaseLabel) m_PhaseLabel->SetText("Moving imported assets into the project…");
    if (m_Worker.joinable()) m_Worker.join();
    m_Worker = std::thread([this, dest = std::move(dest), stageAssets = std::move(stageAssets),
                            outputs = std::move(outputs), scenes = std::move(scenes)]() mutable {
        FinalizeMoveAndRegister(std::move(dest), std::move(stageAssets), std::move(outputs),
                                std::move(scenes));
    });
}

void UnrealImportModal::FinalizeMoveAndRegister(std::filesystem::path dest,
                                                std::filesystem::path stageAssets,
                                                std::vector<UnrealImportOutput> outputs,
                                                std::vector<UnrealImportSceneResult> scenes) {
    std::vector<std::filesystem::path> movedFiles;
    std::vector<std::filesystem::path> movedHumanoids;
    movedFiles.reserve(outputs.size());
    size_t unmovedOutputs = 0;

    for (const auto& o : outputs) {
        if (o.Path.empty()) continue;
        std::filesystem::path finalPath = RemapStagePath(o.Path, stageAssets, dest);
        std::error_code ec;
        std::filesystem::create_directories(LongPathSafe(finalPath.parent_path()), ec);
        std::filesystem::remove(LongPathSafe(finalPath), ec);
        ec.clear();
        std::filesystem::rename(LongPathSafe(o.Path), LongPathSafe(finalPath), ec);
        if (ec) {
            ec.clear();
            std::filesystem::copy_file(LongPathSafe(o.Path), LongPathSafe(finalPath),
                                       std::filesystem::copy_options::overwrite_existing, ec);
            if (!ec) {
                std::error_code rmEc;
                std::filesystem::remove(LongPathSafe(o.Path), rmEc);
            }
        }
        if (ec) {
            ++unmovedOutputs;
            Logger::Log::Warning("UnrealImport: could not move '{}' into the project ({})",
                                 o.Path, ec.message());
        } else {
            if (o.Kind == "humanoid" || LowerCaseExtension(finalPath) == ".humanoid")
                movedHumanoids.push_back(finalPath);
            movedFiles.push_back(std::move(finalPath));
        }
    }

    for (auto& s : scenes)
        if (!s.Output.empty()) s.RemappedOutput = RemapStagePath(s.Output, stageAssets, dest);
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_Scenes = scenes;
        m_MovedHumanoids = std::move(movedHumanoids);
    }

    CleanupStage();

    const bool doRegister =
        m_OnAssetsChanged && !movedFiles.empty() && !m_CancelRequested.load();
    this->PostAction([this, unmovedOutputs, doRegister]() {
        m_RegistrationPending = doRegister;
        ShowComplete(unmovedOutputs);
    });

    if (doRegister) {
        try {
            m_OnAssetsChanged(movedFiles);
        } catch (const std::exception& e) {
            Logger::Log::Warning("[UnrealImport] asset registration failed: {}", e.what());
        } catch (...) {
            Logger::Log::Warning("[UnrealImport] asset registration failed (unknown exception)");
        }
    }

    this->PostAction([this]() {
        m_RegistrationPending = false;
        m_Busy.store(false);
        if (m_State == State::Complete)
            RefreshOpenSceneRow();
    });
}

void UnrealImportModal::ShowComplete(size_t unmovedOutputs) {
    std::vector<UnrealImportSceneResult> scenes;
    long long matGen = 0, sgGen = 0, procGen = 0, splines = 0, terrains = 0, texCopied = 0, modelsSeeded = 0;
    long long skelCount = 0, animCount = 0, morphCount = 0, groomCount = 0, humanoidCount = 0;
    long long pstackCount = 0, timelineCount = 0, audioCount = 0, metaSoundCount = 0;
    std::vector<std::string> diagnostics;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        scenes = m_Scenes;
        matGen = m_MatGenerated;
        sgGen = m_ShaderGraphsGenerated;
        procGen = m_ProceduralGraphsGenerated;
        splines = m_SplinesPreserved;
        terrains = m_TerrainsPreserved;
        texCopied = m_TexCopied;
        modelsSeeded = m_ModelsSeeded;
        skelCount = m_SkeletalMeshesConverted;
        animCount = m_AnimationsConverted;
        morphCount = m_MorphTargetsPreserved;
        groomCount = m_GroomsConverted;
        humanoidCount = m_HumanoidDocumentsGenerated;
        pstackCount = m_ParticleStacksGenerated;
        timelineCount = m_TimelinesGenerated;
        audioCount = m_AudioClipsGenerated;
        metaSoundCount = m_MetaSoundsSynthesized;
        diagnostics = m_Diagnostics;
    }

    long long entities = 0, unresolved = 0;
    std::set<std::string> dropped;
    for (const auto& s : scenes) {
        entities += s.Entities;
        unresolved += s.UnresolvedMeshes;
        for (const auto& d : s.Dropped) dropped.insert(d);
    }

    std::string text = "Unreal import complete — " + std::to_string(scenes.size()) + " scene(s) · " +
                       std::to_string(entities) + " entities · " + std::to_string(matGen) + " materials";
    if (modelsSeeded > 0 || texCopied > 0) {
        text += "\nModels: " + std::to_string(modelsSeeded) + " .glb · Textures: " +
                std::to_string(texCopied) + " staged";
    }
    if (skelCount > 0 || animCount > 0 || morphCount > 0 || groomCount > 0 || humanoidCount > 0) {
        text += "\nCharacters & hair: " + std::to_string(skelCount) + " skeletal · " +
                std::to_string(animCount) + " clip(s) · " +
                std::to_string(morphCount) + " morph target(s) · " +
                std::to_string(groomCount) + " groom(s) · " +
                std::to_string(humanoidCount) + " Humanoid doc(s)";
    }
    if (pstackCount > 0 || timelineCount > 0 || audioCount > 0 || metaSoundCount > 0) {
        text += "\nVFX, Sequencer & Audio: " + std::to_string(pstackCount) + " ParticleStack(s) · " +
                std::to_string(timelineCount) + " Timeline(s) · " +
                std::to_string(audioCount) + " Audio clip(s) (" +
                std::to_string(metaSoundCount) + " MetaSound synth)";
    }
    if (!diagnostics.empty()) {
        text += "\nDiagnostics (" + std::to_string(diagnostics.size()) + "): " + diagnostics.front();
        if (diagnostics.size() > 1)
            text += " (+" + std::to_string(diagnostics.size() - 1) + " more)";
    }
    if (sgGen > 0 || procGen > 0 || splines > 0 || terrains > 0) {
        text += "\nUnbaked procedural assets: " + std::to_string(sgGen) + " ShaderGraph(s) · " +
                std::to_string(procGen) + " procedural_geometry .graph(s) · " +
                std::to_string(splines) + " Spline(s) · " +
                std::to_string(terrains) + " Terrain(s)";
    }
    if (unresolved > 0)
        text += "\n" + std::to_string(unresolved) + " mesh reference(s) did not resolve.";
    if (unmovedOutputs > 0)
        text += "\n" + std::to_string(unmovedOutputs) + " output file(s) could not be moved into Assets.";
    if (!dropped.empty()) {
        text += "\nSkipped unsupported items: ";
        int n = 0;
        for (const auto& d : dropped) {
            if (n++) text += ", ";
            if (n > 6) { text += "…"; break; }
            text += d;
        }
    }
    if (m_SummaryLabel) m_SummaryLabel->SetText(text);

    RefreshOpenSceneRow();
    ShowSection(State::Complete);
}

void UnrealImportModal::RefreshOpenSceneRow() {
    if (!m_OpenSceneRow) return;
    m_OpenSceneRow->RemoveAllChildren();

    if (m_RegistrationPending) {
        auto note = std::make_unique<Label>();
        note->SetText("Registering imported assets with the project…");
        StyleLabel(note.get(), kColMuted, 12.5f);
        m_OpenSceneRow->AddChild(std::move(note));
        return;
    }

    std::vector<UnrealImportSceneResult> scenes;
    std::vector<std::filesystem::path> humanoids;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        scenes = m_Scenes;
        humanoids = m_MovedHumanoids;
    }
    for (const auto& s : scenes) {
        if (s.RemappedOutput.empty()) continue;
        auto btn = std::make_unique<Button>();
        btn->SetText("Open " + (s.Name.empty() ? std::string("Scene") : s.Name));
        btn->AddClass("secondary");
        const std::filesystem::path scenePath = s.RemappedOutput;
        btn->RegisterEventHandler(kEventButtonClick, [this, scenePath](UIEvent&) {
            if (m_OnOpenScene) m_OnOpenScene(scenePath);
            Hide();
        });
        m_OpenSceneRow->AddChild(std::move(btn));
    }
    for (const auto& h : humanoids) {
        if (h.empty()) continue;
        auto btn = std::make_unique<Button>();
        btn->SetText("Open " + PathToUtf8(h.stem()) + " in Humanoid");
        btn->AddClass("secondary");
        btn->RegisterEventHandler(kEventButtonClick, [this, h](UIEvent&) {
            if (m_OnOpenHumanoid) m_OnOpenHumanoid(h);
            Hide();
        });
        m_OpenSceneRow->AddChild(std::move(btn));
    }
}

void UnrealImportModal::ShowError(const std::string& message) {
    if (m_ErrorLabel) m_ErrorLabel->SetText(message);
    ShowSection(State::Error);
}

void UnrealImportModal::CleanupStage() {
    if (m_StageDir.empty()) return;
    std::error_code ec;
    std::filesystem::remove_all(LongPathSafe(m_StageDir), ec);
    m_StageDir.clear();
    m_StageAssetsDir.clear();
}

} // namespace GameEngine
