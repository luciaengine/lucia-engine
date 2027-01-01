#include "CreatorProjectPages.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "CreatorSessionService.h"
#include "DebugServer/DebugServerReply.h"
#include "FileSystem/FileSystem.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "UI/AssetField.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/TextField.h"
#include "UI/StyleUtil.h"

#include <algorithm>

namespace GameEngine::CreatorSession
{
namespace
{
using nlohmann::json;

std::string SlotName(const json& slot)
{
    const auto property = slot.at("slotProperty").get<std::string>();
    if (property == "NormalMap")
        return "Normal map";
    const auto kind = slot.at("kind").get<std::string>();
    if (kind == "image")
        return "Sprite texture";
    if (kind == "model")
        return "Static model";
    if (kind == "audio")
        return "Sound clip";
    if (kind == "video")
        return "Video";
    return "Material";
}

std::string JobName(const AssetJobRecord& job, const AssetCandidateStore& store)
{
    std::string label = job.Kind;
    if (!job.CandidateIds.empty())
    {
        const auto* asset = store.FindCandidate(job.CandidateIds.back());
        if (asset)
            label = PathToUtf8(PathFromUtf8(asset->AssetPath).filename());
    }
    else if (!job.Prompt.empty())
        label = job.Prompt;
    if (label.empty())
        label = job.JobId;
    return (job.Status == AssetJobStatus::Succeeded ? "Ready" : std::string(ToString(job.Status))) + " · " + label;
}

bool InProject(const std::filesystem::path& path)
{
    const auto& root = CreatorSessionService::Get().BoundProjectRoot();
    std::string tail;
    return !root.empty() && AssetRegistry::TryComputeCanonicalRelativePath(root / "Assets", path, tail);
}
} // namespace

bool CreatorProjectPages::BindAssets()
{
    m_File = Find<AssetField>("TakeFile"_sid);
    m_Prompt = Find<TextField>("TakePrompt"_sid);
    m_Jobs = Find<Dropdown>("TakeJobs"_sid);
    m_JobDetails = Find<Label>("TakeDetails"_sid);
    m_TakeStatus = Find<Label>("TakeStatus"_sid);
    m_Slots = Find<Dropdown>("TakeSlots"_sid);
    m_Destination = Find<Label>("TakeDestination"_sid);
    m_Replace = Find<Button>("ReplaceTake"_sid);
    m_Preview = Find<Button>("PreviewTake"_sid);
    m_Inspect = Find<Button>("InspectTake"_sid);
    m_Stop = Find<Button>("CancelTake"_sid);
    if (!m_File || !m_Prompt || !m_Jobs || !m_JobDetails || !m_TakeStatus || !m_Slots ||
        !m_Destination || !m_Replace || !m_Preview || !m_Inspect || !m_Stop)
        return false;
    m_File->SetAssetRegistry(&EngineCore::GetInstance().GetAssetManager().GetRegistry());
    m_File->SetAcceptedTypes({AssetType::Model, AssetType::Texture, AssetType::Video, AssetType::Material, AssetType::Audio});
    m_File->SetMetadataFilter([](const AssetIndexRecord& row) { return InProject(row.Path); });
    m_File->SetEmptyText("Pick or drop a project asset");
    m_Prompt->SetPlaceholder("Describe an image or short video");
    Connect("ImportTake"_sid, [this] { StartTake("project"); });
    Connect("CreateImage"_sid, [this] { StartTake("image"); });
    Connect("CreateVideo"_sid, [this] { StartTake("video"); });
    Connect("CancelTake"_sid, [this] { StopJob(); });
    Connect("PreviewTake"_sid, [this] { Preview(); });
    Connect("TakeVariation"_sid, [this] { DraftTake(m_Jobs->GetSelectedValue()); });
    m_Prompt->SetOnValueChanged([this](const std::string& text) {
        if (text.empty())
            m_TakeParent.clear();
    });
    Connect("InspectTake"_sid, [this] { Inspect(); });
    Connect("ReplaceTake"_sid, [this] { Replace(); });
    m_Jobs->SetOnValueChanged([this](const std::string&) {
        m_TakeStatus->SetText("");
        ClearSelection();
        ShowJob();
    });
    m_Slots->SetOnValueChanged([this](const std::string&) { ShowSlot(); });
    return true;
}

void CreatorProjectPages::StartTake(std::string_view kind)
{
    auto& service = CreatorSessionService::Get();
    const bool project = kind == "project";
    json params{{"jobId", GUID::Generate().ToCompactString()}};
    if (project)
    {
        const auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
        AssetMetadata meta;
        std::string tail;
        if (!registry.TryGetAssetMetadata(m_File->GetValue(), meta) || !InProject(meta.Path) ||
            !AssetRegistry::TryComputeCanonicalRelativePath(FileSystem::PathAsOnDisk(service.BoundProjectRoot() / "Assets"),
                                                            FileSystem::PathAsOnDisk(meta.Path), tail))
        {
            m_TakeStatus->SetText("Choose one file from the project's Assets folder.");
            return;
        }
        params["assetPath"] = "Assets/" + tail;
    }
    else
    {
        const std::string prompt(TrimWhitespaceView(m_Prompt->GetValue()));
        if (prompt.empty())
        {
            m_TakeStatus->SetText("Describe the image or video you want to make.");
            return;
        }
        params["kind"] = kind;
        params["backend"] = "local";
        params["prompt"] = prompt;
        if (!m_TakeParent.empty())
            params["originTurnId"] = m_TakeParent;
        if (kind == "video")
        {
            params["duration"] = 4;
            params["silent"] = true;
        }
    }

    json reply;
    const auto method = project ? "creator_import_asset_candidate" : "creator_generate_asset";
    if (!Editor::EditorPluginRegistry::Get().TryInvokeCommand(method, params, reply))
        m_TakeStatus->SetText("Asset jobs are unavailable in this editor.");
    else if (Editor::IsRefusal(reply))
        m_TakeStatus->SetText(Editor::RefusalReason(reply));
    else
    {
        m_TakeStatus->SetText("");
        ClearSelection();
        ReloadJobs(reply.at("jobId").get_ref<const std::string&>());
        if (!project)
        {
            m_TakeParent.clear();
            m_Prompt->SetValueWithoutNotify("");
        }
    }
}

void CreatorProjectPages::ReloadJobs(std::string_view preferred)
{
    const auto& service = CreatorSessionService::Get();
    m_AssetVersion = service.AssetVersion();
    const auto& store = service.AssetJobs();
    const auto& jobs = store.Jobs();
    std::vector<Dropdown::Option> choices;
    for (auto it = jobs.rbegin(); it != jobs.rend(); ++it)
        choices.push_back({it->JobId, JobName(*it, store), ""});
    const std::string previous = preferred.empty() ? m_Jobs->GetSelectedValue() : std::string(preferred);
    SetChoices(*m_Jobs, std::move(choices), previous, 0, "No asset jobs yet");
    if (m_ReviewedJob != m_Jobs->GetSelectedValue())
        ClearSelection();
    ShowJob();
}

const AssetJobRecord* CreatorProjectPages::SelectedJob() const
{
    return CreatorSessionService::Get().AssetJobs().FindJob(m_Jobs->GetSelectedValue());
}

const AssetCandidate* CreatorProjectPages::SelectedCandidate() const
{
    const auto* job = SelectedJob();
    if (!job || job->Status != AssetJobStatus::Succeeded || job->CandidateIds.empty())
        return nullptr;
    return CreatorSessionService::Get().AssetJobs().FindCandidate(job->CandidateIds.back());
}

void CreatorProjectPages::ShowJob()
{
    const auto* job = SelectedJob();
    const auto* asset = SelectedCandidate();
    const bool pending = job && (job->Status == AssetJobStatus::Queued || job->Status == AssetJobStatus::Running);
    UIUtil::SetClassPresent(*m_Stop, "hidden", !pending);
    if (auto* change = m_Root.FindById("TakeVariation"_sid))
        UIUtil::SetClassPresent(*change, "hidden", !job || job->Prompt.empty() ||
            (job->Kind != "image" && job->Kind != "video"));
    m_Preview->SetEnabled(asset != nullptr);
    m_Inspect->SetEnabled(asset != nullptr);
    std::string text;
    if (asset)
    {
        text = asset->AssetPath + "\n" + job->Provider;
        if (!job->License.empty())
            text += " · " + job->License;
        if (!job->Prompt.empty())
            text += "\n" + job->Prompt;
    }
    else if (pending)
        text = "Working in the background. You can keep playing.";
    else if (job)
        text = job->ErrorMessage;
    else
        text = "Add a project file or generate a new asset to start.";
    m_JobDetails->SetText(text);
}

void CreatorProjectPages::DraftTake(const std::string& jobId)
{
    auto& service = CreatorSessionService::Get();
    const auto* job = service.AssetJobs().FindJob(jobId);
    if (!job || job->Prompt.empty() || (job->Kind != "image" && job->Kind != "video"))
    {
        m_TakeStatus->SetText("Select an image or video request first.");
        return;
    }
    if (!m_Prompt->GetValue().empty() && m_Prompt->GetValue() != job->Prompt)
    {
        m_TakeStatus->SetText("Finish or clear the current description first.");
        return;
    }
    const auto* request = service.Session().Timeline().AssetRequest(jobId);
    m_TakeParent = request ? request->Id : std::string{};
    m_Prompt->SetValue(job->Prompt);
    m_TakeStatus->SetText("Edit the description and choose Image or Silent video to start another take.");
}

void CreatorProjectPages::StopJob()
{
    const auto* job = SelectedJob();
    if (!job)
        return;
    json reply;
    if (!Editor::EditorPluginRegistry::Get().TryInvokeCommand("creator_cancel_asset_job", {{"jobId", job->JobId}}, reply))
        m_TakeStatus->SetText("No active media worker.");
    else
        m_TakeStatus->SetText(Editor::IsRefusal(reply) ? Editor::RefusalReason(reply) : "Cancellation requested.");
}

void CreatorProjectPages::Preview()
{
    const auto* asset = SelectedCandidate();
    auto& service = CreatorSessionService::Get();
    if (!asset || !service.Slots().Preview(asset->CandidateId, service.BoundProjectRoot()))
        m_TakeStatus->SetText("Reimport the asset before previewing it.");
    else
        m_TakeStatus->SetText("Sent to Asset View. The scene is unchanged.");
}

void CreatorProjectPages::ClearSelection()
{
    m_Inspection = nullptr;
    m_ReviewedJob.clear();
    m_Destination->SetText("Select one object in the hierarchy and inspect its compatible slots.");
    UIUtil::SetClassPresent(*m_Slots, "hidden", true);
    m_Replace->SetEnabled(false);
}

void CreatorProjectPages::Inspect()
{
    ClearSelection();
    const auto* asset = SelectedCandidate();
    if (!asset)
        return;
    m_Inspection = CreatorSessionService::Get().Slots().InspectSelection(asset->CandidateId);
    if (Editor::IsRefusal(m_Inspection))
    {
        m_TakeStatus->SetText(Editor::RefusalReason(m_Inspection));
        return;
    }
    m_ReviewedJob = m_Jobs->GetSelectedValue();
    m_TakeStatus->SetText("");
    std::vector<Dropdown::Option> choices;
    for (const auto& slot : m_Inspection.at("slots"))
        choices.push_back({slot.at("bindingId").get<std::string>(), SlotName(slot), ""});
    UIUtil::SetClassPresent(*m_Slots, "hidden", false);
    SetChoices(*m_Slots, std::move(choices), {}, 0, "No compatible slots");
    ShowSlot();
}

void CreatorProjectPages::ShowSlot()
{
    const int index = m_Slots->GetSelectedIndex();
    if (!m_Inspection.contains("slots") || index < 0 ||
        static_cast<size_t>(index) >= m_Inspection.at("slots").size())
        return;
    const auto& slot = m_Inspection.at("slots").at(index);
    const auto name = m_Inspection.at("name").get<std::string>();
    auto old = slot.at("previousName").get<std::string>();
    m_Destination->SetText(name + " · " + SlotName(slot) + "\nCurrent asset  " + (old.empty() ? "None" : old));
    m_Replace->SetEnabled(!m_Pending);
}

void CreatorProjectPages::Replace()
{
    const auto* asset = SelectedCandidate();
    const int index = m_Slots->GetSelectedIndex();
    if (!asset || m_ReviewedJob != m_Jobs->GetSelectedValue() || !m_Inspection.contains("slots") ||
        index < 0 || static_cast<size_t>(index) >= m_Inspection.at("slots").size())
        return;
    const auto& slot = m_Inspection.at("slots").at(index);
    json params{{"candidateId", asset->CandidateId}, {"jobId", m_ReviewedJob},
                {"operationId", GUID::Generate().ToCompactString()}};
    for (const auto* key : {"bindingId", "targetEntityId", "componentName", "slotProperty",
                            "projectSessionEpoch", "expectedDocumentRevision"})
        params[key] = slot.at(key);
    Start("creator_adopt_asset_candidate", params);
}
} // namespace GameEngine::CreatorSession
