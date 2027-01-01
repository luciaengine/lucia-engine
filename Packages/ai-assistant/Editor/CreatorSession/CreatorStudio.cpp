#include "CreatorStudio.h"

#include "AiAssistantPanelService.h"
#include "CreatorBackupPage.h"
#include "CreatorPinPage.h"
#include "CreatorPins.h"
#include "CreatorProjectPages.h"
#include "CreatorReferences.h"
#include "CreatorSessionService.h"
#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "Editor/Settings/SettingsStore.h"
#include "Engine/Build/GameConfig.h"
#include "Input/KeyCodes.h"
#include "LiveTuningPanel.h"
#include "Platform/SpeechInput.h"
#include "Projects/Creator/ProjectBackupStore.h"
#include "PromptFiles/PromptMarks.h"
#include "PromptPanel.h"
#include "PromptTuning.h"
#include "Types/FormatNumber.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/DockspaceElement.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Mount.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/TreeView.h"
#include "UI/Interaction/Selection.h"
#include "UI/StyleUtil.h"
#include "UI/UIManager.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <ranges>
#include <unordered_map>

namespace GameEngine::CreatorSession
{
namespace
{
using State = LiveDirection::State;
using json = nlohmann::json;

CreatorSessionService& Service() { return CreatorSessionService::Get(); }

std::string Elapsed(int64_t then)
{
    if (!then)
        return "Earlier";
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const auto minutes = (now - then) / 60000;
    if (minutes < 1)
        return "Just now";
    if (minutes < 60)
        return std::to_string(minutes) + " min";
    if (minutes < 1440)
        return std::to_string(minutes / 60) + " hr";
    return std::to_string(minutes / 1440) + " d";
}

std::string Number(double value)
{
    return FormatFloat(static_cast<float>(value), 4);
}

std::string ShortLine(std::string text)
{
    const auto end = text.find_first_of("\n\r");
    if (end != std::string::npos)
        text.resize(end);
    return text;
}

bool HasInk(const Activity& event)
{
    if (event.Details.contains("files"))
        for (const auto& file : event.Details.at("files"))
            if (file.is_object() && file.contains("marks") && file.at("marks").is_number() && file.at("marks") != 0)
                return true;
    return false;
}

class Branches final : public TreeChangeTrackingProvider
{
public:
    void Refresh(const CreatorTimeline& history)
    {
        const auto& entries = history.Entries();
        m_Rows.clear();
        m_Rows.resize(entries.size() + 1);
        m_Index.clear();
        for (TreeId id = 1; id < m_Rows.size(); ++id)
        {
            const auto& event = entries[id - 1];
            auto& row = m_Rows[id];
            row.Label = event.Id == history.Head() ? "Current  ·  " : "";
            if (event.Kind == "variation")
                row.Label += "Variation  ·  ";
            if (!event.Outcome.empty())
                row.Label += event.Outcome + "  ·  ";
            row.Label += ShortLine(event.Kind == "playtest" && !event.Source.empty() ? event.Source : event.Summary);
            if (row.Label.empty())
                row.Label = event.Kind;
            const auto parent = m_Index.find(event.Parent);
            m_Rows[parent == m_Index.end() ? 0 : parent->second].Children.push_back(id);
            m_Index[event.Id] = id;
        }
        for (auto& row : m_Rows)
            std::ranges::reverse(row.Children);
        MarkStructureChanged();
    }

    TreeId Index(const std::string& id) const
    {
        const auto it = m_Index.find(id);
        return it == m_Index.end() ? 0 : it->second;
    }

    int GetRootCount() const override { return GetChildCount(0); }
    TreeId GetRootId(int index) const override { return GetChildId(0, index); }
    int GetChildCount(TreeId parent) const override
    {
        return parent < m_Rows.size() ? static_cast<int>(m_Rows[parent].Children.size()) : 0;
    }
    TreeId GetChildId(TreeId parent, int index) const override
    {
        return index >= 0 && index < GetChildCount(parent) ? m_Rows[parent].Children[index] : 0;
    }
    const char* GetLabel(TreeId id) const override { return id < m_Rows.size() ? m_Rows[id].Label.c_str() : ""; }
    bool IsExpandable(TreeId id) const override { return GetChildCount(id) > 0; }

private:
    struct Row
    {
        std::vector<TreeId> Children;
        std::string Label;
    };
    std::vector<Row> m_Rows;
    std::unordered_map<std::string, TreeId> m_Index;
};

class Studio final : public Editor::AssetBoundDockPanel
{
public:
    Studio();
    ~Studio() override;
    void Tick();
    bool Leave();

private:
    void OnLayoutBound() override { OnLayoutReconciled(); }
    void OnLayoutReconciled() override;
    template<class T = UIElement> T* Find(StringId id) { return dynamic_cast<T*>(FindById(id)); }
    void Press(StringId id, std::function<void()> callback);
    void Visible(StringId id, bool visible);
    void LabelText(StringId id, const std::string& text);
    void Style(StringId id, const char* name, bool enabled);
    void Notice(const std::string& text);
    void DrawStatus();
    void Submit();
    void Dictate();
    void History();
    void Select(TreeId id);
    void More(std::string id);
    void Details();
    void Picture();
    void Variation(const std::string& id);
    void Drawer(std::string name);
    void PresentDrawer();
    void RefreshForm();
    void LoadProject();

