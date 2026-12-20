#pragma once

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
class SceneCollaborationSession
{
public:
    SceneCollaborationSession();
    ~SceneCollaborationSession();

    void Update(const std::filesystem::path& project, const std::filesystem::path& scene, ECS::World* world);
    void RequestStart(UIElement& root);
    void RequestEnd();
    void RequestInvite(UIElement& root);
    void ShowParticipants(UIElement& root);
    size_t ParticipantCount() const;
    void Stop();
    bool IsStarted() const;
    std::string TakeNotice();
    bool CanInvite() const;
    bool IsHost() const;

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
    std::string m_Notice;
    bool Start(const std::filesystem::path& project, std::vector<std::string> permissions, std::string name);
    std::vector<std::string> m_Permissions;
};
}
