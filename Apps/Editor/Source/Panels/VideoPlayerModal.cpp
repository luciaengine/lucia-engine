#include "Panels/LucAiCanvas/BoardAudioMedia.h"
#include "Panels/LucAiCanvas/BoardLayout.h"
#include "Panels/VideoPlayerModal.h"
#include "Types/PathUtils.h"

#include "Core/Engine.h"
#include "Editor/Assets/EditorAssetActions.h"
#include "EditorContextMenu/UIContextMenu.h"
#include "FileSystem/FileSystem.h"
#include "Input/InputSystem.h"
#include "Input/KeyCodes.h"
#include "Mathematics/Interpolation.h"
#include "MediaWorkspaces/MediaWorkspacePanel.h"
#include "Platform/Shell.h"
#include "Platform/SystemMetrics.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include "Rendering/Text/FontAtlas.h"
#include "Types/ParseNumber.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "UI/UIPrimitive.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace GameEngine
{

namespace
{
constexpr int kRetiredTextureFrames = 4;
constexpr float kReviewFrameRate = 30.0f;
constexpr float kMarkerSnapSeconds = 0.15f;
constexpr const char* kVideoPlayerFrameTextureName = "video_player_frame";
constexpr const char* kVideoPlayerSplitFrameTextureName = "video_player_frame_b";
constexpr const char* kLayoutAssetPath = "UI/controls/VideoPlayerModal/VideoPlayerModal.uxml";
constexpr const char* kStyleAssetPath = "UI/controls/VideoPlayerModal/VideoPlayerModal.css";

void TriggerScrubAudio(const std::string& path, const Video::VideoPlayer& player, float timeSeconds)
{
    if (!path.empty() && !player.IsPlaying() && !player.IsMuted())
        Editor::LucAi::BoardAudioPreviewPlayer::Get().ScrubAudio(PathFromUtf8(path), timeSeconds);
}
// The ids BuildUI requires. A layout that lacks one does not load.
constexpr std::array<std::string_view, 11> kRequiredIds = {
    "vpm-window",
    "vpm-header",
    "vpm-title",
    "vpm-close",
    "vpm-video-area",
    "vpm-seek-bar",
    "vpm-seek-fill",
    "vpm-time",
    "vpm-play-pause",
    "vpm-stop",
    "vpm-fullscreen",
};

Rendering::TextureFormat TextureFormatForVideo(Video::VideoPixelFormat format)
{
    return format == Video::VideoPixelFormat::BGRA8
        ? Rendering::TextureFormat::BGRA8_SRGB
        : Rendering::TextureFormat::RGBA8_SRGB;
}

std::string FormatTime(float seconds)
{
    if (seconds < 0.0f)
        seconds = 0.0f;
    const int total = static_cast<int>(seconds);
    const int m = total / 60;
    const int s = total % 60;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d:%02d", m, s);
    return buf;
}

std::string DisplayFileName(const std::string& path)
{
    const auto sep = path.find_last_of("/\\");
    return (sep == std::string::npos) ? path : path.substr(sep + 1);
}

class VideoAnnotationOverlay final : public UIElement
{
public:
    void SetSources(const VideoPlayerModal::ReviewData* data, int frameIndex)
    {
        m_Data = data;
        m_FrameIndex = frameIndex;
        MarkDirty(VisualDirty);
    }

    void OnGeneratePrimitives(UI::PrimitiveEmitContext& ctx, const ResolvedStyle&,
                              float x, float y, float w, float h) override
    {
        if (!m_Data || w <= 2.0f || h <= 2.0f)
            return;
        const float cs = ctx.ContentScale;
        auto drawStrokes = [&](const std::vector<VideoPlayerModal::ReviewStroke>& strokes,
                               uint32_t colorArgb, float thickness) {
            const uint32_t packed = UI::PackFromARGB(colorArgb);
            for (const auto& stroke : strokes)
            {
                if (stroke.Points.size() < 2)
                    continue;
                for (size_t i = 1; i < stroke.Points.size(); ++i)
                {
                    const auto& a = stroke.Points[i - 1];
                    const auto& b = stroke.Points[i];
                    ctx.Emit(UI::MakeLine((x + a.x * w) * cs, (y + a.y * h) * cs,
                                          (x + b.x * w) * cs, (y + b.y * h) * cs,
                                          thickness * cs, packed));
                }
            }
        };
        drawStrokes(m_Data->ShotStrokes, 0xEEFFB84Du, 2.5f);
        if (const auto* frameStrokes = m_Data->FrameStrokes.Find(m_FrameIndex))
            drawStrokes(*frameStrokes, 0xEEFF4D5Au, 2.5f);
    }

private:
    const VideoPlayerModal::ReviewData* m_Data = nullptr;
    int m_FrameIndex = 0;
};

} // namespace

std::filesystem::path VideoPlayerModal::ReviewSidecarPath(const std::filesystem::path& videoPath)
{
    if (videoPath.empty())
        return {};
    std::filesystem::path out = videoPath;
    out += ".annotations.json";
    return out;
}

VideoPlayerModal::ReviewData VideoPlayerModal::LoadReviewData(const std::filesystem::path& videoPath)
{
    ReviewData data;
    const auto sidecar = ReviewSidecarPath(videoPath);
    if (sidecar.empty())
        return data;
    std::ifstream in(sidecar, std::ios::binary);
    if (!in.is_open())
        return data;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto parsed = nlohmann::json::parse(text, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object())
        return data;
    if (parsed.contains("rating") && parsed["rating"].is_string())
        data.Rating = parsed["rating"].get<std::string>();
    auto readStrokes = [](const nlohmann::json& arr, std::vector<ReviewStroke>& out) {
        if (!arr.is_array())
            return;
        for (const auto& s : arr)
        {
            if (!s.is_array())
                continue;
            ReviewStroke stroke;
            for (const auto& pt : s)
            {
                if (pt.is_array() && pt.size() >= 2 && pt[0].is_number() && pt[1].is_number())
                    stroke.Points.push_back({Math::Clamp01(pt[0].get<float>()),
                                             Math::Clamp01(pt[1].get<float>())});
            }
            if (!stroke.Points.empty())
                out.push_back(std::move(stroke));
        }
    };
    if (parsed.contains("shot"))
        readStrokes(parsed["shot"], data.ShotStrokes);
    if (parsed.contains("frames") && parsed["frames"].is_object())
    {
        for (auto it = parsed["frames"].begin(); it != parsed["frames"].end(); ++it)
        {
            const auto parsedFrame = ParseInt(it.key());
            if (!parsedFrame.has_value())
                continue;
            const int frameIdx = static_cast<int>(*parsedFrame);
            std::vector<ReviewStroke> strokes;
            readStrokes(it.value(), strokes);
            if (!strokes.empty())
                data.FrameStrokes.InsertOrAssign(frameIdx, std::move(strokes));
        }
    }
    if (parsed.contains("markers") && parsed["markers"].is_array())
    {
        for (const auto& m : parsed["markers"])
        {
            if (!m.is_object() || !m.contains("time") || !m["time"].is_number())
                continue;
            ReviewMarker marker;
            marker.Time = std::max(0.0f, m["time"].get<float>());
            if (m.contains("comment") && m["comment"].is_string())
                marker.Comment = m["comment"].get<std::string>();
            data.Markers.push_back(std::move(marker));
        }
    }
    return data;
}

bool VideoPlayerModal::SaveReviewData(const std::filesystem::path& videoPath, const ReviewData& data)
{
    const auto sidecar = ReviewSidecarPath(videoPath);
    if (sidecar.empty())
        return false;
    auto writeStrokes = [](const std::vector<ReviewStroke>& strokes) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& stroke : strokes)
        {
            nlohmann::json pts = nlohmann::json::array();
            for (const auto& pt : stroke.Points)
                pts.push_back({pt.x, pt.y});
            arr.push_back(std::move(pts));
        }
        return arr;
    };
    nlohmann::json doc;
    doc["rating"] = data.Rating;
    doc["shot"] = writeStrokes(data.ShotStrokes);
    nlohmann::json frames = nlohmann::json::object();
    for (const auto& [frameIdx, strokes] : data.FrameStrokes)
    {
        if (!strokes.empty())
            frames[std::to_string(frameIdx)] = writeStrokes(strokes);
    }
    doc["frames"] = std::move(frames);
    nlohmann::json markers = nlohmann::json::array();
    for (const auto& m : data.Markers)
        markers.push_back({{"time", m.Time}, {"comment", m.Comment}});
    doc["markers"] = std::move(markers);
    return FileSystem::ReplaceFileContents(sidecar, doc.dump(2));
}

VideoPlayerModal::VideoPlayerModal()
{
    BuildUI();
}

VideoPlayerModal::~VideoPlayerModal()
{
    if (m_UIManager && m_UIManager->IsBeingDestroyed())
        m_UIManager = nullptr;
    if (m_Open)
        Close();
    RetireFrameTexture();
    RetireSplitFrameTexture();
    DrainRetiredTextures(true);
}

