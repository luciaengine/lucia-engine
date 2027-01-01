#include "UI/Controls/Button.h"
#include "UI/Registration/ElementRegistration.h"
#include "UI/StyleUtil.h"

#include <cmath>

namespace GameEngine::CreatorSession
{
namespace
{
class CreatorTabs final : public UIElement
{
public:
    void OnPostLayout() override
    {
        bool textOnly = false;
        for (const auto& item : GetChildren())
        {
            auto* button = dynamic_cast<Button*>(item.get());
            if (!button || button->GetLayoutWidth() <= 0)
                continue;
            const float available = button->GetLayoutWidth();
            const float glyph = GlyphWidth(*button);
            const float label = std::ceil(button->WidthForText(button->GetText()));
            const bool iconOnly = label > available;
            UIUtil::SetClassPresent(*button, "creator-icon-only", iconOnly);
            if (!iconOnly && label + glyph > available)
                textOnly = true;
        }
        // Keep the text labels aligned when one tab runs out of space.
        for (const auto& item : GetChildren())
            UIUtil::SetClassPresent(*item, "creator-text-only", textOnly && !item->HasClass("creator-icon-only"));
    }

private:
    // Read the styled size even when the previous layout hid the glyph. Using
    // its laid-out width there would toggle the icons every frame.
    static float GlyphWidth(const Button& button)
    {
        for (const auto& child : button.GetChildren())
        {
            if (child->HasClass("button-glyph"))
            {
                const auto& layout = child->GetResolvedStyle().Layout;
                return layout.Width.Value + layout.Margin.Right;
            }
        }
        return 0;
    }
};

const auto s_CreatorTabs = UIRegistration::RegisterWithFactory<CreatorTabs>(
    "CreatorTabs", [] { return std::make_unique<CreatorTabs>(); });
} // namespace
} // namespace GameEngine::CreatorSession
