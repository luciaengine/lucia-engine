#include "LocalizationPanel.h"
#include "LocalizationKeyListProvider.h"
#include "Localization/MessageCheck.h"
#include "Panels/ConfirmActionModal.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ListView.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/SearchFieldWithFilter.h"
#include "UI/Controls/TextArea.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/WeightedPane.h"
#include "UI/InspectorSection.h"
#include "UI/PanelSearchBar.h"
#include "UI/ResolvedStyle.h"
#include "UI/UIManager.h"
#include "Rendering/Text/FontAtlas.h"
#include "Core/Engine.h"
#include "FileSystem/FileSystem.h"
#include "Logger/Logger.h"
#include "Platform/Shell.h"
#include "Platform/WebFileDownload.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <utility>

namespace GameEngine::Editor
{
namespace
{
constexpr const char* kAddLanguageValue = "+add";
constexpr const char* kNoCatalogValue = "";
constexpr const char* kNoReferenceValue = "";
constexpr const char* kHidden = "hidden";
constexpr const char* kInvalidField = "value-box-invalid";

void SetShown(UIElement* element, bool shown)
{
    if (!element) return;
    if (shown) element->RemoveClass(kHidden);
    else element->AddClass(kHidden);
}

void ShowFieldProblem(UIElement* field, Label* messageLabel, const std::string& message)
{
    if (!messageLabel || !field) return;
    messageLabel->SetText(message);
    SetShown(messageLabel, !message.empty());
    if (message.empty()) field->RemoveClass(kInvalidField);
    else field->AddClass(kInvalidField);
}

std::pair<std::string, std::string> SplitKey(const std::string& key)
{
    const auto split = key.rfind('.');
    const auto cut = split == std::string::npos ? 0 : split + 1;
    return {key.substr(0, cut), key.substr(cut)};
}

void BindKeyRow(UIElement* row, ListId, int index, IListDataProvider* provider)
{
    const auto* keys = static_cast<const LocalizationKeyListProvider*>(provider);
    if (!row || !keys || index < 0 || index >= keys->GetItemCount() || row->GetChildren().size() < 5)
        return;
    const auto& entry = keys->Rows()[static_cast<size_t>(index)];
    const auto& children = row->GetChildren();
    const auto [prefixText, lastText] = SplitKey(entry.Key);
    if (auto* prefix = dynamic_cast<Label*>(children[0].get())) prefix->SetText(prefixText);
    if (auto* last = dynamic_cast<Label*>(children[1].get())) last->SetText(lastText);
    row->SetTooltip(entry.Key);
    if (entry.Current) row->AddCustomState("current");
    else row->RemoveCustomState("current");
    SetShown(children[3].get(), entry.Id == keys->GetDirtyId());
    SetShown(children[4].get(), entry.Missing);
    for (int part = 0; part < 2; ++part)
    {
        if (entry.Pinned) children[part]->AddClass("localization-key-text-pinned");
        else children[part]->RemoveClass("localization-key-text-pinned");
    }
}

std::string DescribeProblem(const std::string& field, const Localization::MessageProblem& problem)
{
    std::string text = field;
    if (problem.Character > 0) text += ", character " + std::to_string(problem.Character);
    return text + ": " + problem.Problem + ". " + problem.Fix;
}

std::string JoinArguments(const std::vector<std::string>& names)
{
    std::string text;
    for (const auto& name : names) text += (text.empty() ? "{" : ", {") + name + "}";
    return text.empty() ? "none" : text;
}

std::string TranslationProblem(const std::string& translation, const std::string& source,
                               const std::string& sourceLocale, const std::string& locale)
{
    const std::string field = "Translation (" + locale + ")";
    if (const auto problem = Localization::CheckMessage(translation, locale))
        return DescribeProblem(field, *problem);
    const auto wanted = Localization::MessageArgumentNames(source);
    const auto used = Localization::MessageArgumentNames(translation);
    if (wanted == used) return {};
    std::vector<std::string> extra;
    std::vector<std::string> missing;
    std::set_difference(used.begin(), used.end(), wanted.begin(), wanted.end(), std::back_inserter(extra));
    std::set_difference(wanted.begin(), wanted.end(), used.begin(), used.end(), std::back_inserter(missing));
    const std::string sourceName = Localization::LanguageDisplayName(sourceLocale);
    const std::string problem = !extra.empty()
        ? "uses " + JoinArguments(extra) + ", which the " + sourceName + " source does not have"
        : "leaves out " + JoinArguments(missing) + " from the " + sourceName + " source";
    return field + ": " + problem + ". Use the " + sourceName + " source's arguments: " + JoinArguments(wanted) + ".";
}

bool ParseArguments(const std::string& text, Localization::MessageArguments& arguments, std::string& problem)
{
    const auto json = nlohmann::json::parse(text.empty() ? "{}" : text, nullptr, false);
    if (json.is_discarded() || !json.is_object())
    {
        problem = "Arguments must be a JSON object, e.g. {\"count\": 3}.";
        return false;
    }
    for (const auto& [key, value] : json.items())
    {
        if (value.is_string()) arguments[key] = value.get<std::string>();
        else if (value.is_number_integer()) arguments[key] = value.get<int64_t>();
        else if (value.is_number()) arguments[key] = value.get<double>();
        else
        {
            problem = "Argument \"" + key + "\" must be text or a number, e.g. {\"" + key + "\": 3}.";
            return false;
        }
    }
    return true;
}

float CaptionTop(const UIElement* field)
{
    for (const UIElement* node = field; node->GetParent(); node = node->GetParent())
    {
        const auto& siblings = node->GetParent()->GetChildren();
        const auto self = std::find_if(siblings.begin(), siblings.end(),
                                       [node](const auto& sibling) { return sibling.get() == node; });
        for (auto before = self; before != siblings.begin();)
        {
            --before;
            if ((*before)->GetLayoutHeight() > 0.0f) return (*before)->GetLayoutY();
        }
    }
    return field->GetLayoutY();
}

std::string EntryText(const Localization::TranslationEntry& entry, const std::string& locale)
{
    const auto found = entry.Translations.find(locale);
    return found == entry.Translations.end() ? std::string{} : found->second;
}

std::string SampleArguments(const std::string& source)
{
    const auto names = Localization::MessageArgumentNames(source);
    if (names.empty()) return {};
    nlohmann::json json = nlohmann::json::object();
    for (const auto& name : names) json[name] = 2;
    return json.dump();
}

size_t CharacterCount(const std::string& text)
{
    return static_cast<size_t>(std::count_if(text.begin(), text.end(), [](char byte)
    { return (static_cast<unsigned char>(byte) & 0xC0u) != 0x80u; }));
}

std::string JoinNames(const std::vector<std::string>& names)
{
    std::string text;
    for (const auto& name : names) text += (text.empty() ? "" : ", ") + name;
    return text;
}

std::string LanguageLabel(const std::string& locale)
{
    return Localization::LanguageDisplayName(locale) + " (" + locale + ")";
}

std::string LowerAscii(std::string_view text)
{
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}
} // namespace

LocalizationPanel::LocalizationPanel() : AssetBoundDockPanel("Localization", std::string(kAssetSourceAlias),
    kLayoutAssetPath, kStyleAssetPath) {}

LocalizationPanel::~LocalizationPanel() = default;

void LocalizationPanel::OnLayoutBound()
{
    auto* scroll = dynamic_cast<ScrollView*>(FindById("EntryScroll"_sid));
    auto* content = FindById("EntryContent"_sid);
    if (!scroll || !content)
    { Logger::Log::Error("Localization layout requires the EntryScroll scroll view and its EntryContent."); return; }
    scroll->AddContent(scroll->TakeChild(content));
    m_CatalogName = dynamic_cast<Label*>(FindById("CatalogName"_sid));
    m_KeysEmpty = dynamic_cast<Label*>(FindById("KeysEmpty"_sid));
    m_EntryTitlePrefix = dynamic_cast<Label*>(FindById("EntryTitlePrefix"_sid));
    m_EntryTitleLast = dynamic_cast<Label*>(FindById("EntryTitleLast"_sid));
    m_KeyFixed = dynamic_cast<Label*>(FindById("KeyFixed"_sid));
    m_KeyLabel = dynamic_cast<Label*>(FindById("KeyLabel"_sid));
    m_SourceLabel = dynamic_cast<Label*>(FindById("SourceLabel"_sid));
    m_TranslationLabel = dynamic_cast<Label*>(FindById("TranslationLabel"_sid));
    m_KeyError = dynamic_cast<Label*>(FindById("KeyError"_sid));
    m_RenameKeyError = dynamic_cast<Label*>(FindById("RenameKeyError"_sid));
    m_SourceError = dynamic_cast<Label*>(FindById("SourceError"_sid));
    m_TranslationError = dynamic_cast<Label*>(FindById("TranslationError"_sid));
    m_ArgumentsError = dynamic_cast<Label*>(FindById("ArgumentsError"_sid));
    m_NewLocaleError = dynamic_cast<Label*>(FindById("NewLocaleError"_sid));
    m_Preview = dynamic_cast<Label*>(FindById("Preview"_sid));
    m_Status = dynamic_cast<Label*>(FindById("Status"_sid));
    m_ReferenceText = dynamic_cast<Label*>(FindById("ReferenceText"_sid));
    m_UsageNote = dynamic_cast<Label*>(FindById("UsageNote"_sid));
    m_Key = dynamic_cast<TextField*>(FindById("TranslationKey"_sid));
    m_RenameKeyInput = dynamic_cast<TextField*>(FindById("RenameKeyInput"_sid));
    m_Language = dynamic_cast<TextField*>(FindById("NewLocale"_sid));
    m_Arguments = dynamic_cast<TextField*>(FindById("Arguments"_sid));
    m_Source = dynamic_cast<TextArea*>(FindById("Source"_sid));
    m_Translation = dynamic_cast<TextArea*>(FindById("Translation"_sid));
    m_Context = dynamic_cast<TextArea*>(FindById("Context"_sid));
    m_Notes = dynamic_cast<TextArea*>(FindById("Notes"_sid));
    m_Catalogs = dynamic_cast<Dropdown*>(FindById("Catalogs"_sid));
    m_Locales = dynamic_cast<Dropdown*>(FindById("Locales"_sid));
    m_ExchangeFormatDropdown = dynamic_cast<Dropdown*>(FindById("ExchangeFormat"_sid));
    m_ReferenceLocaleDropdown = dynamic_cast<Dropdown*>(FindById("ReferenceLocale"_sid));
    m_Keys = dynamic_cast<ListView*>(FindById("Keys"_sid));
    m_MissingOnly = dynamic_cast<Checkbox*>(FindById("MissingOnly"_sid));
    m_Pseudo = dynamic_cast<Checkbox*>(FindById("Pseudo"_sid));
    m_LivePreview = dynamic_cast<Checkbox*>(FindById("LivePreview"_sid));
    m_Reload = dynamic_cast<Button*>(FindById("Reload"_sid));
    m_UndoButton = dynamic_cast<Button*>(FindById("Undo"_sid));
    m_RedoButton = dynamic_cast<Button*>(FindById("Redo"_sid));
    m_ScanButton = dynamic_cast<Button*>(FindById("Scan"_sid));
    m_AddMissingButton = dynamic_cast<Button*>(FindById("AddMissing"_sid));
    m_RenameKeyButton = dynamic_cast<Button*>(FindById("RenameKey"_sid));
    m_DeleteKeyButton = dynamic_cast<Button*>(FindById("DeleteKey"_sid));
    m_Apply = dynamic_cast<Button*>(FindById("Apply"_sid));
    m_DiscardButton = dynamic_cast<Button*>(FindById("Discard"_sid));
    m_RenameKeyRow = FindById("RenameKeyRow"_sid);
    m_ReferenceGroup = FindById("ReferenceGroup"_sid);
    m_TranslationGroup = FindById("TranslationGroup"_sid);
    m_DraftBadge = dynamic_cast<Label*>(FindById("DraftBadge"_sid));
    m_PreviewNote = dynamic_cast<Label*>(FindById("PreviewNote"_sid));
    m_SourceNotes = dynamic_cast<Label*>(FindById("SourceNotes"_sid));
    m_TranslationCount = dynamic_cast<Label*>(FindById("TranslationCount"_sid));
    m_Body = FindById("LocalizationBody"_sid);
    m_Splitter = FindById("LocalizationSplitter"_sid);
    m_KeysPane = dynamic_cast<WeightedPane*>(FindById("KeysPane"_sid));
    m_EntryPane = dynamic_cast<WeightedPane*>(FindById("EntryPane"_sid));
    m_CollapsibleButtons.clear();
    for (const char* id : {"Discard", "Apply", "Import", "Export", "RenameKey", "DeleteKey", "Scan"})
        if (auto* btn = dynamic_cast<Button*>(FindById(HashStringId(id))))
            m_CollapsibleButtons.push_back(btn);
    for (const char* id : {"Open", "Save", "Reload", "Undo", "Redo", "Import", "Export", "Scan", "AddMissing",
                           "AddLocale", "CancelLocale", "NewKey", "RenameKey", "ConfirmRename", "CancelRename",
                           "DeleteKey", "Discard", "Apply"})
        if (auto* el = FindById(HashStringId(id)))
            el->RequestSubtreeStyleAssetPath("Editor/UI/controls/LocalizationButton.css", kAssetSourceAlias);
    m_AddLanguageRow = FindById("AddLanguageRow"_sid);
    BindKeyList();
    BindSearch();
    BindNotesSection();
    FindById("Open"_sid)->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Open(); });
    FindById("Save"_sid)->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Save(); });
    if (m_Reload) m_Reload->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { ReloadCatalog(); });
    if (m_UndoButton) m_UndoButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Undo(); });
    if (m_RedoButton) m_RedoButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Redo(); });
    if (m_ScanButton) m_ScanButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { ScanProjectReferences(); });
    if (m_AddMissingButton) m_AddMissingButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { AddMissingScannedKeys(); });
    FindById("Import"_sid)->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Exchange(true); });
    FindById("Export"_sid)->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Exchange(false); });
    FindById("AddLocale"_sid)->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { AddLanguage(); });
    FindById("CancelLocale"_sid)->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { HideAddLanguage(); });
    FindById("NewKey"_sid)->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { NewKey(); });
    if (m_RenameKeyButton) m_RenameKeyButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { ShowRenameKey(); });
    if (auto* el = FindById("ConfirmRename"_sid)) el->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { ConfirmRenameKey(); });
    if (auto* el = FindById("CancelRename"_sid)) el->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { HideRenameKey(); });
    if (m_DeleteKeyButton) m_DeleteKeyButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { RequestDeleteKey(); });
    m_Apply->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { ApplyEntry(); });
    m_DiscardButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Discard(); });
    if (m_Catalogs) m_Catalogs->SetOnValueChanged([this](const std::string& value) { OnCatalogChosen(value); });
    if (m_ExchangeFormatDropdown)
    {
        m_ExchangeFormatDropdown->SetOptions({{"po", "PO", {}, {}}, {"csv", "CSV", {}, {}}, {"xliff", "XLIFF", {}, {}}}, 0);
        m_ExchangeFormatDropdown->SetOnValueChanged([this](const std::string& value) { m_ExchangeFormat = value; });
    }
    if (m_ReferenceLocaleDropdown)
        m_ReferenceLocaleDropdown->SetOnValueChanged([this](const std::string& value) { OnReferenceLocaleChosen(value); });
    m_Locales->SetOnValueChanged([this](const std::string& value) { OnLocaleChosen(value); });
    m_MissingOnly->SetOnValueChanged([this](bool) { RefreshKeys(); });
    m_Pseudo->SetOnValueChanged([this](bool) { Preview(); });
    if (m_LivePreview) m_LivePreview->SetOnValueChanged([this](bool enabled) { if (enabled) PushLivePreview(); });
    m_Arguments->SetOnValueChanging([this](const std::string&) { Preview(); });
    m_Arguments->SetOnValueChanged([this](const std::string&) { Preview(); });
    const auto edited = [this](const std::string&) { OnDraftEdited(); };
    for (BaseField* field : std::initializer_list<BaseField*>{m_Key, m_Source, m_Translation, m_Context, m_Notes})
    {
        field->SetOnValueChanging(edited);
        field->SetOnValueChanged(edited);
        field->RegisterEventHandler(kEventFocusIn, [this, field](UIEvent&) { m_LastFocusedField = field; RevealInEntry(field); });
    }
    m_Arguments->RegisterEventHandler(kEventFocusIn, [this](UIEvent&) { RevealInEntry(m_Arguments); });
    RefreshCatalogList();
    RefreshLocales();
    RefreshHistoryButtons();
    ShowCatalogName();
    ShowEntry({});
    RefreshKeys();
    ShowState();
}