void VideoPlayerModal::BuildUI()
{
    AddClass("video-player-modal");
    SetOverlayLayer(OverlayLayer::BlockingDialog);
    RequestSubtreeStyleAssetPath(kStyleAssetPath, "editor");
    SetFocusable(true);
    RegisterEventHandler(kEventKeyDown, [this](UIEvent& e)
    {
        if (!m_Open)
            return;
        if (m_MarkerCommentRow && !m_MarkerCommentRow->HasClass("hidden"))
        {
            if (e.Key == Input::kKeyCode_Escape)
            {
                CloseMarkerCommentEditor();
                e.Stop();
            }
            return;
        }
        if (e.Key == Input::kKeyCode_Space || e.Key == Input::kKeyCode_Down)
        {
            TogglePlayback();
            e.Stop();
        }
        else if (e.Key == Input::kKeyCode_Left)
        {
            StepFrame(-1);
            e.Stop();
        }
        else if (e.Key == Input::kKeyCode_Right)
        {
            StepFrame(1);
            e.Stop();
        }
        else if (e.Key == Input::kKeyCode_Up)
        {
            JumpToStart();
            e.Stop();
        }
        else if (e.Key == Input::kKeyCode_Delete || e.Key == Input::kKeyCode_Backspace)
        {
            if (m_Revisions.size() > 1)
            {
                RemoveRevision(m_VideoPath);
                e.Stop();
            }
        }
        else if (e.Key == Input::kKeyCode_Escape)
        {
            if (m_Fullscreen)
                SetFullscreen(false);
            else
                Close();
            e.Stop();
        }
    });

    std::unique_ptr<UIElement> backdrop = Editor::ControlLayoutLoader::Load(kLayoutAssetPath, kRequiredIds);
    if (!backdrop)
        return;
    m_Backdrop = backdrop.get();
    m_Window = backdrop->FindById("vpm-window"_sid);

    // ── Header ──────────────────────────────────────────────────
    {
        BindDragHandle(backdrop->FindById("vpm-header"_sid));

        UIElement* titleElement = backdrop->FindById("vpm-title"_sid);
        m_TitleLabel = dynamic_cast<Label*>(titleElement);
        titleElement->SetTooltip("Reveal in file manager");
        titleElement->RegisterEventHandler(kEventMouseDown, [this](UIEvent& e)
        {
            if (e.Button != 0 || !m_Open)
                return;
            if (!IsTitleTextHit(e.X, e.Y))
                return;
            RevealVideoInFileManager();
            e.Stop();
        });

        m_RevisionsRow = backdrop->FindById("vpm-revisions"_sid);

        UIElement* closeButton = backdrop->FindById("vpm-close"_sid);
        m_CloseBtn = dynamic_cast<Button*>(closeButton);
        closeButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Close(); });
    }

    // ── Video area ───────────────────────────────────────────────
    {
        m_VideoArea = backdrop->FindById("vpm-video-area"_sid);
        m_VideoArea->SetId("VideoPlayerVideoArea");
        m_VideoAreaB = backdrop->FindById("vpm-video-area-b"_sid);
        m_SubtitleLabel = dynamic_cast<Label*>(backdrop->FindById("vpm-subtitle"_sid));
        m_VideoArea->Style()
            .Set(Style::BackgroundImage, BackgroundImageSource::Resource(kVideoPlayerFrameTextureName))
            .Set(Style::BackgroundSize, BackgroundSizeValue{BackgroundSizeMode::Contain});
        if (m_VideoAreaB)
        {
            m_VideoAreaB->Style()
                .Set(Style::BackgroundImage, BackgroundImageSource::Resource(kVideoPlayerSplitFrameTextureName))
                .Set(Style::BackgroundSize, BackgroundSizeValue{BackgroundSizeMode::Contain});
        }

        auto overlay = std::make_unique<VideoAnnotationOverlay>();
        overlay->Style()
            .Set(Style::Position, PositionType::Absolute)
            .Set(Style::PositionLeft, StyleLength::Px(0.0f))
            .Set(Style::PositionTop, StyleLength::Px(0.0f))
            .Set(Style::PositionRight, StyleLength::Px(0.0f))
            .Set(Style::PositionBottom, StyleLength::Px(0.0f))
            .Set(Style::PointerEvents, false);
        m_AnnotationOverlay = Editor::LucAi::BoardLayout::Mount(*m_VideoArea, std::move(overlay));

        auto toNorm = [this](float x, float y) -> Mathematics::Vector2 {
            const float w = std::max(1.0f, m_VideoArea->GetLayoutWidth());
            const float h = std::max(1.0f, m_VideoArea->GetLayoutHeight());
            return {Math::Clamp01((x - m_VideoArea->GetLayoutX()) / w),
                    Math::Clamp01((y - m_VideoArea->GetLayoutY()) / h)};
        };

        auto playerForSide = [this](int side) -> Video::VideoPlayer& {
            return (side == 1 && m_SplitMode) ? m_SplitPlayer : m_Player;
        };
        auto focusSplitAudio = [this](int side) {
            if (!m_SplitMode)
                return;
            m_Player.SetMuted(side != 0);
            m_SplitPlayer.SetMuted(side != 1);
        };
        auto toggleSidePlayback = [this, playerForSide, focusSplitAudio](int side) {
            Video::VideoPlayer& target = playerForSide(side);
            if (!target.IsLoaded())
                return;
            if (target.IsPlaying())
            {
                target.Pause();
            }
            else
            {
                const float dur = target.GetDuration();
                if (dur > 0.0f && target.GetCurrentTime() >= dur - 0.05f)
                    target.Seek(0.0f);
                Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
                focusSplitAudio(side);
                target.Play();
            }
            if (side == 0)
                UpdateControlState();
        };

        auto bindVideoArea = [this, toNorm, playerForSide, focusSplitAudio, toggleSidePlayback](UIElement* area, int side) {
            if (!area)
                return;
            area->RegisterEventHandler(kEventMouseDown, [this, area, side, toNorm, playerForSide, focusSplitAudio](UIEvent& e)
            {
                if (!m_Open || e.Button != 0)
                    return;

                if (side == 0 && m_AnnotateMode)
                {
                    m_DrawingStroke = true;
                    ReviewStroke stroke;
                    stroke.Points.push_back(toNorm(e.X, e.Y));
                    if (m_AnnotateFrameScope)
                    {
                        const int frameIdx = CurrentFrameIndex();
                        if (auto* existing = m_Review.FrameStrokes.Find(frameIdx))
                            existing->push_back(std::move(stroke));
                        else
                            m_Review.FrameStrokes.InsertOrAssign(frameIdx, std::vector<ReviewStroke>{std::move(stroke)});
                    }
                    else
                    {
                        m_Review.ShotStrokes.push_back(std::move(stroke));
                    }
                    SyncAnnotationOverlay();
                    e.Capture(area);
                    e.Stop();
                    return;
                }

                constexpr float kDoubleClickTolerancePx = 12.0f;
                const auto now = std::chrono::steady_clock::now();
                const auto elapsed = now - m_LastVideoClickTime;
                const bool isDoubleClick =
                    elapsed >= std::chrono::steady_clock::duration::zero() &&
                    elapsed < GameEngine::Platform::GetDoubleClickInterval() &&
                    std::abs(e.X - m_LastVideoClickX) <= kDoubleClickTolerancePx &&
                    std::abs(e.Y - m_LastVideoClickY) <= kDoubleClickTolerancePx;

                m_LastVideoClickTime = now;
                m_LastVideoClickX = e.X;
                m_LastVideoClickY = e.Y;

                if (isDoubleClick)
                {
                    m_VideoScrubDown = false;
                    m_VideoScrubDragged = false;
                    m_VideoScrubSide = -1;
                    ToggleFullscreen();
                    m_LastVideoClickTime = {};
                    e.Stop();
                    return;
                }

                if (m_UIManager)
                    m_UIManager->FocusElement(this);
                focusSplitAudio(side);
                Video::VideoPlayer& target = playerForSide(side);
                m_VideoScrubDown = true;
                m_VideoScrubDragged = false;
                m_VideoScrubSide = side;
                m_VideoScrubStartX = e.X;
                m_VideoScrubStartTime = target.GetCurrentTime();
                e.Capture(area);
                e.Stop();
            });
            area->RegisterEventHandler(kEventMouseMove, [this, area, side, toNorm, playerForSide](UIEvent& e)
            {
                if (!m_Open)
                    return;
                if (side == 0 && m_DrawingStroke)
                {
                    const auto pt = toNorm(e.X, e.Y);
                    auto appendPt = [&](std::vector<ReviewStroke>& list) {
                        if (list.empty())
                            return;
                        auto& pts = list.back().Points;
                        if (pts.empty() || std::hypot(pts.back().x - pt.x, pts.back().y - pt.y) > 0.002f)
                            pts.push_back(pt);
                    };
                    if (m_AnnotateFrameScope)
                    {
                        if (auto* existing = m_Review.FrameStrokes.Find(CurrentFrameIndex()))
                            appendPt(*existing);
                    }
                    else
                    {
                        appendPt(m_Review.ShotStrokes);
                    }
                    SyncAnnotationOverlay();
                    e.Stop();
                    return;
                }
                Video::VideoPlayer& target = playerForSide(side);
                if (!m_VideoScrubDown || m_VideoScrubSide != side || !target.IsLoaded())
                    return;
                const float dx = e.X - m_VideoScrubStartX;
                if (!m_VideoScrubDragged && std::abs(dx) < 4.0f)
                    return;
                if (!m_VideoScrubDragged)
                {
                    m_VideoScrubDragged = true;
                    m_LastVideoClickTime = {};
                    if (target.IsPlaying())
                        target.Pause();
                }
                const float duration = std::max(0.0f, target.GetDuration());
                const float areaW = std::max(1.0f, area->GetLayoutWidth());
                if (duration <= 0.0f)
                    return;
                const float targetTime = std::clamp(m_VideoScrubStartTime + (dx / areaW) * duration, 0.0f, duration);
                target.Seek(targetTime);
                if (m_LastVideoScrubAudioTime < 0.0f ||
                    std::abs(targetTime - m_LastVideoScrubAudioTime) >= 0.005f)
                {
                    TriggerScrubAudio(side == 1 ? m_SplitVideoPath : m_VideoPath, target, targetTime);
                    m_LastVideoScrubAudioTime = targetTime;
                }
                if (side == 0)
                {
                    if (m_SeekFill)
                        m_SeekFill->Style().Set(Style::Width, StyleLength::Percent(Math::Clamp01(targetTime / duration) * 100.0f));
                    if (m_TimeLabel)
                        m_TimeLabel->SetText(FormatTime(targetTime) + " / " + FormatTime(duration));
                    const int curFrame = static_cast<int>(targetTime * kReviewFrameRate);
                    if (curFrame != m_LastDisplayedFrame)
                    {
                        m_LastDisplayedFrame = curFrame;
                        SyncAnnotationOverlay();
                        UpdateSubtitleText(targetTime);
                    }
                }
                else if (m_SeekFillB)
                {
                    m_SeekFillB->Style().Set(Style::Width, StyleLength::Percent(Math::Clamp01(targetTime / duration) * 100.0f));
                }
                e.Stop();
            });
            area->RegisterEventHandler(kEventMouseUp, [this, side, toggleSidePlayback](UIEvent& e)
            {
                if (e.Button != 0)
                    return;
                if (side == 0 && m_DrawingStroke)
                {
                    m_DrawingStroke = false;
                    PersistReviewState();
                    e.Stop();
                    return;
                }
                if (!m_VideoScrubDown || m_VideoScrubSide != side)
                    return;
                const bool dragged = m_VideoScrubDragged;
                m_VideoScrubDown = false;
                m_VideoScrubDragged = false;
                m_VideoScrubSide = -1;
                m_LastVideoScrubAudioTime = -1.0f;
                Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
                if (!dragged && m_Open)
                {
                    if (m_SplitMode)
                        toggleSidePlayback(side);
                    else
                        TogglePlayback();
                }
                e.Stop();
            });
            area->RegisterEventHandler(kEventScroll, [this, side, playerForSide, focusSplitAudio](UIEvent& e)
            {
                Video::VideoPlayer& target = playerForSide(side);
                if (!m_Open || !target.IsLoaded())
                    return;
                const float wheel = e.ScrollY != 0.0f ? e.ScrollY : e.ScrollX;
                if (wheel == 0.0f)
                    return;
                focusSplitAudio(side);
                if (target.IsPlaying())
                    target.Pause();
                constexpr float kFrameStepSeconds = 1.0f / kReviewFrameRate;
                const float duration = std::max(0.0f, target.GetDuration());
                const float step = wheel > 0.0f ? kFrameStepSeconds : -kFrameStepSeconds;
                const float targetTime = std::clamp(target.GetCurrentTime() + step, 0.0f, duration);
                target.Seek(targetTime);
                TriggerScrubAudio(side == 1 ? m_SplitVideoPath : m_VideoPath, target, targetTime);
                if (side == 0)
                {
                    SyncAnnotationOverlay();
                    UpdateSubtitleText(targetTime);
                    UpdateControlState();
                }
                e.Stop();
            });
        };

        bindVideoArea(m_VideoArea, 0);
        bindVideoArea(m_VideoAreaB, 1);
    }

    // ── Seek bar + markers ───────────────────────────────────────
    {
        m_SeekBar = backdrop->FindById("vpm-seek-bar"_sid);
        m_SeekFill = backdrop->FindById("vpm-seek-fill"_sid);
        m_SeekBarB = backdrop->FindById("vpm-seek-bar-b"_sid);
        m_SeekFillB = backdrop->FindById("vpm-seek-fill-b"_sid);
        m_MarkersLayer = backdrop->FindById("vpm-markers"_sid);

        auto scrubSeekBar = [this](float pointerX, bool isMove) {
            if (!m_SeekBar || !m_Player.IsLoaded())
                return;
            const float barW = m_SeekBar->GetLayoutWidth();
            const float dur = m_Player.GetDuration();
            if (barW <= 0.0f || dur <= 0.0f)
                return;
            const float ratio = Math::Clamp01((pointerX - m_SeekBar->GetLayoutX()) / barW);
            const float targetTime = ratio * dur;
            if (!isMove)
            {
                if (m_Player.IsPlaying())
                    m_Player.Pause();
                if (m_SplitMode && m_SplitPlayer.IsLoaded() && m_SplitPlayer.IsPlaying())
                    m_SplitPlayer.Pause();
                Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
                m_LastSeekBarAudioTime = targetTime;
            }
            Seek(targetTime);
            if (isMove && (m_LastSeekBarAudioTime < 0.0f ||
                           std::abs(targetTime - m_LastSeekBarAudioTime) >= 0.005f))
            {
                TriggerScrubAudio(m_VideoPath, m_Player, targetTime);
                m_LastSeekBarAudioTime = targetTime;
            }
            if (m_SeekFill)
                m_SeekFill->Style().Set(Style::Width, StyleLength::Percent(ratio * 100.0f));
            if (m_TimeLabel)
                m_TimeLabel->SetText(FormatTime(targetTime) + " / " + FormatTime(dur));
            const int curFrame = static_cast<int>(targetTime * kReviewFrameRate);
            if (curFrame != m_LastDisplayedFrame)
            {
                m_LastDisplayedFrame = curFrame;
                SyncAnnotationOverlay();
                UpdateSubtitleText(targetTime);
            }
        };

        m_SeekBar->RegisterEventHandler(kEventMouseDown, [this, scrubSeekBar](UIEvent& e)
        {
            if (!m_Player.IsLoaded())
                return;
            if (e.Button == 1 && !m_Review.Markers.empty())
            {
                const float barW = m_SeekBar->GetLayoutWidth();
                const float dur = m_Player.GetDuration();
                if (barW > 0.0f && dur > 0.0f)
                {
                    const float targetTime = Math::Clamp01((e.X - m_SeekBar->GetLayoutX()) / barW) * dur;
                    size_t bestIdx = 0;
                    float bestDist = std::abs(m_Review.Markers[0].Time - targetTime);
                    for (size_t i = 1; i < m_Review.Markers.size(); ++i)
                    {
                        const float dist = std::abs(m_Review.Markers[i].Time - targetTime);
                        if (dist < bestDist)
                        {
                            bestDist = dist;
                            bestIdx = i;
                        }
                    }
                    m_DraggingMarkerIndex = static_cast<int>(bestIdx);
                    m_Review.Markers[bestIdx].Time = targetTime;
                    RefreshMarkerTicks();
                    e.Capture(m_SeekBar);
                    e.Stop();
                    return;
                }
            }
            if (e.Button != 0)
                return;
            m_SeekDragging = true;
            e.Capture(m_SeekBar);
            scrubSeekBar(e.X, false);
            e.Stop();
        });

        m_SeekBar->RegisterEventHandler(kEventMouseMove, [this, scrubSeekBar](UIEvent& e)
        {
            if (m_DraggingMarkerIndex >= 0 &&
                static_cast<size_t>(m_DraggingMarkerIndex) < m_Review.Markers.size())
            {
                const float barW = m_SeekBar->GetLayoutWidth();
                const float dur = m_Player.GetDuration();
                if (barW > 0.0f && dur > 0.0f)
                {
                    m_Review.Markers[static_cast<size_t>(m_DraggingMarkerIndex)].Time =
                        Math::Clamp01((e.X - m_SeekBar->GetLayoutX()) / barW) * dur;
                    RefreshMarkerTicks();
                }
                e.Stop();
                return;
            }
            if (!m_SeekDragging)
                return;
            scrubSeekBar(e.X, true);
            e.Stop();
        });

        m_SeekBar->RegisterEventHandler(kEventMouseUp, [this](UIEvent& e)
        {
            if (m_DraggingMarkerIndex >= 0)
            {
                m_DraggingMarkerIndex = -1;
                PersistReviewState();
                RefreshMarkerTicks();
                e.Stop();
                return;
            }
            m_SeekDragging = false;
            m_LastSeekBarAudioTime = -1.0f;
            Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
            e.Stop();
        });

        if (m_SeekBarB)
        {
            auto scrubSeekBarB = [this](float pointerX, bool isMove) {
                if (!m_SeekBarB || !m_SplitMode || !m_SplitPlayer.IsLoaded())
                    return;
                const float barW = m_SeekBarB->GetLayoutWidth();
                const float dur = m_SplitPlayer.GetDuration();
                if (barW <= 0.0f || dur <= 0.0f)
                    return;
                const float ratio = Math::Clamp01((pointerX - m_SeekBarB->GetLayoutX()) / barW);
                const float targetTime = ratio * dur;
                if (m_SplitPlayer.IsPlaying())
                    m_SplitPlayer.Pause();
                if (!isMove)
                {
                    Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
                    m_LastSeekBarBAudioTime = targetTime;
                }
                m_SplitPlayer.Seek(targetTime);
                if (isMove && (m_LastSeekBarBAudioTime < 0.0f ||
                               std::abs(targetTime - m_LastSeekBarBAudioTime) >= 0.005f))
                {
                    TriggerScrubAudio(m_SplitVideoPath, m_SplitPlayer, targetTime);
                    m_LastSeekBarBAudioTime = targetTime;
                }
                if (m_SeekFillB)
                    m_SeekFillB->Style().Set(Style::Width, StyleLength::Percent(ratio * 100.0f));
            };
            m_SeekBarB->RegisterEventHandler(kEventMouseDown, [this, scrubSeekBarB](UIEvent& e) {
                if (e.Button != 0 || !m_SplitMode || !m_SplitPlayer.IsLoaded())
                    return;
                m_Player.SetMuted(true);
                m_SplitPlayer.SetMuted(false);
                m_SeekDraggingB = true;
                e.Capture(m_SeekBarB);
                scrubSeekBarB(e.X, false);
                e.Stop();
            });
            m_SeekBarB->RegisterEventHandler(kEventMouseMove, [this, scrubSeekBarB](UIEvent& e) {
                if (!m_SeekDraggingB)
                    return;
                scrubSeekBarB(e.X, true);
                e.Stop();
            });
            m_SeekBarB->RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) {
                if (!m_SeekDraggingB)
                    return;
                m_SeekDraggingB = false;
                m_LastSeekBarBAudioTime = -1.0f;
                Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
                e.Stop();
            });
        }
    }

    // ── Marker comment editor row ────────────────────────────────
    {
        m_MarkerCommentRow = backdrop->FindById("vpm-marker-comment-row"_sid);
        m_MarkerCommentTime = dynamic_cast<Label*>(backdrop->FindById("vpm-marker-comment-time"_sid));
        m_MarkerCommentField = dynamic_cast<TextField*>(backdrop->FindById("vpm-marker-comment"_sid));
        if (auto* saveBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-marker-comment-save"_sid)))
        {
            saveBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
                if (m_EditingMarkerIndex >= 0 &&
                    static_cast<size_t>(m_EditingMarkerIndex) < m_Review.Markers.size() &&
                    m_MarkerCommentField)
                {
                    m_Review.Markers[static_cast<size_t>(m_EditingMarkerIndex)].Comment =
                        m_MarkerCommentField->GetValue();
                    PersistReviewState();
                    RefreshMarkerTicks();
                }
                CloseMarkerCommentEditor();
            });
        }
        if (auto* delBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-marker-comment-delete"_sid)))
        {
            delBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
                if (m_EditingMarkerIndex >= 0 &&
                    static_cast<size_t>(m_EditingMarkerIndex) < m_Review.Markers.size())
                {
                    m_Review.Markers.erase(m_Review.Markers.begin() + m_EditingMarkerIndex);
                    PersistReviewState();
                    RefreshMarkerTicks();
                }
                CloseMarkerCommentEditor();
            });
        }
        if (auto* closeBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-marker-comment-close"_sid)))
            closeBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { CloseMarkerCommentEditor(); });
    }

    // ── Controls row ─────────────────────────────────────────────
    {
        m_TimeLabel = dynamic_cast<Label*>(backdrop->FindById("vpm-time"_sid));

        UIElement* stopButton = backdrop->FindById("vpm-stop"_sid);
        m_StopBtn = dynamic_cast<Button*>(stopButton);
        stopButton->SetTooltip("Stop");
        stopButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { StopPlayback(); });

        UIElement* playPauseButton = backdrop->FindById("vpm-play-pause"_sid);
        m_PlayPause = dynamic_cast<Button*>(playPauseButton);
        playPauseButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { TogglePlayback(); });

        m_LoopBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-loop"_sid));
        if (m_LoopBtn)
        {
            m_LoopBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
                const bool nextLoop = !m_Player.IsLooping();
                m_Player.SetLoop(nextLoop);
                if (m_SplitMode && m_SplitPlayer.IsLoaded())
                    m_SplitPlayer.SetLoop(nextLoop);
                UpdateControlState();
            });
        }

        m_GoodBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-take-good"_sid));
        if (m_GoodBtn)
        {
            m_GoodBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
                m_Review.Rating = (m_Review.Rating == "good") ? std::string{} : std::string("good");
                PersistReviewState();
                RefreshReviewControls();
            });
        }
        m_BadBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-take-bad"_sid));
        if (m_BadBtn)
        {
            m_BadBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
                m_Review.Rating = (m_Review.Rating == "bad") ? std::string{} : std::string("bad");
                PersistReviewState();
                RefreshReviewControls();
            });
        }
        m_AnnotateBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-annotate"_sid));
        if (m_AnnotateBtn)
        {
            m_AnnotateBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
                m_AnnotateMode = !m_AnnotateMode;
                RefreshReviewControls();
            });
        }
        m_AnnotateScopeBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-annotate-scope"_sid));
        if (m_AnnotateScopeBtn)
        {
            m_AnnotateScopeBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
                m_AnnotateFrameScope = !m_AnnotateFrameScope;
                RefreshReviewControls();
            });
        }
        m_AnnotateClearBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-annotate-clear"_sid));
        if (m_AnnotateClearBtn)
        {
            m_AnnotateClearBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
                if (m_AnnotateFrameScope)
                    m_Review.FrameStrokes.Erase(CurrentFrameIndex());
                else
                    m_Review.ShotStrokes.clear();
                PersistReviewState();
                SyncAnnotationOverlay();
            });
        }
        m_AddMarkerBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-add-marker"_sid));
        if (m_AddMarkerBtn)
        {
            m_AddMarkerBtn->SetTooltip("Click to mark at playhead (press again to comment), or drag onto the timeline");
            m_AddMarkerBtn->RegisterEventHandler(kEventMouseDown, [this](UIEvent& e) {
                if (!m_Open || e.Button != 0)
                    return;
                m_MarkerDragDown = true;
                m_MarkerDragged = false;
                m_MarkerDragStartX = e.X;
                m_MarkerDragStartY = e.Y;
                e.Capture(m_AddMarkerBtn);
                e.Stop();
            });
            m_AddMarkerBtn->RegisterEventHandler(kEventMouseMove, [this](UIEvent& e) {
                if (!m_MarkerDragDown)
                    return;
                if (!m_MarkerDragged && std::hypot(e.X - m_MarkerDragStartX, e.Y - m_MarkerDragStartY) >= 4.0f)
                    m_MarkerDragged = true;
                if (m_MarkerDragged && m_SeekBar && m_Player.IsLoaded())
                {
                    const float barW = m_SeekBar->GetLayoutWidth();
                    if (barW > 0.0f)
                    {
                        const float ratio = Math::Clamp01((e.X - m_SeekBar->GetLayoutX()) / barW);
                        if (m_SeekFill)
                            m_SeekFill->Style().Set(Style::Width, StyleLength::Percent(ratio * 100.0f));
                    }
                }
                e.Stop();
            });
            m_AddMarkerBtn->RegisterEventHandler(kEventMouseUp, [this](UIEvent& e) {
                if (e.Button != 0 || !m_MarkerDragDown)
                    return;
                const bool dragged = m_MarkerDragged;
                m_MarkerDragDown = false;
                m_MarkerDragged = false;
                if (!dragged)
                {
                    HandleMarkerButton();
                }
                else if (m_Open && m_SeekBar && m_Player.IsLoaded())
                {
                    const float barX = m_SeekBar->GetLayoutX();
                    const float barW = m_SeekBar->GetLayoutWidth();
                    const float dur = m_Player.GetDuration();
                    const float areaTop = m_VideoArea ? m_VideoArea->GetLayoutY() : m_SeekBar->GetLayoutY() - 40.0f;
                    if (barW > 0.0f && dur > 0.0f && e.X >= barX && e.X <= barX + barW && e.Y >= areaTop)
                    {
                        const float ratio = Math::Clamp01((e.X - barX) / barW);
                        const float dropTime = ratio * dur;
                        Seek(dropTime);
                        m_Review.Markers.push_back({dropTime, {}});
                        PersistReviewState();
                        RefreshMarkerTicks();
                        UpdateSubtitleText(dropTime);
                        UpdateControlState();
                    }
                }
                e.Stop();
            });
        }
        m_SplitBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-split"_sid));
        if (m_SplitBtn)
            m_SplitBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { SetSplitMode(!m_SplitMode); });
        m_EditroomBtn = dynamic_cast<Button*>(backdrop->FindById("vpm-send-editroom"_sid));
        if (m_EditroomBtn)
            m_EditroomBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { SendToEditroom(); });

        m_SubtitleLangDropdown = dynamic_cast<Dropdown*>(backdrop->FindById("vpm-subtitle-lang"_sid));
        if (m_SubtitleLangDropdown)
        {
            m_SubtitleLangDropdown->SetAutoWidthPopup(true);
            m_SubtitleLangDropdown->SetOnValueChanged([this](const std::string& lang) {
                SetSubtitleLanguage(lang);
            });
        }

        UIElement* fullscreenButton = backdrop->FindById("vpm-fullscreen"_sid);
        m_FullscreenBtn = dynamic_cast<Button*>(fullscreenButton);
        fullscreenButton->SetTooltip("Fullscreen");
        fullscreenButton->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { ToggleFullscreen(); });
    }

    AddChild(std::move(backdrop));
    RefreshReviewControls();
}

