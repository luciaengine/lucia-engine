#include "ThreeJsDemoModal.h"

#include "Input/KeyCodes.h"
#include "Platform/Shell.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"
#include "UI/UiPostHandle.h"

#include <array>
#include <string_view>
#include <utility>

namespace GameEngine::ThreeJsRuntime
{
namespace
{
constexpr const char* kLayoutAssetPath = "UI/controls/ThreeJsDemoModal/ThreeJsDemoModal.uxml";
constexpr const char* kStyleAssetPath = "UI/controls/ThreeJsDemoModal/ThreeJsDemoModal.css";
constexpr std::size_t kMaxLogLines = 24;
constexpr const char* kHiddenClass = "hidden";
constexpr const char* kBadgeReadyClass = "threejs-demo-badge-ready";
constexpr const char* kBadgeMissingClass = "threejs-demo-badge-missing";
constexpr const char* kStatusErrorClass = "threejs-demo-status-error";

constexpr std::array<std::string_view, 14> kRequiredIds = {
    "threejs-demo-scroll",
    "threejs-demo-content",
    "threejs-check-script-status",
    "threejs-check-script-detail",
    "threejs-check-three-status",
    "threejs-check-three-detail",
    "threejs-check-web-status",
    "threejs-check-web-detail",
    "threejs-demo-status",
    "threejs-demo-log",
    "threejs-demo-choose-script",
    "threejs-demo-recheck",
    "threejs-demo-install",
    "threejs-demo-cancel",
};

bool IsRegularFile(const std::filesystem::path& path)
{
    if (path.empty())
        return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

std::filesystem::path FirstExistingDirWithFile(const std::vector<std::filesystem::path>& candidates,
                                               const std::filesystem::path& requiredRelativeFile)
{
    for (const auto& candidate : candidates)
    {
        if (candidate.empty())
            continue;
        std::error_code ec;
        if (std::filesystem::is_directory(candidate, ec) && IsRegularFile(candidate / requiredRelativeFile))
            return candidate.lexically_normal();
    }
    return {};
}

void SetHidden(UIElement* element, bool hidden)
{
    if (!element)
        return;
    if (hidden)
        element->AddClass(kHiddenClass);
    else
        element->RemoveClass(kHiddenClass);
}

void SetBadge(Label* badge, bool ready)
{
    if (!badge)
        return;
    badge->SetText(ready ? "Ready" : "Missing");
    if (ready)
    {
        badge->RemoveClass(kBadgeMissingClass);
        badge->AddClass(kBadgeReadyClass);
    }
    else
    {
        badge->RemoveClass(kBadgeReadyClass);
        badge->AddClass(kBadgeMissingClass);
    }
}

#if !defined(_WIN32)
std::string QuoteSingleShell(const std::string& value)
{
    std::string out;
    out.reserve(value.size() + 2);
    out.push_back('\'');
    for (char ch : value)
    {
        if (ch == '\'')
            out += "'\\''";
        else
            out.push_back(ch);
    }
    out.push_back('\'');
    return out;
}
#endif

std::string WrapWithToolPath(const std::string& command)
{
#if !defined(_WIN32)
    return "PATH=" + QuoteSingleShell(PathWithPackageManagerFolders()) + " " + command;
#else
    return command;
#endif
}

} // namespace

ThreeJsDemoPreflight InspectThreeJsDemoRequirements(const std::filesystem::path& contentRoot,
                                                    const std::filesystem::path& projectRoot,
                                                    const std::filesystem::path& customScriptOverride)
{
    ThreeJsDemoPreflight result;
    const std::filesystem::path repoTsDir =
        contentRoot.empty() ? std::filesystem::path{} : (contentRoot / "Apps" / "WebLibrary" / "ts");

    const auto demo = contentRoot.empty() ? std::filesystem::path{} : contentRoot / "Tools/ThreeJsDemo";
    const auto three = demo.empty() ? std::filesystem::path{} : demo / "three";
    const auto web = demo.empty() ? std::filesystem::path{} : demo / "web";
    const bool builtIn = customScriptOverride.empty();
    if (!builtIn)
        result.DemoScriptPath = customScriptOverride.lexically_normal();
    else if (!demo.empty() && IsRegularFile(demo / "main.js"))
        result.DemoScriptPath = demo / "main.js";
    else if (!contentRoot.empty())
        result.DemoScriptPath = (contentRoot / "Apps" / "WebLibrary" / "examples" / "three" / "main.js").lexically_normal();
    result.HasDemoScript = IsRegularFile(result.DemoScriptPath);

    const std::filesystem::path entryDir = result.DemoScriptPath.parent_path();
    result.ThreeRoot = FirstExistingDirWithFile(
        {
            builtIn ? three : std::filesystem::path{},
            projectRoot.empty() ? std::filesystem::path{} : (projectRoot / "node_modules" / "three"),
            entryDir.empty() ? std::filesystem::path{} : (entryDir / "node_modules" / "three"),
            builtIn ? std::filesystem::path{} : three,
            repoTsDir.empty() ? std::filesystem::path{} : (repoTsDir / "node_modules" / "three"),
        },
        std::filesystem::path("build") / "three.module.js");
    result.HasThree = !result.ThreeRoot.empty();

    result.WebLibraryRoot = FirstExistingDirWithFile(
        {
            builtIn ? web : std::filesystem::path{},
            projectRoot.empty() ? std::filesystem::path{} : (projectRoot / "node_modules" / "@lucia" / "web" / "dist" / "src"),
            entryDir.empty() ? std::filesystem::path{} : (entryDir / "node_modules" / "@lucia" / "web" / "dist" / "src"),
            projectRoot.empty() ? std::filesystem::path{} : (projectRoot / "node_modules" / "@openengine" / "web" / "dist" / "src"),
            entryDir.empty() ? std::filesystem::path{} : (entryDir / "node_modules" / "@openengine" / "web" / "dist" / "src"),
            builtIn ? std::filesystem::path{} : web,
            repoTsDir.empty() ? std::filesystem::path{} : (repoTsDir / "dist" / "src"),
        },
        "index.js");
    result.HasWebLibrary = !result.WebLibraryRoot.empty();

    result.UsesRepoWebLibrary = !repoTsDir.empty() && IsRegularFile(repoTsDir / "package.json");
    result.CanBuildWebLibrary = !repoTsDir.empty() && IsRegularFile(repoTsDir / "tsconfig.build.json");
    result.InstallWorkingDir = result.UsesRepoWebLibrary ? repoTsDir.lexically_normal() : projectRoot.lexically_normal();
    return result;
}

std::vector<ThreeJsInstallStep> BuildThreeJsInstallPlan(const ThreeJsDemoPreflight& preflight)
{
    std::vector<ThreeJsInstallStep> steps;
    if (!preflight.HasThree && !preflight.InstallWorkingDir.empty())
    {
        if (preflight.UsesRepoWebLibrary)
        {
            steps.push_back({
                "Installing Three.js dependencies",
                WrapWithToolPath("npm install --no-audit --no-fund"),
                preflight.InstallWorkingDir,
            });
        }
        else
        {
            steps.push_back({
                "Installing three package",
                WrapWithToolPath("npm install --no-audit --no-fund three"),
                preflight.InstallWorkingDir,
            });
        }
    }
    if (!preflight.HasWebLibrary && preflight.CanBuildWebLibrary && !preflight.InstallWorkingDir.empty())
    {
        steps.push_back({
            "Building @lucia/web runtime",
            WrapWithToolPath("npx --no-install tsc -p tsconfig.build.json"),
            preflight.InstallWorkingDir,
        });
    }
    return steps;
}

ThreeJsDemoModal::ThreeJsDemoModal()
    : m_Alive(std::make_shared<bool>(true))
{
    AddClass("modal-overlay");
    SetOverlayLayer(OverlayLayer::BlockingDialog);
    RequestSubtreeStyleAssetPath(kStyleAssetPath, "editor");

    std::unique_ptr<UIElement> backdrop = Editor::ControlLayoutLoader::Load(kLayoutAssetPath, kRequiredIds);
    if (!backdrop)
        return;

    m_Backdrop = backdrop.get();
    m_Backdrop->SetFocusable(true);
    m_ScrollView = dynamic_cast<ScrollView*>(m_Backdrop->FindById("threejs-demo-scroll"_sid));
    if (UIElement* content = m_Backdrop->FindById("threejs-demo-content"_sid);
        m_ScrollView && content && content->GetParent() == m_ScrollView)
    {
        m_ScrollView->AddContent(m_ScrollView->TakeChild(content));
    }
    m_ScriptStatus = dynamic_cast<Label*>(m_Backdrop->FindById("threejs-check-script-status"_sid));
    m_ScriptDetail = dynamic_cast<Label*>(m_Backdrop->FindById("threejs-check-script-detail"_sid));
    m_ThreeStatus = dynamic_cast<Label*>(m_Backdrop->FindById("threejs-check-three-status"_sid));
    m_ThreeDetail = dynamic_cast<Label*>(m_Backdrop->FindById("threejs-check-three-detail"_sid));
    m_WebStatus = dynamic_cast<Label*>(m_Backdrop->FindById("threejs-check-web-status"_sid));
    m_WebDetail = dynamic_cast<Label*>(m_Backdrop->FindById("threejs-check-web-detail"_sid));
    m_Status = dynamic_cast<Label*>(m_Backdrop->FindById("threejs-demo-status"_sid));
    m_Log = dynamic_cast<Label*>(m_Backdrop->FindById("threejs-demo-log"_sid));
    m_ChooseScriptBtn = dynamic_cast<Button*>(m_Backdrop->FindById("threejs-demo-choose-script"_sid));
    m_RecheckBtn = dynamic_cast<Button*>(m_Backdrop->FindById("threejs-demo-recheck"_sid));
    m_InstallBtn = dynamic_cast<Button*>(m_Backdrop->FindById("threejs-demo-install"_sid));
    m_CancelBtn = dynamic_cast<Button*>(m_Backdrop->FindById("threejs-demo-cancel"_sid));
    m_RunBtn = dynamic_cast<Button*>(m_Backdrop->FindById("threejs-demo-run"_sid));

    if (m_ChooseScriptBtn)
        m_ChooseScriptBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnChooseScript(); });
    if (m_RecheckBtn)
        m_RecheckBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { Recheck(); });
    if (m_InstallBtn)
        m_InstallBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnInstallClicked(); });
    if (m_CancelBtn)
        m_CancelBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnCancelClicked(); });
    if (m_RunBtn)
        m_RunBtn->RegisterEventHandler(kEventButtonClick, [this](UIEvent&) { OnRunClicked(); });

    m_Backdrop->RegisterEventHandler(kEventKeyDown, [this](UIEvent& e)
    {
        if (!m_Visible)
            return;
        if (e.Key == Input::kKeyCode_Escape)
        {
            e.Handled = true;
            OnCancelClicked();
        }
    });

    AddChild(std::move(backdrop));
}

