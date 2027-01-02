#pragma once

#include "UI/Controls/DraggableModal.h"
#include "Mathematics/Vector2.h"
#include "Panels/LucAiCanvas/SubtitleTrack.h"
#include "Types/FlatMap.h"
#include "Video/VideoPlayer.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Handle.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine::Rendering::RenderGraph { class RGFrame; }

namespace GameEngine
{

class UIManager;
class Button;
class Dropdown;
class INativeContextMenu;
class Label;
class TextField;

// Modal dialog that plays an .mp4 video file.
// The decoded frames are uploaded to a GPU texture each frame and displayed
// as an engine-named background-image ("video_player_frame") inside the modal.
//
// Usage:
//   modal->Open("/path/to/video.mp4");
//   modal->SetOnClose([](){ ... });
//   // call modal->Update(dt) each frame from the editor update loop
class VideoPlayerModal : public DraggableModal
{
public:
    VideoPlayerModal();
    ~VideoPlayerModal() override;

    void SetDevice(Rendering::IDevice* device)   { m_Device = device; }
    void SetUIManager(UIManager* uiManager)      { m_UIManager = uiManager; }

    // Open the modal and start playing the given file immediately.
    // If title is non-empty it overrides the filename-derived header text.
    // Loop repeats the movie; ordinary video previews default to a single play.
    void Open(const std::string& videoPath, const std::string& title = {}, bool loop = false);
    void Close();
    bool IsOpen() const { return m_Open && !m_Inline; }
    bool HasPlayback() const { return m_Open; }
    void Preview(const std::string& path, UIElement* image, Button* play, bool fullscreen, bool restart,
                 Label* inlineSubtitle = nullptr, const std::string& subtitleLang = {});
    void ScrubPreview(const std::string& path, UIElement* image, Button* play, float ratio,
                      Label* inlineSubtitle = nullptr, const std::string& subtitleLang = {},
                      bool triggerAudio = true);
    void SetSubtitleLanguage(const std::string& language);
    const std::string& GetSubtitleLanguage() const { return m_SubtitleLanguage; }
    void SetTakeRevisions(const std::vector<std::string>& paths);
    bool IsPlayingPath(const std::string& path) const { return m_Open && m_VideoPath == path && m_Player.IsPlaying(); }
    bool IsLoadedPath(const std::string& path) const { return m_Open && m_VideoPath == path && m_Player.IsLoaded(); }
    float GetCurrentTime() const { return m_Player.GetCurrentTime(); }
    float GetDuration() const { return m_Player.GetDuration(); }
    void Seek(float timeSeconds);

    struct ReviewStroke
    {
        std::vector<Mathematics::Vector2> Points; // normalized [0, 1] inside the video area
    };
    struct ReviewMarker
    {
        float Time = 0.0f;
        std::string Comment;
    };
    struct ReviewData
    {
        std::string Rating; // "", "good", or "bad"
        std::vector<ReviewStroke> ShotStrokes;
        FlatMap<int, std::vector<ReviewStroke>> FrameStrokes;
        std::vector<ReviewMarker> Markers;
    };
    static std::filesystem::path ReviewSidecarPath(const std::filesystem::path& videoPath);
    static ReviewData LoadReviewData(const std::filesystem::path& videoPath);
    static bool SaveReviewData(const std::filesystem::path& videoPath, const ReviewData& data);
    const ReviewData& GetReviewData() const { return m_Review; }

    // Decode the next frame and stage its pixels for upload. Call every frame
    // from the host update loop, before the render-graph frame is declared.
    void Update();

    // Declare the staged-frame upload copy inside the host's render-graph frame
    // and publish the texture for the UI to sample. Routing the copy through the
    // graph (rather than an out-of-band submit) lets the graph order it before
    // the UI samples the texture the same frame. Call after Update, once per
    // render-graph frame, while the frame is being declared.
    void TickRenderRG(Rendering::RenderGraph::RGFrame& frame);

