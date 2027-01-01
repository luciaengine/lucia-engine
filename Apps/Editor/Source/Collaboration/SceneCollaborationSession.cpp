#include "Collaboration/SceneCollaborationSession.h"
#include <format>
#include "Mathematics/Interpolation.h"

#include "Collaboration/CursorLabels.h"
#include "GameView/GameViewSnapshots.h"
#include "UI/UIManager.h"
#include "Types/Base64.h"
#include "Core/Engine.h"
#include "Panels/ConfirmActionModal.h"
#include "Panels/WebPanel.h"
#include "Platform/Shell.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Checkbox.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/TextField.h"
#include "UI/UIEvents.h"
#include "Platform/Clipboard.h"
#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "Editor/EditorPaths.h"
#include "Engine/Build/CancellableShellProcess.h"
#include "Platform/Process.h"
#include "JobSystem/JobChannel.h"
#include "Platform/HttpClient.h"
#include "SceneView/SceneViewport/SceneViewport.h"
#include "SceneView/SceneViewport/SceneViewportRegistry.h"
#include "Types/PathUtils.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <utility>

#include <nlohmann/json.hpp>

namespace GameEngine::Editor
{
namespace
{
using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;
using namespace std::chrono_literals;

constexpr auto kPresenceInterval = 67ms;
constexpr auto kRetryInterval = 1s;
constexpr auto kLocalPresenceTimeout = 2s;
constexpr std::size_t kMaxPeers = 12;
constexpr std::array kPermissions{"board", "cursors", "edits", "chat", "calls", "directions", "gameView", "livePen"};

std::vector<std::string> SelectedPermissions(UIElement& form)
{
    std::vector<std::string> selected;
    for (const auto* name : kPermissions)
        if (auto* box = form.FindById<Checkbox>(HashStringId(name)).Get(); box && box->IsChecked())
            selected.emplace_back(name);
    return selected;
}

std::string Environment(const char* key)
{
    if (const auto* value = std::getenv(key))
        return value;
    return {};
}

bool IsRoomIdentifier(std::string_view name)
{
    constexpr std::string_view characters =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
    return !name.empty() && name.size() <= 80 && name.find_first_not_of(characters) == std::string_view::npos;
}

struct Peer
{
    CollaborationCursor Marker;
    std::string Scene;
    std::string View;
};

std::vector<Peer> ReadPeers(const Json& answer, const std::string& localId)
{
    std::vector<Peer> peers;
    const auto list = answer.find("peers");
    if (list == answer.end() || !list->is_array() || list->size() > kMaxPeers)
        return peers;
    for (const auto& entry : *list)
    {
        if (!entry.is_object())
            continue;
        const std::string id = entry.value("id", std::string{});
        const std::string name = entry.value("name", std::string{});
        if (!IsRoomIdentifier(id) || id == localId || name.empty() || name.size() > 192)
            continue;
        const auto cursor = entry.find("cursor");
        if (cursor == entry.end() || !cursor->is_object())
            continue;
        const float x = cursor->value("x", -1.0f);
        const float y = cursor->value("y", -1.0f);
        if (!(x >= 0.0f && x <= 1.0f && y >= 0.0f && y <= 1.0f))
            continue;
        const std::string scene = cursor->value("scene", std::string{});
        const std::string view = cursor->value("view", std::string{});
        if (scene.empty() || scene.size() > 300 || !IsRoomIdentifier(view))
            continue;
        peers.push_back({{id, name, {x, y}}, scene, view});
    }
    return peers;
}

struct NetworkState
{
    std::atomic<bool> Cancel{false};
    std::mutex Mutex;
    std::optional<HttpClient::HttpResponse> Answer;
};

struct Configuration
{
    std::string Relay;
    std::string Room;
    std::string Endpoint;
    std::string Key;
    std::string Name;
};

Configuration MakeConfiguration(std::string relay, std::string room, std::string key, std::string name)
{
    std::string endpoint = relay + "/v1/rooms/" + room;
    return {std::move(relay), std::move(room), std::move(endpoint), std::move(key), std::move(name)};
}

std::string FindRelayRuntime()
{
    if (auto path = Environment("LUCIA_COLLAB_NODE"); !path.empty())
        return path;
#if defined(__APPLE__)
    // Finder launches don't inherit the shell's Node paths.
    const auto home = PathFromUtf8(Environment("HOME"));
    for (const auto& candidate : { home / ".local/node/bin/node", std::filesystem::path("/opt/homebrew/bin/node"),
                                  std::filesystem::path("/usr/local/bin/node") })
    {
        std::error_code error;
        if (std::filesystem::is_regular_file(candidate, error))
            return PathToUtf8(candidate);
    }
#endif
    return "node";
}

struct RelayStartup
{
    CancellableShellProcess Process;
    std::atomic<bool> Cancel{false};
    std::atomic<bool> Exited{false};
    std::mutex Mutex;
    std::optional<Configuration> Ready;
};

std::optional<Configuration> ReadConfiguration()
{
    auto base = Environment("LUCIA_COLLAB_RELAY");
    const auto room = Environment("LUCIA_COLLAB_ROOM");
    auto key = Environment("LUCIA_COLLAB_HOST_TOKEN");
    if (key.empty()) key = Environment("LUCIA_COLLAB_TOKEN");
    auto name = Environment("LUCIA_COLLAB_NAME");
    while (!base.empty() && base.back() == '/')
        base.pop_back();
    if (!(base.starts_with("https://") || base.starts_with("http://127.0.0.1:")) ||
        base.find_first_of("?#\r\n") != std::string::npos || !IsRoomIdentifier(room) || key.size() < 24 || key.size() > 512 ||
        name.empty() || name.size() > 48 || !HttpClient::IsAvailable())
        return std::nullopt;

    return MakeConfiguration(std::move(base), room, std::move(key), std::move(name));
}
} // namespace

class SceneCollaborationSession::State
{
public:
    State(Configuration config)
        : Config(std::move(config)),
          Channel(EngineCore::GetInstance().GetJobSystem(), {.Name = "Collaboration presence", .MaxRunning = 1}),
          Network(std::make_shared<NetworkState>())
    {
    }

