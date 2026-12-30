#include "Scene/CameraShaker.h"

#include "Mathematics/Interpolation.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace GameEngine::Scene
{
namespace
{

// Smooth deterministic pseudo-noise in [-1, 1] without relying on external PRNG state.
float32 SmoothNoise1D(float32 t)
{
    return std::sin(t * 1.13f) * 0.5f +
           std::sin(t * 2.41f + 1.7f) * 0.3f +
           std::sin(t * 4.87f + 3.1f) * 0.2f;
}

float32 EnvelopeWeight(float32 elapsed, float32 fadeIn, float32 fadeOut)
{
    const float32 total = std::max(0.0f, fadeIn) + std::max(0.0f, fadeOut);
    if (elapsed < 0.0f || (total > 0.0f && elapsed >= total))
        return 0.0f;
    if (fadeIn > 0.0f && elapsed < fadeIn)
        return elapsed / fadeIn;
    if (fadeOut > 0.0f)
        return Math::Clamp01(1.0f - (elapsed - fadeIn) / fadeOut);
    return 1.0f;
}

Mathematics::Quaternion EulerToQuat(const Mathematics::Vector3& eulerRad)
{
    const Mathematics::Quaternion qx = Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(1, 0, 0), eulerRad.x);
    const Mathematics::Quaternion qy = Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0, 1, 0), eulerRad.y);
    const Mathematics::Quaternion qz = Mathematics::Quaternion::FromAxisAngle(Mathematics::Vector3(0, 0, 1), eulerRad.z);
    return (qy * qx * qz).Normalized();
}

} // namespace

ShakeParams ShakeParams::FromPreset(ShakePreset preset)
{
    ShakeParams p{};
    switch (preset)
    {
        case ShakePreset::Bump:
            p.Name = "bump"; p.Strength = 0.4f; p.Roughness = 8.0f; p.FadeInSeconds = 0.02f; p.FadeOutSeconds = 0.25f;
            break;
        case ShakePreset::Explosion:
            p.Name = "explosion"; p.Strength = 1.0f; p.Roughness = 12.0f; p.FadeInSeconds = 0.03f; p.FadeOutSeconds = 1.1f;
            p.PositionInfluence = Mathematics::Vector3(0.35f, 0.35f, 0.15f);
            p.RotationInfluence = Mathematics::Vector3(0.04f, 0.04f, 0.03f);
            break;
        case ShakePreset::Earthquake:
            p.Name = "earthquake"; p.Strength = 0.7f; p.Roughness = 5.0f; p.FadeInSeconds = 0.5f; p.FadeOutSeconds = 2.0f;
            break;
        case ShakePreset::HandHeld:
            p.Name = "handheld"; p.Strength = 0.12f; p.Roughness = 1.8f; p.FadeInSeconds = 0.2f; p.FadeOutSeconds = 1.0f;
            break;
        case ShakePreset::Impact:
            p.Name = "impact"; p.Strength = 0.8f; p.Roughness = 16.0f; p.FadeInSeconds = 0.01f; p.FadeOutSeconds = 0.3f;
            break;
        case ShakePreset::Vibration:
            p.Name = "vibration"; p.Strength = 0.3f; p.Roughness = 24.0f; p.FadeInSeconds = 0.05f; p.FadeOutSeconds = 0.4f;
            break;
    }
    return p;
}

std::string ShakeParams::ToJsonString() const
{
    nlohmann::json doc;
    doc["name"] = Name;
    doc["strength"] = Strength;
    doc["roughness"] = Roughness;
    doc["fadeIn"] = FadeInSeconds;
    doc["fadeOut"] = FadeOutSeconds;
    doc["positionInfluence"] = {PositionInfluence.x, PositionInfluence.y, PositionInfluence.z};
    doc["rotationInfluence"] = {RotationInfluence.x, RotationInfluence.y, RotationInfluence.z};
    doc["is2D"] = Is2D;
    return doc.dump(2);
}