ThreeJsDemoModal::~ThreeJsDemoModal()
{
    if (m_Alive)
        *m_Alive = false;
    m_CancelRequested.store(true);
    m_ActiveProcess.Kill();
    JoinWorker();
}

void ThreeJsDemoModal::Show(const std::filesystem::path& contentRoot,
                            const std::filesystem::path& projectRoot,
                            RunCallback onRunDemo)
{
    if (!m_Backdrop)
        return;
    m_ContentRoot = contentRoot;
    m_ProjectRoot = projectRoot;
    m_OnRunDemo = std::move(onRunDemo);
    if (!m_CustomScript.empty() && !IsRegularFile(m_CustomScript))
        m_CustomScript.clear();
    if (!m_Installing)
    {
        m_LogLines.clear();
        if (m_Log)
            m_Log->SetText({});
        SetHidden(m_Log, true);
        SetStatus({}, false);
    }
    Recheck();
    m_Visible = true;
    AddClass("visible");
    if (m_ScrollView)
        m_ScrollView->SetScrollY(0.0f);

    UIElement* focusTarget = m_CancelBtn;
    if (m_Preflight.IsReady() && m_RunBtn)
        focusTarget = m_RunBtn;
    else if (m_InstallBtn && !m_InstallBtn->HasClass(kHiddenClass))
        focusTarget = m_InstallBtn;
    if (GetOwnerManager() && focusTarget)
    {
        focusTarget->PostSafeAction([focusTarget]()
        {
            if (UIManager* manager = focusTarget->GetOwnerManager())
                manager->FocusElement(focusTarget);
        });
    }
}

