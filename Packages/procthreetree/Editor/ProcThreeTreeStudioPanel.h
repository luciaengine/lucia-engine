#pragma once

#include "Editor/Registries/EditorPanelRegistry.h"
#include "ProcThreeTreeMatsynth.h"
#include "ProcThreeTreeTypes.h"
#include "UI/AssetBoundDockPanel.h"
#include "UI/UIManagerRef.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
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

class VegetationPage;

class ProcThreeTreeStudioPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    ProcThreeTreeStudioPanel();
    ~ProcThreeTreeStudioPanel() override;

    void OnPostLayout() override;
    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    /// Queues a tab + preset focus for the next bind/reconcile or active panel instance.
    static void RequestFocusPreset(const std::string& tabId, const std::string& presetName);

protected:
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;

private:
    void BindControls();
    void BindVegetationPage();
    void LoadSelectedVegetation();
    void PopulateDropdowns();
    void SwitchTab(const std::string& tabId);
    void RefreshCatalog();
    void UpdateLibraryVirtualWindow(bool forceRebind = false);
    void EnsureCatalogPoolSize(size_t desired);
    void BindCatalogSlot(size_t slotIdx, int itemIdx, float x, float y, float w, float h, bool forceRebind);
    void ComputeLibraryGridMetrics(float& outAvailW, float& outViewportH, float& outListOffsetY,
                                   size_t& outColumns, float& outRowStrideY, float& outItemW, float& outItemH) const;
    void QueuePrewarmForWindow(size_t startIdx, size_t endIdx);
    std::string GetActiveVariant() const;
    void SetStatus(const std::string& msg);
    void SpawnSpecies(const std::string& species, const std::string& recipeJson);
    void ApplyRecipeToSelected(const std::string& recipeJson, const std::string& description);
    void ApplySelectedRecipePatch(const std::string& jsonPatch, const std::string& description);
    void SelectCatalogPreset(const std::string& species);
    void SelectCatalogIndex(int index, bool extendRange, bool scrollIntoView, bool triggerPreview = true);
    void ScrollCatalogIndexIntoView(int index);
    void RequestPresetPreview(const std::string& species, const std::string& recipeJson = {});
    void UpdateSelectedCatalogClasses();
    void HandleCatalogKeyDown(UIEvent& e);
    void HandleCatalogSlotMouseDown(size_t slotIdx, UIEvent& e);
    void HandleCatalogSlotMouseMove(size_t slotIdx, UIEvent& e);
    void HandleCatalogSlotMouseUp(size_t slotIdx, UIEvent& e);
    void EndCatalogGesture();
    void EnsurePreviewSourceRegistered();
    void EnsurePreviewWorkerStarted();
    void StopPreviewWorker();
    void ApplyPreviewGlbOnUiThread(uint64_t seq, const std::filesystem::path& glbPath);

    // Materials tab (Matsynth)
    void RefreshMaterials();
    void SelectMaterialPreset(const std::string& presetName);
    void RequestMaterialPreview(const std::string& presetName);
    void EnsureMaterialWorkerStarted();
    void StopMaterialWorker();
    uint32_t GetSelectedMaterialResolution() const;
    uint64_t GetSelectedMaterialSeed() const;
    std::string GetSelectedMaterialChannel() const;
    void SetMaterialStatus(const std::string& msg);
    void ConsumePendingFocusPreset();

    // Controls
    Editor::UndoRedoService* m_Undo = nullptr;
    std::unique_ptr<VegetationPage> m_Vegetation;
    WeakRef<Label> m_LibCountLabel;
    WeakRef<ScrollView> m_LibScroll;
    WeakRef<SearchFieldWithFilter> m_LibSearchBar;
    WeakRef<Dropdown> m_LibVariant;
    WeakRef<Dropdown> m_LibCategory;
    WeakRef<Dropdown> m_LibSort;
    WeakRef<Button> m_LibFavToggle;
    WeakRef<Button> m_LibViewToggle;
    WeakRef<UIElement> m_LibSection;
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
    WeakRef<FloatField> m_HangClimb;
    WeakRef<FloatField> m_HangSpread;

    WeakRef<Dropdown> m_ShaderPreset;
    WeakRef<TextArea> m_ShaderJson;
    WeakRef<Label> m_ExportStatus;

    WeakRef<Dropdown> m_MatCategory;
    WeakRef<Dropdown> m_MatRes;
    WeakRef<IntField> m_MatSeed;
    WeakRef<Dropdown> m_MatChannel;
    WeakRef<Label> m_MatCount;
    WeakRef<Label> m_MatStatus;
    WeakRef<UIElement> m_MatGrid;

    struct CatalogSlot
    {
        UIElement* Root = nullptr;
        UIElement* ThumbSprite = nullptr;
        Label* NameLabel = nullptr;
        Label* SubLabel = nullptr;
        Button* ApplyBtn = nullptr;
        Button* SpawnBtn = nullptr;
        Button* FavBtn = nullptr;
        int BoundIndex = -1;
        std::string BoundAtlasClass;
        bool BoundSelected = false;
        bool BoundFav = false;
        bool Visible = false;
    };

    ProcThreeTree::CatalogMeta m_Meta;
    std::vector<ProcThreeTree::CatalogEntry> m_FilteredItems;
    std::vector<CatalogSlot> m_CatalogPool;
    bool m_CatalogPoolIsGrid = true;
    size_t m_VisibleStart = 0;
    size_t m_VisibleEnd = 0;
    size_t m_VisibleColumns = 0;
    float m_VisibleAvailW = 0.0f;
    bool m_VisibleGridView = true;
    bool m_PreviewCachePruned = false;
    std::vector<ProcThreeTree::ShaderPresetInfo> m_ShaderPresets;
    std::unordered_set<std::string> m_Favourites;
    bool m_OnlyFavourites = false;
    bool m_GridView = true;
    std::string m_SelectedKind;
    std::string m_SelectedSpecies;
    std::unordered_set<std::string> m_SelectedSpeciesSet;
    int m_SelectedIndex = -1;
    int m_ShiftAnchorIndex = -1;
    bool m_PendingCollapseToSingle = false;
    int m_PendingCollapseIndex = -1;
    bool m_DragCandidate = false;
    bool m_DragStartedThisGesture = false;
    bool m_PendingPreviewOnMouseUp = false;
    size_t m_DragSlotIndex = 0;
    float m_DragStartX = 0.0f;
    float m_DragStartY = 0.0f;
    std::string m_DragSpecies;
    std::string m_DragKind;
    int32_t m_DragCatalogId = -1;
    std::string m_DragVariant;
    std::string m_ForestBiome;
    std::string m_ActiveTab = "library";

    struct PreviewRequest
    {
        uint64_t Seq = 0;
        std::string Species;
        std::string Variant;
        std::string RecipeJson;
    };
    std::mutex m_PreviewMutex;
    std::condition_variable m_PreviewCv;
    std::thread m_PreviewWorker;
    std::optional<PreviewRequest> m_PendingPreview;
    std::deque<PreviewRequest> m_PrewarmQueue;
    std::chrono::steady_clock::time_point m_PrewarmNotBefore{};
    bool m_PreviewStop = false;
    uint64_t m_PreviewRequestSeq = 0;

    struct MaterialWorkItem
    {
        bool IsPreview = false;
        uint64_t Seq = 0;
        std::string PresetName;
        uint32_t Size = 512;
        uint64_t Seed = 1;
        std::string Channel;
    };
    std::vector<ProcThreeTree::MatsynthPresetInfo> m_FilteredMaterials;
    std::vector<std::pair<std::string, UIElement*>> m_MatCards;
    std::vector<std::pair<std::string, UIElement*>> m_MatThumbs;
    std::string m_SelectedMaterial;
    std::mutex m_MatMutex;
    std::condition_variable m_MatCv;
    std::thread m_MatWorker;
    std::deque<MaterialWorkItem> m_MatQueue;
    bool m_MatStop = false;
    uint64_t m_MatPreviewSeq = 0;
};

} // namespace GameEngine::ProcThreeTreeEditor
