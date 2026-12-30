#include "Panels/UIBuilder/UiBuilderDocument.h"

#include "Types/ColorUtils.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"
#include "Types/FormatNumber.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"
#include "UI/Parsers/XMLParser.h"
#include "UI/UITemplateNode.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

constexpr const char* kPanelClassMarker = "ui-panel";
constexpr const char* kImageClassMarker = "ui-image";
constexpr float kDefaultLeafWidth = 140.0f;
constexpr float kDefaultLeafHeight = 32.0f;
constexpr float kDefaultTextInputHeight = 28.0f;
constexpr float kDefaultSliderHeight = 24.0f;
constexpr float kDefaultProgressHeight = 16.0f;
constexpr float kDefaultImageHeight = 96.0f;

constexpr std::array<UiWidgetKind, 10> kAllWidgetKinds = {
    UiWidgetKind::Container,
    UiWidgetKind::Panel,
    UiWidgetKind::Label,
    UiWidgetKind::Button,
    UiWidgetKind::TextInput,
    UiWidgetKind::Slider,
    UiWidgetKind::Toggle,
    UiWidgetKind::Image,
    UiWidgetKind::ScrollView,
    UiWidgetKind::ProgressBar,
};

const char* FlexDirectionToCss(UiFlexDirection direction)
{
    return direction == UiFlexDirection::Row ? "row" : "column";
}

bool ParseFlexDirection(std::string_view text, UiFlexDirection& outDirection)
{
    const std::string lower = ToLowerAscii(TrimWhitespaceView(text));
    if (lower == "row")
    {
        outDirection = UiFlexDirection::Row;
        return true;
    }
    if (lower == "column")
    {
        outDirection = UiFlexDirection::Column;
        return true;
    }
    return false;
}

const char* JustifyContentToCss(UiJustifyContent justify)
{
    switch (justify)
    {
    case UiJustifyContent::FlexStart: return "flex-start";
    case UiJustifyContent::Center: return "center";
    case UiJustifyContent::FlexEnd: return "flex-end";
    case UiJustifyContent::SpaceBetween: return "space-between";
    case UiJustifyContent::SpaceAround: return "space-around";
    case UiJustifyContent::SpaceEvenly: return "space-evenly";
    }
    return "flex-start";
}

bool ParseJustifyContent(std::string_view text, UiJustifyContent& outJustify)
{
    const std::string lower = ToLowerAscii(TrimWhitespaceView(text));
    if (lower == "flex-start" || lower == "start")
        outJustify = UiJustifyContent::FlexStart;
    else if (lower == "center")
        outJustify = UiJustifyContent::Center;
    else if (lower == "flex-end" || lower == "end")
        outJustify = UiJustifyContent::FlexEnd;
    else if (lower == "space-between")
        outJustify = UiJustifyContent::SpaceBetween;
    else if (lower == "space-around")
        outJustify = UiJustifyContent::SpaceAround;
    else if (lower == "space-evenly")
        outJustify = UiJustifyContent::SpaceEvenly;
    else
        return false;
    return true;
}

const char* AlignItemsToCss(UiAlignItems align)
{
    switch (align)
    {
    case UiAlignItems::Stretch: return "stretch";
    case UiAlignItems::FlexStart: return "flex-start";
    case UiAlignItems::Center: return "center";
    case UiAlignItems::FlexEnd: return "flex-end";
    }
    return "stretch";
}

bool ParseAlignItems(std::string_view text, UiAlignItems& outAlign)
{
    const std::string lower = ToLowerAscii(TrimWhitespaceView(text));
    if (lower == "stretch")
        outAlign = UiAlignItems::Stretch;
    else if (lower == "flex-start" || lower == "start")
        outAlign = UiAlignItems::FlexStart;
    else if (lower == "center")
        outAlign = UiAlignItems::Center;
    else if (lower == "flex-end" || lower == "end")
        outAlign = UiAlignItems::FlexEnd;
    else
        return false;
    return true;
}

std::string FormatPx(float pixels)
{
    return FormatFixed(static_cast<double>(pixels), 2) + "px";
}

bool ParsePxValue(std::string_view text, float& outPixels)
{
    std::string_view trimmed = TrimWhitespaceView(text);
    if (trimmed.empty())
        return false;
    size_t consumed = 0;
    float parsed = 0.0f;
    if (ParseFloat(trimmed, parsed, consumed) != ParseNumberStatus::Ok || !std::isfinite(parsed))
        return false;
    const std::string suffix = ToLowerAscii(TrimWhitespaceView(trimmed.substr(consumed)));
    if (!suffix.empty() && suffix != "px")
        return false;
    outPixels = parsed;
    return true;
}

bool ParseLengthValue(std::string_view text, UiLength& outLength)
{
    const std::string lower = ToLowerAscii(TrimWhitespaceView(text));
    if (lower == "auto")
    {
        outLength = UiLength::Auto();
        return true;
    }
    float pixels = 0.0f;
    if (!ParsePxValue(lower, pixels) || pixels < 0.0f)
        return false;
    outLength = UiLength::Px(pixels);
    return true;
}

bool ParseBoxEdgesValue(std::string_view text, UiBoxEdges& outEdges)
{
    const std::string_view trimmed = TrimWhitespaceView(text);
    std::vector<float> components;
    for (const std::string_view token : SplitAtAnyOf(trimmed, " \t\r\n"))
    {
        if (token.empty())
            continue;
        float parsed = 0.0f;
        if (!ParsePxValue(token, parsed))
            return false;
        components.push_back(parsed);
    }
    if (components.size() == 1)
    {
        outEdges = UiBoxEdges::Uniform(components[0]);
        return true;
    }
    if (components.size() == 2)
    {
        outEdges = UiBoxEdges{components[0], components[1], components[0], components[1]};
        return true;
    }
    if (components.size() == 4)
    {
        outEdges = UiBoxEdges{components[0], components[1], components[2], components[3]};
        return true;
    }
    return false;
}

std::string FormatBoxEdges(const UiBoxEdges& edges)
{
    return FormatPx(edges.Top) + " " + FormatPx(edges.Right) + " " + FormatPx(edges.Bottom) + " " +
           FormatPx(edges.Left);
}

std::string JoinClassesWithoutMarker(std::string_view classes, std::string_view marker)
{
    std::vector<std::string_view> kept;
    for (const std::string_view token : SplitAtAnyOf(classes, " \t\r\n"))
    {
        if (!token.empty() && token != marker)
            kept.push_back(token);
    }
    return Join(kept, " ");
}

std::string ClassesWithKindMarker(UiWidgetKind kind, std::string_view authoredClasses)
{
    std::string cleaned = JoinClassesWithoutMarker(authoredClasses, kPanelClassMarker);
    cleaned = JoinClassesWithoutMarker(cleaned, kImageClassMarker);
    if (kind == UiWidgetKind::Panel)
        return cleaned.empty() ? std::string(kPanelClassMarker) : std::string(kPanelClassMarker) + " " + cleaned;
    if (kind == UiWidgetKind::Image)
        return cleaned.empty() ? std::string(kImageClassMarker) : std::string(kImageClassMarker) + " " + cleaned;
    return cleaned;
}

std::string SanitizeIdPrefix(UiWidgetKind kind)
{
    switch (kind)
    {
    case UiWidgetKind::Container: return "container";
    case UiWidgetKind::Panel: return "panel";
    case UiWidgetKind::Label: return "label";
    case UiWidgetKind::Button: return "button";
    case UiWidgetKind::TextInput: return "textinput";
    case UiWidgetKind::Slider: return "slider";
    case UiWidgetKind::Toggle: return "toggle";
    case UiWidgetKind::Image: return "image";
    case UiWidgetKind::ScrollView: return "scrollview";
    case UiWidgetKind::ProgressBar: return "progressbar";
    }
    return "widget";
}

