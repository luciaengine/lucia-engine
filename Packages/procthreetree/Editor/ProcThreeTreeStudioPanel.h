#pragma once

#include "ProcThreeTreeTypes.h"
#include "UI/AssetBoundDockPanel.h"
#include "UI/UIManagerRef.h"

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace GameEngine
{
class Button;
class Dropdown;
class FloatField;
class IntField;
class Label;
class ScrollView;
class SearchFieldWithFilter;
class TextArea;
class TextField;
class UIElement;
}

namespace GameEngine::ProcThreeTreeEditor
{

class ProcThreeTreeStudioPanel final : public Editor::AssetBoundDockPanel
{
public:
    ProcThreeTreeStudioPanel();
    ~ProcThreeTreeStudioPanel() override = default;

    void OnPostLayout() override;

protected:
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;

private:
    void BindControls();
    void PopulateDropdowns();
    void SwitchTab(const std::string& tabId);
    void RefreshCatalog();
    void AppendNextLibraryBatch(size_t batchSize);
    void EnsureLibraryBatchLoaded();
    void SetStatus(const std::string& msg);
    void SpawnSpecies(const std::string& species, const std::string& recipeJson);
    void ApplyRecipeToSelected(const std::string& recipeJson, const std::string& description);
    void ApplySelectedRecipePatch(const std::string& jsonPatch, const std::string& description);

    // Controls
    WeakRef<Label> m_VersionLabel;
    WeakRef<Label> m_StatusLabel;
    WeakRef<Label> m_LibCountLabel;
    WeakRef<ScrollView> m_LibScroll;
    WeakRef<SearchFieldWithFilter> m_LibSearchBar;
    WeakRef<Dropdown> m_LibVariant;
    WeakRef<Dropdown> m_LibCategory;
    WeakRef<Dropdown> m_LibSort;
    WeakRef<Button> m_LibFavToggle;
    WeakRef<Button> m_LibViewToggle;
    WeakRef<UIElement> m_LibList;

    WeakRef<TextArea> m_DescInput;
    WeakRef<Label> m_DescOutput;

    WeakRef<IntField> m_ForestSeed;
    WeakRef<IntField> m_ForestCount;
    WeakRef<IntField> m_ForestSpecies;
    WeakRef<FloatField> m_ForestSpacing;
    WeakRef<Label> m_ForestStatus;

    WeakRef<FloatField> m_RootSlope;

    WeakRef<Dropdown> m_GrassPreset;
    WeakRef<FloatField> m_GrassSize;
    WeakRef<FloatField> m_GrassDensity;
    WeakRef<IntField> m_GrassSeed;
    WeakRef<Dropdown> m_HangSpecies;
    WeakRef<FloatField> m_HangWidth;
    WeakRef<FloatField> m_HangHeight;

    WeakRef<Dropdown> m_ShaderPreset;
    WeakRef<TextArea> m_ShaderJson;
    WeakRef<Label> m_ExportStatus;

    ProcThreeTree::CatalogMeta m_Meta;
    std::vector<ProcThreeTree::CatalogEntry> m_FilteredItems;
    size_t m_RenderedCount = 0;
    std::vector<ProcThreeTree::ShaderPresetInfo> m_ShaderPresets;
    std::unordered_set<std::string> m_Favourites;
    bool m_OnlyFavourites = false;
    bool m_GridView = true;
    std::string m_SelectedKind;
    std::string m_ForestBiome;
    std::string m_ActiveTab = "library";
};

} // namespace GameEngine::ProcThreeTreeEditor