void LocalizationPanel::OnPostLayout()
{
    AssetBoundDockPanel::OnPostLayout();
    const float width = GetLayoutWidth();
    if (!m_Body || width <= 0.0f) return;
    ShowCompact(width < kCompactBelowWidth);
    if (const float stackBelow = StackBelowWidth(); stackBelow > 0.0f) ShowStacked(width < stackBelow);
}

float LocalizationPanel::StackBelowWidth() const
{
    UIManager* manager = GetOwnerManager();
    const ResolvedStyle* keys = manager ? manager->TryGetResolvedStyleFor(m_KeysPane) : nullptr;
    const ResolvedStyle* entry = manager ? manager->TryGetResolvedStyleFor(m_EntryPane) : nullptr;
    if (!keys || !entry || keys->Layout.MinWidth.Unit != StyleLength::UnitType::Px ||
        entry->Layout.MinWidth.Unit != StyleLength::UnitType::Px)
        return 0.0f;
    const float splitter = std::min(m_Splitter->GetLayoutWidth(), m_Splitter->GetLayoutHeight());
    return keys->Layout.MinWidth.Value + splitter + entry->Layout.MinWidth.Value;
}

void LocalizationPanel::ShowStacked(bool stacked)
{
    if (stacked == m_Stacked) return;
    m_Stacked = stacked;
    PostSafeAction([this] { RevealInEntry(m_LastFocusedField); });
    if (stacked)
    {
        m_KeysWeight = m_KeysPane->GetFlexWeight();
        m_EntryWeight = m_EntryPane->GetFlexWeight();
        m_KeysPane->SetFlexWeight(1.0f);
        m_EntryPane->SetFlexWeight(0.0f);
        m_Body->AddClass("localization-body-stacked");
        m_KeysPane->AddClass("localization-keys-stacked");
        m_EntryPane->AddClass("localization-entry-pane-stacked");
        m_Splitter->RemoveClass("row");
        m_Splitter->AddClass("col");
    }
    else
    {
        m_KeysPane->SetFlexWeight(m_KeysWeight);
        m_EntryPane->SetFlexWeight(m_EntryWeight);
        m_Body->RemoveClass("localization-body-stacked");
        m_KeysPane->RemoveClass("localization-keys-stacked");
        m_EntryPane->RemoveClass("localization-entry-pane-stacked");
        m_Splitter->RemoveClass("col");
        m_Splitter->AddClass("row");
    }
}

