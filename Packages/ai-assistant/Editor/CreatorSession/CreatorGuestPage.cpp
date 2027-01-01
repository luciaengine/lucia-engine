#include "CreatorProjectPages.h"

#include "AiAssistantPanelService.h"
#include "AssetCore/GUID.h"
#include "Collaboration/Session/SessionDirections.h"
#include "Core/Engine.h"
#include "CreatorSessionService.h"
#include "DebugServer/DebugServerReply.h"
#include "Editor/CaptureOutputDirectory.h"
#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Image/ImageHeader.h"
#include "Image/Resample.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "PromptFiles/PromptInkOverlay.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextArea.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/StyleUtil.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <atomic>

namespace GameEngine::CreatorSession
{
namespace
{
auto s_RegisterInkOverlay = UIRegistration::RegisterWithFactory<PromptInkOverlay>(
    "PromptInkOverlay", [] { return std::make_unique<PromptInkOverlay>(); });

using Role = Editor::SessionDirections::Role;
using Delivery = Editor::SessionDirections::Delivery;

const char* DeliveryLabel(Delivery status)
{
    switch (status)
    {
    case Delivery::Sending: return "Sending...";
    case Delivery::Delivered: return "Sent privately.";
    case Delivery::Unconfirmed: return "Delivery unconfirmed. Check the room before sending again.";
    case Delivery::None: return "";
    }
    return "";
}

std::string GuestName(const Editor::GameDirection& direction)
{
    return direction.Author + " · " + direction.PeerId.substr(0, 6);
}
} // namespace

CreatorProjectPages::Picture::~Picture()
{
    std::error_code error;
    std::filesystem::remove(Path, error);
}

bool CreatorProjectPages::BindRoom()
{
    if (auto* share = Find<Checkbox>("RoomSharePointer"_sid))
        share->SetOnValueChanged([](bool checked) {
            if (auto* room = CreatorSessionService::Get().Directions())
                room->Pointers.Share(checked);
        });
    if (auto* show = Find<Checkbox>("RoomShowPointers"_sid))
        show->SetOnValueChanged([](bool checked) {
            if (auto* room = CreatorSessionService::Get().Directions())
                room->Pointers.Show(checked);
        });
    m_LiveInk = m_Root.FindById("LiveInk"_sid);
    m_LivePicture = m_Root.FindById("LivePenPicture"_sid);
    m_Overlay = Find<PromptInkOverlay>("InkOverlay"_sid);
    m_InkAuthor = Find<Dropdown>("InkAuthor"_sid);
    m_PenStatus = Find<Label>("LivePenStatus"_sid);
    if (!m_LiveInk || !m_LivePicture || !m_Overlay || !m_InkAuthor || !m_PenStatus)
        return false;
    m_RoomControls = m_Root.FindById("RoomControls"_sid);
    m_RoomActions = m_Root.FindById("RoomActions"_sid);
    m_RoomPicture = m_Root.FindById("RoomPicture"_sid);
    m_Sender = Find<Dropdown>("RoomSender"_sid);
    m_RoomAccess = Find<Label>("RoomAccess"_sid);
    m_RoomHint = Find<Label>("RoomHint"_sid);
    m_RoomText = Find<Label>("RoomText"_sid);
    m_RoomTo = Find<Label>("RoomTo"_sid);
    m_RoomReference = Find<Label>("RoomReference"_sid);
    m_RoomStatus = Find<Label>("RoomStatus"_sid);
    m_Reply = Find<TextArea>("RoomReply"_sid);
    m_Send = Find<Button>("RoomSend"_sid);
    m_UseLast = Find<Button>("RoomUseLast"_sid);
    m_SaveDirection = Find<Button>("RoomNote"_sid);
    m_Draft = Find<Button>("RoomDraft"_sid);
    if (!m_RoomControls || !m_RoomActions || !m_RoomPicture || !m_Sender || !m_RoomAccess || !m_RoomHint ||
        !m_RoomText || !m_RoomTo || !m_RoomReference || !m_RoomStatus || !m_Reply || !m_Send || !m_UseLast ||
        !m_SaveDirection || !m_Draft)
        return false;
    m_Sender->SetOnValueChanged([this](const std::string&) { ShowParticipant(); });
    Connect("RoomOpen"_sid, [] {
        const auto& workspace = CreatorSessionService::Get().Workspace();
        if (workspace.OpenRoom)
            workspace.OpenRoom();
    });
    Connect("RoomNote"_sid, [this] { ReviewDirection(false); });
    Connect("RoomDraft"_sid, [this] { ReviewDirection(true); });
    Connect("RoomUseLast"_sid, [this] { UseLastReply(); });
    Connect("RoomSend"_sid, [this] { SendPrivate(); });
    m_RoomVersion.reset();
    m_RoomBadge.reset();
    return true;
}

void CreatorProjectPages::ClearPreview(std::shared_ptr<Picture>& picture, UIElement& slot)
{
    if (picture && picture->Displayed)
    {
        if (auto* ui = slot.GetOwnerManager())
            ui->BackgroundImages().Evict(PathToUtf8(picture->Path));
        UI::Layout::DisableBackgroundOverride(slot);
    }
    picture.reset();
    UIUtil::SetClassPresent(slot, "hidden", true);
}

void CreatorProjectPages::DisplayPreview(Picture& picture, UIElement& slot)
{
    picture.Displayed = true;
    UI::Layout::SetBackgroundPath(slot, PathToUtf8(picture.Path));
    UIUtil::SetClassPresent(slot, "hidden", false);
}

void CreatorProjectPages::WritePreview(Picture& picture, std::span<const uint8_t> bytes, uint32_t maxSide)
{
    const auto header = Image::ReadImageHeader(bytes);
    if (!header.Valid || !header.WithinDecoderLimits ||
        static_cast<uint64_t>(header.Width) * header.Height > 40'000'000)
        return;
    auto pixels = Image::Decode8(bytes, "Studio reference", Image::DecodeChannels::Rgba);
    for (size_t i = 3; pixels.Valid && i < pixels.Pixels.size(); i += 4)
    {
        if (pixels.Pixels[i] != 255)
        {
            picture.Transparent = true;
            break;
        }
    }
    if (pixels.Valid && std::max(pixels.Width, pixels.Height) > maxSide)
        pixels = Image::ResampleToLongEdge(pixels.Pixels, pixels.Width, pixels.Height, maxSide,
                                            Image::ResampleColorSpace::Srgb);
    picture.Width = header.Width;
    picture.Height = header.Height;
    std::error_code error;
    std::filesystem::create_directories(picture.Path.parent_path(), error);
    picture.Valid = pixels.Valid && !error && Image::WritePngFile(picture.Path, pixels.Pixels, pixels.Width, pixels.Height);
}

std::shared_ptr<CreatorProjectPages::Picture> CreatorProjectPages::LoadPreview(
    std::shared_ptr<const std::vector<uint8_t>> data)
{
    auto result = std::make_shared<Picture>();
    result->Source = std::move(data);
    result->Path = Editor::CaptureOutputDirectory() / ("guest-" + GUID::Generate().ToCompactString() + ".png");
    EngineCore::GetInstance().GetJobSystem().EnqueueWork(
        [picture = result] {
            WritePreview(*picture, *picture->Source, 1024);
            picture->Ready.store(true);
        }, JobSystem::JobPriority::Background);
    return result;
}

void CreatorProjectPages::RefreshInk(const Editor::SessionInk* ink)
{
    const bool visible = ink && !ink->Pages().empty() && m_Page == Page::Team && m_Root.GetOwnerManager();
    UIUtil::SetClassPresent(*m_LiveInk, "hidden", !visible);
    if (!visible)
    {
        if (m_PenPicture)
        {
            m_Overlay->SetPage({}, 0, 0);
            ClearPreview(m_PenPicture, *m_LivePicture);
            SetChoices(*m_InkAuthor, {}, "", 0, "No pictures");
            m_PenAuthors.clear();
            m_PenStatus->SetText("");
        }
        return;
    }

    // A stroke changes frequently. Leave the selector and the image alone
    // while the same set of people draw on the same pages.
    const auto& pages = ink->Pages();
    if (!std::ranges::equal(pages, m_PenAuthors, [](const auto& page, const Dropdown::Option& choice) {
        return page->Peer == choice.value && page->Author == choice.label;
    }))
    {
        m_PenAuthors.clear();
        for (const auto& page : pages)
            m_PenAuthors.push_back({page->Peer, page->Author, ""});
        SetChoices(*m_InkAuthor, m_PenAuthors, m_InkAuthor->GetSelectedValue(), 0, "No pictures");
    }
    const auto selected = std::ranges::find(pages, m_InkAuthor->GetSelectedValue(), &Editor::PenPage::Peer);
    if (selected == pages.end())
        return;
    const auto& page = *selected;
    if (!m_PenPicture || m_PenPicture->Source != page->Picture)
    {
        m_Overlay->SetPage({}, 0, 0);
        ClearPreview(m_PenPicture, *m_LivePicture);
        m_PenPicture = LoadPreview(page->Picture);
        m_PenStatus->SetText("Opening picture...");
    }
    if (!m_PenPicture->Ready.load())
        return;
    if (!m_PenPicture->Valid)
    {
        m_PenStatus->SetText("Unable to display this live preview.");
        return;
    }
    if (!m_PenPicture->Displayed)
        DisplayPreview(*m_PenPicture, *m_LivePicture);
    m_Overlay->SetPage(page, m_PenPicture->Width, m_PenPicture->Height);
    const auto count = page->Strokes.size();
    m_PenStatus->SetText(page->Author + " · " + std::to_string(count) + (count == 1 ? " mark" : " marks"));
}

const Editor::GameDirection* CreatorProjectPages::SelectedDirection() const
{
    const auto* room = CreatorSessionService::Get().Directions();
    if (!room || room->Access() != Role::Host || m_RoomVersion != room->Version() ||
        m_Sender->GetSelectedValue() != m_DirectionId)
        return nullptr;
    const auto* direction = room->Find(m_DirectionId);
    return direction && direction->PeerId == m_Recipient ? direction : nullptr;
}

void CreatorProjectPages::ShowParticipant()
{
    ClearPreview(m_Picture, *m_RoomPicture);
    const auto* room = CreatorSessionService::Get().Directions();
    const bool host = room && room->Access() == Role::Host;
    const auto id = host ? m_Sender->GetSelectedValue() : std::string{};
    const auto* line = host ? room->Find(id) : nullptr;
    const auto peer = line ? line->PeerId : std::string{};
    if (id != m_DirectionId || peer != m_Recipient || !room || room->Access() == Role::Offline)
    {
        m_Reply->SetValueWithoutNotify("");
        m_RoomStatus->SetText("");
        m_DirectionId = id;
        m_Recipient = peer;
    }
    const auto* direction = SelectedDirection();
    const bool guest = room && room->Access() == Role::Guest;
    UIUtil::SetClassPresent(*m_RoomControls, "hidden", !direction && !guest);
    UIUtil::SetClassPresent(*m_Sender, "hidden", !host);
    UIUtil::SetClassPresent(*m_RoomActions, "hidden", !host);
    UIUtil::SetClassPresent(*m_UseLast, "hidden", !host);
    UIUtil::SetClassPresent(*m_RoomReference, "hidden", !direction || direction->Caption.empty());
    m_RoomReference->SetText(direction ? direction->Caption : "");
    m_RoomText->SetText("");
    m_RoomTo->SetText("");
    if (direction)
    {
        m_RoomTo->SetText("Reply to " + GuestName(*direction));
        m_RoomText->SetText(direction->Text);
        m_SaveDirection->SetEnabled(direction->Caption.empty());
        m_Draft->SetEnabled(direction->Caption.empty());
        if (direction->Preview)
            m_Picture = LoadPreview(direction->Preview);
    }
    else if (guest)
    {
        m_RoomTo->SetText("Send a direction to the host");
        if (!room->Lines().empty())
        {
            const auto& last = room->Lines().back();
            m_RoomText->SetText("You · " + last.Text + (last.Reply.empty()
                ? "\nWaiting for the host." : "\nHost · " + last.Reply));
        }
    }
}

void CreatorProjectPages::ClearRoom()
{
    ClearPreview(m_Picture, *m_RoomPicture);
    m_RoomVersion.reset();
    m_DirectionId.clear();
    m_Recipient.clear();
    m_Delivery = Delivery::None;
    m_Reply->SetValueWithoutNotify("");
    for (auto* label : {m_RoomText, m_RoomTo, m_RoomReference, m_RoomStatus})
        label->SetText("");
    SetChoices(*m_Sender, {}, "", 0, "No requests");
    UIUtil::SetClassPresent(*m_RoomControls, "hidden", true);
}

void CreatorProjectPages::RefreshRoom()
{
    auto* room = CreatorSessionService::Get().Directions();
    const auto role = room ? room->Access() : Role::Offline;
    if (m_Page == Page::Team)
    {
        const auto& workspace = CreatorSessionService::Get().Workspace();
        if (auto* group = m_Root.FindById("RoomCompanion"_sid))
            UIUtil::SetClassPresent(*group, "hidden", !workspace.CanOpenRoom || !workspace.CanOpenRoom());
        const bool available = room && room->Pointers.Enabled();
        if (auto* group = m_Root.FindById("RoomPointers"_sid))
            UIUtil::SetClassPresent(*group, "hidden", !available);
        if (available)
        {
            if (auto* share = Find<Checkbox>("RoomSharePointer"_sid))
                share->SetValueWithoutNotify(room->Pointers.Sharing());
            if (auto* show = Find<Checkbox>("RoomShowPointers"_sid))
                show->SetValueWithoutNotify(room->Pointers.Showing());
        }
    }
    const auto version = room ? room->Version() : 0;
    const bool host = role == Role::Host;
    const bool pending = host && !room->Lines().empty();
    RefreshInk(room ? &room->Ink : nullptr);
    const auto drawing = room ? room->Ink.Pages().size() : 0;
    if (m_RoomBadge != version || m_DrawingCount != drawing)
    {
        m_RoomBadge = version;
        m_DrawingCount = drawing;
        if (m_Page != Page::Team || !m_Root.GetOwnerManager())
        {
            const auto* current = host ? room->Find(m_DirectionId) : nullptr;
            if (role == Role::Offline || (host && (!current || current->PeerId != m_Recipient)) ||
                (role == Role::Guest && !m_DirectionId.empty()))
                ClearRoom();
        }
        if (auto* tab = Find<Button>("CreatorTeam"_sid))
            tab->SetText(drawing ? "Team · Live" :
                pending ? "Team (" + std::to_string(room->Lines().size()) + ")" : "Team");
    }
    if (role != Role::Offline && (m_Page != Page::Team || !m_Root.GetOwnerManager()))
        return;
    if (m_RoomVersion != version)
    {
        m_RoomVersion = version;
        m_RoomAccess->SetText(host ? "Host" : role == Role::Guest ? "Guest" : "Off");
        m_RoomHint->SetText(role == Role::Offline
            ? "Choose Private game directions and replies in Start Session and in the guest invite."
            : !host ? "Use the browser companion to share a picture or a clip."
            : !pending ? "Waiting for a guest to suggest a change."
            : "Review the suggestion first. Only the text you send below goes back to this guest.");
        std::vector<Dropdown::Option> choices;
        if (host)
            for (const auto& line : room->Lines())
                choices.push_back({line.Id, GuestName(line), line.Caption});
        SetChoices(*m_Sender, std::move(choices), m_DirectionId, 0, "No requests");
        ShowParticipant();
    }
    if (role == Role::Offline)
    {
        m_Delivery = Delivery::None;
        return;
    }
    if (m_Delivery != room->Status())
    {
        if (m_Delivery == Delivery::Sending && room->Status() == Delivery::Delivered)
            m_Reply->SetValueWithoutNotify("");
        m_Delivery = room->Status();
        m_RoomStatus->SetText(DeliveryLabel(m_Delivery));
    }
    m_Send->SetEnabled(!room->Busy() && !TrimWhitespaceView(m_Reply->GetValue()).empty() &&
        (role == Role::Host ? SelectedDirection() != nullptr :
         room->Lines().empty() || !room->Lines().back().Reply.empty()));
    m_Sender->SetEnabled(!room->Busy() && !room->Lines().empty());
    m_Reply->SetEnabled(!room->Busy());
    if (m_Picture && m_Picture->Ready.load() && !m_Picture->Displayed)
    {
        if (!m_Picture->Valid)
        {
            m_RoomReference->SetText("Unable to display this reference. Ask the guest for another image.");
            m_Picture.reset();
            return;
        }
        DisplayPreview(*m_Picture, *m_RoomPicture);
        m_SaveDirection->SetEnabled(true);
        m_Draft->SetEnabled(true);
    }
}

void CreatorProjectPages::ReviewDirection(bool draft)
{
    const auto* line = SelectedDirection();
    if (!line || Editor::DebugInputScope::Active() || (!line->Caption.empty() && (!m_Picture || !m_Picture->Displayed)))
        return;
    auto& service = CreatorSessionService::Get();
    const auto result = service.KeepDirection(*line, !draft);
    if (Editor::IsRefusal(result))
        return m_RoomStatus->SetText(Editor::RefusalReason(result));
    if (!draft)
        return m_RoomStatus->SetText("Saved a note from " + GuestName(*line) + ".");
    const auto* request = service.Session().Timeline().Find(result.at("activityId").get<std::string>());
    if (!request)
        return m_RoomStatus->SetText("Could not find the saved direction.");
    AiAssistantPanelService::Prefill(request->DraftText(), service.BoundProjectRoot(), line->Preview,
                                     {request->Author, request->Source, request->Id});
    Editor::EditorPanelRegistry::Get().OpenPanel("AIAssistant");
    m_RoomStatus->SetText("Saved in History. Review the draft in AI Assistant.");
}

void CreatorProjectPages::UseLastReply()
{
    if (!SelectedDirection() || Editor::DebugInputScope::Active())
        return;
    if (!m_Reply->GetValue().empty())
        return m_RoomStatus->SetText("Clear your draft first to use the AI reply.");
    auto answer = AiAssistantPanelService::ReplyFor(CreatorSessionService::Get().BoundProjectRoot());
    if (answer.empty())
        return m_RoomStatus->SetText("There is no completed reply in this project.");
    if (answer.size() > 2000)
        return m_RoomStatus->SetText("The reply is too long. Copy only the part you want to send.");
    m_Reply->SetValueWithoutNotify(answer);
    m_RoomStatus->SetText("Check the text and recipient before sending.");
}

void CreatorProjectPages::SendPrivate()
{
    auto* room = CreatorSessionService::Get().Directions();
    if (!room || Editor::DebugInputScope::Active() || m_RoomVersion != room->Version())
        return;
    if (room->Access() == Role::Host && !SelectedDirection())
        return;
    if (!room->Queue(m_DirectionId, m_Reply->GetValue()))
        return m_RoomStatus->SetText("Check the recipient and use up to 2,000 bytes of text.");
    m_Delivery = room->Status();
    m_RoomStatus->SetText(DeliveryLabel(m_Delivery));
}
} // namespace GameEngine::CreatorSession