    void SetOnClose(std::function<void()> cb) { m_OnClose = std::move(cb); }

private:
    struct RetiredTexture
    {
        Rendering::TextureHandle handle;
        Rendering::BufferHandle staging;
        int framesRemaining = 0;
    };
    struct FrameTextureSlot
    {
        Rendering::TextureHandle handle;
        Rendering::BufferHandle staging;
        size_t stagingSize = 0;
        bool uploaded = false; // texture holds a copied frame (ShaderResource)
    };

    void BuildUI();
    void TogglePlayback();
    void StopPlayback();
    void RevealVideoInFileManager() const;
    bool IsTitleTextHit(float x, float y) const;
    void SetFullscreen(bool fullscreen);
    void ToggleFullscreen();
    void TriggerFullscreenButton();
    void UpdateControlState();
    void ResetFrameTextureBinding();
    void ResetSplitFrameTextureBinding();
    void EnsureTexture(int w, int h, Video::VideoPixelFormat format);
    void EnsureSplitTexture(int w, int h, Video::VideoPixelFormat format);
    void RetireFrameTexture();
    void RetireSplitFrameTexture();
    void DrainRetiredTextures(bool force = false);
    void LoadReviewState(const std::string& videoPath);
    void PersistReviewState();
    void RefreshReviewControls();
    void RefreshMarkerTicks();
    void RefreshRevisionStrip();
    void OpenRevision(const std::string& path, bool splitSideB = false);
    void SetSplitMode(bool enabled);
    void SyncAnnotationOverlay();
    int CurrentFrameIndex() const;
    void HandleMarkerButton();
    void OpenMarkerCommentEditor(int markerIndex);
    void CloseMarkerCommentEditor();
    void SendToEditroom();
    // DraggableModal: the window rests flex-centred in the backdrop; the origin
    // is the position offset from that rest.
    void GetWindowOrigin(float& x, float& y) const override;
    void PlaceWindow(float x, float y) override;

    Rendering::IDevice* m_Device  = nullptr; // not owned
    UIManager*          m_UIManager = nullptr; // not owned

    Video::VideoPlayer m_Player;
    Video::VideoPlayer m_SplitPlayer;

    static constexpr size_t kFrameTextureRingSize = 3;
    std::array<FrameTextureSlot, kFrameTextureRingSize> m_FrameTextures{};
    std::array<FrameTextureSlot, kFrameTextureRingSize> m_SplitFrameTextures{};
    size_t m_FrameTextureCursor = 0;
    size_t m_SplitFrameTextureCursor = 0;
    int m_TextureW = 0;
    int m_TextureH = 0;
    int m_SplitTextureW = 0;
    int m_SplitTextureH = 0;
    Video::VideoPixelFormat m_TextureFormat = Video::VideoPixelFormat::RGBA8;
    Video::VideoPixelFormat m_SplitTextureFormat = Video::VideoPixelFormat::RGBA8;
    std::vector<RetiredTexture> m_RetiredTextures;

    // Slot staged this frame in Update, awaiting its render-graph copy pass.
    // kNoPendingUpload when nothing was decoded this frame.
    static constexpr size_t kNoPendingUpload = ~size_t{0};
    size_t m_PendingUploadSlot = kNoPendingUpload;
    uint32_t m_PendingUploadWidth = 0;
    uint32_t m_PendingUploadHeight = 0;
    size_t m_PendingUploadRowPitch = 0;
    size_t m_PendingSplitUploadSlot = kNoPendingUpload;
    uint32_t m_PendingSplitUploadWidth = 0;
    uint32_t m_PendingSplitUploadHeight = 0;
    size_t m_PendingSplitUploadRowPitch = 0;

