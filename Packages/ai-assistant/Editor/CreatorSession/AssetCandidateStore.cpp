#include "AssetCandidateStore.h"

#include "CreatorStoreIO.h"

#include <algorithm>

namespace GameEngine::CreatorSession
{
namespace
{

nlohmann::json CandidateToJson(const AssetCandidate& c)
{
    return nlohmann::json{
        {"candidateId", c.CandidateId},
        {"jobId", c.JobId},
        {"contentDigest", c.ContentDigest},
        {"assetPath", c.AssetPath},
        {"assetGuid", c.AssetGuid},
        {"slotKind", c.SlotKind},
        {"provider", c.Provider},
        {"prompt", c.Prompt},
        {"license", c.License},
        {"boundsMetadata", c.BoundsMetadata},
    };
}

bool CandidateFromJson(const nlohmann::json& j, AssetCandidate& out)
{
    if (!j.is_object())
        return false;
    AssetCandidate c;
    c.CandidateId = j.value("candidateId", std::string{});
    c.JobId = j.value("jobId", std::string{});
    c.ContentDigest = j.value("contentDigest", std::string{});
    c.AssetPath = j.value("assetPath", std::string{});
    c.AssetGuid = j.value("assetGuid", std::string{});
    c.SlotKind = j.value("slotKind", std::string{});
    c.Provider = j.value("provider", std::string{});
    c.Prompt = j.value("prompt", std::string{});
    c.License = j.value("license", std::string{});
    if (j.contains("boundsMetadata") && j.at("boundsMetadata").is_object())
        c.BoundsMetadata = j.at("boundsMetadata");
    if (c.CandidateId.empty() || c.ContentDigest.empty() || c.AssetPath.empty())
        return false;
    out = std::move(c);
    return true;
}

nlohmann::json JobToJson(const AssetJobRecord& job)
{
    return nlohmann::json{
        {"jobId", job.JobId},
        {"originTurnId", job.OriginTurnId},
        {"provider", job.Provider},
        {"targetSlot", job.TargetSlot},
        {"bindingId", job.BindingId},
        {"target", job.Target},
        {"settings", job.Settings},
        {"kind", job.Kind},
        {"prompt", job.Prompt},
        {"license", job.License},
        {"reference", job.Reference},
        {"status", std::string(ToString(job.Status))},
        {"errorMessage", job.ErrorMessage},
        {"candidateIds", job.CandidateIds},
    };
}

bool JobFromJson(const nlohmann::json& j, AssetJobRecord& out)
{
    if (!j.is_object())
        return false;
    AssetJobRecord job;
    job.JobId = j.value("jobId", std::string{});
    job.OriginTurnId = j.value("originTurnId", std::string{});
    job.Provider = j.value("provider", std::string{});
    job.TargetSlot = j.value("targetSlot", std::string{});
    job.BindingId = j.value("bindingId", std::string{});
    if (j.contains("target"))
        job.Target = j.at("target");
    if (j.contains("settings"))
        job.Settings = j.at("settings");
    job.Kind = j.value("kind", std::string{});
    job.Prompt = j.value("prompt", std::string{});
    job.License = j.value("license", std::string{});
    job.Reference = j.value("reference", std::string{});
    if (job.JobId.empty())
        return false;
    if (j.contains("status") && j.at("status").is_string())
        ParseAssetJobStatus(j.at("status").get<std::string>(), job.Status);
    job.ErrorMessage = j.value("errorMessage", std::string{});
    if (j.contains("candidateIds") && j.at("candidateIds").is_array())
    {
        for (const auto& item : j.at("candidateIds"))
        {
            if (item.is_string())
                job.CandidateIds.push_back(item.get<std::string>());
        }
    }
    out = std::move(job);
    return true;
}

} // namespace

std::string_view ToString(AssetJobStatus status)
{
    switch (status)
    {
    case AssetJobStatus::Queued:    return "queued";
    case AssetJobStatus::Running:   return "running";
    case AssetJobStatus::Succeeded: return "succeeded";
    case AssetJobStatus::Failed:    return "failed";
    case AssetJobStatus::Cancelled: return "cancelled";
    }
    return "queued";
}

bool ParseAssetJobStatus(std::string_view text, AssetJobStatus& outStatus)
{
    if (text == "queued" || text == "Queued")
    {
        outStatus = AssetJobStatus::Queued;
        return true;
    }
    if (text == "running" || text == "Running")
    {
        outStatus = AssetJobStatus::Running;
        return true;
    }
    if (text == "succeeded" || text == "Succeeded")
    {
        outStatus = AssetJobStatus::Succeeded;
        return true;
    }
    if (text == "failed" || text == "Failed")
    {
        outStatus = AssetJobStatus::Failed;
        return true;
    }
    if (text == "cancelled" || text == "Cancelled")
    {
        outStatus = AssetJobStatus::Cancelled;
        return true;
    }
    return false;
}

bool AssetCandidateStore::EnqueueJob(AssetJobRecord job, std::string& outError)
{
    if (job.JobId.empty())
    {
        outError = "AssetJobRecord requires a non-empty jobId.";
        return false;
    }
    if (FindJob(job.JobId) != nullptr)
    {
        outError = "Asset job already exists: " + job.JobId;
        return false;
    }
    job.Status = AssetJobStatus::Queued;
    m_Jobs.push_back(std::move(job));
    outError.clear();
    return true;
}

bool AssetCandidateStore::MarkJobRunning(std::string_view jobId)
{
    for (AssetJobRecord& job : m_Jobs)
    {
        if (job.JobId == jobId && job.Status == AssetJobStatus::Queued)
        {
            job.Status = AssetJobStatus::Running;
            return true;
        }
    }
    return false;
}

std::string AssetCandidateStore::CompleteJobWithCandidate(std::string_view jobId,
                                                          AssetCandidate candidate,
                                                          std::string& outError)
{
    AssetJobRecord* job = nullptr;
    for (AssetJobRecord& entry : m_Jobs)
    {
        if (entry.JobId == jobId)
        {
            job = &entry;
            break;
        }
    }
    if (!job)
    {
        outError = "Unknown asset jobId: " + std::string(jobId);
        return {};
    }
    if (candidate.CandidateId.empty() || candidate.ContentDigest.empty() || candidate.AssetPath.empty())
    {
        outError = "AssetCandidate requires non-empty candidateId, contentDigest, and assetPath.";
        return {};
    }

    if (job->Status != AssetJobStatus::Queued && job->Status != AssetJobStatus::Running)
    {
        outError = "This asset job already finished.";
        return {};
    }
    const auto existing = std::ranges::find_if(m_Candidates, [&](const AssetCandidate& other) {
        return other.ContentDigest == candidate.ContentDigest && other.AssetPath == candidate.AssetPath &&
               other.AssetGuid == candidate.AssetGuid && other.SlotKind == candidate.SlotKind;
    });
    const auto* collision = FindCandidate(candidate.CandidateId);
    if (collision && (existing == m_Candidates.end() || collision != &*existing))
    {
        outError = "This candidate ID already belongs to another take.";
        return {};
    }

    std::string canonicalId;
    if (existing != m_Candidates.end())
    {
        canonicalId = existing->CandidateId;
    }
    else
    {
        candidate.JobId = job->JobId;
        canonicalId = candidate.CandidateId;
        m_Candidates.push_back(std::move(candidate));
    }

    if (std::find(job->CandidateIds.begin(), job->CandidateIds.end(), canonicalId) == job->CandidateIds.end())
        job->CandidateIds.push_back(canonicalId);
    job->Status = AssetJobStatus::Succeeded;
    job->ErrorMessage.clear();
    outError.clear();
    return canonicalId;
}

bool AssetCandidateStore::FailJob(std::string_view jobId, std::string errorMessage)
{
    return FinishJob(jobId, AssetJobStatus::Failed, std::move(errorMessage));
}

bool AssetCandidateStore::CancelJob(std::string_view jobId, std::string message)
{
    return FinishJob(jobId, AssetJobStatus::Cancelled, std::move(message));
}

bool AssetCandidateStore::FinishJob(std::string_view jobId, AssetJobStatus status, std::string message)
{
    for (AssetJobRecord& job : m_Jobs)
    {
        if (job.JobId == jobId && (job.Status == AssetJobStatus::Queued || job.Status == AssetJobStatus::Running))
        {
            job.Status = status;
            job.ErrorMessage = std::move(message);
            return true;
        }
    }
    return false;
}

size_t AssetCandidateStore::NotifyChatTurnEnded(std::string_view /*turnId*/)
{
    // Project-level jobs are intentionally decoupled from chat turn lifecycle.
    // Ending or cancelling a turn never cancels queued/running asset jobs.
    size_t stillActive = 0;
    for (const AssetJobRecord& job : m_Jobs)
    {
        if (job.Status == AssetJobStatus::Queued || job.Status == AssetJobStatus::Running)
            ++stillActive;
    }
    return stillActive;
}

const AssetJobRecord* AssetCandidateStore::FindJob(std::string_view jobId) const
{
    for (const AssetJobRecord& job : m_Jobs)
    {
        if (job.JobId == jobId)
            return &job;
    }
    return nullptr;
}

const AssetCandidate* AssetCandidateStore::FindCandidate(std::string_view candidateId) const
{
    for (const AssetCandidate& c : m_Candidates)
    {
        if (c.CandidateId == candidateId)
            return &c;
    }
    return nullptr;
}

const AssetCandidate* AssetCandidateStore::FindCandidateByDigest(std::string_view contentDigest) const
{
    for (const AssetCandidate& c : m_Candidates)
    {
        if (c.ContentDigest == contentDigest)
            return &c;
    }
    return nullptr;
}

bool AssetCandidateStore::BuildSlotAdoptionCommand(const SlotAdoptionRequest& request,
                                                   EditCommand& outCommand,
                                                   std::string& outError) const
{
    const AssetCandidate* candidate = FindCandidate(request.CandidateId);
    if (!candidate)
    {
        outError = "Unknown asset candidateId: " + request.CandidateId;
        return false;
    }
    if (request.OperationId.empty() || request.TargetEntityId.empty()
        || request.ComponentName.empty() || request.SlotProperty.empty())
    {
        outError = "SlotAdoptionRequest requires operationId, targetEntityId, componentName, and slotProperty.";
        return false;
    }

    const auto* job = FindJob(request.JobId);
    if (!job || job->Status != AssetJobStatus::Succeeded ||
        std::ranges::find(job->CandidateIds, request.CandidateId) == job->CandidateIds.end())
    {
        outError = "Choose a completed job that contains this take.";
        return false;
    }
    const auto slot = std::ranges::find_if(kAssetSlots, [&](const AssetSlot& entry) {
        return entry.Component == request.ComponentName && entry.Property == request.SlotProperty &&
               entry.Kind == candidate->SlotKind;
    });
    if (slot == std::end(kAssetSlots) || candidate->AssetGuid.empty() ||
        !candidate->AssetPath.starts_with("Assets/") || candidate->AssetPath.size() <= 7)
    {
        outError = "Import a compatible project asset before replacing this slot.";
        return false;
    }

    EditCommand cmd;
    cmd.OperationId = request.OperationId;
    cmd.ProjectSessionEpoch = request.ProjectSessionEpoch;
    cmd.ExpectedDocumentRevision = request.ExpectedDocumentRevision;
    cmd.TargetEntityId = request.TargetEntityId;
    cmd.ComponentName = request.ComponentName;
    cmd.GestureId = "asset-" + request.OperationId;
    cmd.TypedPatch[request.SlotProperty] = slot->Type == AssetType::Video
        ? candidate->AssetPath.substr(7) : candidate->AssetGuid;
    cmd.Policy = ApplyPolicy::ImmediateLive;
    cmd.Scope = ImpactScope::AssetSlot;
    cmd.Source = "asset-adoption";
    cmd.Label = "Replace " + candidate->SlotKind + " with " + candidate->AssetPath.substr(7);

    if (!ValidateEditCommand(cmd, outError))
        return false;

    outCommand = std::move(cmd);
    return true;
}

nlohmann::json AssetCandidateStore::ToJson(std::string_view jobId) const
{
    nlohmann::json jobsJson = nlohmann::json::array();
    nlohmann::json candidatesJson = nlohmann::json::array();
    if (jobId.empty())
    {
        for (const auto& job : m_Jobs)
            jobsJson.push_back(JobToJson(job));
        for (const auto& c : m_Candidates)
            candidatesJson.push_back(CandidateToJson(c));
    }
    else if (const auto* job = FindJob(jobId))
    {
        jobsJson.push_back(JobToJson(*job));
        for (const auto& id : job->CandidateIds)
            if (const auto* candidate = FindCandidate(id))
                candidatesJson.push_back(CandidateToJson(*candidate));
    }

    return nlohmann::json{
        {"jobs", jobsJson},
        {"candidates", candidatesJson},
    };
}

bool AssetCandidateStore::LoadFromJson(const nlohmann::json& json, std::string& outError)
{
    if (!json.is_object())
    {
        outError = "AssetCandidateStore JSON must be an object.";
        return false;
    }

    std::vector<AssetJobRecord> jobs;
    std::vector<AssetCandidate> candidates;

    if (json.contains("jobs") && json.at("jobs").is_array())
    {
        for (const auto& item : json.at("jobs"))
        {
            AssetJobRecord job;
            if (!JobFromJson(item, job))
            {
                outError = "Invalid AssetJobRecord entry in AssetCandidateStore JSON.";
                return false;
            }
            jobs.push_back(std::move(job));
        }
    }

    if (json.contains("candidates") && json.at("candidates").is_array())
    {
        for (const auto& item : json.at("candidates"))
        {
            AssetCandidate c;
            if (!CandidateFromJson(item, c))
            {
                outError = "Invalid AssetCandidate entry in AssetCandidateStore JSON.";
                return false;
            }
            candidates.push_back(std::move(c));
        }
    }

    m_Jobs = std::move(jobs);
    m_Candidates = std::move(candidates);
    outError.clear();
    return true;
}

bool AssetCandidateStore::SaveToFile(const std::filesystem::path& path, std::string& outError) const
{
    return StoreIO::Save(path, ToJson(), outError);
}

bool AssetCandidateStore::LoadFromFile(const std::filesystem::path& path, std::string& outError)
{
    return StoreIO::Load(*this, path, {"jobs", "candidates"}, outError);
}

} // namespace GameEngine::CreatorSession