    UI::Interaction::SelectionModel m_Selection;
    Branches m_Branches;
    TreeView* m_Tree = nullptr;
    TextField* m_Input = nullptr;
    Dropdown* m_Choice = nullptr;
    Dropdown* m_Filter = nullptr;
    UIElement* m_Drawer = nullptr;
    Mount* m_Mount = nullptr;
    CreatorBackupPage m_Backups;
    CreatorPinPage m_Pins;
    PromptTuning m_Control;
    Platform::SpeechInput m_Speech;
    std::array<std::string, 3> m_Cards;
    std::string m_Review, m_Selected, m_Message, m_Open, m_Author, m_Parent;
    References::Source m_Source;
    std::string m_Hint, m_Transcript, m_Take;
    std::shared_ptr<CreatorProjectPages::Picture> m_Picture;
    std::vector<PromptFile> m_Files, m_Requested;
    JobSystem::TaskHandle m_Reading;
    uint64_t m_Epoch = UINT64_MAX;
    uint64_t m_Version = UINT64_MAX;
    uint64_t m_Time = 0;
    size_t m_File = 0;
    bool m_Original = false;
    bool m_Recent = true;
    bool m_Detail = false;
    bool m_Options = false;
    bool m_Star = false;
    bool m_Spoken = false;
    bool m_DrawerPending = false;
    bool m_Mark = false;
    bool m_Hud = false;
    bool m_Changing = false;
    bool m_FirstShow = true;
};

Studio::Studio()
    : AssetBoundDockPanel("Studio", "ai-assistant", "Editor/UI/panels/CreatorStudio.uxml",
                          "Editor/UI/panels/CreatorStudio.css"),
      m_Control([this](const std::string& text) { Notice(text); })
{
    SetId("CreatorStudio");
    AddClass("gameview-studio");
    RegisterEventHandler(kEventKeyDown, [this](UIEvent& e) {
        if (e.Key == Input::kKeyCode_Escape)
        {
            if (!m_Open.empty())
                Drawer({});
            else if (m_Detail)
                m_Detail = false;
            else if (m_Options)
                m_Options = false;
            else
                Service().ShowStudio(false);
            e.Stop();
        }
    });
}

Studio::~Studio()
{
    m_Speech.Cancel();
}

void Studio::Visible(StringId id, bool visible) { Style(id, "hidden", !visible); }

void Studio::Style(StringId id, const char* name, bool enabled)
{
    if (auto* el = Find(id))
        UIUtil::SetClassPresent(*el, name, enabled);
}

void Studio::LabelText(StringId id, const std::string& text)
{
    if (auto* label = Find<Label>(id); label && label->GetText() != text)
        label->SetText(text);
}

void Studio::Press(StringId id, std::function<void()> callback)
{
    if (auto* button = Find<Button>(id))
        button->SetOnClick([callback = std::move(callback)](const UIEvent&) { callback(); });
}

void Studio::Notice(const std::string& text)
{
    m_Message = text;
    LabelText("PromptTuneNotice"_sid, text);
}

void Studio::LoadProject()
{
    m_Speech.Cancel();
    m_Spoken = false;
    m_Epoch = Service().Session().Epoch();
    const auto& root = Service().BoundProjectRoot();
    auto title = PathToUtf8(root.filename());
    std::error_code ec;
    if (std::filesystem::is_regular_file(root / "game.config", ec))
        title = LoadGameConfig(root / "game.config").gameName;
    LabelText("StudioTitle"_sid, title);
    m_Cards = {};
    m_Review.clear();
    m_Selected.clear();
    m_Version = UINT64_MAX;
    m_Requested.clear();
    m_Source = {};
    m_Files.clear();
    m_Parent.clear();
    m_Selection.Clear();
    m_Reading = {};
    m_Open.clear();
    m_Detail = false;
    m_Recent = true;
    m_Options = false;
    m_FirstShow = true;
    m_Input->SetValueWithoutNotify("");
    m_Control.UseControl();
    Notice("");
}

void Studio::OnLayoutReconciled()
{
    auto* composer = Find("StudioComposer"_sid);
    m_Choice = Find<Dropdown>("PromptTuneChoice"_sid);
    m_Filter = Find<Dropdown>("StudioFilterChoice"_sid);
    m_Tree = Find<TreeView>("StudioBranches"_sid);
    m_Drawer = Find("StudioDrawerContent"_sid);
    m_Mount = m_Drawer && !m_Drawer->GetChildren().empty()
        ? dynamic_cast<Mount*>(m_Drawer->GetChildren().front().get()) : nullptr;
    m_Input = Find<TextField>("StudioInput"_sid);
    if (!composer || !m_Choice || !m_Filter || !m_Tree || !m_Drawer || !m_Input)
        return;

    m_Pins.Bind(*this, [this] { Drawer({}); }, [this](std::string id) { More(std::move(id)); });
    m_Backups.Bind(*this, [this] { Drawer("Project versions"); });
    m_Control.Bind(*composer);
    m_Control.UseControl();
    m_Filter->SetOptions({{"recent", "Recent", ""}, {"requests", "Requests", ""}, {"edits", "Edits", ""},
                          {"marks", "Pen marks", ""}, {"tests", "Playtests", ""}});
    m_Filter->SetOnValueChanged([this](const std::string&) { m_Version = UINT64_MAX; });
    m_Tree->SetDataProvider(&m_Branches);
    m_Tree->SetSelectionModel(&m_Selection);
    m_Tree->SetKeyboardSingleSelectOnly(true);
    m_Tree->SetIconSize(16.0f);
    m_Tree->SetOnRowBound([](TreeId id, UIElement* row) {
        const auto& entries = Service().Session().Timeline().Entries();
        if (!row || !id || id > entries.size())
            return;
        const auto& event = entries[id - 1];
        const bool pen = HasInk(event);
        const bool voice = !pen && event.Source.starts_with("Voice");
        UIUtil::SetClassPresent(*row, "studio-trace-pen", pen);
        UIUtil::SetClassPresent(*row, "studio-trace-voice", voice);
        UIUtil::SetClassPresent(*row, "studio-trace-pin", !pen && !voice && event.Kind == "pin");
        UIUtil::SetClassPresent(*row, "studio-trace-test", event.Kind == "playtest");
        UIUtil::SetClassPresent(*row, "studio-trace-branch", event.Kind == "variation");
    });
    m_Tree->SetOnSelectionChanged([this](TreeId id) { Select(id); });
    m_Input->RegisterEventHandler(kEventKeyDown, [this](UIEvent& e) {
        if (e.Key == Input::kKeyCode_Enter)
        {
            Submit();
            e.Stop();
        }
    });
    m_Input->SetOnValueChanging([this](const std::string& value) {
        if (m_Changing)
            return;
        if (m_Speech.IsRunning())
            m_Speech.Cancel();
        const auto state = m_Control.Direction().Status();
        if (state == State::Preview || state == State::NeedsAssistant)
            m_Control.Stop();
        if (value.empty())
        {
            m_Spoken = false;
            m_Requested.clear();
            m_Parent.clear();
        }
        m_Message.clear();
    });
    Press("StudioClose"_sid, [] { Service().ShowStudio(false); });
    Press("StudioPlay"_sid, [] {
        if (const auto& action = Service().Workspace().TogglePlay)
            action();
    });
    Press("StudioInvite"_sid, [this] {
        if (const auto& invite = Service().Workspace().Invite)
            invite(*this);
    });
    Press("StudioBackup"_sid, [this] {
        Drawer("Backups");
        if (m_Open == "Backups")
            m_Backups.Refresh();
    });
    Press("StudioPeople"_sid, [this] { Drawer("Team"); });
    Press("StudioTeam"_sid, [this] { Drawer("Team"); });
    Press("StudioChat"_sid, [this] { Drawer("AI Assistant"); });
    Press("StudioPins"_sid, [this] { Drawer("Pins"); });
    Press("StudioFiles"_sid, [this] { Drawer("Assets"); });
    Press("StudioTests"_sid, [this] { Drawer("Playtests"); });
    Press("StudioDismiss"_sid, [this] { Drawer({}); });
    Press("StudioHistory"_sid, [this] {
        const bool show = !m_Open.empty() || !m_Recent;
        Drawer({});
        m_Detail = false;
        m_Recent = show;
    });
    Press("StudioFilter"_sid, [this] {
        Visible("StudioFilterChoice"_sid, m_Filter->HasClass("hidden"));
    });
    for (size_t i = 0; i < m_Cards.size(); ++i)
        Press(HashStringId("StudioEvent" + std::to_string(i)), [this, i] { More(m_Cards[i]); });
    Press("StudioViewAll"_sid, [this] { More(m_Cards.front()); });
    Press("StudioBack"_sid, [this] { m_Detail = false; });
    Press("StudioParent"_sid, [this] {
        if (const auto* item = Service().Session().Timeline().Find(m_Selected))
            More(item->Parent);
    });
    Press("StudioOriginal"_sid, [this] { m_Original = !m_Original; Picture(); });
    Press("StudioNextFile"_sid, [this] {
        if (!m_Files.empty())
            m_File = (m_File + 1) % m_Files.size();
        m_Original = false;
        Picture();
    });
    Press("StudioVariation"_sid, [this] { Variation(m_Selected); });
    Press("StudioVariant"_sid, [this] { Variation(m_Review); });
    Press("StudioControl"_sid, [this] { m_Options = !m_Options; });
    Press("StudioMic"_sid, [this] { Dictate(); });
    Press("StudioSend"_sid, [this] { Submit(); });
    Press("StudioHud"_sid, [this] {
        m_Hud = !m_Hud;
        if (const auto& show = Service().Workspace().ShowGameOverlay)
            show(m_Hud);
        if (auto* toggle = Find<Button>("StudioHud"_sid))
            toggle->SetText(m_Hud ? "Hide game UI" : "Show game UI");
        m_Options = false;
    });
    Press("StudioMark"_sid, [this] {
        if (m_Open != "AI Assistant")
            Drawer("AI Assistant");
        m_Mark = true;
    });
    Press("StudioUndo"_sid, [this] {
        const auto state = m_Control.Direction().Status();
        if (state == State::Preview || state == State::NeedsAssistant)
            m_Control.Stop();
        else if (const auto& undo = Service().Workspace().Undo)
            undo();
    });
    Press("StudioApply"_sid, [this] { m_Control.Apply(); });
    m_FirstShow = true;
    m_Version = UINT64_MAX;
}

void Studio::Dictate()
{
    if (Editor::DebugInputScope::Active())
        return;
    if (m_Speech.IsRunning())
        return m_Speech.Finish();
    if (!Platform::SpeechInput::IsAvailable())
        return Notice("Dictation is unavailable here. Type a change or use keyboard dictation.");
    if (m_Control.Direction().Status() == State::Preview || m_Control.Direction().Status() == State::NeedsAssistant)
        m_Control.Stop();
    m_Transcript.clear();
    m_Spoken = false;
    if (m_Control.Direction().Status() == State::Idle && !m_Input->GetValue().empty())
        m_Transcript = m_Input->GetValue() + " ";
    Platform::SpeechInput::Callbacks callbacks;
    callbacks.Transcript = [this](const std::string& words) {
        if (!words.empty())
        {
            m_Spoken = true;
            m_Input->SetValueWithoutNotify(m_Transcript + words);
        }
    };
    callbacks.State = [this](bool listening, const std::string& status) {
        Notice(status);
        if (!listening && m_Spoken && m_Input->GetValue() != m_Transcript && status.empty())
            Submit();
    };
    callbacks.Levels = [this](const Platform::SpeechInput::LevelArray& levels) {
        for (size_t bar = 0; bar < 7; ++bar)
        {
            const auto id = HashStringId("StudioBar" + std::to_string(bar));
            const int height = std::clamp(static_cast<int>(levels[bar + 1] * 4), 0, 3);
            for (int i = 0; i < 4; ++i)
                Style(id, ("studio-bar-" + std::to_string(i)).c_str(), i == height);
        }
    };
    m_Speech.Start(std::move(callbacks));
}

void Studio::Submit()
{
    if (m_Speech.IsRunning())
        return m_Speech.Finish();
    const auto text = m_Input->GetValue();
    if (text.empty())
        return;
    m_Options = false;
    auto& service = Service();
    if (!service.Live().Playing() || m_Choice->GetSelectedValue().empty())
    {
        if (m_Open != "AI Assistant")
            Drawer("AI Assistant");
        AiAssistantPanelService::Prefill(text, service.BoundProjectRoot(), {},
            {m_Author, m_Spoken ? "Voice" : "Keyboard", m_Parent});
        m_Parent.clear();
        m_Requested.clear();
        m_Spoken = false;
        m_Input->SetValueWithoutNotify("");
        return;
    }
    if (m_Control.Submit(text, m_Requested, m_Spoken ? "Voice" : "Keyboard", m_Parent, m_Author))
    {
        m_Parent.clear();
        m_Requested.clear();
        m_Spoken = false;
    }
}

void Studio::DrawStatus()
{
    const auto& app = Service().Workspace();
    Visible("StudioOther"_sid, app.ParticipantCount && app.ParticipantCount() > 1);
    const auto& live = Service().Live();
    const bool playing = live.Playing();
    Visible("StudioPlayDot"_sid, playing);
    LabelText("StudioPlayText"_sid, playing ? "Playing" : "Play");
    const auto& change = m_Control.Direction();
    const bool preview = change.Status() == State::Preview;
    const bool waiting = change.Status() == State::NeedsAssistant;
    Visible("StudioApply"_sid, preview);
    Visible("StudioSend"_sid, !preview && !waiting);
    Visible("StudioChooser"_sid, m_Options);
    Visible("StudioVariant"_sid, !m_Review.empty());
    Visible("StudioMark"_sid, playing);
    const auto key = m_Choice->GetSelectedValue();
    const auto* field = Service().Tuning().FindKey(key);
    std::string control = "Tools";
    std::string value;
    if (field && playing)
    {
        const auto slash = field->Label.find(" / ");
        control = slash == std::string::npos ? field->Label : field->Label.substr(slash + 3);
        if (preview)
            value = Number(change.Start()) + "  to  " + Number(change.Value());
        else if (const auto current = live.ValueFor(key))
            value = Number(*current);
        if (!value.empty() && !field->Unit.empty())
            value += " " + field->Unit;
    }
    else
        value = playing ? "Select an object" : "Start Play to tune";
    LabelText("StudioControlLabel"_sid, control);
    LabelText("StudioValues"_sid, value);
    if (auto* bar = Find("StudioComposer"_sid))
    {
        if (auto* stop = bar->FindById("PromptTuneStop"_sid))
            UIUtil::SetClassPresent(*stop, "hidden", !waiting);
        if (auto* message = dynamic_cast<Label*>(bar->FindById("PromptTuneNotice"_sid)))
        {
            if (!waiting && !m_Message.empty() && message->GetText() != m_Message)
                message->SetText(m_Message);
            UIUtil::SetClassPresent(*message, "hidden", preview || (m_Message.empty() && !waiting));
        }
    }
}

std::string Property(const json& object, std::string_view key)
{
    const auto value = object.find(key);
    return value != object.end() && value->is_string() ? value->get<std::string>() : std::string{};
}

void Studio::History()
{
    const auto& history = Service().Session().Timeline();
    const auto minute = std::chrono::duration_cast<std::chrono::minutes>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    if (m_Version == history.Version() && m_Time == static_cast<uint64_t>(minute))
        return;
    if (m_Version != history.Version())
    {
        m_Branches.Refresh(history);
        m_Tree->RefreshFromProvider();
        if (m_Detail)
            Details();
    }
    m_Version = history.Version();
    m_Time = minute;
    const auto filter = m_Filter->GetSelectedValue();
    m_Cards = {};
    m_Review.clear();
    size_t i = 0;
    for (const auto& event : std::views::reverse(history.Entries()))
    {
        const auto& kind = event.Kind;
        const bool request = kind == "prompt" || kind == "variation" || kind == "note" ||
                             kind == "pin" || kind == "direction" || kind == "generation";
        if (request && m_Review.empty())
            m_Review = event.Id;
        if (i == m_Cards.size())
        {
            if (!m_Review.empty())
                break;
            continue;
        }
        const bool edit = kind == "edit" || kind == "undo" || kind == "redo";
        if (filter == "requests" ? !request :
            filter == "edits" ? !edit :
            filter == "tests" ? kind != "playtest" :
            filter == "marks" ? !HasInk(event) :
            !request && kind != "playtest" && kind != "intent" &&
                (!edit || (kind == "edit" && history.LastRequest(event.Id))))
            continue;
        const std::string n = std::to_string(i);
        m_Cards[i++] = event.Id;
        const bool system = event.Author == "Lucia";
        const bool other = !system && event.Author != "You" && event.Author != "Editor";
        const auto avatar = HashStringId("StudioAvatar" + n);
        Style(avatar, "studio-portrait-a", !system && !other);
        Style(avatar, "studio-portrait-b", other);
        Style(avatar, "studio-system", system);
        Style(avatar, "studio-flame", system && !m_Star);
        Style(avatar, "studio-star", system && m_Star);
        const auto icon = HashStringId("StudioSource" + n);
        const bool pen = HasInk(event);
        const bool voice = !pen && event.Source.starts_with("Voice");
        const bool test = !pen && !voice && (kind == "playtest" || edit);
        Style(icon, "studio-icon-pen", pen);
        Style(icon, "studio-icon-mic", voice);
        Style(icon, "studio-icon-checked", test);
        Style(icon, "studio-icon-chat", !test && !pen && !voice);
        LabelText(HashStringId("StudioActor" + n), event.Author + "  ·  " + Elapsed(event.TimeMs));
        const bool namedTest = kind == "playtest" && !event.Source.empty();
        LabelText(HashStringId("StudioWhat" + n), namedTest ? event.Source + "  ·  " + event.Outcome : ShortLine(event.Summary));
    }
    for (size_t j = 0; j < m_Cards.size(); ++j)
        Visible(HashStringId("StudioEvent" + std::to_string(j)), j < i);
    Visible("StudioEmpty"_sid, !i);
    if (!i)
        LabelText("StudioEmpty"_sid, history.Entries().empty() ? "Your first command, note or playtest will appear here."
                                                               : "No matching activity yet.");
}

void Studio::More(std::string id)
{
    auto& history = Service().Session().Timeline();
    if (id.empty() && !history.Entries().empty())
        id = history.Entries().back().Id;
    m_Detail = m_Recent = true;
    m_Open.clear();
    m_Options = false;
    auto* entry = history.Find(id);
    std::vector<TreeId> parents;
    for (auto* parent = entry ? history.Find(entry->Parent) : nullptr; parent; parent = history.Find(parent->Parent))
        parents.push_back(m_Branches.Index(parent->Id));
    for (const auto ancestor : std::views::reverse(parents))
        m_Tree->SetExpanded(ancestor, true);
    const auto index = m_Branches.Index(id);
    Select(index);
    if (index)
    {
        m_Selection.SetSingle(index);
        m_Tree->SetExpanded(index, true);
        m_Tree->SyncSelectionVisuals();
        m_Tree->ScrollToItem(index);
    }
}

void Studio::Select(TreeId id)
{
    const auto& entries = Service().Session().Timeline().Entries();
    m_Selected = id && id <= entries.size() ? entries[id - 1].Id : "";
    m_File = 0;
    m_Original = false;
    m_Hint.clear();
    if (auto* scroll = Find<ScrollView>("StudioEventScroll"_sid))
        scroll->SetScrollY(0);
    Details();
}

std::string LocationText(const json& data)
{
    std::string text;
    const auto file = Property(data, "file");
    if (!file.empty() && !Pins::IsPhoto(LowerCaseExtension(PathFromUtf8(file))) && Property(data, "preview").empty())
        text += "\n" + file;
    if (const auto page = data.find("page"); page != data.end() && page->is_number_integer() && *page > 0)
        text += "  ·  Page " + page->dump();
    if (const auto frame = data.find("frame"); frame != data.end() && frame->is_number_integer())
        text += "\nFrame " + frame->dump();
    if (const auto p = data.find("point"); p != data.end() && p->is_array() && p->size() == 3 &&
        p->at(0).is_number() && p->at(1).is_number() && p->at(2).is_number())
    {
        text += "  ·  X " + FormatFixed(p->at(0).get<double>(), 2) +
                "  Y " + FormatFixed(p->at(1).get<double>(), 2) + "  Z " + FormatFixed(p->at(2).get<double>(), 2);
    }
    if (data.contains("width") && data.at("width").is_number() &&
        data.contains("height") && data.at("height").is_number())
        text += "\n" + FormatFixed(data.at("width").get<double>(), 2) + " × " +
                FormatFixed(data.at("height").get<double>(), 2) + " m";
    return text;
}

void Studio::Details()
{
    const auto& history = Service().Session().Timeline();
    const auto* event = history.Find(m_Selected);
    const auto* request = history.LastRequest(m_Selected);
    const auto source = References::ForActivity(request);
    std::string title = "No history yet";
    std::string body = "Commands, edits and playtests appear as you work.";
    if (event)
    {
        title = event->Author + " · " + event->Source + " · " + Elapsed(event->TimeMs);
        body = event->Summary;
        if (event->Details.contains("guest") && event->Details.at("guest") == true)
        {
            if (const auto caption = Property(event->Details, "caption"); !caption.empty())
                body += "\n" + caption;
        }
        if (!event->Outcome.empty())
            body += "  ·  " + event->Outcome;
        if (const auto* image = event->PlacedImage())
            body += LocationText(*image);
        else if (event->Kind == "pin" || event->Kind == "pinChange")
            body += LocationText(event->Details);
        else if (event->Details.contains("inversePatch") && event->Details.contains("typedPatch"))
        {
            const auto& before = event->Details.at("inversePatch");
            for (const auto& [field, value] : event->Details.at("typedPatch").items())
                if (before.contains(field))
                    body += "\n" + field + "   " + before.at(field).dump() + " to " + value.dump();
        }
        if (event->Details.contains("from") && event->Details.contains("to"))
            body += "\n" + event->Details.at("from").dump() + " to " + event->Details.at("to").dump();
    }
    LabelText("StudioEventInfo"_sid, title);
    LabelText("StudioEventBody"_sid, body);
    Visible("StudioParent"_sid, event && !event->Parent.empty());
    Visible("StudioVariation"_sid, request != nullptr);
    if (source != m_Source)
    {
        m_Source = source;
        m_Files.clear();
        m_Reading = {};
        if (source.CanRead())
            m_Reading = Service().ReferenceJobs().Submit([project = Service().BoundProjectRoot(), source] {
                return References::Read(project, source);
            });
    }
    m_Hint.clear();
    if (m_Reading.IsValid())
        m_Hint = "Reading references…";
    else if (source.Type == References::Source::Kind::Pending)
        m_Hint = "Saving references…";
    else if (source.CanRead() && m_Files.empty())
        m_Hint = "Reference unavailable";
    Picture();
}

void Studio::Picture()
{
    auto* slot = Find("StudioPicture"_sid);
    if (!slot)
        return;
    CreatorProjectPages::ClearPreview(m_Picture, *slot);
    auto text = m_Hint;
    bool marked = false;
    if (m_File < m_Files.size())
    {
        const auto& file = m_Files[m_File];
        marked = file.Marks != nullptr;
        text = m_Original && marked ? file.Marks->SourceName : file.Name;
        if (marked)
        {
            size_t marks = 0;
            for (const auto& layer : file.Marks->Layers)
                marks += layer.size();
            text += " · " + std::to_string(marks) + (marks == 1 ? " pen stroke" : " pen strokes");
        }
        if (!file.FrameTimesMs.empty())
        {
            text += "\nFrames in seconds";
            for (uint32_t t : file.FrameTimesMs)
                text += "  " + Number(t / 1000.0);
        }
        if (file.Kind == PromptFileKind::Image)
        {
            const auto& bytes = marked && m_Original ? file.Marks->SourceBytes : file.Bytes;
            m_Picture = CreatorProjectPages::LoadPreview(std::make_shared<std::vector<uint8_t>>(bytes.begin(), bytes.end()));
        }
    }
    LabelText("StudioEvidence"_sid, text);
    Visible("StudioEvidence"_sid, !text.empty());
    Visible("StudioNextFile"_sid, m_Files.size() > 1);
    Visible("StudioOriginal"_sid, marked);
    const auto* event = Service().Session().Timeline().Find(m_Selected);
    Visible("StudioBranchActions"_sid, marked || m_Files.size() > 1 || (event && !event->Parent.empty()));
    if (auto* original = Find<Button>("StudioOriginal"_sid))
        original->SetText(m_Original ? "With marks" : "Original");
}

void Studio::Variation(const std::string& id)
{
    const auto* request = Service().Session().Timeline().LastRequest(id);
    if (!request)
        return;
    if (Property(request->Details, "mode") == "generate" &&
        (Property(request->Details, "kind") == "image" || Property(request->Details, "kind") == "video"))
    {
        m_Take = Property(request->Details, "jobId");
        Drawer("Assets");
        return;
    }
    if (Property(request->Details, "mode") != "tune")
    {
        Service().AskForVariation(request->Id);
        if (m_Open != "AI Assistant")
            Drawer("AI Assistant");
        return;
    }
    if (request->Details.contains("files") && !request->Details.at("files").empty())
    {
        const auto digest = Property(request->Details, "referenceDigest");
        if (digest.empty() || digest != m_Source.Digest || m_Files.empty())
        {
            More(request->Id);
            return;
        }
    }
    const auto& text = m_Input->GetValue();
    if (!text.empty() && text != request->Summary && m_Control.Direction().Status() == State::Idle)
        return Notice("Finish or clear the current draft first.");
    if (!m_Control.UseControl(Property(request->Details, "key"), Property(request->Details, "target")))
        return Notice("Select the original object and control in Play first.");
    m_Control.Stop();
    m_Parent = request->Id;
    m_Requested = request->Details.contains("files") ? m_Files : std::vector<PromptFile>{};
    m_Spoken = false;
    m_Input->SetValueWithoutNotify("Another variation of " + request->Summary);
    m_Detail = m_Options = false;
    Notice(m_Requested.empty() ? "Edit the variation, then press Enter to preview." :
                                 "Variation with " + m_Requested.front().Name + ". Press Enter to review.");
}

void Studio::Drawer(std::string name)
{
    if (name == "Pins")
        m_Speech.Cancel();
    m_Open = name == m_Open ? "" : std::move(name);
    m_Options = false;
    m_DrawerPending = !m_Open.empty();
    m_Mark = false;
    PresentDrawer();
}

void Studio::PresentDrawer()
{
    const bool chat = m_Open == "AI Assistant";
    const bool backups = m_Open == "Backups";
    Visible("StudioBackupPage"_sid, backups);
    Visible("StudioDrawerContent"_sid, !backups);
    const bool pins = m_Open == "Pins";
    const bool tools = !m_Open.empty() && !chat && !backups && !pins;
    if (!m_Mount)
    {
        auto slot = std::make_unique<Mount>();
        slot->AddClass("mount");
        slot->AddClass("studio-hosted");
        m_Mount = slot.get();
        m_Drawer->AddChild(std::move(slot));
    }
    const auto& getPanel = Service().Workspace().Panel;
    UIElement* target = (tools || chat) && getPanel ? getPanel(chat ? "AIAssistant" : "LiveTuning") : nullptr;
    // The existing panels own the conversation, drafts, jobs and connection. Move their
    // display here while the regular dock is out of the way. Detach before restoring it.
    if (m_Mount->GetTarget() != target)
    {
        if (auto* previous = m_Mount->GetTarget())
            previous->RemoveClass("studio-hosted");
        m_Mount->SetTarget(target);
        if (target)
            target->AddClass("studio-hosted");
    }
    if (auto* assistant = dynamic_cast<PromptPanel*>(target); assistant && m_Mark && assistant->MarkGame())
        m_Mark = false;
    if (auto* tuning = dynamic_cast<LiveTuningPanel*>(target); tuning && m_DrawerPending)
    {
        if (auto* pages = tuning->Pages(); pages && pages->Ready())
        {
            using Page = CreatorProjectPages::Page;
            pages->Show(m_Open == "Assets" ? Page::Assets : m_Open == "Team" ? Page::Team :
                        m_Open == "Project versions" ? Page::Versions : Page::Play);
            if (m_Open == "Assets" && !m_Take.empty())
                pages->DraftTake(m_Take);
            m_Take.clear();
            m_DrawerPending = false;
        }
    }
    Visible("StudioDrawer"_sid, !m_Open.empty() && !pins);
    Visible("StudioComposer"_sid, m_Open.empty() && !m_Detail);
    LabelText("StudioDrawerName"_sid, m_Open);
    const auto nav = [this](const std::string& id, bool selected) {
        Style(HashStringId("Studio" + id), "studio-primary", selected);
        Style(HashStringId("StudioIcon" + id), "studio-on-accent", selected);
    };
    nav("History", m_Open.empty() && m_Recent);
    nav("Chat", chat);
    nav("Files", tools && m_Open != "Team");
    nav("Team", m_Open == "Team");
    nav("Pins", pins);
}

void Studio::RefreshForm()
{
    const auto width = GetLayoutWidth();
    const auto height = GetLayoutHeight();
    const bool narrow = width < 1010 || height < 690;
    const bool compact = width < 1440 || height < 880;
    m_Tree->SetRowHeight(compact ? 25.0f : 29.0f);
    Style("CreatorStudio"_sid, "studio-compact", compact && !narrow);
    Style("CreatorStudio"_sid, "studio-narrow", narrow);
    Visible("StudioRecent"_sid, m_Recent && !m_Detail && m_Open != "Pins" && (!narrow || m_Open.empty()));
    Visible("StudioDetails"_sid, m_Detail && m_Open != "Pins" && (!narrow || m_Open.empty()));
    Visible("StudioTitle"_sid, width > 630);
    Visible("StudioPeople"_sid, width > 530);
    Visible("StudioComposerGrip"_sid, width > 520);
}

void Studio::Tick()
{
    if (!IsLayoutBound() || !m_Input || !m_Choice || !m_Tree || !m_Filter || !m_Drawer)
        return;
    if (m_Epoch != Service().Session().Epoch() || (!m_Epoch && m_FirstShow))
        LoadProject();
    m_Speech.Poll();
    if (m_FirstShow)
    {
        m_Backups.Refresh();
        auto prefs = Editor::OpenEditorPreferences();
        std::string logo;
        std::string error;
        prefs.Load(&error);
        prefs.TryGetString("ui.studioLogo", logo);
        int64_t accent = 0;
        Style("CreatorStudio"_sid, "studio-default", !prefs.TryGetInt64("ui.accentColor", accent));
        if (const auto& show = Service().Workspace().ShowGameOverlay)
            show(m_Hud);
        m_Star = logo == "star";
        Style("StudioBrand"_sid, "studio-star", m_Star);
        Style("StudioBrand"_sid, "studio-flame", !m_Star);
        m_Control.UseControl();
        m_FirstShow = false;
    }
    m_Control.Update();
    History();
    if (m_Reading.IsValid() && m_Reading.IsDone())
    {
        if (!m_Reading.TryGetResult(m_Files) || m_Files.empty())
            m_Hint = "The original reference is unavailable.";
        m_Reading = {};
        Picture();
    }
    if (m_Picture && m_Picture->Ready.load() && !m_Picture->Displayed)
    {
        if (m_Picture->Valid)
        {
            if (auto* slot = Find("StudioPicture"_sid))
                CreatorProjectPages::DisplayPreview(*m_Picture, *slot);
        }
        else
        {
            m_Picture.reset();
            LabelText("StudioEvidence"_sid, "Unable to display this reference.");
        }
    }
    PresentDrawer();
    m_Pins.Update(m_Open == "Pins");
    m_Backups.Update();
    DrawStatus();
    RefreshForm();
}

bool Studio::Leave()
{
    m_Speech.Cancel();
    m_Pins.Update(false);
    if (m_Pins.Saving())
        return false;
    if (m_Control.Active())
        m_Control.SetActive(false);
    if (m_Mount && m_Mount->GetTarget())
    {
        m_Mount->GetTarget()->RemoveClass("studio-hosted");
        m_Mount->SetTarget(nullptr);
    }
    if (auto* slot = Find("StudioPicture"_sid))
        CreatorProjectPages::ClearPreview(m_Picture, *slot);
    m_FirstShow = true;
    m_Open.clear();
    m_Detail = m_Options = false;
    m_Version = UINT64_MAX;
    AddClass("hidden");
    return true;
}
} // namespace

void UpdateStudio()
{
    auto& service = Service();
    const auto& app = service.Workspace();
    auto* root = app.MainRoot ? app.MainRoot() : nullptr;
    if (!root)
        return;
    const bool expanded = root->HasClass("studio-expanded");
    if (!expanded && !service.StudioRequested())
        return;
    auto* dock = dynamic_cast<DockspaceElement*>(root->FindById("dock"_sid));
    if (!dock)
        return;
    if (!expanded)
    {
        if (!dock->IsMaximized() && dock->ToggleMaximizeLeaf("GameView"))
            root->AddClass("studio-own-max");
        else if (!root->FindById("GameViewViewport"_sid))
            return service.ShowStudio(false);
        root->AddClass("studio-expanded");
        if (!root->HasClass("play-fullscreen-gameview"))
        {
            root->AddClass("studio-own-header");
            root->AddClass("play-fullscreen-gameview");
        }
        return;
    }

    auto* viewport = root->FindById("GameViewViewport"_sid);
    auto* parent = viewport ? viewport->GetParent() : nullptr;
    auto* studio = parent ? dynamic_cast<Studio*>(parent->FindById("CreatorStudio"_sid)) : nullptr;
    if (!service.StudioRequested() || !parent)
    {
        if (studio && !studio->Leave())
            return;
        if (app.Backups)
            app.Backups->CloseView();
        if (app.ShowGameOverlay)
            app.ShowGameOverlay(true);
        if (root->HasClass("studio-own-max") && dock->IsMaximized())
            dock->ToggleMaximizeLeaf("GameView");
        if (root->HasClass("studio-own-header"))
            root->RemoveClass("play-fullscreen-gameview");
        root->RemoveClass("studio-own-header");
        root->RemoveClass("studio-own-max");
        root->RemoveClass("studio-expanded");
        service.ShowStudio(false);
        return;
    }
    if (!studio)
    {
        auto panel = std::make_unique<Studio>();
        studio = panel.get();
        parent->AddChild(std::move(panel));
    }
    studio->RemoveClass("hidden");
    studio->Tick();
}
} // namespace GameEngine::CreatorSession
