#pragma once

#include <string_view>

namespace GameEngine
{
class UIElement;

namespace Editor
{
/// Optional interface for dock panels that contribute tools while their tab is active.
/// Return detached elements owned by the panel. A null element leaves that slot empty.
/// A window has one workspace at a time. Higher priority wins, then the first panel ID.
class ISceneViewTools
{
public:
    virtual ~ISceneViewTools() = default;
    virtual int SceneToolPriority() const { return 0; }
    virtual std::string_view SceneWorkspaceName() const { return {}; }
    virtual UIElement* SceneBottomToolbar() = 0;
    /// A SceneViewHoverPill named SceneExtensionPill shows its text at the bottom center of its parent.
    virtual UIElement* SceneViewportOverlay() { return nullptr; }
    virtual void UpdateSceneTools(float /*deltaSeconds*/) {}
};
}
}
