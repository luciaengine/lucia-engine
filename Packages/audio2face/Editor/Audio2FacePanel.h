#pragma once

#include "Audio2FaceFormantSolver.h"

#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
class Label;
namespace ECS
{
class World;
}
}

namespace GameEngine::Audio2Face
{

struct Audio2FacePanelState
{
    bool Enabled = true;
    bool UseSyntheticSpeech = true;
    bool DriveChildFaceRig = true;
    bool EnableMicroSaccades = true;
    float Gain = 3.2f;
    float AttackSmoothing = 0.25f;
    float ReleaseSmoothing = 0.55f;
    float RegularizationL2 = 0.08f;
    float SymmetryCoupling = 0.65f;
    float BlinkRatePerMin = 16.0f;
    float EmotionBlend = 0.75f;
    float EmotionNeutral = 0.60f;
    float EmotionJoy = 0.25f;
    float EmotionAnger = 0.0f;
    float EmotionSadness = 0.0f;
    float EmotionFear = 0.0f;
    float EmotionSurprise = 0.15f;
    float PreviewTime = 0.25f;
    char WavPath[256] = "";
    char EndpointUrl[128] = "";
};

class Audio2FacePanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
  public:
    static constexpr const char* kPanelId = "Audio2FacePanel";
    static constexpr const char* kAssetSourceAlias = "audio2face";
    static constexpr const char* kLayoutAssetPath = "UI/Audio2FacePanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/Audio2FacePanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/Audio2FaceChrome.css";
    static constexpr const char* kTabIconClass = "audio2face-tab-icon";

    Audio2FacePanel();
    ~Audio2FacePanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

  private:
    struct StateSnapshotTarget;
    struct SpawnFaceCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void ApplyStateEdit(const char* label, const Audio2FacePanelState& next, bool commit);
    void SyncToTargetEntity();
    ECS::EntityHandle ResolveTargetEntity(ECS::World* world) const;
    void EvaluatePreviewFrame();
    void SetStatus(const std::string& message);

    std::shared_ptr<Audio2FacePanelState> m_State;
    std::shared_ptr<bool> m_Alive;
    ECS::EntityHandle m_SpawnedRoot{};
    FormantAudio2FaceProvider m_PreviewSolver;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;

    Label* m_OutJaw = nullptr;
    Label* m_OutFunnel = nullptr;
    Label* m_OutPucker = nullptr;
    Label* m_OutSmile = nullptr;
    Label* m_OutBrow = nullptr;
    Label* m_OutBlink = nullptr;
    Label* m_OutEnergy = nullptr;
};

} // namespace GameEngine::Audio2Face