    ~State() { Network->Cancel.store(true); }

    void Send(const char* operation, const Json& request)
    {
        const auto shared = Network;
        Operation = operation;
        const std::string endpoint = std::format("{}/{}", Config.Endpoint,
                                                 Operation == "companion" ? "invite" : operation);
        const auto key = Session.empty() ? Config.Key : Session;
        const std::string payload = request.dump(-1, ' ', false, Json::error_handler_t::replace);
        // A sync can carry the roster, a private direction and one new pen page
        // alongside the latest stroke deltas from each participant.
        const size_t limit = request.contains("receiveInk") ? 2 * 1024 * 1024 :
                             request.contains("receiveDirections") ? 1280 * 1024 : 32 * 1024;
        Task = Channel.Submit([shared, endpoint, key, payload, limit] {
            auto answer = HttpClient::PostJson(endpoint, {{"Authorization", "Bearer " + key}}, payload,
                {.Timeout = kRetryInterval, .MaxResponseBytes = limit, .Cancellation = &shared->Cancel});
            std::lock_guard lock(shared->Mutex);
            shared->Answer = std::move(answer);
        });
    }

    std::optional<HttpClient::HttpResponse> TakeAnswer()
    {
        std::lock_guard lock(Network->Mutex);
        return std::exchange(Network->Answer, std::nullopt);
    }

