#pragma once

#include "Mathematics/Vector2.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace GameEngine::Input
{

/// Value flowing through an enhanced input modifier chain (1D actions use X; 2D sticks use X and Y).
struct InputValue
{
    Mathematics::Vector2 Value{0.0f, 0.0f};

    static constexpr InputValue FromScalar(float scalar) noexcept
    {
        return InputValue{Mathematics::Vector2{scalar, 0.0f}};
    }

    constexpr float Scalar() const noexcept { return Value.x; }
};

/// Dead-zone geometry applied by DeadZoneModifier.
enum class DeadZoneKind : std::uint8_t
{
    Axial = 0,
    Radial = 1,
};

/// Axis ordering applied by SwizzleModifier.
enum class SwizzleOrder : std::uint8_t
{
    XY = 0,
    YX = 1,
};

/// Stateful or stateless value transformation stage applied between raw input sampling and trigger evaluation.
class IInputModifier
{
  public:
    virtual ~IInputModifier() = default;
    virtual InputValue Apply(InputValue input, float deltaTime) = 0;
    virtual void Reset() {}
};

/// Suppresses small input noise below `lowerThreshold` and smoothly remaps `[lowerThreshold, upperThreshold]` to `[0, 1]`.
class DeadZoneModifier final : public IInputModifier
{
  public:
    explicit DeadZoneModifier(float lowerThreshold = 0.15f,
                              float upperThreshold = 1.0f,
                              DeadZoneKind kind = DeadZoneKind::Radial) noexcept;

    InputValue Apply(InputValue input, float deltaTime) override;

  private:
    float m_LowerThreshold = 0.15f;
    float m_UpperThreshold = 1.0f;
    DeadZoneKind m_Kind = DeadZoneKind::Radial;
};

/// Multiplies input components by a constant scalar or per-axis factor.
class ScaleModifier final : public IInputModifier
{
  public:
    explicit ScaleModifier(float uniformScale) noexcept;
    explicit ScaleModifier(Mathematics::Vector2 axisScale) noexcept;

    InputValue Apply(InputValue input, float deltaTime) override;

  private:
    Mathematics::Vector2 m_Scale{1.0f, 1.0f};
};

/// Clamps each component independently between `minValue` and `maxValue`.
class ClampModifier final : public IInputModifier
{
  public:
    ClampModifier(float minScalar, float maxScalar) noexcept;
    ClampModifier(Mathematics::Vector2 minValue, Mathematics::Vector2 maxValue) noexcept;

    InputValue Apply(InputValue input, float deltaTime) override;

  private:
    Mathematics::Vector2 m_Min{-1.0f, -1.0f};
    Mathematics::Vector2 m_Max{1.0f, 1.0f};
};

/// Negates the selected input axis components.
class InvertModifier final : public IInputModifier
{
  public:
    explicit InvertModifier(bool invertX = true, bool invertY = false) noexcept;

    InputValue Apply(InputValue input, float deltaTime) override;

  private:
    bool m_InvertX = true;
    bool m_InvertY = false;
};

/// Reorders X and Y components (useful when mapping a vertical axis to a 1D action or rotating sticks).
class SwizzleModifier final : public IInputModifier
{
  public:
    explicit SwizzleModifier(SwizzleOrder order = SwizzleOrder::YX) noexcept;

    InputValue Apply(InputValue input, float deltaTime) override;

  private:
    SwizzleOrder m_Order = SwizzleOrder::YX;
};

/// Frame-rate-independent exponential smoothing filter for analog axes and pointer deltas.
class SmoothModifier final : public IInputModifier
{
  public:
    explicit SmoothModifier(float responseSpeed = 12.0f) noexcept;

    InputValue Apply(InputValue input, float deltaTime) override;
    void Reset() override;

  private:
    float m_ResponseSpeed = 12.0f;
    Mathematics::Vector2 m_Current{0.0f, 0.0f};
    bool m_Initialized = false;
};

/// Ordered pipeline of IInputModifier stages executed sequentially on sampled input values.
class InputModifierStack
{
  public:
    void Add(std::shared_ptr<IInputModifier> modifier);
    void Clear();
    void Reset();
    InputValue Apply(InputValue input, float deltaTime) const;
    std::size_t Size() const noexcept { return m_Modifiers.size(); }
    bool Empty() const noexcept { return m_Modifiers.empty(); }

  private:
    std::vector<std::shared_ptr<IInputModifier>> m_Modifiers;
};

} // namespace GameEngine::Input