void VideoPlayerModal::SetTakeRevisions(const std::vector<std::string>& paths)
{
    m_Revisions = paths;
    RefreshRevisionStrip();
    RefreshReviewControls();
}

int VideoPlayerModal::CurrentFrameIndex() const
{
    return std::max(0, static_cast<int>(std::lround(m_Player.GetCurrentTime() * kReviewFrameRate)));
}

void VideoPlayerModal::LoadReviewState(const std::string& videoPath)
{
    m_Review = LoadReviewData(std::filesystem::path(videoPath));
    m_EditingMarkerIndex = -1;
    CloseMarkerCommentEditor();
    RefreshReviewControls();
    RefreshMarkerTicks();
    SyncAnnotationOverlay();
}

void VideoPlayerModal::PersistReviewState()
{
    if (!m_VideoPath.empty())
        (void)SaveReviewData(std::filesystem::path(m_VideoPath), m_Review);
}

void VideoPlayerModal::SyncAnnotationOverlay()
{
    if (auto* overlay = static_cast<VideoAnnotationOverlay*>(m_AnnotationOverlay))
        overlay->SetSources(&m_Review, CurrentFrameIndex());
}

void VideoPlayerModal::RefreshReviewControls()
{
    auto setActive = [](Button* btn, bool active) {
        if (!btn)
            return;
        if (active)
            btn->AddClass("active");
        else
            btn->RemoveClass("active");
    };
    setActive(m_GoodBtn, m_Review.Rating == "good");
    setActive(m_BadBtn, m_Review.Rating == "bad");
    setActive(m_AnnotateBtn, m_AnnotateMode);
    setActive(m_SplitBtn, m_SplitMode);
    if (m_AnnotateScopeBtn)
    {
        m_AnnotateScopeBtn->SetText(m_AnnotateFrameScope ? "Frame" : "Shot");
        if (m_AnnotateMode)
            m_AnnotateScopeBtn->RemoveClass("hidden");
        else
            m_AnnotateScopeBtn->AddClass("hidden");
    }
    if (m_AnnotateClearBtn)
    {
        if (m_AnnotateMode)
            m_AnnotateClearBtn->RemoveClass("hidden");
        else
            m_AnnotateClearBtn->AddClass("hidden");
    }
    if (m_SplitBtn)
    {
        if (m_Revisions.size() >= 2)
            m_SplitBtn->RemoveClass("hidden");
        else
            m_SplitBtn->AddClass("hidden");
    }
}

