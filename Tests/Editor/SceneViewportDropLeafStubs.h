#pragma once

#include <functional>
#include <string>
#include <vector>

namespace GameEngine
{
class DownloadPillOverlay;
class SceneViewController;
} // namespace GameEngine

namespace GameEngine::Editor::TestStubs
{

/// One call of SceneViewController::MakePointerRay in SceneViewportTests: the controller and its view arguments.
struct PointerRayCall
{
    const SceneViewController* Controller = nullptr;
    float X = 0.0f;
    float Y = 0.0f;
    float Width = 0.0f;
    float Height = 0.0f;
};

/// The MakePointerRay calls since the last clear. A test that reads them clears them first.
std::vector<PointerRayCall>& PointerRayCalls();
/// The pill overlays whose HideDragPill ran since the last clear. A test that reads them clears them first.
std::vector<const DownloadPillOverlay*>& HiddenPillOverlays();

/// One call of DownloadPillOverlay::ShowDragPill in SceneViewportTests: the overlay and the point in its host's pixels.
struct DragPillCall
{
    const DownloadPillOverlay* Overlay = nullptr;
    float X = 0.0f;
    float Y = 0.0f;
};

/// The ShowDragPill calls since the last clear. A test that reads them clears them first.
std::vector<DragPillCall>& DragPillCalls();

/// What ResolveSceneViewDropPoint reports for OnPendingMesh. A test that sets it puts it back to false.
bool& DropPointIsOnPendingMesh();
/// The texts of the ShowSceneViewNotice calls since the last clear. A test that reads them clears them first.
std::vector<std::string>& SceneViewNotices();

/// One call of RunWhenReady in SceneViewportTests: its check and its label. The continuation does not run.
struct ReadyWait
{
    std::function<bool()> IsReady;
    std::string Label;
};

/// The RunWhenReady calls since the last clear. A test that reads them clears them first.
std::vector<ReadyWait>& ReadyWaits();

} // namespace GameEngine::Editor::TestStubs
