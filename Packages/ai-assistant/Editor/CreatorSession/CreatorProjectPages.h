#pragma once

#include "Collaboration/Session/SessionDirections.h"
#include "CreatorControllers.h"
#include "LiveTuningSchema.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "UI/Controls/Dropdown.h"

#include <atomic>
#include <span>
#include <nlohmann/json.hpp>

namespace GameEngine
{
class AssetField;
class Button;
class Label;
class TextArea;
class TextField;
class PromptInkOverlay;
} // namespace GameEngine

namespace GameEngine::CreatorSession
{
struct AssetCandidate;
struct AssetJobRecord;

/// The pages share one working game and its normal undo history.
/// The panel owns outstanding UI requests. Project media jobs outlive it.
class CreatorProjectPages
{
public:
    explicit CreatorProjectPages(UIElement& root) : m_Root(root) {}
    void Bind();
    void Update();
    void ReleaseControllers();
    void HandleKey(UIEvent& event);

    enum class Page { Play, Assets, Versions, Team };
    bool Ready() const { return m_Ready; }
    void Show(Page page);
    void DraftTake(const std::string& jobId);

    // Both the job and the panel own this file. Changing the selection drops the
    // panel's interest even if the worker has not finished decoding the image.
    struct Picture
    {
        std::filesystem::path Path;
        std::shared_ptr<const std::vector<uint8_t>> Source;
        uint32_t Width = 0, Height = 0;
        std::atomic<bool> Ready = false;
        bool Valid = false;
        bool Transparent = false;
        bool Displayed = false;

        ~Picture();
    };
    static void ClearPreview(std::shared_ptr<Picture>& picture, UIElement& slot);
    static void WritePreview(Picture& picture, std::span<const uint8_t> bytes, uint32_t maxSide);
    static std::shared_ptr<Picture> LoadPreview(std::shared_ptr<const std::vector<uint8_t>> data);
    static void DisplayPreview(Picture& picture, UIElement& slot);

private:

    template<class T> T* Find(StringId id) const { return dynamic_cast<T*>(m_Root.FindById(id)); }
    void Connect(StringId id, std::function<void()> callback);
    void ResetProject();
    void Start(std::string_view method, const nlohmann::json& params);
    void Busy(bool busy);
    static void SetChoices(Dropdown& dropdown, std::vector<Dropdown::Option> choices,
                           std::string_view previous, int initial, std::string_view emptyLabel);

    bool BindAssets();
    void StartTake(std::string_view kind);
    void ReloadJobs(std::string_view preferred = {});
    const AssetJobRecord* SelectedJob() const;
    const AssetCandidate* SelectedCandidate() const;
    void ShowJob();
    void StopJob();
    void Preview();
    void Inspect();
    void ShowSlot();
    void Replace();
    void ClearSelection();

    struct Player
    {
        std::string Name;
        std::string Note;
        int Parameter = 0;
    };

    bool BindTeam();
    void ResetTeam();
    void UpdateTeam();
    void ReadPlayer();
    void SwitchPlayer();
    void LinkController();
    void OnButton(int player, Input::GamepadButton button);
    void Steer(int player, int step);
    void Note(int player, bool draft);
    std::string PlayerName(int player) const;
    std::string CurrentValue(int player) const;
    void ShowPlayers();

    bool BindRoom();
    void RefreshRoom();
    void ClearRoom();
    void ShowParticipant();
    void RefreshInk(const Editor::SessionInk* ink);
    void ReviewDirection(bool draft);
    void SendPrivate();
    void UseLastReply();
    const Editor::GameDirection* SelectedDirection() const;

    bool BindVersions();
    void ReloadTemplates();
    void ShowVersions(const nlohmann::json& versions);
    void ShowChanges(const nlohmann::json& comparison);
    void FinishProjectAction(std::string_view method, const nlohmann::json& result);

    UIElement& m_Root;
    bool m_Ready = false;
    Page m_Page = Page::Play;
    uint64_t m_Epoch = 0;
    Editor::DeferredCommandPoll m_Pending;
    std::string m_Method;

    AssetField* m_File = nullptr;
    TextField* m_Prompt = nullptr;
    Dropdown* m_Jobs = nullptr;
    Label* m_JobDetails = nullptr;
    Label* m_TakeStatus = nullptr;
    Dropdown* m_Slots = nullptr;
    Label* m_Destination = nullptr;
    Button* m_Replace = nullptr;
    Button* m_Preview = nullptr;
    Button* m_Inspect = nullptr;
    Button* m_Stop = nullptr;
    uint64_t m_AssetVersion = 0;
    nlohmann::json m_Inspection;
    std::string m_ReviewedJob;
    std::string m_TakeParent;

    Dropdown* m_PlayerChoice = nullptr;
    Dropdown* m_Parameter = nullptr;
    TextField* m_PlayerName = nullptr;
    TextField* m_Note = nullptr;
    Label* m_TeamStatus = nullptr;
    Label* m_Reading = nullptr;
    Label* m_Connection = nullptr;
    Label* m_Count = nullptr;
    Label* m_Help = nullptr;
    Label* m_Players = nullptr;
    Button* m_Link = nullptr;
    Button* m_Down = nullptr;
    Button* m_Up = nullptr;
    CreatorControllers m_Controllers;
    Player m_Local[Input::kMaxGamepads + 1]{};
    int m_Player = 0;
    std::vector<TuningKeyDescriptor> m_Controls;
    std::optional<uint64_t> m_Generation;

    std::shared_ptr<Picture> m_Picture, m_PenPicture;
    UIElement* m_LiveInk = nullptr;
    UIElement* m_LivePicture = nullptr;
    PromptInkOverlay* m_Overlay = nullptr;
    Dropdown* m_InkAuthor = nullptr;
    Label* m_PenStatus = nullptr;
    std::vector<Dropdown::Option> m_PenAuthors;
    size_t m_DrawingCount = 0;
    UIElement* m_RoomControls = nullptr;
    UIElement* m_RoomActions = nullptr;
    UIElement* m_RoomPicture = nullptr;
    Dropdown* m_Sender = nullptr;
    Label* m_RoomAccess = nullptr;
    Label* m_RoomHint = nullptr;
    Label* m_RoomText = nullptr;
    Label* m_RoomTo = nullptr;
    Label* m_RoomReference = nullptr;
    Label* m_RoomStatus = nullptr;
    TextArea* m_Reply = nullptr;
    Button* m_Send = nullptr;
    Button* m_UseLast = nullptr;
    Button* m_SaveDirection = nullptr;
    Button* m_Draft = nullptr;
    std::string m_DirectionId;
    std::string m_Recipient;
    Editor::SessionDirections::Delivery m_Delivery = Editor::SessionDirections::Delivery::None;
    std::optional<uint64_t> m_RoomVersion;
    std::optional<uint64_t> m_RoomBadge;

    Dropdown* m_Templates = nullptr;
    TextField* m_GameName = nullptr;
    TextField* m_VersionName = nullptr;
    TextField* m_CopyName = nullptr;
    Dropdown* m_From = nullptr;
    Dropdown* m_To = nullptr;
    Label* m_Changes = nullptr;
    Label* m_ProjectStatus = nullptr;
    std::string m_NewVersion;
};
} // namespace GameEngine::CreatorSession
