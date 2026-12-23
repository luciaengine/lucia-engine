#pragma once

#include "Engine/Build/CancellableShellProcess.h"
#include "UI/UIElement.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace GameEngine
{
class Button;
class Label;
class ScrollView;
} // namespace GameEngine

namespace GameEngine::ThreeJsRuntime
{

struct ThreeJsDemoPreflight
{
    std::filesystem::path DemoScriptPath;
    std::filesystem::path ThreeRoot;
    std::filesystem::path WebLibraryRoot;
    std::filesystem::path InstallWorkingDir;
    bool HasDemoScript = false;
    bool HasThree = false;
    bool HasWebLibrary = false;
    bool UsesRepoWebLibrary = false;
    bool CanBuildWebLibrary = false;

    bool IsReady() const { return HasDemoScript && HasThree && HasWebLibrary; }
};

struct ThreeJsInstallStep
{
    std::string Label;
    std::string Command;
    std::filesystem::path WorkingDir;
};

/// Inspects demo script, Three.js package, and @openengine/web runtime locations.
ThreeJsDemoPreflight InspectThreeJsDemoRequirements(const std::filesystem::path& sourceRoot,
                                                    const std::filesystem::path& projectRoot,
                                                    const std::filesystem::path& customScriptOverride = {});

/// Builds the ordered npm install / TypeScript build commands needed to satisfy missing prerequisites.
std::vector<ThreeJsInstallStep> BuildThreeJsInstallPlan(const ThreeJsDemoPreflight& preflight);

/// Preflight check, installation, and launch modal for Tools/Three.js/Run Demo.
class ThreeJsDemoModal : public UIElement
{
  public:
    using RunCallback = std::function<bool(const std::filesystem::path& script,
                                           const std::filesystem::path& threeRoot,
                                           const std::filesystem::path& webLibraryRoot,
                                           std::string& outError)>;

    ThreeJsDemoModal();
    ~ThreeJsDemoModal() override;

    void Show(const std::filesystem::path& sourceRoot,
              const std::filesystem::path& projectRoot,
              RunCallback onRunDemo);
    void Hide();
    bool IsVisible() const { return m_Visible; }
    bool IsInstalling() const { return m_Installing; }

  private:
    void Recheck();
    void OnChooseScript();
    void OnInstallClicked();
    void OnCancelClicked();
    void OnRunClicked();
    void UpdateButtons();
    void SetStatus(const std::string& text, bool error);
    void AppendLogLine(const std::string& line);
    void FinishInstall(bool success, bool cancelled, const std::string& summary);
    void JoinWorker();

    UIElement* m_Backdrop = nullptr;
    ScrollView* m_ScrollView = nullptr;
    Label* m_ScriptStatus = nullptr;
    Label* m_ScriptDetail = nullptr;
    Label* m_ThreeStatus = nullptr;
    Label* m_ThreeDetail = nullptr;
    Label* m_WebStatus = nullptr;
    Label* m_WebDetail = nullptr;
    Label* m_Status = nullptr;
    Label* m_Log = nullptr;
    Button* m_ChooseScriptBtn = nullptr;
    Button* m_RecheckBtn = nullptr;
    Button* m_InstallBtn = nullptr;
    Button* m_CancelBtn = nullptr;
    Button* m_RunBtn = nullptr;

    std::filesystem::path m_SourceRoot;
    std::filesystem::path m_ProjectRoot;
    std::filesystem::path m_CustomScript;
    ThreeJsDemoPreflight m_Preflight;
    RunCallback m_OnRunDemo;

    bool m_Visible = false;
    bool m_Installing = false;
    std::vector<std::string> m_LogLines;
    std::atomic<bool> m_CancelRequested{false};
    CancellableShellProcess m_ActiveProcess;
    std::thread m_Worker;
    std::shared_ptr<bool> m_Alive;
};

} // namespace GameEngine::ThreeJsRuntime
