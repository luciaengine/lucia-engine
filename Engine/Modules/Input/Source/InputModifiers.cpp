#include "Input/InputModifiers.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Input
{

namespace
{

float ApplyAxialDeadZone(float value, float lower, float upper) noexcept
{
    if (!std::isfinite(value))
        return 0.0f;
    const float magnitude = std::fabs(value);
    if (magnitude <= lower)
        return 0.0f;
    const float remapped = Math::Clamp01(Math::InverseLerp(lower, upper, magnitude));
    return value < 0.0f ? -remapped : remapped;
}

} // namespace

DeadZoneModifier::DeadZoneModifier(float lowerThreshold, float upperThreshold, DeadZoneKind kind) noexcept
    : m_LowerThreshold(std::isfinite(lowerThreshold) ? Math::Clamp01(lowerThreshold) : 0.15f)
    , m_UpperThreshold(std::isfinite(upperThreshold) ? Math::Clamp01(upperThreshold) : 1.0f)
    , m_Kind(kind)
{
    if (m_UpperThreshold <= m_LowerThreshold)
        m_UpperThreshold = std::min(1.0f, m_LowerThreshold + 1e-4f);
}

InputValue DeadZoneModifier::Apply(InputValue input, float /*deltaTime*/)
{
    if (m_Kind == DeadZoneKind::Axial)
    {
        return InputValue{Mathematics::Vector2{
            ApplyAxialDeadZone(input.Value.x, m_LowerThreshold, m_UpperThreshold),
            ApplyAxialDeadZone(input.Value.y, m_LowerThreshold, m_UpperThreshold),
        }};
    }

    const float x = std::isfinite(input.Value.x) ? input.Value.x : 0.0f;
    const float y = std::isfinite(input.Value.y) ? input.Value.y : 0.0f;
    const float length = std::sqrt(x * x + y * y);
    if (length <= m_LowerThreshold || length <= 0.0f)
        return InputValue{};

    const float scaledMagnitude = Math::Clamp01(Math::InverseLerp(m_LowerThreshold, m_UpperThreshold, length));
    const float factor = scaledMagnitude / length;
    return InputValue{Mathematics::Vector2{x * factor, y * factor}};
}

ScaleModifier::ScaleModifier(float uniformScale) noexcept
    : m_Scale{uniformScale, uniformScale}
{
}

ScaleModifier::ScaleModifier(Mathematics::Vector2 axisScale) noexcept
    : m_Scale(axisScale)
{
}

InputValue ScaleModifier::Apply(InputValue input, float /*deltaTime*/)
{
    return InputValue{Mathematics::Vector2{input.Value.x * m_Scale.x, input.Value.y * m_Scale.y}};
}

ClampModifier::ClampModifier(float minScalar, float maxScalar) noexcept
    : m_Min{minScalar, minScalar}
    , m_Max{maxScalar, maxScalar}
{
    if (m_Min.x > m_Max.x)
        std::swap(m_Min.x, m_Max.x);
    if (m_Min.y > m_Max.y)
        std::swap(m_Min.y, m_Max.y);
}

ClampModifier::ClampModifier(Mathematics::Vector2 minValue, Mathematics::Vector2 maxValue) noexcept
    : m_Min(minValue)
    , m_Max(maxValue)
{
    if (m_Min.x > m_Max.x)
        std::swap(m_Min.x, m_Max.x);
    if (m_Min.y > m_Max.y)
        std::swap(m_Min.y, m_Max.y);
}

InputValue ClampModifier::Apply(InputValue input, float /*deltaTime*/)
{
    return InputValue{Mathematics::Vector2{
        std::clamp(input.Value.x, m_Min.x, m_Max.x),
        std::clamp(input.Value.y, m_Min.y, m_Max.y),
    }};
}

InvertModifier::InvertModifier(bool invertX, bool invertY) noexcept
    : m_InvertX(invertX)
    , m_InvertY(invertY)
{
}

InputValue InvertModifier::Apply(InputValue input, float /*deltaTime*/)
{
    return InputValue{Mathematics::Vector2{
        m_InvertX ? -input.Value.x : input.Value.x,
        m_InvertY ? -input.Value.y : input.Value.y,
    }};
}

SwizzleModifier::SwizzleModifier(SwizzleOrder order) noexcept
    : m_Order(order)
{
}

InputValue SwizzleModifier::Apply(InputValue input, float /*deltaTime*/)
{
    if (m_Order == SwizzleOrder::YX)
        return InputValue{Mathematics::Vector2{input.Value.y, input.Value.x}};
    return input;
}

SmoothModifier::SmoothModifier(float responseSpeed) noexcept
    : m_ResponseSpeed(std::isfinite(responseSpeed) && responseSpeed > 0.0f ? responseSpeed : 12.0f)
{
}

InputValue SmoothModifier::Apply(InputValue input, float deltaTime)
{
    const float targetX = std::isfinite(input.Value.x) ? input.Value.x : 0.0f;
    const float targetY = std::isfinite(input.Value.y) ? input.Value.y : 0.0f;
    if (!m_Initialized || !std::isfinite(deltaTime) || deltaTime <= 0.0f)
    {
        if (!m_Initialized)
        {
            m_Current = Mathematics::Vector2{targetX, targetY};
            m_Initialized = true;
        }
        return InputValue{m_Current};
    }

    const float alpha = Math::Clamp01(1.0f - std::exp(-m_ResponseSpeed * deltaTime));
    m_Current.x = Math::Lerp(m_Current.x, targetX, alpha);
    m_Current.y = Math::Lerp(m_Current.y, targetY, alpha);
    return InputValue{m_Current};
}

void SmoothModifier::Reset()
{
    m_Current = Mathematics::Vector2{0.0f, 0.0f};
    m_Initialized = false;
}

void InputModifierStack::Add(std::shared_ptr<IInputModifier> modifier)
{
    if (modifier)
        m_Modifiers.push_back(std::move(modifier));
}

void InputModifierStack::Clear()
{
    m_Modifiers.clear();
}

void InputModifierStack::Reset()
{
    for (const auto& modifier : m_Modifiers)
    {
        if (modifier)
            modifier->Reset();
    }
}

InputValue InputModifierStack::Apply(InputValue input, float deltaTime) const
{
    InputValue value = input;
    for (const auto& modifier : m_Modifiers)
    {
        if (modifier)
            value = modifier->Apply(value, deltaTime);
    }
    return value;
}

} // namespace GameEngine::Input
