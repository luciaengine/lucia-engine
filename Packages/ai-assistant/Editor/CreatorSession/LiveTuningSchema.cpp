#include "LiveTuningSchema.h"

#include "CreatorStoreIO.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::CreatorSession
{
bool IsFeedbackSeverity(std::string_view severity)
{
    return severity == "info"
        || severity == "feel"
        || severity == "bug"
        || severity == "blocker";
}

namespace
{

nlohmann::json TuningKeyToJson(const TuningKeyDescriptor& k)
{
    return nlohmann::json{
        {"keyId", k.KeyId},
        {"label", k.Label},
        {"editorCustomized", k.OriginalEditorSettings.has_value()},
        {"category", k.Category},
        {"targetEntityId", k.TargetEntityId},
        {"componentName", k.ComponentName},
        {"propertyPath", k.PropertyPath},
        {"minValue", k.MinValue},
        {"maxValue", k.MaxValue},
        {"step", k.Step},
        {"defaultValue", k.DefaultValue},
        {"unit", k.Unit},
        {"applyPolicy", std::string(ToString(k.Policy))},
        {"impactScope", std::string(ToString(k.Scope))},
    };
}

nlohmann::json FeedbackToJson(const PlaytestFeedbackEnvelope& f)
{
    return nlohmann::json{
        {"reportId", f.ReportId},
        {"feedbackId", f.FeedbackId},
        {"author", f.Author},
        {"note", f.Note},
        {"severity", f.Severity},
        {"checkpointId", f.CheckpointId},
        {"artifactDigest", f.ArtifactDigest},
        {"documentRevision", f.DocumentRevision},
        {"bookmarkId", f.BookmarkId},
        {"entityStateSnapshot", f.EntityStateSnapshot},
        {"tags", f.Tags},
    };
}

bool FeedbackFromJson(const nlohmann::json& j, PlaytestFeedbackEnvelope& out)
{
    if (!j.is_object())
        return false;
    PlaytestFeedbackEnvelope f;
    f.ReportId = j.value("reportId", std::string{});
    f.FeedbackId = j.value("feedbackId", std::string{});
    f.Author = j.value("author", std::string{});
    f.Note = j.value("note", std::string{});
    f.Severity = j.value("severity", std::string("info"));
    f.CheckpointId = j.value("checkpointId", std::string{});
    f.ArtifactDigest = j.value("artifactDigest", std::string{});
    f.DocumentRevision = j.value("documentRevision", uint64_t{0});
    f.BookmarkId = j.value("bookmarkId", std::string{});
    if (j.contains("entityStateSnapshot") && j.at("entityStateSnapshot").is_object())
        f.EntityStateSnapshot = j.at("entityStateSnapshot");
    if (j.contains("tags") && j.at("tags").is_array())
    {
        for (const auto& t : j.at("tags"))
        {
            if (t.is_string())
                f.Tags.push_back(t.get<std::string>());
        }
    }
    if (f.Note.empty() || (f.ReportId.empty() && (f.CheckpointId.empty() || f.ArtifactDigest.empty())))
        return false;
    if (!IsFeedbackSeverity(f.Severity))
        return false;
    out = std::move(f);
    return true;
}

} // namespace

bool LiveTuningRegistry::RegisterKey(TuningKeyDescriptor descriptor, std::string& outError)
{
    if (descriptor.KeyId.empty() || descriptor.TargetEntityId.empty()
        || descriptor.ComponentName.empty() || descriptor.PropertyPath.empty())
    {
        outError = "TuningKeyDescriptor requires non-empty keyId, targetEntityId, componentName, and propertyPath.";
        return false;
    }
    if (!std::isfinite(descriptor.MinValue) || !std::isfinite(descriptor.MaxValue)
        || !std::isfinite(descriptor.Step) || !std::isfinite(descriptor.DefaultValue)
        || !(descriptor.MinValue < descriptor.MaxValue))
    {
        outError = "TuningKeyDescriptor requires minValue < maxValue.";
        return false;
    }
    if (!(descriptor.Step > 0.0))
    {
        outError = "TuningKeyDescriptor requires step > 0.";
        return false;
    }
    ++m_Generation;
    descriptor.DefaultValue = std::clamp(descriptor.DefaultValue, descriptor.MinValue, descriptor.MaxValue);

    for (TuningKeyDescriptor& existing : m_Keys)
    {
        if (existing.KeyId == descriptor.KeyId)
        {
            existing = std::move(descriptor);
            outError.clear();
            return true;
        }
    }
    m_Keys.push_back(std::move(descriptor));
    outError.clear();
    return true;
}

void LiveTuningRegistry::RemoveKey(std::string_view keyId)
{
    if (std::erase_if(m_Keys, [keyId](const auto& key) { return key.KeyId == keyId; }))
        ++m_Generation;
}

bool LiveTuningRegistry::Normalize(const TuningKeyDescriptor& key, double raw, bool snapToStep, double& value)
{
    if (!std::isfinite(raw))
        return false;
    value = std::clamp(raw, key.MinValue, key.MaxValue);
    if (snapToStep)
    {
        const double steps = std::round((value - key.MinValue) / key.Step);
        value = std::clamp(key.MinValue + steps * key.Step, key.MinValue, key.MaxValue);
    }
    return std::isfinite(value);
}

const TuningKeyDescriptor* LiveTuningRegistry::FindKey(std::string_view keyId) const
{
    for (const TuningKeyDescriptor& k : m_Keys)
    {
        if (k.KeyId == keyId)
            return &k;
    }
    return nullptr;
}

std::vector<TuningKeyDescriptor> LiveTuningRegistry::ListKeys(std::string_view categoryFilter) const
{
    if (categoryFilter.empty())
        return m_Keys;
    std::vector<TuningKeyDescriptor> out;
    for (const TuningKeyDescriptor& k : m_Keys)
    {
        if (k.Category == categoryFilter)
            out.push_back(k);
    }
    return out;
}

bool LiveTuningRegistry::BuildSliderEditCommand(std::string_view keyId,
                                                double rawValue,
                                                std::string operationId,
                                                std::string gestureId,
                                                uint64_t epoch,
                                                uint64_t expectedRevision,
                                                EditCommand& outCommand,
                                                std::string& outError,
                                                bool snapToStep) const
{
    const TuningKeyDescriptor* key = FindKey(keyId);
    if (!key)
    {
        outError = "Unknown tuning keyId: " + std::string(keyId);
        return false;
    }

    double value;
    if (!Normalize(*key, rawValue, snapToStep, value))
    {
        outError = "Use a finite tuning value.";
        return false;
    }

    EditCommand cmd;
    cmd.OperationId = std::move(operationId);
    cmd.ProjectSessionEpoch = epoch;
    cmd.ExpectedDocumentRevision = expectedRevision;
    cmd.GestureId = std::move(gestureId);
    cmd.TargetEntityId = key->TargetEntityId;
    cmd.ComponentName = key->ComponentName;
    cmd.TypedPatch = nlohmann::json{{key->PropertyPath, value}};
    cmd.Policy = key->Policy;
    cmd.Scope = key->Scope;
    cmd.Source = "live-tuning";
    cmd.Label = "Tune " + (key->Label.empty() ? key->KeyId : key->Label);

    if (!ValidateEditCommand(cmd, outError))
        return false;

    outCommand = std::move(cmd);
    return true;
}

nlohmann::json LiveTuningRegistry::ToJson(std::string_view categoryFilter) const
{
    nlohmann::json arr = nlohmann::json::array();
    for (const TuningKeyDescriptor& k : ListKeys(categoryFilter))
        arr.push_back(TuningKeyToJson(k));
    return arr;
}

bool PlaytestFeedbackStore::SubmitFeedback(PlaytestFeedbackEnvelope envelope, std::string& outError)
{
    if (envelope.Note.empty())
    {
        outError = "Playtest feedback requires a non-empty note.";
        return false;
    }
    if (envelope.ReportId.empty() && envelope.CheckpointId.empty())
    {
        outError = "Playtest feedback must be bound to a non-empty checkpointId.";
        return false;
    }
    if (envelope.ReportId.empty() && envelope.ArtifactDigest.empty())
    {
        outError = "Playtest feedback must be bound to a non-empty artifactDigest.";
        return false;
    }
    if (!IsFeedbackSeverity(envelope.Severity))
    {
        outError = "Invalid playtest feedback severity: " + envelope.Severity;
        return false;
    }
    if (envelope.FeedbackId.empty())
        envelope.FeedbackId = "fb-" + std::to_string(m_NextFeedbackSeq++);

    if (std::ranges::find(m_Entries, envelope.FeedbackId, &PlaytestFeedbackEnvelope::FeedbackId) != m_Entries.end())
    {
        outError = "This feedback ID already exists.";
        return false;
    }

    m_Entries.push_back(std::move(envelope));
    outError.clear();
    return true;
}

std::vector<PlaytestFeedbackEnvelope> PlaytestFeedbackStore::QueryByCheckpoint(std::string_view checkpointId) const
{
    std::vector<PlaytestFeedbackEnvelope> out;
    for (const auto& entry : m_Entries)
    {
        if (entry.CheckpointId == checkpointId)
            out.push_back(entry);
    }
    return out;
}

std::vector<PlaytestFeedbackEnvelope> PlaytestFeedbackStore::QueryByArtifact(std::string_view artifactDigest) const
{
    std::vector<PlaytestFeedbackEnvelope> out;
    for (const auto& entry : m_Entries)
    {
        if (entry.ArtifactDigest == artifactDigest)
            out.push_back(entry);
    }
    return out;
}

nlohmann::json PlaytestFeedbackStore::ToJson() const
{
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& entry : m_Entries)
        arr.push_back(FeedbackToJson(entry));
    return nlohmann::json{
        {"nextFeedbackSeq", m_NextFeedbackSeq},
        {"entries", arr},
    };
}

