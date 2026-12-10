#pragma once

// The definitions of RealNumberField (RealNumberField.h).

#include "NumericExpression/NumericExpression.h"
#include "Types/FormatNumber.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"
#include "UI/UIEvents.h"
#include "UI/UIManager.h"

#include <cctype>
#include <charconv>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <string_view>

namespace GameEngine {

namespace RealNumberFieldDetail
{
// True when the selection covers the whole text of the editor.
inline bool IsWholeTextSelected(const TextInput& editor)
{
    const int selectionFirst = std::min(editor.GetSelectionStart(), editor.GetSelectionEnd());
    const int selectionLast = std::max(editor.GetSelectionStart(), editor.GetSelectionEnd());
    return selectionFirst == 0 && selectionLast == static_cast<int>(editor.GetValue().size());
}

// A press on a drag-to-change field becomes a scrub past this horizontal distance.
constexpr float kDragToChangeThresholdPx = 4.0f;

// Insert a space every three digits in the integer part, grouping from the
// right once the value reaches five digits (e.g. "10000" -> "10 000",
// "50000000" -> "50 000 000"). Leaves the fractional part, sign, or exponent untouched.
inline std::string InsertThousandsSpaces(const std::string& s)
{
    const std::size_t dot = s.find('.');
    const std::size_t ePos = s.find('e');
    const std::size_t intEnd = std::min(dot, ePos);  // stop before '.' or 'e'
    const std::size_t intLen = (intEnd == std::string::npos) ? s.size() : intEnd;

    // Find where the digits start (skip an optional leading '-' or '+').
    std::size_t start = 0;
    if (intLen > 0 && (s[0] == '-' || s[0] == '+'))
        ++start;

    const int digitCount = static_cast<int>(intLen - start);
    if (digitCount <= 4)
        return s;  // nothing to group

    // Build the integer part from right-to-left, inserting a space every 3 digits.
    std::string grouped;
    grouped.reserve(static_cast<std::size_t>(digitCount) + static_cast<std::size_t>(digitCount) / 3);
    for (int i = digitCount - 1; i >= 0; --i)
    {
        if ((digitCount - 1 - i) % 3 == 0 && i != digitCount - 1)
            grouped += ' ';
        grouped += s[start + i];
    }
    // Reverse to restore left-to-right order.
    std::reverse(grouped.begin(), grouped.end());

    // Prefix with sign (if any), suffix with fractional/exponent tail.
    std::string result;
    result.reserve(s.size() + grouped.size() - static_cast<std::size_t>(digitCount));
    if (start > 0)
        result += s[0];  // sign
    result += grouped;
    if (intEnd != std::string::npos)
        result.append(s, intEnd, s.size() - intEnd);

    return result;
}

// Produce a compact suffix representation at a given decimal precision.
// precision=2 -> "50.43B", precision=1 -> "50.4B", precision=0 -> "50B".
// Returns an empty string if the value is too small for suffix notation.
template <typename T>
std::string CompactSuffixAt(T v, int precision)
{
    const T av = std::abs(v);
    const bool negative = v < T(0);
    const T mag = negative ? av : v;
    if (mag < T(1e3))
        return "";  // too small for suffix

    const struct
    {
        T divisor;
        char suffix;
    } tiers[] = {
        {T(1e12), 'T'},
        {T(1e9), 'B'},
        {T(1e6), 'M'},
        {T(1e3), 'K'},
    };

    for (const auto& tier : tiers)
    {
        if (mag >= tier.divisor)
        {
            const std::string s = FormatFixed(mag / tier.divisor, precision);
            return (negative ? "-" : "") + s + tier.suffix;
        }
    }
    return "";
}

// The shortest text that reads back as the same T: the editing form, never the display rounding. Fixed notation from
// 1e-4 to 1e15, so a value a person types as plain digits (1000000000, 0.0005) keeps plain digits.
template <typename T>
std::string FormatRoundTrip(T v)
{
    constexpr T kSmallestFixed = T(1e-4);
    constexpr T kLargestFixed = T(1e15);
    const T magnitude = std::fabs(v);
    const std::chars_format format = (magnitude >= kSmallestFixed && magnitude < kLargestFixed)
                                         ? std::chars_format::fixed
                                         : std::chars_format::general;
    char text[64];
    const auto result = std::to_chars(text, text + sizeof(text), v, format);
    return std::string(text, result.ptr);
}

// Convert a single suffix character to its multiplier.
// Returns 1.0 if the character is not a recognized suffix.
inline double SuffixToMultiplier(char c)
{
    switch (std::tolower(c))
    {
        case 'k': return 1e3;
        case 'm': return 1e6;
        case 'b': return 1e9;
        case 't': return 1e12;
        default:  return 1.0;
    }
}
} // namespace RealNumberFieldDetail

template <typename T>
std::string FormatFixedAdaptive(T v)
{
    const int kSig = kRealNumberSignificantDigits<T>;
    const double d = static_cast<double>(v);
    const double ad = std::fabs(d);

    if (ad == 0.0)
        return "0";

    // Choose decimal places so we keep ~kSig significant digits but never more
    // than 6 (keeps things tidy) and never fewer than 0.
    const int places = std::clamp(kSig - static_cast<int>(std::floor(std::log10(ad))) - 1, 0, 6);
    std::string s = FormatFixed(d, places);

    // Group the integer part with thousands separators from five digits upward
    // when there is no fractional component.
    const std::size_t dot = s.find('.');
    if (dot == std::string::npos && RealNumberFieldDetail::s_BigNumberSpacingEnabled)
        return RealNumberFieldDetail::InsertThousandsSpaces(s);

    return s;
}

template <typename T>
RealNumberField<T>::RealNumberField(const char* inputIdPrefix)
{
    this->AddClass("float-field");
    // Control styling is a UI module UIStyle asset, shared by every real number field.
    this->RequestSubtreeStyleAssetPath("UI/controls/FloatField.css", "editor");
    this->ConfigureEditorIdentity(inputIdPrefix, "float-field-input");
    if (TextInput* editor = this->GetTextInput())
        editor->AddClass("numeric-field-input");

    this->SetFilterFunction([](const std::string& raw, bool /*isFinal*/)
    {
        return FilterNumericExpressionInput(raw);
    });

    this->SetParseFunction([this](const std::string& textValue, T& out, bool /*isFinal*/)
    {
        return this->TryParseNoneWord(textValue, out) || TryParseFloat(textValue, out);
    });

    // Capture 'this' so the format function can read m_UseCompactFormat.
    this->SetFormatFunction([this](T v)
    {
        return this->FormatValue(v, this->m_UseCompactFormat);
    });

    this->SetEmptyValues(T(0), T(0));
    this->SetValue(T(0));
}

template <typename T>
void RealNumberField<T>::OnFocusChanged(bool focused)
{
    if (m_DragToChangeEnabled && focused && (m_DragPending || m_SuppressTextFocus))
        return;
    if (!focused)
        m_SuppressTextFocus = false;
    TextFieldBase<T>::OnFocusChanged(focused);

    TextInput* editor = this->GetTextInput();
    const bool selectAll = focused && editor && RealNumberFieldDetail::IsWholeTextSelected(*editor);
    // Switch formatting mode and reformat the current value.
    m_UseCompactFormat = !focused;
    this->SetValueWithoutNotify(this->GetValue());
    // The editing text can be longer than the display text that the focus selected: select all of it.
    if (selectAll)
        this->SelectAll();
}

template <typename T>
void RealNumberField<T>::OnPostLayout()
{
    TextFieldBase<T>::OnPostLayout();

    // When focused we always show full precision; nothing to do here.
    if (!m_UseCompactFormat)
        return;

    TextInput* editor = this->GetTextInput();
    if (!editor)
        return;

    UIManager* owner = this->GetOwnerManager();
    if (!owner)
        return;

    // Get the font atlas for text measurement.
    Rendering::Text::FontAtlas* font = owner->GetDefaultFontAtlas();
    if (!font)
        return;

    // Measure against the embedded TextInput, not the outer field. The
    // editor owns the rendered text box and can be narrower than the field
    // container, so using the outer width can choose text that clips the suffix.
    ResolvedStyle style = Field<T>::ComputePointerStyle(owner, editor);
    const float px = std::max(1.0f, style.Visual.FontSize);
    const float lsPx = style.Visual.LetterSpacing; // logical, like px here

    // Available inner width = TextInput layout width minus its horizontal padding.
    float W = editor->GetLayoutWidth();
    float padL = style.Layout.Padding.Left;
    float padR = style.Layout.Padding.Right;
    float availableW = std::max(0.0f, W - (padL + padR));

    // Skip if the field has no width yet (layout not converged).
    if (availableW <= 0.0f)
        return;

    // Try progressively tighter representations:
    // 1. Full precision text
    // 2. Compact with 2 decimal places (50.43B)
    // 3. Compact with 1 decimal place (50.4B)
    // 4. Compact with 0 decimal places (50B)
    const T v = this->GetValue();

    if (IsNoneValue(v) || IsAtLimit(v))
    {
        const std::string none = FormatValue(v, true);
        if (this->GetEditorText() != none)
            this->SetEditorText(none);
        return;
    }

    if (m_FixedDecimalPlaces >= 0)
    {
        const std::string fixed = FormatValue(v, false);
        if (this->GetEditorText() != fixed)
            this->SetEditorText(fixed);
        return;
    }

    // Step 1: full display text (the significant digits of T — the display-mode
    // counterpart of the compact forms, not the focused editing representation)
    const std::string full = FormatFixedAdaptive(v);
    const float fullW = font->MeasureText(full, px, lsPx).metrics.width;
    if (fullW <= availableW)
    {
        if (this->GetEditorText() != full)
            this->SetEditorText(full);
        return;
    }

    // Step 2-4: progressively tighter compact
    constexpr int precisions[] = {2, 1, 0};
    for (const int prec : precisions)
    {
        std::string compact = RealNumberFieldDetail::CompactSuffixAt(v, prec);
        if (compact.empty())
            continue;  // value too small for suffix at this step

        const float compactW = font->MeasureText(compact, px, lsPx).metrics.width;
        if (compactW <= availableW)
        {
            if (this->GetEditorText() != compact)
                this->SetEditorText(compact);
            return;
        }
    }

    // Fallback: use the best-effort compact (0 precision)
    std::string fallback = RealNumberFieldDetail::CompactSuffixAt(v, 0);
    if (!fallback.empty() && this->GetEditorText() != fallback)
        this->SetEditorText(fallback);
}

template <typename T>
std::optional<float> RealNumberField<T>::WidthToShowAnyShortForm()
{
    TextInput* editor = this->GetTextInput();
    UIManager* owner = this->GetOwnerManager();
    if (!editor || !owner)
        return std::nullopt;
    Rendering::Text::FontAtlas* font = owner->GetDefaultFontAtlas();
    if (!font)
        return std::nullopt;

    // OnPostLayout shows a text that is not wider than the editor less its padding. The need adds the editor's border,
    // the field's padding and border and the editor's margins.
    const ResolvedStyle inputStyle = Field<T>::ComputePointerStyle(owner, editor);
    const LayoutInputs& input = inputStyle.Layout;
    const LayoutInputs& field = this->GetResolvedStyle().Layout;
    const float fieldFrame = field.Padding.Left + field.Padding.Right + field.BorderWidth.Left +
                             field.BorderWidth.Right + input.Margin.Left + input.Margin.Right;
    const float inputFrame = input.Padding.Left + input.Padding.Right + input.BorderWidth.Left + input.BorderWidth.Right;
    const float pixelSize = std::max(1.0f, inputStyle.Visual.FontSize);
    const float need =
        fieldFrame + inputFrame + WidestShortFormWidth(*font, pixelSize, inputStyle.Visual.LetterSpacing);
    // A floor of the field or of its editor (a min-width in the sheet) holds at every width.
    const float fieldFloor = field.MinWidth.IsPx() ? field.MinWidth.Value : 0.0f;
    const float inputFloor = input.MinWidth.IsPx() ? input.MinWidth.Value + fieldFrame : 0.0f;
    return std::max({need, fieldFloor, inputFloor});
}

template <typename T>
float RealNumberField<T>::WidestShortFormWidth(Rendering::Text::FontAtlas& font, float pixelSize, float letterSpacing)
{
    if (m_WidestShortFormPx > 0.0f && m_ShortFormFont == &font && m_ShortFormPixelSize == pixelSize &&
        m_ShortFormLetterSpacing == letterSpacing)
        return m_WidestShortFormPx;

    // The widest digit, then the short forms that use it the most: three digits and a sign before each suffix.
    constexpr char kDigits[] = "123456789";
    char widestDigit = '8';
    float widestDigitPx = 0.0f;
    for (const char digit : std::string_view(kDigits))
    {
        const float width = font.MeasureText(std::string(1, digit), pixelSize, letterSpacing).metrics.width;
        if (width > widestDigitPx)
        {
            widestDigitPx = width;
            widestDigit = digit;
        }
    }
    constexpr double kThreeDigits = 111.0;
    constexpr double kSuffixDivisors[] = {1e3, 1e6, 1e9, 1e12};
    const double digit = static_cast<double>(widestDigit - '0');
    float widest = 0.0f;
    for (const double divisor : kSuffixDivisors)
    {
        const std::string form = RealNumberFieldDetail::CompactSuffixAt(T(-digit * kThreeDigits * divisor), 0);
        widest = std::max(widest, font.MeasureText(form, pixelSize, letterSpacing).metrics.width);
    }

    m_ShortFormFont = &font;
    m_ShortFormPixelSize = pixelSize;
    m_ShortFormLetterSpacing = letterSpacing;
    m_WidestShortFormPx = widest;
    return widest;
}

template <typename T>
std::string RealNumberField<T>::TrimTrailingZeros(std::string s)
{
    const std::size_t dot = s.find('.');
    if (dot != std::string::npos)
    {
        std::size_t last = s.find_last_not_of('0');
        if (last == dot)
            --last;  // nothing after the point -> drop it too
        s.erase(last + 1);
    }
    return s;
}

// Format a small magnitude in scientific notation, trimming the redundant
// ".00" when there are no significant fractional digits (e.g. "3e-6" not
// "3.00e-06", but "3.01e-6" keeps its decimals).
namespace RealNumberFieldDetail
{
template <typename T>
std::string FormatScientificTrimmed(T v)
{
    std::ostringstream oss;
    oss << std::scientific << std::setprecision(6) << static_cast<double>(v);
    std::string s = oss.str();

    // Find the 'e' exponent marker (std::scientific uses lower-case 'e').
    const std::size_t ePos = s.find('e');
    if (ePos == std::string::npos)
        return s;

    std::string mantissa = s.substr(0, ePos);
    std::string exponent = s.substr(ePos);  // includes 'e'

    // Trim trailing zeros in the mantissa, then drop a now-pointless decimal point.
    mantissa = RealNumberField<T>::TrimTrailingZeros(mantissa);

    // Normalize the exponent text: "e-06" -> "e-6", "e+03" -> "e3".
    if (exponent.size() >= 2 && (exponent[1] == '+' || exponent[1] == '-'))
    {
        std::string sign(1, exponent[1]);
        int expNum = std::atoi(exponent.c_str() + 2);
        exponent = "e" + sign + std::to_string(expNum);
    }

    return mantissa + exponent;
}
} // namespace RealNumberFieldDetail

template <typename T>
std::string RealNumberField<T>::FormatValue(T v, bool compact)
{
    if (compact && IsNoneValue(v))
        return m_NoneText;
    if (compact && IsAtLimit(v))
        return kNoneText;
    if (!compact && IsNoneValue(v))
        return {};

    if (m_FixedDecimalPlaces >= 0)
    {
        std::ostringstream oss;
        oss.setf(std::ios::fixed, std::ios::floatfield);
        oss.precision(m_FixedDecimalPlaces);
        oss << v;
        return oss.str();
    }

    // Zero is always "0", never scientific/compact, regardless of mode.
    if (v == T(0))
        return "0";

    // Focused (editing): shortest exact round-trip, never the lossy display
    // rounding.
    if (!compact)
        return RealNumberFieldDetail::FormatRoundTrip(v);

    // The suffix form from 1e3 until OnPostLayout picks the text that fits the box. Trailing zeros are
    // trimmed: "50.00K" shows "50K".
    if (std::string suffixed = RealNumberFieldDetail::CompactSuffixAt(v, 2); !suffixed.empty())
        return suffixed;

    // Very small values: trimmed scientific notation.
    if (std::abs(v) < T(1e-3))
        return RealNumberFieldDetail::FormatScientificTrimmed(v);

    // Otherwise: full adaptive-precision fixed text.
    return FormatFixedAdaptive(v);
}

template <typename T>
bool RealNumberField<T>::TryParseNoneWord(const std::string& text, T& outValue) const
{
    if (!m_HasNoneValue || !EqualsIgnoreCase(TrimWhitespaceView(text), m_NoneText))
        return false;
    outValue = m_NoneValue;
    return true;
}

template <typename T>
bool RealNumberField<T>::TryParseFloat(const std::string& text, T& outValue)
{
    double v = 0.0;

    // A plain decimal reads through the strict parser, correctly rounded to a double, so the editing
    // text of a double commits the same double. The expression evaluator can be one unit in the last place off.
    if (ParseStrictDecimal(text, v))
    {
        outValue = static_cast<T>(v);
        return true;
    }

    // Does the input end with a compact suffix (k/M/B/T)?
    // Examples: "1.5k", "2M", "-3.2b", "100T"
    if (!text.empty())
    {
        const char last = text.back();
        if (std::isalpha(static_cast<unsigned char>(last)))
        {
            const double mult = RealNumberFieldDetail::SuffixToMultiplier(last);
            if (mult != 1.0)
            {
                // Strip the suffix and try to parse the numeric prefix.
                std::string prefix = text.substr(0, text.size() - 1);
                if (!prefix.empty())
                {
                    char* end = nullptr;
                    const double num = std::strtod(prefix.c_str(), &end);
                    // A prefix that strtod reads nothing from is not a number.
                    if (end != prefix.c_str())
                    {
                        v = num * mult;
                        outValue = static_cast<T>(v);
                        return true;
                    }
                }
            }
        }
    }

    // Fallback: standard numeric expression evaluation (handles plain numbers,
    // math expressions like "2+2", scientific notation like "1.5e-3", etc.).
    if (!TryEvaluateNumericExpression(text, v))
        return false;
    outValue = static_cast<T>(v);
    return true;
}

template <typename T>
void RealNumberField<T>::EnableDragToChange()
{
    if (m_DragToChangeEnabled)
        return;

    m_DragToChangeEnabled = true;
    this->AddClass("float-field-drag-to-change");

    TextInput* editor = this->GetTextInput();
    if (!editor)
        return;

    editor->RegisterEventHandler(kEventMouseDown, [this, editor](UIEvent& e)
    {
        if (e.Button != 0)
            return;
        // A disabled control never activates: no scrub, and no capture that
        // would swallow the press.
        if (!this->IsEnabled())
            return;
        BeginDragToChange(e.X);
        e.Capture(editor);
        e.Stop();
    });
    editor->RegisterEventHandler(kEventMouseMove, [this](UIEvent& e)
    {
        if (!m_DragPending && !m_DraggingValue)
            return;
        UpdateDragToChange(e.X);
        e.Stop();
    });
    editor->RegisterEventHandler(kEventMouseUp, [this](UIEvent& e)
    {
        if (e.Button != 0 || (!m_DragPending && !m_DraggingValue))
            return;
        EndDragToChange();
        e.Stop();
    });
    editor->RegisterEventHandler(kEventMouseCancel, [this](UIEvent& e)
    {
        if (!m_DragPending && !m_DraggingValue)
            return;
        CancelDragToChange();
        e.Stop();
    });
}

template <typename T>
void RealNumberField<T>::BeginDragToChange(float mouseX)
{
    m_SuppressTextFocus = false;
    m_FocusableBeforeDrag = this->IsFocusable();
    this->SetFocusable(false);
    if (UIManager* owner = this->GetOwnerManager())
        owner->SetFocusById({});
    RealNumberField<T>::OnFocusChanged(false);
    m_DragPending = true;
    m_DraggingValue = false;
    m_DragStartX = mouseX;
    m_DragStartValue = this->GetValue();
}

template <typename T>
void RealNumberField<T>::UpdateDragToChange(float mouseX)
{
    if (!m_DragPending && !m_DraggingValue)
        return;

    const float deltaX = mouseX - m_DragStartX;
    if (!m_DraggingValue && std::fabs(deltaX) <= RealNumberFieldDetail::kDragToChangeThresholdPx)
        return;

    if (!m_DraggingValue)
    {
        m_SuppressTextFocus = true;
        if (UIManager* owner = this->GetOwnerManager())
            owner->LockCapturedPointer();
    }
    m_DraggingValue = true;

    T newValue = m_DragStartValue + static_cast<T>(RealNumberFieldDetail::DragToChangeDelta(this, deltaX));
    if (RealNumberFieldDetail::DragToChangeSnapsToWholeNumbers(this))
        newValue = std::round(newValue);
    this->SetValue(ClampToValueRange(newValue));
    this->NotifyValueChanging();
}

template <typename T>
void RealNumberField<T>::EndDragToChange()
{
    const bool wasDragging = m_DraggingValue;
    m_DragPending = false;
    m_DraggingValue = false;
    if (wasDragging)
    {
        RealNumberField<T>::OnFocusChanged(false);
        m_SuppressTextFocus = false;
        this->NotifyValueChanged();
        this->PostSafeAction([this, focusable = m_FocusableBeforeDrag]()
        {
            this->SetFocusable(focusable);
        });
        return;
    }

    this->SetFocusable(m_FocusableBeforeDrag);
    m_SuppressTextFocus = false;
    RealNumberField<T>::OnFocusChanged(true);
    this->SelectAll();
}

template <typename T>
void RealNumberField<T>::CancelDragToChange()
{
    const bool wasDragging = m_DraggingValue;
    m_DragPending = false;
    m_DraggingValue = false;
    m_SuppressTextFocus = false;
    this->SetFocusable(m_FocusableBeforeDrag);
    if (!wasDragging)
        return;
    this->SetValue(m_DragStartValue);
    RealNumberField<T>::OnFocusChanged(false);
    this->NotifyValueChanged();
}

template <typename T>
bool RealNumberField<T>::OnChar(unsigned int codepoint)
{
    if (m_DragToChangeEnabled && m_SuppressTextFocus)
        return false;
    return TextFieldBase<T>::OnChar(codepoint);
}

template <typename T>
bool RealNumberField<T>::OnKey(int key, int mods, UI::IPlatformApi* platform)
{
    if (m_DragToChangeEnabled && m_SuppressTextFocus)
        return false;
    return TextFieldBase<T>::OnKey(key, mods, platform);
}

template <typename T>
void RealNumberField<T>::OnPointerDown(float mouseX, float mouseY,
                                       float x, float y, float w, float h,
                                       const ResolvedStyle& style,
                                       Rendering::Text::FontAtlas* font)
{
    if (m_DragToChangeEnabled)
    {
        BeginDragToChange(mouseX);
        return;
    }
    TextFieldBase<T>::OnPointerDown(mouseX, mouseY, x, y, w, h, style, font);
}

template <typename T>
void RealNumberField<T>::OnPointerDrag(float mouseX, float mouseY,
                                       float x, float y, float w, float h,
                                       const ResolvedStyle& style,
                                       Rendering::Text::FontAtlas* font)
{
    if (m_DragToChangeEnabled)
    {
        UpdateDragToChange(mouseX);
        return;
    }
    TextFieldBase<T>::OnPointerDrag(mouseX, mouseY, x, y, w, h, style, font);
}

template <typename T>
void RealNumberField<T>::OnEvent(UIEvent& e)
{
    Field<T>::OnEvent(e);
    if (m_DragToChangeEnabled && e.Id == kEventMouseUp && (m_DragPending || m_DraggingValue))
    {
        EndDragToChange();
        e.Stop();
    }
}

} // namespace GameEngine
