#pragma once

#include "Authoring.h"
#include "HumanoidNavigation.h"
#include "PosePresets.h"
#include "NativeScripting/UserModuleHandle.h"
#include "Editor/SceneViewTools.h"
#include "Editor/PanelColorPicker.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Rendering/Utils/TextureUploadHelpers.h"
#include "StarterRig.h"
#include "UI/AssetBoundDockPanel.h"

namespace GameEngine
{
class Label;
}

namespace GameEngine::Humanoid
{
/// Add a themed glyph to the shared Inspector label cell.
void AddPropertyIcon(Label& label, std::string_view subject);

class HumanoidPanel final : public Editor::AssetBoundDockPanel, public Editor::ISceneViewTools,
                            public Editor::IPanelColorPicker, public Editor::IPanelUndoRedo
{
public:
    static constexpr auto kLayout = "Editor/UI/Humanoid.uxml";
    static constexpr auto kStyle = "Editor/UI/Humanoid.css";

    HumanoidPanel();
    ~HumanoidPanel() override;
    std::string_view SceneWorkspaceName() const override { return "Humanoid Edit"; }
    UIElement* SceneBottomToolbar() override { return m_Show ? m_Bottom.get() : nullptr; }
    UIElement* SceneViewportOverlay() override { return m_Show ? m_Stage.get() : nullptr; }
    void UpdateSceneTools(float delta) override;
    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }
    void SetOpenColorPickerWindow(OpenColorPickerWindowFn open) override { m_OpenPicker = std::move(open); }
    /// Loads a GLB or .humanoid project file directly; returns empty on success or an error message.
    std::string OpenFile(const std::filesystem::path& path, bool project = false);
    size_t GetSkinCount() const;
    std::vector<std::string> GetAnimationNames() const;

private:
    friend struct HumanoidPanelTestAccess;
    void BindTools();
    void ApplyNavOverlayMode(bool floating, bool save);
    void BindNavOverlayDrag();
    void ResetPreview(bool keepFace = false);
    void OpenDna();
    void SaveDna();
    void UpdateButtons();
    void Control(UIElement& fields, const std::string& name, float current, std::function<void(float)> change,
                 float low = 0.f, float high = 1.f, std::string_view icon = {});
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void Refresh();
    void Open(bool project = false);
    void AddOutput(UIElement& fields);
    bool m_Output = false;
    glm::vec3 m_BodyOffset{};
    bool m_ExportFaceClip = false, m_LiveDNA = false;
    CharacterDocument SceneExport(const CharacterDocument* body = nullptr) const;
    std::array<bool, 4> m_Clips{true, false, false, false};
    void Save(bool create = false);
    void Status(const std::string& message);
    void AddPresets(UIElement& fields);
    void ApplyFace(const std::filesystem::path& path);
    CharacterDocument BakeView(bool visibleOnly = false) const;
    nlohmann::json m_RestRotations;
    int m_DigitIndex = 0;
    bool m_IncludePose = true;
    size_t m_StrokeStart = 0;
    int m_SmoothBrush = 0;
    float m_SmoothStrength = .4f;
    void LoadDrawing();
    void AddDigits(UIElement& fields);
    void AddFeetWorkspace(UIElement& fields);
    void UpdateToeOutlineTexture();
    void EnsureShippedFootThumbnails();
    void AddFaces(UIElement& fields);
    void AddFaceWorkspace(UIElement& fields);
    void AddFaceShapeTab(UIElement& fields);
    void AddFaceFeaturesTab(UIElement& fields);
    void AddFaceOtherTabs(UIElement& fields);
    void UpdateTeethDiagramTexture();
    void EnsureShippedFaceThumbnails();
    void EnsureGarmentCatalogThumbnails();
    UIElement* AddPreviewCard(UIElement& grid, const std::string& resourceName, const std::string& label,
                              std::function<void()> onClick, bool twoCol = false, bool selected = false,
                              const std::string& rightBadge = {}, const std::string& imagePath = {});
    bool MatchesControlFilter(std::string_view label) const;
    void AddPattern(UIElement& fields);
    void AddImportedPattern(UIElement& fields);
    int m_SeamTarget = -1;
    Tailoring::EdgePair m_MeshEdge{1,4};
    void UpdatePattern();
    void AddClothControls(UIElement& fields);
    Tailoring::Outline m_CutPoints;
    Tailoring::EdgePair m_CutEdge{2,2}, m_Boundary{0,1};
    bool m_ReverseEdge = false;
    enum class DraftMode { Outline, Piece, Opening };
    DraftMode m_DraftMode = DraftMode::Outline;
    int m_CutLayer = -1;
    int m_DraftRow = -1, m_PanelSide = 0, m_OutfitTab = 0;
    bool m_Flow = false;
    void AddOutfit(UIElement& fields);
    void AddGroomBrushes(UIElement& fields);
    StrandGroom::Brush m_BrushMode = StrandGroom::Brush::Orbit;
    bool m_Painting = false;
    float m_GroomRadius = 24;
    uint32_t m_Accent = 0xffb358ca;
    void AddGaze(UIElement& fields);
    void UpdateGaze();
    int m_EyeMode = 0;
    float m_EyeTime = 0;
    bool m_Aiming = false;
    void ApplyJoint(size_t index, const glm::quat& q, bool mirror);
    JointPoseAngles m_JointAngles;
    std::optional<CharacterPreview::JointHandle> m_JointDrag;
    bool m_Twist = false;
    void SetPose(int index, float strength, bool correct);
    void AddPose(UIElement& fields);
    void AddFacePlayback(UIElement& fields);
    void AddAnimation(UIElement& fields);
    void AddDynamics(UIElement& fields);
    void AddMorphs(UIElement& fields);
    void AddMaterials(UIElement& fields);