    void Receive(Clock::time_point now, SessionDirections& directions, const std::vector<std::string>& requested)
    {
        const auto reply = TakeAnswer();
        if (!reply)
            return;
        Task = {};
        if (Operation == "answer" || Operation == "direction")
            directions.Finish(reply->statusCode == 200);
        if (reply->statusCode == 401)
        {
            Ended = true;
            Notice = "Session access expired or was removed.";
            Session.clear();
            LocalId.clear();
            Peers.clear();
            NextPoll = now + kRetryInterval;
            return;
        }
        if (reply->statusCode != 200)
        {
            if (Operation != "sync") Notice = "The relay could not complete the session request.";
            NextPoll = now + kRetryInterval;
            return;
        }
        const Json answer = Json::parse(reply->body, nullptr, false);
        if (!answer.is_object())
        {
            NextPoll = now + kRetryInterval;
            return;
        }
        try
        {
            if (Session.empty())
            {
                auto session = answer.value("session", std::string{});
                auto id = answer.value("id", std::string{});
                if (IsRoomIdentifier(session) && IsRoomIdentifier(id))
                {
                    BoardId = answer.value("boardId", std::string{});
                    if (!IsRoomIdentifier(BoardId))
                    {
                        Ended = true;
                        Notice = "This session needs an updated collaboration relay.";
                        return;
                    }
                    Role = answer.at("role").get<std::string>();
                    Permissions = answer.at("permissions").get<std::vector<std::string>>();
                    std::erase_if(Permissions, [&](const std::string& value) {
                        return std::ranges::find(requested, value) == requested.end();
                    });
                    Session = std::move(session);
                    LocalId = std::move(id);
                }
            }
            else if ((Operation == "invite" || Operation == "companion") && !Closing)
            {
                const auto ticket = answer.at("ticket").get<std::string>();
                if (IsRoomIdentifier(ticket))
                {
                    const auto link = Config.Relay + "/#room=" + HttpClient::UrlEncode(Config.Room) +
                                      "&token=" + HttpClient::UrlEncode(ticket);
                    if (Operation == "companion")
                    {
                        Notice = Platform::OpenUrl(link) ? "Join the session in your browser." :
                            "Could not open the room in your browser.";
                    }
                    else
                    {
                        Platform::SetClipboardText(link.c_str());
                        Notice = "Invite copied. It works once and expires in 5 minutes.";
                    }
                }
            }
            else if (Operation == "close" || Operation == "leave")
                Ended = true;
            else if (Operation == "sync")
            {
                Members.clear();
                for (const auto& member : answer.at("peers"))
                {
                    auto id = member.at("id").get<std::string>();
                    auto name = member.at("name").get<std::string>();
                    const auto role = member.at("role").get<std::string>();
                    if (id != LocalId && IsRoomIdentifier(id) && name.size() <= 192)
                        Members.push_back({std::move(id), std::move(name), role});
                }
                if (Allows("directions") && answer.contains("directions"))
                    directions.Receive(answer.at("directions"), Role == "host"
                        ? SessionDirections::Role::Host : SessionDirections::Role::Guest);
                else
                    directions.Clear();
                directions.Ink.SetEnabled(Allows("livePen") && !Closing);
                if (directions.Ink.Enabled() && answer.contains("ink"))
                    directions.Ink.Receive(answer);
                Watchers = 0;
                if (Role == "host" && Allows("gameView") && answer.contains("gameWatchers") &&
                    answer.at("gameWatchers").is_number_unsigned())
                    Watchers = std::min(Members.size(), answer.at("gameWatchers").get<size_t>());
                directions.Pointers.SetEnabled(!Closing && Role == "host" && Allows("gameView") && Allows("cursors"));
                directions.Pointers.Receive(answer);
                Peers = ReadPeers(answer, LocalId);
                LastPresence = now;
            }
        }
        catch (const Json::exception&)
        {
            NextPoll = now + kRetryInterval;
        }
    }