void VideoPlayerModal::RefreshMarkerTicks()
{
    if (!m_MarkersLayer)
        return;
    m_MarkersLayer->RemoveAllChildren();
    const float dur = m_Player.GetDuration();
    if (dur <= 0.0f)
        return;
    for (size_t i = 0; i < m_Review.Markers.size(); ++i)
    {
        const auto& m = m_Review.Markers[i];
        const float pct = Math::Clamp01(m.Time / dur) * 100.0f;
        auto tick = std::make_unique<UIElement>();
        tick->AddClass("vpm-marker-tick");
        if (!m.Comment.empty())
            tick->AddClass("has-comment");
        tick->Style().Set(Style::PositionLeft, StyleLength::Percent(pct));
        std::string tip = FormatTime(m.Time);
        if (!m.Comment.empty())
            tip += " — " + m.Comment;
        else
            tip += " (click to add comment)";
        tick->SetTooltip(tip);
        const int idx = static_cast<int>(i);
        tick->RegisterEventHandler(kEventMouseDown, [this, idx, t = m.Time](UIEvent& e) {
            if (e.Button != 0)
                return;
            Seek(t);
            OpenMarkerCommentEditor(idx);
            e.Stop();
        });
        Editor::LucAi::BoardLayout::Mount(*m_MarkersLayer, std::move(tick));
    }
}

void VideoPlayerModal::HandleMarkerButton()
{
    if (!m_Open || !m_Player.IsLoaded())
        return;
    const float now = std::max(0.0f, m_Player.GetCurrentTime());
    for (size_t i = 0; i < m_Review.Markers.size(); ++i)
    {
        if (std::abs(m_Review.Markers[i].Time - now) <= kMarkerSnapSeconds)
        {
            OpenMarkerCommentEditor(static_cast<int>(i));
            return;
        }
    }
    m_Review.Markers.push_back({now, {}});
    PersistReviewState();
    RefreshMarkerTicks();
}

void VideoPlayerModal::OpenMarkerCommentEditor(int markerIndex)
{
    if (!m_MarkerCommentRow || markerIndex < 0 ||
        static_cast<size_t>(markerIndex) >= m_Review.Markers.size())
        return;
    m_EditingMarkerIndex = markerIndex;
    const auto& m = m_Review.Markers[static_cast<size_t>(markerIndex)];
    if (m_MarkerCommentTime)
        m_MarkerCommentTime->SetText(FormatTime(m.Time));
    if (m_MarkerCommentField)
        m_MarkerCommentField->SetValue(m.Comment);
    m_MarkerCommentRow->RemoveClass("hidden");
    if (auto* manager = GetOwnerManager(); manager && m_MarkerCommentField)
        manager->FocusElement(m_MarkerCommentField);
}

void VideoPlayerModal::CloseMarkerCommentEditor()
{
    m_EditingMarkerIndex = -1;
    if (m_MarkerCommentRow)
        m_MarkerCommentRow->AddClass("hidden");
}

void VideoPlayerModal::RemoveRevision(const std::string& path)
{
    if (m_Revisions.size() <= 1)
        return;
    const auto it = std::find(m_Revisions.begin(), m_Revisions.end(), path);
    if (it == m_Revisions.end())
        return;
    const size_t removedIdx = static_cast<size_t>(std::distance(m_Revisions.begin(), it));
    m_Revisions.erase(it);

    if (m_SplitMode && m_SplitVideoPath == path)
    {
        m_SplitVideoPath.clear();
        if (m_Revisions.size() < 2)
        {
            SetSplitMode(false);
        }
        else
        {
            for (const auto& rev : m_Revisions)
            {
                if (rev != m_VideoPath)
                {
                    OpenRevision(rev, true);
                    break;
                }
            }
        }
    }
    if (m_VideoPath == path && !m_Revisions.empty())
    {
        const size_t nextIdx = std::min(removedIdx, m_Revisions.size() - 1u);
        OpenRevision(m_Revisions[nextIdx], false);
    }
    RefreshRevisionStrip();
    RefreshReviewControls();
}