std::string DefaultTextForKind(UiWidgetKind kind)
{
    switch (kind)
    {
    case UiWidgetKind::Label: return "Label";
    case UiWidgetKind::Button: return "Button";
    case UiWidgetKind::Container:
    case UiWidgetKind::Panel:
    case UiWidgetKind::TextInput:
    case UiWidgetKind::Slider:
    case UiWidgetKind::Toggle:
    case UiWidgetKind::Image:
    case UiWidgetKind::ScrollView:
    case UiWidgetKind::ProgressBar: return {};
    }
    return {};
}

UiWidgetKind ClassifyTemplateNode(const UITemplateNode& templateNode)
{
    const std::string tagLower = ToLowerAscii(templateNode.TagName);
    if (tagLower == "label")
        return UiWidgetKind::Label;
    if (tagLower == "button")
        return UiWidgetKind::Button;
    if (tagLower == "textfield" || tagLower == "textinput" || tagLower == "input")
        return UiWidgetKind::TextInput;
    if (tagLower == "slider")
        return UiWidgetKind::Slider;
    if (tagLower == "toggle")
        return UiWidgetKind::Toggle;
    if (tagLower == "scrollview")
        return UiWidgetKind::ScrollView;
    if (tagLower == "progressbar" || tagLower == "progress")
        return UiWidgetKind::ProgressBar;

    if (templateNode.HasClass(kPanelClassMarker))
        return UiWidgetKind::Panel;
    if (templateNode.HasClass(kImageClassMarker))
        return UiWidgetKind::Image;
    return UiWidgetKind::Container;
}

bool ParseBooleanAttribute(std::string_view text)
{
    const std::string lower = ToLowerAscii(TrimWhitespaceView(text));
    return lower == "true" || lower == "1" || lower == "checked" || lower == "yes";
}

bool ApplyCssProperty(UiBuilderStyle& style, std::string_view propertyName, std::string_view valueText,
                      std::string& outError)
{
    const std::string prop = ToLowerAscii(TrimWhitespaceView(propertyName));
    const std::string_view value = TrimWhitespaceView(valueText);
    if (prop.empty())
    {
        outError = "Empty CSS property name.";
        return false;
    }

    if (prop == "flex-direction")
    {
        if (!ParseFlexDirection(value, style.FlexDirection))
        {
            outError = "Invalid flex-direction value: " + std::string(value);
            return false;
        }
        return true;
    }
    if (prop == "justify-content")
    {
        if (!ParseJustifyContent(value, style.JustifyContent))
        {
            outError = "Invalid justify-content value: " + std::string(value);
            return false;
        }
        return true;
    }
    if (prop == "align-items")
    {
        if (!ParseAlignItems(value, style.AlignItems))
        {
            outError = "Invalid align-items value: " + std::string(value);
            return false;
        }
        return true;
    }
    if (prop == "gap")
    {
        float pixels = 0.0f;
        if (!ParsePxValue(value, pixels) || pixels < 0.0f)
        {
            outError = "Invalid gap value: " + std::string(value);
            return false;
        }
        style.Gap = pixels;
        return true;
    }
    if (prop == "padding")
    {
        if (!ParseBoxEdgesValue(value, style.Padding))
        {
            outError = "Invalid padding value: " + std::string(value);
            return false;
        }
        return true;
    }
    if (prop == "margin")
    {
        if (!ParseBoxEdgesValue(value, style.Margin))
        {
            outError = "Invalid margin value: " + std::string(value);
            return false;
        }
        return true;
    }
    if (prop == "width")
    {
        if (!ParseLengthValue(value, style.Width))
        {
            outError = "Invalid width value: " + std::string(value);
            return false;
        }
        return true;
    }
    if (prop == "height")
    {
        if (!ParseLengthValue(value, style.Height))
        {
            outError = "Invalid height value: " + std::string(value);
            return false;
        }
        return true;
    }
    if (prop == "color")
    {
        const std::optional<uint32_t> parsed = ColorUtils::ParseHexColor(value, ColorUtils::HexColorForm::Argb);
        if (!parsed)
        {
            outError = "Invalid color value: " + std::string(value);
            return false;
        }
        style.HasTextColor = true;
        style.TextColorArgb = *parsed;
        return true;
    }
    if (prop == "background-color")
    {
        const std::optional<uint32_t> parsed = ColorUtils::ParseHexColor(value, ColorUtils::HexColorForm::Argb);
        if (!parsed)
        {
            outError = "Invalid background-color value: " + std::string(value);
            return false;
        }
        style.HasBackgroundColor = true;
        style.BackgroundColorArgb = *parsed;
        return true;
    }
    if (prop == "font-size")
    {
        float pixels = 0.0f;
        if (!ParsePxValue(value, pixels) || pixels <= 0.0f)
        {
            outError = "Invalid font-size value: " + std::string(value);
            return false;
        }
        style.HasFontSize = true;
        style.FontSize = pixels;
        return true;
    }
    if (prop == "border-radius")
    {
        float pixels = 0.0f;
        if (!ParsePxValue(value, pixels) || pixels < 0.0f)
        {
            outError = "Invalid border-radius value: " + std::string(value);
            return false;
        }
        style.HasBorderRadius = true;
        style.BorderRadius = pixels;
        return true;
    }
    return true;
}

bool ParseCssRulesById(std::string_view cssText, FlatMap<std::string, UiBuilderStyle>& outStyles,
                       std::string& outError)
{
    size_t cursor = 0;
    while (cursor < cssText.size())
    {
        // Skip whitespace and block comments.
        while (cursor < cssText.size() &&
               (cssText[cursor] == ' ' || cssText[cursor] == '\t' || cssText[cursor] == '\r' ||
                cssText[cursor] == '\n'))
        {
            ++cursor;
        }
        if (cursor >= cssText.size())
            break;
        if (cssText.substr(cursor, 2) == "/*")
        {
            const size_t commentEnd = cssText.find("*/", cursor + 2);
            if (commentEnd == std::string_view::npos)
            {
                outError = "Unterminated CSS comment.";
                return false;
            }
            cursor = commentEnd + 2;
            continue;
        }

        const size_t openBrace = cssText.find('{', cursor);
        if (openBrace == std::string_view::npos)
        {
            outError = "Expected '{' in CSS rule.";
            return false;
        }
        const size_t closeBrace = cssText.find('}', openBrace + 1);
        if (closeBrace == std::string_view::npos)
        {
            outError = "Unterminated CSS rule block (missing '}').";
            return false;
        }

        const std::string_view selector = TrimWhitespaceView(cssText.substr(cursor, openBrace - cursor));
        const std::string_view body = cssText.substr(openBrace + 1, closeBrace - openBrace - 1);
        cursor = closeBrace + 1;

        if (!selector.starts_with('#') || selector.size() <= 1)
            continue;
        const std::string elementId(selector.substr(1));
        UiBuilderStyle& targetStyle = outStyles.GetOrInsert(elementId);

        for (const std::string_view rawDecl : Split(body, ';'))
        {
            const std::string_view decl = TrimWhitespaceView(rawDecl);
            if (decl.empty())
                continue;
            const size_t colon = decl.find(':');
            if (colon == std::string_view::npos)
            {
                outError = "Malformed CSS declaration (missing ':'): " + std::string(decl);
                return false;
            }
            if (!ApplyCssProperty(targetStyle, decl.substr(0, colon), decl.substr(colon + 1), outError))
                return false;
        }
    }
    return true;
}