void ThreeJsDemoModal::Hide()
{
    m_Visible = false;
    RemoveClass("visible");
}

void ThreeJsDemoModal::Recheck()
{
    m_Preflight = InspectThreeJsDemoRequirements(m_ContentRoot, m_ProjectRoot, m_CustomScript);

    SetBadge(m_ScriptStatus, m_Preflight.HasDemoScript);
    if (m_ScriptDetail)
    {
        if (m_Preflight.HasDemoScript)
            m_ScriptDetail->SetText(m_Preflight.DemoScriptPath.string());
        else if (!m_Preflight.DemoScriptPath.empty())
            m_ScriptDetail->SetText("Not found at " + m_Preflight.DemoScriptPath.string() + ". Choose a .js or .mjs entry script.");
        else
            m_ScriptDetail->SetText("The built-in demo is missing. Choose a .js or .mjs entry script.");
    }

    SetBadge(m_ThreeStatus, m_Preflight.HasThree);
    if (m_ThreeDetail)
    {
        if (m_Preflight.HasThree)
            m_ThreeDetail->SetText(m_Preflight.ThreeRoot.string());
        else if (!m_Preflight.InstallWorkingDir.empty())
            m_ThreeDetail->SetText("Not installed. Install Three.js runs npm install in " + m_Preflight.InstallWorkingDir.string() + ".");
        else
            m_ThreeDetail->SetText("Not installed and no project folder is available for npm install.");
    }

    SetBadge(m_WebStatus, m_Preflight.HasWebLibrary);
    if (m_WebDetail)
    {
        if (m_Preflight.HasWebLibrary)
            m_WebDetail->SetText(m_Preflight.WebLibraryRoot.string());
        else if (m_Preflight.CanBuildWebLibrary)
            m_WebDetail->SetText("Compiled output dist/src/index.js is missing. Build Runtime compiles Apps/WebLibrary/ts.");
        else
            m_WebDetail->SetText("The web runtime is missing from the editor and project.");
    }

    UpdateButtons();
    if (!m_Installing && m_Preflight.IsReady())
        SetStatus("All requirements are ready. Click Run Demo to start the session.", false);
}