void LocalizationPanel::ShowCompact(bool compact)
{
    if (compact == m_Compact) return;
    m_Compact = compact;
    for (Button* button : m_CollapsibleButtons)
    {
        button->SetTooltip(compact ? button->GetText() : std::string{});
        if (compact) button->AddClass("localization-icon-compact");
        else button->RemoveClass("localization-icon-compact");
        for (const auto& child : button->GetChildren())
            if (child->HasClass("button-text"))
            {
                if (compact) child->AddClass("localization-button-label-hidden");
                else child->RemoveClass("localization-button-label-hidden");
            }
    }
}

void LocalizationPanel::RevealInEntry(UIElement* field)
{
    auto* scroll = dynamic_cast<ScrollView*>(FindById("EntryScroll"_sid));
    if (!scroll || !field) return;
    constexpr float kGapOverCaption = 2.0f;
    constexpr float kMessageMargin = 24.0f;
    const float viewTop = scroll->GetLayoutY();
    const float viewBottom = viewTop + scroll->GetViewportHeight();
    const float top = CaptionTop(field) - kGapOverCaption;
    const float bottom = field->GetLayoutY() + field->GetLayoutHeight() + kMessageMargin;
    if (top < viewTop || bottom > viewBottom) scroll->ScrollBy(0.0f, top - viewTop);
}

void LocalizationPanel::BindNotesSection()
{
    UIElement* host = FindById("NotesHost"_sid);
    UIElement* content = FindById("NotesContent"_sid);
    auto section = std::make_unique<InspectorSection>("Context and translator notes");
    section->SetShowEnabledToggle(false);
    section->SetCollapsed(true);
    section->GetContentRoot()->AddChild(content->GetParent()->TakeChild(content));
    host->AddChild(std::move(section));
}

std::unique_ptr<UIElement> LocalizationPanel::MakeKeyRow(ListId, IListDataProvider*)
{
    auto row = std::make_unique<UIElement>();
    auto* manager = GetOwnerManager();
    if (!manager || !manager->InstantiateLayoutChildrenFromAssetPath(
            row.get(), "localization:Editor/UI/panels/LocalizationKeyRow.uxml"))
        return {};
    return row;
}

void LocalizationPanel::BindKeyList()
{
    m_KeyProvider = std::make_unique<LocalizationKeyListProvider>();
    m_Keys->SetDataProvider(m_KeyProvider.get());
    m_Keys->SetFocusable(true);
    m_Keys->SetItemFactory([this](ListId id, IListDataProvider* provider) { return MakeKeyRow(id, provider); });
    m_Keys->SetItemBinder(&BindKeyRow);
    m_Keys->SetOnSelectionChanged([this](ListId id) { OnKeySelected(id); });
}

void LocalizationPanel::BindSearch()
{
    const auto refilter = [this](const std::string&) { RefreshKeys(); };
    const std::vector<Dropdown::Option> filterOptions = {
        {"all", "All text", {}, {}},
        {"keys", "Keys only", {}, {}},
        {"missing", "Missing translations", {}, {}},
        {"issues", "ICU / plural / arg issues", {}, {}},
        {"missing-glyphs", "Missing font glyphs", {}, {}},
        {"unused", "Unused in project", {}, {}},
    };
    PanelSearchBarBuilt search = BuildPanelSearchBar(
        "LocalizationSearch", refilter, refilter, filterOptions,
        [this](const std::string& mode) {
            m_SearchFilterMode = mode.empty() ? "all" : mode;
            RefreshKeys();
        });
    search.RootPtr->SetPlaceholder("Filter keys or text");
    search.RootPtr->AddClass("localization-search");
    search.RootPtr->RequestSubtreeStyleAssetPath("Editor/UI/controls/LocalizationSearchBar.css", kAssetSourceAlias);
    m_Search = search.FieldPtr;
    FindById("SearchHost"_sid)->AddChild(std::move(search.Root));
}

Localization::TranslationEntry LocalizationPanel::DraftEntry() const
{
    Localization::TranslationEntry entry;
    if (!IsNewEntry())
        if (const auto found = m_Document.Entries().find(HashStringId(m_EditKey)); found != m_Document.Entries().end())
            entry = found->second;
    entry.Key = IsNewEntry() ? m_Key->GetValue() : m_EditKey;
    entry.Context = m_Context->GetValue();
    entry.Notes = m_Notes->GetValue();
    entry.Translations[SourceLocale()] = m_Source->GetValue();
    if (m_EditLocale != SourceLocale())
    {
        if (m_Translation->GetValue().empty()) entry.Translations.erase(m_EditLocale);
        else entry.Translations[m_EditLocale] = m_Translation->GetValue();
    }
    return entry;
}