Mathematics::Vector2 DefaultIntrinsicSize(const UiBuilderNode& node)
{
    switch (node.Kind)
    {
    case UiWidgetKind::TextInput: return {kDefaultLeafWidth, kDefaultTextInputHeight};
    case UiWidgetKind::Slider: return {kDefaultLeafWidth, kDefaultSliderHeight};
    case UiWidgetKind::ProgressBar: return {kDefaultLeafWidth, kDefaultProgressHeight};
    case UiWidgetKind::Image: return {kDefaultLeafWidth, kDefaultImageHeight};
    case UiWidgetKind::Container:
    case UiWidgetKind::Panel:
    case UiWidgetKind::ScrollView:
    case UiWidgetKind::Label:
    case UiWidgetKind::Button:
    case UiWidgetKind::Toggle: return {kDefaultLeafWidth, kDefaultLeafHeight};
    }
    return {kDefaultLeafWidth, kDefaultLeafHeight};
}

bool HasNonZeroEdges(const UiBoxEdges& edges)
{
    return edges.Top != 0.0f || edges.Right != 0.0f || edges.Bottom != 0.0f || edges.Left != 0.0f;
}

Mathematics::Vector2 MeasureAutoSize(const UiBuilderDocument& document, const UiBuilderNode& node,
                                     float availableWidth, bool hasStretchedWidth,
                                     bool hasStretchedHeight, float stretchedHeight)
{
    const Mathematics::Vector2 intrinsic = DefaultIntrinsicSize(node);
    const UiBuilderStyle& style = node.Style;

    float width = !style.Width.IsAuto
                      ? std::max(0.0f, style.Width.Value)
                      : (hasStretchedWidth ? std::max(0.0f, availableWidth) : intrinsic.x);

    if (node.ChildIds.empty())
    {
        const float height = !style.Height.IsAuto
                                 ? std::max(0.0f, style.Height.Value)
                                 : (hasStretchedHeight ? std::max(0.0f, stretchedHeight) : intrinsic.y);
        return {width, height};
    }

    const bool isRow = style.FlexDirection == UiFlexDirection::Row;
    const float horizPad = style.Padding.Left + style.Padding.Right;
    const float vertPad = style.Padding.Top + style.Padding.Bottom;

    if (style.Width.IsAuto && !hasStretchedWidth)
    {
        float contentW = 0.0f;
        size_t count = 0;
        for (const uint64_t childId : node.ChildIds)
        {
            const UiBuilderNode* child = document.FindNode(childId);
            if (!child)
                continue;
            const Mathematics::Vector2 childSize = MeasureAutoSize(document, *child, 0.0f, false, false, 0.0f);
            const float cw = childSize.x + child->Style.Margin.Left + child->Style.Margin.Right;
            if (isRow)
                contentW += cw;
            else
                contentW = std::max(contentW, cw);
            ++count;
        }
        if (isRow && count > 1)
            contentW += std::max(0.0f, style.Gap) * static_cast<float>(count - 1);
        width = std::max(kDefaultLeafWidth, contentW + horizPad);
    }

    float height = !style.Height.IsAuto
                       ? std::max(0.0f, style.Height.Value)
                       : (hasStretchedHeight ? std::max(0.0f, stretchedHeight) : 0.0f);
    if (style.Height.IsAuto && !hasStretchedHeight)
    {
        const float innerWidth = std::max(0.0f, width - horizPad);
        float contentH = 0.0f;
        size_t count = 0;
        for (const uint64_t childId : node.ChildIds)
        {
            const UiBuilderNode* child = document.FindNode(childId);
            if (!child)
                continue;
            const bool stretchChildW = !isRow && style.AlignItems == UiAlignItems::Stretch;
            const float childAvailW =
                stretchChildW ? std::max(0.0f, innerWidth - child->Style.Margin.Left - child->Style.Margin.Right)
                              : innerWidth;
            const Mathematics::Vector2 childSize =
                MeasureAutoSize(document, *child, childAvailW, stretchChildW, false, 0.0f);
            const float ch = childSize.y + child->Style.Margin.Top + child->Style.Margin.Bottom;
            if (isRow)
                contentH = std::max(contentH, ch);
            else
                contentH += ch;
            ++count;
        }
        if (!isRow && count > 1)
            contentH += std::max(0.0f, style.Gap) * static_cast<float>(count - 1);
        height = std::max(kDefaultLeafHeight, contentH + vertPad);
    }

    return {width, height};
}

bool ContainsPoint(const UiBuilderLayoutRect& rect, Mathematics::Vector2 point)
{
    return point.x >= rect.Position.x && point.y >= rect.Position.y &&
           point.x <= rect.Position.x + rect.Size.x && point.y <= rect.Position.y + rect.Size.y;
}

bool ValidateXmlRootEnvelope(std::string_view xmlText, std::string& outError)
{
    const std::string_view trimmed = TrimWhitespaceView(xmlText);
    if (trimmed.empty())
    {
        outError = "XML input is empty.";
        return false;
    }
    if (trimmed.front() != '<' || trimmed.back() != '>')
    {
        outError = "XML input must start with '<' and end with '>'.";
        return false;
    }
    return true;
}

bool ImportTemplateSubtree(const UITemplateNode& templateNode, uint64_t parentId,
                           const FlatMap<std::string, UiBuilderStyle>& cssStyles,
                           FlatSet<std::string>& seenIds, uint64_t& nextNodeId,
                           std::vector<UiBuilderNode>& outNodes, uint64_t& outNodeId, std::string& outError)
{
    UiBuilderNode node;
    node.Id = nextNodeId++;
    node.ParentId = parentId;
    node.Kind = ClassifyTemplateNode(templateNode);

    if (!templateNode.Id.empty())
    {
        if (!UiBuilderDocument::IsValidElementId(templateNode.Id))
        {
            outError = "Invalid element ID in XML: " + templateNode.Id;
            return false;
        }
        node.ElementId = templateNode.Id;
    }
    else
    {
        node.ElementId = SanitizeIdPrefix(node.Kind) + "_" + std::to_string(node.Id);
    }

    if (!seenIds.Insert(node.ElementId))
    {
        outError = "Duplicate element ID in XML: " + node.ElementId;
        return false;
    }

    if (const std::string* classAttr = templateNode.FindAttribute("class"))
    {
        std::string authored = JoinClassesWithoutMarker(*classAttr, kPanelClassMarker);
        authored = JoinClassesWithoutMarker(authored, kImageClassMarker);
        node.Classes = std::move(authored);
    }
    if (const std::string* textAttr = templateNode.FindAttribute("text"))
        node.Text = *textAttr;
    if (const std::string* placeholderAttr = templateNode.FindAttribute("placeholder"))
        node.Placeholder = *placeholderAttr;
    if (const std::string* valueAttr = templateNode.FindAttribute("value"))
    {
        float parsedValue = 0.0f;
        if (ParsePxValue(*valueAttr, parsedValue))
            node.NumericValue = parsedValue;
    }
    if (const std::string* checkedAttr = templateNode.FindAttribute("checked"))
        node.Checked = ParseBooleanAttribute(*checkedAttr);

    if (const UiBuilderStyle* style = cssStyles.Find(node.ElementId))
        node.Style = *style;

    const size_t nodeIndex = outNodes.size();
    outNodes.push_back(node);
    outNodeId = node.Id;

    for (const std::unique_ptr<UITemplateNode>& childTemplate : templateNode.Children)
    {
        if (!childTemplate)
            continue;
        uint64_t childId = 0;
        if (!ImportTemplateSubtree(*childTemplate, outNodeId, cssStyles, seenIds, nextNodeId, outNodes, childId,
                                   outError))
        {
            return false;
        }
        outNodes[nodeIndex].ChildIds.push_back(childId);
    }
    return true;
}

} // namespace

