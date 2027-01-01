#pragma once

#include "Audio/VoiceNote.h"
#include "CreatorImagePlacement.h"
#include "CreatorPins.h"
#include "CreatorProjectPages.h"
#include "GameView/GamePicture.h"
#include "JobSystem/JobChannel.h"
#include "UI/UIElement.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

namespace GameEngine::CreatorSession
{
class CreatorPinPage
{
public:
    void Bind(UIElement& owner, std::function<void()> dismiss, std::function<void(std::string)> trace);
    void Update(bool shown);
    bool Saving() const { return m_Saving.IsValid() || m_Placement.Busy(); }
    void Reset();

private:
    struct Marker
    {
        std::string Id;
        UIElement::WeakRef<> Container;
        Mathematics::WorldPosition Position;
        std::string Photo;
        std::shared_ptr<CreatorProjectPages::Picture> Thumbnail;
        bool Embedded = false;
    };
    struct Undo
    {
        std::string Id, Latest;
        Pins::Action Action;
        Mathematics::WorldPosition Position;
        uint64_t Frame;
    };
    struct Attachment
    {
        std::string Name;
        std::filesystem::path Source;
        std::shared_ptr<std::string> Bytes;
        std::shared_ptr<std::vector<uint8_t>> Preview;
        std::vector<uint32_t> FrameTimesMs;
        std::string Error;
    };
    enum class Mode { Browse, Create, Inspect, Move };

    void Press(StringId id, std::function<void()> action);
    void Show(StringId id, bool visible);
    void Mark(StringId id, const char* name, bool on);
    void Text(StringId id, const std::string& value);
    std::string Field(StringId id) const;
    void Fill(StringId id, const std::string& value);
    std::string Author() const;
    void Warn(std::string message);

    void Begin();
    void Browse();
    void Select(std::string id);
    const ReviewPin* Selected() const;
    void Point(float x, float y);
    void ResolvePick();
    bool CanPlaceImage() const;
    void BeginPlacement();
    void PositionImage();
    void Save();
    void Submit(const ReviewPin& draft);
    void Change(Pins::Action action);
    void UndoChange();

    void Reload();
    void ClearMarkers();
    void PositionMarkers();
    void LoadThumbnail(Marker& marker, UIElement& root);
    void Refresh();
    void Toggle(bool& option);
    void PickFile();
    void Attach(const std::filesystem::path& path, bool picked);
    void Detach();
    void Present(Attachment attachment);
    void Export();
    void Record();
    void Listen();
    void StopAudio();
    void PollAudio();
    bool Recording() const;
    bool HasDraft() const;
    bool AllowSwitch();
    void Poll();

    UIElement* m_Root = nullptr;
    Editor::GamePicture m_View;
    uint64_t m_Version = UINT64_MAX;
    uint64_t m_Epoch = 0;
    bool m_Active = false;
    bool m_Ready = false;
    bool m_ShowResolved = false;
    bool m_ShowCard = false;
    bool m_Task = false;
    bool m_Link = false;
    bool m_Audio = false;
    bool m_Object = false;
    bool m_ImageUndo = false;
    int m_WidthTenths = 12;
    CreatorImagePlacement m_Placement;
    Audio::VoiceNote m_Note;
    Audio::VoiceNote::Phase m_AudioPhase = Audio::VoiceNote::Phase::Idle;
    unsigned m_Seconds = 0;
    Mode m_Mode = Mode::Browse;
    std::string m_Scene, m_Id, m_Warning;
    std::optional<Mathematics::WorldPosition> m_Point;
    uint64_t m_Frame = 0;
    std::optional<Mathematics::WorldRay> m_Ray;
    std::chrono::steady_clock::time_point m_PickDeadline{};
    std::vector<ReviewPin> m_Pins;
    std::vector<Marker> m_Markers;
    std::optional<Undo> m_Undo;
    Attachment m_File;
    std::shared_ptr<CreatorProjectPages::Picture> m_Picture;
    JobSystem::TaskHandle m_Reading, m_Saving, m_Exporting, m_ThumbnailJob;
    ReviewPin m_Pending;
};
} // namespace GameEngine::CreatorSession