bool LocalizationPanel::DraftChanged() const
{
    if (IsNewEntry())
        return !m_Key->GetValue().empty() || !m_Source->GetValue().empty() || !m_Translation->GetValue().empty() ||
               !m_Context->GetValue().empty() || !m_Notes->GetValue().empty();
    const auto found = m_Document.Entries().find(HashStringId(m_EditKey));
    if (found == m_Document.Entries().end()) return false;
    const auto& entry = found->second;
    return entry.Context != m_Context->GetValue() || entry.Notes != m_Notes->GetValue() ||
        EntryText(entry, SourceLocale()) != m_Source->GetValue() ||
        (m_EditLocale != SourceLocale() && EntryText(entry, m_EditLocale) != m_Translation->GetValue());
}

LocalizationPanel::DraftProblems LocalizationPanel::FindDraftProblems() const
{
    DraftProblems problems;
    if (!DraftChanged()) return problems;
    const auto& key = m_Key->GetValue();
    if (IsNewEntry() && key.empty())
        problems.Key = "Enter a key, e.g. menu.play.";
    else if (IsNewEntry() && m_Document.Entries().contains(HashStringId(key)))
        problems.Key = "\"" + key + "\" already exists. Select it in the list to edit it.";
    const auto& source = m_Source->GetValue();
    const std::string sourceName = Localization::LanguageDisplayName(SourceLocale());
    if (source.empty())
        problems.Source = sourceName + " source: enter the text the game shows in " + sourceName + ".";
    else if (const auto problem = Localization::CheckMessage(source, SourceLocale()))
        problems.Source = DescribeProblem(sourceName + " source", *problem);
    if (m_EditLocale != SourceLocale() && !m_Translation->GetValue().empty() && problems.Source.empty())
        problems.Translation = TranslationProblem(m_Translation->GetValue(), source, SourceLocale(), m_EditLocale);
    return problems;
}

void LocalizationPanel::ShowDraftState()
{
    const bool changed = DraftChanged();
    const auto problems = FindDraftProblems();
    ShowFieldProblem(m_Key, m_KeyError, problems.Key);
    ShowFieldProblem(m_Source, m_SourceError, problems.Source);
    ShowFieldProblem(m_Translation, m_TranslationError, problems.Translation);
    m_Apply->SetEnabled(changed && !problems.Any());
    m_DiscardButton->SetEnabled(changed);
    SetShown(m_Key, IsNewEntry());
    SetShown(m_KeyFixed, !IsNewEntry());
    SetShown(m_RenameKeyButton, !IsNewEntry());
    SetShown(m_DeleteKeyButton, !IsNewEntry());
    if (IsNewEntry()) HideRenameKey();
    m_KeyFixed->SetText(m_EditKey);
    m_KeyLabel->SetText(IsNewEntry() ? "Key" : "Key (fixed once the entry exists)");
    if (m_SourceLabel)
        m_SourceLabel->SetText(Localization::LanguageDisplayName(SourceLocale()) + " source (ICU MessageFormat)");
    const auto [prefix, last] = IsNewEntry() ? std::pair<std::string, std::string>{{}, "New key"} : SplitKey(m_EditKey);
    m_EntryTitlePrefix->SetText(prefix);
    m_EntryTitleLast->SetText(last);
    SetShown(m_DraftBadge, changed);
    m_KeyProvider->SetDirtyId(changed && !IsNewEntry() ? HashStringId(m_EditKey) : 0);
    std::string notes;
    if (!m_Context->GetValue().empty()) notes = "Context: " + m_Context->GetValue();
    if (!m_Notes->GetValue().empty()) notes += (notes.empty() ? "" : "\n") + std::string("Notes: ") + m_Notes->GetValue();
    m_SourceNotes->SetText(notes);
    SetShown(m_SourceNotes, m_EditLocale != SourceLocale() && !notes.empty());
    m_TranslationCount->SetText(std::to_string(CharacterCount(m_Translation->GetValue())) + " characters; " +
                                Localization::LanguageDisplayName(SourceLocale()) + " source " +
                                std::to_string(CharacterCount(m_Source->GetValue())));
    UpdateReferenceAndUsage();
}

void LocalizationPanel::UpdateReferenceAndUsage()
{
    const bool showRef = !m_ReferenceLocale.empty() && m_ReferenceLocale != m_EditLocale &&
                         m_ReferenceLocale != SourceLocale() && !IsNewEntry();
    SetShown(m_ReferenceGroup, showRef);
    if (showRef && m_ReferenceText)
    {
        std::string text;
        if (const auto found = m_Document.Entries().find(HashStringId(m_EditKey)); found != m_Document.Entries().end())
            text = EntryText(found->second, m_ReferenceLocale);
        m_ReferenceText->SetText(text.empty() ? "(" + m_ReferenceLocale + " empty)" : m_ReferenceLocale + ": " + text);
    }
    if (!m_UsageNote) return;
    if (!m_HasScan || IsNewEntry())
    {
        SetShown(m_UsageNote, false);
        return;
    }
    const auto it = m_LastScan.Usages.find(m_EditKey);
    if (it == m_LastScan.Usages.end() || it->second.empty())
    {
        m_UsageNote->SetText("Unused in scanned project files.");
    }
    else
    {
        std::string summary = "Used in " + std::to_string(it->second.size()) +
                              (it->second.size() == 1 ? " place: " : " places: ");
        const size_t shown = std::min<size_t>(it->second.size(), 3);
        for (size_t i = 0; i < shown; ++i)
        {
            if (i > 0) summary += ", ";
            summary += it->second[i].RelativePath + ":" + std::to_string(it->second[i].Line);
        }
        if (it->second.size() > shown) summary += " (+" + std::to_string(it->second.size() - shown) + " more)";
        m_UsageNote->SetText(summary);
    }
    SetShown(m_UsageNote, true);
}

void LocalizationPanel::OnDraftEdited()
{
    ShowDraftState();
    Preview();
    ShowState();
}

bool LocalizationPanel::ResolveDraft(const std::string& action)
{
    if (!DraftChanged()) return true;
    if (const auto problems = FindDraftProblems(); problems.Any())
    {
        const std::string name = IsNewEntry() ? (m_Key->GetValue().empty() ? std::string("the new key") : m_Key->GetValue()) : m_EditKey;
        ShowRefusal("Fix or discard the draft for " + name + " before " + action + ".");
        UIElement* field = !problems.Key.empty() ? static_cast<UIElement*>(m_Key)
                         : !problems.Source.empty() ? static_cast<UIElement*>(m_Source)
                                                    : static_cast<UIElement*>(m_Translation);
        RevealInEntry(field);
        if (auto* manager = GetOwnerManager()) manager->FocusElement(field);
        return false;
    }
    ApplyEntry();
    return true;
}

void LocalizationPanel::PushUndoSnapshot()
{
    if (m_UndoStack.size() >= kMaxHistoryDepth)
        m_UndoStack.erase(m_UndoStack.begin());
    m_UndoStack.push_back({m_Document, m_EditKey});
    m_RedoStack.clear();
    RefreshHistoryButtons();
}

void LocalizationPanel::ClearHistory()
{
    m_UndoStack.clear();
    m_RedoStack.clear();
    RefreshHistoryButtons();
}

void LocalizationPanel::RefreshHistoryButtons()
{
    if (m_UndoButton) m_UndoButton->SetEnabled(!m_UndoStack.empty());
    if (m_RedoButton) m_RedoButton->SetEnabled(!m_RedoStack.empty());
}

