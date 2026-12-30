#pragma once

#include "CreatorEditCommand.h"

#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::CreatorSession
{

enum class AssetJobStatus : uint8_t
{
    Queued,
    Running,
    Succeeded,
    Failed,
    Cancelled,
};

/// Immutable, content-addressed candidate asset record with provenance metadata.
struct AssetCandidate
{
    std::string CandidateId;
    std::string JobId;
    std::string ContentDigest;
    std::string AssetPath;
    std::string SlotKind;
    std::string Provider;
    std::string Prompt;
    std::string License;
    nlohmann::json BoundsMetadata = nlohmann::json::object();
};

/// Project-scoped async generation job record.
/// OriginTurnId is purely informational: ending or cancelling a chat turn NEVER
/// cancels an in-flight or queued project asset job.
struct AssetJobRecord
{
    std::string JobId;
    std::string OriginTurnId;
    std::string Provider;
    std::string TargetSlot;
    AssetJobStatus Status = AssetJobStatus::Queued;
    std::string ErrorMessage;
    std::vector<std::string> CandidateIds;
};

/// Request to adopt a generated candidate into an entity's visual/audio slot.
struct SlotAdoptionRequest
{
    std::string OperationId;
    std::string CandidateId;
    std::string TargetEntityId;
    std::string ComponentName;
    std::string SlotProperty;
    uint64_t ProjectSessionEpoch = 0;
    uint64_t ExpectedDocumentRevision = 0;
    /// Optional additional component properties to write alongside the slot.
    nlohmann::json ExtraOverrides = nlohmann::json::object();
    /// Invariant guard: defaults to false so visual/audio slot adoption never
    /// silently alters colliders, mass, friction, hitboxes, or movement feel.
    bool AllowPhysicsMutation = false;
};

std::string_view ToString(AssetJobStatus status);
bool ParseAssetJobStatus(std::string_view text, AssetJobStatus& outStatus);

/// Returns true if a property name is protected by the PreserveColliderAndFeel invariant.
bool IsProtectedPhysicsProperty(std::string_view propertyName);

/// Persistent project-level ledger for async asset generation jobs and immutable candidates.
class AssetCandidateStore
{
public:
    bool EnqueueJob(AssetJobRecord job, std::string& outError);
    bool MarkJobRunning(std::string_view jobId);

    /// Marks the job succeeded and registers the immutable candidate, deduplicating by ContentDigest.
    /// Returns the canonical CandidateId (existing id when deduplicated).
    std::string CompleteJobWithCandidate(std::string_view jobId, AssetCandidate candidate, std::string& outError);

    bool FailJob(std::string_view jobId, std::string errorMessage);

    /// Explicit lifecycle hook: ending a chat turn MUST NOT cancel project-level jobs.
    /// Returns the number of queued/running jobs that remain alive.
    size_t NotifyChatTurnEnded(std::string_view turnId);

    const AssetJobRecord* FindJob(std::string_view jobId) const;
    const AssetCandidate* FindCandidate(std::string_view candidateId) const;
    const AssetCandidate* FindCandidateByDigest(std::string_view contentDigest) const;

    const std::vector<AssetJobRecord>& Jobs() const { return m_Jobs; }
    const std::vector<AssetCandidate>& Candidates() const { return m_Candidates; }

    /// Produces a typed, undoable EditCommand that swaps a candidate into a target slot
    /// while enforcing PreserveColliderAndFeel unless AllowPhysicsMutation is explicitly true.
    bool BuildSlotAdoptionCommand(const SlotAdoptionRequest& request,
                                  EditCommand& outCommand,
                                  std::string& outError) const;

    nlohmann::json ToJson() const;
    bool LoadFromJson(const nlohmann::json& json, std::string& outError);

    bool SaveToFile(const std::filesystem::path& path, std::string& outError) const;
    bool LoadFromFile(const std::filesystem::path& path, std::string& outError);

private:
    std::vector<AssetJobRecord> m_Jobs;
    std::vector<AssetCandidate> m_Candidates;
};

} // namespace GameEngine::CreatorSession