bool ShakeParams::FromJsonString(std::string_view jsonText, ShakeParams& outParams, std::string* outError)
{
    nlohmann::json doc;
    try
    {
        doc = nlohmann::json::parse(jsonText.begin(), jsonText.end());
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = e.what();
        return false;
    }
    if (!doc.is_object())
    {
        if (outError)
            *outError = "Shake preset root must be a JSON object.";
        return false;
    }

    ShakeParams p{};
    p.Name = doc.value("name", std::string{});
    p.Strength = doc.value("strength", 0.5f);
    p.Roughness = doc.value("roughness", 6.0f);
    p.FadeInSeconds = doc.value("fadeIn", 0.05f);
    p.FadeOutSeconds = doc.value("fadeOut", 0.5f);
    p.Is2D = doc.value("is2D", false);
    if (doc.contains("positionInfluence") && doc["positionInfluence"].is_array() && doc["positionInfluence"].size() >= 3)
        p.PositionInfluence = Mathematics::Vector3(doc["positionInfluence"][0], doc["positionInfluence"][1], doc["positionInfluence"][2]);
    if (doc.contains("rotationInfluence") && doc["rotationInfluence"].is_array() && doc["rotationInfluence"].size() >= 3)
        p.RotationInfluence = Mathematics::Vector3(doc["rotationInfluence"][0], doc["rotationInfluence"][1], doc["rotationInfluence"][2]);
    outParams = std::move(p);
    return true;
}

void CameraShaker::TriggerShake(const ShakeParams& params, uint32 seed)
{
    const uint32 s = (seed != 0) ? seed : m_NextSeed++;
    m_Instances.push_back(ShakeInstance{params, 0.0f, static_cast<float32>(s) * 13.37f});
}

void CameraShaker::TriggerPreset(ShakePreset preset, float32 strengthScale, uint32 seed)
{
    ShakeParams p = ShakeParams::FromPreset(preset);
    p.Strength *= strengthScale;
    TriggerShake(p, seed);
}

void CameraShaker::AddTrauma(float32 amount)
{
    m_Trauma = Math::Clamp01(m_Trauma + amount);
}

void CameraShaker::Clear()
{
    m_Instances.clear();
    m_Trauma = 0.0f;
}

ShakeOffset CameraShaker::Update(float32 deltaSeconds)
{
    ShakeOffset out{};
    const float32 dt = std::max(0.0f, deltaSeconds);

    for (auto& inst : m_Instances)
    {
        inst.Elapsed += dt;
        const float32 w = EnvelopeWeight(inst.Elapsed, inst.Params.FadeInSeconds, inst.Params.FadeOutSeconds) *
                          inst.Params.Strength;
        if (w <= 0.0f)
            continue;

        const float32 t = inst.Elapsed * inst.Params.Roughness + inst.SeedOffset;
        const float32 nx = SmoothNoise1D(t + 1.1f);
        const float32 ny = SmoothNoise1D(t + 7.3f);
        const float32 nz = inst.Params.Is2D ? 0.0f : SmoothNoise1D(t + 19.7f);
        const float32 rx = inst.Params.Is2D ? 0.0f : SmoothNoise1D(t + 31.1f);
        const float32 ry = inst.Params.Is2D ? 0.0f : SmoothNoise1D(t + 47.9f);
        const float32 rz = SmoothNoise1D(t + 61.3f);

        out.Position = out.Position + Mathematics::Vector3(
            nx * inst.Params.PositionInfluence.x * w,
            ny * inst.Params.PositionInfluence.y * w,
            nz * inst.Params.PositionInfluence.z * w);
        out.EulerRadians = out.EulerRadians + Mathematics::Vector3(
            rx * inst.Params.RotationInfluence.x * w,
            ry * inst.Params.RotationInfluence.y * w,
            rz * inst.Params.RotationInfluence.z * w);
    }

    std::erase_if(m_Instances, [](const ShakeInstance& inst) {
        return inst.Elapsed >= (std::max(0.0f, inst.Params.FadeInSeconds) + std::max(0.0f, inst.Params.FadeOutSeconds));
    });

    if (m_Trauma > 0.0f)
    {
        m_TraumaTime += dt;
        const float32 shake = m_Trauma * m_Trauma;
        out.Position = out.Position + Mathematics::Vector3(
            SmoothNoise1D(m_TraumaTime * 11.0f + 2.0f) * 0.25f * shake,
            SmoothNoise1D(m_TraumaTime * 11.0f + 9.0f) * 0.25f * shake,
            0.0f);
        out.EulerRadians = out.EulerRadians + Mathematics::Vector3(
            SmoothNoise1D(m_TraumaTime * 13.0f + 15.0f) * 0.03f * shake,
            SmoothNoise1D(m_TraumaTime * 13.0f + 23.0f) * 0.03f * shake,
            SmoothNoise1D(m_TraumaTime * 13.0f + 37.0f) * 0.04f * shake);
        m_Trauma = std::max(0.0f, m_Trauma - m_TraumaDecay * dt);
    }

    out.Rotation = EulerToQuat(out.EulerRadians);
    return out;
}

} // namespace GameEngine::Scene