void LocalizationPanel::Undo()
{
    if (m_UndoStack.empty()) return;
    m_RedoStack.push_back({m_Document, m_EditKey});
    auto prev = std::move(m_UndoStack.back());
    m_UndoStack.pop_back();
    m_Document = std::move(prev.Document);
    m_EditKey = std::move(prev.EditKey);
    m_Dirty = true;
    if (!m_EditKey.empty() && !m_Document.Entries().contains(HashStringId(m_EditKey)))
        m_EditKey.clear();
    if (std::find(m_Document.Locales().begin(), m_Document.Locales().end(), m_EditLocale) == m_Document.Locales().end())
        m_EditLocale = SourceLocale();
    RefreshHistoryButtons();
    RefreshLocales();
    RefreshKeys();
    if (const auto found = m_Document.Entries().find(HashStringId(m_EditKey)); !m_EditKey.empty() && found != m_Document.Entries().end())
        ShowEntry(found->second);
    else
        ShowEntry({});
    ShowCatalogName();
    ShowState();
    PushLivePreview();
}

void LocalizationPanel::Redo()
{
    if (m_RedoStack.empty()) return;
    m_UndoStack.push_back({m_Document, m_EditKey});
    auto next = std::move(m_RedoStack.back());
    m_RedoStack.pop_back();
    m_Document = std::move(next.Document);
    m_EditKey = std::move(next.EditKey);
    m_Dirty = true;
    if (!m_EditKey.empty() && !m_Document.Entries().contains(HashStringId(m_EditKey)))
        m_EditKey.clear();
    RefreshHistoryButtons();
    RefreshLocales();
    RefreshKeys();
    if (const auto found = m_Document.Entries().find(HashStringId(m_EditKey)); !m_EditKey.empty() && found != m_Document.Entries().end())
        ShowEntry(found->second);
    else
        ShowEntry({});
    ShowCatalogName();
    ShowState();
    PushLivePreview();
}

void LocalizationPanel::ApplyEntry()
{
    if (!DraftChanged() || FindDraftProblems().Any()) return;
    std::string error;
    auto entry = DraftEntry();
    const auto key = entry.Key;
    HistoryEntry snapshot{m_Document, m_EditKey};
    if (!m_Document.Update(std::move(entry), error)) { ShowRefusal(key + " was not applied: " + error); return; }
    if (m_UndoStack.size() >= kMaxHistoryDepth) m_UndoStack.erase(m_UndoStack.begin());
    m_UndoStack.push_back(std::move(snapshot));
    m_RedoStack.clear();
    m_EditKey = key;
    m_Dirty = true;
    RefreshHistoryButtons();
    RefreshLocales();
    RefreshKeys();
    ShowCatalogName();
    ShowDraftState();
    Preview();
    ShowState();
    PushLivePreview();
}

void LocalizationPanel::ShowRenameKey()
{
    if (IsNewEntry() || !m_RenameKeyRow || !m_RenameKeyInput) return;
    SetShown(m_RenameKeyRow, true);
    m_RenameKeyInput->SetValueWithoutNotify(m_EditKey);
    ShowFieldProblem(m_RenameKeyInput, m_RenameKeyError, "");
    if (auto* manager = GetOwnerManager()) manager->FocusElement(m_RenameKeyInput);
}

void LocalizationPanel::HideRenameKey()
{
    if (m_RenameKeyInput)
    {
        m_RenameKeyInput->SetValueWithoutNotify("");
        ShowFieldProblem(m_RenameKeyInput, m_RenameKeyError, "");
    }
    SetShown(m_RenameKeyRow, false);
}

void LocalizationPanel::ConfirmRenameKey()
{
    if (IsNewEntry() || !m_RenameKeyInput) return;
    if (!ResolveDraft("renaming a key")) return;
    const std::string nextKey = m_RenameKeyInput->GetValue();
    std::string error;
    HistoryEntry snapshot{m_Document, m_EditKey};
    if (!m_Document.Rename(m_EditKey, nextKey, error))
    {
        ShowFieldProblem(m_RenameKeyInput, m_RenameKeyError, error);
        return;
    }
    if (m_UndoStack.size() >= kMaxHistoryDepth) m_UndoStack.erase(m_UndoStack.begin());
    m_UndoStack.push_back(std::move(snapshot));
    m_RedoStack.clear();
    m_EditKey = nextKey;
    m_Dirty = true;
    HideRenameKey();
    RefreshHistoryButtons();
    RefreshKeys();
    if (const auto found = m_Document.Entries().find(HashStringId(m_EditKey)); found != m_Document.Entries().end())
        ShowEntry(found->second);
    ShowCatalogName();
    ShowState();
    PushLivePreview();
}

void LocalizationPanel::RequestDeleteKey()
{
    if (IsNewEntry()) return;
    auto* confirm = dynamic_cast<ConfirmActionModal*>(FindById("LocalizationDeleteConfirm"_sid));
    if (!confirm)
    {
        auto modal = std::make_unique<ConfirmActionModal>();
        confirm = modal.get();
        confirm->SetId("LocalizationDeleteConfirm");
        AddChild(std::move(modal));
    }
    confirm->SetOnConfirm([this] { DeleteCurrentKey(); });
    confirm->Show("Delete key", "Delete \"" + m_EditKey + "\" and all of its translations?", "Delete");
}

void LocalizationPanel::DeleteCurrentKey()
{
    if (IsNewEntry()) return;
    const std::string key = m_EditKey;
    std::string error;
    HistoryEntry snapshot{m_Document, m_EditKey};
    if (!m_Document.Remove(key, error))
    {
        ShowRefusal(error);
        return;
    }
    if (m_UndoStack.size() >= kMaxHistoryDepth) m_UndoStack.erase(m_UndoStack.begin());
    m_UndoStack.push_back(std::move(snapshot));
    m_RedoStack.clear();
    m_EditKey.clear();
    m_Dirty = true;
    RefreshHistoryButtons();
    RefreshLocales();
    ShowEntry({});
    RefreshKeys();
    ShowCatalogName();
    ShowState();
    PushLivePreview();
}

void LocalizationPanel::Discard()
{
    if (IsNewEntry()) { ShowEntry({}); ShowState(); return; }
    if (const auto found = m_Document.Entries().find(HashStringId(m_EditKey)); found != m_Document.Entries().end())
        ShowEntry(found->second);
    ShowState();
}

void LocalizationPanel::RefreshCatalogList()
{
    if (!m_Catalogs) return;
    m_DiscoveredCatalogs = DiscoverLocalizationCatalogs(EngineCore::GetInstance().GetWorkspaceRoot());
    std::vector<Dropdown::Option> options;
    options.push_back({kNoCatalogValue, m_DiscoveredCatalogs.empty() ? "No workspace catalogs" : "Select catalog…", {}, {}});
    int selected = 0;
    const auto assetsRoot = EngineCore::GetInstance().GetWorkspaceRoot() / "Assets";
    std::error_code ec;
    for (const auto& path : m_DiscoveredCatalogs)
    {
        const std::string value = path.string();
        const std::string rel = std::filesystem::relative(path, assetsRoot, ec).generic_string();
        if (path == m_Path) selected = static_cast<int>(options.size());
        options.push_back({value, ec ? path.filename().string() : rel, {}, {}});
        ec.clear();
    }
    m_SyncingCatalogs = true;
    m_Catalogs->SetOptions(options, selected);
    m_SyncingCatalogs = false;
}

void LocalizationPanel::OnCatalogChosen(std::string value)
{
    if (m_SyncingCatalogs || value == kNoCatalogValue) return;
    const std::filesystem::path chosen(value);
    if (chosen == m_Path) return;
    LoadCatalogFromPath(chosen);
}

