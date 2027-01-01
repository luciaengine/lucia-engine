#pragma once

#include "CreatorEditCommand.h"

#include <cstdint>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::CreatorSession
{

/// Declarative descriptor for a live gameplay-feel or visual tuning knob.
/// Surfaced alongside play mode and emits coalesced EditCommands on drag.
struct TuningKeyDescriptor
{
    std::string KeyId;
    std::string Label;
    std::string Category;
    std::string TargetEntityId;
    std::string ComponentName;
    std::string PropertyPath;
    double MinValue = 0.0;
    double MaxValue = 1.0;
    double Step = 0.01;
    double DefaultValue = 0.0;
    std::string Unit;
    ApplyPolicy Policy = ApplyPolicy::ImmediateLive;
    ImpactScope Scope = ImpactScope::GameplayFeel;
    // Session edits disappear with the bound control. Repeated previews
    // always revert to the initial settings.
    struct EditorSettings
    {
        std::string Label;
        double Step;
    };
    std::optional<EditorSettings> OriginalEditorSettings;
};

/// Registry of declarative live tuning keys that produce clamped, coalesced EditCommands.
class LiveTuningRegistry
{
public:
    bool RegisterKey(TuningKeyDescriptor descriptor, std::string& outError);
    void RemoveKey(std::string_view keyId);
    uint64_t Generation() const { return m_Generation; }
    const TuningKeyDescriptor* FindKey(std::string_view keyId) const;
    std::vector<TuningKeyDescriptor> ListKeys(std::string_view categoryFilter = {}) const;

    static bool Normalize(const TuningKeyDescriptor& key, double raw, bool snapToStep, double& value);

    /// Clamps `rawValue` to [MinValue, MaxValue], snaps to Step when `snapToStep` is true,
    /// and returns a typed EditCommand tagged with `gestureId` for single-step undo coalescing.
    bool BuildSliderEditCommand(std::string_view keyId,
                                double rawValue,
                                std::string operationId,
                                std::string gestureId,
                                uint64_t epoch,
                                uint64_t expectedRevision,
                                EditCommand& outCommand,
                                std::string& outError,
                                bool snapToStep = true) const;

    nlohmann::json ToJson(std::string_view categoryFilter = {}) const;

private:
    uint64_t m_Generation = 0;
    std::vector<TuningKeyDescriptor> m_Keys;
};

bool IsFeedbackSeverity(std::string_view severity);

/// Bind a note to one recorded encounter or a checkpoint and its artifact.
struct PlaytestFeedbackEnvelope
{
    std::string ReportId;
    std::string FeedbackId;
    std::string Author;
    std::string Note;
    std::string Severity = "info";
    std::string CheckpointId;
    std::string ArtifactDigest;
    uint64_t DocumentRevision = 0;
    std::string BookmarkId;
    nlohmann::json EntityStateSnapshot = nlohmann::json::object();
    std::vector<std::string> Tags;
};

/// Persistent store of state-bound playtest feedback notes.
class PlaytestFeedbackStore
{
public:
    bool SubmitFeedback(PlaytestFeedbackEnvelope envelope, std::string& outError);
    std::vector<PlaytestFeedbackEnvelope> QueryByCheckpoint(std::string_view checkpointId) const;
    std::vector<PlaytestFeedbackEnvelope> QueryByArtifact(std::string_view artifactDigest) const;
    const std::vector<PlaytestFeedbackEnvelope>& All() const { return m_Entries; }

    nlohmann::json ToJson() const;
    bool LoadFromJson(const nlohmann::json& json, std::string& outError);

    bool SaveToFile(const std::filesystem::path& path, std::string& outError) const;
    bool LoadFromFile(const std::filesystem::path& path, std::string& outError);

private:
    std::vector<PlaytestFeedbackEnvelope> m_Entries;
    uint64_t m_NextFeedbackSeq = 1;
};

} // namespace GameEngine::CreatorSession
