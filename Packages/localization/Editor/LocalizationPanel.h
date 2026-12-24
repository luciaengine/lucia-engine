#pragma once
#include "LocalizationReferenceScanner.h"
#include "UI/AssetBoundDockPanel.h"
#include "Localization/LocalizationDocument.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
namespace GameEngine
{
class Button;
class Checkbox;
class ConfirmActionModal;
class Dropdown;
class Label;
class ListView;
struct IListDataProvider;
class TextArea;
class TextField;
class UIElement;
class WeightedPane;
using ListId = uint64_t;
namespace Editor
{
class LocalizationKeyListProvider;

// Edits a .localization catalog: its keys with their source text, context and translator
// notes, target language translations, PO/CSV/XLIFF exchange, project reference scanning,
// undo/redo, live catalog preview, and an inline preview of the entry being edited.
class LocalizationPanel final : public AssetBoundDockPanel
{
public:
    static constexpr const char* kPanelId = "Localization";
    static constexpr const char* kAssetSourceAlias = "localization";
    static constexpr const char* kLayoutAssetPath = "Editor/UI/panels/LocalizationPanel.uxml";
    static constexpr const char* kStyleAssetPath = "Editor/UI/panels/LocalizationPanel.css";
    // The editor-cascade sheet that gives the panel's tab and menu rows their icon class.
    static constexpr const char* kChromeStyleAssetPath = "Editor/UI/LocalizationPanelChrome.css";
    static constexpr const char* kTabIconClass = "localization-tab-icon";
    LocalizationPanel();
    ~LocalizationPanel() override;
private:
    struct DraftProblems
    {
        std::string Key;
        std::string Source;
        std::string Translation;
        bool Any() const { return !Key.empty() || !Source.empty() || !Translation.empty(); }
    };

    void OnLayoutBound() override;
    void OnPostLayout() override;
    float StackBelowWidth() const;
    void ShowStacked(bool stacked);
    void ShowCompact(bool compact);
    void RevealInEntry(UIElement* field);
    bool PreviewFontRenders(const std::string& text) const;
    std::unique_ptr<UIElement> MakeKeyRow(ListId id, IListDataProvider* provider);
    void BindKeyList();
    void BindSearch();
    void BindNotesSection();
    void Open();
    void ChooseCatalog();
    void LoadCatalogFromPath(const std::filesystem::path& path);
    void ReloadCatalog();
    void RefreshCatalogList();
    void OnCatalogChosen(std::string value);
    void Save();
    void Exchange(bool import);
    void OnLocaleChosen(std::string value);
    void OnReferenceLocaleChosen(std::string value);
    void ShowAddLanguage();
    void HideAddLanguage();
    void AddLanguage();
    void NewKey();
    void ShowRenameKey();
    void HideRenameKey();
    void ConfirmRenameKey();
    void RequestDeleteKey();
    void DeleteCurrentKey();
    void PushUndoSnapshot();
    void ClearHistory();
    void Undo();
    void Redo();
    void RefreshHistoryButtons();
    void ScanProjectReferences();
    void AddMissingScannedKeys();
    void PushLivePreview();
    void Discard();
    void RefreshLocales();
    void RefreshKeys();
    void OnKeySelected(ListId id);
    void ShowSelectedKey();
    void ShowEntry(const Localization::TranslationEntry& entry);
    void UpdateReferenceAndUsage();
    bool ResolveDraft(const std::string& action);
    void ApplyEntry();
    void OnDraftEdited();
    bool IsNewEntry() const { return m_EditKey.empty(); }
    const std::string& SourceLocale() const { return m_Document.SourceLocale(); }
    Localization::TranslationEntry DraftEntry() const;
    bool DraftChanged() const;
    DraftProblems FindDraftProblems() const;
    void ShowDraftState();
    void Preview();
    void ShowCatalogName();
    void ShowState();
    void ShowRefusal(const std::string& text);
    bool Publish(const std::filesystem::path& path, const std::string& bytes);

