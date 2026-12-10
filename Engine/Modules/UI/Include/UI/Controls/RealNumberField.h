#pragma once

#include "Types/Types.h"
#include "UI/Controls/TextField.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

namespace GameEngine {

namespace RealNumberFieldDetail
{
// Large integers group their digits ("50 000 000"). One switch for every real number field.
inline bool s_BigNumberSpacingEnabled = true;

// The value change of a drag-to-change scrub for a horizontal pointer move: Shift scrubs finer.
float32 DragToChangeDelta(UIElement* element, float32 deltaX);
// True when the primary shortcut modifier is held: a drag-to-change scrub snaps to whole numbers.
bool DragToChangeSnapsToWholeNumbers(UIElement* element);
} // namespace RealNumberFieldDetail

// The significant digits that the display form of T shows: what the type holds.
template <typename T>
inline constexpr int kRealNumberSignificantDigits = std::is_same_v<T, float32> ? 7 : 15;

// Fixed notation with the significant digits of T and at most 6 decimals: the display form.
// A large integer gets thousands separators (50 000 000).
template <typename T>
std::string FormatFixedAdaptive(T v);

// Numeric field for one float32 or float64. The display shows the significant digits of T, or a suffix form ("50.4K")
// when that text overflows the box; editing shows the shortest text that reads back as the same value. Typed text can be
// an expression ("2+2") or have a suffix ("1.5k"). A value at the limits of T is a limit that is off and shows "None".
template <typename T>
class RealNumberField : public TextFieldBase<T>
{
    static_assert(std::is_same_v<T, float32> || std::is_same_v<T, float64>, "a real number field holds float32 or float64");

public:
    using ValueType = T;

    // True for a value at the limits of T: an optional limit that is off.
    static bool IsAtLimit(T value)
    {
        return std::isinf(value) || std::fabs(value) >= std::numeric_limits<T>::max();
    }

    static bool TryParseFloat(const std::string& text, T& outValue);

    static void SetBigNumberSpacingEnabled(bool enabled) { RealNumberFieldDetail::s_BigNumberSpacingEnabled = enabled; }
    static bool IsBigNumberSpacingEnabled() { return RealNumberFieldDetail::s_BigNumberSpacingEnabled; }

    // Force a stable number of digits after the decimal point in both display
    // and edit modes. A negative value restores the adaptive formatter.
    void SetFixedDecimalPlaces(int places)
    {
        m_FixedDecimalPlaces = (places < 0) ? -1 : std::clamp(places, 0, 9);
        this->SetValueWithoutNotify(this->GetValue());
    }

    // Trim trailing zeros after the decimal point. "50.00" -> "50", "50.01" -> "50.01".
    static std::string TrimTrailingZeros(std::string s);

    // The display text of a value at the limits of T.
    static constexpr const char* kNoneText = "None";

    // The value that `text` stands for, such as "None" at the limits or "Auto" at 0. The field
    // shows `text` for the value. Clearing the text or typing `text` commits it, and editing it starts
    // from empty text.
    void SetNoneValue(T value, std::string text)
    {
        m_HasNoneValue = true;
        m_NoneValue = value;
        m_NoneText = std::move(text);
        this->SetEmptyValues(value, value);
        this->SetValueWithoutNotify(this->GetValue());
    }

    // Click-drag the value box to scrub; click without a drag to edit.
    // Matches the graph Variables panel numeric fields. Inspector rows
    // leave this off and scrub from their labels instead.
    void EnableDragToChange();
    bool IsDragToChangeEnabled() const { return m_DragToChangeEnabled; }

    // Clamp user edits (drag scrubs and typed input) to [min, max].
    // Fields are pooled and rebound; every bind must set or clear the range.
    void SetValueRange(T min, T max)
    {
        m_HasValueRange = true;
        m_ValueRangeMin = std::min(min, max);
        m_ValueRangeMax = std::max(min, max);
    }
    void ClearValueRange() { m_HasValueRange = false; }
    bool HasValueRange() const { return m_HasValueRange; }
    T ClampToValueRange(T value) const
    {
        return m_HasValueRange ? std::clamp(value, m_ValueRangeMin, m_ValueRangeMax) : value;
    }

    // Focus hook: switch between compact display and full precision.
    void OnFocusChanged(bool focused) override;
    bool OnChar(unsigned int codepoint) override;
    bool OnKey(int key, int mods, UI::IPlatformApi* platform) override;
    void OnPointerDown(float mouseX, float mouseY,
                       float x, float y, float w, float h,
                       const ResolvedStyle& style,
                       Rendering::Text::FontAtlas* font) override;
    void OnPointerDrag(float mouseX, float mouseY,
                       float x, float y, float w, float h,
                       const ResolvedStyle& style,
                       Rendering::Text::FontAtlas* font) override;
    void OnEvent(UIEvent& e) override;

    // After layout: check if the text overflows the field box and compact if needed.
    void OnPostLayout() override;

    /// The width this field needs to show its widest short form ("-888K" to "-888T") with no cut, in logical px: its
    /// frame, its editor's padding and border from the style, and the text width that OnPostLayout measures. No value
    /// and no layout reach it. Empty with no editor or no font.
    std::optional<float> WidthToShowAnyShortForm();

protected:
    // `inputIdPrefix` names the embedded text input for automation. The input always has the class
    // float-field-input, which the value-box style rules select.
    explicit RealNumberField(const char* inputIdPrefix);

    T ConstrainTypedValue(const T& value) const override
    {
        return IsNoneValue(value) ? value : ClampToValueRange(value);
    }

private:
    bool IsNoneValue(T value) const { return m_HasNoneValue && value == m_NoneValue; }
    bool TryParseNoneWord(const std::string& text, T& outValue) const;

    // Format the value. If compact is true, use suffix notation for large/small values.
    std::string FormatValue(T v, bool compact);
    // The text width of the widest short form at this font, size and letter spacing; kept for the last of them.
    float WidestShortFormWidth(Rendering::Text::FontAtlas& font, float pixelSize, float letterSpacing);

    void BeginDragToChange(float mouseX);
    void UpdateDragToChange(float mouseX);
    void EndDragToChange();
    // Escape or another button during the drag: the value goes back to where
    // the drag started, committed through the same value-changed path.
    void CancelDragToChange();

    bool m_UseCompactFormat = true;
    int m_FixedDecimalPlaces = -1;
    Rendering::Text::FontAtlas* m_ShortFormFont = nullptr;
    float m_ShortFormPixelSize = 0.0f;
    float m_ShortFormLetterSpacing = 0.0f;
    float m_WidestShortFormPx = 0.0f;

    bool m_HasValueRange = false;
    T m_ValueRangeMin = T(0);
    T m_ValueRangeMax = T(0);

    bool m_DragToChangeEnabled = false;
    bool m_DragPending = false;
    bool m_DraggingValue = false;
    bool m_SuppressTextFocus = false;
    bool m_FocusableBeforeDrag = true;
    float m_DragStartX = 0.0f;
    T m_DragStartValue = T(0);
    bool m_HasNoneValue = false;
    T m_NoneValue = T(0);
    std::string m_NoneText;
};

} // namespace GameEngine

#include "UI/Controls/RealNumberField.inl"