    struct Member { std::string Id, Name, Role; };
    std::vector<Member> Members;
    std::vector<std::string> Permissions;
    bool Allows(std::string_view permission) const { return std::ranges::find(Permissions, permission) != Permissions.end(); }
    std::string Operation, Role, BoardId, Notice;
    std::string PendingAction;
    Json PendingData;
    bool Ended = false;
    bool Closing = false;
    Configuration Config;
    JobSystem::JobChannel Channel;
    std::shared_ptr<NetworkState> Network;
    JobSystem::TaskHandle Task;
    std::filesystem::path InitialProject;
    std::filesystem::path ScenePath;
    std::string SceneKey;
    std::string Session;
    std::string LocalId;
    std::vector<Peer> Peers;
    size_t Watchers = 0;
    bool SharedFrame = false;
    GameViewSnapshots::Request GameFrame;
    CursorLabels GameMarkers;
    Clock::time_point NextFrame{};
    Clock::time_point NextPoll{};
    Clock::time_point LastPresence{};
    uint64_t Sequence = 0;
};

class SceneCollaborationSession::LocalRelay
{
public:
    LocalRelay(std::filesystem::path project, const std::filesystem::path& script, std::string name)
        : Project(std::move(project)),
          Channel(EngineCore::GetInstance().GetJobSystem(), {.Name = "Local collaboration relay", .MaxRunning = 1}),
          Startup(std::make_shared<RelayStartup>()),
          Deadline(Clock::now() + 10s)
    {
        const auto shared = Startup;
        ProcessLaunch launch;
        launch.Executable = FindRelayRuntime();
        launch.Arguments = {PathToUtf8(script), "--editor", std::to_string(Platform::GetCurrentProcessId())};
        // Do not pass a hosted room credential to the owned local relay.
        launch.Environment = {{"LUCIA_COLLAB_HOST_TOKEN", std::nullopt}, {"LUCIA_COLLAB_TOKEN", std::nullopt}, {"LUCIA_COLLAB_STATE", std::nullopt}};
        (void)Channel.Submit([shared, launch = std::move(launch), name = std::move(name)] {
            if (!shared->Cancel.load())
            {
                (void)shared->Process.Run(launch, [shared] { return shared->Cancel.load(); },
                    [shared, &name](const std::string& line) {
                        const auto ready = Json::parse(line, nullptr, false);
                        if (!ready.is_object())
                            return;
                        try
                        {
                            const int port = ready.value("port", 0);
                            auto room = ready.value("room", std::string{});
                            auto token = ready.value("token", std::string{});
                            if (port <= 0 || port > 65535 || !IsRoomIdentifier(room) || token.size() < 24 ||
                                token.size() > 512)
                                return;
                            std::lock_guard lock(shared->Mutex);
                            shared->Ready = MakeConfiguration("http://127.0.0.1:" + std::to_string(port),
                                std::move(room), std::move(token), name);
                        }
                        catch (const Json::exception&)
                        {
                        }
                    });
            }
            shared->Exited.store(true);
        });
    }

    ~LocalRelay()
    {
        Startup->Cancel.store(true);
        Startup->Process.Kill();
    }