UiBuilderDocument::UiBuilderDocument()
{
    Reset();
}

void UiBuilderDocument::Reset()
{
    m_Nodes.clear();
    m_UndoStack.clear();
    m_RedoStack.clear();
    m_NextNodeId = 1;

    UiBuilderNode root;
    root.Id = m_NextNodeId++;
    root.Kind = UiWidgetKind::Container;
    root.ElementId = "root";
    m_RootId = root.Id;
    m_Nodes.push_back(std::move(root));
    ++m_Version;
}

void UiBuilderDocument::LoadDemoLayout()
{
    Reset();

    UiBuilderStyle rootStyle;
    rootStyle.FlexDirection = UiFlexDirection::Column;
    rootStyle.Gap = 12.0f;
    rootStyle.Padding = UiBoxEdges::Uniform(24.0f);
    rootStyle.HasBackgroundColor = true;
    rootStyle.BackgroundColorArgb = 0xFF1B1F26u;
    rootStyle.HasBorderRadius = true;
    rootStyle.BorderRadius = 8.0f;
    SetStyle(m_RootId, rootStyle);

    // Header bar
    const uint64_t headerBarId = AddNode(m_RootId, UiWidgetKind::Panel, "header_bar");
    UiBuilderStyle headerStyle;
    headerStyle.FlexDirection = UiFlexDirection::Row;
    headerStyle.JustifyContent = UiJustifyContent::SpaceBetween;
    headerStyle.AlignItems = UiAlignItems::Center;
    headerStyle.Gap = 10.0f;
    headerStyle.Padding = UiBoxEdges::Uniform(10.0f);
    headerStyle.Height = UiLength::Px(48.0f);
    headerStyle.HasBackgroundColor = true;
    headerStyle.BackgroundColorArgb = 0xFF252B36u;
    headerStyle.HasBorderRadius = true;
    headerStyle.BorderRadius = 6.0f;
    SetStyle(headerBarId, headerStyle);

    const uint64_t titleLabelId = AddNode(headerBarId, UiWidgetKind::Label, "title_label", "Player HUD");
    UiBuilderStyle titleStyle;
    titleStyle.Width = UiLength::Px(180.0f);
    titleStyle.Height = UiLength::Px(28.0f);
    titleStyle.HasFontSize = true;
    titleStyle.FontSize = 16.0f;
    titleStyle.HasTextColor = true;
    titleStyle.TextColorArgb = 0xFFF2F5FAu;
    SetStyle(titleLabelId, titleStyle);

    const uint64_t statusBadgeId = AddNode(headerBarId, UiWidgetKind::Label, "status_badge", "Level 12");
    UiBuilderStyle badgeStyle;
    badgeStyle.Width = UiLength::Px(100.0f);
    badgeStyle.Height = UiLength::Px(26.0f);
    badgeStyle.HasFontSize = true;
    badgeStyle.FontSize = 12.0f;
    badgeStyle.HasTextColor = true;
    badgeStyle.TextColorArgb = 0xFF9BD0FFu;
    badgeStyle.HasBackgroundColor = true;
    badgeStyle.BackgroundColorArgb = 0xFF1E3248u;
    badgeStyle.HasBorderRadius = true;
    badgeStyle.BorderRadius = 4.0f;
    SetStyle(statusBadgeId, badgeStyle);

    // Stats & controls panel
    const uint64_t statsPanelId = AddNode(m_RootId, UiWidgetKind::Panel, "stats_panel");
    UiBuilderStyle statsStyle;
    statsStyle.FlexDirection = UiFlexDirection::Column;
    statsStyle.Gap = 8.0f;
    statsStyle.Padding = UiBoxEdges::Uniform(14.0f);
    statsStyle.Height = UiLength::Px(184.0f);
    statsStyle.HasBackgroundColor = true;
    statsStyle.BackgroundColorArgb = 0xFF222731u;
    statsStyle.HasBorderRadius = true;
    statsStyle.BorderRadius = 6.0f;
    SetStyle(statsPanelId, statsStyle);

    const uint64_t healthLabelId = AddNode(statsPanelId, UiWidgetKind::Label, "health_label", "Health");
    UiBuilderStyle healthLabelStyle;
    healthLabelStyle.Height = UiLength::Px(20.0f);
    healthLabelStyle.HasFontSize = true;
    healthLabelStyle.FontSize = 12.0f;
    healthLabelStyle.HasTextColor = true;
    healthLabelStyle.TextColorArgb = 0xFFC8D0DCu;
    SetStyle(healthLabelId, healthLabelStyle);

    const uint64_t healthBarId = AddNode(statsPanelId, UiWidgetKind::ProgressBar, "health_bar");
    SetNumericValue(healthBarId, 0.78f);
    UiBuilderStyle healthBarStyle;
    healthBarStyle.Height = UiLength::Px(18.0f);
    healthBarStyle.HasBackgroundColor = true;
    healthBarStyle.BackgroundColorArgb = 0xFF2E7D4Fu;
    healthBarStyle.HasBorderRadius = true;
    healthBarStyle.BorderRadius = 4.0f;
    SetStyle(healthBarId, healthBarStyle);

    const uint64_t volumeSliderId = AddNode(statsPanelId, UiWidgetKind::Slider, "volume_slider");
    SetNumericValue(volumeSliderId, 0.65f);
    UiBuilderStyle sliderStyle;
    sliderStyle.Height = UiLength::Px(24.0f);
    sliderStyle.HasBackgroundColor = true;
    sliderStyle.BackgroundColorArgb = 0xFF2E3644u;
    sliderStyle.HasBorderRadius = true;
    sliderStyle.BorderRadius = 4.0f;
    SetStyle(volumeSliderId, sliderStyle);

    const uint64_t hintsToggleId = AddNode(statsPanelId, UiWidgetKind::Toggle, "hints_toggle", "Show Hints");
    SetChecked(hintsToggleId, true);
    UiBuilderStyle toggleStyle;
    toggleStyle.Height = UiLength::Px(26.0f);
    SetStyle(hintsToggleId, toggleStyle);

    const uint64_t searchInputId = AddNode(statsPanelId, UiWidgetKind::TextInput, "search_input");
    SetPlaceholder(searchInputId, "Search inventory...");
    UiBuilderStyle inputStyle;
    inputStyle.Height = UiLength::Px(28.0f);
    inputStyle.HasBackgroundColor = true;
    inputStyle.BackgroundColorArgb = 0xFF191D24u;
    inputStyle.HasBorderRadius = true;
    inputStyle.BorderRadius = 4.0f;
    SetStyle(searchInputId, inputStyle);

    // Actions row
    const uint64_t actionsRowId = AddNode(m_RootId, UiWidgetKind::Container, "actions_row");
    UiBuilderStyle actionsStyle;
    actionsStyle.FlexDirection = UiFlexDirection::Row;
    actionsStyle.JustifyContent = UiJustifyContent::FlexEnd;
    actionsStyle.AlignItems = UiAlignItems::Center;
    actionsStyle.Gap = 10.0f;
    actionsStyle.Padding = UiBoxEdges::Uniform(8.0f);
    actionsStyle.Height = UiLength::Px(48.0f);
    SetStyle(actionsRowId, actionsStyle);

    const uint64_t resetBtnId = AddNode(actionsRowId, UiWidgetKind::Button, "reset_btn", "Reset");
    UiBuilderStyle resetBtnStyle;
    resetBtnStyle.Width = UiLength::Px(110.0f);
    resetBtnStyle.Height = UiLength::Px(32.0f);
    resetBtnStyle.HasBackgroundColor = true;
    resetBtnStyle.BackgroundColorArgb = 0xFF333944u;
    resetBtnStyle.HasTextColor = true;
    resetBtnStyle.TextColorArgb = 0xFFE5E9F0u;
    resetBtnStyle.HasBorderRadius = true;
    resetBtnStyle.BorderRadius = 4.0f;
    SetStyle(resetBtnId, resetBtnStyle);

    const uint64_t applyBtnId = AddNode(actionsRowId, UiWidgetKind::Button, "apply_btn", "Apply");
    UiBuilderStyle applyBtnStyle;
    applyBtnStyle.Width = UiLength::Px(120.0f);
    applyBtnStyle.Height = UiLength::Px(32.0f);
    applyBtnStyle.HasBackgroundColor = true;
    applyBtnStyle.BackgroundColorArgb = 0xFF2F6FEDu;
    applyBtnStyle.HasTextColor = true;
    applyBtnStyle.TextColorArgb = 0xFFFFFFFFu;
    applyBtnStyle.HasBorderRadius = true;
    applyBtnStyle.BorderRadius = 4.0f;
    SetStyle(applyBtnId, applyBtnStyle);

    ClearHistory();
}