void LocalizationPanel::Open()
{
    if (!m_Dirty && !DraftChanged()) { ChooseCatalog(); return; }
    auto* confirm = dynamic_cast<ConfirmActionModal*>(FindById("LocalizationOpenConfirm"_sid));
    if (!confirm)
    {
        auto modal = std::make_unique<ConfirmActionModal>();
        confirm = modal.get();
        confirm->SetId("LocalizationOpenConfirm");
        AddChild(std::move(modal));
    }
    confirm->SetOnConfirm([this] { ChooseCatalog(); });
    confirm->Show("Unsaved catalog", "Discard pending edits when opening another catalog?", "Choose catalog");
}

void LocalizationPanel::ChooseCatalog()
{
    const auto initial = m_Path.empty() ? EngineCore::GetInstance().GetWorkspaceRoot() / "Assets" : m_Path;
    const auto path = Platform::SelectFile(initial, "Localization catalog", "*.localization");
    if (path.empty()) return;
    LoadCatalogFromPath(path);
}

void LocalizationPanel::LoadCatalogFromPath(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input) { Platform::ReleaseTransientFiles({path}); ShowRefusal("Cannot open " + path.filename().string() + "."); return; }
    const std::string bytes{std::istreambuf_iterator<char>(input), {}};
    input.close();
    Platform::ReleaseTransientFiles({path});
    std::istringstream stream(bytes);
    std::string error;
    if (!m_Document.Load(stream, error)) { ShowRefusal(path.filename().string() + " is not a valid catalog: " + error); return; }
    m_Path = path; m_DiskContents = bytes; m_Dirty = false;
    m_EditLocale = SourceLocale();
    m_EditKey.clear();
    ClearHistory();
    RefreshCatalogList();
    RefreshLocales();
    ShowEntry({});
    RefreshKeys();
    ShowCatalogName();
    ShowState();
    PushLivePreview();
}

void LocalizationPanel::ReloadCatalog()
{
    RefreshCatalogList();
    if (m_Path.empty()) return;
    LoadCatalogFromPath(m_Path);
}

bool LocalizationPanel::Publish(const std::filesystem::path& path, const std::string& bytes)
{
    const auto temporary = FileSystem::MakeTemporarySiblingPath(path);
    std::ofstream output(temporary, std::ios::binary);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    if (!output || !FileSystem::PublishFile(temporary, path))
    {
        std::error_code ignored; std::filesystem::remove(temporary, ignored);
        ShowRefusal("Could not save " + path.string() + ". The original file is unchanged.");
        return false;
    }
    return true;
}

void LocalizationPanel::Save()
{
    if (!ResolveDraft("saving")) return;
#if defined(__EMSCRIPTEN__)
    std::ostringstream output; std::string error;
    if (!m_Document.Write(output, error)) { ShowRefusal(error); return; }
    const auto name = m_Path.empty() ? "Translations.localization" : m_Path.filename().string();
    if (!Platform::DownloadFile(name, output.str())) { ShowRefusal("Could not start the catalog download."); return; }
    m_Dirty = false;
    ShowCatalogName();
    ShowState();
#else
    auto path = m_Path;
    if (path.empty()) path = Platform::SaveFile("Translations.localization", "Localization catalog", "*.localization");
    if (path.empty()) return;
    if (path == m_Path)
    {
        std::ifstream current(path, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(current), {}};
        if (!current || bytes != m_DiskContents)
        { ShowRefusal("The catalog changed on disk. Use Reload before saving so external edits are not overwritten."); return; }
    }
    std::ostringstream output; std::string error;
    if (!m_Document.Write(output, error)) { ShowRefusal(error); return; }
    if (!Publish(path, output.str())) return;
    m_Path = path; m_DiskContents = output.str(); m_Dirty = false;
    RefreshCatalogList();
    ShowCatalogName();
    ShowState();
#endif
}

void LocalizationPanel::OnLocaleChosen(std::string value)
{
    const auto& locales = m_Document.Locales();
    const auto current = std::find(locales.begin(), locales.end(), m_EditLocale);
    const int currentIndex = current == locales.end() ? 0 : static_cast<int>(current - locales.begin());
    if (value == kAddLanguageValue)
    {
        m_Locales->SetSelectedIndexWithoutNotify(currentIndex);
        ShowAddLanguage();
        return;
    }
    if (value == m_EditLocale) return;
    if (!ResolveDraft("switching languages")) { m_Locales->SetSelectedIndexWithoutNotify(currentIndex); return; }
    m_EditLocale = value;
    RefreshKeys();
    if (const auto found = m_Document.Entries().find(HashStringId(m_EditKey)); found != m_Document.Entries().end())
        ShowEntry(found->second);
    else
        ShowEntry({});
    ShowState();
    PushLivePreview();
}

void LocalizationPanel::OnReferenceLocaleChosen(std::string value)
{
    m_ReferenceLocale = value;
    UpdateReferenceAndUsage();
}

void LocalizationPanel::ShowAddLanguage()
{
    SetShown(m_AddLanguageRow, true);
    ShowFieldProblem(m_Language, m_NewLocaleError, "");
    if (auto* manager = GetOwnerManager()) manager->FocusElement(m_Language);
}

void LocalizationPanel::HideAddLanguage()
{
    m_Language->SetValueWithoutNotify("");
    ShowFieldProblem(m_Language, m_NewLocaleError, "");
    SetShown(m_AddLanguageRow, false);
}

void LocalizationPanel::AddLanguage()
{
    const auto tag = m_Language->GetValue();
    if (tag.empty()) return;
    std::string error;
    Localization::LocalizationCatalog language;
    if (!language.SetLocale(tag, error))
    {
        ShowFieldProblem(m_Language, m_NewLocaleError,
                         "\"" + tag + "\" is not a language tag. Use a language tag such as fr, pt-BR or zh-Hant.");
        return;
    }
    const auto added = language.GetLocale();
    if (std::find(m_Document.Locales().begin(), m_Document.Locales().end(), added) != m_Document.Locales().end())
    {
        ShowFieldProblem(m_Language, m_NewLocaleError, added + " is already in the catalog. Choose it in the language list.");
        return;
    }
    if (!ResolveDraft("adding a language")) return;
    HistoryEntry snapshot{m_Document, m_EditKey};
    if (!m_Document.AddLocale(added, error)) { ShowRefusal(error); return; }
    if (m_UndoStack.size() >= kMaxHistoryDepth) m_UndoStack.erase(m_UndoStack.begin());
    m_UndoStack.push_back(std::move(snapshot));
    m_RedoStack.clear();
    m_Dirty = true;
    HideAddLanguage();
    m_EditLocale = added;
    RefreshHistoryButtons();
    RefreshLocales();
    RefreshKeys();
    if (const auto found = m_Document.Entries().find(HashStringId(m_EditKey)); found != m_Document.Entries().end())
        ShowEntry(found->second);
    else
        ShowEntry({});
    ShowCatalogName();
    ShowState();
}

void LocalizationPanel::NewKey()
{
    if (!ResolveDraft("starting a new key")) return;
    m_EditKey.clear();
    ShowEntry({});
    RefreshKeys();
    if (auto* manager = GetOwnerManager()) manager->FocusElement(m_Key);
    ShowState();
}

void LocalizationPanel::RefreshLocales()
{
    std::vector<Dropdown::Option> options;
    std::vector<Dropdown::Option> refOptions;
    refOptions.push_back({kNoReferenceValue, "No reference", {}, {}});
    int selected = 0;
    int refSelected = 0;
    for (const auto& locale : m_Document.Locales())
    {
        if (locale == m_EditLocale) selected = static_cast<int>(options.size());
        if (locale != SourceLocale())
        {
            if (locale == m_ReferenceLocale) refSelected = static_cast<int>(refOptions.size());
            refOptions.push_back({locale, LanguageLabel(locale), {}, {}});
        }
        if (locale == SourceLocale()) { options.push_back({locale, LanguageLabel(locale) + " · source", {}, {}}); continue; }
        const auto missing = m_Document.Missing(locale).size();
        options.push_back({locale, LanguageLabel(locale) + (missing == 0 ? " · complete" : " · " + std::to_string(missing) + " missing"), {}, {}});
    }
    options.push_back({kAddLanguageValue, "+ Add language…", {}, {}});
    m_Locales->SetOptions(options, selected);
    if (m_ReferenceLocaleDropdown)
        m_ReferenceLocaleDropdown->SetOptions(refOptions, refSelected);
}