    std::filesystem::path Project;
    JobSystem::JobChannel Channel;
    std::shared_ptr<RelayStartup> Startup;
    Clock::time_point Deadline;
};

bool SceneCollaborationSession::Start(const std::filesystem::path& project, std::vector<std::string> permissions, std::string name)
{
    if (IsStarted() || project.empty())
        return false;
    m_Permissions = std::move(permissions);
    if (auto config = ReadConfiguration())
    {
        if (!name.empty()) config->Name = name;
        m_State = std::make_unique<State>(std::move(*config));
        m_State->InitialProject = project;
        return true;
    }
    if (!HttpClient::IsAvailable())
    {
        m_Notice = "Collaboration is unavailable in this build.";
        return false;
    }

    const auto script = GetEditorGlobalPaths().installToolsRoot / "SceneCollaboration" / "relay.mjs";
    std::error_code error;
    if (!std::filesystem::is_regular_file(script, error))
    {
        m_Notice = "This build does not include the local collaboration relay.";
        return false;
    }

    if (name.empty()) name = Environment("LUCIA_COLLAB_NAME");
    if (name.empty() || name.size() > 48)
        name = "Host";
    m_LocalRelay = std::make_unique<LocalRelay>(project, script, std::move(name));
    return true;
}

void SceneCollaborationSession::PollLocalRelay()
{
    if (!m_LocalRelay)
        return;
    const auto shared = m_LocalRelay->Startup;
    if (shared->Exited.load() || (!m_State && Clock::now() >= m_LocalRelay->Deadline))
    {
        const bool hadSession = m_State != nullptr;
        Stop();
        m_Notice = hadSession ? "The local collaboration relay stopped." :
            "Could not start a local session. Install Node.js or set LUCIA_COLLAB_NODE to its executable.";
        return;
    }
    if (m_State)
        return;
    std::lock_guard lock(shared->Mutex);
    if (auto ready = std::exchange(shared->Ready, std::nullopt))
    {
        m_State = std::make_unique<State>(std::move(*ready));
        m_State->InitialProject = m_LocalRelay->Project;
        m_Notice = "Local session started. Its invite works on this computer.";
    }
}

bool SceneCollaborationSession::IsStarted() const
{
    return m_State != nullptr || m_LocalRelay != nullptr;
}

std::string SceneCollaborationSession::TakeNotice()
{
    return std::exchange(m_Notice, {});
}

SceneCollaborationSession::SceneCollaborationSession() = default;

SceneCollaborationSession::~SceneCollaborationSession() = default;

void SceneCollaborationSession::Update(const std::filesystem::path& project,
                                      const std::filesystem::path& scene, ECS::World* world,
                                      GameViewSnapshots* snapshots, UIElement* gameViewport)
{
    if (m_LocalRelay && project != m_LocalRelay->Project)
        Stop();
    PollLocalRelay();
    if (!m_State || project.empty())
        return;
    auto& state = *m_State;
    if (state.InitialProject.empty())
        state.InitialProject = project;
    if (!state.InitialProject.empty() && project != state.InitialProject)
    {
        Stop();
        return;
    }

    const auto now = Clock::now();
    state.Receive(now, m_Directions, m_Permissions);
    if (!state.Notice.empty()) m_Notice = std::exchange(state.Notice, {});
    if (state.Ended)
    {
        Stop();
        return;
    }
    if (now - state.LastPresence > kLocalPresenceTimeout)
    {
        state.Watchers = 0;
        state.Members.clear();
        state.Peers.clear();
        m_Directions.Clear();
        m_Directions.Ink.SetEnabled(false);
        m_Directions.Pointers.SetEnabled(false);
    }

    if (scene != state.ScenePath)
    {
        state.GameFrame.reset();
        state.ScenePath = scene;
        state.SceneKey = scene.empty() ? std::string{} :
            PathToUtf8(RelativePathUnderRoot(scene.is_absolute() ? scene : project / scene, project));
    }
    const bool share = snapshots && state.Watchers > 0 && !state.Closing;
    state.GameMarkers.Update(share ? gameViewport : nullptr, m_Directions.Pointers.Others(), CursorLabels::View::Game);
    if (!share)
        state.GameFrame.reset();
    else if (!state.GameFrame && now >= state.NextFrame)
    {
        state.GameFrame = snapshots->RequestFrame();
        state.NextFrame = now + 1s;
    }
    const bool canSend = !state.InitialProject.empty() && now >= state.NextPoll && state.Task.IsDone();
    Json cursor = nullptr;
    for (auto* pane : SceneViewportRegistry::GetLive())
    {
        std::vector<CollaborationCursor> markers;
        if (state.Allows("cursors") && world && !state.SceneKey.empty() && pane->GetWorld() == world)
        {
            const auto& view = pane->GetSlot();
            for (const auto& peer : state.Peers)
            {
                if (peer.Scene == state.SceneKey && peer.View == view)
                    markers.push_back(peer.Marker);
            }
            const float width = pane->GetLayoutWidth();
            const float height = pane->GetLayoutHeight();
            const auto local = pane->GetPointerLocalPosition();
            if (canSend && pane->IsPointerInside() && width > 0.0f && height > 0.0f)
            {
                cursor = {{"scene", state.SceneKey}, {"view", view},
                    {"x", Math::Clamp01(local.x / width)},
                    {"y", Math::Clamp01(local.y / height)}};
            }
        }
        pane->SetCollaborationCursors(markers);
    }

    if (!canSend)
        return;
    state.NextPoll = now + (state.Session.empty() ? kRetryInterval : kPresenceInterval);
    if (state.Session.empty())
        state.Send("join", {{"name", state.Config.Name}, {"permissions", m_Permissions}});
    else if (state.Closing)
        state.Send(IsHost() ? "close" : "leave", {{"session", state.Session}});
    else if (!state.PendingAction.empty())
    {
        auto operation = std::exchange(state.PendingAction, {});
        state.PendingData["session"] = state.Session;
        state.Send(operation.c_str(), state.PendingData);
    }
    else
    {
        std::string operation;
        Json request;
        if (!state.Allows("directions") || !m_Directions.Next(operation, request))
        {
            operation = "sync";
            request = {{"sequence", ++state.Sequence}, {"cursor", std::move(cursor)}, {"cursorOnly", true}};
            if (state.Allows("directions"))
                m_Directions.ExtendSync(request);
            m_Directions.Ink.ExtendSync(request);
            if (share && m_Directions.Pointers.Enabled())
            {
                auto* ui = gameViewport ? gameViewport->GetOwnerManager() : nullptr;
                std::optional<Mathematics::Vector2> point;
                if (m_Directions.Pointers.Sharing() && ui && ui->GetHoveredElement() == gameViewport &&
                    ui->IsMousePositionKnown() && gameViewport->GetLayoutWidth() > 0 && gameViewport->GetLayoutHeight() > 0)
                {
                    const auto mouse = ui->GetMousePosition();
                    point = Mathematics::Vector2{(mouse.x - gameViewport->GetLayoutX()) / gameViewport->GetLayoutWidth(),
                                                (mouse.y - gameViewport->GetLayoutY()) / gameViewport->GetLayoutHeight()};
                }
                m_Directions.Pointers.ExtendSync(request, point ? &*point : nullptr);
            }
            if (state.GameFrame && state.GameFrame->Ready)
            {
                const auto& picture = *state.GameFrame;
                if (!picture.Jpeg.empty())
                {
                    request["gameView"] = {{"tick", picture.Frame},
                                           {"jpeg", Base64Encode(picture.Jpeg.data(), picture.Jpeg.size())}};
                    state.SharedFrame = true;
                }
                else
                {
                    request["gameView"] = nullptr;
                    state.SharedFrame = false;
                }
                state.GameFrame.reset();
            }
            else if (!share && state.SharedFrame)
            {
                request["gameView"] = nullptr;
                state.SharedFrame = false;
            }
        }
        request["session"] = state.Session;
        state.Send(operation.c_str(), request);
    }
}

std::optional<SceneCollaborationSession::BoardConnection> SceneCollaborationSession::GetBoardConnection(
    const std::filesystem::path& project) const
{
    if (!m_State || m_State->InitialProject != project || m_State->Session.empty() || !m_State->Allows("board") || m_State->Closing)
        return std::nullopt;
    return BoardConnection{m_State->Config.Endpoint, m_State->Session, m_LocalRelay ? "local" : m_State->BoardId, m_State->Role != "viewer"};
}

bool SceneCollaborationSession::CanInvite() const
{
    return IsHost() && !m_State->Closing && !m_State->Session.empty() &&
           Clock::now() - m_State->LastPresence <= kLocalPresenceTimeout;
}

bool SceneCollaborationSession::CanOpenRoom() const
{
    return CanInvite() && (m_State->Allows("chat") || m_State->Allows("calls"));
}

void SceneCollaborationSession::OpenRoom()
{
    if (DebugInputScope::Active() || !CanOpenRoom() || !m_State->PendingAction.empty() ||
        (m_State->Operation == "companion" && m_State->Task.IsValid()))
        return;

    // Give this browser only the session's communication grants. Neither the host
    // credential nor access to the board or the game belongs in the link.
    Json permissions = Json::array();
    for (const auto* name : {"chat", "calls"})
        if (m_State->Allows(name))
            permissions.push_back(name);
    m_State->PendingAction = "companion";
    m_State->PendingData = {{"role", "viewer"}, {"permissions", std::move(permissions)}};
}

bool SceneCollaborationSession::IsHost() const
{
    return m_State && m_State->Role == "host";
}

size_t SceneCollaborationSession::GameWatchers() const
{
    return m_State && m_State->SharedFrame ? m_State->Watchers : 0;
}

size_t SceneCollaborationSession::ParticipantCount() const
{
    return m_State ? m_State->Members.size() : 0;
}

void SceneCollaborationSession::RequestEnd()
{
    if (m_LocalRelay || !m_State || m_State->Session.empty())
    {
        Stop();
        m_Notice = "Session ended.";
        return;
    }
    m_State->Closing = true;
}

void SceneCollaborationSession::RequestStart(UIElement& root)
{
    const auto project = EngineCore::GetInstance().GetWorkspaceRoot();
    if (project.empty())
    {
        m_Notice = "Open a project before starting a session.";
        return;
    }
    auto* modal = ConfirmActionModal::FindOrCreate(root, "CollaborationStart");
    if (!modal) return;
    auto* content = modal->FindById("confirm-action-content"_sid);
    if (!content) return;
    auto* form = content->FindById("SessionSharing"_sid);
    if (!form)
    {
        form = ControlLayoutLoader::Mount(*content, "UI/controls/SessionSharing/SessionSharing.uxml");
        if (!form) return;
        if (auto* board = form->FindById<Checkbox>("board"_sid).Get())
            board->SetChecked(true);
        if (auto* join = form->FindById<Button>("SessionJoinInvite"_sid).Get())
            join->RegisterEventHandler(kEventButtonClick, [this, form, modal](UIEvent&) {
                const auto invite = Platform::GetClipboardText();
                const auto fragment = invite.find("/#room=");
                const auto token = invite.find("&token=", fragment);
                const auto relay = invite.substr(0, fragment);
                if (fragment == std::string::npos || token == std::string::npos ||
                    token < fragment + 7 || relay.find_first_of("@?#\\ \r\n\t") != std::string::npos ||
                    !(relay.starts_with("https://") || relay.starts_with("http://127.0.0.1:")))
                {
                    m_Notice = "Copy a collaboration invite link first.";
                    return;
                }
                const auto room = invite.substr(fragment + 7, token - fragment - 7);
                const auto ticket = invite.substr(token + 7);
                if (!IsRoomIdentifier(room) || !IsRoomIdentifier(ticket) || ticket.size() < 24)
                {
                    m_Notice = "The copied invite is invalid.";
                    return;
                }
                const auto project = EngineCore::GetInstance().GetWorkspaceRoot();
                if (IsStarted() || project.empty()) return;
                const auto* field = form->FindById<TextField>("SessionDisplayName"_sid).Get();
                auto name = field ? field->GetValue() : std::string{};
                if (name.empty() || name.size() > 48) name = "Guest";
                m_State = std::make_unique<State>(MakeConfiguration(relay, room, ticket, std::move(name)));
                m_State->InitialProject = project;
                m_Permissions = SelectedPermissions(*form);
                modal->Hide();
                m_Notice = "Joining collaboration session.";
            });
        if (auto* docs = form->FindById<Button>("SessionDocs"_sid).Get())
            docs->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) {
                const std::string url = std::string(WebPanel::kHelpDocsURL) + "editor/collaboration/";
                if (!Platform::OpenUrl(url))
                    m_Notice = "Could not open documentation in a web browser.";
            });
    }
    for (const auto* name : {"gameView", "directions", "livePen"})
        if (auto* box = form->FindById<Checkbox>(HashStringId(name)).Get())
            box->SetChecked(false);
    modal->SetOnConfirm([this, form, project] {
        const auto* field = form->FindById<TextField>("SessionDisplayName"_sid).Get();
        auto name = field ? field->GetValue() : std::string{};
        if (name.size() > 48) { m_Notice = "Use a display name of 48 bytes or fewer."; return; }
        if (project == EngineCore::GetInstance().GetWorkspaceRoot() && Start(project, SelectedPermissions(*form), std::move(name)))
            m_Notice = "Starting collaboration session.";
    });
    const auto config = ReadConfiguration();
    modal->Show("Start collaboration session", config ?
        "Connect to the configured session. Choose what to share." :
        "Host a session on this computer. Choose what to share.", "Start Session");
}