const UiBuilderNode* UiBuilderDocument::FindNode(uint64_t nodeId) const
{
    for (const UiBuilderNode& node : m_Nodes)
    {
        if (node.Id == nodeId)
            return &node;
    }
    return nullptr;
}

UiBuilderNode* UiBuilderDocument::FindMutableNode(uint64_t nodeId)
{
    for (UiBuilderNode& node : m_Nodes)
    {
        if (node.Id == nodeId)
            return &node;
    }
    return nullptr;
}

const UiBuilderNode* UiBuilderDocument::FindNodeByElementId(std::string_view elementId) const
{
    for (const UiBuilderNode& node : m_Nodes)
    {
        if (node.ElementId == elementId)
            return &node;
    }
    return nullptr;
}

std::vector<uint64_t> UiBuilderDocument::GetChildIds(uint64_t parentId) const
{
    const UiBuilderNode* parent = FindNode(parentId);
    return parent ? parent->ChildIds : std::vector<uint64_t>{};
}

bool UiBuilderDocument::IsAncestorOrSelf(uint64_t candidateAncestorId, uint64_t nodeId) const
{
    uint64_t currentId = nodeId;
    size_t visited = 0;
    while (currentId != 0 && visited <= m_Nodes.size())
    {
        if (currentId == candidateAncestorId)
            return true;
        const UiBuilderNode* current = FindNode(currentId);
        if (!current)
            break;
        currentId = current->ParentId;
        ++visited;
    }
    return false;
}

bool UiBuilderDocument::CanAcceptChildren(UiWidgetKind kind)
{
    return kind == UiWidgetKind::Container || kind == UiWidgetKind::Panel || kind == UiWidgetKind::ScrollView;
}

uint64_t UiBuilderDocument::AddNode(uint64_t parentId, UiWidgetKind kind, std::string elementId, std::string text)
{
    if (!FindNode(parentId))
        return 0;

    Snapshot before = CaptureSnapshot();
    const uint64_t newId = m_NextNodeId++;

    UiBuilderNode node;
    node.Id = newId;
    node.ParentId = parentId;
    node.Kind = kind;
    node.ElementId = MakeUniqueElementId(kind, elementId);
    node.Text = text.empty() ? DefaultTextForKind(kind) : std::move(text);
    if (kind == UiWidgetKind::ProgressBar)
        node.NumericValue = 0.5f;
    if (kind == UiWidgetKind::Slider)
        node.NumericValue = 0.5f;

    m_Nodes.push_back(std::move(node));
    if (UiBuilderNode* parent = FindMutableNode(parentId))
        parent->ChildIds.push_back(newId);

    RecordHistory(std::string("Add ") + WidgetKindDisplayName(kind), std::move(before));
    return newId;
}

bool UiBuilderDocument::RemoveNode(uint64_t nodeId)
{
    if (nodeId == 0 || nodeId == m_RootId)
        return false;
    const UiBuilderNode* target = FindNode(nodeId);
    if (!target)
        return false;

    Snapshot before = CaptureSnapshot();
    const uint64_t parentId = target->ParentId;
    std::vector<uint64_t> idsToRemove;
    CollectSubtreeIds(nodeId, idsToRemove);

    if (UiBuilderNode* parent = FindMutableNode(parentId))
        std::erase(parent->ChildIds, nodeId);

    FlatSet<uint64_t> removalSet;
    removalSet.Reserve(idsToRemove.size());
    for (const uint64_t id : idsToRemove)
        removalSet.Insert(id);
    std::erase_if(m_Nodes, [&removalSet](const UiBuilderNode& candidate)
                  { return removalSet.Contains(candidate.Id); });

    RecordHistory("Remove Widget", std::move(before));
    return true;
}

uint64_t UiBuilderDocument::DuplicateNode(uint64_t nodeId)
{
    if (nodeId == 0 || nodeId == m_RootId)
        return 0;
    const UiBuilderNode* source = FindNode(nodeId);
    if (!source)
        return 0;
    const UiBuilderNode* parent = FindNode(source->ParentId);
    if (!parent)
        return 0;

    const auto siblingIt = std::find(parent->ChildIds.begin(), parent->ChildIds.end(), nodeId);
    if (siblingIt == parent->ChildIds.end())
        return 0;
    const size_t insertIndex = static_cast<size_t>(std::distance(parent->ChildIds.begin(), siblingIt)) + 1;
    const uint64_t parentId = parent->Id;

    Snapshot before = CaptureSnapshot();

    auto cloneSubtree = [&](auto&& self, uint64_t srcId, uint64_t dstParentId) -> uint64_t {
        const UiBuilderNode* srcNode = FindNode(srcId);
        if (!srcNode)
            return 0;
        const UiBuilderNode copySource = *srcNode;
        const uint64_t newId = m_NextNodeId++;

        UiBuilderNode cloned = copySource;
        cloned.Id = newId;
        cloned.ParentId = dstParentId;
        cloned.ChildIds.clear();
        cloned.ElementId = MakeUniqueElementId(copySource.Kind, copySource.ElementId + "_copy");
        m_Nodes.push_back(std::move(cloned));

        std::vector<uint64_t> clonedChildren;
        clonedChildren.reserve(copySource.ChildIds.size());
        for (const uint64_t childId : copySource.ChildIds)
        {
            const uint64_t newChildId = self(self, childId, newId);
            if (newChildId != 0)
                clonedChildren.push_back(newChildId);
        }
        if (UiBuilderNode* clonedMutable = FindMutableNode(newId))
            clonedMutable->ChildIds = std::move(clonedChildren);
        return newId;
    };

    const uint64_t clonedRootId = cloneSubtree(cloneSubtree, nodeId, parentId);
    if (clonedRootId == 0)
    {
        RestoreSnapshot(before);
        return 0;
    }

    if (UiBuilderNode* parentMutable = FindMutableNode(parentId))
    {
        const size_t boundedIndex = std::min(insertIndex, parentMutable->ChildIds.size());
        parentMutable->ChildIds.insert(
            parentMutable->ChildIds.begin() + static_cast<std::ptrdiff_t>(boundedIndex), clonedRootId);
    }

    RecordHistory("Duplicate Widget", std::move(before));
    return clonedRootId;
}

