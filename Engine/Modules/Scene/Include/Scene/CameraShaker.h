#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Scene
{

enum class ShakePreset : uint8
{
    Bump = 0,
    Explosion,
    Earthquake,
    HandHeld,
    Impact,
    Vibration,
};

struct ShakeParams
{
    std::string Name;
    float32 Strength = 0.5f;
    float32 Roughness = 6.0f;
    float32 FadeInSeconds = 0.05f;
    float32 FadeOutSeconds = 0.5f;
    Mathematics::Vector3 PositionInfluence{0.15f, 0.15f, 0.05f};
    Mathematics::Vector3 RotationInfluence{0.02f, 0.02f, 0.015f}; // radians
    bool Is2D = false;

    static ShakeParams FromPreset(ShakePreset preset);
    std::string ToJsonString() const;
    static bool FromJsonString(std::string_view jsonText, ShakeParams& outParams, std::string* outError = nullptr);
};

struct ShakeOffset
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 EulerRadians{};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
};

/// Transform-independent camera shaker accumulating trauma and impulse shakes without mutating the base Transform.
class CameraShaker
{
  public:
    void TriggerShake(const ShakeParams& params, uint32 seed = 0);
    void TriggerPreset(ShakePreset preset, float32 strengthScale = 1.0f, uint32 seed = 0);
    void AddTrauma(float32 amount);
    void SetTraumaDecayRate(float32 perSecond) { m_TraumaDecay = perSecond; }
    void Clear();

    /// Advances all active shakes and returns the combined view-only offset.
    ShakeOffset Update(float32 deltaSeconds);

    float32 Trauma() const { return m_Trauma; }
    size_t ActiveShakeCount() const { return m_Instances.size(); }

  private:
    struct ShakeInstance
    {
        ShakeParams Params;
        float32 Elapsed = 0.0f;
        float32 SeedOffset = 0.0f;
    };

    float32 m_Trauma = 0.0f;
    float32 m_TraumaDecay = 1.2f;
    float32 m_TraumaTime = 0.0f;
    uint32 m_NextSeed = 1;
    std::vector<ShakeInstance> m_Instances;
};

} // namespace GameEngine::Scene