bool PlaytestFeedbackStore::LoadFromJson(const nlohmann::json& json, std::string& outError)
{
    if (!json.is_object())
    {
        outError = "PlaytestFeedbackStore JSON must be an object.";
        return false;
    }
    std::vector<PlaytestFeedbackEnvelope> loaded;
    if (json.contains("entries") && json.at("entries").is_array())
    {
        for (const auto& item : json.at("entries"))
        {
            PlaytestFeedbackEnvelope f;
            if (!FeedbackFromJson(item, f))
            {
                outError = "Invalid PlaytestFeedbackEnvelope entry in JSON.";
                return false;
            }
            loaded.push_back(std::move(f));
        }
    }
    m_NextFeedbackSeq = json.value("nextFeedbackSeq", static_cast<uint64_t>(loaded.size() + 1));
    m_Entries = std::move(loaded);
    outError.clear();
    return true;
}

bool PlaytestFeedbackStore::SaveToFile(const std::filesystem::path& path, std::string& outError) const
{
    return StoreIO::Save(path, ToJson(), outError);
}

bool PlaytestFeedbackStore::LoadFromFile(const std::filesystem::path& path, std::string& outError)
{
    return StoreIO::Load(*this, path, {"entries"}, outError);
}

} // namespace GameEngine::CreatorSession
