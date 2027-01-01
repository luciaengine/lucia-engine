#pragma once

#include "Collaboration/Session/SessionDirections.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine { class UIElement; }

namespace GameEngine::ECS
{
class World;
}

namespace GameEngine::Editor
{
class GameViewSnapshots;

class SceneCollaborationSession
{
public:
    SceneCollaborationSession();
    ~SceneCollaborationSession();

    void Update(const std::filesystem::path& project, const std::filesystem::path& scene, ECS::World* world,
                GameViewSnapshots* snapshots = nullptr, UIElement* gameViewport = nullptr);
    void RequestStart(UIElement& root);
    void RequestEnd();
    void RequestInvite(UIElement& root);
    void ShowParticipants(UIElement& root);
    size_t ParticipantCount() const;
    size_t GameWatchers() const;
    void Stop();
    bool IsStarted() const;
    std::string TakeNotice();
    bool CanInvite() const;
    bool CanOpenRoom() const;
    void OpenRoom();
    bool IsHost() const;
    SessionDirections& Directions() { return m_Directions; }

    struct BoardConnection
    {
        std::string Endpoint;
        std::string Session;
        std::string BoardId;
        bool CanEdit = false;
    };
    /// Connection to the board in the current project's authenticated room.
    std::optional<BoardConnection> GetBoardConnection(const std::filesystem::path& project) const;

private:
    class State;
    class LocalRelay;
    void PollLocalRelay();
    std::unique_ptr<State> m_State;
    std::unique_ptr<LocalRelay> m_LocalRelay;
    SessionDirections m_Directions;
    std::string m_Notice;
    bool Start(const std::filesystem::path& project, std::vector<std::string> permissions, std::string name);
    std::vector<std::string> m_Permissions;
};
}
