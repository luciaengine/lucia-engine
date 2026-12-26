#include "SdfScene.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

bool IsPrimitiveOpcode(SdfOpcode opcode)
{
    return opcode == SdfOpcode::Sphere ||
           opcode == SdfOpcode::Box ||
           opcode == SdfOpcode::Capsule ||
           opcode == SdfOpcode::Torus;
}

bool IsBinaryCsgOpcode(SdfOpcode opcode)
{
    return opcode == SdfOpcode::Union ||
           opcode == SdfOpcode::Subtract ||
           opcode == SdfOpcode::Intersect ||
           opcode == SdfOpcode::SmoothUnion;
}

float EvaluatePrimitive(const SdfRecord& record, const Mathematics::Vector3& p)
{
    switch (record.Opcode)
    {
    case SdfOpcode::Sphere:
    {
        const float radius = std::max(record.Params[0], 0.0f);
        return p.Length() - radius;
    }
    case SdfOpcode::Box:
    {
        const Mathematics::Vector3 halfExtents(
            std::max(record.Params[0], 0.0f),
            std::max(record.Params[1], 0.0f),
            std::max(record.Params[2], 0.0f));
        const Mathematics::Vector3 q = AbsVec3(p) - halfExtents;
        const float outside = MaxVec3(q, Mathematics::Vector3(0.0f, 0.0f, 0.0f)).Length();
        const float inside = std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
        return outside + inside;
    }
    case SdfOpcode::Capsule:
    {
        const float halfHeight = std::max(record.Params[0], 0.0f);
        const float radius = std::max(record.Params[1], 0.0f);
        const float clampedY = std::clamp(p.y, -halfHeight, halfHeight);
        return Mathematics::Vector3(p.x, p.y - clampedY, p.z).Length() - radius;
    }
    case SdfOpcode::Torus:
    {
        const float majorR = std::max(record.Params[0], 0.0f);
        const float minorR = std::max(record.Params[1], 0.0f);
        const float radialXZ = std::sqrt(p.x * p.x + p.z * p.z) - majorR;
        return std::sqrt(radialXZ * radialXZ + p.y * p.y) - minorR;
    }
    default:
        return 1.0e6f;
    }
}

SdfEvalResult CombineCsg(SdfOpcode opcode, float smoothK, const SdfEvalResult& a, const SdfEvalResult& b)
{
    switch (opcode)
    {
    case SdfOpcode::Union:
        return (a.Distance <= b.Distance) ? a : b;
    case SdfOpcode::Subtract:
    {
        const float negB = -b.Distance;
        if (negB > a.Distance)
            return {negB, b.MaterialId};
        return a;
    }
    case SdfOpcode::Intersect:
        return (a.Distance >= b.Distance) ? a : b;
    case SdfOpcode::SmoothUnion:
    {
        float blend = 0.0f;
        const float d = SmoothMinPolyBlend(a.Distance, b.Distance, std::max(smoothK, 0.0f), blend);
        return {d, (blend >= 0.5f) ? a.MaterialId : b.MaterialId};
    }
    default:
        return a;
    }
}

struct EvalFrame
{
    SdfOpcode Opcode = SdfOpcode::Union;
    std::uint32_t EndIndex = 0;
    float SmoothK = 0.0f;
    std::uint16_t PrevMaterial = 0;
    std::uint16_t TagMaterial = 0;
    bool HasTagOverride = false;
    bool HasFirstValue = false;
    SdfEvalResult FirstValue{};
    Mathematics::Vector3 PrevPoint{};
    float PrevScale = 1.0f;
};

Mathematics::Vector3 RotateByRawQuat(const float q[4], const Mathematics::Vector3& v)
{
    // Quaternion stored as (w, x, y, z).
    const Mathematics::Vector3 u(q[1], q[2], q[3]);
    const float w = q[0];
    const Mathematics::Vector3 uv = Mathematics::Vector3::Cross(u, v);
    const Mathematics::Vector3 uuv = Mathematics::Vector3::Cross(u, uv);
    return v + (uv * w + uuv) * 2.0f;
}

} // namespace

const char* SdfOpcodeLabel(SdfOpcode opcode)
{
    switch (opcode)
    {
    case SdfOpcode::Sphere: return "Sphere";
    case SdfOpcode::Box: return "Box";
    case SdfOpcode::Capsule: return "Capsule";
    case SdfOpcode::Torus: return "Torus";
    case SdfOpcode::Union: return "Union";
    case SdfOpcode::Subtract: return "Subtract";
    case SdfOpcode::Intersect: return "Intersect";
    case SdfOpcode::SmoothUnion: return "SmoothUnion";
    case SdfOpcode::Transform: return "Transform";
    case SdfOpcode::MaterialTag: return "MaterialTag";
    }
    return "Unknown";
}

