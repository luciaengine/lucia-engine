#pragma once

namespace GameEngine
{
class UIElement;

namespace Editor::SceneTools
{
// Optional companion to ISceneTool. The view owns the controls and removes them on deactivation.
class ISceneToolToolbar
{
public:
    virtual ~ISceneToolToolbar() = default;
    virtual void UpdateToolbar(UIElement& toolbar) = 0;
};
}
}
