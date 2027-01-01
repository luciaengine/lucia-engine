#include "CreatorAssetSlots.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "ECS/Entity.h"
#include "Editor/Entities/EntityDisplayName.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Editor/EditorPaths.h"
#include "FileSystem/FileIdentity.h"
#include "FileSystem/FileReadQueue.h"
#include "FileSystem/FileSystem.h"
#include "JobSystem/TaskTypes.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>

namespace GameEngine::CreatorSession
{
namespace
{
using nlohmann::json;
using Edit = Editor::GameFieldEdit;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

std::string Text(const json& params, const char* key)
{
    const auto it = params.find(key);
    return it != params.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

json Alternative(std::string message)
{
    return Editor::RefuseRequest(std::move(message), {{"outcome", "ready_as_alternative"}, {"liveApplied", false}});
}

Editor::DeferredCommandPoll Reply(json response)
{
    return [response = std::move(response)](json& result) {
        result = response;
        return true;
    };
}

std::string SlotValue(const Edit::Value& value)
{
    if (const auto* guid = std::get_if<GUID>(&value))
        return guid->ToString();
    return std::get<std::string>(value);
}

bool Resolve(const fs::path& root, const AssetCandidate& candidate, AssetType type, fs::path& path, GUID& id)
{
    std::error_code ec;
    const auto relative = PathFromUtf8(candidate.AssetPath);
    if (root.empty() || candidate.AssetPath.find('\0') != std::string::npos ||
        !candidate.AssetPath.starts_with("Assets/") || relative.has_root_path() ||
        relative.lexically_normal() != relative || GetAssetTypeFromExtension(LowerCaseExtension(relative)) != type)
        return false;
    const auto base = fs::canonical(root, ec);
    if (ec)
        return false;
    path = fs::canonical(base / relative, ec);
    if (ec || path != base / relative || RelativePathUnderRoot(path, base / "Assets").empty())
        return false;
    id = RegisteredAssetId(path, type);
    return !id.IsNull() && id.ToString() == candidate.AssetGuid;
}
} // namespace

GUID RegisteredAssetId(const fs::path& path, AssetType type)
{
    const auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
    AssetMetadata meta{}, owner{};
    std::error_code ec;
    if (!registry.TryGetAssetMetadata(path, meta) || meta.Guid.IsNull() || meta.Type != type ||
        !registry.TryGetAssetMetadata(meta.Guid, owner) || owner.Guid != meta.Guid || owner.Type != type ||
        fs::canonical(owner.Path, ec) != path || ec)
        return {};
    return meta.Guid;
}

struct CreatorAssetSlots::Adoption
{
    std::string Binding;
    SlotAdoptionRequest Request;
    fs::path Root;
    fs::path Path;
    GUID Id;
    FileSystem::FileRead Check;
    FileSystem::FileReadResult Read;
    std::atomic<bool> Complete = false;
    Clock::time_point Deadline = Clock::now() + std::chrono::seconds(30);
};

CreatorAssetSlots::CreatorAssetSlots(CreatorSession& session, AssetCandidateStore& jobs)
    : m_Session(session), m_Jobs(jobs)
{
}

void CreatorAssetSlots::Attach(const Editor::EditorHostServices& host, std::shared_ptr<Edit::Replays> events)
{
    m_ImageStep = 0;
    m_Replays = std::move(events);
    Invalidate();
    m_Undo = host.Undo;
    m_Notifications = host.ChangeNotifications;
    m_Selection = host.SelectedEntityIds;
    m_Editing = host.CanWriteScene;
    m_Playing = host.IsPlayingOrPaused;
}

void CreatorAssetSlots::Invalidate()
{
    m_Targets.clear();
}

bool CreatorAssetSlots::CanEdit() const
{
    return m_Undo && m_Replays && m_Replays->Events.empty() && !m_Undo->HasOpenInteractiveEdit() &&
           ((m_Editing && m_Editing()) || (m_Playing && m_Playing()));
}

bool CreatorAssetSlots::PlaceImage(ECS::World& world, const Editor::GameImage& image,
                                   const CreatorImagePlacement::Request& request,
                                   const References::StoredAsset& asset, std::string& error)
{
    if (!CanEdit() || m_Replays->Reviewing || m_Undo->HasOpenCompound())
    {
        error = "Finish the current edit before placing an image.";
        return false;
    }
    const auto& point = request.Point;
    const auto& frame = image.Frame;
    const auto path = RelativePathUnderRoot(asset.Path, Editor::GetCurrentEditorProjectPaths().projectRoot);
    if (path.empty())
    {
        error = "The image is outside the active project.";
        return false;
    }

    EditCommand command;
    command.TargetEntityId = image.Identity.ToCompactString();
    command.OperationId = "place-" + command.TargetEntityId;
    command.GestureId = command.TargetEntityId;
    command.ProjectSessionEpoch = m_Session.Epoch();
    command.ExpectedDocumentRevision = m_Session.Pointers().DocumentRevision;
    command.ComponentName = frame.Sprite ? "Sprite2D" : "MeshRenderer";
    command.Source = "Game View/" + request.Author;
    command.Scope = ImpactScope::Layout;
    command.Label = "Place " + image.Name;
    command.TypedPatch = {{"image", {{"name", request.Name}, {"path", PathToUtf8(path)}, {"digest", asset.Digest},
        {"scene", request.View.Scene}, {"frame", request.View.Frame}, {"point", {point.X, point.Y, point.Z}},
        {"texture", image.Texture.ToString()}, {"material", image.Material.ToString()},
        {"width", frame.Width}, {"height", frame.Height}}}};
    CreatorSession::Origin origin(m_Session, request.Parent);
    const auto placed = m_Session.ApplyEdit(std::move(command), [&](const EditCommand&, json& inverse, std::string& reason) {
        inverse["image"] = nullptr;
        if (image.Place(world, *m_Undo, m_Notifications, m_Replays).IsValid())
            return true;
        reason = "The scene could not accept this image.";
        return false;
    });
    if (placed.Outcome != ApplyOutcome::Applied)
    {
        error = placed.Message.empty() ? "Could not place the image in this scene." : placed.Message;
        return false;
    }
    m_ImageStep = m_Undo->GetCurrentNodeId();
    m_ImageRevision = placed.ResultingDocumentRevision;
    return true;
}

bool CreatorAssetSlots::UndoImage()
{
    if (!CanEdit() || !m_ImageStep || m_Undo->GetPendingActionId() || m_Undo->GetCurrentNodeId() != m_ImageStep ||
        m_Session.Pointers().DocumentRevision != m_ImageRevision)
        return false;
    const auto* node = m_Undo->FindHistoryNode(m_ImageStep);
    if (!node || std::string_view(node->GetTypeName()) != "PlaceImage")
        return false;
    m_Undo->Undo();
    if (m_Undo->GetCurrentNodeId() == m_ImageStep)
        return false;
    m_ImageStep = 0;
    return true;
}

bool CreatorAssetSlots::IsAssignment(const EditCommand& command)
{
    if (command.Scope == ImpactScope::AssetSlot)
        return true;
    const auto separator = command.ComponentName.rfind("::");
    const auto component = std::string_view(command.ComponentName).substr(separator == std::string::npos ? 0 : separator + 2);
    for (const auto& [key, value] : command.TypedPatch.items())
    {
        if (std::ranges::any_of(kAssetSlots, [&](const AssetSlot& slot) {
            return EqualsIgnoreCase(component, slot.Component) && EqualsIgnoreCase(key, slot.Property);
        }))
            return true;
        if (EqualsIgnoreCase(component, "MeshRenderer") &&
            (EqualsIgnoreCase(key, "meshAsset") || EqualsIgnoreCase(key, "materialAsset") ||
             EqualsIgnoreCase(key, "meshPrimitive") || EqualsIgnoreCase(key, "meshGpuHandleId")))
            return true;
    }
    return false;
}

json CreatorAssetSlots::Destination::Describe() const
{
    return {{"bindingId", Id}, {"projectSessionEpoch", Epoch}, {"expectedDocumentRevision", Revision},
            {"sceneId", Field.SceneId}, {"targetEntityId", Field.Entity.ToString()}, {"kind", Slot.Kind},
            {"componentName", Slot.Component}, {"slotProperty", Slot.Property}, {"originalValue", SlotValue(Field.Before)},
            {"reviewedCandidateId", ReviewedCandidate}};
}

const CreatorAssetSlots::Destination* CreatorAssetSlots::Find(std::string_view id) const
{
    const auto found = std::ranges::find(m_Targets, id, &Destination::Id);
    if (found == m_Targets.end() || found->Epoch != m_Session.Epoch() ||
        found->Revision != m_Session.Pointers().DocumentRevision || !found->Field.Current() ||
        (found->RequiresSelection && Selected() != found->Field.Entity) ||
        found->Field.World.Resolve() != EngineCore::GetInstance().GetPrimaryWorld())
        return nullptr;
    return &*found;
}

std::optional<ECS::EntityHandle> CreatorAssetSlots::Selected() const
{
    if (m_Selection)
    {
        const auto ids = m_Selection();
        if (ids.size() == 1)
            return ECS::EntityHandle::FromBits(ids.front());
    }
    return {};
}

bool CreatorAssetSlots::Preview(std::string_view candidateId, const fs::path& projectRoot) const
{
    const auto* candidate = m_Jobs.FindCandidate(candidateId);
    if (!candidate)
        return false;
    const auto slot = std::ranges::find(kAssetSlots, candidate->SlotKind, &AssetSlot::Kind);
    GUID id;
    fs::path path;
    if (slot == std::end(kAssetSlots) || !Resolve(projectRoot, *candidate, slot->Type, path, id))
        return false;
    Editor::EditorSceneCommands::Get().SetAssetPreview(path, true);
    return true;
}

json CreatorAssetSlots::InspectSelection(std::string_view candidate)
{
    const auto entity = Selected();
    if (!entity)
        return Editor::RefuseRequest("Select one object in the hierarchy.");
    return Inspect({{"targetEntityId", entity->ToString()}, {"candidateId", candidate}}, true);
}

json CreatorAssetSlots::Inspect(const json& request)
{
    return Inspect(request, false);
}

json CreatorAssetSlots::Inspect(const json& request, bool requireSelection)
{
    ECS::EntityHandle entity;
    std::string error;
    if (!CanEdit() || !request.contains("targetEntityId"))
        return Editor::RefuseRequest("Select an authored entity in Edit or Play and finish any current edit.");
    if (!Editor::ReadEntityJson(request.at("targetEntityId"), "targetEntityId", entity, error))
        return Editor::RefuseRequest(error);
    auto* world = EngineCore::GetInstance().GetPrimaryWorld();
    if (!world || !world->IsValid(entity))
        return Editor::RefuseRequest("This entity is no longer in the active scene.");
    const auto reviewed = Text(request, "candidateId");
    const auto* candidate = m_Jobs.FindCandidate(reviewed);
    if (request.contains("candidateId") && !candidate)
        return Editor::RefuseRequest("Choose a candidate from this project's asset jobs.");

    json slots = json::array();
    for (const auto& slot : kAssetSlots)
    {
        if (candidate && candidate->SlotKind != slot.Kind)
            continue;
        auto binding = Edit::Bind(*world, entity, slot.Component, slot.Property);
        if (!binding || (slot.Type == AssetType::Video ? !std::holds_alternative<std::string>(binding->Before)
                        : binding->Category != slot.Type || !std::holds_alternative<GUID>(binding->Before)))
            continue;
        constexpr size_t kMaxPendingSlots = 512;
        if (m_Targets.size() == kMaxPendingSlots)
            m_Targets.pop_front();
        m_Targets.push_back({GUID::Generate().ToCompactString(), reviewed, m_Session.Epoch(),
                             m_Session.Pointers().DocumentRevision, slot, std::move(*binding), requireSelection});
        const auto& target = m_Targets.back();
        auto info = target.Describe();
        if (requireSelection)
        {
            const auto* guid = std::get_if<GUID>(&target.Field.Before);
            const auto& registry = EngineCore::GetInstance().GetAssetManager().GetRegistry();
            AssetMetadata meta;
            if (guid && registry.TryGetAssetMetadata(*guid, meta))
                info["previousName"] = PathToUtf8(FileSystem::PathAsOnDisk(meta.Path).filename());
            else if (guid)
                info["previousName"] = guid->IsNull() ? "None" : "Missing asset";
            else
                info["previousName"] = info.at("originalValue");
        }
        slots.push_back(std::move(info));
    }
    if (slots.empty())
        return Editor::RefuseRequest("No compatible authored slot is available on this entity.");
    return {{"slots", std::move(slots)}, {"name", Editor::EntityDisplayName(*world, entity)}};
}

bool CreatorAssetSlots::BindJob(const json& request, AssetJobRecord& job, std::string& error) const
{
    if (!request.contains("bindingId"))
        return true;
    const auto* target = Find(Text(request, "bindingId"));
    if (!target || !target->ReviewedCandidate.empty() || target->Slot.Kind != job.Kind)
    {
        error = "Inspect the current entity and choose a fresh slot for this kind of asset.";
        return false;
    }
    job.BindingId = target->Id;
    job.Target = target->Describe();
    job.TargetSlot = target->Slot.Property;
    return true;
}

Editor::DeferredCommandPoll CreatorAssetSlots::Adopt(const json& request, const fs::path& projectRoot)
{
    const auto* target = Find(Text(request, "bindingId"));
    const auto* job = m_Jobs.FindJob(Text(request, "jobId"));
    const auto* candidate = m_Jobs.FindCandidate(Text(request, "candidateId"));
    const auto operation = Text(request, "operationId");
    if (operation.empty() || operation.size() > 128 || !job || !candidate ||
        job->Status != AssetJobStatus::Succeeded ||
        std::ranges::find(job->CandidateIds, candidate->CandidateId) == job->CandidateIds.end())
        return Reply(Editor::RefuseRequest("Choose a completed job, its candidate and a unique operation ID."));
    if (!target || (target->ReviewedCandidate.empty() ? job->BindingId != target->Id
                                                        : target->ReviewedCandidate != candidate->CandidateId))
        return Reply(Alternative("The destination changed. Inspect the current slot with this candidate ID to review it."));
    if (!CanEdit() || request.contains("extraOverrides") || request.contains("allowPhysicsMutation") ||
        request.contains("typedPatch") || candidate->SlotKind != target->Slot.Kind)
        return Reply(Editor::RefuseRequest("Replace just one compatible slot and keep other changes separate."));
    const auto expected = target->Describe();
    for (const char* key : {"projectSessionEpoch", "expectedDocumentRevision", "targetEntityId", "componentName", "slotProperty"})
        if (!request.contains(key) || request.at(key) != expected.at(key))
            return Reply(Alternative("The original scene, revision and slot must match the inspected destination."));

    auto proposal = std::make_shared<Adoption>();
    proposal->Binding = target->Id;
    proposal->Root = projectRoot;
    proposal->Request = {operation, candidate->CandidateId, target->Field.Entity.ToString(),
                         std::string(target->Slot.Component), std::string(target->Slot.Property),
                         target->Epoch, target->Revision, job->JobId};
    auto* queue = EngineCore::GetInstance().GetFileReadQueue();
    if (!queue || !Resolve(projectRoot, *candidate, target->Slot.Type, proposal->Path, proposal->Id))
        return Reply(Editor::RefuseRequest("The candidate path and asset ID no longer match. Import the file again."));
    proposal->Check = {.Path = &proposal->Path, .Bytes = FileSystem::FileRead::kToEnd,
                       .Want = FileSystem::ReadWant::Fnv1a64};
    queue->Submit({&proposal->Check, 1}, {&proposal->Read, 1}, JobSystem::JobPriority::Normal, nullptr,
                  [proposal] { proposal->Complete.store(true); });
    return [this, proposal](json& result) { return Finish(*proposal, result); };
}

bool CreatorAssetSlots::Finish(Adoption& proposal, json& result)
{
    if (Clock::now() > proposal.Deadline)
    {
        result = Editor::RefuseRequest("The asset did not become ready in time. The scene is unchanged.");
        return true;
    }
    if (!proposal.Complete.load())
        return false;
    const auto* target = Find(proposal.Binding);
    if (!CanEdit() || !target || Editor::GetCurrentEditorProjectPaths().projectRoot != proposal.Root)
    {
        result = Alternative("The target changed during validation. Inspect the new version before replacing it.");
        return true;
    }
    if (target->Slot.Type != AssetType::Video)
    {
        const auto asset = EngineCore::GetInstance().GetAssetManager().GetAssetOrRequestLoad(proposal.Id);
        if (asset.State == AssetRequestState::Loading)
            return false;
        if (!asset.Instance || asset.Instance->GetType() != target->Slot.Type)
        {
            result = Editor::RefuseRequest("The candidate could not be loaded.");
            return true;
        }
    }
    const auto* candidate = m_Jobs.FindCandidate(proposal.Request.CandidateId);
    fs::path path;
    GUID id;
    if (!candidate || !Resolve(proposal.Root, *candidate, target->Slot.Type, path, id) ||
        path != proposal.Path || id != proposal.Id || proposal.Read.Status != FileSystem::FileReadStatus::Complete ||
        !proposal.Read.Digest || candidate->ContentDigest != std::format("fnv1a64:{:016x}", *proposal.Read.Digest) ||
        FileSystem::ReadFileFacts(path) != proposal.Read.Facts)
    {
        result = Editor::RefuseRequest("The candidate file changed. Import it as a new take.");
        return true;
    }
    result = Commit(*target, proposal);
    return true;
}

json CreatorAssetSlots::Commit(const Destination& target, Adoption& proposal)
{
    EditCommand command;
    std::string error;
    if (!m_Jobs.BuildSlotAdoptionCommand(proposal.Request, command, error))
        return Editor::RefuseRequest(error);
    const auto& property = proposal.Request.SlotProperty;
    Edit::Value value = proposal.Id;
    if (target.Slot.Type == AssetType::Video)
        value = command.TypedPatch.at(property).get<std::string>();
    if (target.Field.Before == value)
        return Editor::RefuseRequest("The slot already uses this asset.");
    const auto* request = m_Session.Timeline().AssetRequest(proposal.Request.JobId);
    CreatorSession::Origin origin(m_Session, request ? request->Id : std::string{});
    const auto applied = m_Session.ApplyEdit(std::move(command), [&](const EditCommand& edit, json& inverse, std::string& reason) {
        Edit change;
        inverse[property] = SlotValue(target.Field.Before);
        if (change.Begin(target.Field, edit.Label, edit.GestureId, *m_Undo, m_Notifications, m_Replays) &&
            change.Preview(value) && change.Commit())
            return true;
        change.Cancel();
        reason = "The current slot cannot accept this asset. Use a single static mesh for a model swap.";
        return false;
    });
    if (applied.Outcome != ApplyOutcome::Applied)
        return Editor::RefuseRequest(applied.Message);
    return {{"outcome", "applied"}, {"documentRevision", applied.ResultingDocumentRevision},
            {"liveApplied", true}, {"runtimeAckPending", applied.RuntimeAckPending},
            {"candidateId", proposal.Request.CandidateId}, {"slotProperty", property},
            {"previousValue", SlotValue(target.Field.Before)}, {"value", SlotValue(value)}};
}
} // namespace GameEngine::CreatorSession