bool UiBuilderDocument::ReparentNode(uint64_t nodeId, uint64_t newParentId, size_t insertIndex)
{
    if (nodeId == 0 || nodeId == m_RootId || newParentId == 0)
        return false;
    const UiBuilderNode* moving = FindNode(nodeId);
    const UiBuilderNode* newParent = FindNode(newParentId);
    if (!moving || !newParent)
        return false;
    if (IsAncestorOrSelf(nodeId, newParentId))
        return false;

    const uint64_t oldParentId = moving->ParentId;
    const UiBuilderNode* oldParent = FindNode(oldParentId);
    if (!oldParent)
        return false;

    const auto oldPositionIt = std::find(oldParent->ChildIds.begin(), oldParent->ChildIds.end(), nodeId);
    if (oldPositionIt == oldParent->ChildIds.end())
        return false;
    const size_t oldIndex = static_cast<size_t>(std::distance(oldParent->ChildIds.begin(), oldPositionIt));

    size_t targetIndex = insertIndex;
    if (oldParentId == newParentId)
    {
        const size_t clampedAppend = newParent->ChildIds.size();
        if (targetIndex == kAppendIndex || targetIndex > clampedAppend)
            targetIndex = clampedAppend;
        if (targetIndex > oldIndex)
            --targetIndex;
        if (targetIndex == oldIndex)
            return false;
    }
    else
    {
        if (targetIndex == kAppendIndex || targetIndex > newParent->ChildIds.size())
            targetIndex = newParent->ChildIds.size();
    }

    Snapshot before = CaptureSnapshot();
    if (UiBuilderNode* oldParentMutable = FindMutableNode(oldParentId))
        oldParentMutable->ChildIds.erase(oldParentMutable->ChildIds.begin() + static_cast<std::ptrdiff_t>(oldIndex));
    if (UiBuilderNode* newParentMutable = FindMutableNode(newParentId))
    {
        newParentMutable->ChildIds.insert(newParentMutable->ChildIds.begin() + static_cast<std::ptrdiff_t>(targetIndex),
                                            nodeId);
    }
    if (UiBuilderNode* movingMutable = FindMutableNode(nodeId))
        movingMutable->ParentId = newParentId;

    RecordHistory("Reparent Widget", std::move(before));
    return true;
}

bool UiBuilderDocument::SetElementId(uint64_t nodeId, std::string newElementId)
{
    newElementId = std::string(TrimWhitespaceView(newElementId));
    if (!IsValidElementId(newElementId))
        return false;
    UiBuilderNode* node = FindMutableNode(nodeId);
    if (!node || node->ElementId == newElementId)
        return false;
    if (const UiBuilderNode* existing = FindNodeByElementId(newElementId); existing && existing->Id != nodeId)
        return false;

    Snapshot before = CaptureSnapshot();
    node->ElementId = std::move(newElementId);
    RecordHistory("Rename Element ID", std::move(before));
    return true;
}

bool UiBuilderDocument::SetText(uint64_t nodeId, std::string text)
{
    UiBuilderNode* node = FindMutableNode(nodeId);
    if (!node || node->Text == text)
        return false;

    Snapshot before = CaptureSnapshot();
    node->Text = std::move(text);
    RecordHistory("Edit Text", std::move(before));
    return true;
}

bool UiBuilderDocument::SetPlaceholder(uint64_t nodeId, std::string placeholder)
{
    UiBuilderNode* node = FindMutableNode(nodeId);
    if (!node || node->Placeholder == placeholder)
        return false;

    Snapshot before = CaptureSnapshot();
    node->Placeholder = std::move(placeholder);
    RecordHistory("Edit Placeholder", std::move(before));
    return true;
}

bool UiBuilderDocument::SetClasses(uint64_t nodeId, std::string classes)
{
    UiBuilderNode* node = FindMutableNode(nodeId);
    if (!node)
        return false;
    std::string cleaned = std::string(TrimWhitespaceView(classes));
    if (node->Classes == cleaned)
        return false;

    Snapshot before = CaptureSnapshot();
    node->Classes = std::move(cleaned);
    RecordHistory("Edit Classes", std::move(before));
    return true;
}

bool UiBuilderDocument::SetStyle(uint64_t nodeId, const UiBuilderStyle& style)
{
    UiBuilderNode* node = FindMutableNode(nodeId);
    if (!node || node->Style == style)
        return false;

    Snapshot before = CaptureSnapshot();
    node->Style = style;
    RecordHistory("Edit Style", std::move(before));
    return true;
}

bool UiBuilderDocument::SetNumericValue(uint64_t nodeId, float value)
{
    if (!std::isfinite(value))
        return false;
    UiBuilderNode* node = FindMutableNode(nodeId);
    if (!node || node->NumericValue == value)
        return false;

    Snapshot before = CaptureSnapshot();
    node->NumericValue = value;
    RecordHistory("Edit Value", std::move(before));
    return true;
}

bool UiBuilderDocument::SetChecked(uint64_t nodeId, bool checked)
{
    UiBuilderNode* node = FindMutableNode(nodeId);
    if (!node || node->Checked == checked)
        return false;

    Snapshot before = CaptureSnapshot();
    node->Checked = checked;
    RecordHistory("Toggle State", std::move(before));
    return true;
}

std::string_view UiBuilderDocument::GetNextUndoLabel() const
{
    return m_UndoStack.empty() ? std::string_view{} : std::string_view(m_UndoStack.back().Label);
}

std::string_view UiBuilderDocument::GetNextRedoLabel() const
{
    return m_RedoStack.empty() ? std::string_view{} : std::string_view(m_RedoStack.back().Label);
}

bool UiBuilderDocument::Undo()
{
    if (m_UndoStack.empty())
        return false;
    HistoryEntry entry = std::move(m_UndoStack.back());
    m_UndoStack.pop_back();
    RestoreSnapshot(entry.Before);
    m_RedoStack.push_back(std::move(entry));
    return true;
}

bool UiBuilderDocument::Redo()
{
    if (m_RedoStack.empty())
        return false;
    HistoryEntry entry = std::move(m_RedoStack.back());
    m_RedoStack.pop_back();
    RestoreSnapshot(entry.After);
    m_UndoStack.push_back(std::move(entry));
    return true;
}

void UiBuilderDocument::ClearHistory()
{
    m_UndoStack.clear();
    m_RedoStack.clear();
}

std::string UiBuilderDocument::ExportXml() const
{
    const UiBuilderNode* root = FindNode(m_RootId);
    if (!root)
        return {};
    std::string xml;
    AppendXmlNode(xml, *root, 0);
    return xml;
}

std::string UiBuilderDocument::ExportCss() const
{
    const UiBuilderNode* root = FindNode(m_RootId);
    if (!root)
        return {};
    std::string css;
    AppendCssNode(css, *root);
    return css;
}

bool UiBuilderDocument::ImportXmlAndCss(std::string_view xmlText, std::string_view cssText, std::string& outError)
{
    outError.clear();
    if (!ValidateXmlRootEnvelope(xmlText, outError))
        return false;

    std::unique_ptr<UITemplateNode> rootTemplate;
    if (!UIParsing::XMLParser::ParseLayoutTemplateFromString(std::string(xmlText), rootTemplate, "UiBuilderImport") ||
        !rootTemplate)
    {
        outError = "Malformed XML layout document.";
        return false;
    }

    FlatMap<std::string, UiBuilderStyle> cssStyles;
    if (!ParseCssRulesById(cssText, cssStyles, outError))
        return false;

    std::vector<UiBuilderNode> importedNodes;
    FlatSet<std::string> seenIds;
    uint64_t nextNodeId = m_NextNodeId;
    uint64_t importedRootId = 0;
    if (!ImportTemplateSubtree(*rootTemplate, 0, cssStyles, seenIds, nextNodeId, importedNodes, importedRootId,
                               outError))
    {
        return false;
    }

    Snapshot before = CaptureSnapshot();
    m_Nodes = std::move(importedNodes);
    m_RootId = importedRootId;
    m_NextNodeId = nextNodeId;
    RecordHistory("Import XML/CSS", std::move(before));
    return true;
}

