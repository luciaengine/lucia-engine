#include "Audio2FaceGizmo.h"

#include "Audio2FaceComponent.h"

#include "Animation/Facial/FacialChannel.h"
#include "Animation/Facial/FacialPose.h"
#include "Components/Rendering/MorphTargetWeights.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "SceneView/SceneViewGizmos.h"
#include "Types/Color.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::Audio2Face
{
namespace
{

using Animation::FacialChannel;
using Editor::SceneTools::DrawCircleInto;
using Editor::SceneTools::GizmoLineBatch;
using Editor::SceneTools::GizmoPoint;
using Editor::SceneTools::GizmoRenderContext;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kReticleThickness = 1.5f;
constexpr float kJawThickness = 2.0f;
constexpr float kEyeRayThickness = 1.8f;
constexpr float kEnergyRingThickness = 1.6f;

bool ResolveWorldPose(const ECS::World& world,
                      ECS::EntityHandle entity,
                      Mathematics::WorldPosition& outPos,
                      Quaternion& outRot,
                      float& outUniformScale)
{
    if (const auto* worldXf = world.GetComponent<Components::WorldTransform>(entity);
        worldXf && worldXf->HoldsPose(world.HasComponent<Components::Transform>(entity)))
    {
        outPos = worldXf->Position;
        const glm::mat3& m = worldXf->Basis.GetGLM();
        const float sx = glm::length(m[0]);
        const float sy = glm::length(m[1]);
        const float sz = glm::length(m[2]);
        outUniformScale = std::max(0.01f, (sx + sy + sz) / 3.0f);
        if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f)
        {
            const glm::mat3 rotMat(m[0] / sx, m[1] / sy, m[2] / sz);
            outRot = Quaternion(glm::normalize(glm::quat_cast(rotMat)));
        }
        else if (const auto* xf = world.GetComponent<Components::Transform>(entity))
        {
            outRot = xf->GetRotation().Normalized();
        }
        return true;
    }

    if (const auto* xf = world.GetComponent<Components::Transform>(entity))
    {
        outPos = xf->Position;
        outRot = xf->GetRotation().Normalized();
        const Vector3 s = xf->GetScale();
        outUniformScale = std::max(0.01f, (std::abs(s.x) + std::abs(s.y) + std::abs(s.z)) / 3.0f);
        return true;
    }

    return false;
}

Vector3 DirectionFromYawPitchDeg(float yawDeg, float pitchDeg)
{
    const float yawRad = Mathematics::ToRadians(std::clamp(yawDeg, -45.0f, 45.0f));
    const float pitchRad = Mathematics::ToRadians(std::clamp(pitchDeg, -45.0f, 45.0f));
    const float cosPitch = std::cos(pitchRad);
    return Vector3(std::sin(yawRad) * cosPitch,
                   std::sin(pitchRad),
                   std::cos(yawRad) * cosPitch);
}

} // namespace