void VideoPlayerModal::RefreshRevisionStrip()
{
    if (!m_RevisionsRow)
        return;
    m_RevisionsRow->RemoveAllChildren();
    if (m_Revisions.size() < 2)
    {
        m_RevisionsRow->AddClass("hidden");
        return;
    }
    m_RevisionsRow->RemoveClass("hidden");
    for (size_t i = 0; i < m_Revisions.size(); ++i)
    {
        const std::string& path = m_Revisions[i];
        auto btn = std::make_unique<Button>();
        btn->AddClass("vpm-rev-thumb");
        if (path == m_VideoPath)
            btn->AddClass("active");
        else if (m_SplitMode && path == m_SplitVideoPath)
            btn->AddClass("active-b");
        btn->SetTooltip(DisplayFileName(path) + " (Click: select, Shift+Click: toggle right split, Right-click or Delete: remove)");
        btn->RegisterEventHandler(kEventAttachedToPanel, [target = btn.get(), file = std::filesystem::path(path)](UIEvent&) {
            if (const auto& show = Editor::GetEditorAssetActions().ShowThumbnail)
                show(*target, file, 128);
        });
        btn->RegisterEventHandler(kEventMouseDown, [this, path](UIEvent& e) {
            if (e.Button == 1)
            {
                auto* platform = m_UIManager ? m_UIManager->GetPlatform() : nullptr;
                auto* window = platform ? platform->GetNativeWindow() : nullptr;
                if (window && !m_ContextMenu)
                    m_ContextMenu = CreateContextMenu();
                if (window && m_ContextMenu)
                {
                    m_ContextMenu->Clear();
                    std::vector<std::function<void()>> actions;
                    if (m_Revisions.size() > 1)
                    {
                        actions.push_back([this, path] { RemoveRevision(path); });
                        m_ContextMenu->AddItem(0, "Remove from selection", static_cast<uint32_t>(actions.size()));
                    }
                    if (m_SplitMode && path == m_SplitVideoPath)
                    {
                        actions.push_back([this] { SetSplitMode(false); });
                        m_ContextMenu->AddItem(0, "Clear right split", static_cast<uint32_t>(actions.size()));
                    }
                    if (!actions.empty())
                    {
                        m_ContextMenu->SetCommandHandler([this, actions = std::move(actions)](uint32_t selected) {
                            if (selected > 0 && selected <= actions.size() && actions[selected - 1])
                                PostSafeAction(actions[selected - 1]);
                        });
                        m_ContextMenu->Show(window, static_cast<int>(e.X), static_cast<int>(e.Y));
                    }
                }
                e.Stop();
                return;
            }
            if (e.Button != 0)
                return;
            const bool rightSide = (e.Mods & Input::kModShift) != 0;
            if (rightSide)
            {
                if (m_SplitMode && path == m_SplitVideoPath)
                {
                    SetSplitMode(false);
                }
                else
                {
                    SetSplitMode(true);
                    OpenRevision(path, true);
                }
            }
            else
            {
                OpenRevision(path, false);
            }
            if (m_UIManager)
                m_UIManager->FocusElement(this);
            e.Stop();
        });
        Editor::LucAi::BoardLayout::Mount(*m_RevisionsRow, std::move(btn));
    }
}

void VideoPlayerModal::OpenRevision(const std::string& path, bool splitSideB)
{
    if (path.empty())
        return;
    if (splitSideB)
    {
        m_SplitVideoPath = path;
        m_SplitPlayer.Unload();
        m_SplitPlayer.Load(path);
        m_SplitPlayer.SetMuted(true);
        m_SplitPlayer.SetLoop(m_Player.IsLooping());
        m_SplitPlayer.Seek(m_Player.GetCurrentTime());
        if (m_Player.IsPlaying())
            m_SplitPlayer.Play();
        else
            m_SplitPlayer.Pause();
        RefreshRevisionStrip();
        return;
    }
    const float keepTime = m_Player.GetCurrentTime();
    const bool keepPlaying = m_Player.IsPlaying();
    const bool keepFullscreen = m_Fullscreen;
    Open(path, DisplayFileName(path), m_Player.IsLooping());
    if (keepTime > 0.0f)
        Seek(std::min(keepTime, std::max(0.0f, m_Player.GetDuration())));
    if (!keepPlaying)
        m_Player.Pause();
    SetFullscreen(keepFullscreen);
    RefreshRevisionStrip();
}

void VideoPlayerModal::SetSplitMode(bool enabled)
{
    if (enabled && m_Revisions.size() < 2)
        enabled = false;
    m_SplitMode = enabled;
    if (m_VideoAreaB)
    {
        if (enabled)
            m_VideoAreaB->RemoveClass("hidden");
        else
            m_VideoAreaB->AddClass("hidden");
    }
    if (m_SeekBarB)
    {
        if (enabled)
            m_SeekBarB->RemoveClass("hidden");
        else
            m_SeekBarB->AddClass("hidden");
    }
    if (enabled)
    {
        m_Player.SetMuted(false);
        if (m_SplitVideoPath.empty() || m_SplitVideoPath == m_VideoPath)
        {
            for (const auto& rev : m_Revisions)
            {
                if (rev != m_VideoPath)
                {
                    m_SplitVideoPath = rev;
                    break;
                }
            }
        }
        if (!m_SplitVideoPath.empty())
            OpenRevision(m_SplitVideoPath, true);
    }
    else
    {
        m_SeekDraggingB = false;
        m_VideoScrubDown = false;
        m_VideoScrubDragged = false;
        m_VideoScrubSide = -1;
        if (m_SeekFillB)
            m_SeekFillB->Style().Set(Style::Width, StyleLength::Percent(0.0f));
        m_Player.SetMuted(false);
        m_SplitPlayer.Stop();
        m_SplitPlayer.Unload();
        m_SplitVideoPath.clear();
        ResetSplitFrameTextureBinding();
    }
    RefreshReviewControls();
    RefreshRevisionStrip();
}

void VideoPlayerModal::SendToEditroom()
{
    if (m_VideoPath.empty())
        return;
    PersistReviewState();
    Editor::MediaWorkspacePanel::OpenInEditroom({std::filesystem::path(m_VideoPath)});
}

void VideoPlayerModal::ReleasePreview()
{
    if (auto* image = m_PreviewImage.Get())
    {
        if (m_PreviousPreviewBg.has_value())
            image->Style().Set(Style::BackgroundImage, *m_PreviousPreviewBg);
        else
            image->Style().Reset(Style::BackgroundImage);
    }
    m_PreviousPreviewBg.reset();
    if (auto* play = m_PreviewPlay.Get())
    {
        if (play->HasClass("icon-button"))
        {
            if (auto* icon = play->GetChildren().empty() ? nullptr : play->GetChildren().front().get())
            {
                icon->RemoveClass("lucai-icon-pause");
                icon->AddClass("lucai-icon-play");
            }
        }
        else
        {
            play->SetText("Play");
        }
    }
    if (auto* sub = m_PreviewSubtitle.Get())
    {
        sub->SetText({});
        sub->AddClass("hidden");
    }
    m_PreviewImage = {};
    m_PreviewPlay = {};
    m_PreviewSubtitle = {};
    m_Inline = false;
}

void VideoPlayerModal::LoadSubtitles(const std::string& path, const std::string& preferredLang)
{
    m_Subtitles = Editor::LucAi::LoadSubtitlesForMedia(std::filesystem::path(path), /*includeEmbedded=*/true);
    if (m_Subtitles.Empty())
    {
        m_SubtitleLanguage.clear();
    }
    else if (!preferredLang.empty() && (preferredLang == "off" || m_Subtitles.FindByLanguage(preferredLang)))
    {
        m_SubtitleLanguage = preferredLang;
    }
    else if (!m_SubtitleLanguage.empty() && (m_SubtitleLanguage == "off" || m_Subtitles.FindByLanguage(m_SubtitleLanguage)))
    {
    }
    else
    {
        m_SubtitleLanguage = m_Subtitles.Tracks.front().Language;
    }
    RefreshSubtitleControls();
    UpdateSubtitleText(m_Player.GetCurrentTime());
}

void VideoPlayerModal::RefreshSubtitleControls()
{
    if (!m_SubtitleLangDropdown)
        return;
    if (m_Subtitles.Empty())
    {
        m_SubtitleLangDropdown->AddClass("hidden");
        return;
    }
    std::vector<Dropdown::Option> options;
    options.push_back({.value = "off", .label = "CC Off"});
    int selected = 0;
    for (const auto& track : m_Subtitles.Tracks)
    {
        if (track.Language == m_SubtitleLanguage)
            selected = static_cast<int>(options.size());
        options.push_back({.value = track.Language, .label = track.Label});
    }
    m_SubtitleLangDropdown->SetOptions(options, selected);
    m_SubtitleLangDropdown->RemoveClass("hidden");
}

void VideoPlayerModal::SetSubtitleLanguage(const std::string& language)
{
    m_SubtitleLanguage = language;
    RefreshSubtitleControls();
    UpdateSubtitleText(m_Player.GetCurrentTime());
}

void VideoPlayerModal::UpdateSubtitleText(float timeSeconds)
{
    std::string cue;
    if (!m_Subtitles.Empty() && m_SubtitleLanguage != "off")
    {
        if (const auto* track = m_Subtitles.FindByLanguage(m_SubtitleLanguage))
            cue = std::string(Editor::LucAi::FindActiveCueText(*track, timeSeconds));
    }
    auto apply = [&cue](Label* label) {
        if (!label)
            return;
        if (cue.empty())
        {
            label->SetText({});
            label->AddClass("hidden");
        }
        else
        {
            label->SetText(cue);
            label->RemoveClass("hidden");
        }
    };
    apply(m_Inline ? nullptr : m_SubtitleLabel);
    apply(m_Inline ? m_PreviewSubtitle.Get() : nullptr);
}