std::vector<UiBuilderLayoutRect> UiBuilderDocument::ComputePreviewLayout(Mathematics::Vector2 viewportSize) const
{
    std::vector<UiBuilderLayoutRect> rects;
    const UiBuilderNode* root = FindNode(m_RootId);
    if (!root)
        return rects;
    const Mathematics::Vector2 clampedViewport{std::max(0.0f, viewportSize.x), std::max(0.0f, viewportSize.y)};
    Mathematics::Vector2 rootSize = clampedViewport;
    if (root->Style.Height.IsAuto && !root->ChildIds.empty())
    {
        const Mathematics::Vector2 measured =
            MeasureAutoSize(*this, *root, clampedViewport.x, true, false, 0.0f);
        rootSize.y = std::max(clampedViewport.y, measured.y);
    }
    LayoutSubtree(*root, {0.0f, 0.0f}, rootSize, rects);
    return rects;
}

uint64_t UiBuilderDocument::HitTestPreview(Mathematics::Vector2 point, Mathematics::Vector2 viewportSize) const
{
    const std::vector<UiBuilderLayoutRect> rects = ComputePreviewLayout(viewportSize);
    for (auto reverseIt = rects.rbegin(); reverseIt != rects.rend(); ++reverseIt)
    {
        if (ContainsPoint(*reverseIt, point))
            return reverseIt->NodeId;
    }
    return 0;
}

const char* UiBuilderDocument::WidgetKindDisplayName(UiWidgetKind kind)
{
    switch (kind)
    {
    case UiWidgetKind::Container: return "Container";
    case UiWidgetKind::Panel: return "Panel";
    case UiWidgetKind::Label: return "Label";
    case UiWidgetKind::Button: return "Button";
    case UiWidgetKind::TextInput: return "TextInput";
    case UiWidgetKind::Slider: return "Slider";
    case UiWidgetKind::Toggle: return "Toggle";
    case UiWidgetKind::Image: return "Image";
    case UiWidgetKind::ScrollView: return "ScrollView";
    case UiWidgetKind::ProgressBar: return "ProgressBar";
    }
    return "Container";
}

const char* UiBuilderDocument::WidgetKindXmlTag(UiWidgetKind kind)
{
    switch (kind)
    {
    case UiWidgetKind::Container:
    case UiWidgetKind::Panel:
    case UiWidgetKind::Image: return "UIElement";
    case UiWidgetKind::Label: return "Label";
    case UiWidgetKind::Button: return "Button";
    case UiWidgetKind::TextInput: return "TextField";
    case UiWidgetKind::Slider: return "Slider";
    case UiWidgetKind::Toggle: return "Toggle";
    case UiWidgetKind::ScrollView: return "ScrollView";
    case UiWidgetKind::ProgressBar: return "ProgressBar";
    }
    return "UIElement";
}

std::span<const UiWidgetKind> UiBuilderDocument::AllWidgetKinds()
{
    return kAllWidgetKinds;
}

bool UiBuilderDocument::IsValidElementId(std::string_view elementId)
{
    if (elementId.empty())
        return false;
    const char firstChar = elementId.front();
    if (!IsAsciiLetter(firstChar) && firstChar != '_')
        return false;
    for (const char character : elementId)
    {
        if (!IsAsciiAlphanumeric(character) && character != '_' && character != '-')
            return false;
    }
    return true;
}

UiBuilderDocument::Snapshot UiBuilderDocument::CaptureSnapshot() const
{
    return Snapshot{m_Nodes, m_RootId};
}

void UiBuilderDocument::RestoreSnapshot(const Snapshot& snapshot)
{
    m_Nodes = snapshot.Nodes;
    m_RootId = snapshot.RootId;
    ++m_Version;
}

void UiBuilderDocument::RecordHistory(std::string label, Snapshot before)
{
    if (m_UndoStack.size() >= kMaxHistoryDepth)
        m_UndoStack.erase(m_UndoStack.begin());
    m_UndoStack.push_back(HistoryEntry{std::move(label), std::move(before), CaptureSnapshot()});
    m_RedoStack.clear();
    ++m_Version;
}

std::string UiBuilderDocument::MakeUniqueElementId(UiWidgetKind kind, std::string_view requested)
{
    const std::string_view trimmed = TrimWhitespaceView(requested);
    if (IsValidElementId(trimmed) && !FindNodeByElementId(trimmed))
        return std::string(trimmed);

    const std::string prefix = IsValidElementId(trimmed) ? std::string(trimmed) : SanitizeIdPrefix(kind);
    for (uint64_t suffix = 1; suffix < std::numeric_limits<uint64_t>::max(); ++suffix)
    {
        std::string candidate = prefix + "_" + std::to_string(suffix);
        if (!FindNodeByElementId(candidate))
            return candidate;
    }
    return prefix;
}

void UiBuilderDocument::CollectSubtreeIds(uint64_t nodeId, std::vector<uint64_t>& outIds) const
{
    const UiBuilderNode* node = FindNode(nodeId);
    if (!node)
        return;
    outIds.push_back(nodeId);
    for (const uint64_t childId : node->ChildIds)
        CollectSubtreeIds(childId, outIds);
}

void UiBuilderDocument::AppendXmlNode(std::string& outXml, const UiBuilderNode& node, size_t depth) const
{
    const std::string indent(depth * 2, ' ');
    const char* tagName = WidgetKindXmlTag(node.Kind);
    outXml += indent;
    outXml += '<';
    outXml += tagName;
    outXml += " id=\"";
    outXml += EscapeXml(node.ElementId, XmlEscapeMode::Attribute);
    outXml += '"';

    const std::string exportedClasses = ClassesWithKindMarker(node.Kind, node.Classes);
    if (!exportedClasses.empty())
    {
        outXml += " class=\"";
        outXml += EscapeXml(exportedClasses, XmlEscapeMode::Attribute);
        outXml += '"';
    }
    if (!node.Text.empty())
    {
        outXml += " text=\"";
        outXml += EscapeXml(node.Text, XmlEscapeMode::Attribute);
        outXml += '"';
    }
    if (!node.Placeholder.empty())
    {
        outXml += " placeholder=\"";
        outXml += EscapeXml(node.Placeholder, XmlEscapeMode::Attribute);
        outXml += '"';
    }
    if (node.Kind == UiWidgetKind::Slider || node.Kind == UiWidgetKind::ProgressBar)
    {
        outXml += " value=\"";
        outXml += FormatFixed(static_cast<double>(node.NumericValue), 3);
        outXml += '"';
    }
    if (node.Kind == UiWidgetKind::Toggle)
    {
        outXml += " checked=\"";
        outXml += node.Checked ? "true" : "false";
        outXml += '"';
    }

    if (node.ChildIds.empty())
    {
        outXml += " />\n";
        return;
    }

    outXml += ">\n";
    for (const uint64_t childId : node.ChildIds)
    {
        if (const UiBuilderNode* child = FindNode(childId))
            AppendXmlNode(outXml, *child, depth + 1);
    }
    outXml += indent;
    outXml += "</";
    outXml += tagName;
    outXml += ">\n";
}

