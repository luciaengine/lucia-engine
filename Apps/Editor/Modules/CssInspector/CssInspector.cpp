#include "CssInspector/CssInspector.h"

#include "Mathematics/Vector2.h"
#include "UI/UIManager.h"
#include "UI/UIElement.h"
#include "UI/Controls/Label.h"
#include "UI/ResolvedStyle.h"
#include "UI/StyleDeclaration.h"
#include "UI/UIStyle.h"
#include "UI/StyleProperties.h"
#include "Types/ColorUtils.h"
#include "Types/FormatNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine
{

namespace
{
    constexpr const char* kStyleAssetPath = "UI/controls/CssInspector/CssInspector.css";

    // Which of the two text colors of CssInspector.css a segment takes.
    enum class SegmentRole : uint8_t
    {
        Label, // property names, punctuation, headings
        Value, // selectors and property values
    };
    struct Segment { std::string text; SegmentRole role; };


    // The length with its CSS unit, to two decimals: 233.33vh, 0.5vmin.
    static std::string FormatLength(const StyleLength& length) {
        const std::string number = FormatFixed(length.Value, 2);
        switch (length.Unit)
        {
            case StyleLength::UnitType::Auto:    return "auto";
            case StyleLength::UnitType::Px:      return number + "px";
            case StyleLength::UnitType::Percent: return number + "%";
            case StyleLength::UnitType::Vw:      return number + "vw";
            case StyleLength::UnitType::Vh:      return number + "vh";
            case StyleLength::UnitType::Vmin:    return number + "vmin";
            case StyleLength::UnitType::Vmax:    return number + "vmax";
        }
        return number;
    }

    // Parse color code from tooltip text; returns 0xAARRGGBB for swatch background, or nullopt if not a color.
    static std::optional<uint32_t> parseColorFromText(std::string_view s)
    {
        // Six digits read as an opaque color, eight as alpha first; the callers below check the length first.
        auto readHex = [](std::string_view text, size_t start, size_t digits) -> std::optional<uint32_t> {
            const ColorUtils::HexColorForm form = digits == 6 ? ColorUtils::HexColorForm::Rgb : ColorUtils::HexColorForm::Argb;
            return ColorUtils::ParseHexColor(text.substr(start, digits), form);
        };
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
        if (s.size() >= 1 && s[0] == '#')
        {
            if (s.size() >= 9) { auto v = readHex(s, 1, 8); if (v) return *v; }
            if (s.size() >= 7) { auto v = readHex(s, 1, 6); if (v) return *v; }
            return std::nullopt;
        }
        if (s.size() >= 6)
        {
            auto v = readHex(s, 0, 6);
            if (v) return *v;
        }
        return std::nullopt;
    }

    static void appendSegment(std::vector<Segment>& segs, const std::string& text, SegmentRole role)
    {
        if (!text.empty()) segs.push_back(Segment{text, role});
    }

    static UIElement* FindElementByInstanceId(UIElement* node, uint64_t id)
    {
        if (!node || id == 0) return nullptr;
        if (node->GetInstanceId() == id) return node;
        for (const auto& child : node->GetChildren())
        {
            if (UIElement* found = FindElementByInstanceId(child.get(), id))
                return found;
        }
        return nullptr;
    }

    static size_t CountElementsInTree(const UIElement* node)
    {
        if (!node) return 0;
        size_t count = 1;
        for (const auto& child : node->GetChildren())
            count += CountElementsInTree(child.get());
        return count;
    }

    static const char* StylePropertyIdName(StylePropertyId id)
    {
        switch (id)
        {
        case StylePropertyId::Display: return "display";
        case StylePropertyId::FlexDir: return "flex-direction";
        case StylePropertyId::Position: return "position";
        case StylePropertyId::PositionLeft: return "left";
        case StylePropertyId::PositionTop: return "top";
        case StylePropertyId::PositionRight: return "right";
        case StylePropertyId::PositionBottom: return "bottom";
        case StylePropertyId::ZIndex: return "z-index";
        case StylePropertyId::Width: return "width";
        case StylePropertyId::Height: return "height";
        case StylePropertyId::MinWidth: return "min-width";
        case StylePropertyId::MinHeight: return "min-height";
        case StylePropertyId::MaxWidth: return "max-width";
        case StylePropertyId::MaxHeight: return "max-height";
        case StylePropertyId::FlexGrow: return "flex-grow";
        case StylePropertyId::FlexShrink: return "flex-shrink";
        case StylePropertyId::Gap: return "gap";
        case StylePropertyId::Opacity: return "opacity";
        case StylePropertyId::Transform: return "transform";
        case StylePropertyId::TransformOrigin: return "transform-origin";
        case StylePropertyId::Visibility: return "visibility";
        case StylePropertyId::Color: return "color";
        case StylePropertyId::BackgroundColor: return "background-color";
        case StylePropertyId::FontSize: return "font-size";
        case StylePropertyId::FontWeight: return "font-weight";
        case StylePropertyId::FontFamily: return "font-family";
        case StylePropertyId::Overflow: return "overflow";
        case StylePropertyId::TextOverflow: return "text-overflow";
        case StylePropertyId::Glow: return "glow";
        case StylePropertyId::BackdropFilter: return "backdrop-filter";
        case StylePropertyId::PaddingTop: return "padding-top";
        case StylePropertyId::PaddingRight: return "padding-right";
        case StylePropertyId::PaddingBottom: return "padding-bottom";
        case StylePropertyId::PaddingLeft: return "padding-left";
        case StylePropertyId::MarginTop: return "margin-top";
        case StylePropertyId::MarginRight: return "margin-right";
        case StylePropertyId::MarginBottom: return "margin-bottom";
        case StylePropertyId::MarginLeft: return "margin-left";
        default: return nullptr;
        }
    }

    static void appendStyleDeclarationLinesToSegments(std::vector<Segment>& segs, const StyleDeclaration& ovr)
    {
        ovr.ForEachProp([&](StylePropertyId id, const StyleDeclarationEntry& entry)
        {
            const char* name = StylePropertyIdName(id);
            if (!name) return;
            std::string label = std::string("  ") + name + ": ";
            std::string value;
            if (entry.Keyword != StyleKeyword::None)
            {
                value = (entry.Keyword == StyleKeyword::Inherit) ? "inherit" :
                        (entry.Keyword == StyleKeyword::Initial) ? "initial" : "unset";
            }
            else if (auto* f = std::get_if<float>(&entry.Value))
                value = std::to_string(*f);
            else if (auto* i = std::get_if<int>(&entry.Value))
                value = std::to_string(*i);
            else if (auto* u = std::get_if<uint32_t>(&entry.Value))
                value = ColorUtils::FormatHexColor(*u, ColorUtils::HexColorForm::Argb);
            else if (auto* b = std::get_if<bool>(&entry.Value))
                value = *b ? "true" : "false";
            else if (auto* len = std::get_if<StyleLength>(&entry.Value))
                value = FormatLength(*len);
            else
                value = "(...)";

            appendSegment(segs, label, SegmentRole::Label);
            appendSegment(segs, value + ";\n", SegmentRole::Value);
        });
    }

    static void formatCssSummarySegments(const UIManager* ui, const UIElement* el, std::vector<Segment>& segs)
    {
        if (!ui || !el) return;
        appendSegment(segs, ui->GetElementSelector(el), SegmentRole::Value);
        const ResolvedStyle* rs = ui->TryGetResolvedStyleFor(el);
        if (rs)
        {
            const auto& lo = rs->Layout;
            const auto& vs = rs->Visual;
            auto px = [](float v) { return std::to_string(static_cast<int>(v)); };
            auto prop = [&segs](const char* label, const std::string& value) {
                appendSegment(segs, std::string(label), SegmentRole::Label);
                appendSegment(segs, value + ";\n", SegmentRole::Value);
            };
            appendSegment(segs, " {\n", SegmentRole::Label);
            prop("  display: ", std::string(lo.DisplayMode == DisplayMode::Flex ? "flex" : lo.DisplayMode == DisplayMode::Block ? "block" : lo.DisplayMode == DisplayMode::Inline ? "inline" : "none"));
            prop("  position: ", std::string(lo.PositionType == PositionType::Absolute ? "absolute" : "relative"));
            if (!lo.Width.IsAuto()) prop("  width: ", FormatLength(lo.Width));
            if (!lo.Height.IsAuto()) prop("  height: ", FormatLength(lo.Height));
            prop("  layout: ", px(el->GetLayoutX()) + ", " + px(el->GetLayoutY()) + "  " +
                               px(el->GetLayoutWidth()) + "x" + px(el->GetLayoutHeight()));
            if (lo.Padding.Top != 0.f || lo.Padding.Right != 0.f || lo.Padding.Bottom != 0.f || lo.Padding.Left != 0.f)
                prop("  padding: ", px(lo.Padding.Top) + " " + px(lo.Padding.Right) + " " + px(lo.Padding.Bottom) + " " + px(lo.Padding.Left));
            if (lo.Margin.Top != 0.f || lo.Margin.Right != 0.f || lo.Margin.Bottom != 0.f || lo.Margin.Left != 0.f)
                prop("  margin: ", px(lo.Margin.Top) + " " + px(lo.Margin.Right) + " " + px(lo.Margin.Bottom) + " " + px(lo.Margin.Left));
            if (lo.Direction == Direction::RTL)
                prop("  direction: ", "rtl");
            // The color label holds the '#', so its value segment starts at the first digit.
            if (vs.HasColor) { appendSegment(segs, "  color: #", SegmentRole::Label); appendSegment(segs, ColorUtils::FormatHexColor(vs.Color, ColorUtils::HexColorForm::Rgb).substr(1) + ";\n", SegmentRole::Value); }
            if ((vs.BackgroundColor & 0xFF000000u) != 0) { appendSegment(segs, "  background: ", SegmentRole::Label); appendSegment(segs, ColorUtils::FormatHexColor(vs.BackgroundColor, ColorUtils::HexColorForm::Argb) + ";\n", SegmentRole::Value); }
            if (vs.Opacity < 0.999f) prop("  opacity: ", FormatFixed(vs.Opacity, 2));
            const auto& br = vs.BorderRadius;
            if (br.TopLeft.X > 0.f || br.TopRight.X > 0.f || br.BottomRight.X > 0.f || br.BottomLeft.X > 0.f)
            {
                prop("  border-radius: ", px(br.TopLeft.X) + " " + px(br.TopRight.X) + " " +
                                          px(br.BottomRight.X) + " " + px(br.BottomLeft.X) + "px");
            }
            if (vs.BackdropBlurRadius > 0.f || vs.BackdropSaturateMilli != 1000u)
            {
                std::vector<std::string> bfParts;
                if (vs.BackdropBlurRadius > 0.f)
                    bfParts.push_back("blur(" + FormatFixed(vs.BackdropBlurRadius, 1) + "px)");
                if (vs.BackdropSaturateMilli != 1000u)
                {
                    const int pct = static_cast<int>(std::lround(vs.GetBackdropSaturate() * 100.0f));
                    bfParts.push_back("saturate(" + std::to_string(pct) + "%)");
                }
                prop("  backdrop-filter: ", Join(bfParts, " "));
            }
            if (!rs->Transitions.IsEmpty())
            {
                std::vector<std::string> parts;
                rs->Transitions.ForEach([&](const TransitionEntry& te) {
                    const char* pname = (te.Property == StylePropertyId::Unknown) ? "all" : StylePropertyIdName(te.Property);
                    std::string item = pname ? pname : "prop";
                    if (te.Easing == Math::EasingFunction::Spring)
                    {
                        const Math::SpringParams sp = te.GetSpring();
                        item += " spring(" + px(sp.Stiffness) + ", " + px(sp.Damping) + ")";
                    }
                    else
                    {
                        item += " " + FormatFixed(te.DurationSec, 2) + "s";
                    }
                    parts.push_back(std::move(item));
                });
                if (!parts.empty())
                    prop("  transition: ", Join(parts, ", "));
            }
            if (vs.HasFontSize) prop("  font-size: ", px(vs.FontSize) + "px");
            if (vs.HasFontFamily && vs.FontFamily && !vs.FontFamily->empty())
            {
                std::vector<std::string> families;
                families.reserve(vs.FontFamily->size());
                for (const std::string& s : *vs.FontFamily)
                {
                    if (s.find(' ') != std::string::npos || s.find(',') != std::string::npos)
                        families.push_back("\"" + s + "\"");
                    else
                        families.push_back(s);
                }
                prop("  font-family: ", Join(families, ", "));
            }
            if (vs.HasFontWeight && vs.FontWeight != 400) prop("  font-weight: ", std::to_string(vs.FontWeight));
            if (vs.HasFontStyle && vs.FontStyle != FontStyle::Normal)
                prop("  font-style: ", std::string(vs.FontStyle == FontStyle::Italic ? "italic" : vs.FontStyle == FontStyle::Oblique ? "oblique" : "normal"));
            if (lo.FlexGrow != 0.f) prop("  flex-grow: ", std::to_string(lo.FlexGrow));
            if (lo.Gap != 0.f) prop("  gap: ", px(lo.Gap) + (lo.GapIsPercent ? "%" : "px"));
            appendSegment(segs, "}", SegmentRole::Label);
        }
        else
            appendSegment(segs, " { (no resolved style) }", SegmentRole::Label);

        const auto& inlineOvr = el->InlineStyle();
        if (!inlineOvr.IsEmpty())
        {
            appendSegment(segs, "\n/* inline style */\n", SegmentRole::Label);
            appendStyleDeclarationLinesToSegments(segs, inlineOvr);
        }
    }

    static std::string formatCssSummary(const UIManager* ui, const UIElement* el)
    {
        std::vector<Segment> segs;
        formatCssSummarySegments(ui, el, segs);
        std::string out;
        for (const auto& s : segs) out += s.text;
        return out;
    }

    // Full selector path from root down to el (for display and copy).
    static std::string buildPathString(const UIManager* ui, const UIElement* el)
    {
        if (!ui || !el) return std::string();
        std::vector<UIElement*> stack;
        for (UIElement* e = const_cast<UIElement*>(el); e; e = e->GetParent())
            stack.push_back(e);
        std::string path;
        for (int i = static_cast<int>(stack.size()) - 1; i >= 0; --i)
        {
            if (i < static_cast<int>(stack.size()) - 1) path += " > ";
            path += ui->GetElementSelector(stack[static_cast<size_t>(i)]);
        }
        return path;
    }
}

UIElement* CssInspector::GetDisplayedElement(UIManager* ui) const
{
    if (!ui) return nullptr;
    UIElement* root = ui->GetRootElement();
    if (m_Pinned && root)
    {
        if (UIElement* pinned = FindElementByInstanceId(root, m_PinnedInstanceId))
            return pinned;
    }
    UIElement* hovered = ui->GetHoveredElement();
    if (!hovered) return nullptr;
    std::vector<UIElement*> layers;
    for (UIElement* e = hovered; e; e = e->GetParent())
        layers.push_back(e);
    int idx = m_DisplayLayerIndex;
    if (idx >= static_cast<int>(layers.size())) idx = layers.size() > 0 ? static_cast<int>(layers.size()) - 1 : 0;
    if (idx < 0) idx = 0;
    return layers[static_cast<size_t>(idx)];
}

void CssInspector::TogglePin(UIManager* ui)
{
    if (m_Pinned)
    {
        Unpin();
        return;
    }
    if (!ui)
        return;
    if (UIElement* displayed = GetDisplayedElement(ui))
    {
        m_Pinned = true;
        m_PinnedInstanceId = displayed->GetInstanceId();
    }
}

void CssInspector::Unpin()
{
    m_Pinned = false;
    m_PinnedInstanceId = 0;
}

std::string CssInspector::GetSummaryForElement(const UIManager* ui, const UIElement* el) const
{
    return formatCssSummary(ui, el);
}

std::string CssInspector::GetSummaryIncludingPathForElement(const UIManager* ui, const UIElement* el) const
{
    std::string path = buildPathString(ui, el);
    std::string summary = formatCssSummary(ui, el);
    if (path.empty()) return summary;
    return "path: " + path + "\n\n" + summary;
}

void CssInspector::OnScrollWheel(float deltaY)
{
    if (deltaY > 0.f)
        m_DisplayLayerIndex++;
    else if (deltaY < 0.f)
        m_DisplayLayerIndex--;
    if (m_DisplayLayerIndex < 0)
        m_DisplayLayerIndex = 0;
    // upper bound clamped in Update() when we have layer count
}

void CssInspector::SetEnabled(bool on)
{
    if (m_Enabled == on)
        return;
    m_Enabled = on;
    if (on)
        return;

    m_Pinned = false;
    m_PinnedInstanceId = 0;

    for (const UIManagerRef& reference : m_ActiveManagers)
    {
        UIManager* manager = reference.Get();
        UIElement* root = manager ? manager->GetRootElement() : nullptr;
        if (!root)
            continue;
        if (UIElement* overlay = root->FindById("css-inspector-overlay"_sid))
            overlay->Style().Set(Style::Display, DisplayMode::None);
        if (UIElement* highlight = root->FindById("css-inspector-highlight"_sid))
            highlight->Style().Set(Style::Display, DisplayMode::None);
    }
    m_ActiveManagers.clear();
}

void CssInspector::Update(UIManager* ui, int windowWidth, int windowHeight)
{
    if (!m_Enabled || !ui)
        return;
    UIElement* root = ui->GetRootElement();
    if (!root)
        return;

    const auto existing = std::find_if(m_ActiveManagers.begin(), m_ActiveManagers.end(),
                                      [ui](const UIManagerRef& reference) { return reference.Get() == ui; });
    if (existing == m_ActiveManagers.end())
    {
        std::erase_if(m_ActiveManagers, [](const UIManagerRef& reference) { return !reference.Get(); });
        m_ActiveManagers.emplace_back(ui);
    }

    UIElement* overlay = root->FindById("css-inspector-overlay"_sid);
    UIElement* highlight = root->FindById("css-inspector-highlight"_sid);

    UIElement* anchor = nullptr;
    if (m_Pinned)
    {
        anchor = FindElementByInstanceId(root, m_PinnedInstanceId);
        if (!anchor)
        {
            m_Pinned = false;
            m_PinnedInstanceId = 0;
        }
    }
    if (!anchor)
        anchor = ui->GetHoveredElement();
    if (!anchor)
    {
        if (overlay)
            overlay->Style().Set(Style::Display, DisplayMode::None);
        if (highlight)
            highlight->Style().Set(Style::Display, DisplayMode::None);
        return;
    }

    // Build layer stack: anchor (hovered or pinned) then parent, grandparent, ... up to root
    std::vector<UIElement*> layers;
    for (UIElement* e = anchor; e; e = e->GetParent())
        layers.push_back(e);

    // Reset display layer when hovered element changes (unless pinned); clamp to valid range
    if (!m_Pinned)
    {
        const uint64_t anchorId = anchor->GetInstanceId();
        if (anchorId != m_LastHoveredInstanceId)
        {
            m_LastHoveredInstanceId = anchorId;
            m_DisplayLayerIndex = 0;
        }
    }
    const int numLayers = static_cast<int>(layers.size());
    if (m_DisplayLayerIndex >= numLayers)
        m_DisplayLayerIndex = numLayers > 0 ? numLayers - 1 : 0;
    if (m_DisplayLayerIndex < 0)
        m_DisplayLayerIndex = 0;

    UIElement* displayedEl = layers[static_cast<size_t>(m_DisplayLayerIndex)];

    // Yellow border around displayed layer. Layout rects are already in root (absolute) space.
    // Layout is content box: expand by padding and border so the highlight matches the drawn edge.
    float hx = displayedEl->GetLayoutX();
    float hy = displayedEl->GetLayoutY();
    float hw = displayedEl->GetLayoutWidth();
    float hh = displayedEl->GetLayoutHeight();
    const ResolvedStyle* hoverStyle = ui->TryGetResolvedStyleFor(displayedEl);
    if (hoverStyle)
    {
        const auto& pad = hoverStyle->Layout.Padding;
        const auto& bw = hoverStyle->Layout.BorderWidth;
        hx -= pad.Left + bw.Left;
        hy -= pad.Top + bw.Top;
        hw += pad.Left + pad.Right + bw.Left + bw.Right;
        hh += pad.Top + pad.Bottom + bw.Top + bw.Bottom;
        if (hw < 0.f) { hx += hw; hw = 0.f; }
        if (hh < 0.f) { hy += hh; hh = 0.f; }
    }
    if (!highlight)
    {
        auto hl = std::make_unique<UIElement>();
        hl->SetId("css-inspector-highlight");
        hl->AddClass("css-inspector-highlight");
        hl->RequestSubtreeStyleAssetPath(kStyleAssetPath, "editor");
        // Never hit-testable, even before the sheet resolves: an outline that took the hover would
        // inspect itself.
        hl->Style().Set(Style::PointerEvents, false);
        highlight = hl.get();
        root->AddChild(std::move(hl));
    }
    highlight->Style()
        .Set(Style::Display, DisplayMode::Block)
        .Set(Style::PositionLeft, StyleLength::Px(hx))
        .Set(Style::PositionTop, StyleLength::Px(hy))
        .Set(Style::Width, StyleLength::Px(hw))
        .Set(Style::Height, StyleLength::Px(hh));

    // Tooltip follows mouse (like tooltips)
    const Mathematics::Vector2 mousePosition = ui->GetMousePosition();
    const float tooltipOffset = 14.f;
    const float tooltipWidth = 490.f;
    const float tooltipHeight = 540.f;
    float tooltipX = mousePosition.x + tooltipOffset;
    float tooltipY = mousePosition.y + tooltipOffset;
    if (tooltipX + tooltipWidth > static_cast<float>(windowWidth))
        tooltipX = static_cast<float>(windowWidth) - tooltipWidth - 8.f;
    if (tooltipY + tooltipHeight > static_cast<float>(windowHeight))
        tooltipY = static_cast<float>(windowHeight) - tooltipHeight - 8.f;
    if (tooltipX < 8.f) tooltipX = 8.f;
    if (tooltipY < 8.f) tooltipY = 8.f;

    if (!overlay)
    {
        auto container = std::make_unique<UIElement>();
        container->SetId("css-inspector-overlay");
        container->AddClass("css-inspector-card");
        container->RequestSubtreeStyleAssetPath(kStyleAssetPath, "editor");
        container->Style().Set(Style::PointerEvents, false);
        overlay = container.get();
        root->AddChild(std::move(container));
    }

    overlay->Style()
        .Set(Style::Display, DisplayMode::Block)
        .Set(Style::PositionLeft, StyleLength::Px(tooltipX))
        .Set(Style::PositionTop, StyleLength::Px(tooltipY))
        .Set(Style::Width, StyleLength::Px(tooltipWidth))
        .Set(Style::Height, StyleLength::Px(tooltipHeight));

    // Build tooltip: layer line, then CSS block, then full path + UI stats footer
    std::vector<Segment> segs;
    appendSegment(segs, "layer ", SegmentRole::Label);
    appendSegment(segs, std::to_string(m_DisplayLayerIndex + 1) + " of " + std::to_string(numLayers), SegmentRole::Value);
    if (m_Pinned)
        appendSegment(segs, " [PINNED]", SegmentRole::Value);
    appendSegment(segs, " (scroll to change)\n", SegmentRole::Label);
    formatCssSummarySegments(ui, displayedEl, segs);
    // Full path at bottom, wrapped (each selector on its own line)
    std::string pathStr = buildPathString(ui, displayedEl);
    if (!pathStr.empty())
    {
        appendSegment(segs, "\n\npath:\n", SegmentRole::Label);
        const char* sep = " > ";
        size_t pos = 0;
        bool first = true;
        while (pos <= pathStr.size())
        {
            size_t next = pathStr.find(sep, pos);
            if (next == std::string::npos) next = pathStr.size();
            std::string part(pathStr.substr(pos, next - pos));
            if (!part.empty())
            {
                appendSegment(segs, first ? "  " : "  > ", SegmentRole::Label);
                appendSegment(segs, part + "\n", SegmentRole::Value);
                first = false;
            }
            if (next >= pathStr.size()) break;
            pos = next + strlen(sep);
        }
    }
    const size_t elementCount = CountElementsInTree(root);
    const size_t primCount = ui->GetLastDrawPrimitiveCount();
    appendSegment(segs, "\nUI: ", SegmentRole::Label);
    appendSegment(segs, std::to_string(elementCount) + " elements · " + std::to_string(primCount) + " prims\n", SegmentRole::Value);
    appendSegment(segs, m_Pinned
        ? "P: unpin · Scroll: layer · C: copy · Esc: unpin"
        : "P: pin · Scroll: layer · C: copy · Esc: close", SegmentRole::Label);
    overlay->RemoveAllChildren();

    using RowContent = std::vector<std::pair<std::string, SegmentRole>>;
    std::vector<RowContent> rows;
    RowContent currentRow;
    for (const Segment& s : segs)
    {
        size_t pos = 0;
        for (;;)
        {
            size_t next = s.text.find('\n', pos);
            if (next == std::string::npos)
            {
                if (pos < s.text.size())
                    currentRow.push_back({s.text.substr(pos), s.role});
                break;
            }
            if (pos < next)
                currentRow.push_back({s.text.substr(pos, next - pos), s.role});
            if (!currentRow.empty())
            {
                rows.push_back(std::move(currentRow));
                currentRow = RowContent();
            }
            pos = next + 1;
        }
    }
    if (!currentRow.empty())
        rows.push_back(std::move(currentRow));

    auto column = std::make_unique<UIElement>();
    column->AddClass("css-inspector-lines");
    for (const RowContent& rowContent : rows)
    {
        auto rowEl = std::make_unique<UIElement>();
        rowEl->AddClass("css-inspector-line");
        for (const auto& [text, role] : rowContent)
        {
            if (text.empty()) continue;
            std::optional<uint32_t> swatchColor = parseColorFromText(text);
            if (swatchColor)
            {
                auto swatch = std::make_unique<UIElement>();
                swatch->AddClass("css-inspector-swatch");
                swatch->Style().Set(Style::BackgroundColor, *swatchColor);
                rowEl->AddChild(std::move(swatch));
            }
            auto label = std::make_unique<Label>();
            label->SetText(text);
            label->AddClass(role == SegmentRole::Label ? "css-inspector-label" : "css-inspector-value");
            rowEl->AddChild(std::move(label));
        }
        if (rowEl->GetChildren().size() > 0)
            column->AddChild(std::move(rowEl));
    }
    if (column->GetChildren().size() > 0)
        overlay->AddChild(std::move(column));
}

} // namespace GameEngine
