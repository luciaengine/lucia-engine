#pragma once

#include "CreatorSessionState.h"
#include "LiveTuningSchema.h"
#include "ECS/ECS.h"
#include "GameView/GameCameraLens.h"
#include "Types/FlatMap.h"

#include <chrono>
#include <optional>

namespace GameEngine::Editor
{
struct EditorHostServices;
}

namespace GameEngine::CreatorSession
{
/// Owns the editor-side lifetimes of controls, previews and their runtime observations.
class LiveTuningController
{
public:
    static constexpr std::string_view kLens = "game.camera.fovY";

    LiveTuningController(CreatorSession& session, LiveTuningRegistry& registry);
    void Attach(const Editor::EditorHostServices& host);
    void LoadProjectControls(const std::filesystem::path& projectRoot);
    const std::shared_ptr<Editor::GameFieldEdit::Replays>& HistoryEvents() const { return m_Replays; }
    void SynchronizeHistory();
    void FinishPlay();
    void Invalidate();
    void Update();
    void Cancel(std::string_view gesture);
    bool Sample(std::string_view key, std::string_view binding, std::string_view gesture, double value,
                bool finish, bool reset = false, std::string_view author = {});
    nlohmann::json Apply(const nlohmann::json& request, const EditCommand& command);
    nlohmann::json CustomizeEditor(const nlohmann::json& request);
    nlohmann::json List(std::string_view category, const nlohmann::json& request);
    /// Controls on the selected object first, then the active view.
    std::vector<TuningKeyDescriptor> Controls() const;
    const std::string& BindingFor(std::string_view key) const;
    std::optional<float> ValueFor(std::string_view key) const;
    nlohmann::json Observation() const;
    const std::string& Binding() const { return m_Binding; }
    const std::string& Status() const { return m_Status; }
    float Degrees() const { return m_Degrees; }
    bool Playing() const { return m_Playing && m_Playing(); }

private:
    using Clock = std::chrono::steady_clock;
    struct CommitTiming
    {
        Clock::time_point Start;
        Clock::time_point Applied;
        Clock::time_point DeclarationStart{};
    };

    struct Receipt
    {
        nlohmann::json Request;
        nlohmann::json Result;
    };

    struct Control
    {
        std::string Key;
        std::string Token;
        Editor::GameFieldEdit::Binding Field;
        float Value;
    };
    void ClearFields();
    void BindFields(ECS::World& world, ECS::EntityHandle entity);
    void UpdateFields(ECS::World* world);
    Control* FindControl(std::string_view key);
    const Control* FindControl(std::string_view key) const;
    bool StartGesture(std::string_view key, std::string_view gesture, std::string title = {});
    void Observe(float degrees);
    void ClearObservation();
    bool FlushPreview();
    bool Write(std::string_view key, const EditCommand& command, nlohmann::json& inverse, std::string& reason);
    void ExpectFrame(std::string operation, std::string gesture);
    nlohmann::json Commit(std::string_view key, EditCommand command, double requested);
    void Detach(std::string reason);

    CreatorSession& m_Session;
    LiveTuningRegistry& m_Registry;
    std::vector<Control> m_Controls;
    std::vector<TuningKeyDescriptor> m_ProjectControls;
    std::string m_ProjectError;
    std::vector<uint8_t> m_Scratch;
    std::function<std::vector<uint64_t>()> m_Selection;
    std::optional<ECS::EntityHandle> m_Selected;
    std::optional<ECS::EntityHandle> m_FieldTarget;
    ECS::ComponentSignature m_FieldSignature;
    Editor::HistoryWorldRef m_World;
    uint64_t m_WorldGeneration = 0;
    Editor::GameFieldEdit m_Field;
    std::string m_ActiveKey;
    std::function<bool()> m_Playing;
    std::function<bool(Editor::GameCameraFrame&)> m_ReadFrame;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
    Editor::GameCameraFrame m_Frame;
    Editor::GameCameraLens m_Lens;
    std::shared_ptr<Editor::GameFieldEdit::Replays> m_Replays = std::make_shared<Editor::GameFieldEdit::Replays>();
    std::optional<Editor::GameFieldEdit::Replay> m_ReplayedLens;
    std::string m_SceneId;
    std::string m_Binding;
    std::string m_Status = "Enter Play to tune the game.";
    std::string m_Gesture;
    std::optional<float> m_Pending;
    float m_Start = 0;
    float m_Degrees = 0;
    uint64_t m_BaseFrame = 0;
    uint64_t m_ConfirmedFrame = 0;
    uint64_t m_Revision = 0;
    uint64_t m_FirstPending = 0;
    std::optional<CommitTiming> m_CommitTiming;
    std::string m_Operation;
    std::string m_OperationBinding;
    std::string m_LastGesture;
    FlatMap<std::string, Receipt> m_Receipts;
};
} // namespace GameEngine::CreatorSession