bool SdfProgram::IsValid() const
{
    if (Records.empty())
        return false;
    const std::uint32_t total = static_cast<std::uint32_t>(Records.size());
    for (std::uint32_t i = 0; i < total; ++i)
    {
        const SdfRecord& rec = Records[i];
        if (rec.EndIndex <= i || rec.EndIndex > total)
            return false;
        if (IsPrimitiveOpcode(rec.Opcode) && rec.EndIndex != i + 1u)
            return false;
    }
    return true;
}

void SdfProgram::Finalize()
{
    const std::uint32_t total = static_cast<std::uint32_t>(Records.size());
    for (std::uint32_t i = 0; i < total; ++i)
    {
        if (IsPrimitiveOpcode(Records[i].Opcode))
            Records[i].EndIndex = i + 1u;
        else if (Records[i].EndIndex <= i || Records[i].EndIndex > total)
            Records[i].EndIndex = total;
    }
}

SdfSceneBuilder& SdfSceneBuilder::Sphere(float radius, std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Sphere;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(radius, 0.0f);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::Box(const Mathematics::Vector3& halfExtents, std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Box;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(halfExtents.x, 0.0f);
    rec.Params[1] = std::max(halfExtents.y, 0.0f);
    rec.Params[2] = std::max(halfExtents.z, 0.0f);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::Capsule(float halfHeight, float radius, std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Capsule;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(halfHeight, 0.0f);
    rec.Params[1] = std::max(radius, 0.0f);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::Torus(float majorRadius, float minorRadius, std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Torus;
    rec.MaterialId = materialId;
    rec.Params[0] = std::max(majorRadius, 0.0f);
    rec.Params[1] = std::max(minorRadius, 0.0f);
    rec.EndIndex = static_cast<std::uint32_t>(m_Program.Records.size()) + 1u;
    m_Program.Records.push_back(rec);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::BeginScope(SdfRecord record)
{
    const std::uint32_t index = static_cast<std::uint32_t>(m_Program.Records.size());
    record.EndIndex = index + 1u;
    m_Program.Records.push_back(record);
    m_OpenScopes.push_back(index);
    return *this;
}

SdfSceneBuilder& SdfSceneBuilder::BeginUnion()
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Union;
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginSubtract()
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Subtract;
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginIntersect()
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Intersect;
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginSmoothUnion(float blendRadiusK)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::SmoothUnion;
    rec.Params[0] = std::max(blendRadiusK, 0.0f);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginTransform(const Mathematics::Vector3& translation,
                                                 const Mathematics::Quaternion& rotation,
                                                 float uniformScale)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::Transform;
    const float safeScale = std::max(SanitizeFloat(uniformScale, 1.0f), 1.0e-4f);
    rec.Params[0] = SanitizeFloat(translation.x, 0.0f);
    rec.Params[1] = SanitizeFloat(translation.y, 0.0f);
    rec.Params[2] = SanitizeFloat(translation.z, 0.0f);
    rec.Params[3] = safeScale;
    const Mathematics::Quaternion invQ = rotation.Normalized().Conjugated();
    const glm::quat& gq = invQ.GetGLM();
    rec.InvQuat[0] = gq.w;
    rec.InvQuat[1] = gq.x;
    rec.InvQuat[2] = gq.y;
    rec.InvQuat[3] = gq.z;
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::BeginMaterialTag(std::uint16_t materialId)
{
    SdfRecord rec;
    rec.Opcode = SdfOpcode::MaterialTag;
    rec.MaterialId = materialId;
    rec.Params[0] = static_cast<float>(materialId);
    return BeginScope(rec);
}

SdfSceneBuilder& SdfSceneBuilder::End()
{
    if (!m_OpenScopes.empty())
    {
        const std::uint32_t openIndex = m_OpenScopes.back();
        m_OpenScopes.pop_back();
        m_Program.Records[openIndex].EndIndex = static_cast<std::uint32_t>(m_Program.Records.size());
    }
    return *this;
}

SdfProgram SdfSceneBuilder::Build()
{
    while (!m_OpenScopes.empty())
        End();
    m_Program.Finalize();
    return m_Program;
}

void SdfTraceSettings::Sanitize()
{
    MaxSteps = std::clamp(MaxSteps, 8u, 512u);
    MaxDistance = ClampFloat(MaxDistance, 1.0f, 512.0f);
    HitEpsilon = ClampFloat(HitEpsilon, 1.0e-5f, 0.1f);
    NormalEpsilon = ClampFloat(NormalEpsilon, 1.0e-5f, 0.1f);
    SmoothBlendK = ClampFloat(SmoothBlendK, 0.0f, 2.0f);
    Scale = ClampFloat(Scale, 0.25f, 4.0f);
}

SdfEvalResult EvaluateSdfProgram(const SdfProgram& program, const Mathematics::Vector3& point)
{
    if (program.Records.empty())
        return {1.0e6f, 0};

    EvalFrame stack[kMaxSdfEvalDepth];
    std::uint32_t stackSize = 0;

    Mathematics::Vector3 localPoint = point;
    float currentScale = 1.0f;
    std::uint16_t activeMaterial = 0;
    bool hasMaterialOverride = false;
    SdfEvalResult lastResult{1.0e6f, 0};
    bool hasLastResult = false;

    const std::uint32_t total = static_cast<std::uint32_t>(program.Records.size());
    std::uint32_t index = 0;

    auto feedResultToTop = [&](SdfEvalResult value) {
        if (stackSize == 0)
        {
            lastResult = value;
            hasLastResult = true;
            return;
        }
        EvalFrame& top = stack[stackSize - 1];
        if (IsBinaryCsgOpcode(top.Opcode))
        {
            if (!top.HasFirstValue)
            {
                top.FirstValue = value;
                top.HasFirstValue = true;
            }
            else
            {
                top.FirstValue = CombineCsg(top.Opcode, top.SmoothK, top.FirstValue, value);
            }
        }
        else if (top.Opcode == SdfOpcode::MaterialTag)
        {
            value.MaterialId = top.TagMaterial;
            top.FirstValue = value;
            top.HasFirstValue = true;
        }
        else if (top.Opcode == SdfOpcode::Transform)
        {
            top.FirstValue = value;
            top.HasFirstValue = true;
        }
    };

    auto popFinishedFrames = [&](std::uint32_t nextIndex) {
        while (stackSize > 0 && nextIndex >= stack[stackSize - 1].EndIndex)
        {
            const EvalFrame completed = stack[stackSize - 1];
            --stackSize;

            if (completed.Opcode == SdfOpcode::Transform)
            {
                localPoint = completed.PrevPoint;
                currentScale = completed.PrevScale;
            }
            else if (completed.Opcode == SdfOpcode::MaterialTag)
            {
                activeMaterial = completed.PrevMaterial;
                hasMaterialOverride = completed.HasTagOverride;
            }

            if (completed.HasFirstValue)
            {
                SdfEvalResult folded = completed.FirstValue;
                if (completed.Opcode == SdfOpcode::MaterialTag)
                    folded.MaterialId = completed.TagMaterial;
                feedResultToTop(folded);
            }
        }
    };

    while (index < total)
    {
        const SdfRecord& rec = program.Records[index];
        if (IsPrimitiveOpcode(rec.Opcode))
        {
            const float localDist = EvaluatePrimitive(rec, localPoint);
            const std::uint16_t matId = hasMaterialOverride ? activeMaterial : rec.MaterialId;
            feedResultToTop({localDist * currentScale, matId});
            ++index;
            popFinishedFrames(index);
        }
        else if (rec.Opcode == SdfOpcode::Transform)
        {
            const std::uint32_t safeEnd = (rec.EndIndex > index && rec.EndIndex <= total) ? rec.EndIndex : (index + 1u);
            if (stackSize < kMaxSdfEvalDepth)
            {
                EvalFrame frame;
                frame.Opcode = SdfOpcode::Transform;
                frame.EndIndex = safeEnd;
                frame.PrevPoint = localPoint;
                frame.PrevScale = currentScale;
                stack[stackSize++] = frame;

                const Mathematics::Vector3 translation(rec.Params[0], rec.Params[1], rec.Params[2]);
                const float invScale = 1.0f / std::max(rec.Params[3], 1.0e-4f);
                localPoint = RotateByRawQuat(rec.InvQuat, localPoint - translation) * invScale;
                currentScale *= std::max(rec.Params[3], 1.0e-4f);
                ++index;
                popFinishedFrames(index);
            }
            else
            {
                index = safeEnd;
                popFinishedFrames(index);
            }
        }
        else if (rec.Opcode == SdfOpcode::MaterialTag)
        {
            const std::uint32_t safeEnd = (rec.EndIndex > index && rec.EndIndex <= total) ? rec.EndIndex : (index + 1u);
            if (stackSize < kMaxSdfEvalDepth)
            {
                EvalFrame frame;
                frame.Opcode = SdfOpcode::MaterialTag;
                frame.EndIndex = safeEnd;
                frame.PrevMaterial = activeMaterial;
                frame.TagMaterial = rec.MaterialId;
                frame.HasTagOverride = hasMaterialOverride;
                stack[stackSize++] = frame;

                activeMaterial = rec.MaterialId;
                hasMaterialOverride = true;
                ++index;
                popFinishedFrames(index);
            }
            else
            {
                index = safeEnd;
                popFinishedFrames(index);
            }
        }
        else if (IsBinaryCsgOpcode(rec.Opcode))
        {
            const std::uint32_t safeEnd = (rec.EndIndex > index && rec.EndIndex <= total) ? rec.EndIndex : (index + 1u);
            if (stackSize < kMaxSdfEvalDepth)
            {
                EvalFrame frame;
                frame.Opcode = rec.Opcode;
                frame.EndIndex = safeEnd;
                frame.SmoothK = rec.Params[0];
                stack[stackSize++] = frame;
                ++index;
                popFinishedFrames(index);
            }
            else
            {
                index = safeEnd;
                popFinishedFrames(index);
            }
        }
        else
        {
            ++index;
            popFinishedFrames(index);
        }
    }

    popFinishedFrames(total);
    return hasLastResult ? lastResult : SdfEvalResult{1.0e6f, 0};
}

Mathematics::Vector3 EstimateSdfNormal(const SdfProgram& program,
                                       const Mathematics::Vector3& point,
                                       float epsilon)
{
    const float h = std::max(SanitizeFloat(epsilon, 1.0e-3f), 1.0e-5f);
    const float dx = EvaluateSdfProgram(program, Mathematics::Vector3(point.x + h, point.y, point.z)).Distance -
                     EvaluateSdfProgram(program, Mathematics::Vector3(point.x - h, point.y, point.z)).Distance;
    const float dy = EvaluateSdfProgram(program, Mathematics::Vector3(point.x, point.y + h, point.z)).Distance -
                     EvaluateSdfProgram(program, Mathematics::Vector3(point.x, point.y - h, point.z)).Distance;
    const float dz = EvaluateSdfProgram(program, Mathematics::Vector3(point.x, point.y, point.z + h)).Distance -
                     EvaluateSdfProgram(program, Mathematics::Vector3(point.x, point.y, point.z - h)).Distance;
    return SafeNormalize(Mathematics::Vector3(dx, dy, dz), Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

SdfRayHit SphereTraceSdf(const SdfProgram& program,
                         const Mathematics::Vector3& rayOrigin,
                         const Mathematics::Vector3& rayDirection,
                         const SdfTraceSettings& rawSettings)
{
    SdfTraceSettings settings = rawSettings;
    settings.Sanitize();

    SdfRayHit hit;
    if (program.IsEmpty())
        return hit;

    const Mathematics::Vector3 dir = SafeNormalize(rayDirection, Mathematics::Vector3(0.0f, 0.0f, -1.0f));
    float t = 0.0f;
    for (std::uint32_t step = 0; step < settings.MaxSteps; ++step)
    {
        const Mathematics::Vector3 p = rayOrigin + dir * t;
        const SdfEvalResult res = EvaluateSdfProgram(program, p);
        hit.Steps = step + 1u;
        if (!std::isfinite(res.Distance))
            return hit;
        if (res.Distance <= settings.HitEpsilon)
        {
            hit.Hit = true;
            hit.Distance = t;
            hit.Position = p;
            hit.MaterialId = res.MaterialId;
            hit.Normal = EstimateSdfNormal(program, p, settings.NormalEpsilon);
            return hit;
        }
        t += std::max(res.Distance, settings.HitEpsilon * 0.5f);
        if (t > settings.MaxDistance)
            break;
    }
    return hit;
}

SdfProgram BuildShowcaseSdfScene(float smoothBlendK, float uniformScale)
{
    const float safeScale = std::max(SanitizeFloat(uniformScale, 1.0f), 0.25f);
    const float safeK = std::max(SanitizeFloat(smoothBlendK, 0.25f), 0.0f);

    SdfSceneBuilder b;
    b.BeginTransform(Mathematics::Vector3(0.0f, 0.0f, 0.0f), Mathematics::Quaternion::Identity(), safeScale)
        .BeginUnion()
            .BeginSubtract()
                .BeginSmoothUnion(safeK)
                    .BeginMaterialTag(1)
                        .Box(Mathematics::Vector3(0.9f, 0.9f, 0.9f), 1)
                    .End()
                    .BeginTransform(Mathematics::Vector3(0.0f, 0.85f, 0.0f))
                        .BeginMaterialTag(2)
                            .Torus(0.85f, 0.22f, 2)
                        .End()
                    .End()
                .End()
                .BeginTransform(Mathematics::Vector3(0.0f, 0.0f, 0.7f))
                    .Sphere(0.65f, 3)
                .End()
            .End()
            .BeginTransform(Mathematics::Vector3(1.6f, 0.0f, 0.0f))
                .BeginIntersect()
                    .Capsule(0.6f, 0.45f, 4)
                    .Sphere(0.75f, 4)
                .End()
            .End()
        .End()
    .End();
    return b.Build();
}

} // namespace GameEngine::SdfAndProcgeo