void VideoPlayerModal::Preview(const std::string& path, UIElement* image, Button* play, bool fullscreen, bool restart,
                               Label* inlineSubtitle, const std::string& subtitleLang)
{
    const bool sameLoadedVideo = m_Open && path == m_VideoPath && m_Player.IsLoaded();
    if (!sameLoadedVideo)
    {
        if (m_Open)
            Close();
        m_OnClose = {};
        ResetFrameTextureBinding();
        m_VideoPath = path;
        m_Player.Load(path);
        if (!m_Player.IsLoaded())
        {
            m_VideoPath.clear();
            return;
        }
        m_Player.SetLoop(false);
        m_Player.SetMuted(false);
        Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
        m_Player.Play();
        m_Open = true;
        LoadSubtitles(path, subtitleLang);
        LoadReviewState(path);
    }
    else
    {
        if (!subtitleLang.empty())
            SetSubtitleLanguage(subtitleLang);
        if (restart || m_Player.GetCurrentTime() >= m_Player.GetDuration() - 0.05f)
        {
            Seek(0.0f);
            m_Player.Play();
        }
        else if (!fullscreen && m_Inline && m_PreviewImage.Get() == image)
        {
            TogglePlayback();
        }
    }

    if (fullscreen)
    {
        ReleasePreview();
        m_Title = DisplayFileName(path);
        if (m_TitleLabel)
            m_TitleLabel->SetText(m_Title);
        AddClass("visible");
        SetFullscreen(true);
        RefreshRevisionStrip();
        if (m_UIManager)
            m_UIManager->FocusElement(this);
    }
    else
    {
        m_Inline = true;
        m_PreviewImage = MakeWeakRef(image);
        m_PreviewPlay = MakeWeakRef(play);
        m_PreviewSubtitle = MakeWeakRef(inlineSubtitle);
        if (!sameLoadedVideo)
            m_PreviousPreviewBg = image ? image->Style().Get(Style::BackgroundImage) : std::nullopt;
        if (image)
            image->Style().Set(Style::BackgroundImage, BackgroundImageSource::Resource(kVideoPlayerFrameTextureName));
    }
    UpdateControlState();
}

void VideoPlayerModal::Seek(float timeSeconds)
{
    m_Player.Seek(timeSeconds);
    if (m_SplitMode && m_SplitPlayer.IsLoaded())
        m_SplitPlayer.Seek(timeSeconds);
    SyncAnnotationOverlay();
}

void VideoPlayerModal::Open(const std::string& videoPath, const std::string& title, bool loop)
{
    if (m_Inline)
        ReleasePreview();
    const bool wasOpen = m_Open;
    if (m_Open && videoPath == m_VideoPath && m_Player.IsLoaded())
    {
        m_Player.SetLoop(loop);
        AddClass("visible");
        UpdateControlState();
        return;
    }
    if (!wasOpen)
        ResetFrameTextureBinding();

    m_VideoPath = videoPath;
    m_Player.Unload();
    m_Player.SetLoop(false);
    m_Player.Load(videoPath);
    m_Player.SetLoop(loop);
    m_Player.SetMuted(false);
    Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
    m_Player.Play();
    m_Open = true;
    LoadSubtitles(videoPath, {});
    LoadReviewState(videoPath);
    if (!wasOpen)
    {
        PlaceWindow(0.0f, 0.0f);
        SetFullscreen(false);
    }

    if (!title.empty())
        m_Title = title;
    else
        m_Title = DisplayFileName(videoPath);
    if (m_TitleLabel)
        m_TitleLabel->SetText(m_Title);
    if (m_SeekFill)
        m_SeekFill->Style().Set(Style::Width, StyleLength::Percent(0.0f));

    AddClass("visible");
    RefreshRevisionStrip();
    if (m_UIManager)
    {
        PostSafeAction([this]()
        {
            if (UIManager* manager = GetOwnerManager())
                manager->FocusElement(this);
        });
    }

    UpdateControlState();
}

void VideoPlayerModal::Close()
{
    if (m_Inline)
        ReleasePreview();
    Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
    m_Open = false;
    m_SplitMode = false;
    m_AnnotateMode = false;
    m_DrawingStroke = false;
    m_MarkerDragDown = false;
    m_MarkerDragged = false;
    m_DraggingMarkerIndex = -1;
    m_VideoScrubDown = false;
    m_VideoScrubDragged = false;
    m_VideoScrubSide = -1;
    m_Player.SetMuted(false);
    CloseMarkerCommentEditor();
    SetFullscreen(false);
    m_Player.Stop();
    m_Player.Unload();
    m_SplitPlayer.Stop();
    m_SplitPlayer.Unload();
    m_VideoPath.clear();
    m_SplitVideoPath.clear();
    m_Title.clear();
    m_Subtitles = {};
    m_SubtitleLanguage.clear();
    m_Review = {};
    RefreshSubtitleControls();
    RefreshReviewControls();
    RefreshRevisionStrip();
    RefreshMarkerTicks();
    if (m_VideoAreaB)
        m_VideoAreaB->AddClass("hidden");
    if (m_SeekBarB)
        m_SeekBarB->AddClass("hidden");
    m_SeekDraggingB = false;
    if (m_SeekFillB)
        m_SeekFillB->Style().Set(Style::Width, StyleLength::Percent(0.0f));
    if (m_SubtitleLabel)
    {
        m_SubtitleLabel->SetText({});
        m_SubtitleLabel->AddClass("hidden");
    }
    m_LastVideoClickTime = {};
    if (m_TitleLabel)
        m_TitleLabel->SetText("Video");

    ResetFrameTextureBinding();
    ResetSplitFrameTextureBinding();
    RemoveClass("visible");

    if (m_OnClose)
        m_OnClose();
}

void VideoPlayerModal::ScrubPreview(const std::string& path, UIElement* image, Button* play, float ratio,
                                    Label* inlineSubtitle, const std::string& subtitleLang, bool triggerAudio)
{
    if (!m_Inline || m_PreviewImage.Get() != image || path != m_VideoPath)
    {
        if (m_Open)
            Close();
        m_OnClose = {};
        ResetFrameTextureBinding();
        m_VideoPath = path;
        m_Player.Load(path);
        if (!m_Player.IsLoaded())
        {
            m_VideoPath.clear();
            return;
        }
        m_Player.SetLoop(false);
        m_Player.Pause();
        m_Open = m_Inline = true;
        m_PreviewImage = MakeWeakRef(image);
        m_PreviewPlay = MakeWeakRef(play);
        m_PreviewSubtitle = MakeWeakRef(inlineSubtitle);
        m_PreviousPreviewBg = image ? image->Style().Get(Style::BackgroundImage) : std::nullopt;
        if (image)
            image->Style().Set(Style::BackgroundImage, BackgroundImageSource::Resource(kVideoPlayerFrameTextureName));
        LoadSubtitles(path, subtitleLang);
        LoadReviewState(path);
    }
    else
    {
        if (inlineSubtitle)
            m_PreviewSubtitle = MakeWeakRef(inlineSubtitle);
        if (play)
            m_PreviewPlay = MakeWeakRef(play);
        if (!subtitleLang.empty() && subtitleLang != m_SubtitleLanguage)
            SetSubtitleLanguage(subtitleLang);
    }
    const float targetTime = Math::Clamp01(ratio) * std::max(0.0f, m_Player.GetDuration());
    if (m_Player.IsPlaying())
        m_Player.Pause();
    Seek(targetTime);
    if (triggerAudio)
        TriggerScrubAudio(path, m_Player, targetTime);
    else
        Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
    UpdateSubtitleText(targetTime);
    if (!m_Inline)
        UpdateControlState();
}

void VideoPlayerModal::StepFrame(int deltaFrames)
{
    if (!m_Open || !m_Player.IsLoaded())
        return;
    if (m_Player.IsPlaying())
        m_Player.Pause();
    if (m_SplitMode && m_SplitPlayer.IsLoaded() && m_SplitPlayer.IsPlaying())
        m_SplitPlayer.Pause();
    constexpr float kFrameStepSeconds = 1.0f / kReviewFrameRate;
    const float duration = std::max(0.0f, m_Player.GetDuration());
    const float targetTime = std::clamp(m_Player.GetCurrentTime() + static_cast<float>(deltaFrames) * kFrameStepSeconds, 0.0f, duration);
    Seek(targetTime);
    TriggerScrubAudio(m_VideoPath, m_Player, targetTime);
    UpdateSubtitleText(targetTime);
    UpdateControlState();
}

void VideoPlayerModal::JumpToStart()
{
    if (!m_Open || !m_Player.IsLoaded())
        return;
    Seek(0.0f);
    UpdateSubtitleText(0.0f);
    UpdateControlState();
}

void VideoPlayerModal::PollGamepadInput()
{
    const auto now = std::chrono::steady_clock::now();
    float dt = 0.016f;
    if (m_LastGamepadPollTime != std::chrono::steady_clock::time_point{})
        dt = std::clamp(std::chrono::duration<float>(now - m_LastGamepadPollTime).count(), 0.0f, 0.1f);
    m_LastGamepadPollTime = now;

    if (!m_Open || m_Inline || !m_Player.IsLoaded() ||
        (m_MarkerCommentRow && !m_MarkerCommentRow->HasClass("hidden")))
    {
        m_PrevGamepadButtons.fill(false);
        return;
    }
    if (!EngineCore::GetInstance().IsInitialized())
        return;
    Input::InputSystem* input = EngineCore::GetInstance().GetInputSystem();
    if (!input || !input->IsGamepadConnected(0))
    {
        m_PrevGamepadButtons.fill(false);
        return;
    }

    auto pressed = [&](Input::GamepadButton btn) -> bool {
        const size_t idx = static_cast<size_t>(btn);
        if (idx >= m_PrevGamepadButtons.size())
            return false;
        const bool down = input->IsGamepadButtonDown(0, btn);
        const bool edge = down && !m_PrevGamepadButtons[idx];
        m_PrevGamepadButtons[idx] = down;
        return edge;
    };

    if (pressed(Input::GamepadButton::A) || pressed(Input::GamepadButton::DpadDown))
        TogglePlayback();
    if (pressed(Input::GamepadButton::B))
    {
        if (m_Fullscreen)
            SetFullscreen(false);
        else
            Close();
        return;
    }
    if (pressed(Input::GamepadButton::DpadLeft))
        StepFrame(-1);
    if (pressed(Input::GamepadButton::DpadRight))
        StepFrame(1);
    if (pressed(Input::GamepadButton::DpadUp))
        JumpToStart();
    if (pressed(Input::GamepadButton::X))
        HandleMarkerButton();
    if (pressed(Input::GamepadButton::Y))
        ToggleFullscreen();

    auto switchRev = [&](int step) {
        if (m_Revisions.size() < 2)
            return;
        size_t cur = 0;
        for (size_t i = 0; i < m_Revisions.size(); ++i)
        {
            if (m_Revisions[i] == m_VideoPath)
            {
                cur = i;
                break;
            }
        }
        const size_t next = step < 0
            ? (cur + m_Revisions.size() - 1u) % m_Revisions.size()
            : (cur + 1u) % m_Revisions.size();
        OpenRevision(m_Revisions[next], false);
    };
    if (pressed(Input::GamepadButton::LeftBumper))
        switchRev(-1);
    if (pressed(Input::GamepadButton::RightBumper))
        switchRev(1);

    const float stickX = input->GetGamepadAxis(0, Input::GamepadAxis::LeftX);
    const float triggerDelta = input->GetGamepadAxis(0, Input::GamepadAxis::RightTrigger) -
                               input->GetGamepadAxis(0, Input::GamepadAxis::LeftTrigger);
    float scrubAxis = 0.0f;
    if (std::abs(stickX) > 0.20f)
        scrubAxis = stickX;
    else if (std::abs(triggerDelta) > 0.15f)
        scrubAxis = triggerDelta;
    if (scrubAxis != 0.0f)
    {
        const float dur = std::max(0.0f, m_Player.GetDuration());
        if (dur > 0.0f)
        {
            if (m_Player.IsPlaying())
                m_Player.Pause();
            if (m_SplitMode && m_SplitPlayer.IsLoaded() && m_SplitPlayer.IsPlaying())
                m_SplitPlayer.Pause();
            const float target = std::clamp(m_Player.GetCurrentTime() + scrubAxis * std::max(1.0f, dur * 0.5f) * dt, 0.0f, dur);
            Seek(target);
            TriggerScrubAudio(m_VideoPath, m_Player, target);
            UpdateSubtitleText(target);
            UpdateControlState();
        }
    }
}

