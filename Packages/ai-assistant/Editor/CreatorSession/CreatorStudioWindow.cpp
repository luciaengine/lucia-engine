#include "UI/Controls/DraggableModal.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/StyleProperties.h"
#include "UI/UIEvents.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::CreatorSession
{
namespace
{
// Keep the original CSS anchors until the first drag. Each card owns its position independently.
class StudioWindow final : public DraggableModal
{
public:
    void OnPostLayout() override
    {
        if (!m_Handle.Get())
        {
            auto* handle = FindById(HashStringId(GetId() + "Grip"));
            if (!handle)
                return;
            m_Handle = UIElement::MakeWeakRef(handle);
            BindDragHandle(handle);
            if (GetParent())
                m_Area = UIElement::MakeWeakRef(GetParent()->FindById("StudioDragArea"_sid));
            handle->SetTooltip("Drag to move. Right-click to reset the position.");
            handle->RegisterEventHandler(kEventMouseDown, [this](UIEvent& e) {
                if (e.Button != 1)
                    return;
                CancelWindowDrag();
                m_Moved = false;
                Style().Reset(Style::Position)
                    .Reset(Style::PositionLeft).Reset(Style::PositionRight)
                    .Reset(Style::PositionTop).Reset(Style::PositionBottom);
                e.Stop();
            });
        }
        if (!GetParent() || HasClass("hidden") || GetLayoutWidth() <= 0 || GetLayoutHeight() <= 0)
        {
            CancelWindowDrag();
            return;
        }
        if (m_Moved)
            ApplyPosition();
    }

private:
    void GetWindowOrigin(float& x, float& y) const override
    {
        x = GetLayoutX() - GetParent()->GetLayoutX();
        y = GetLayoutY() - GetParent()->GetLayoutY();
    }

    void PlaceWindow(float x, float y) override
    {
        if (!GetParent())
            return;
        m_RequestedX = std::round(x);
        m_RequestedY = std::round(y);
        m_Moved = true;
        ApplyPosition();
    }

    // Keep the user's position across temporary resizes. The command bar has its own parent.
    void ApplyPosition()
    {
        const auto* area = m_Area.Get();
        if (!area)
            area = GetParent();
        const float left = area->GetLayoutX() - GetParent()->GetLayoutX();
        const float top = area->GetLayoutY() - GetParent()->GetLayoutY();
        const float right = left + area->GetLayoutWidth() - GetLayoutWidth();
        const float bottom = top + area->GetLayoutHeight() - GetLayoutHeight();
        const float x = std::clamp(m_RequestedX, left, std::max(left, right));
        const float y = std::clamp(m_RequestedY, top, std::max(top, bottom));
        float oldX, oldY;
        GetWindowOrigin(oldX, oldY);
        if (std::abs(oldX - x) <= 0.5f && std::abs(oldY - y) <= 0.5f)
            return;
        Style().Set(Style::Position, PositionType::Absolute)
            .Set(Style::PositionRight, StyleLength::Auto())
            .Set(Style::PositionBottom, StyleLength::Auto())
            .Set(Style::PositionLeft, StyleLength::Px(x))
            .Set(Style::PositionTop, StyleLength::Px(y));
    }

    UIElement::WeakRef<> m_Handle;
    UIElement::WeakRef<> m_Area;
    float m_RequestedX = 0;
    float m_RequestedY = 0;
    bool m_Moved = false;
};

const auto s_StudioWindow = UIRegistration::RegisterWithFactory<StudioWindow>(
    "StudioWindow", [] { return std::make_unique<StudioWindow>(); });
} // namespace
} // namespace GameEngine::CreatorSession