void ThreeJsDemoModal::UpdateButtons()
{
    const auto plan = BuildThreeJsInstallPlan(m_Preflight);
    const bool hasInstallPlan = !plan.empty();
    if (m_InstallBtn)
    {
        if (!m_Preflight.HasThree && !m_Preflight.HasWebLibrary && m_Preflight.CanBuildWebLibrary)
            m_InstallBtn->SetText("Install & Build");
        else if (!m_Preflight.HasThree)
            m_InstallBtn->SetText("Install Three.js");
        else if (!m_Preflight.HasWebLibrary && m_Preflight.CanBuildWebLibrary)
            m_InstallBtn->SetText("Build Runtime");
        SetHidden(m_InstallBtn, !hasInstallPlan);
        m_InstallBtn->SetEnabled(!m_Installing && hasInstallPlan);
    }
    if (m_ChooseScriptBtn)
        m_ChooseScriptBtn->SetEnabled(!m_Installing);
    if (m_RecheckBtn)
        m_RecheckBtn->SetEnabled(!m_Installing);
    if (m_RunBtn)
        m_RunBtn->SetEnabled(!m_Installing && m_Preflight.IsReady());
    if (m_CancelBtn)
        m_CancelBtn->SetText(m_Installing ? "Cancel Install" : "Cancel");
}

void ThreeJsDemoModal::OnChooseScript()
{
    if (m_Installing)
        return;
    const std::filesystem::path initial =
        !m_CustomScript.empty() ? m_CustomScript :
        (!m_Preflight.DemoScriptPath.empty() ? m_Preflight.DemoScriptPath : m_ProjectRoot);
    const std::filesystem::path chosen = Platform::SelectFile(initial, "JavaScript Module", "*.js;*.mjs");
    if (chosen.empty())
        return;
    m_CustomScript = chosen.lexically_normal();
    SetStatus({}, false);
    Recheck();
}