void VideoPlayerModal::Update()
{
    if (m_Inline && !m_PreviewImage.Get())
        Close();
    PollGamepadInput();
    if (auto* play = m_PreviewPlay.Get())
    {
        const bool playing = m_Player.IsPlaying();
        if (play->HasClass("icon-button"))
        {
            if (auto* icon = play->GetChildren().empty() ? nullptr : play->GetChildren().front().get())
            {
                if (playing)
                {
                    icon->RemoveClass("lucai-icon-play");
                    icon->AddClass("lucai-icon-pause");
                }
                else
                {
                    icon->RemoveClass("lucai-icon-pause");
                    icon->AddClass("lucai-icon-play");
                }
            }
        }
        else
        {
            play->SetText(playing ? "Pause" : "Play");
        }
    }
    DrainRetiredTextures();
    m_PendingUploadSlot = kNoPendingUpload;
    m_PendingSplitUploadSlot = kNoPendingUpload;

    if (!m_Open || !m_Player.IsLoaded())
        return;

    auto stageFrame = [&](Video::VideoPlayer& player,
                          std::array<FrameTextureSlot, kFrameTextureRingSize>& ring,
                          size_t& cursor, int& texW, int& texH,
                          Video::VideoPixelFormat& texFormat,
                          bool isSplit,
                          size_t& pendingSlot, uint32_t& pendingW,
                          uint32_t& pendingH, size_t& pendingPitch) {
        if (!player.PollNewFrame())
            return;
        const int w = player.GetWidth();
        const int h = player.GetHeight();
        if (w <= 0 || h <= 0)
            return;
        const Video::VideoPixelFormat fmt = player.GetFramePixelFormat();
        if (isSplit)
            EnsureSplitTexture(w, h, fmt);
        else
            EnsureTexture(w, h, fmt);
        auto& slot = ring[cursor];
        if (!slot.handle.IsValid() || !slot.staging.IsValid())
            return;
        const uint8_t* pixels = player.AcquireFramePointer();
        if (!pixels)
            return;
        const size_t pitch = static_cast<size_t>(w) * 4;
        m_Device->UpdateBuffer(slot.staging, 0, static_cast<size_t>(h) * pitch, pixels);
        pendingSlot = cursor;
        pendingW = static_cast<uint32_t>(w);
        pendingH = static_cast<uint32_t>(h);
        pendingPitch = pitch;
        cursor = (cursor + 1u) % ring.size();
    };

    stageFrame(m_Player, m_FrameTextures, m_FrameTextureCursor, m_TextureW, m_TextureH,
               m_TextureFormat, false, m_PendingUploadSlot, m_PendingUploadWidth,
               m_PendingUploadHeight, m_PendingUploadRowPitch);
    if (m_PendingUploadSlot != kNoPendingUpload)
    {
        if (auto* img = m_PreviewImage.Get())
            img->MarkDirty(UIElement::VisualDirty);
        if (m_VideoArea && !m_Inline)
            m_VideoArea->MarkDirty(UIElement::VisualDirty);
    }
    if (m_SplitMode && m_SplitPlayer.IsLoaded())
    {
        stageFrame(m_SplitPlayer, m_SplitFrameTextures, m_SplitFrameTextureCursor,
                   m_SplitTextureW, m_SplitTextureH, m_SplitTextureFormat, true,
                   m_PendingSplitUploadSlot, m_PendingSplitUploadWidth,
                   m_PendingSplitUploadHeight, m_PendingSplitUploadRowPitch);
        if (m_PendingSplitUploadSlot != kNoPendingUpload && m_VideoAreaB)
            m_VideoAreaB->MarkDirty(UIElement::VisualDirty);
    }

    const int curFrame = CurrentFrameIndex();
    if (curFrame != m_LastDisplayedFrame)
    {
        m_LastDisplayedFrame = curFrame;
        SyncAnnotationOverlay();
    }
    UpdateControlState();
}

void VideoPlayerModal::TickRenderRG(Rendering::RenderGraph::RGFrame& frame)
{
    if (!m_UIManager || !m_Device)
        return;

    auto publishRing = [&](const char* resourceName, const char* passPrefix,
                           std::array<FrameTextureSlot, kFrameTextureRingSize>& ring,
                           size_t cursor, Video::VideoPixelFormat texFormat,
                           size_t pendingSlot, uint32_t pendingW,
                           uint32_t pendingH, size_t pendingPitch) {
        size_t publishSlot = pendingSlot;
        if (publishSlot == kNoPendingUpload)
        {
            const size_t mostRecent = (cursor + ring.size() - 1u) % ring.size();
            if (!ring[mostRecent].uploaded)
                return;
            publishSlot = mostRecent;
        }
        FrameTextureSlot& slot = ring[publishSlot];
        if (!slot.handle.IsValid())
            return;
        const Rendering::TextureFormat format = TextureFormatForVideo(texFormat);
        const std::string texName = std::string(passPrefix) + std::to_string(publishSlot);
        if (pendingSlot != kNoPendingUpload && slot.staging.IsValid())
        {
            const Rendering::RenderGraph::RGTexture tex = frame.ImportExternalTexture(
                texName.c_str(), slot.handle,
                slot.uploaded ? Rendering::ResourceState::ShaderResource
                              : Rendering::ResourceState::Undefined,
                format);
            const Rendering::RenderGraph::RGBuffer staging =
                frame.ImportExternalBuffer((texName + ".Staging").c_str(), slot.staging);
            const Rendering::TextureHandle dstTex = slot.handle;
            const Rendering::BufferHandle srcBuf = slot.staging;
            frame.AddPass(
                passPrefix, Rendering::PassPhase::kOverlay,
                [&](Rendering::RenderGraph::RGPassBuilder& p) {
                    p.Read(staging, Rendering::RenderGraph::RGBufferRead::CopySrc);
                    p.Write(tex, Rendering::RenderGraph::RGTextureWrite::CopyDst);
                },
                [dstTex, srcBuf, pendingW, pendingH, pendingPitch](Rendering::RenderGraph::RGContext& ctx) {
                    ctx.Cmd->CopyBufferToTextureSubresource(srcBuf, dstTex, 0, 0, pendingW, pendingH, 0, pendingPitch);
                });
            slot.uploaded = true;
            m_UIManager->PublishExternalTextureRG(resourceName, frame, tex);
        }
        else
        {
            const Rendering::RenderGraph::RGTexture tex = frame.ImportExternalTexture(
                texName.c_str(), slot.handle, Rendering::ResourceState::ShaderResource, format);
            m_UIManager->PublishExternalTextureRG(resourceName, frame, tex);
        }
    };

    publishRing(kVideoPlayerFrameTextureName, "Editor.VideoPlayer.Slot",
                m_FrameTextures, m_FrameTextureCursor, m_TextureFormat,
                m_PendingUploadSlot, m_PendingUploadWidth,
                m_PendingUploadHeight, m_PendingUploadRowPitch);
    if (m_SplitMode)
    {
        publishRing(kVideoPlayerSplitFrameTextureName, "Editor.VideoPlayerB.Slot",
                    m_SplitFrameTextures, m_SplitFrameTextureCursor, m_SplitTextureFormat,
                    m_PendingSplitUploadSlot, m_PendingSplitUploadWidth,
                    m_PendingSplitUploadHeight, m_PendingSplitUploadRowPitch);
    }
}

void VideoPlayerModal::TogglePlayback()
{
    if (!m_Open || !m_Player.IsLoaded())
        return;

    if (m_Player.IsPlaying())
    {
        m_Player.Pause();
        if (m_SplitMode && m_SplitPlayer.IsLoaded())
            m_SplitPlayer.Pause();
    }
    else
    {
        const float dur = m_Player.GetDuration();
        if (dur > 0.0f && m_Player.GetCurrentTime() >= dur - 0.05f)
        {
            Seek(0.0f);
        }
        Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
        m_Player.Play();
        if (m_SplitMode && m_SplitPlayer.IsLoaded())
            m_SplitPlayer.Play();
    }

    UpdateControlState();
}

void VideoPlayerModal::StopPlayback()
{
    if (!m_Open || !m_Player.IsLoaded())
        return;

    m_Player.Pause();
    Editor::LucAi::BoardAudioPreviewPlayer::Get().StopScrubAudio();
    if (m_SplitMode && m_SplitPlayer.IsLoaded())
        m_SplitPlayer.Pause();
    Seek(0.0f);
    UpdateControlState();
}

void VideoPlayerModal::RevealVideoInFileManager() const
{
    if (m_VideoPath.empty())
        return;
    Platform::ShowInFileManager(std::filesystem::path(m_VideoPath));
}

bool VideoPlayerModal::IsTitleTextHit(float x, float y) const
{
    if (!m_TitleLabel)
        return false;

    const float labelX = m_TitleLabel->GetLayoutX();
    const float labelY = m_TitleLabel->GetLayoutY();
    const float labelW = m_TitleLabel->GetLayoutWidth();
    const float labelH = m_TitleLabel->GetLayoutHeight();
    if (x < labelX || y < labelY || x >= labelX + labelW || y >= labelY + labelH)
        return false;

    float textW = 0.0f;
    if (m_UIManager)
    {
        const ResolvedStyle& style = m_TitleLabel->GetResolvedStyle();
        if (auto* font = m_UIManager->ResolveFontForStyle(style))
        {
            const float scale = std::max(0.01f, m_UIManager->GetContentScale());
            const float pixelSize = std::max(1.0f, style.Visual.FontSize * scale);
            textW = font->MeasureUtf8(m_TitleLabel->GetText(), pixelSize).width / scale;
        }
    }

    if (textW <= 0.0f)
    {
        const float fontSize = std::max(1.0f, m_TitleLabel->GetResolvedStyle().Visual.FontSize);
        textW = static_cast<float>(m_TitleLabel->GetText().size()) * fontSize * 0.6f;
    }

    constexpr float kHitSlopPx = 4.0f;
    const float titleHitW = std::min(labelW, textW + kHitSlopPx);
    return x < labelX + titleHitW;
}

