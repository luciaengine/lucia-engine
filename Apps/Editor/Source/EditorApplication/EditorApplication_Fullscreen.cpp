#include "EditorApplication/EditorApplication.h"
#include "Docking/FloatingWindowFullscreen.h"
#include "EditorPanelIds.h"
#include "UI/Layout/Docking.h"
#include "UI/Controls/DockspaceElement.h"
#include "UI/UIManager.h"
#include "PlayMode/PlayModeManager.h"
#include "Platform/Window.h"

namespace GameEngine
{

namespace
{

// A null window moves only the UI focus and leaves the operating-system focus where it is.
void ScheduleGameViewViewportFocus(UIManager* ui, Platform::Window* window, int remainingAttempts)
{
    if (!ui || remainingAttempts <= 0)
        return;

    if (window)
        window->Focus();

    if (UIElement* rootEl = ui->GetRootElement())
    {
        if (rootEl->FindById(HashStringId(EditorPanelIds::GameViewViewport)))
            ui->SetFocusById(EditorPanelIds::GameViewViewport);

        rootEl->PostAction([ui, window, remainingAttempts]()
        {
            ScheduleGameViewViewportFocus(ui, window, remainingAttempts - 1);
        });
    }
}

} // namespace

bool EditorApplication::CanEnterPlayFullscreen() const
{
    return m_PlayFullscreenOnEnter && !m_PlayFullscreenActive && !m_Windows.empty();
}

void EditorApplication::EnterPlayFullscreen()
{
    if (m_Windows.empty())
        return;
    auto* main = m_Windows[0].get();
    if (!main || !main->window)
        return;

    if (m_Docking && m_Docking->GetRoot() && !m_PlayPrevDockLayout)
        m_PlayPrevDockLayout = CloneCurrentDockLayout();
    if (m_Docking)
    {
        auto root = DockNode::MakeLeaf();
        root->AddTab(EditorPanelIds::GameView);
        m_Docking->SetRoot(std::move(root));
        (void)m_Docking->ActivateTab(EditorPanelIds::GameView);
        if (main->ui)
        {
            if (UIElement* rootEl = main->ui->GetRootElement())
            {
                if (auto* ds = dynamic_cast<DockspaceElement*>(rootEl->FindById("dock"_sid)))
                    ds->RequestRebuildFromModel();
                rootEl->AddClass("play-fullscreen-gameview");
            }
        }
    }
    main->window->SetFullscreen(true);
    Platform::Window* focusWindow = MayAskForForeground() ? main->window.get() : nullptr;
    if (focusWindow)
        focusWindow->Focus();
    if (main->ui)
        ScheduleGameViewViewportFocus(main->ui.get(), focusWindow, 8);
    m_PlayFullscreenActive = true;
    m_PlayFullscreenFocusFrames = 12;
}

void EditorApplication::ExitPlayFullscreen()
{
    if (!m_PlayFullscreenActive || m_Windows.empty())
        return;
    auto* main = m_Windows[0].get();
    if (!main || !main->window)
        return;

    main->window->SetFullscreen(false);
    if (m_Docking && m_PlayPrevDockLayout)
    {
        SetDockLayoutFromClone(m_PlayPrevDockLayout.get());
        if (main->ui)
        {
            if (UIElement* rootEl = main->ui->GetRootElement())
            {
                if (auto* ds = dynamic_cast<DockspaceElement*>(rootEl->FindById("dock"_sid)))
                    ds->RequestRebuildFromModel();
                rootEl->RemoveClass("play-fullscreen-gameview");
            }
        }
        m_PlayPrevDockLayout.reset();
    }
    m_PlayFullscreenActive = false;
    m_PlayFullscreenFocusFrames = 0;
}

void EditorApplication::RequestEnterPlayFullscreenAndPlay()
{
    if (!m_PlayMode || m_PlayMode->GetState() != Editor::PlayModeState::Edit || !CanEnterPlayFullscreen())
        return;
    // Held here rather than in EnterPlayMode, so the editor does not go fullscreen around a build.
    if (m_PlayMode->GetEntryGate().Hold([this]() { RequestEnterPlayFullscreenAndPlay(); }))
        return;
    m_DeferredPreUiActions.EnqueueUnique("editor.enter-play-fullscreen", [this]() {
        if (m_PlayMode->GetState() != Editor::PlayModeState::Edit || m_Windows.empty())
            return;
        EnterPlayFullscreen();
        m_PlayMode->EnterPlayMode();
    });
}

void EditorApplication::DeferToggleWindowFullscreen(Platform::Window* targetWindow)
{
    if (m_Windows.empty())
        return;

    m_DeferredPreUiActions.EnqueueUnique("editor.toggle-window-fullscreen", [this, targetWindow]() {
        if (m_Windows.empty())
            return;

        std::vector<Editor::FullscreenWindowCandidate> candidates;
        candidates.reserve(m_Windows.size());
        for (const auto& ctx : m_Windows)
        {
            if (!ctx || !ctx->window)
                continue;
            candidates.push_back({
                reinterpret_cast<uintptr_t>(ctx->window.get()),
                ctx->window->IsFocused(),
                !ctx->floatingPanelId.empty()
            });
        }

        const uintptr_t resolved = Editor::ResolveFullscreenToggleTarget(
            candidates, reinterpret_cast<uintptr_t>(targetWindow));
        if (resolved == 0)
            return;

        EditorWindowContext* chosenCtx = nullptr;
        for (const auto& ctx : m_Windows)
        {
            if (ctx && reinterpret_cast<uintptr_t>(ctx->window.get()) == resolved)
            {
                chosenCtx = ctx.get();
                break;
            }
        }
        if (!chosenCtx || !chosenCtx->window)
            return;

        Platform::Window* win = chosenCtx->window.get();
        const bool enteringFullscreen = !win->IsFullscreen();
        if (enteringFullscreen)
        {
            if (!chosenCtx->floatingPanelId.empty() &&
                Editor::PrepareEnterWindowFullscreen(win->IsAlwaysOnTop(), chosenCtx->fullscreenState))
            {
                win->SetAlwaysOnTop(false);
            }
            win->SetFullscreen(true);
        }
        else
        {
            win->SetFullscreen(false);
            if (!chosenCtx->floatingPanelId.empty())
            {
                if (const auto restorePin =
                        Editor::ResolveExitWindowFullscreenAlwaysOnTop(chosenCtx->fullscreenState))
                {
                    win->SetAlwaysOnTop(*restorePin);
                }
            }
        }
    });
}

void EditorApplication::BindFloatingWindowFullscreenHandler(EditorWindowContext* ctx)
{
    if (!ctx || !ctx->window)
        return;

    Platform::Window* rawWin = ctx->window.get();
    rawWin->SetFullscreenChangedHandler([this, rawWin](bool isFullscreen) {
        if (isFullscreen)
            return;
        m_DeferredPreUiActions.EnqueueUnique("editor.restore-floating-fullscreen-pin", [this, rawWin]() {
            for (const auto& candidate : m_Windows)
            {
                if (!candidate || candidate->window.get() != rawWin)
                    continue;
                if (const auto restorePin =
                        Editor::ResolveExitWindowFullscreenAlwaysOnTop(candidate->fullscreenState))
                {
                    rawWin->SetAlwaysOnTop(*restorePin);
                }
                break;
            }
        });
    });
}

void EditorApplication::TickPlayFullscreenFocus()
{
    if (m_PlayFullscreenFocusFrames <= 0 || !m_PlayFullscreenActive || m_Windows.empty())
        return;
    if (auto* main = m_Windows[0].get(); main && main->window && main->ui)
    {
        if (MayAskForForeground())
            main->window->Focus();
        main->ui->SetFocusById(EditorPanelIds::GameViewViewport);
    }
    --m_PlayFullscreenFocusFrames;
}

void EditorApplication::BindPlayFullscreenChangedHandler(Platform::Window& window)
{
    // Browser Esc exits fullscreen without consulting the engine, so play-fullscreen
    // chrome unwinds on that transition, not only on the editor's own toggle.
    // Deferred: the callback arrives from the DOM event loop, potentially mid-frame.
    window.SetFullscreenChangedHandler([this](bool isFullscreen)
    {
        if (isFullscreen || !m_PlayFullscreenActive)
            return;
        m_DeferredPreUiActions.EnqueueUnique("editor.exit-play-fullscreen", [this]() {
            if (m_PlayFullscreenActive)
                ExitPlayFullscreen();
        });
    });
}

} // namespace GameEngine
