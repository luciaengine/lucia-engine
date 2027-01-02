#pragma once

#include "Audio2FaceFormantSolver.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine::Audio2Face
{

struct Audio2FacePanelState
{
    bool UseSyntheticSpeech = true;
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
    void ApplyStateEdit(const char* label, const Audio2FacePanelState& next);
    void EvaluatePreviewFrame();
    void RefreshControlsFromState();
    void SetStatus(const std::string& message);

    std::shared_ptr<Audio2FacePanelState> m_State;
    std::shared_ptr<bool> m_Alive;
    FormantAudio2FaceProvider m_PreviewSolver;
    Editor::UndoRedoService* m_Undo = nullptr;
};

} // namespace GameEngine::Audio2Face
