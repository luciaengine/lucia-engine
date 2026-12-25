#include "GaussianSplatting/SplatSdfEditor.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::GaussianSplatting
{
namespace
{

constexpr float32 kShC0 = 0.28209479177387814f;

} // namespace

float32 EvaluateSplatSdfDistance(const SplatSdfEdit& edit,
                                 const Mathematics::Vector3& worldPoint)
{
    const Mathematics::Quaternion invRot = edit.Rotation.Normalized().Conjugated();
    const Mathematics::Vector3 local = invRot.Rotate(worldPoint - edit.Center);

    switch (edit.Shape)
    {
    case SplatSdfShape::Sphere:
    {
        const float32 radius = std::max(edit.HalfExtents.x, 0.0f);
        return local.Length() - radius;
    }
    case SplatSdfShape::Box:
    {
        const float32 hx = std::max(edit.HalfExtents.x, 0.0f);
        const float32 hy = std::max(edit.HalfExtents.y, 0.0f);
        const float32 hz = std::max(edit.HalfExtents.z, 0.0f);
        const float32 qx = std::fabs(local.x) - hx;
        const float32 qy = std::fabs(local.y) - hy;
        const float32 qz = std::fabs(local.z) - hz;
        const Mathematics::Vector3 outside{
            std::max(qx, 0.0f),
            std::max(qy, 0.0f),
            std::max(qz, 0.0f)};
        const float32 inside = std::min(std::max({qx, qy, qz}), 0.0f);
        return outside.Length() + inside;
    }
    case SplatSdfShape::Capsule:
    {
        const float32 radius = std::max(edit.HalfExtents.x, 0.0f);
        const float32 halfHeight = std::max(edit.HalfExtents.y, 0.0f);
        const float32 clampedY = std::clamp(local.y, -halfHeight, halfHeight);
        const Mathematics::Vector3 delta{local.x, local.y - clampedY, local.z};
        return delta.Length() - radius;
    }
    case SplatSdfShape::Plane:
        return local.y;
    }

    return 0.0f;
}

float32 EvaluateSplatSdfInfluence(const SplatSdfEdit& edit,
                                  const Mathematics::Vector3& worldPoint)
{
    if (!edit.Enabled)
        return 0.0f;

    float32 distance = EvaluateSplatSdfDistance(edit, worldPoint);
    if ((edit.Flags & kSplatSdfFlagInvert) != 0u)
        distance = -distance;

    if (distance <= 0.0f)
        return 1.0f;
    if (edit.BlendRadius <= 1.0e-6f || distance >= edit.BlendRadius)
        return 0.0f;

    return 1.0f - Math::SmoothStep(0.0f, edit.BlendRadius, distance);
}

SplatCloud ApplySplatSdfEdits(const SplatCloud& source,
                              std::span<const SplatSdfEdit> edits,
                              float32 deleteOpacityCutoff,
                              SplatSdfApplyStats* outStats)
{
    SplatSdfApplyStats stats{};
    stats.InputSplatCount = static_cast<uint32>(source.Size());

    SplatCloud result;
    result.ShDegree = source.ShDegree;
    result.Splats.reserve(source.Splats.size());

    const float32 cutoff = std::max(deleteOpacityCutoff, 0.0f);

    for (const SplatGaussian& input : source.Splats)
    {
        SplatGaussian current = input;
        bool wasAffected = false;
        bool wasRecolored = false;
        bool wasOffset = false;

        for (const SplatSdfEdit& edit : edits)
        {
            if (!edit.Enabled)
                continue;

            const float32 influence = EvaluateSplatSdfInfluence(edit, current.Position);
            if (influence <= 0.0f)
                continue;

            wasAffected = true;

            // 1. Recolor RGB in linear space weighted by RecolorRgba.w * influence.
            const float32 recolorAlpha = Math::Clamp01(edit.RecolorRgba.w * influence);
            if (recolorAlpha > 0.0f)
            {
                const float32 curR = std::max(0.0f, 0.5f + current.ShDc.x * kShC0);
                const float32 curG = std::max(0.0f, 0.5f + current.ShDc.y * kShC0);
                const float32 curB = std::max(0.0f, 0.5f + current.ShDc.z * kShC0);
                const float32 newR = Math::Lerp(curR, std::max(0.0f, edit.RecolorRgba.x), recolorAlpha);
                const float32 newG = Math::Lerp(curG, std::max(0.0f, edit.RecolorRgba.y), recolorAlpha);
                const float32 newB = Math::Lerp(curB, std::max(0.0f, edit.RecolorRgba.z), recolorAlpha);
                current.ShDc = Mathematics::Vector3{
                    (newR - 0.5f) / kShC0,
                    (newG - 0.5f) / kShC0,
                    (newB - 0.5f) / kShC0};

                if (result.ShDegree > 0u)
                {
                    const float32 keepSh = 1.0f - recolorAlpha;
                    for (float32& coeff : current.ShRest)
                        coeff *= keepSh;
                }
                wasRecolored = true;
            }

            // 2. Multiplicative delete / mask opacity attenuation.
            const float32 deleteWeight = Math::Clamp01(edit.DeleteInfluence * influence);
            if (deleteWeight > 0.0f)
            {
                current.Opacity = Math::Clamp01(current.Opacity * (1.0f - deleteWeight));
            }

            // 3. Position offset weighted by influence (observed by subsequent edits in stack).
            if (edit.Offset.LengthSquared() > 0.0f)
            {
                current.Position = current.Position + edit.Offset * influence;
                wasOffset = true;
            }
        }

        if (wasAffected)
            ++stats.AffectedSplatCount;
        if (wasRecolored)
            ++stats.RecoloredSplatCount;
        if (wasOffset)
            ++stats.OffsetSplatCount;

        if (current.Opacity <= cutoff)
        {
            ++stats.DeletedSplatCount;
            continue;
        }

        result.Splats.push_back(current);
    }

    stats.OutputSplatCount = static_cast<uint32>(result.Size());
    result.RecomputeBounds();

    if (outStats)
        *outStats = stats;
    return result;
}

std::vector<PackedSplatSdfEditTexels> PackSplatSdfEditsForGpu(
    std::span<const SplatSdfEdit> edits,
    bool skipDisabled)
{
    std::vector<PackedSplatSdfEditTexels> packed;
    packed.reserve(edits.size());

    for (const SplatSdfEdit& edit : edits)
    {
        if (skipDisabled && !edit.Enabled)
            continue;

        const glm::quat q = edit.Rotation.Normalized().GetGLM();
        const uint32 shapeBits = (static_cast<uint32>(edit.Shape) & 0xFFu) | (edit.Flags << 8u);

        PackedSplatSdfEditTexels record{};
        record.CenterAndShape = Mathematics::Vector4{
            edit.Center.x, edit.Center.y, edit.Center.z, static_cast<float32>(shapeBits)};
        record.RotationXyzw = Mathematics::Vector4{q.x, q.y, q.z, q.w};
        record.ExtentsAndBlend = Mathematics::Vector4{
            std::max(edit.HalfExtents.x, 0.0f),
            std::max(edit.HalfExtents.y, 0.0f),
            std::max(edit.HalfExtents.z, 0.0f),
            std::max(edit.BlendRadius, 0.0f)};
        record.RecolorRgba = Mathematics::Vector4{
            edit.RecolorRgba.x,
            edit.RecolorRgba.y,
            edit.RecolorRgba.z,
            Math::Clamp01(edit.RecolorRgba.w)};
        record.OffsetAndDelete = Mathematics::Vector4{
            edit.Offset.x,
            edit.Offset.y,
            edit.Offset.z,
            Math::Clamp01(edit.DeleteInfluence)};
        packed.push_back(record);
    }

    return packed;
}

std::vector<Mathematics::Vector4> PackSplatSdfEditsAsTexelBuffer(
    std::span<const SplatSdfEdit> edits,
    bool skipDisabled)
{
    const std::vector<PackedSplatSdfEditTexels> records = PackSplatSdfEditsForGpu(edits, skipDisabled);
    std::vector<Mathematics::Vector4> texels;
    texels.reserve(records.size() * kPackedSplatSdfTexelsPerEdit);

    for (const PackedSplatSdfEditTexels& rec : records)
    {
        texels.push_back(rec.CenterAndShape);
        texels.push_back(rec.RotationXyzw);
        texels.push_back(rec.ExtentsAndBlend);
        texels.push_back(rec.RecolorRgba);
        texels.push_back(rec.OffsetAndDelete);
    }

    return texels;
}

SplatSdfEdit UnpackSplatSdfEditFromGpu(const PackedSplatSdfEditTexels& packed)
{
    SplatSdfEdit edit;
    edit.Enabled = true;
    edit.Center = Mathematics::Vector3{
        packed.CenterAndShape.x, packed.CenterAndShape.y, packed.CenterAndShape.z};
    const uint32 packedBits = static_cast<uint32>(std::max(0.0f, std::round(packed.CenterAndShape.w)));
    edit.Shape = static_cast<SplatSdfShape>(packedBits & 0xFFu);
    edit.Flags = packedBits >> 8u;
    edit.Rotation = Mathematics::Quaternion(
        packed.RotationXyzw.w, packed.RotationXyzw.x, packed.RotationXyzw.y, packed.RotationXyzw.z).Normalized();
    edit.HalfExtents = Mathematics::Vector3{
        packed.ExtentsAndBlend.x, packed.ExtentsAndBlend.y, packed.ExtentsAndBlend.z};
    edit.BlendRadius = packed.ExtentsAndBlend.w;
    edit.RecolorRgba = packed.RecolorRgba;
    edit.Offset = Mathematics::Vector3{
        packed.OffsetAndDelete.x, packed.OffsetAndDelete.y, packed.OffsetAndDelete.z};
    edit.DeleteInfluence = packed.OffsetAndDelete.w;
    return edit;
}

} // namespace GameEngine::GaussianSplatting