void LocalizationPanel::RefreshKeys()
{
    using Localization::KeySearchScope;
    const auto missing = m_Document.Missing(m_EditLocale);
    const std::string filter = m_Search ? m_Search->GetValue() : std::string{};
    const bool checkboxMissing = m_MissingOnly && m_MissingOnly->IsChecked();
    KeySearchScope scope = KeySearchScope::AllText;
    if (checkboxMissing || m_SearchFilterMode == "missing")
        scope = KeySearchScope::MissingOnly;
    else if (m_SearchFilterMode == "keys")
        scope = KeySearchScope::KeysOnly;
    else if (m_SearchFilterMode == "issues")
        scope = KeySearchScope::IssuesOnly;

    std::set<std::string> unusedSet;
    if (m_SearchFilterMode == "unused")
    {
        if (!m_HasScan)
            ScanProjectReferences();
        for (const auto& k : m_LastScan.UnusedCatalogKeys)
            unusedSet.insert(k);
    }

    std::vector<LocalizationKeyListProvider::Row> rows;
    for (const auto id : m_Document.FindKeys(filter, m_EditLocale, scope))
    {
        const auto& entry = m_Document.Entries().at(id);
        if (m_SearchFilterMode == "unused" && !unusedSet.contains(entry.Key))
            continue;
        if (m_SearchFilterMode == "missing-glyphs")
        {
            const std::string text = m_EditLocale == SourceLocale()
                ? EntryText(entry, SourceLocale())
                : EntryText(entry, m_EditLocale);
            if (text.empty() || PreviewFontRenders(text))
                continue;
        }
        rows.push_back({id, entry.Key, std::binary_search(missing.begin(), missing.end(), id), false, !IsNewEntry() && id == HashStringId(m_EditKey)});
    }
    const StringId editId = IsNewEntry() ? StringId{0} : HashStringId(m_EditKey);
    if (editId && std::none_of(rows.begin(), rows.end(), [editId](const auto& row) { return row.Id == editId; }))
        rows.insert(rows.begin(), {editId, m_EditKey, std::binary_search(missing.begin(), missing.end(), editId), true, true});
    const bool empty = rows.empty();
    const bool onlyPinned = rows.size() == 1 && rows.front().Pinned;
    m_KeyProvider->SetRows(std::move(rows));
    m_Keys->RefreshFromProvider();
    PostSafeAction([this] { ShowSelectedKey(); });
    SetShown(m_Keys, !empty);
    SetShown(m_KeysEmpty, empty || onlyPinned);
    m_KeysEmpty->SetText(m_Document.Entries().empty()
        ? "No keys yet. Choose New key, then type a key and its source text."
        : onlyPinned ? "No keys match. " + m_EditKey + " is shown because " +
                           (DraftChanged() ? "it has unapplied changes." : "it is open in the editor.")
                     : "No keys match the filter.");
}

void LocalizationPanel::ScanProjectReferences()
{
    m_LastScan = ScanLocalizationReferences(EngineCore::GetInstance().GetWorkspaceRoot(), m_Document);
    m_HasScan = true;
    SetShown(m_AddMissingButton, !m_LastScan.MissingCatalogKeys.empty());
    if (m_AddMissingButton)
        m_AddMissingButton->SetText("Add missing (" + std::to_string(m_LastScan.MissingCatalogKeys.size()) + ")");
    UpdateReferenceAndUsage();
    RefreshKeys();
    ShowState();
}

void LocalizationPanel::AddMissingScannedKeys()
{
    if (!m_HasScan || m_LastScan.MissingCatalogKeys.empty()) return;
    if (!ResolveDraft("adding missing keys")) return;
    HistoryEntry snapshot{m_Document, m_EditKey};
    size_t added = 0;
    std::string error;
    for (const auto& key : m_LastScan.MissingCatalogKeys)
    {
        Localization::TranslationEntry entry;
        entry.Key = key;
        entry.Translations[SourceLocale()] = key;
        if (m_Document.Update(std::move(entry), error))
            ++added;
    }
    if (added == 0) return;
    if (m_UndoStack.size() >= kMaxHistoryDepth) m_UndoStack.erase(m_UndoStack.begin());
    m_UndoStack.push_back(std::move(snapshot));
    m_RedoStack.clear();
    m_Dirty = true;
    RefreshHistoryButtons();
    ScanProjectReferences();
    RefreshLocales();
    ShowCatalogName();
    PushLivePreview();
}

void LocalizationPanel::PushLivePreview()
{
    if (!m_LivePreview || !m_LivePreview->IsChecked()) return;
    auto catalog = EngineCore::GetInstance().GetLocalizationCatalog();
    if (!catalog) return;
    std::ostringstream bytes;
    std::string error;
    if (!m_Document.Write(bytes, error)) return;
    std::istringstream input(bytes.str());
    if (!catalog->Load(input, error)) return;
    catalog->SetLocale(m_EditLocale, error);
}

void LocalizationPanel::OnKeySelected(ListId id)
{
    const int index = static_cast<int>(id) - 1;
    if (m_SyncingSelection || index < 0 || index >= m_KeyProvider->GetItemCount()) return;
    const StringId keyId = m_KeyProvider->Rows()[static_cast<size_t>(index)].Id;
    if (!IsNewEntry() && keyId == HashStringId(m_EditKey)) return;
    if (!ResolveDraft("switching keys")) { ShowSelectedKey(); return; }
    const auto found = m_Document.Entries().find(keyId);
    if (found == m_Document.Entries().end()) return;
    ShowEntry(found->second);
    RefreshKeys();
    ShowState();
}

void LocalizationPanel::ShowSelectedKey()
{
    const int index = IsNewEntry() ? -1 : m_KeyProvider->IndexOf(HashStringId(m_EditKey));
    m_SyncingSelection = true;
    m_Keys->SetSelectedIndex(index, true);
    m_SyncingSelection = false;
}

void LocalizationPanel::ShowEntry(const Localization::TranslationEntry& entry)
{
    if (entry.Key.empty() || entry.Key != m_EditKey)
        m_Arguments->SetValueWithoutNotify(SampleArguments(EntryText(entry, SourceLocale())));
    m_EditKey = entry.Key;
    m_Key->SetValueWithoutNotify(entry.Key);
    m_Source->SetValueWithoutNotify(EntryText(entry, SourceLocale()));
    m_Translation->SetValueWithoutNotify(m_EditLocale == SourceLocale() ? std::string{} : EntryText(entry, m_EditLocale));
    m_Context->SetValueWithoutNotify(entry.Context);
    m_Notes->SetValueWithoutNotify(entry.Notes);
    SetShown(m_TranslationGroup, m_EditLocale != SourceLocale());
    m_TranslationLabel->SetText(LanguageLabel(m_EditLocale) + " translation; empty falls back to " +
                                Localization::LanguageDisplayName(SourceLocale()));
    ShowDraftState();
    Preview();
}