void SceneCollaborationSession::RequestInvite(UIElement& root)
{
    if (!CanInvite()) return;
    auto* modal = ConfirmActionModal::FindOrCreate(root, "CollaborationInvite");
    if (!modal) return;
    auto* content = modal->FindById("confirm-action-content"_sid);
    if (!content) return;
    auto* form = content->FindById("SessionInviteOptions"_sid);
    if (!form) form = ControlLayoutLoader::Mount(*content, "UI/controls/SessionSharing/Invite.uxml");
    if (!form) return;
    for (const auto* name : kPermissions)
        if (auto* box = form->FindById<Checkbox>(HashStringId(name)).Get())
        {
            const bool privateAccess = std::string_view{name} == "gameView" || std::string_view{name} == "directions" ||
                                       std::string_view{name} == "livePen";
            box->SetChecked(!privateAccess && m_State->Allows(name));
            box->SetEnabled(m_State->Allows(name));
        }
    const auto edit = form->FindById<Checkbox>("SessionAllowEdit"_sid);
    if (!edit.Get()) return;
    edit.Get()->SetChecked(false);
    modal->SetOnConfirm([this, form, edit, session = m_State->Session] {
        if (!CanInvite() || m_State->Session != session || !edit.Get()) return;
        m_State->PendingAction = "invite";
        m_State->PendingData = {{"role", edit.Get()->IsChecked() ? "editor" : "viewer"},
                                {"permissions", SelectedPermissions(*form)}};
    });
    modal->Show("Invite a collaborator", "Share this link privately. One person can use it\nwithin 5 minutes.", "Copy Invite");
}

