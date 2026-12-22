#pragma once

#include "Collaboration/SceneCollaborationSession.h"
#include "FileSystem/FileFacts.h"
#include "Graph/GraphModel.h"
#include "JobSystem/JobChannel.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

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
    void ShareGeneratedTake(const std::filesystem::path& path);
    void ShareReference(const std::filesystem::path& path);
    void ShareImportedBoard(const Graph::Model& graph);
    struct ReferenceVersion
    {
        std::string Id;
        std::string Author;
        std::string SavedAt;
        bool operator==(const ReferenceVersion&) const = default;
    };
    struct ReferenceVersions
    {
        std::string Current;
        std::vector<ReferenceVersion> Versions;
        bool operator==(const ReferenceVersions&) const = default;
    };
    const ReferenceVersions* GetReferenceVersions(const std::filesystem::path& path) const;
    void InspectReference(std::filesystem::path path, std::vector<std::string> prioritized);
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
    using Clock = std::chrono::steady_clock;

    struct ReferenceState
    {
        std::optional<FileSystem::FileFacts> SourceFacts;
        std::string SourceVersion;
        std::string CachedVersion;
        ReferenceVersions History;
        Clock::time_point CheckAfter{};
    };
    struct ReferenceResult
    {
        ReferenceState State;
        bool Ready = false;
        bool Refreshed = false;
        const char* Error = nullptr;
    };
    struct SelectedReferenceVersion
    {
        std::string Version;
        std::filesystem::path File;
    };
    static ReferenceResult SyncReference(const SceneCollaborationSession::BoardConnection& connection,
                                         const std::filesystem::path& source, const std::filesystem::path& cache,
                                         const std::filesystem::path& baseline,
                                         const std::vector<SelectedReferenceVersion>& chosenVersions, ReferenceState state,
                                         const std::atomic<bool>& cancel);
    void UpdateReferences(const std::filesystem::path& project,
                          const SceneCollaborationSession::BoardConnection& connection,
                          const Graph::Model& current, const MediaReady& mediaReady, Clock::time_point now);
    void StartMediaTransfer(const SceneCollaborationSession::BoardConnection& connection,
                            const std::filesystem::path& localFile, const std::filesystem::path& relative,
                            bool upload, bool original);

    JobSystem::JobChannel m_Channel;
    JobSystem::TaskHandle m_BoardJob;
    JobSystem::TaskHandle m_MediaJob;
    JobSystem::TaskHandle m_ReferenceJob;
    std::shared_ptr<std::atomic<bool>> m_Cancel;
    std::string m_Endpoint;
    std::string m_BoardId;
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
    FlatMap<std::filesystem::path, ReferenceState> m_References;
    std::filesystem::path m_ReferenceTransfer;
    std::filesystem::path m_InspectedReference;
    std::vector<std::string> m_PrioritizedReferenceVersions;
    uint64_t m_Revision = 0;
    Clock::time_point m_NextBoard{};
    Clock::time_point m_NextMedia{};
    Clock::time_point m_NextReferenceCheck{};
    bool m_Ready = false;
};
}