void LocalizationPanel::Preview()
{
    m_Preview->RemoveClass("localization-preview-error");
    SetShown(m_PreviewNote, false);
    std::string problem;
    Localization::MessageArguments arguments;
    const bool argumentsValid = ParseArguments(m_Arguments->GetValue(), arguments, problem);
    ShowFieldProblem(m_Arguments, m_ArgumentsError, argumentsValid ? std::string{} : problem);
    const auto draft = DraftEntry();
    if (draft.Key.empty() && m_Source->GetValue().empty())
    { m_Preview->SetText("Select a key, or choose New key."); return; }
    const auto problems = FindDraftProblems();
    const char* blocking = !problems.Source.empty() ? "No preview until the source text is fixed."
                         : !problems.Translation.empty() ? "No preview until the translation is fixed."
                         : !argumentsValid ? "No preview until the arguments are valid JSON." : nullptr;
    if (blocking)
    {
        m_Preview->AddClass("localization-preview-error");
        m_Preview->SetText(blocking);
        return;
    }
    std::vector<std::string> unset;
    for (const auto& name : Localization::MessageArgumentNames(EntryText(draft, SourceLocale())))
        if (!arguments.contains(name)) unset.push_back(name);
    if (!unset.empty())
    {
        m_Preview->AddClass("localization-preview-error");
        m_Preview->SetText("The preview needs a value for " + JoinArguments(unset) + ": add it to Arguments, e.g. {\"" +
                           unset.front() + "\": 2}.");
        return;
    }
    Localization::LocalizationDocument document;
    std::string error;
    if (SourceLocale() != "en")
    {
        document.SetSourceLocale(SourceLocale(), error);
        document.RemoveLocale("en", error);
    }
    for (const auto& locale : m_Document.Locales())
        if (locale != SourceLocale()) document.AddLocale(locale, error);
    auto previewEntry = draft;
    if (previewEntry.Key.empty()) previewEntry.Key = "preview";
    const auto key = previewEntry.Key;
    std::shared_ptr<Localization::LocalizationCatalog> catalog;
    if (document.Update(std::move(previewEntry), error)) catalog = document.CreatePreview(m_EditLocale, error);
    if (!catalog) { m_Preview->AddClass("localization-preview-error"); m_Preview->SetText("No preview: " + error); return; }
    const auto text = catalog->Resolve(HashStringId(key), "", arguments, &error);
    if (!error.empty()) { m_Preview->AddClass("localization-preview-error"); m_Preview->SetText("No preview: " + error); return; }
    const auto shown = m_Pseudo->IsChecked() ? Localization::Pseudolocalize(text) : text;
    m_Preview->SetText(shown);
    std::string note;
    if (m_EditLocale != SourceLocale() && EntryText(draft, m_EditLocale).empty())
        note = "No " + m_EditLocale + " translation yet; showing the " +
               Localization::LanguageDisplayName(SourceLocale()) + " source.";
    else if (const auto categories = Localization::MissingPluralCategories(EntryText(draft, m_EditLocale), m_EditLocale);
             m_EditLocale != SourceLocale() && !categories.empty())
        note = "The " + m_EditLocale + " plural has no case for " + JoinNames(categories) +
               ", so those counts use other {...}; add the cases, e.g. " + categories.front() + " {...}.";
    if (!PreviewFontRenders(shown))
        note += std::string(note.empty() ? "" : " ") +
                "The editor font has no glyphs for some of this text, so they show blank; the text is stored correctly.";
    m_PreviewNote->SetText(note);
    SetShown(m_PreviewNote, !note.empty());
}

bool LocalizationPanel::PreviewFontRenders(const std::string& text) const
{
    UIManager* manager = GetOwnerManager();
    const ResolvedStyle* style = manager ? manager->TryGetResolvedStyleFor(m_Preview) : nullptr;
    Rendering::Text::FontAtlas* font = style ? manager->ResolveFontForStyle(*style) : nullptr;
    return !font || font->RendersAllGlyphs(text);
}

void LocalizationPanel::ShowCatalogName()
{
    const auto name = m_Path.empty() ? std::string("New catalog") : m_Path.filename().string();
    m_CatalogName->SetText(m_Dirty ? name + " (unsaved changes)" : name);
}

void LocalizationPanel::ShowState()
{
    m_Status->RemoveClass("localization-status-error");
    const auto total = m_Document.Entries().size();
    std::string state = std::to_string(total) + (total == 1 ? " key" : " keys");
    if (m_EditLocale != SourceLocale())
        state += ", " + std::to_string(total - m_Document.Missing(m_EditLocale).size()) + " of " +
                 std::to_string(total) + " translated into " + m_EditLocale;
    if (m_Document.Locales().size() == 1) state += ", no target language yet";
    const auto issues = m_Document.ValidateCatalog(m_EditLocale);
    if (!issues.empty())
        state += ", " + std::to_string(issues.size()) + (issues.size() == 1 ? " issue" : " issues");
    if (m_HasScan)
        state += ", " + std::to_string(m_LastScan.UnusedCatalogKeys.size()) + " unused, " +
                 std::to_string(m_LastScan.MissingCatalogKeys.size()) + " missing in catalog";
    if (DraftChanged()) state += ", changes not applied";
    state += m_Dirty ? ", unsaved" : (m_Path.empty() ? "" : ", saved");
    m_Status->SetText(state + ".");
}

void LocalizationPanel::ShowRefusal(const std::string& text)
{
    m_Status->AddClass("localization-status-error");
    m_Status->SetText(text);
}

void LocalizationPanel::Exchange(bool import)
{
    if (!ResolveDraft(import ? "importing translations" : "exporting translations")) return;
    const auto locale = m_EditLocale;
    const std::string ext = m_ExchangeFormat == "csv" ? ".csv" : (m_ExchangeFormat == "xliff" ? ".xliff" : ".po");
    const std::string label = m_ExchangeFormat == "csv" ? "CSV translation" : (m_ExchangeFormat == "xliff" ? "XLIFF translation" : "PO translation");
    const std::string pattern = "*" + ext;
#if defined(__EMSCRIPTEN__)
    if (!import)
    {
        std::ostringstream output; std::string error;
        const bool ok = m_ExchangeFormat == "csv" ? m_Document.ExportCsv(output, error)
                      : m_ExchangeFormat == "xliff" ? m_Document.ExportXliff(output, locale, error)
                      : m_Document.ExportPo(output, locale, error);
        if (!ok) { ShowRefusal(error); return; }
        if (!Platform::DownloadFile(locale + ext, output.str())) ShowRefusal("Could not start the download.");
        else ShowState();
        return;
    }
#endif
    const auto path = import ? Platform::SelectFile(m_Path.parent_path(), label.c_str(), pattern.c_str())
                             : Platform::SaveFile(m_Path.parent_path() / (locale + ext), label.c_str(), pattern.c_str());
    if (path.empty()) return;
    std::string error;
    if (import)
    {
        std::ifstream input(path, std::ios::binary);
        if (!input) { Platform::ReleaseTransientFiles({path}); ShowRefusal("Cannot open " + path.filename().string() + "."); return; }
        HistoryEntry snapshot{m_Document, m_EditKey};
        const bool imported = m_ExchangeFormat == "csv" ? m_Document.ImportCsv(input, error)
                            : m_ExchangeFormat == "xliff" ? m_Document.ImportXliff(input, locale, error)
                            : m_Document.ImportPo(input, locale, error);
        input.close();
        Platform::ReleaseTransientFiles({path});
        if (!imported) { ShowRefusal(path.filename().string() + " was not imported: " + error); return; }
        if (m_UndoStack.size() >= kMaxHistoryDepth) m_UndoStack.erase(m_UndoStack.begin());
        m_UndoStack.push_back(std::move(snapshot));
        m_RedoStack.clear();
        m_Dirty = true;
        RefreshHistoryButtons();
        RefreshLocales();
        RefreshKeys();
        if (const auto found = m_Document.Entries().find(HashStringId(m_EditKey)); found != m_Document.Entries().end())
            ShowEntry(found->second);
        ShowCatalogName();
        ShowState();
        PushLivePreview();
    }
    else
    {
        std::ostringstream output;
        const bool ok = m_ExchangeFormat == "csv" ? m_Document.ExportCsv(output, error)
                      : m_ExchangeFormat == "xliff" ? m_Document.ExportXliff(output, locale, error)
                      : m_Document.ExportPo(output, locale, error);
        if (!ok) { ShowRefusal(error); return; }
        if (Publish(path, output.str())) ShowState();
    }
}
}