    OpenColorPickerWindowFn m_OpenPicker;
    size_t m_Skin = 0, m_JointPage = 0;
    std::string m_JointFilter;
    // Destroy the player before unloading the module that owns its destructor.
    NativeScripting::UserModuleHandle m_FaceModule;
    std::unique_ptr<void, DestroyPlayer> m_Player{nullptr, nullptr};
    PosePlayer m_Sample = nullptr;
    CharacterPreview m_View;
    Editor::UndoRedoService* m_Undo = nullptr;
    std::unique_ptr<UIElement> m_Bottom, m_Stage;
    Rendering::TextureHandle m_Texture{};
    std::string m_TextureName;
    Rendering::TextureHandle m_TeethTexture{};
    std::string m_TeethTextureName;
    std::array<Rendering::TextureHandle, 4> m_ShippedFaceThumbs{};
    std::array<std::string, 4> m_ShippedFaceThumbNames{};
    int m_FaceTab = 0;        // Shape, Precision, Transform, Sculpt, Blend, Features, Expression, Measure
    int m_FaceFeatureTab = 0; // Teeth, Eyelashes
    int m_FaceRegion = 0;     // Skeleton, Tissue, Brow shape, Eyes & lids, Brows, Lips
    bool m_IncludeSavedLighting = false;
    std::string m_ControlFilter;
    std::array<float, 4> m_FaceBlendWeights{1.f, 0.f, 0.f, 0.f};
    int m_TeethDragHandle = -1;
    float m_TeethDragStart = 0.f;
    float m_TeethDragValue = 0.f;
    int m_FeetTab = 0; // Shape, Pose, Measure
    Rendering::TextureHandle m_ToeOutlineTexture{};
    std::string m_ToeOutlineTextureName;
    std::array<Rendering::TextureHandle, 4> m_ShippedFootThumbs{};
    std::array<std::string, 4> m_ShippedFootThumbNames{};
    std::array<Rendering::TextureHandle, 8> m_GarmentCatalogThumbs{};
    std::array<std::string, 8> m_GarmentCatalogThumbNames{};
    std::string m_FaceThumbModelKey;
    int m_ClothingView = 0; // 0 = Outfit, 1 = Library
    GarmentToolMode m_GarmentTool = GarmentToolMode::Select;
    bool m_GarmentPulling = false;
    int m_ActivePullPin = -1;
    int m_ToeDragIndex = -1;
    float m_ToeDragStartY = 0.f;
    float m_ToeDragStartMm = 0.f;
    bool m_Show = true, m_Dirty = true, m_Play = false, m_Turn = false, m_Mirror = false, m_ViewSettings = false;
    bool m_Dragging = false, m_Panning = false, m_Find = false, m_Expanded = false;
    bool m_FloatingNav = false;
    struct NavOverlayDragState
    {
        bool Pressed = false;
        bool Active = false;
        bool SuppressClick = false;
        float StartMouseX = 0.0f;
        float StartMouseY = 0.0f;
        float StartOverlayX = 0.0f;
        float StartOverlayY = 0.0f;
    } m_NavOverlayDrag;
    bool m_SpacePanHold = false, m_SpacePanDragged = false;
    SceneViewCameraGesture m_CameraGesture;
    Navigation::Settings m_NavSettings;
    float m_Brush = .055f, m_Elapsed = 0;
    glm::vec2 m_Start{}, m_Last{}, m_LastWindow{};
    std::optional<glm::vec3> m_Hit;
    StarterSettings m_Settings;
    CharacterDocument m_Document;
    AuthoringHistory m_History;
#ifdef __APPLE__
    int m_DnaSetup = 0;
#endif
    bool m_CanRefit = false;
    bool m_Starter = true;
    std::string m_Page = "Body";
    std::string m_Name = "Starter";
    std::string m_ScrollPage;
    bool m_ScrollOutput = false;
    bool m_ScrollViewSettings = false;
};
}