void UiBuilderDocument::AppendCssNode(std::string& outCss, const UiBuilderNode& node) const
{
    const UiBuilderStyle& style = node.Style;
    std::vector<std::string> declarations;
    if (style.FlexDirection != UiFlexDirection::Column)
        declarations.push_back(std::string("flex-direction: ") + FlexDirectionToCss(style.FlexDirection) + ";");
    if (style.JustifyContent != UiJustifyContent::FlexStart)
        declarations.push_back(std::string("justify-content: ") + JustifyContentToCss(style.JustifyContent) + ";");
    if (style.AlignItems != UiAlignItems::Stretch)
        declarations.push_back(std::string("align-items: ") + AlignItemsToCss(style.AlignItems) + ";");
    if (style.Gap != 0.0f)
        declarations.push_back("gap: " + FormatPx(style.Gap) + ";");
    if (HasNonZeroEdges(style.Padding))
        declarations.push_back("padding: " + FormatBoxEdges(style.Padding) + ";");
    if (HasNonZeroEdges(style.Margin))
        declarations.push_back("margin: " + FormatBoxEdges(style.Margin) + ";");
    if (!style.Width.IsAuto)
        declarations.push_back("width: " + FormatPx(style.Width.Value) + ";");
    if (!style.Height.IsAuto)
        declarations.push_back("height: " + FormatPx(style.Height.Value) + ";");
    if (style.HasTextColor)
        declarations.push_back("color: " + ColorUtils::FormatHexColor(style.TextColorArgb, ColorUtils::HexColorForm::Argb) +
                               ";");
    if (style.HasBackgroundColor)
        declarations.push_back(
            "background-color: " +
            ColorUtils::FormatHexColor(style.BackgroundColorArgb, ColorUtils::HexColorForm::Argb) + ";");
    if (style.HasFontSize)
        declarations.push_back("font-size: " + FormatPx(style.FontSize) + ";");
    if (style.HasBorderRadius)
        declarations.push_back("border-radius: " + FormatPx(style.BorderRadius) + ";");

    if (!declarations.empty())
    {
        if (!outCss.empty())
            outCss += '\n';
        outCss += '#';
        outCss += node.ElementId;
        outCss += " {\n";
        for (const std::string& decl : declarations)
        {
            outCss += "  ";
            outCss += decl;
            outCss += '\n';
        }
        outCss += "}\n";
    }

    for (const uint64_t childId : node.ChildIds)
    {
        if (const UiBuilderNode* child = FindNode(childId))
            AppendCssNode(outCss, *child);
    }
}

void UiBuilderDocument::LayoutSubtree(const UiBuilderNode& node, Mathematics::Vector2 origin,
                                      Mathematics::Vector2 size, std::vector<UiBuilderLayoutRect>& outRects) const
{
    outRects.push_back(UiBuilderLayoutRect{node.Id, origin, size});
    if (node.ChildIds.empty())
        return;

    const UiBuilderStyle& style = node.Style;
    const bool isRow = style.FlexDirection == UiFlexDirection::Row;
    const float innerX = origin.x + style.Padding.Left;
    const float innerY = origin.y + style.Padding.Top;
    const float innerWidth = std::max(0.0f, size.x - style.Padding.Left - style.Padding.Right);
    const float innerHeight = std::max(0.0f, size.y - style.Padding.Top - style.Padding.Bottom);
    const float mainAvailable = isRow ? innerWidth : innerHeight;
    const float crossAvailable = isRow ? innerHeight : innerWidth;

    std::vector<const UiBuilderNode*> children;
    children.reserve(node.ChildIds.size());
    std::vector<Mathematics::Vector2> childSizes;
    childSizes.reserve(node.ChildIds.size());
    float totalMain = 0.0f;

    for (const uint64_t childId : node.ChildIds)
    {
        const UiBuilderNode* child = FindNode(childId);
        if (!child)
            continue;
        const bool stretchCross = style.AlignItems == UiAlignItems::Stretch;
        const float childAvailCross =
            stretchCross
                ? std::max(0.0f, crossAvailable - (isRow ? (child->Style.Margin.Top + child->Style.Margin.Bottom)
                                                         : (child->Style.Margin.Left + child->Style.Margin.Right)))
                : 0.0f;
        const Mathematics::Vector2 childSize = MeasureAutoSize(
            *this, *child, !isRow ? childAvailCross : innerWidth, !isRow && stretchCross, isRow && stretchCross,
            isRow ? childAvailCross : 0.0f);
        children.push_back(child);
        childSizes.push_back(childSize);
        const float marginMain = isRow ? (child->Style.Margin.Left + child->Style.Margin.Right)
                                       : (child->Style.Margin.Top + child->Style.Margin.Bottom);
        totalMain += (isRow ? childSize.x : childSize.y) + marginMain;
    }

    if (children.empty())
        return;

    const float baseGap = std::max(0.0f, style.Gap);
    const float gapTotal = baseGap * static_cast<float>(children.size() - 1);
    const float freeMain = std::max(0.0f, mainAvailable - totalMain - gapTotal);
    float mainCursor = 0.0f;
    float extraGap = 0.0f;

    switch (style.JustifyContent)
    {
    case UiJustifyContent::FlexStart: break;
    case UiJustifyContent::Center: mainCursor = freeMain * 0.5f; break;
    case UiJustifyContent::FlexEnd: mainCursor = freeMain; break;
    case UiJustifyContent::SpaceBetween:
        if (children.size() > 1)
            extraGap = freeMain / static_cast<float>(children.size() - 1);
        break;
    case UiJustifyContent::SpaceAround:
        extraGap = freeMain / static_cast<float>(children.size());
        mainCursor = extraGap * 0.5f;
        break;
    case UiJustifyContent::SpaceEvenly:
        extraGap = freeMain / static_cast<float>(children.size() + 1);
        mainCursor = extraGap;
        break;
    }

    for (size_t childIndex = 0; childIndex < children.size(); ++childIndex)
    {
        const UiBuilderNode& child = *children[childIndex];
        const Mathematics::Vector2 childSize = childSizes[childIndex];
        const float crossSize = isRow ? childSize.y : childSize.x;
        const float marginCrossBefore = isRow ? child.Style.Margin.Top : child.Style.Margin.Left;
        const float marginCrossAfter = isRow ? child.Style.Margin.Bottom : child.Style.Margin.Right;
        const float freeCross = std::max(0.0f, crossAvailable - crossSize - marginCrossBefore - marginCrossAfter);

        float crossOffset = marginCrossBefore;
        if (style.AlignItems == UiAlignItems::Center)
            crossOffset += freeCross * 0.5f;
        else if (style.AlignItems == UiAlignItems::FlexEnd)
            crossOffset += freeCross;

        const float marginMainBefore = isRow ? child.Style.Margin.Left : child.Style.Margin.Top;
        const float marginMainAfter = isRow ? child.Style.Margin.Right : child.Style.Margin.Bottom;
        const Mathematics::Vector2 childOrigin =
            isRow ? Mathematics::Vector2{innerX + mainCursor + marginMainBefore, innerY + crossOffset}
                  : Mathematics::Vector2{innerX + crossOffset, innerY + mainCursor + marginMainBefore};

        LayoutSubtree(child, childOrigin, childSize, outRects);
        mainCursor += marginMainBefore + (isRow ? childSize.x : childSize.y) + marginMainAfter + baseGap + extraGap;
    }
}

} // namespace GameEngine::Editor