    struct HistoryEntry
    {
        Localization::LocalizationDocument Document;
        std::string EditKey;
    };

    Localization::LocalizationDocument m_Document;
    static constexpr float kCompactBelowWidth = 400.0f;
    static constexpr size_t kMaxHistoryDepth = 64;
    std::vector<HistoryEntry> m_UndoStack;
    std::vector<HistoryEntry> m_RedoStack;
    std::vector<std::filesystem::path> m_DiscoveredCatalogs;
    LocalizationScanResult m_LastScan;
    bool m_HasScan = false;
    std::string m_SearchFilterMode = "all";
    std::string m_ExchangeFormat = "po";
    std::string m_ReferenceLocale;
    std::unique_ptr<LocalizationKeyListProvider> m_KeyProvider;
    bool m_Stacked = false;
    bool m_Compact = false;
    float m_KeysWeight = 0.0f;
    float m_EntryWeight = 0.0f;
    UIElement* m_LastFocusedField = nullptr;
    bool m_SyncingSelection = false;
    bool m_SyncingCatalogs = false;
    std::filesystem::path m_Path;
    std::string m_DiskContents;
    bool m_Dirty = false;
    std::string m_EditLocale = "en";
    std::string m_EditKey;
    Label* m_CatalogName = nullptr;
    Label* m_KeysEmpty = nullptr;
    Label* m_EntryTitlePrefix = nullptr;
    Label* m_EntryTitleLast = nullptr;
    Label* m_KeyFixed = nullptr;
    Label* m_KeyLabel = nullptr;
    Label* m_SourceLabel = nullptr;
    Label* m_TranslationLabel = nullptr;
    Label* m_KeyError = nullptr;
    Label* m_RenameKeyError = nullptr;
    Label* m_SourceError = nullptr;
    Label* m_TranslationError = nullptr;
    Label* m_ArgumentsError = nullptr;
    Label* m_NewLocaleError = nullptr;
    Label* m_Preview = nullptr;
    Label* m_Status = nullptr;
    Label* m_ReferenceText = nullptr;
    Label* m_UsageNote = nullptr;
    TextField* m_Key = nullptr;
    TextField* m_RenameKeyInput = nullptr;
    TextField* m_Language = nullptr;
    TextField* m_Search = nullptr;
    TextField* m_Arguments = nullptr;
    TextArea* m_Source = nullptr;
    TextArea* m_Translation = nullptr;
    TextArea* m_Context = nullptr;
    TextArea* m_Notes = nullptr;
    Dropdown* m_Catalogs = nullptr;
    Dropdown* m_Locales = nullptr;
    Dropdown* m_ExchangeFormatDropdown = nullptr;
    Dropdown* m_ReferenceLocaleDropdown = nullptr;
    ListView* m_Keys = nullptr;
    Checkbox* m_MissingOnly = nullptr;
    Checkbox* m_Pseudo = nullptr;
    Checkbox* m_LivePreview = nullptr;
    Button* m_Reload = nullptr;
    Button* m_UndoButton = nullptr;
    Button* m_RedoButton = nullptr;
    Button* m_ScanButton = nullptr;
    Button* m_AddMissingButton = nullptr;
    Button* m_RenameKeyButton = nullptr;
    Button* m_DeleteKeyButton = nullptr;
    Button* m_Apply = nullptr;
    Button* m_DiscardButton = nullptr;
    UIElement* m_RenameKeyRow = nullptr;
    UIElement* m_ReferenceGroup = nullptr;
    UIElement* m_TranslationGroup = nullptr;
    UIElement* m_AddLanguageRow = nullptr;
    Label* m_DraftBadge = nullptr;
    Label* m_PreviewNote = nullptr;
    Label* m_SourceNotes = nullptr;
    Label* m_TranslationCount = nullptr;
    UIElement* m_Body = nullptr;
    UIElement* m_Splitter = nullptr;
    WeightedPane* m_KeysPane = nullptr;
    WeightedPane* m_EntryPane = nullptr;
    std::vector<Button*> m_CollapsibleButtons;
};
}
}
