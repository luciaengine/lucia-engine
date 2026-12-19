#pragma once

#include "Collaboration/SceneCollaborationSession.h"
#include "Graph/GraphModel.h"
#include "JobSystem/JobChannel.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>

namespace GameEngine::Editor::LucAi
{
class CanvasBoardCollaboration
{
public:
    using Apply = std::function<bool(Graph::Model, bool)>;
    using MediaReady = std::function<void()>;

    explicit CanvasBoardCollaboration(JobSystem::WorkStealingThreadPool& jobs);
    ~CanvasBoardCollaboration();
    void Update(const std::filesystem::path& project, const SceneCollaborationSession::BoardConnection& connection,
                const Graph::Model& current, bool stable, const Apply& apply, const MediaReady& mediaReady);
    void Pause();
    void ShareGeneratedTake(const std::filesystem::path& path);
    void ShareReference(const std::filesystem::path& path);
    std::string_view Status() const { return m_Status; }

    enum class OriginalAction { None, Share, Download };
    OriginalAction GetOriginalAction(const std::filesystem::path& project,
                                     const std::filesystem::path& path) const;
    bool RequestOriginal(const std::filesystem::path& project, const std::filesystem::path& path);
    std::string TakeMediaNotice();

private:
    struct OriginalRequest
    {
        std::filesystem::path Path;
        OriginalAction Action;
    };
    void StartMediaTransfer(const SceneCollaborationSession::BoardConnection& connection,
                            const std::filesystem::path& localFile, const std::filesystem::path& relative,
                            bool upload, bool original, bool reference = false);

    using Clock = std::chrono::steady_clock;

    JobSystem::JobChannel m_Channel;
    JobSystem::TaskHandle m_BoardJob;
    JobSystem::TaskHandle m_MediaJob;
    std::shared_ptr<std::atomic<bool>> m_Cancel;
    std::string m_Endpoint;
    std::string m_Key;
    std::string m_Session;
    std::string m_Shared;
    std::string m_Sent;
    std::string m_Status = "Connecting AI Board…";
    std::filesystem::path m_Transfer;
    bool m_TransferringOriginal = false;
    bool m_OriginalsSupported = false;
    FlatSet<std::string> m_Originals;
    std::optional<OriginalRequest> m_OriginalRequest;
    std::string m_MediaNotice;
    std::string m_PreviousMediaError;
    FlatMap<std::filesystem::path, Clock::time_point> m_MediaRetry;
    FlatSet<std::filesystem::path> m_LocalTakes;
    FlatSet<std::filesystem::path> m_LocalReferences;
    uint64_t m_Revision = 0;
    Clock::time_point m_NextBoard{};
    Clock::time_point m_NextMedia{};
    bool m_Ready = false;
};
}
