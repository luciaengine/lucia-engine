#pragma once

#include "CreatorEditCommand.h"

#include "AssetCore/AssetTypes.h"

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
    std::string AssetGuid;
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
    std::string BindingId;
    nlohmann::json Target;
    nlohmann::json Settings;
    std::string Kind;
    std::string Prompt;
    std::string License;
    std::string Reference;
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
    std::string JobId;
};

std::string_view ToString(AssetJobStatus status);
bool ParseAssetJobStatus(std::string_view text, AssetJobStatus& outStatus);

struct AssetSlot
{
    std::string_view Component;
    std::string_view Property;
    std::string_view Kind;
    AssetType Type;
};

inline constexpr AssetSlot kAssetSlots[] = {
    {"MeshRenderer", "modelAssetGuid", "model", AssetType::Model},
    {"MeshRenderer", "materialAssetGuid", "material", AssetType::Material},
    {"Sprite2D", "Texture", "image", AssetType::Texture},
    {"Sprite2D", "NormalMap", "image", AssetType::Texture},
    {"Sprite2D", "Material", "material", AssetType::Material},
    {"AudioEmitter", "clipGuid", "audio", AssetType::Audio},
    {"VideoTextureComponent", "videoPath", "video", AssetType::Video},
};

/// Persistent project-level ledger for async asset generation jobs and immutable candidates.
class AssetCandidateStore
{
public:
    bool EnqueueJob(AssetJobRecord job, std::string& outError);
    bool MarkJobRunning(std::string_view jobId);

    /// Marks the job succeeded and registers the immutable candidate, reusing matching content at the same asset identity.
    /// Returns the canonical CandidateId (existing id when deduplicated).
    std::string CompleteJobWithCandidate(std::string_view jobId, AssetCandidate candidate, std::string& outError);

    bool FailJob(std::string_view jobId, std::string errorMessage);
    bool CancelJob(std::string_view jobId, std::string message);

    /// Explicit lifecycle hook: ending a chat turn MUST NOT cancel project-level jobs.
    /// Returns the number of queued/running jobs that remain alive.
    size_t NotifyChatTurnEnded(std::string_view turnId);

    const AssetJobRecord* FindJob(std::string_view jobId) const;
    const AssetCandidate* FindCandidate(std::string_view candidateId) const;
    const AssetCandidate* FindCandidateByDigest(std::string_view contentDigest) const;

    const std::vector<AssetJobRecord>& Jobs() const { return m_Jobs; }
    const std::vector<AssetCandidate>& Candidates() const { return m_Candidates; }

    /// Creates a single-field edit. Video components store a path relative to Assets.
    /// The other references store the ID from the asset registry.
    bool BuildSlotAdoptionCommand(const SlotAdoptionRequest& request,
                                  EditCommand& outCommand,
                                  std::string& outError) const;

    nlohmann::json ToJson(std::string_view jobId = {}) const;
    bool LoadFromJson(const nlohmann::json& json, std::string& outError);

    bool SaveToFile(const std::filesystem::path& path, std::string& outError) const;
    bool LoadFromFile(const std::filesystem::path& path, std::string& outError);

private:
    bool FinishJob(std::string_view jobId, AssetJobStatus status, std::string message);

    std::vector<AssetJobRecord> m_Jobs;
    std::vector<AssetCandidate> m_Candidates;
};

} // namespace GameEngine::CreatorSession