    bool m_Open = false;
    bool m_Inline = false;
    WeakRef<UIElement> m_PreviewImage;
    WeakRef<Button> m_PreviewPlay;
    WeakRef<Label> m_PreviewSubtitle;
    std::optional<BackgroundImageSource> m_PreviousPreviewBg;
    void ReleasePreview();
    void LoadSubtitles(const std::string& path, const std::string& preferredLang);
    void RefreshSubtitleControls();
    void UpdateSubtitleText(float timeSeconds);
    void StepFrame(int deltaFrames);
    void JumpToStart();
    void PollGamepadInput();
    void RemoveRevision(const std::string& path);
    std::string m_Title;
    std::string m_VideoPath;
    std::string m_SplitVideoPath;
    std::vector<std::string> m_Revisions;
    Editor::LucAi::SubtitleTrackSet m_Subtitles;
    std::string m_SubtitleLanguage;
    ReviewData m_Review;

    // Child element pointers (not owned — UIElement tree owns them)
    UIElement* m_Backdrop   = nullptr;
    UIElement* m_Window     = nullptr;
    UIElement* m_RevisionsRow = nullptr;
    UIElement* m_VideoArea  = nullptr;
    UIElement* m_VideoAreaB = nullptr;
    UIElement* m_AnnotationOverlay = nullptr;
    Label*     m_TitleLabel = nullptr;
    Label*     m_SubtitleLabel = nullptr;
    Dropdown*  m_SubtitleLangDropdown = nullptr;
    Button*    m_PlayPause  = nullptr;
    Button*    m_StopBtn    = nullptr;
    Button*    m_LoopBtn    = nullptr;
    Button*    m_FullscreenBtn = nullptr;
    Button*    m_CloseBtn   = nullptr;
    Button*    m_GoodBtn    = nullptr;
    Button*    m_BadBtn     = nullptr;
    Button*    m_AnnotateBtn = nullptr;
    Button*    m_AnnotateScopeBtn = nullptr;
    Button*    m_AnnotateClearBtn = nullptr;
    Button*    m_AddMarkerBtn = nullptr;
    Button*    m_SplitBtn   = nullptr;
    Button*    m_EditroomBtn = nullptr;
    UIElement* m_SeekBar    = nullptr;
    UIElement* m_SeekFill   = nullptr;
    UIElement* m_SeekBarB   = nullptr;
    UIElement* m_SeekFillB  = nullptr;
    UIElement* m_MarkersLayer = nullptr;
    UIElement* m_MarkerCommentRow = nullptr;
    Label*     m_MarkerCommentTime = nullptr;
    TextField* m_MarkerCommentField = nullptr;
    Label*     m_TimeLabel  = nullptr;

    bool m_SeekDragging = false;
    bool m_SeekDraggingB = false;
    bool m_MarkerDragDown = false;
    bool m_MarkerDragged = false;
    int m_DraggingMarkerIndex = -1;
    float m_MarkerDragStartX = 0.0f;
    float m_MarkerDragStartY = 0.0f;
    bool m_VideoScrubDown = false;
    bool m_VideoScrubDragged = false;
    int m_VideoScrubSide = -1;
    float m_VideoScrubStartX = 0.0f;
    float m_VideoScrubStartTime = 0.0f;
    float m_LastSeekBarAudioTime = -1.0f;
    float m_LastSeekBarBAudioTime = -1.0f;
    float m_LastVideoScrubAudioTime = -1.0f;
    bool m_Fullscreen = false;
    bool m_SplitMode = false;
    bool m_AnnotateMode = false;
    bool m_AnnotateFrameScope = false; // false = Shot, true = Frame
    bool m_DrawingStroke = false;
    int m_EditingMarkerIndex = -1;
    int m_LastDisplayedFrame = -1;

    float m_WindowOffsetX = 0.0f;
    float m_WindowOffsetY = 0.0f;
    float m_PreFullscreenOffsetX = 0.0f;
    float m_PreFullscreenOffsetY = 0.0f;
    std::chrono::steady_clock::time_point m_LastVideoClickTime{};
    float m_LastVideoClickX = 0.0f;
    float m_LastVideoClickY = 0.0f;
    std::array<bool, 15> m_PrevGamepadButtons{};
    std::chrono::steady_clock::time_point m_LastGamepadPollTime{};

    std::function<void()> m_OnClose;
    std::unique_ptr<INativeContextMenu> m_ContextMenu;
};

} // namespace GameEngine