void DrawAudio2FaceGizmo(GizmoRenderContext& context,
                         const ECS::World& world,
                         ECS::EntityHandle entity)
{
    const auto* comp = world.GetComponent<Components::Audio2Face>(entity);
    if (!comp)
        return;

    Mathematics::WorldPosition worldPos{};
    Quaternion rot = Quaternion::Identity();
    float uniformScale = 1.0f;
    if (!ResolveWorldPose(world, entity, worldPos, rot, uniformScale))
        return;

    const GizmoPoint origin = context.ToDrawFrame(worldPos);
    const Vector3 axisX = rot.Rotate(Vector3(1.0f, 0.0f, 0.0f));
    const Vector3 axisY = rot.Rotate(Vector3(0.0f, 1.0f, 0.0f));
    const Vector3 axisZ = rot.Rotate(Vector3(0.0f, 0.0f, 1.0f));

    const auto toWorld = [&](float lx, float ly, float lz) -> GizmoPoint {
        return origin + rot.Rotate(Vector3(lx, ly, lz) * uniformScale);
    };

    // Read live channels from MorphTargetWeights when available, falling back to component readouts.
    float jawOpen = Math::Clamp01(comp->OutJawOpen);
    float mouthFunnel = Math::Clamp01(comp->OutMouthFunnel);
    float mouthSmile = Math::Clamp01(comp->OutSmileAvg);
    float blinkL = Math::Clamp01(comp->OutBlinkAvg);
    float blinkR = Math::Clamp01(comp->OutBlinkAvg);
    if (const auto* morph = world.GetComponent<Components::MorphTargetWeights>(entity);
        morph && morph->weightCount >= Animation::FacialPose::kChannelCount)
    {
        jawOpen = Math::Clamp01(morph->weights[static_cast<size_t>(FacialChannel::JawOpen)]);
        mouthFunnel = Math::Clamp01(morph->weights[static_cast<size_t>(FacialChannel::MouthFunnel)]);
        mouthSmile = 0.5f * (Math::Clamp01(morph->weights[static_cast<size_t>(FacialChannel::MouthSmileLeft)]) +
                             Math::Clamp01(morph->weights[static_cast<size_t>(FacialChannel::MouthSmileRight)]));
        blinkL = Math::Clamp01(morph->weights[static_cast<size_t>(FacialChannel::EyeBlinkLeft)]);
        blinkR = Math::Clamp01(morph->weights[static_cast<size_t>(FacialChannel::EyeBlinkRight)]);
    }

    // 1. 3D Face Framing Reticle (corner brackets + facial contour oval).
    {
        const Color kReticleColor(0.28f, 0.86f, 0.64f, 0.88f);
        GizmoLineBatch batch(context, kReticleColor, kReticleThickness);

        constexpr float kHalfW = 0.145f;
        constexpr float kHalfH = 0.165f;
        constexpr float kBracket = 0.042f;
        constexpr float kFrontZ = 0.115f;

        const std::array<std::pair<float, float>, 4> corners = {{
            {-kHalfW, +kHalfH},
            {+kHalfW, +kHalfH},
            {+kHalfW, -kHalfH},
            {-kHalfW, -kHalfH},
        }};
        for (const auto& [cx, cy] : corners)
        {
            const float sx = (cx < 0.0f) ? 1.0f : -1.0f;
            const float sy = (cy < 0.0f) ? 1.0f : -1.0f;
            const GizmoPoint corner = toWorld(cx, cy, kFrontZ);
            batch.AddLine(corner, toWorld(cx + sx * kBracket, cy, kFrontZ));
            batch.AddLine(corner, toWorld(cx, cy + sy * kBracket, kFrontZ));
            batch.AddLine(corner, toWorld(cx, cy, kFrontZ - 0.032f));
        }

        const GizmoPoint faceCenter = toWorld(0.0f, 0.0f, kFrontZ);
        DrawCircleInto(batch, faceCenter, axisX, 0.118f * uniformScale, axisY, 0.142f * uniformScale, 32);

        // Nose bridge centerline reticle tick.
        batch.AddLine(toWorld(0.0f, 0.045f, kFrontZ + 0.01f), toWorld(0.0f, -0.005f, kFrontZ + 0.022f));
    }

    // 2. Live Jaw-Open Arc Indicator + dynamic mouth aperture ellipse.
    {
        const Color kJawColor(0.96f, 0.56f, 0.36f, 0.95f);
        GizmoLineBatch batch(context, kJawColor, kJawThickness);

        const float mouthHalfW = (0.048f - mouthFunnel * 0.016f + mouthSmile * 0.018f) * uniformScale;
        const float mouthHalfH = (0.008f + jawOpen * 0.034f) * uniformScale;
        const GizmoPoint mouthCenter = toWorld(0.0f, -0.058f - jawOpen * 0.018f, 0.118f);
        DrawCircleInto(batch, mouthCenter, axisX, mouthHalfW, axisY, mouthHalfH, 24);

        // Jaw hinge sweep arc in sagittal (Y-Z) plane showing live opening angle.
        constexpr float kHingeY = -0.015f;
        constexpr float kHingeZ = 0.035f;
        constexpr float kJawRadius = 0.115f;
        const float maxAngleRad = Mathematics::ToRadians(6.0f + jawOpen * 34.0f);
        constexpr int kArcSteps = 10;
        const GizmoPoint hingePt = toWorld(0.0f, kHingeY, kHingeZ);
        GizmoPoint prevArc = toWorld(0.0f, kHingeY - 0.04f, kHingeZ + kJawRadius);
        batch.AddLine(hingePt, prevArc);
        for (int i = 1; i <= kArcSteps; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(kArcSteps);
            const float ang = maxAngleRad * t;
            const float ly = kHingeY - 0.04f - std::sin(ang) * kJawRadius;
            const float lz = kHingeZ + std::cos(ang) * kJawRadius;
            const GizmoPoint nextArc = toWorld(0.0f, ly, lz);
            batch.AddLine(prevArc, nextArc);
            prevArc = nextArc;
        }
        batch.AddLine(hingePt, prevArc);
    }

    // 3. Left & Right Eye Gaze and Micro-Saccade Rays.
    {
        const Color kEyeColor(0.32f, 0.78f, 0.98f, 0.95f);
        GizmoLineBatch batch(context, kEyeColor, kEyeRayThickness);

        const float rayLen = 0.24f * uniformScale;
        const auto drawEyeRay = [&](float eyeLocalX, float yawDeg, float pitchDeg, float blink) {
            const GizmoPoint eyePos = toWorld(eyeLocalX, 0.035f, 0.112f);
            const float irisH = std::max(0.003f, 0.016f * (1.0f - blink)) * uniformScale;
            DrawCircleInto(batch, eyePos, axisX, 0.018f * uniformScale, axisY, irisH, 16);

            const Vector3 localDir = DirectionFromYawPitchDeg(yawDeg, pitchDeg);
            const Vector3 worldDir = rot.Rotate(localDir);
            const GizmoPoint tip = eyePos + worldDir * rayLen;
            batch.AddLine(eyePos, tip);

            // Small gaze target cross at the ray tip.
            const float tick = 0.012f * uniformScale;
            batch.AddLine(tip - axisX * tick, tip + axisX * tick);
            batch.AddLine(tip - axisY * tick, tip + axisY * tick);
        };

        drawEyeRay(-0.045f, comp->OutLeftEyeYaw, comp->OutLeftEyePitch, blinkL);
        drawEyeRay(+0.045f, comp->OutRightEyeYaw, comp->OutRightEyePitch, blinkR);
    }

    // 4. RMS Speech Energy Ring.
    {
        const float energy = Math::Clamp01(comp->OutEnergyRms * std::max(0.1f, comp->Gain));
        const Color kEnergyColor(0.98f, 0.84f, 0.30f, 0.55f + 0.40f * energy);
        GizmoLineBatch batch(context, kEnergyColor, kEnergyRingThickness);

        const GizmoPoint ringCenter = toWorld(0.0f, -0.055f, 0.115f);
        const float baseRadius = (0.145f + energy * 0.115f) * uniformScale;
        DrawCircleInto(batch, ringCenter, axisX, baseRadius, axisY, baseRadius, 32);

        if (energy > 0.05f)
        {
            const float outerRadius = baseRadius + (0.025f + energy * 0.035f) * uniformScale;
            DrawCircleInto(batch, ringCenter, axisX, outerRadius, axisZ, outerRadius * 0.55f, 24);
        }
    }
}

} // namespace GameEngine::Audio2Face