void ThreeJsDemoModal::OnInstallClicked()
{
    if (m_Installing)
        return;
    const std::vector<ThreeJsInstallStep> plan = BuildThreeJsInstallPlan(m_Preflight);
    if (plan.empty())
    {
        SetStatus("No installation step is available for the missing requirement.", true);
        return;
    }

    JoinWorker();
    m_Installing = true;
    m_CancelRequested.store(false);
    m_LogLines.clear();
    if (m_Log)
        m_Log->SetText({});
    SetHidden(m_Log, false);
    SetStatus(plan.front().Label + "...", false);
    UpdateButtons();

    const std::weak_ptr<bool> aliveWeak = m_Alive;
    const UI::UiPostHandle post = GetPostHandle();
    m_Worker = std::thread([this, plan, aliveWeak, post]()
    {
        bool ok = true;
        bool cancelled = false;
        std::string summary;

        for (const auto& step : plan)
        {
            if (m_CancelRequested.load())
            {
                ok = false;
                cancelled = true;
                summary = "Installation cancelled.";
                break;
            }
            post.Post([this, aliveWeak, label = step.Label]()
            {
                if (auto lock = aliveWeak.lock(); lock && *lock)
                {
                    SetStatus(label + "...", false);
                    AppendLogLine("> " + label);
                }
            });

            const ShellProcessResult res = m_ActiveProcess.Run(
                step.Command,
                step.WorkingDir,
                [this]() { return m_CancelRequested.load(); },
                [this, aliveWeak, post](const std::string& line)
                {
                    post.Post([this, aliveWeak, line]()
                    {
                        if (auto lock = aliveWeak.lock(); lock && *lock)
                            AppendLogLine(line);
                    });
                });

            if (res.cancelled || m_CancelRequested.load())
            {
                ok = false;
                cancelled = true;
                summary = "Installation cancelled.";
                break;
            }
            if (res.exitCode != 0)
            {
                ok = false;
                summary = step.Label + " failed (exit code " + std::to_string(res.exitCode) + "). Check the log above.";
                break;
            }
        }

        if (ok)
            summary = "Setup finished. Requirements rechecked.";

        post.Post([this, aliveWeak, ok, cancelled, summary]()
        {
            if (auto lock = aliveWeak.lock(); lock && *lock)
                FinishInstall(ok, cancelled, summary);
        });
    });
}

void ThreeJsDemoModal::FinishInstall(bool success, bool cancelled, const std::string& summary)
{
    JoinWorker();
    m_Installing = false;
    m_CancelRequested.store(false);
    Recheck();
    if (cancelled)
        SetStatus(summary, false);
    else if (!success)
        SetStatus(summary, true);
    else if (m_Preflight.IsReady())
        SetStatus("Setup complete. Click Run Demo to start the session.", false);
    else
        SetStatus("Setup finished, but some requirements are still missing.", true);
}

void ThreeJsDemoModal::OnCancelClicked()
{
    if (m_Installing)
    {
        m_CancelRequested.store(true);
        m_ActiveProcess.Kill();
        SetStatus("Cancelling installation...", false);
        return;
    }
    Hide();
}

void ThreeJsDemoModal::OnRunClicked()
{
    if (m_Installing)
        return;
    Recheck();
    if (!m_Preflight.IsReady())
    {
        SetStatus("Resolve the missing requirements before running the demo.", true);
        return;
    }
    if (!m_OnRunDemo)
    {
        Hide();
        return;
    }
    std::string error;
    if (!m_OnRunDemo(m_Preflight.DemoScriptPath, m_Preflight.ThreeRoot, m_Preflight.WebLibraryRoot, error))
    {
        SetStatus(error.empty() ? "Failed to start the Three.js demo." : error, true);
        return;
    }
    Hide();
}

void ThreeJsDemoModal::SetStatus(const std::string& text, bool error)
{
    if (!m_Status)
        return;
    m_Status->SetText(text);
    SetHidden(m_Status, text.empty());
    if (error)
        m_Status->AddClass(kStatusErrorClass);
    else
        m_Status->RemoveClass(kStatusErrorClass);
}

void ThreeJsDemoModal::AppendLogLine(const std::string& line)
{
    if (!m_Log)
        return;
    m_LogLines.push_back(line);
    if (m_LogLines.size() > kMaxLogLines)
        m_LogLines.erase(m_LogLines.begin());
    std::string joined;
    for (std::size_t i = 0; i < m_LogLines.size(); ++i)
    {
        if (i > 0)
            joined.push_back('\n');
        joined += m_LogLines[i];
    }
    m_Log->SetText(joined);
    SetHidden(m_Log, joined.empty());
}

void ThreeJsDemoModal::JoinWorker()
{
    if (m_Worker.joinable())
        m_Worker.join();
}

} // namespace GameEngine::ThreeJsRuntime