void VideoPlayerModal::SetFullscreen(bool fullscreen)
{
    if (m_Fullscreen == fullscreen)
        return;

    m_Fullscreen = fullscreen;
    m_VideoScrubDown = false;
    m_VideoScrubDragged = false;
    m_VideoScrubSide = -1;
    if (fullscreen)
    {
        m_PreFullscreenOffsetX = m_WindowOffsetX;
        m_PreFullscreenOffsetY = m_WindowOffsetY;
        SetWindowDragEnabled(false);
        PlaceWindow(0.0f, 0.0f);
    }
    else
    {
        SetWindowDragEnabled(true);
        PlaceWindow(m_PreFullscreenOffsetX, m_PreFullscreenOffsetY);
    }
    if (m_Window)
    {
        if (fullscreen)
            m_Window->AddClass("fullscreen");
        else
            m_Window->RemoveClass("fullscreen");
        m_Window->MarkDirty(UIElement::LayoutDirty | UIElement::StyleDirty | UIElement::VisualDirty);
    }
    if (m_VideoArea)
    {
        m_VideoArea->Style().Set(Style::BackgroundImage, BackgroundImageSource::Resource(kVideoPlayerFrameTextureName));
        m_VideoArea->MarkDirty(UIElement::LayoutDirty | UIElement::StyleDirty | UIElement::VisualDirty);
    }
    if (m_VideoAreaB && m_SplitMode)
    {
        m_VideoAreaB->Style().Set(Style::BackgroundImage, BackgroundImageSource::Resource(kVideoPlayerSplitFrameTextureName));
        m_VideoAreaB->MarkDirty(UIElement::LayoutDirty | UIElement::StyleDirty | UIElement::VisualDirty);
    }
    if (m_FullscreenBtn)
    {
        if (fullscreen)
            m_FullscreenBtn->AddClass("pressed");
        else
            m_FullscreenBtn->RemoveClass("pressed");
        m_FullscreenBtn->SetTooltip(fullscreen ? "Exit fullscreen" : "Fullscreen");
    }
}

void VideoPlayerModal::ToggleFullscreen()
{
    SetFullscreen(!m_Fullscreen);
}

void VideoPlayerModal::TriggerFullscreenButton()
{
    if (m_FullscreenBtn)
        m_FullscreenBtn->TriggerClick();
    else
        ToggleFullscreen();
}

void VideoPlayerModal::UpdateControlState()
{
    const bool playing = m_Player.IsPlaying();

    if (m_PlayPause)
    {
        if (playing)
        {
            m_PlayPause->RemoveClass("play-icon");
            m_PlayPause->AddClass("pause-icon");
        }
        else
        {
            m_PlayPause->RemoveClass("pause-icon");
            m_PlayPause->AddClass("play-icon");
        }
    }
    if (m_LoopBtn)
    {
        if (m_Player.IsLooping())
            m_LoopBtn->AddClass("active");
        else
            m_LoopBtn->RemoveClass("active");
    }

    const float cur = m_Player.GetCurrentTime();
    const float dur = m_Player.GetDuration();
    const bool scrubbingLeft = m_SeekDragging || m_MarkerDragged || (m_VideoScrubDragged && m_VideoScrubSide == 0);

    if (!scrubbingLeft)
    {
        if (m_SeekFill && dur > 0.0f)
        {
            const float pct = Math::Clamp01(cur / dur) * 100.0f;
            m_SeekFill->Style().Set(Style::Width, StyleLength::Percent(pct));
        }

        if (m_TimeLabel)
            m_TimeLabel->SetText(FormatTime(cur) + " / " + FormatTime(dur));
        UpdateSubtitleText(cur);
    }

    if (m_SplitMode && m_SeekFillB && m_SplitPlayer.IsLoaded())
    {
        const bool scrubbingRight = m_SeekDraggingB || (m_VideoScrubDragged && m_VideoScrubSide == 1);
        const float durB = m_SplitPlayer.GetDuration();
        if (!scrubbingRight && durB > 0.0f)
        {
            const float pctB = Math::Clamp01(m_SplitPlayer.GetCurrentTime() / durB) * 100.0f;
            m_SeekFillB->Style().Set(Style::Width, StyleLength::Percent(pctB));
        }
    }
}

void VideoPlayerModal::ResetFrameTextureBinding()
{
    if (m_UIManager)
        m_UIManager->RemoveExternalTexture(kVideoPlayerFrameTextureName);
    RetireFrameTexture();
    if (m_VideoArea)
        m_VideoArea->MarkDirty(UIElement::VisualDirty | UIElement::StyleDirty);
}

void VideoPlayerModal::ResetSplitFrameTextureBinding()
{
    if (m_UIManager)
        m_UIManager->RemoveExternalTexture(kVideoPlayerSplitFrameTextureName);
    RetireSplitFrameTexture();
    if (m_VideoAreaB)
        m_VideoAreaB->MarkDirty(UIElement::VisualDirty | UIElement::StyleDirty);
}

namespace
{
template <typename SlotArray>
void EnsureFrameRing(Rendering::IDevice* device, UIManager* uiManager, const char* resourceName,
                     const char* texDebugName, const char* bufDebugName,
                     int w, int h, Video::VideoPixelFormat format,
                     SlotArray& ring, size_t& cursor, int& texW, int& texH,
                     Video::VideoPixelFormat& texFormat, size_t& pendingSlot,
                     std::function<void()> retireFn)
{
    if (!device)
        return;
    if (ring[0].handle.IsValid() && w == texW && h == texH && format == texFormat)
        return;
    if (ring[0].handle.IsValid())
    {
        if (uiManager)
            uiManager->RemoveExternalTexture(resourceName);
        retireFn();
    }
    Rendering::TextureDesc desc{};
    desc.width = static_cast<uint32_t>(w);
    desc.height = static_cast<uint32_t>(h);
    desc.depth = 1;
    desc.mipLevels = 1;
    desc.arrayLayers = 1;
    desc.format = static_cast<uint32_t>(TextureFormatForVideo(format));
    desc.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource | Rendering::TextureUsage::TransferDst);
    desc.sampleCount = 1;
    desc.persistent = true;
    desc.debugName = texDebugName;
    const size_t stagingSize = static_cast<size_t>(h) * static_cast<size_t>(w) * 4;
    for (auto& slot : ring)
    {
        slot.handle = device->CreateTexture(desc);
        slot.staging = device->CreateUploadBuffer(stagingSize, bufDebugName);
        slot.stagingSize = stagingSize;
        slot.uploaded = false;
    }
    cursor = 0;
    texW = w;
    texH = h;
    texFormat = format;
    pendingSlot = ~size_t{0};
    if (uiManager)
    {
        uiManager->SetExternalTextureRG(resourceName,
            static_cast<uint32_t>(w), static_cast<uint32_t>(h),
            UI::UITextureSpace::SrgbAuthored(), TextureFormatForVideo(format));
    }
}
} // namespace

void VideoPlayerModal::EnsureTexture(int w, int h, Video::VideoPixelFormat format)
{
    EnsureFrameRing(m_Device, m_UIManager, kVideoPlayerFrameTextureName,
                    "VideoPlayerModalFrame", "VideoPlayerModalUpload", w, h, format,
                    m_FrameTextures, m_FrameTextureCursor, m_TextureW, m_TextureH,
                    m_TextureFormat, m_PendingUploadSlot, [this] { RetireFrameTexture(); });
}

void VideoPlayerModal::EnsureSplitTexture(int w, int h, Video::VideoPixelFormat format)
{
    EnsureFrameRing(m_Device, m_UIManager, kVideoPlayerSplitFrameTextureName,
                    "VideoPlayerModalFrameB", "VideoPlayerModalUploadB", w, h, format,
                    m_SplitFrameTextures, m_SplitFrameTextureCursor, m_SplitTextureW, m_SplitTextureH,
                    m_SplitTextureFormat, m_PendingSplitUploadSlot, [this] { RetireSplitFrameTexture(); });
}

void VideoPlayerModal::RetireFrameTexture()
{
    for (auto& slot : m_FrameTextures)
    {
        if (slot.handle.IsValid() || slot.staging.IsValid())
            m_RetiredTextures.push_back({slot.handle, slot.staging, kRetiredTextureFrames});
        slot = {};
    }
    m_FrameTextureCursor = 0;
    m_TextureW = 0;
    m_TextureH = 0;
    m_PendingUploadSlot = kNoPendingUpload;
}

void VideoPlayerModal::RetireSplitFrameTexture()
{
    for (auto& slot : m_SplitFrameTextures)
    {
        if (slot.handle.IsValid() || slot.staging.IsValid())
            m_RetiredTextures.push_back({slot.handle, slot.staging, kRetiredTextureFrames});
        slot = {};
    }
    m_SplitFrameTextureCursor = 0;
    m_SplitTextureW = 0;
    m_SplitTextureH = 0;
    m_PendingSplitUploadSlot = kNoPendingUpload;
}

void VideoPlayerModal::DrainRetiredTextures(bool force)
{
    if (!m_Device)
        return;

    for (auto it = m_RetiredTextures.begin(); it != m_RetiredTextures.end();)
    {
        if (force || --it->framesRemaining <= 0)
        {
            if (it->handle.IsValid())
                m_Device->DestroyTexture(it->handle);
            if (it->staging.IsValid())
                m_Device->DestroyBuffer(it->staging);
            it = m_RetiredTextures.erase(it);
        }
        else
        {
            ++it;
        }
    }

    if (m_RetiredTextures.empty())
        m_RetiredTextures.shrink_to_fit();
}

void VideoPlayerModal::GetWindowOrigin(float& x, float& y) const
{
    x = m_WindowOffsetX;
    y = m_WindowOffsetY;
}

void VideoPlayerModal::PlaceWindow(float x, float y)
{
    m_WindowOffsetX = x;
    m_WindowOffsetY = y;
    if (!m_Window)
        return;
    m_Window->Style()
        .Set(Style::PositionLeft, StyleLength::Px(m_WindowOffsetX))
        .Set(Style::PositionTop, StyleLength::Px(m_WindowOffsetY));
    m_Window->MarkDirty(UIElement::LayoutDirty | UIElement::StyleDirty);
}

} // namespace GameEngine
