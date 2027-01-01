#pragma once

#include "Collaboration/Session/SessionPointers.h"
#include "UI/UIElement.h"

namespace GameEngine::Editor
{
/// Owns the association with each label, never the viewport or its children.
class CursorLabels
{
public:
    enum class View { Scene, Game };
    void Update(UIElement* viewport, std::span<const CollaborationCursor> cursors, View view);

private:
    struct Marker
    {
        std::string Id;
        UIElement::WeakRef<> Widget;
        Mathematics::Vector2 PixelPosition{-1.0f, -1.0f};
    };
    std::vector<Marker> m_Markers;
};
} // namespace GameEngine::Editor
