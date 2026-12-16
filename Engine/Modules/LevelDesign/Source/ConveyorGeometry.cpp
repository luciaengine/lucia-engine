#include "LevelDesign/ConveyorGeometry.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace GameEngine::LevelDesign
{
namespace
{

void AddQuadOriented(PolyMesh& m,
                     uint32 i0,
                     uint32 i1,
                     uint32 i2,
                     uint32 i3,
                     const Mathematics::Vector3& outwardDir,
                     uint32 mat)
{
    PolyFace f;
    f.FirstCorner = static_cast<uint32>(m.Corners.size());
    f.CornerCount = 4u;
    f.MaterialSlot = mat;
    f.Uv.Mode = UvMode::World;
    m.Corners.push_back(i0);
    m.Corners.push_back(i1);
    m.Corners.push_back(i2);
    m.Corners.push_back(i3);
    m.Faces.push_back(f);

    const Mathematics::Vector3 fn = m.ComputeFaceNormal(static_cast<uint32>(m.Faces.size() - 1));
    if (Mathematics::Vector3::Dot(fn, outwardDir) < 0.0f)
    {
        std::reverse(m.Corners.begin() + static_cast<ptrdiff_t>(f.FirstCorner),
                     m.Corners.end());
    }
}

void AppendProfileBoxAlongSegment(PolyMesh& m,
                                  const Mathematics::Vector3& start,
                                  const Mathematics::Vector3& end,
                                  const Mathematics::Vector3& right,
                                  const Mathematics::Vector3& up,
                                  float32 latOffsetMin,
                                  float32 latOffsetMax,
                                  float32 upOffsetMin,
                                  float32 upOffsetMax,
                                  uint32 mat)
{
    const uint32 base = static_cast<uint32>(m.Positions.size());
    const Mathematics::Vector3 fwd = (end - start).NormalizeOr({0.0f, 0.0f, 1.0f});

    // 0..3 at start, 4..7 at end
    m.Positions.push_back(start + right * latOffsetMin + up * upOffsetMin); // 0
    m.Positions.push_back(start + right * latOffsetMax + up * upOffsetMin); // 1
    m.Positions.push_back(start + right * latOffsetMax + up * upOffsetMax); // 2
    m.Positions.push_back(start + right * latOffsetMin + up * upOffsetMax); // 3

    m.Positions.push_back(end + right * latOffsetMin + up * upOffsetMin);   // 4
    m.Positions.push_back(end + right * latOffsetMax + up * upOffsetMin);   // 5
    m.Positions.push_back(end + right * latOffsetMax + up * upOffsetMax);   // 6
    m.Positions.push_back(end + right * latOffsetMin + up * upOffsetMax);   // 7

    AddQuadOriented(m, base + 3, base + 2, base + 6, base + 7, up, mat);        // Top
    AddQuadOriented(m, base + 0, base + 1, base + 5, base + 4, up * -1.0f, mat); // Bottom
    AddQuadOriented(m, base + 0, base + 4, base + 7, base + 3, right * -1.0f, mat); // Left
    AddQuadOriented(m, base + 1, base + 2, base + 6, base + 5, right, mat);      // Right
    AddQuadOriented(m, base + 0, base + 3, base + 2, base + 1, fwd * -1.0f, mat); // Start cap
    AddQuadOriented(m, base + 4, base + 5, base + 6, base + 7, fwd, mat);         // End cap
}

} // namespace

PolyMesh BuildConveyorMesh(const ConveyorDesc& desc)
{
    PolyMesh m;
    if (desc.PathPoints.size() < 2)
    {
        return m;
    }

    const float32 halfW = 0.5f * std::max(desc.BeltWidth, 0.1f);
    const float32 beltH = std::max(desc.BeltThickness, 0.04f);
    const float32 railH = std::max(desc.RailHeight, 0.0f);
    const float32 railT = std::max(desc.RailThickness, 0.02f);

    for (size_t seg = 0; seg + 1 < desc.PathPoints.size(); ++seg)
    {
        const Mathematics::Vector3& a = desc.PathPoints[seg];
        const Mathematics::Vector3& b = desc.PathPoints[seg + 1];
        const Mathematics::Vector3 delta = b - a;
        if (delta.LengthSquared() <= 1.0e-6f)
        {
            continue;
        }
        const Mathematics::Vector3 tangent = delta.Normalize();
        const Mathematics::Vector3 worldUp{0.0f, 1.0f, 0.0f};
        Mathematics::Vector3 right = Mathematics::Vector3::Cross(worldUp, tangent);
        if (right.LengthSquared() <= 1.0e-5f)
        {
            right = Mathematics::Vector3{1.0f, 0.0f, 0.0f};
        }
        else
        {
            right = right.Normalize();
        }
        const Mathematics::Vector3 up = Mathematics::Vector3::Cross(tangent, right).NormalizeOr(worldUp);

        // Belt slab [-beltH, 0] in local up so PathPoints sit cleanly on the carrying belt top surface.
        AppendProfileBoxAlongSegment(m, a, b, right, up, -halfW, halfW, -beltH, 0.0f, desc.BeltMaterialSlot);

        if (railH > 0.0f)
        {
            AppendProfileBoxAlongSegment(
                m, a, b, right, up, -halfW - railT, -halfW, -beltH, railH, desc.RailMaterialSlot);
            AppendProfileBoxAlongSegment(
                m, a, b, right, up, halfW, halfW + railT, -beltH, railH, desc.RailMaterialSlot);
        }
    }

    return m;
}

Mathematics::Vector3 EvaluateConveyorSurfaceVelocity(const ConveyorDesc& desc,
                                                     const Mathematics::Vector3& worldPoint,
                                                     float32 verticalTolerance)
{
    if (desc.PathPoints.size() < 2 || std::abs(desc.BeltSpeedMps) <= 1.0e-5f)
    {
        return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    }

    const float32 halfW = 0.5f * std::max(desc.BeltWidth, 0.1f);
    const float32 maxVert = std::max(verticalTolerance, 0.02f);

    float32 bestDistSq = std::numeric_limits<float32>::max();
    Mathematics::Vector3 bestTangent{0.0f, 0.0f, 0.0f};
    bool found = false;

    for (size_t seg = 0; seg + 1 < desc.PathPoints.size(); ++seg)
    {
        const Mathematics::Vector3& a = desc.PathPoints[seg];
        const Mathematics::Vector3& b = desc.PathPoints[seg + 1];
        const Mathematics::Vector3 ab = b - a;
        const float32 lenSq = ab.LengthSquared();
        if (lenSq <= 1.0e-6f)
        {
            continue;
        }

        const float32 t = Math::Clamp01(Mathematics::Vector3::Dot(worldPoint - a, ab) / lenSq);
        const Mathematics::Vector3 closest = a + ab * t;
        const Mathematics::Vector3 offset = worldPoint - closest;

        const Mathematics::Vector3 tangent = ab * (1.0f / std::sqrt(lenSq));
        const Mathematics::Vector3 worldUp{0.0f, 1.0f, 0.0f};
        Mathematics::Vector3 right = Mathematics::Vector3::Cross(worldUp, tangent);
        if (right.LengthSquared() <= 1.0e-5f)
        {
            right = Mathematics::Vector3{1.0f, 0.0f, 0.0f};
        }
        else
        {
            right = right.Normalize();
        }
        const Mathematics::Vector3 up = Mathematics::Vector3::Cross(tangent, right).NormalizeOr(worldUp);

        const float32 lateral = std::abs(Mathematics::Vector3::Dot(offset, right));
        const float32 vertical = Mathematics::Vector3::Dot(offset, up);
        if (lateral <= halfW && vertical >= -desc.BeltThickness && vertical <= maxVert)
        {
            const float32 dSq = offset.LengthSquared();
            if (dSq < bestDistSq)
            {
                bestDistSq = dSq;
                bestTangent = tangent;
                found = true;
            }
        }
    }

    return found ? (bestTangent * desc.BeltSpeedMps) : Mathematics::Vector3{0.0f, 0.0f, 0.0f};
}

} // namespace GameEngine::LevelDesign
