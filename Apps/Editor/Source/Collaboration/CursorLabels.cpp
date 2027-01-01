#include "Collaboration/CursorLabels.h"

#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Label.h"
#include "UI/StyleProperties.h"
#include "UI/StyleUtil.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Editor
{
void CursorLabels::Update(UIElement* viewport, std::span<const CollaborationCursor> cursors, View view)
{
    std::erase_if(m_Markers, [&](const Marker& marker) {
        auto* widget = marker.Widget.Get();
        if (!widget)
            return true;
        auto* parent = widget->GetParent();
        if (viewport && parent == viewport && std::ranges::find(cursors, marker.Id, &CollaborationCursor::Id) != cursors.end())
            return false;
        if (parent)
            parent->RemoveChild(widget);
        return true;
    });
    if (!viewport)
        return;

    for (const auto& cursor : cursors)
    {
        auto marker = std::ranges::find(m_Markers, cursor.Id, &Marker::Id);
        if (marker == m_Markers.end())
        {
            auto* widget = ControlLayoutLoader::Mount(*viewport, view == View::Scene ?
                "UI/controls/SceneViewport/CollaborationCursor.uxml" : "UI/controls/SessionSharing/GameCursor.uxml");
            if (!widget)
                continue;
            auto* label = view == View::Scene ? dynamic_cast<Label*>(widget) :
                widget->FindById<Label>("GameCursorName"_sid).Get();
            if (!label)
            {
                viewport->RemoveChild(widget);
                continue;
            }
            label->SetText(cursor.Name);
            m_Markers.push_back({cursor.Id, UIElement::MakeWeakRef(widget)});
            marker = std::prev(m_Markers.end());
        }

        const Mathematics::Vector2 position{
            std::round(cursor.Position.x * viewport->GetLayoutWidth()),
            std::round(cursor.Position.y * viewport->GetLayoutHeight())};
        auto* widget = marker->Widget.Get();
        if (view == View::Game)
        {
            UIUtil::SetClassPresent(*widget, "game-cursor-wide", viewport->GetLayoutWidth() >= 1940.0f);
            UIUtil::SetClassPresent(*widget, "game-cursor-large", viewport->GetLayoutWidth() >= 1350.0f);
        }
        if (marker->PixelPosition.x == position.x && marker->PixelPosition.y == position.y)
            continue;
        marker->PixelPosition = position;
        widget->Style()
            .Set(Style::PositionLeft, StyleLength::Px(position.x))
            .Set(Style::PositionTop, StyleLength::Px(position.y));
        if (view == View::Game)
        {
            UIUtil::SetClassPresent(*widget, "game-cursor-left", cursor.Position.x > .76f);
            UIUtil::SetClassPresent(*widget, "game-cursor-above", cursor.Position.y > .83f);
        }
    }
}
} // namespace GameEngine::Editor
