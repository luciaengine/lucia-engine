#include "LiveTuningController.h"

#include "AssetCore/GUID.h"
#include "Components/Rendering/Camera.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "ECS/Entity.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Types/StringUtils.h"

#include <cmath>

namespace GameEngine::CreatorSession
{
using nlohmann::json;

LiveTuningController::LiveTuningController(CreatorSession& session, LiveTuningRegistry& registry)
    : m_Session(session), m_Registry(registry)
{
}

void LiveTuningController::Attach(const Editor::EditorHostServices& host)
{
    Invalidate();
    m_Replays = std::make_shared<Editor::GameFieldEdit::Replays>();
    m_Selection = host.SelectedEntityIds;
    m_Playing = host.IsPlayingOrPaused;
    m_ReadFrame = host.GetGameViewCamera;
    m_Undo = host.Undo;
    m_Notifications = host.ChangeNotifications;
}

void LiveTuningController::Detach(std::string reason)
{
    if (m_ActiveKey == kLens)
        Cancel(m_Gesture);
    m_Registry.RemoveKey(kLens);
    m_Frame = {};
    m_Binding.clear();
    m_SceneId.clear();
    ClearObservation();
    m_Status = std::move(reason);
}

void LiveTuningController::ClearObservation()
{
    m_Operation.clear();
    m_OperationBinding.clear();
    m_LastGesture.clear();
    m_CommitTiming.reset();
    m_BaseFrame = m_ConfirmedFrame = m_Revision = m_FirstPending = 0;
}

void LiveTuningController::Invalidate()
{
    UpdateFields(nullptr);
    Detach("Enter Play to tune selected objects.");
    m_ReplayedLens.reset();
    m_Receipts.Clear();
}

void LiveTuningController::SynchronizeHistory()
{
    for (const auto& event : m_Replays->Events)
    {
        if (m_Session.ReplayGesture(event.Gesture, event.Undo) && event.Entity == m_Frame.Entity &&
            event.Type == ECS::GetComponentTypeId<Components::Camera>())
            m_ReplayedLens = event;
    }
    m_Replays->Events.clear();
}

void LiveTuningController::FinishPlay()
{
    std::vector<std::string> kept;
    json originals = json::object();
    for (const auto& event : m_Replays->Events)
    {
        if (event.Undo)
            continue;
        kept.push_back(event.Gesture);
        if (event.RebasedFrom)
        {
            const auto& value = *event.RebasedFrom;
            if (const auto* number = std::get_if<float>(&value))
                originals[event.Gesture] = *number;
            else if (const auto* id = std::get_if<GUID>(&value))
                originals[event.Gesture] = id->ToString();
            else
                originals[event.Gesture] = std::get<std::string>(value);
        }
    }
    *m_Replays = {};
    m_Session.FinishPlay(kept, false, originals);
}

void LiveTuningController::Update()
{
    SynchronizeHistory();
    if (!Playing())
    {
        if (!m_Binding.empty() || m_FieldTarget)
            Invalidate();
        return;
    }
    Editor::GameCameraFrame frame;
    const bool hasCamera = m_Undo && m_ReadFrame && m_ReadFrame(frame);
    auto* world = hasCamera ? ECS::World::FindLiveWorld(frame.Run.WorldId) : EngineCore::GetInstance().GetPrimaryWorld();
    UpdateFields(world);
    if (m_Pending && m_ActiveKey != kLens)
        FlushPreview();
    if (!hasCamera)
    {
        if (!m_Binding.empty())
            Detach("Select an object to tune it.");
        return;
    }
    std::string sceneId;
    std::string reason;
    float degrees;
    if (!Editor::GameCameraLens::Read(frame, sceneId, degrees, reason))
        return Detach(std::move(reason));

    if (frame.Run != m_Frame.Run || frame.WorldGeneration != m_Frame.WorldGeneration
        || frame.ViewId != m_Frame.ViewId || frame.Entity != m_Frame.Entity || sceneId != m_SceneId)
    {
        Detach("Stop Play to review your changes.");
        m_SceneId = sceneId;
        TuningKeyDescriptor lens;
        lens.KeyId = kLens;
        lens.Label = "Vertical field of view";
        lens.Category = "camera";
        lens.ComponentName = "Camera";
        lens.PropertyPath = "FovY";
        lens.TargetEntityId = frame.Entity.ToString();
        lens.Unit = "deg";
        lens.MinValue = std::min(40.0, std::floor(static_cast<double>(degrees)));
        lens.MaxValue = std::max(110.0, std::ceil(static_cast<double>(degrees)));
        lens.MinValue = std::max(0.1, lens.MinValue);
        lens.Step = 1;
        lens.DefaultValue = degrees;
        lens.Scope = ImpactScope::VisualTuning;
        if (!m_Registry.RegisterKey(std::move(lens), reason))
            return Detach(std::move(reason));
        m_Binding = GUID::Generate().ToCompactString();
        m_Degrees = degrees;
    }
    m_Frame = frame;
    Observe(degrees);
    if (m_Pending && m_ActiveKey == kLens)
        FlushPreview();
}

void LiveTuningController::Observe(float degrees)
{
    if (m_ReplayedLens)
    {
        if (m_ReplayedLens->Entity == m_Frame.Entity)
        {
            m_Degrees = degrees;
            ExpectFrame(m_ReplayedLens->Undo ? "undo" : "redo", m_ReplayedLens->Gesture);
        }
        m_ReplayedLens.reset();
    }
    if (degrees != m_Degrees)
    {
        if (m_ActiveKey == kLens)
            Cancel(m_Gesture);
        m_Degrees = degrees;
        m_Binding = GUID::Generate().ToCompactString();
        ClearObservation();
        m_Status = "The camera changed outside Live Tuning. Check the current value before retrying.";
        return;
    }
    if (m_Revision == 0 || m_ConfirmedFrame != 0 || m_Frame.WaitingForExtraction
        || m_Frame.FrameIndex <= m_BaseFrame || !m_Gesture.empty())
        return;
    // A previous preview can already have the requested angle. It does not
    // establish that a declaration consumed the committed edit.
    if (m_CommitTiming && m_Frame.DeclarationStart != Clock::time_point{} &&
        m_Frame.DeclarationStart < m_CommitTiming->Applied)
        return;
    if (!std::isfinite(m_Frame.VerticalDegrees) || std::abs(m_Frame.VerticalDegrees - m_Degrees) > 0.1f)
    {
        m_Status = "Game View has a different projection. Check the camera controller.";
        return;
    }
    m_ConfirmedFrame = m_Frame.FrameIndex;
    if (m_CommitTiming)
        m_CommitTiming->DeclarationStart = m_Frame.DeclarationStart;
    // Do not acknowledge intervening edits that this camera cannot observe.
    if (m_FirstPending == m_Session.Pointers().ActiveRuntimeRevision + 1)
        m_Session.AckRuntimeRevision(m_Session.Epoch(), m_Revision);
    m_FirstPending = 0;
    m_Status = "Game View uses this angle. Stop Play to review changes.";
}

void LiveTuningController::ExpectFrame(std::string operation, std::string gesture)
{
    m_CommitTiming.reset();
    m_Operation = std::move(operation);
    m_OperationBinding = m_Binding;
    m_LastGesture = std::move(gesture);
    m_BaseFrame = m_Frame.FrameIndex;
    m_ConfirmedFrame = 0;
    const uint64_t revision = m_Session.Pointers().DocumentRevision;
    if (!m_FirstPending || revision != m_Revision + 1)
        m_FirstPending = revision;
    m_Revision = revision;
    m_Status = "Waiting for a new Game View frame.";
}

json LiveTuningController::Observation() const
{
    if (m_Binding.empty())
        return nullptr;
    // Keep the committed evidence for cancellation, but never attach it to
    // a different value while another drag is in progress.
    const bool preview = m_ActiveKey == kLens;
    const uint64_t confirmed = preview ? 0 : m_ConfirmedFrame;
    json commitMs = nullptr;
    json declarationMs = nullptr;
    if (!preview && m_CommitTiming)
    {
        using Milliseconds = std::chrono::duration<double, std::milli>;
        const auto& timing = *m_CommitTiming;
        commitMs = Milliseconds(timing.Applied - timing.Start).count();
        if (timing.DeclarationStart != Clock::time_point{})
            declarationMs = Milliseconds(timing.DeclarationStart - timing.Start).count();
    }
    return {{"operationId", preview ? "" : m_Operation}, {"gestureId", preview ? m_Gesture : m_LastGesture},
            {"bindingId", preview || m_OperationBinding.empty() ? m_Binding : m_OperationBinding},
            {"previewActive", preview},
            {"viewId", m_Frame.ViewId}, {"worldId", m_Frame.Run.WorldId}, {"sceneEntityId", m_SceneId},
            {"targetEntityId", m_Frame.Entity.ToString()}, {"effectiveValue", m_Degrees},
            {"revision", preview ? 0 : m_Revision}, {"baseFrameIndex", preview ? 0 : m_BaseFrame},
            {"frameIndex", m_Frame.FrameIndex},
            {"waitingForExtraction", m_Frame.WaitingForExtraction}, {"declaredVerticalDegrees", m_Frame.VerticalDegrees},
            {"confirmedFrameIndex", confirmed}, {"declarationConfirmed", confirmed != 0},
            {"commitMs", commitMs}, {"commitToDeclarationStartMs", declarationMs},
            {"confirmedAfterFrames", confirmed ? json(confirmed - m_BaseFrame) : json(nullptr)},
            {"presentationConfirmed", false}};
}

void LiveTuningController::Cancel(std::string_view gesture)
{
    if (m_Gesture.empty() || gesture != m_Gesture)
        return;
    if (m_ActiveKey == kLens)
    {
        m_Lens.Cancel();
        m_Degrees = m_Start;
    }
    else
    {
        m_Field.Cancel();
        if (auto* control = FindControl(m_ActiveKey))
            control->Value = m_Start;
    }
    m_Pending.reset();
    m_Gesture.clear();
    m_ActiveKey.clear();
    m_Status = "Preview canceled.";
}

bool LiveTuningController::FlushPreview()
{
    const float value = *m_Pending;
    m_Pending.reset();
    if (m_ActiveKey == kLens && m_Lens.Preview(value))
    {
        m_Degrees = value;
        return true;
    }
    if (auto* control = FindControl(m_ActiveKey); control && m_Field.Preview(value))
    {
        control->Value = value;
        return true;
    }
    Cancel(m_Gesture);
    m_Status = "This field changed. Check its current value before editing.";
    return false;
}

bool LiveTuningController::StartGesture(std::string_view key, std::string_view gesture, std::string title)
{
    if (!m_Gesture.empty())
        return m_Gesture == gesture && m_ActiveKey == key;
    if (!m_Undo || !Playing())
        return false;
    if (key == kLens)
    {
        if (!m_Lens.Begin(m_Frame, m_SceneId, m_Degrees, std::string(gesture), *m_Undo, m_Notifications,
                          m_Replays, std::move(title)))
            return false;
        m_Start = m_Degrees;
    }
    else
    {
        const auto* control = FindControl(key);
        const auto* descriptor = m_Registry.FindKey(key);
        if (!control || !descriptor)
            return false;
        if (title.empty())
            title = "Tune " + descriptor->Label;
        if (!m_Field.Begin(control->Field, std::move(title), std::string(gesture), *m_Undo, m_Notifications, m_Replays))
            return false;
        m_Start = control->Value;
    }
    m_Gesture = gesture;
    m_ActiveKey = key;
    return true;
}

bool LiveTuningController::Sample(std::string_view key, std::string_view binding, std::string_view gesture,
                                  double value, bool finish, bool reset, std::string_view author)
{
    const auto* descriptor = m_Registry.FindKey(key);
    double normalized;
    if (!descriptor || gesture.empty() || !LiveTuningRegistry::Normalize(*descriptor, value, !reset, normalized))
        return false;
    const bool bound = key == kLens || FindControl(key);
    if (!finish)
    {
        if (!bound)
            return true;
        if (binding.empty() || binding != BindingFor(key) || !StartGesture(key, gesture))
            return false;
        m_Pending = static_cast<float>(normalized);
        return true;
    }

    if (bound)
    {
        if (gesture == m_Gesture)
            m_Pending.reset();
        Update();
        if (binding.empty() || binding != BindingFor(key) || !ValueFor(key) ||
            (!m_Gesture.empty() && (gesture != m_Gesture || key != m_ActiveKey)))
            return false;
    }
    EditCommand command;
    std::string reason;
    if (!m_Registry.BuildSliderEditCommand(key, value, GUID::Generate().ToCompactString(), std::string(gesture),
            m_Session.Epoch(), m_Session.Pointers().DocumentRevision, command, reason, !reset))
        return false;
    if (!author.empty())
    {
        command.Source = "live-tuning/" + std::string(author);
        command.Label += " · " + std::string(author);
    }
    return !Editor::IsRefusal(Commit(key, std::move(command), value));
}

bool LiveTuningController::Write(std::string_view key, const EditCommand& command, json& inverse, std::string& reason)
{
    const bool lens = key == kLens;
    auto* control = FindControl(key);
    if (!lens && !control)
        return Editor::EditorSceneCommands::Get().ApplyComponentPatch(
            command.TargetEntityId, command.ComponentName, command.TypedPatch.dump(), reason);

    if (!StartGesture(key, command.GestureId, command.Source.starts_with("live-tuning/") ? command.Label : ""))
    {
        reason = "The target changed or another edit is open.";
        return false;
    }
    inverse = {{command.TypedPatch.begin().key(), m_Start}};
    m_Pending = command.TypedPatch.begin().value().get<float>();
    if (!FlushPreview() || !(lens ? m_Lens.Commit() : m_Field.Commit()))
    {
        Cancel(command.GestureId);
        reason = "The current value changed. Read the control and retry.";
        return false;
    }
    if (control)
        control->Field.Before = control->Value;
    m_Gesture.clear();
    m_ActiveKey.clear();
    return true;
}

json LiveTuningController::Commit(std::string_view key, EditCommand command, double requested)
{
    const bool lens = key == kLens;
    const double effective = command.TypedPatch.begin().value().get<double>();
    const auto current = ValueFor(key);
    const bool unchanged = current && static_cast<float>(effective) == (m_Gesture.empty() ? *current : m_Start);
    if (unchanged)
    {
        Cancel(command.GestureId);
        m_Status = "This setting already has that value.";
    }
    else
    {
        const auto start = lens ? Clock::now() : Clock::time_point{};
        const auto result = m_Session.ApplyEdit(command, [this, key](const auto& edit, json& inverse, std::string& reason) {
            return Write(key, edit, inverse, reason);
        });
        if (result.Outcome != ApplyOutcome::Applied && result.Outcome != ApplyOutcome::RebasedAndApplied)
        {
            Cancel(command.GestureId);
            m_Status = result.Message;
            return Editor::RefuseRequest(m_Status, {{"operationId", command.OperationId},
                {"documentRevision", m_Session.Pointers().DocumentRevision}, {"liveApplied", false}});
        }
        if (lens)
        {
            const auto applied = Clock::now();
            ExpectFrame(command.OperationId, command.GestureId);
            m_CommitTiming = CommitTiming{start, applied};
        }
        else
            m_Status = "Value updated. Check the effect in Play.";
    }
    return {{"operationId", command.OperationId}, {"gestureId", command.GestureId},
            {"targetEntityId", command.TargetEntityId}, {"requestedValue", requested},
            {"effectiveValue", effective}, {"adjusted", requested != effective},
            {"documentRevision", m_Session.Pointers().DocumentRevision}, {"liveApplied", !unchanged},
            {"runtimeAckPending", !unchanged}, {"outcome", unchanged ? "unchanged" : "applied"},
            {"message", m_Status}, {"observation", lens && !unchanged ? Observation() : json(nullptr)}};
}

json LiveTuningController::Apply(const json& request, const EditCommand& command)
{
    if (!request.contains("keyId") || !request.at("keyId").is_string() || !request.contains("bindingId")
        || !request.contains("expectedDocumentRevision") || command.ProjectSessionEpoch != m_Session.Epoch())
        return Editor::RefuseRequest("Read the tuning key, binding, epoch and revision before editing.");
    if (const auto* receipt = m_Receipts.Find(command.OperationId))
    {
        if (receipt->Request != request)
            return Editor::RefuseRequest("This operation ID was already used for a different edit.");
        return receipt->Result;
    }
    const auto& key = request.at("keyId").get_ref<const std::string&>();
    const auto* descriptor = m_Registry.FindKey(key);
    if (!descriptor || !ValueFor(key) || request.at("bindingId") != BindingFor(key) || !Playing()
        || command.TargetEntityId != descriptor->TargetEntityId || command.ComponentName != descriptor->ComponentName
        || command.Policy != descriptor->Policy || (request.contains("impactScope") && command.Scope != descriptor->Scope)
        || command.TypedPatch.size() != 1 || !EqualsIgnoreCase(command.TypedPatch.begin().key(), descriptor->PropertyPath)
        || !command.TypedPatch.begin().value().is_number() || request.contains("inversePatch"))
        return Editor::RefuseRequest("Use the current target, binding and one numeric field from creator_list_tuning_keys.");
    if (!m_Gesture.empty() || (key == kLens && m_Frame.WaitingForExtraction))
        return Editor::RefuseRequest("Wait for the current gesture or Game View update to finish.");
    if (command.ExpectedDocumentRevision != m_Session.Pointers().DocumentRevision)
        return Editor::RefuseRequest("The proposal is stale. Read the current value before proposing another edit.");

    const double requested = command.TypedPatch.begin().value().get<double>();
    EditCommand edit;
    std::string error;
    if (!m_Registry.BuildSliderEditCommand(key, requested, command.OperationId, GUID::Generate().ToCompactString(),
                                           m_Session.Epoch(), command.ExpectedDocumentRevision, edit, error))
        return Editor::RefuseRequest(error);
    json result = Commit(key, std::move(edit), requested);
    if (!Editor::IsRefusal(result))
        m_Receipts.InsertOrAssign(command.OperationId, {request, result});
    return result;
}
} // namespace GameEngine::CreatorSession
