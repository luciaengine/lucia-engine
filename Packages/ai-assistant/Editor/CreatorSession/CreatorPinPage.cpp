#include "CreatorPinPage.h"

#include "AssetCore/AssetTypes.h"
#include "AssetCore/GUID.h"
#include "CreatorReferences.h"
#include "CreatorSessionService.h"
#include "Editor/CaptureOutputDirectory.h"
#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/SharedFileRead.h"
#include "Platform/Shell.h"
#include "Platform/WebFileDownload.h"
#include "PromptFiles/PromptFileDropZone.h"
#include "PromptFiles/PromptFiles.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/StyleProperties.h"
#include "UI/StyleUtil.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

namespace GameEngine::CreatorSession
{
namespace
{
namespace fs = std::filesystem;
using NotePhase = Audio::VoiceNote::Phase;
using Action = Pins::Action;
constexpr const char* kMarkerPath = "ai-assistant:Editor/UI/panels/StudioMarker.uxml";

CreatorSessionService& Service() { return CreatorSessionService::Get(); }

bool IsAudio(const std::string& ext)
{
    return ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".m4a" || ext == ".mp3" ||
           ext == ".ogg" || ext == ".flac";
}

void Symbol(UIElement& icon, const std::string& ext, bool done)
{
    const std::string_view kind = done ? "checked" : Pins::IsPhoto(ext) ? "photo" : Pins::IsVideo(ext) ? "video" :
        IsAudio(ext) ? "mic" : ext == ".pdf" ? "pdf" : ext.empty() ? "pin" : "attach";
    for (const auto* name : {"checked", "photo", "video", "mic", "pdf", "pin", "attach"})
        UIUtil::SetClassPresent(icon, ("studio-icon-" + std::string(name)).c_str(), kind == name);
}

void Locate(UIElement& element, const Editor::GamePicture& picture, const Mathematics::WorldPosition& point)
{
    const auto position = picture.Project(point);
    UIUtil::SetClassPresent(element, "hidden", !position);
    if (!position || !element.GetParent())
        return;
    element.Style()
        .Set(Style::PositionLeft, StyleLength::Px(std::round(position->x * element.GetParent()->GetLayoutWidth())))
        .Set(Style::PositionTop, StyleLength::Px(std::round(position->y * element.GetParent()->GetLayoutHeight())));
}

std::string Title(const ReviewPin& pin)
{
    const auto ext = LowerCaseExtension(PathFromUtf8(pin.File));
    if (pin.Resolved) return "Resolved";
    if (pin.Task) return "Task";
    if (Pins::IsPhoto(ext)) return "Image";
    if (Pins::IsVideo(ext)) return "Video";
    if (IsAudio(ext)) return "Voice or audio";
    if (ext == ".pdf") return "PDF";
    if (!pin.File.empty()) return "File";
    if (!pin.Link.empty()) return "Link";
    return "Note";
}
} // namespace

void CreatorPinPage::Press(StringId id, std::function<void()> action)
{
    if (auto* button = m_Root->FindById<Button>(id).Get())
        button->SetOnClick([this, action = std::move(action)](const UIEvent&) {
            if (m_Active && !Saving())
                action();
        });
}

void CreatorPinPage::Mark(StringId id, const char* name, bool on)
{
    if (auto* element = m_Root->FindById(id))
        UIUtil::SetClassPresent(*element, name, on);
}

void CreatorPinPage::Show(StringId id, bool visible) { Mark(id, "hidden", !visible); }

void CreatorPinPage::Text(StringId id, const std::string& value)
{
    if (auto* element = m_Root->FindById(id))
    {
        if (auto* label = dynamic_cast<Label*>(element))
            label->SetText(value);
        else if (auto* button = dynamic_cast<Button*>(element))
            button->SetText(value);
    }
}

std::string CreatorPinPage::Field(StringId id) const
{
    auto* field = m_Root->FindById<TextField>(id).Get();
    return field ? TrimWhitespace(field->GetValue()) : std::string{};
}

void CreatorPinPage::Fill(StringId id, const std::string& value)
{
    if (auto* field = m_Root->FindById<TextField>(id).Get())
        field->SetValueWithoutNotify(value);
}

std::string CreatorPinPage::Author() const
{
    auto author = Field("PinAuthor"_sid);
    return author.empty() ? "You" : author;
}

void CreatorPinPage::Warn(std::string message)
{
    m_Warning = std::move(message);
    Text("PinWarning"_sid, m_Warning);
    Show("PinWarning"_sid, !m_Warning.empty());
    Text("StudioPinHint"_sid, m_Warning);
}

void CreatorPinPage::Toggle(bool& option)
{
    option = !option;
    Refresh();
}

void CreatorPinPage::Bind(UIElement& owner, std::function<void()> dismiss, std::function<void(std::string)> trace)
{
    m_Root = &owner;
    m_Version = UINT64_MAX;
    Press("PinFinish"_sid, std::move(dismiss));
    Press("PinTrace"_sid, [this, trace = std::move(trace)] {
        if (const auto* pin = Selected())
            trace(pin->Latest);
    });
    Press("PinCollapse"_sid, [this] { StopAudio(); m_ShowCard = false; Refresh(); });
    Press("PinBrowse"_sid, [this] {
        if (!AllowSwitch())
            return;
        Browse();
        m_ShowCard = !m_Pins.empty();
        Refresh();
    });
    Press("PinCompleted"_sid, [this] {
        m_ShowResolved = !m_ShowResolved;
        Browse();
        m_ShowCard = true;
        Reload();
    });
    Press("PinNew"_sid, [this] { if (m_Mode == Mode::Create || AllowSwitch()) Begin(); });
    const auto pick = [this] {
        if (m_Object)
        {
            m_ShowCard = true;
            Refresh();
            return Warn("Place this picture or cancel before changing the file.");
        }
        if (m_Mode == Mode::Create || AllowSwitch())
        {
            Begin();
            PickFile();
        }
    };
    Press("PinPhoto"_sid, pick);
    Press("PinFile"_sid, pick);
    Press("PinVoice"_sid, [this] {
        if ((m_Object || m_Mode != Mode::Create) && !AllowSwitch())
            return;
        Begin();
        m_Audio = true;
        Refresh();
    });
    Press("PinRecord"_sid, [this] { Record(); });
    Press("PinStopRecording"_sid, [this] { StopAudio(); Refresh(); });
    Press("PinListen"_sid, [this] { Listen(); });
    Press("PinTask"_sid, [this] { Toggle(m_Task); });
    Press("PinAddLink"_sid, [this] { Toggle(m_Link); });
    Press("PinAttach"_sid, [this] { PickFile(); });
    Press("PinDetach"_sid, [this] { Detach(); Refresh(); });
    Press("PinObject"_sid, [this] { BeginPlacement(); });
    Press("PinPlaceExisting"_sid, [this] { BeginPlacement(); });
    Press("PinReview"_sid, [this] { m_Object = false; Refresh(); });
    Press("PinNarrower"_sid, [this] { m_WidthTenths = std::max(1, m_WidthTenths - 1); Refresh(); });
    Press("PinWider"_sid, [this] { m_WidthTenths = std::min(1000, m_WidthTenths + 1); Refresh(); });
    Press("PinSave"_sid, [this] { Save(); });
    Press("PinCancel"_sid, [this] {
        if (m_Object && Selected())
        {
            const auto prior = m_Id;
            Browse();
            Select(prior);
        }
        else if (m_Mode == Mode::Move)
            Select(m_Id);
        else
            Browse();
    });
    Press("PinMove"_sid, [this] {
        if (!Selected() || !AllowSwitch())
            return;
        StopAudio();
        m_Mode = Mode::Move;
        m_Point.reset();
        m_ShowCard = false;
        Refresh();
    });
    Press("PinResolve"_sid, [this] {
        if (const auto* pin = Selected())
            Change(pin->Resolved ? Action::Reopen : Action::Resolve);
    });
    Press("PinRemove"_sid, [this] { Change(Action::Remove); });
    Press("PinSend"_sid, [this] { Change(Action::Reply); });
    Press("PinUndo"_sid, [this] { if (AllowSwitch()) UndoChange(); });
    Press("PinOpenFile"_sid, [this] { Export(); });
    Press("PinVisit"_sid, [this] {
        if (const auto* pin = Selected(); pin && !pin->Link.empty() && !Editor::DebugInputScope::Active())
            Platform::OpenUrl(pin->Link);
    });
    if (auto* menu = owner.FindById<Dropdown>("PinChoice"_sid).Get())
        menu->SetOnValueChanged([this](const std::string& id) {
            if (!id.empty() && id != m_Id && !Saving() && AllowSwitch())
                Select(id);
        });
    if (auto* drop = owner.FindById<PromptFileDropZone>("PinDrop"_sid).Get())
        drop->SetOnFilesDropped([this](std::span<const fs::path> paths) {
            if (!m_Active || m_Mode != Mode::Create || Saving() || !m_Id.empty())
                return;
            if (paths.size() != 1)
                return Warn("Choose one file per pin.");
            Attach(paths.front(), false);
        });
    if (auto* surface = owner.FindById("StudioPinSurface"_sid))
        surface->RegisterEventHandler(kEventMouseDown, [this](UIEvent& e) {
            if (e.Button == 0 && !Saving())
                Point(e.X, e.Y);
            e.Stop();
        });
}

void CreatorPinPage::Reset()
{
    m_Undo.reset();
    m_Placement = {};
    m_ImageUndo = false;
    m_Saving = {};
    m_Exporting = {};
    m_Active = false;
    m_Ready = false;
    m_Version = UINT64_MAX;
    m_Pins.clear();
    ClearMarkers();
    m_Scene.clear();
    m_ShowResolved = false;
    Fill("PinAuthor"_sid, "");
    Browse();
}

void CreatorPinPage::Begin()
{
    if (m_Mode != Mode::Create)
    {
        Browse();
        m_Mode = Mode::Create;
    }
    m_ShowCard = true;
    Refresh();
}

void CreatorPinPage::Browse()
{
    Detach();
    m_Mode = Mode::Browse;
    m_WidthTenths = 12;
    m_Ray.reset();
    m_Point.reset();
    m_Id.clear();
    m_Audio = m_Link = m_Task = false;
    m_ShowCard = false;
    for (auto id : {"PinText"_sid, "PinLink"_sid, "PinPage"_sid, "PinReply"_sid})
        Fill(id, "");
    Refresh();
}

const ReviewPin* CreatorPinPage::Selected() const
{
    const auto item = std::ranges::find(m_Pins, m_Id, &ReviewPin::Id);
    return item != m_Pins.end() && !item->Removed ? &*item : nullptr;
}

void CreatorPinPage::Select(std::string id)
{
    if (m_Mode == Mode::Create && (!Field("PinText"_sid).empty() || !Field("PinLink"_sid).empty() || m_File.Bytes))
        return Warn("Finish your new pin or cancel it first.");
    m_Id = std::move(id);
    const auto* pin = Selected();
    if (!pin)
        return Browse();
    Detach();
    Fill("PinReply"_sid, "");
    m_Mode = Mode::Inspect;
    m_Ray.reset();
    m_Point.reset();
    m_ShowCard = true;
    if (auto* menu = m_Root->FindById<Dropdown>("PinChoice"_sid).Get())
    {
        if (menu->GetSelectedValue() != m_Id)
            menu->SetSelectedValue(m_Id);
    }
    if (!pin->File.empty() && !m_Reading.IsValid())
    {
        const auto project = Service().BoundProjectRoot();
        m_Reading = Service().ReferenceJobs().Submit([project, file = pin->File, digest = pin->Digest,
                                                     preview = pin->Preview, times = pin->FrameTimesMs] {
            Attachment data;
            data.Name = file;
            data.Bytes = std::make_shared<std::string>();
            if (!References::ReadBytes(project, digest, *data.Bytes))
                data.Error = "The original attachment is missing or has changed.";
            if (data.Error.empty() && !preview.empty())
            {
                std::string sheet;
                if (References::ReadBytes(project, preview, sheet, 32 * 1024 * 1024))
                {
                    data.Preview = std::make_shared<std::vector<uint8_t>>(sheet.begin(), sheet.end());
                    data.FrameTimesMs = times;
                }
            }
            return data;
        });
    }
    Refresh();
}

void CreatorPinPage::Point(float x, float y)
{
    if (!m_Active)
        return;
    if (m_Mode == Mode::Browse || m_Mode == Mode::Inspect)
    {
        StopAudio();
        m_ShowCard = false;
        Refresh();
        return;
    }
    auto* surface = m_Root->FindById("StudioPinSurface"_sid);
    if (!m_Ready || !surface || surface->GetLayoutWidth() <= 0 || surface->GetLayoutHeight() <= 0)
        return Warn("Open a saved scene with a game camera.");
    auto ray = m_View.ToRay({(x - surface->GetLayoutX()) / surface->GetLayoutWidth(),
                             (y - surface->GetLayoutY()) / surface->GetLayoutHeight()});
    m_Ray = ray;
    if (!m_Ray)
        return Warn("Choose a spot inside the game picture.");
    // The first mesh hit can queue a pick structure, then uncover another mesh.
    // Retry the original ray while those jobs publish, even if the camera moves.
    m_Point.reset();
    m_Frame = m_View.Frame;
    m_PickDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    Refresh();
    Warn("Finding the surface…");
    ResolvePick();
}

void CreatorPinPage::ResolvePick()
{
    if (!m_Ray)
        return;
    if (!m_Ready || std::chrono::steady_clock::now() >= m_PickDeadline)
    {
        m_Ray.reset();
        return Warn("Could not find a surface. Choose a spot again.");
    }
    const auto& app = Service().Workspace();
    Mathematics::WorldPosition position;
    if (app.PickSurface && app.PickSurface(*m_Ray, position))
    {
        m_Point = position;
        m_Ray.reset();
        m_ShowCard = true;
        Refresh();
    }
}

bool CreatorPinPage::CanPlaceImage() const
{
    if (!m_File.Bytes || !m_Picture || !m_Picture->Displayed || m_Reading.IsValid())
        return false;
    const auto ext = LowerCaseExtension(PathFromUtf8(m_File.Name));
    return Pins::IsPhoto(ext) && GetAssetTypeFromExtension(ext) == AssetType::Texture;
}

void CreatorPinPage::BeginPlacement()
{
    if (!CanPlaceImage() || m_Object)
        return;
    if (m_Mode == Mode::Inspect)
    {
        const auto* pin = Selected();
        if (!pin || !AllowSwitch())
            return;
        m_Point = pin->Position;
        m_Frame = pin->Frame;
        m_Mode = Mode::Create;
    }
    else if (m_Mode != Mode::Create || m_Task || m_Link || !Field("PinText"_sid).empty() ||
             !Field("PinLink"_sid).empty())
        return Warn("Save the note first, then choose Place in game.");
    StopAudio();
    m_Object = true;
    Refresh();
}

void CreatorPinPage::Save()
{
    if (!m_Ready || !m_Point)
        return Warn("Choose a spot in the game first.");
    if (m_Mode == Mode::Move)
        return Change(Action::Move);
    if (m_Mode != Mode::Create || m_Reading.IsValid())
        return;
    if (Recording())
        return Warn("Finish or discard the recording before pinning it.");
    StopAudio();

    if (m_Object)
    {
        if (!CanPlaceImage())
            return Warn("Choose a supported picture first.");
        const auto* pin = Selected();
        CreatorImagePlacement::Request request{m_View, *m_Point, Author(), m_File.Name,
            pin ? pin->Latest : std::string{}, m_WidthTenths * 0.1f, m_Picture->Transparent};
        request.View.Frame = m_Frame;
        const bool started = m_Placement.Begin(std::move(request), Service().BoundProjectRoot(), m_File.Bytes,
                                               m_File.Source, Service().ReferenceJobs());
        return Warn(started ? "Importing image…" : "Could not start placement. Check the scene and try again.");
    }

    ReviewPin draft;
    draft.Author = Author();
    draft.Position = *m_Point;
    draft.Frame = m_Frame;
    draft.Scene = m_Scene;
    draft.Text = Field("PinText"_sid);
    draft.Task = m_Task;
    draft.File = m_File.Name;
    if (m_Link)
        draft.Link = Field("PinLink"_sid);
    if (draft.Text.empty() && draft.File.empty() && draft.Link.empty())
        return Warn("Write a note, add a link or attach a file.");
    const auto page = Field("PinPage"_sid);
    if (!page.empty() && LowerCaseExtension(PathFromUtf8(draft.File)) == ".pdf")
    {
        auto [end, ec] = std::from_chars(page.data(), page.data() + page.size(), draft.Page);
        if (ec != std::errc{} || end != page.data() + page.size() || draft.Page < 1 || draft.Page > 100000)
            return Warn("Enter a page number from 1 to 100000.");
    }
    if (!m_File.Bytes)
        return Submit(draft);

    m_Pending = draft;
    m_Pending.FrameTimesMs = m_File.FrameTimesMs;
    m_Saving = Service().ReferenceJobs().Submit([project = Service().BoundProjectRoot(), bytes = m_File.Bytes,
                                                sheet = m_File.FrameTimesMs.empty() ? nullptr : m_File.Preview] {
        auto digest = References::SaveBytes(project, *bytes);
        std::string preview;
        if (!digest.empty() && sheet)
            preview = References::SaveBytes(project, {reinterpret_cast<const char*>(sheet->data()), sheet->size()});
        return std::pair{std::move(digest), std::move(preview)};
    });
    Warn(m_Saving.IsValid() ? "Saving attachment…" : "Could not start saving the pin.");
}

void CreatorPinPage::Submit(const ReviewPin& draft)
{
    const auto id = Pins::Place(Service().Session(), draft, "Game View");
    if (id.empty())
        return Warn("Could not save. Check the name, HTTPS link and project folder.");
    m_ImageUndo = false;
    m_Undo = Undo{id, id, Action::Remove, draft.Position, draft.Frame};
    Browse();
    Reload();
    Select(id);
}

void CreatorPinPage::Change(Action action)
{
    const auto* pin = Selected();
    if (!pin || !m_Ready || (action == Action::Move && !m_Point))
        return;
    if (action != Action::Reply && !AllowSwitch())
        return;
    const auto reply = Field("PinReply"_sid);
    if (action == Action::Reply && reply.empty())
        return Warn("Write a reply first.");
    const auto latest = Pins::Change(Service().Session(), *pin, action, Author(), reply,
                                      m_Point.value_or(pin->Position), m_Frame);
    if (latest.empty())
        return Warn("Unable to update this pin. Reopen it and try again.");
    const auto id = pin->Id;
    m_ImageUndo = false;
    if (action == Action::Reply)
        m_Undo.reset();
    else
    {
        const auto reverse = action == Action::Remove ? Action::Restore : action == Action::Resolve ?
            Action::Reopen : action == Action::Reopen ? Action::Resolve : Action::Move;
        m_Undo = Undo{id, latest, reverse, pin->Position, pin->Frame};
    }
    if (action == Action::Resolve)
        m_ShowResolved = true;
    Browse();
    Reload();
    if (action != Action::Remove)
        Select(id);
}

void CreatorPinPage::UndoChange()
{
    if (m_ImageUndo)
    {
        m_ImageUndo = false;
        const bool undone = Service().Slots().UndoImage();
        Refresh();
        return Warn(undone ? "Removed the image object." : "A newer edit is active. Review the scene history first.");
    }
    if (!m_Undo)
        return;
    const auto current = std::ranges::find(m_Pins, m_Undo->Id, &ReviewPin::Id);
    if (current == m_Pins.end() || current->Latest != m_Undo->Latest ||
        Pins::Change(Service().Session(), *current, m_Undo->Action, Author(), {}, m_Undo->Position, m_Undo->Frame).empty())
        return Warn("This pin changed. Open the latest version first.");
    const auto id = m_Undo->Id;
    m_Undo.reset();
    Browse();
    Reload();
    Select(id);
}

void CreatorPinPage::Reload()
{
    const auto& history = Service().Session().Timeline();
    m_Version = history.Version();
    m_Pins = Pins::ForScene(history, m_Scene);
    auto* points = m_Root->FindById("StudioPinPoints"_sid);
    if (!points)
        return;
    auto previous = std::move(m_Markers);
    m_Markers.clear();
    std::vector<std::unique_ptr<UIElement>> pending;
    std::vector<Dropdown::Option> choices;
    auto* ui = m_Root->GetOwnerManager();
    for (auto it = m_Pins.rbegin(); it != m_Pins.rend(); ++it)
    {
        const auto& pin = *it;
        if (pin.Removed || (pin.Resolved && !m_ShowResolved))
            continue;
        choices.push_back({pin.Id, pin.Author + " · " + pin.Text, ""});
        if (!ui || m_Markers.size() >= 128)
            continue;
        auto container = std::make_unique<UIElement>();
        if (!ui->InstantiateLayoutChildrenFromAssetPath(container.get(), kMarkerPath))
            continue;
        auto* button = container->FindById<Button>("StudioMarker"_sid).Get();
        auto* icon = container->FindById("StudioMarkerIcon"_sid);
        if (!button || !icon)
            continue;
        const auto ext = LowerCaseExtension(PathFromUtf8(pin.File));
        Symbol(*icon, ext, pin.Resolved);
        UIUtil::SetClassPresent(*button, "studio-pin-photo", Pins::IsPhoto(ext));
        UIUtil::SetClassPresent(*button, "studio-pin-video", Pins::IsVideo(ext));
        UIUtil::SetClassPresent(*button, "studio-pin-audio", IsAudio(ext));
        UIUtil::SetClassPresent(*button, "studio-pin-document", ext == ".pdf");
        UIUtil::SetClassPresent(*button, "studio-pin-done", pin.Resolved);
        button->SetTooltip(pin.Author + " · " + pin.Text);
        button->SetOnClick([this, id = pin.Id](const UIEvent&) {
            if (m_Active && !Saving() && id != m_Id && AllowSwitch())
                Select(id);
            else if (m_Active && id == m_Id)
            {
                m_ShowCard = true;
                Refresh();
            }
        });
        auto& marker = m_Markers.emplace_back();
        marker.Id = pin.Id;
        marker.Container = UIElement::MakeWeakRef(container.get());
        marker.Position = pin.Position;
        if (Pins::IsPhoto(ext))
        {
            marker.Photo = pin.Digest;
            const auto prior = std::ranges::find(previous, pin.Id, &Marker::Id);
            if (prior != previous.end() && prior->Photo == marker.Photo)
                marker.Thumbnail = std::move(prior->Thumbnail);
        }
        pending.push_back(std::move(container));
    }
    for (auto& marker : previous)
        if (auto* root = marker.Container.Get(); root && marker.Thumbnail)
            if (auto* slot = root->FindById("StudioMarkerPicture"_sid))
                CreatorProjectPages::ClearPreview(marker.Thumbnail, *slot);
    points->RemoveAllChildren();
    for (auto& widget : pending)
        points->AddChild(std::move(widget));
    if (auto* menu = m_Root->FindById<Dropdown>("PinChoice"_sid).Get())
    {
        choices.insert(choices.begin(), {"", choices.empty() ? "No open pins" : "Choose a pin", ""});
        const auto selected = std::ranges::find(choices, m_Id, &Dropdown::Option::value);
        menu->SetOptions(choices, selected == choices.end() ? 0 : static_cast<int>(selected - choices.begin()));
    }
    Refresh();
}

void CreatorPinPage::ClearMarkers()
{
    for (auto& marker : m_Markers)
        if (auto* root = marker.Container.Get(); root && marker.Thumbnail)
            if (auto* slot = root->FindById("StudioMarkerPicture"_sid))
                CreatorProjectPages::ClearPreview(marker.Thumbnail, *slot);
    m_Markers.clear();
    m_ThumbnailJob = {};
}

void CreatorPinPage::LoadThumbnail(Marker& marker, UIElement& root)
{
    if (!marker.Thumbnail)
    {
        // Decode one visible attachment at a time. Full-size images never live in the marker list.
        if (m_ThumbnailJob.IsValid() && !m_ThumbnailJob.IsDone())
            return;
        auto picture = std::make_shared<CreatorProjectPages::Picture>();
        picture->Path = Editor::CaptureOutputDirectory() / ("pin-" + GUID::Generate().ToCompactString() + ".png");
        m_ThumbnailJob = Service().ReferenceJobs().Submit([project = Service().BoundProjectRoot(),
                                                           digest = marker.Photo, picture] {
            std::string bytes;
            if (References::ReadBytes(project, digest, bytes, 64 * 1024 * 1024))
                CreatorProjectPages::WritePreview(*picture,
                    {reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()}, 384);
            picture->Ready.store(true);
            return picture->Valid;
        });
        if (m_ThumbnailJob.IsValid())
            marker.Thumbnail = std::move(picture);
        return;
    }
    if (!marker.Thumbnail->Ready.load())
        return;
    marker.Embedded = true;
    if (!marker.Thumbnail->Valid)
        return;
    if (auto* picture = root.FindById("StudioMarkerPicture"_sid))
        CreatorProjectPages::DisplayPreview(*marker.Thumbnail, *picture);
    if (auto* box = root.FindById("StudioMarkerBox"_sid))
        box->AddClass("studio-pin-embedded");
    if (auto* icon = root.FindById("StudioMarkerIcon"_sid))
        icon->AddClass("hidden");
}

void CreatorPinPage::PositionImage()
{
    auto* preview = m_Root->FindById("StudioPlacementPreview"_sid);
    if (!preview || !preview->GetParent() || !m_Point || !CanPlaceImage())
        return Show("StudioPlacementPreview"_sid, false);
    const auto image = m_View.FitImage(*m_Point, m_WidthTenths * 0.1f, m_Picture->Width, m_Picture->Height);
    const auto rect = image ? m_View.ProjectImage(*image) : std::nullopt;
    Show("StudioPlacementPreview"_sid, rect.has_value());
    if (!rect)
        return;
    const auto width = preview->GetParent()->GetLayoutWidth();
    const auto height = preview->GetParent()->GetLayoutHeight();
    UI::Layout::SetAbsolutePosition(*preview, {rect->X * width, rect->Y * height,
                                              rect->Width * width, rect->Height * height});
}

void CreatorPinPage::PositionMarkers()
{
    if (m_Object)
        return PositionImage();
    for (auto& marker : m_Markers)
    {
        auto* widget = marker.Container.Get();
        if (!widget)
            continue;
        Locate(*widget, m_View, marker.Position);
        if (!marker.Embedded && !marker.Photo.empty() && !widget->HasClass("hidden"))
            LoadThumbnail(marker, *widget);
    }
    auto* ghost = m_Root->FindById("StudioPinGhost"_sid);
    if (ghost && m_Point)
        Locate(*ghost, m_View, *m_Point);
}

void CreatorPinPage::Refresh()
{
    const auto* pin = Selected();
    const bool create = m_Mode == Mode::Create;
    const bool edit = create || m_Mode == Mode::Move;
    const bool inspect = pin && m_Mode == Mode::Inspect;
    const bool file = !m_File.Name.empty();
    const auto ext = LowerCaseExtension(PathFromUtf8(m_File.Name));
    Mark("CreatorStudio"_sid, "studio-pinning", m_Active && m_ShowCard);
    Mark("PinBrowse"_sid, "studio-pin-current", !edit);
    Mark("PinNew"_sid, "studio-pin-current", edit);
    Mark("PinTask"_sid, "studio-primary", m_Task);
    Mark("PinAddLink"_sid, "studio-primary", m_Link);
    Show("StudioPinCard"_sid, m_Active && m_ShowCard);
    Show("StudioPinGhost"_sid, m_Ready && edit && m_Point.has_value() && !m_Object);
    Show("StudioPinPoints"_sid, m_Ready && !m_Object);
    if (!m_Object || !m_Ready || !m_Point)
        Show("StudioPlacementPreview"_sid, false);
    const bool place = CanPlaceImage();
    Show("PinPurpose"_sid, create && !pin && place);
    Show("PinDraft"_sid, !m_Object);
    Show("PinDrop"_sid, !m_Object);
    Show("PinSize"_sid, m_Object);
    Show("PinImageNotice"_sid, m_Object);
    Show("PinPlaceExisting"_sid, inspect && place);
    Show("PinSavedText"_sid, inspect && pin->Text != m_File.Name);
    Mark("PinReview"_sid, "studio-primary", !m_Object);
    Mark("PinObject"_sid, "studio-primary", m_Object);
    Text("PinWidth"_sid, std::format("{:.1f} m", m_WidthTenths * 0.1f));
    Show("PinLibrary"_sid, m_Mode == Mode::Browse && !m_Pins.empty());
    Show("PinDetails"_sid, inspect);
    Show("PinConversation"_sid, inspect);
    Show("PinManage"_sid, inspect);
    Show("PinTrace"_sid, inspect);
    Show("PinEdit"_sid, create);
    Show("PinIdentity"_sid, edit || inspect);
    Mark("PinIdentity"_sid, "studio-responding", inspect);
    Show("PinReply"_sid, inspect);
    Show("PinSend"_sid, inspect);
    Show("PinLink"_sid, m_Link);
    Show("PinPage"_sid, ext == ".pdf");
    Show("PinAudio"_sid, m_Audio && create && !m_Object);
    Show("PinListen"_sid, (create || inspect) && IsAudio(ext) && m_File.Bytes && !Recording());
    Show("PinStopRecording"_sid, Recording());
    Show("PinRecord"_sid, m_AudioPhase != NotePhase::Requesting && m_AudioPhase != NotePhase::Encoding);
    Text("PinRecord"_sid, m_AudioPhase == NotePhase::Recording ?
        std::format("Finish  ·  0:{:02}", m_Seconds) : "Record voice note");
    Text("PinStopRecording"_sid, m_AudioPhase == NotePhase::Requesting ? "Cancel" : "Discard recording");
    Text("PinListen"_sid, m_AudioPhase == NotePhase::Playing ? "Stop playback" : "Play note");
    Text("PinPrivacy"_sid, m_AudioPhase == NotePhase::Requesting ? "Allow microphone access to record." :
        m_AudioPhase == NotePhase::Recording ? "Recording. Stops after one minute." :
        m_AudioPhase == NotePhase::Encoding ? "Preparing your voice note…" :
        "Record up to one minute. Audio stays in the project when you pin it.");
    Show("PinActions"_sid, edit);
    Show("PinDetach"_sid, file);
    Show("PinLocation"_sid, edit || inspect);
    Show("PinOpenRow"_sid, inspect && (file || !pin->Link.empty()));
    Show("PinOpenFile"_sid, inspect && file);
    Show("PinVisit"_sid, inspect && !pin->Link.empty());
    Show("PinThread"_sid, inspect && !pin->Replies.empty());
    Show("PinFileLabel"_sid, file || m_Reading.IsValid());
    Show("PinPreview"_sid, m_Picture && m_Picture->Displayed);
    if (auto* icon = m_Root->FindById("PinTypeIcon"_sid))
        Symbol(*icon, ext, pin && pin->Resolved);
    if (auto* icon = m_Root->FindById("StudioPinSymbol"_sid))
        Symbol(*icon, ext, false);
    if (auto* undo = m_Root->FindById("PinUndo"_sid))
    {
        undo->SetEnabled(m_Undo.has_value() || m_ImageUndo);
        undo->SetTooltip(m_ImageUndo ? "Undo the image placement" : "Undo the latest pin change");
    }
    for (const auto& marker : m_Markers)
        if (auto* root = marker.Container.Get())
            if (auto* button = root->FindById("StudioMarker"_sid))
                UIUtil::SetClassPresent(*button, "studio-pin-selected", m_Id == marker.Id);
    Text("PinTitle"_sid, m_Object ? "Place image" : create ? "New pin" : edit ? "Move pin" : inspect ? Title(*pin) : "Pins");
    Text("PinCompleted"_sid, m_ShowResolved ? "Hide resolved" : "Show resolved");
    Text("PinAttachLabel"_sid, file ? "Change file" : "Choose or drop a file");
    Text("PinTask"_sid, m_Task ? "Task" : "Make task");
    Text("PinAddLink"_sid, m_Link ? "Remove link" : "Add link");
    Text("PinSave"_sid, m_Object ? "Place image" : create ? "Pin here" : "Move here");
    Text("PinImageNotice"_sid, Service().Session().InPlay()
        ? "The image goes into Assets. Stop Play and choose Apply Selected to keep the object."
        : "The image goes into Assets. Save the scene to keep the object.");
    std::string description = m_File.Name;
    if (inspect && pin->Page)
        description += "   ·   p. " + std::to_string(pin->Page);
    if (!m_File.FrameTimesMs.empty())
    {
        description += "\nFrames at";
        for (const auto time : m_File.FrameTimesMs)
            description += std::format("   {:.2f}s", time * 0.001);
    }
    Text("PinFileLabel"_sid, m_Reading.IsValid() ? "Reading…" : description);
    if (inspect)
    {
        Text("PinByline"_sid, pin->Author + "   ·   Frame " + std::to_string(pin->Frame));
        Text("PinSavedText"_sid, pin->Text);
        Text("PinResolve"_sid, pin->Resolved ? "Reopen" : "Resolve");
        std::string replies;
        for (const auto& id : pin->Replies)
            if (const auto* item = Service().Session().Timeline().Find(id))
                replies += (replies.empty() ? "" : "\n\n") + item->Author + "   " + item->Summary;
        Text("PinThread"_sid, replies);
    }
    const auto* position = inspect ? &pin->Position : m_Point ? &*m_Point : nullptr;
    Text("PinLocation"_sid, position ?
        std::format("X {:.2f}    Y {:.2f}    Z {:.2f}", position->X, position->Y, position->Z) :
        "Click the spot you want to mark.");
    Warn({});
    Text("StudioPinHint"_sid, !m_Ready ? "Open a saved scene with a game camera." :
        edit ? (m_Point ? "Click again to adjust the location." : "Choose a spot in the game.") :
        "Select a pin or add a new one.");
}

bool CreatorPinPage::Recording() const
{
    return m_AudioPhase == NotePhase::Requesting || m_AudioPhase == NotePhase::Recording ||
           m_AudioPhase == NotePhase::Encoding;
}

bool CreatorPinPage::HasDraft() const
{
    if (m_Mode == Mode::Inspect)
        return !Field("PinReply"_sid).empty();
    return m_Mode == Mode::Create && (!Field("PinText"_sid).empty() || !Field("PinLink"_sid).empty() ||
           m_File.Bytes || m_Reading.IsValid() || Recording());
}

bool CreatorPinPage::AllowSwitch()
{
    if (!HasDraft())
        return true;
    m_ShowCard = true;
    Refresh();
    Warn(m_Mode == Mode::Inspect ? "Send or clear your reply first." :
        m_Object ? "Place or cancel this image first." : "Pin or cancel this draft first.");
    return false;
}

void CreatorPinPage::Record()
{
    if (m_Mode != Mode::Create || !m_Audio || Editor::DebugInputScope::Active())
        return;
    if (m_AudioPhase == NotePhase::Recording)
        m_Note.Finish();
    else if (!Recording())
    {
        if (m_File.Bytes || m_Reading.IsValid())
            return Warn("Remove the current attachment before recording.");
        m_Note.Record();
    }
    PollAudio();
}

void CreatorPinPage::Listen()
{
    if (Editor::DebugInputScope::Active() || Recording() || !m_File.Bytes ||
        !IsAudio(LowerCaseExtension(PathFromUtf8(m_File.Name))))
        return;
    if (m_AudioPhase == NotePhase::Playing)
        StopAudio();
    else
        m_Note.Play(m_File.Bytes);
    Refresh();
    PollAudio();
}

void CreatorPinPage::StopAudio()
{
    m_Note.Cancel();
    m_AudioPhase = NotePhase::Idle;
    m_Seconds = 0;
}

void CreatorPinPage::PollAudio()
{
    const auto phase = m_Note.Poll();
    if (phase == NotePhase::Ready)
    {
        auto bytes = m_Note.TakeRecording();
        Detach();
        m_Audio = false;
        Attachment voice;
        voice.Name = "Voice note.wav";
        voice.Bytes = std::make_shared<std::string>(std::move(bytes));
        return Present(std::move(voice));
    }
    if (phase == NotePhase::Error)
    {
        auto message = m_Note.Error();
        StopAudio();
        Refresh();
        return Warn(std::move(message));
    }
    const auto seconds = phase == NotePhase::Recording ? m_Note.Seconds() : 0;
    if (m_AudioPhase != phase)
    {
        m_AudioPhase = phase;
        m_Seconds = seconds;
        Refresh();
    }
    else if (seconds != m_Seconds)
    {
        m_Seconds = seconds;
        Text("PinRecord"_sid, std::format("Finish  ·  0:{:02}", seconds));
    }
}

void CreatorPinPage::PickFile()
{
    if (Recording())
        return Warn("Finish or discard the recording first.");
    if (Editor::DebugInputScope::Active())
        return;
    const auto path = Platform::SelectFile(Service().BoundProjectRoot(), "All Files", "*.*");
    if (!path.empty())
        Attach(path, true);
}

void CreatorPinPage::Attach(const fs::path& path, bool picked)
{
    if (Recording())
        return Warn("Finish or discard the recording first.");
    const auto project = Service().BoundProjectRoot();
    const auto input = path.is_absolute() ? path : project / path;
    StopAudio();
    m_Reading = Service().ReferenceJobs().Submit([project, input, picked, simulated = Editor::DebugInputScope::Active()] {
        Attachment data;
        auto read = [&] {
            std::error_code ec;
            if (simulated)
            {
                const auto resolved = fs::canonical(input, ec);
                if (ec)
                    return false;
                const auto relative = resolved.lexically_relative(fs::canonical(project, ec));
                if (ec || relative.empty() || *relative.begin() != "Assets")
                    return false;
            }
            if (!fs::is_regular_file(fs::symlink_status(input, ec)))
                return false;
            const auto name = PromptFiles::NameOf(input);
            if (!name)
                return false;
            SharedFileReader stream(input);
            const auto size = stream.Size();
            if (size <= 0 || static_cast<uint64_t>(size) > References::kMaxAttachment)
                return false;
            data.Name = *name;
            if (!picked)
                data.Source = input;
            data.Bytes = std::make_shared<std::string>(static_cast<size_t>(size), '\0');
            if (stream.Read(data.Bytes->data(), data.Bytes->size()) != size)
                return false;
            if (Pins::IsVideo(LowerCaseExtension(input)))
            {
                auto preview = PromptFiles::Load(input, project);
                if (preview.File && preview.File->Kind == PromptFileKind::Image)
                {
                    data.FrameTimesMs = std::move(preview.File->FrameTimesMs);
                    data.Preview = std::make_shared<std::vector<uint8_t>>(preview.File->Bytes.begin(),
                                                                          preview.File->Bytes.end());
                }
            }
            return true;
        };
        if (!read())
            data.Error = "Choose a readable file up to 256 MB.";
        if (picked)
            Platform::ReleaseTransientFiles({input});
        return data;
    });
    Refresh();
    if (!m_Reading.IsValid())
        Warn("Unable to start reading the file.");
}

void CreatorPinPage::Detach()
{
    StopAudio();
    m_Reading = {};
    m_File = {};
    m_Object = false;
    if (auto* image = m_Root->FindById("StudioPlacementPreview"_sid))
        UI::Layout::DisableBackgroundOverride(*image);
    if (auto* image = m_Root->FindById("StudioPinGhostPicture"_sid))
        UI::Layout::DisableBackgroundOverride(*image);
    Mark("StudioPinGhostBox"_sid, "studio-pin-embedded", false);
    Show("StudioPinSymbol"_sid, true);
    Show("StudioPinGhostPicture"_sid, false);
    if (auto* image = m_Root->FindById("PinPreview"_sid))
        CreatorProjectPages::ClearPreview(m_Picture, *image);
    m_Picture.reset();
    Fill("PinPage"_sid, "");
}

void CreatorPinPage::Present(Attachment data)
{
    if (!data.Error.empty())
    {
        Refresh();
        return Warn(std::move(data.Error));
    }
    Detach();
    m_File = std::move(data);
    if (Pins::IsPhoto(LowerCaseExtension(PathFromUtf8(m_File.Name))) && m_File.Bytes && m_File.Bytes->size() <= 32 * 1024 * 1024)
        m_File.Preview = std::make_shared<std::vector<uint8_t>>(m_File.Bytes->begin(), m_File.Bytes->end());
    if (m_File.Preview)
        m_Picture = CreatorProjectPages::LoadPreview(m_File.Preview);
    Refresh();
}

void CreatorPinPage::Export()
{
    if (Editor::DebugInputScope::Active() || !m_File.Bytes || m_Exporting.IsValid())
        return;
#if defined(__EMSCRIPTEN__)
    Warn(Platform::DownloadFile(m_File.Name, *m_File.Bytes) ? "Download started." : "Download unavailable.");
#else
    const auto path = Platform::SaveFile(PathFromUtf8(m_File.Name), "All Files", "*.*");
    if (path.empty())
        return;
    m_Exporting = Service().ReferenceJobs().Submit([path, bytes = m_File.Bytes] {
        std::error_code ec;
        return fs::symlink_status(path, ec).type() == fs::file_type::not_found &&
               FileSystem::ReplaceFileContents(path, *bytes);
    });
    Warn(m_Exporting.IsValid() ? "Saving a copy…" : "Could not start saving.");
#endif
}

void CreatorPinPage::Poll()
{
    PollAudio();
    if (m_Exporting.IsValid() && m_Exporting.IsDone())
    {
        bool ok = false;
        Warn(m_Exporting.TryGetResult(ok) && ok ? "Saved a copy." : "Choose a new file in a writable folder.");
        m_Exporting = {};
    }
    if (m_Reading.IsValid() && m_Reading.IsDone())
    {
        Attachment attachment;
        const bool ok = m_Reading.TryGetResult(attachment);
        m_Reading = {};
        if (ok)
            Present(std::move(attachment));
        else
            Warn("Unable to read the attachment.");
    }
    if (m_Picture && m_Picture->Ready.load() && !m_Picture->Displayed)
    {
        if (m_Picture->Valid)
        {
            if (auto* image = m_Root->FindById("PinPreview"_sid))
            {
                CreatorProjectPages::DisplayPreview(*m_Picture, *image);
                Show("PinPreview"_sid, true);
                if (Pins::IsPhoto(LowerCaseExtension(PathFromUtf8(m_File.Name))))
                {
                    if (auto* ghost = m_Root->FindById("StudioPinGhostPicture"_sid))
                        CreatorProjectPages::DisplayPreview(*m_Picture, *ghost);
                    if (auto* placement = m_Root->FindById("StudioPlacementPreview"_sid))
                        CreatorProjectPages::DisplayPreview(*m_Picture, *placement);
                    Mark("StudioPinGhostBox"_sid, "studio-pin-embedded", true);
                    Show("StudioPinSymbol"_sid, false);
                }
            }
        }
        else
            m_Picture.reset();
        Refresh();
    }
    if (m_Placement.Busy())
    {
        std::string message;
        if (m_Placement.Poll(Service().Slots(), Service().ReferenceJobs(), message))
        {
            m_Placement = {};
            if (message.empty())
            {
                m_ImageUndo = true;
                m_Undo.reset();
                Browse();
                Reload();
                message = "Image placed in the scene.";
            }
            Warn(std::move(message));
        }
    }
    if (m_Saving.IsValid() && m_Saving.IsDone())
    {
        std::pair<std::string, std::string> content;
        const bool ok = m_Saving.TryGetResult(content);
        m_Saving = {};
        m_Pending.Digest = std::move(content.first);
        m_Pending.Preview = std::move(content.second);
        if (ok && !m_Pending.Digest.empty() && m_Pending.Scene == m_Scene &&
            (m_Pending.FrameTimesMs.empty() || !m_Pending.Preview.empty()))
            Submit(m_Pending);
        else
            Warn("Could not save this attachment. Your draft is still here.");
        m_Pending = {};
    }
}

void CreatorPinPage::Update(bool shown)
{
    if (!m_Root)
        return;
    const auto& session = Service().Session();
    if (m_Epoch != session.Epoch())
    {
        Reset();
        m_Epoch = session.Epoch();
    }
    if (!shown)
    {
        if (m_Active)
        {
            StopAudio();
            m_Active = false;
            m_Ray.reset();
            Show("StudioPinLayer"_sid, false);
            Show("StudioPinCard"_sid, false);
            Mark("CreatorStudio"_sid, "studio-pinning", false);
        }
        Poll();
        return;
    }
    const auto& picture = Service().Workspace().GetPicture;
    const bool ready = picture && picture(m_View);
    const bool entered = !m_Active;
    if (ready && m_View.Scene != m_Scene)
    {
        Reset();
        m_Scene = m_View.Scene;
    }
    const bool refresh = !m_Active || m_Ready != ready;
    m_Active = true;
    m_Ready = ready;
    Show("StudioPinLayer"_sid, true);
    if (m_Version != session.Timeline().Version())
        Reload();
    if (entered && m_Markers.empty() && m_Mode == Mode::Browse)
    {
        m_Mode = Mode::Create;
        m_ShowCard = true;
    }
    if (refresh)
        Refresh();
    Poll();
    ResolvePick();
    if (m_Ready)
        PositionMarkers();
}
} // namespace GameEngine::CreatorSession