void SceneCollaborationSession::ShowParticipants(UIElement& root)
{
    if (!m_State) return;
    auto* modal = ConfirmActionModal::FindOrCreate(root, "CollaborationParticipants");
    if (!modal) return;
    std::string names;
    std::vector<Dropdown::Option> choices;
    for (const auto& member : m_State->Members)
    {
        names += member.Name + " (" + member.Role + ")\n";
        if (member.Role != "host") choices.push_back({member.Id, member.Name});
    }
    auto* content = modal->FindById("confirm-action-content"_sid);
    if (!content) return;
    auto* form = content->FindById("SessionParticipantOptions"_sid);
    if (!form) form = ControlLayoutLoader::Mount(*content, "UI/controls/SessionSharing/Participants.uxml");
    if (!form) return;
    const auto pick = form->FindById<Dropdown>("SessionRemoveMember"_sid);
    if (!pick.Get()) return;
    if (!IsHost() || choices.empty())
    {
        form->AddClass("hidden");
        modal->SetOnConfirm({});
        ConfirmActionModal::Notice notice{};
        notice.Title = "Participants";
        notice.Message = names.empty() ? "No other participants are connected." : names;
        notice.DismissLabel = "Done";
        modal->ShowNotice(notice);
        return;
    }
    form->RemoveClass("hidden");
    pick.Get()->SetOptions(choices);
    modal->SetOnConfirm([this, pick, session = m_State->Session] {
        if (!IsHost() || m_State->Session != session || !pick.Get()) return;
        m_State->PendingAction = "remove";
        m_State->PendingData = {{"id", pick.Get()->GetSelectedValue()}};
    });
    modal->Show("Participants", names + "Choose a participant to disconnect.", "Remove Participant");
}

void SceneCollaborationSession::Stop()
{
    m_Directions.Clear();
    m_Directions.Ink.SetEnabled(false);
    m_Directions.Pointers.SetEnabled(false);
    if (m_State)
        m_State->GameMarkers.Update(nullptr, {}, CursorLabels::View::Game);
    if (m_State)
        for (auto* pane : SceneViewportRegistry::GetLive())
            pane->SetCollaborationCursors({});
    m_State.reset();
    m_LocalRelay.reset();
}
}
