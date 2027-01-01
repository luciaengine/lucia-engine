#include "CreatorSessionService.h"

#include "AssetCore/GUID.h"
#include "CreatorPlaytests.h"
#include "DebugServer/DebugServerReply.h"
#include "Editor/Registries/DebugRequestGateRegistry.h"
#include "Engine/GameUI/PlaytestFiles.h"
#include "Types/StringUtils.h"

#include <algorithm>

namespace GameEngine::CreatorSession
{
namespace
{
using nlohmann::json;

bool Text(const json& value, size_t limit)
{
    if (!value.is_string())
        return false;
    const auto& text = value.get_ref<const std::string&>();
    return text.size() <= limit && !TrimWhitespaceView(text).empty() && text.find('\0') == std::string::npos;
}

bool OptionalList(const json& request, std::string_view key, size_t count, size_t length)
{
    const auto list = request.find(key);
    return list == request.end() || (list->is_array() && list->size() <= count &&
        std::ranges::all_of(*list, [&](const json& item) { return Text(item, length); }));
}

bool Matches(const json& request, const char* key, std::string_view actual)
{
    const auto value = request.find(key);
    return value == request.end() || (value->is_string() && value->get_ref<const std::string&>() == actual);
}

json Proposal(const IntentRecord& intent)
{
    return {{"intentId", intent.IntentId}, {"decision", ToString(intent.Decision)},
            {"active", intent.Decision == IntentDecision::Accepted}, {"createdAtRevision", intent.CreatedAtRevision}};
}
} // namespace

json CreatorSessionService::ProposeIntent(const json& request)
{
    if (m_BoundProjectRoot.empty())
        return Editor::RefuseRequest("Open a project before proposing a decision.");
    if (!request.contains("summary") || !Text(request.at("summary"), 300) ||
        (request.contains("kind") && !Text(request.at("kind"), 32)) ||
        !OptionalList(request, "acceptanceCriteria", 6, 200) || request.contains("active") ||
        request.contains("decision") || request.contains("intentId"))
        return Editor::RefuseRequest("Propose a new decision in 300 characters or fewer with up to six short checks.");

    IntentRecord intent;
    intent.Summary = TrimWhitespaceView(request.at("summary").get_ref<const std::string&>());
    intent.Kind = request.value("kind", "goal");
    if (intent.Kind != "goal" && intent.Kind != "art_direction" && intent.Kind != "rule" &&
        intent.Kind != "constraint" && intent.Kind != "editor_ui" && intent.Kind != "engine_feature")
        return Editor::RefuseRequest("Choose goal, art_direction, rule, constraint, editor_ui or engine_feature.");
    intent.AcceptanceCriteria = request.value("acceptanceCriteria", std::vector<std::string>{});
    for (const auto& saved : m_Session.Intents())
    {
        if (saved.Kind == intent.Kind && saved.Summary == intent.Summary &&
            saved.AcceptanceCriteria == intent.AcceptanceCriteria)
            return Proposal(saved);
    }
    intent.IntentId = GUID::Generate().ToCompactString();
    intent.Decision = IntentDecision::Proposed;
    if (!m_Session.PinIntent(std::move(intent)))
        return Editor::RefuseRequest("Cannot save this project decision. Check the project journal.");
    return Proposal(m_Session.Intents().back());
}

bool CreatorSessionService::ReviewIntent(std::string_view id, bool accept)
{
    // A coordinate click or a keyboard shortcut can reach the same control.
    if (Editor::DebugInputScope::Active())
        return false;
    const auto& intents = m_Session.Intents();
    const auto it = std::ranges::find(intents, id, &IntentRecord::IntentId);
    if (it == intents.end() || it->Decision != IntentDecision::Proposed)
        return false;
    auto reviewed = *it;
    reviewed.Decision = accept ? IntentDecision::Accepted : IntentDecision::Rejected;
    return m_Session.PinIntent(std::move(reviewed));
}

json CreatorSessionService::ListFeedback(const json& request) const
{
    for (const auto* key : {"feedbackId", "reportId", "author", "severity", "tag", "checkpointId", "artifactDigest"})
        if (request.contains(key) && !Text(request.at(key), 256))
            return Editor::RefuseRequest("Use nonempty text for note filters.");
    const auto records = m_Feedback.ToJson();
    const auto& entries = records.at("entries");
    json matches = json::array();
    for (auto it = entries.rbegin(); it != entries.rend(); ++it)
    {
        const auto& entry = *it;
        if (!Matches(request, "feedbackId", entry.at("feedbackId").get_ref<const std::string&>()) ||
            !Matches(request, "author", entry.at("author").get_ref<const std::string&>()) ||
            !Matches(request, "reportId", entry.at("reportId").get_ref<const std::string&>()) ||
            !Matches(request, "severity", entry.at("severity").get_ref<const std::string&>()) ||
            !Matches(request, "checkpointId", entry.at("checkpointId").get_ref<const std::string&>()) ||
            !Matches(request, "artifactDigest", entry.at("artifactDigest").get_ref<const std::string&>()))
            continue;
        const auto& tags = entry.at("tags");
        if (request.contains("tag") && std::ranges::find(tags, request.at("tag")) == tags.end())
            continue;
        if (matches.size() >= 50)
            return {{"entries", std::move(matches)}, {"truncated", true}};
        matches.push_back(entry);
    }
    return {{"entries", std::move(matches)}, {"truncated", false}};
}

json CreatorSessionService::SubmitFeedback(const json& request, bool record)
{
    if (!request.contains("note") || !Text(request.at("note"), 4000) || !OptionalList(request, "tags", 16, 64))
        return Editor::RefuseRequest("Write a note of up to 4000 characters and at most 16 short tags.");
    for (const auto* key : {"reportId", "author", "severity", "checkpointId", "artifactDigest", "bookmarkId"})
        if (request.contains(key) && !Text(request.at(key), 256))
            return Editor::RefuseRequest("Note details must be nonempty text.");
    if (request.contains("documentRevision"))
    {
        const auto& revision = request.at("documentRevision");
        if (!revision.is_number_integer() || revision < 0)
            return Editor::RefuseRequest("Use a nonnegative document revision.");
    }
    if (request.contains("entityStateSnapshot") && (!request.at("entityStateSnapshot").is_object() ||
        request.at("entityStateSnapshot").dump().size() > 32768))
        return Editor::RefuseRequest("Use an object of at most 32 KiB for the observed state.");

    PlaytestFeedbackEnvelope note;
    note.Author = request.value("author", "");
    note.Note = TrimWhitespaceView(request.at("note").get_ref<const std::string&>());
    note.Severity = request.value("severity", "info");
    if (!IsFeedbackSeverity(note.Severity))
        return Editor::RefuseRequest("Choose info, feel, bug or blocker.");
    note.BookmarkId = request.value("bookmarkId", "");
    note.Tags = request.value("tags", std::vector<std::string>{});
    note.ReportId = request.value("reportId", "");

    if (!note.ReportId.empty())
    {
        if (request.contains("checkpointId") || request.contains("artifactDigest") ||
            request.contains("documentRevision") || request.contains("entityStateSnapshot"))
            return Editor::RefuseRequest("The report provides its own observations and revision.");
        const auto report = CreatorPlaytests::Reports(m_BoundProjectRoot, request);
        if (Editor::IsRefusal(report) || !report.contains("documentRevision") ||
            !report.at("documentRevision").is_number_unsigned())
            return Editor::RefuseRequest("Choose a recorded playtest in the current project.");
        note.DocumentRevision = report.at("documentRevision").get<uint64_t>();
        for (const auto* key : {"planId", "planSha256", "passed", "reason", "failedStep", "observed", "playUpdates",
                                "checksPassed", "worldId", "gameplaySession"})
            if (report.contains(key))
                note.EntityStateSnapshot[key] = report.at(key);
    }
    else
    {
        const auto& pointers = m_Session.Pointers();
        const auto id = request.value("checkpointId", pointers.ActiveCheckpointId);
        const auto& checkpoints = m_Session.Checkpoints();
        auto found = std::ranges::find(checkpoints, id, &CheckpointRecord::CheckpointId);
        if (!request.contains("checkpointId") &&
            (found == checkpoints.end() || found->DocumentRevision != pointers.DocumentRevision ||
             found->ArtifactDigest.empty()))
        {
            if (request.contains("artifactDigest") || (request.contains("documentRevision") &&
                request.at("documentRevision") != pointers.DocumentRevision))
                return Editor::RefuseRequest("Choose a matching checkpoint for this build or revision.");
            const auto draft = "draft-" + PlaytestFiles::Digest(m_Session.Document().dump());
            const auto cp = m_Session.CreateCheckpoint("Playtest note", draft, false);
            if (cp.CheckpointId.empty())
                return Editor::RefuseRequest("Could not save this playtest checkpoint.");
            found = std::prev(checkpoints.end());
        }
        if (found == checkpoints.end() || found->ArtifactDigest.empty() ||
            !Matches(request, "artifactDigest", found->ArtifactDigest) ||
            (request.contains("documentRevision") && request.at("documentRevision") != found->DocumentRevision))
            return Editor::RefuseRequest("The checkpoint, artifact and revision must describe the same state.");
        note.DocumentRevision = found->DocumentRevision;
        note.CheckpointId = found->CheckpointId;
        note.ArtifactDigest = found->ArtifactDigest;
        if (request.contains("entityStateSnapshot"))
            note.EntityStateSnapshot = request.at("entityStateSnapshot");
        else if (found->DocumentRevision == pointers.DocumentRevision)
        {
            note.EntityStateSnapshot["gameView"] = m_Live.Observation();
            for (const auto& knob : m_Tuning.ListKeys())
                if (const auto value = m_Live.ValueFor(knob.KeyId))
                    note.EntityStateSnapshot["controls"].push_back({{"target", knob.TargetEntityId},
                        {"key", knob.KeyId}, {"value", *value}});
        }
    }

    std::string error;
    auto next = m_Feedback;
    if (!next.SubmitFeedback(std::move(note), error) ||
        (!m_BoundProjectRoot.empty() && !next.SaveToFile(StoreDir() / "feedback.json", error)))
        return Editor::RefuseRequest(error);
    m_Feedback = std::move(next);
    const auto& saved = m_Feedback.All().back();
    json receipt{{"feedbackId", saved.FeedbackId}, {"checkpointId", saved.CheckpointId}, {"reportId", saved.ReportId},
                 {"artifactDigest", saved.ArtifactDigest}, {"documentRevision", saved.DocumentRevision},
                 {"severity", saved.Severity}};
    if (record && !m_BoundProjectRoot.empty())
        m_Session.Record("note", saved.Author.empty() ? "You" : saved.Author,
            saved.ReportId.empty() ? "Playtest note" : "Test report", saved.Note, receipt);
    return receipt;
}
} // namespace GameEngine::CreatorSession
