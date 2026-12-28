#include "DualContourMesher.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

constexpr int kCornerOffsets[8][3] = {
    {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0},
    {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1}
};

constexpr int kCellEdges[12][2] = {
    {0, 1}, {2, 3}, {4, 5}, {6, 7},
    {0, 2}, {1, 3}, {4, 6}, {5, 7},
    {0, 4}, {1, 5}, {2, 6}, {3, 7}
};

// Symmetric 3x3 Jacobi eigendecomposition returning eigenvectors as columns of outVectors
// and eigenvalues along the diagonal of outValues.
void JacobiEigen3x3(const Mathematics::Matrix3x3& symmetricMatrix,
                    Mathematics::Matrix3x3& outValues,
                    Mathematics::Matrix3x3& outVectors) noexcept
{
    outValues = symmetricMatrix;
    outVectors = Mathematics::Matrix3x3::Identity();

    for (int sweepIndex = 0; sweepIndex < 16; ++sweepIndex)
    {
        int pivotP = 0;
        int pivotQ = 1;
        float maxOff = std::abs(outValues[1][0]);
        if (std::abs(outValues[2][0]) > maxOff)
        {
            pivotP = 0;
            pivotQ = 2;
            maxOff = std::abs(outValues[2][0]);
        }
        if (std::abs(outValues[2][1]) > maxOff)
        {
            pivotP = 1;
            pivotQ = 2;
            maxOff = std::abs(outValues[2][1]);
        }
        if (maxOff < 1.0e-7f)
            break;

        const float diagP = outValues[pivotP][pivotP];
        const float diagQ = outValues[pivotQ][pivotQ];
        const float offPQ = outValues[pivotQ][pivotP];
        const float tau = (diagQ - diagP) / (2.0f * offPQ);
        const float tangent = (tau >= 0.0f)
            ? (1.0f / (tau + std::sqrt(1.0f + tau * tau)))
            : (-1.0f / (-tau + std::sqrt(1.0f + tau * tau)));
        const float cosTheta = 1.0f / std::sqrt(1.0f + tangent * tangent);
        const float sinTheta = tangent * cosTheta;

        outValues[pivotP][pivotP] = diagP - tangent * offPQ;
        outValues[pivotQ][pivotQ] = diagQ + tangent * offPQ;
        outValues[pivotQ][pivotP] = 0.0f;
        outValues[pivotP][pivotQ] = 0.0f;

        for (int rowIndex = 0; rowIndex < 3; ++rowIndex)
        {
            if (rowIndex == pivotP || rowIndex == pivotQ)
                continue;
            const float valueRP = outValues[pivotP][rowIndex];
            const float valueRQ = outValues[pivotQ][rowIndex];
            const float rotatedP = cosTheta * valueRP - sinTheta * valueRQ;
            const float rotatedQ = sinTheta * valueRP + cosTheta * valueRQ;
            outValues[pivotP][rowIndex] = rotatedP;
            outValues[rowIndex][pivotP] = rotatedP;
            outValues[pivotQ][rowIndex] = rotatedQ;
            outValues[rowIndex][pivotQ] = rotatedQ;
        }

        for (int rowIndex = 0; rowIndex < 3; ++rowIndex)
        {
            const float vecRP = outVectors[pivotP][rowIndex];
            const float vecRQ = outVectors[pivotQ][rowIndex];
            outVectors[pivotP][rowIndex] = cosTheta * vecRP - sinTheta * vecRQ;
            outVectors[pivotQ][rowIndex] = sinTheta * vecRP + cosTheta * vecRQ;
        }
    }
}

Mathematics::Vector3 RefineEdgeCrossing(const SdfProgram& program,
                                        const Mathematics::Vector3& startPos,
                                        const Mathematics::Vector3& endPos,
                                        float startVal,
                                        float endVal,
                                        std::uint32_t iterations)
{
    const float span = endVal - startVal;
    const float linearT = (std::abs(span) > 1.0e-8f)
        ? Math::Clamp01(-startVal / span)
        : 0.5f;
    if (iterations == 0u)
        return LerpVec3(startPos, endPos, linearT);

    float negT = (startVal < 0.0f) ? 0.0f : 1.0f;
    float posT = (startVal < 0.0f) ? 1.0f : 0.0f;
    Mathematics::Vector3 bestPos = LerpVec3(startPos, endPos, linearT);
    const float linearVal = EvaluateSdfProgram(program, bestPos).Distance;
    if (std::isfinite(linearVal))
    {
        if (linearVal < 0.0f)
            negT = linearT;
        else
            posT = linearT;
    }

    for (std::uint32_t stepIndex = 0; stepIndex < iterations; ++stepIndex)
    {
        const float midT = 0.5f * (negT + posT);
        const Mathematics::Vector3 midPos = LerpVec3(startPos, endPos, midT);
        const float midVal = EvaluateSdfProgram(program, midPos).Distance;
        bestPos = midPos;
        if (!std::isfinite(midVal) || std::abs(midVal) <= 1.0e-6f)
            break;
        if (midVal < 0.0f)
            negT = midT;
        else
            posT = midT;
    }
    return bestPos;
}

Mathematics::Vector2 ComputeDominantPlaneUv(const Mathematics::Vector3& pos,
                                            const Mathematics::Vector3& normalVec,
                                            const Mathematics::Vector3& boundsMin,
                                            const Mathematics::Vector3& invSpan)
{
    const float absX = std::abs(normalVec.x);
    const float absY = std::abs(normalVec.y);
    const float absZ = std::abs(normalVec.z);
    if (absX >= absY && absX >= absZ)
    {
        return Mathematics::Vector2(
            (pos.z - boundsMin.z) * invSpan.z,
            (pos.y - boundsMin.y) * invSpan.y);
    }
    if (absZ >= absY)
    {
        return Mathematics::Vector2(
            (pos.x - boundsMin.x) * invSpan.x,
            (pos.y - boundsMin.y) * invSpan.y);
    }
    return Mathematics::Vector2(
        (pos.x - boundsMin.x) * invSpan.x,
        (pos.z - boundsMin.z) * invSpan.z);
}

float TriangleAreaSquared4(const Mathematics::Vector3& vertA,
                           const Mathematics::Vector3& vertB,
                           const Mathematics::Vector3& vertC) noexcept
{
    return Mathematics::Vector3::Cross(vertB - vertA, vertC - vertA).LengthSquared();
}

} // namespace

void QefAccumulator::Reset()
{
    m_AtA = Mathematics::Matrix3x3(glm::mat3(0.0f));
    m_AtB = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    m_MassSum = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    m_Btb = 0.0f;
    m_SampleCount = 0;
}

void QefAccumulator::AddSample(const Mathematics::Vector3& position,
                               const Mathematics::Vector3& normal)
{
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z))
        return;
    const float normLenSq = normal.LengthSquared();
    if (!std::isfinite(normLenSq) || normLenSq < 1.0e-10f)
        return;

    const Mathematics::Vector3 unitNormal = normal * (1.0f / std::sqrt(normLenSq));
    const float planeOffset = Mathematics::Vector3::Dot(unitNormal, position);

    for (int colIndex = 0; colIndex < 3; ++colIndex)
    {
        const float normalCol = unitNormal[static_cast<std::size_t>(colIndex)];
        for (int rowIndex = 0; rowIndex < 3; ++rowIndex)
            m_AtA[colIndex][rowIndex] += unitNormal[static_cast<std::size_t>(rowIndex)] * normalCol;
    }

    m_AtB = m_AtB + unitNormal * planeOffset;
    m_MassSum = m_MassSum + position;
    m_Btb += planeOffset * planeOffset;
    ++m_SampleCount;
}

QefSolveResult QefAccumulator::Solve(const Mathematics::Vector3& cellMin,
                                     const Mathematics::Vector3& cellMax,
                                     float regularization,
                                     bool clampToCellBounds) const
{
    QefSolveResult result;
    result.SampleCount = m_SampleCount;
    if (m_SampleCount == 0u)
    {
        result.Position = (cellMin + cellMax) * 0.5f;
        return result;
    }

    const Mathematics::Vector3 massPoint = m_MassSum * (1.0f / static_cast<float>(m_SampleCount));
    const Mathematics::Vector3 aMass = m_AtA.Transform(massPoint);
    const Mathematics::Vector3 shiftedRhs = m_AtB - aMass;

    Mathematics::Matrix3x3 eigenValues;
    Mathematics::Matrix3x3 eigenVectors;
    JacobiEigen3x3(m_AtA, eigenValues, eigenVectors);

    const float maxEigen = std::max(
        eigenValues[0][0],
        std::max(eigenValues[1][1], eigenValues[2][2]));
    const float reg = ClampFloat(regularization, 0.0f, 1.0f);
    const float regSq = reg * reg;
    const float cutoff = std::max(maxEigen * 1.0e-3f, 1.0e-5f);

    Mathematics::Vector3 delta(0.0f, 0.0f, 0.0f);
    for (int modeIndex = 0; modeIndex < 3; ++modeIndex)
    {
        const float eigenVal = eigenValues[modeIndex][modeIndex];
        if (eigenVal <= cutoff)
            continue;
        const glm::vec3 axisCol = eigenVectors[modeIndex];
        const Mathematics::Vector3 axis(axisCol.x, axisCol.y, axisCol.z);
        const float projection = Mathematics::Vector3::Dot(axis, shiftedRhs);
        const float weight = eigenVal / (eigenVal * eigenVal + regSq);
        delta = delta + axis * (projection * weight);
    }

    Mathematics::Vector3 solved = massPoint + delta;
    if (!std::isfinite(solved.x) || !std::isfinite(solved.y) || !std::isfinite(solved.z))
    {
        solved = massPoint;
        result.Clamped = true;
    }

    if (clampToCellBounds)
    {
        const Mathematics::Vector3 clamped(
            std::clamp(solved.x, cellMin.x, cellMax.x),
            std::clamp(solved.y, cellMin.y, cellMax.y),
            std::clamp(solved.z, cellMin.z, cellMax.z));
        if (clamped.x != solved.x || clamped.y != solved.y || clamped.z != solved.z)
            result.Clamped = true;
        solved = clamped;
    }

    const Mathematics::Vector3 aSolved = m_AtA.Transform(solved);
    const float quadTerm = Mathematics::Vector3::Dot(solved, aSolved);
    const float linTerm = 2.0f * Mathematics::Vector3::Dot(solved, m_AtB);
    result.Position = solved;
    result.Residual = std::max(quadTerm - linTerm + m_Btb, 0.0f);
    return result;
}

void DualContourSettings::Sanitize()
{
    Resolution = std::clamp(Resolution, 4u, 96u);
    QefRegularization = ClampFloat(QefRegularization, 0.0f, 1.0f);
    RootFindIterations = std::min(RootFindIterations, 12u);
    NormalEpsilon = ClampFloat(NormalEpsilon, 1.0e-5f, 0.1f);
    DegenerateAreaEpsilon = ClampFloat(DegenerateAreaEpsilon, 0.0f, 1.0e-4f);

    const float minExtent = 1.0e-3f;
    if (!Bounds.Valid ||
        !std::isfinite(Bounds.Min.x) || !std::isfinite(Bounds.Min.y) || !std::isfinite(Bounds.Min.z) ||
        !std::isfinite(Bounds.Max.x) || !std::isfinite(Bounds.Max.y) || !std::isfinite(Bounds.Max.z))
    {
        Bounds.Min = Mathematics::Vector3(-2.0f, -2.0f, -2.0f);
        Bounds.Max = Mathematics::Vector3(2.0f, 2.0f, 2.0f);
        Bounds.Valid = true;
    }
    Bounds.Max.x = std::max(Bounds.Max.x, Bounds.Min.x + minExtent);
    Bounds.Max.y = std::max(Bounds.Max.y, Bounds.Min.y + minExtent);
    Bounds.Max.z = std::max(Bounds.Max.z, Bounds.Min.z + minExtent);
}

DualContourResult ExtractDualContourMesh(const SdfProgram& program,
                                         const DualContourSettings& rawSettings)
{
    DualContourResult output;
    if (!program.IsValid())
        return output;

    DualContourSettings settings = rawSettings;
    settings.Sanitize();

    const std::uint32_t sampleDim = settings.Resolution + 1u;
    const std::uint32_t cellDim = settings.Resolution;
    const Mathematics::Vector3 boundsMin = settings.Bounds.Min;
    const Mathematics::Vector3 boundsSize = settings.Bounds.Max - settings.Bounds.Min;
    const float invCellDim = 1.0f / static_cast<float>(cellDim);
    const Mathematics::Vector3 step = boundsSize * invCellDim;
    const Mathematics::Vector3 invSpan(
        1.0f / std::max(boundsSize.x, 1.0e-4f),
        1.0f / std::max(boundsSize.y, 1.0e-4f),
        1.0f / std::max(boundsSize.z, 1.0e-4f));

    const auto sampleIndex = [sampleDim](std::uint32_t coordX, std::uint32_t coordY, std::uint32_t coordZ) -> std::size_t {
        return static_cast<std::size_t>(coordX) +
               static_cast<std::size_t>(coordY) * sampleDim +
               static_cast<std::size_t>(coordZ) * sampleDim * sampleDim;
    };
    const auto cellIndex = [cellDim](std::uint32_t cellX, std::uint32_t cellY, std::uint32_t cellZ) -> std::size_t {
        return static_cast<std::size_t>(cellX) +
               static_cast<std::size_t>(cellY) * cellDim +
               static_cast<std::size_t>(cellZ) * cellDim * cellDim;
    };

    const std::size_t totalSamples = static_cast<std::size_t>(sampleDim) * sampleDim * sampleDim;
    std::vector<float> fieldValues(totalSamples, 1.0f);
    for (std::uint32_t coordZ = 0; coordZ < sampleDim; ++coordZ)
    {
        for (std::uint32_t coordY = 0; coordY < sampleDim; ++coordY)
        {
            for (std::uint32_t coordX = 0; coordX < sampleDim; ++coordX)
            {
                const Mathematics::Vector3 pos(
                    boundsMin.x + static_cast<float>(coordX) * step.x,
                    boundsMin.y + static_cast<float>(coordY) * step.y,
                    boundsMin.z + static_cast<float>(coordZ) * step.z);
                const float dist = EvaluateSdfProgram(program, pos).Distance;
                fieldValues[sampleIndex(coordX, coordY, coordZ)] = std::isfinite(dist) ? dist : 1.0e6f;
            }
        }
    }

    constexpr std::uint32_t kNoVertex = std::numeric_limits<std::uint32_t>::max();
    const std::size_t totalCells = static_cast<std::size_t>(cellDim) * cellDim * cellDim;
    std::vector<std::uint32_t> cellToVertex(totalCells, kNoVertex);

    QefAccumulator qef;
    for (std::uint32_t cellZ = 0; cellZ < cellDim; ++cellZ)
    {
        for (std::uint32_t cellY = 0; cellY < cellDim; ++cellY)
        {
            for (std::uint32_t cellX = 0; cellX < cellDim; ++cellX)
            {
                std::array<float, 8> cornerValues{};
                std::uint8_t insideMask = 0u;
                for (int cornerIndex = 0; cornerIndex < 8; ++cornerIndex)
                {
                    const std::uint32_t sampleX = cellX + static_cast<std::uint32_t>(kCornerOffsets[cornerIndex][0]);
                    const std::uint32_t sampleY = cellY + static_cast<std::uint32_t>(kCornerOffsets[cornerIndex][1]);
                    const std::uint32_t sampleZ = cellZ + static_cast<std::uint32_t>(kCornerOffsets[cornerIndex][2]);
                    const float dist = fieldValues[sampleIndex(sampleX, sampleY, sampleZ)];
                    cornerValues[static_cast<std::size_t>(cornerIndex)] = dist;
                    if (dist < 0.0f)
                        insideMask |= static_cast<std::uint8_t>(1u << cornerIndex);
                }

                if (insideMask == 0u || insideMask == 0xFFu)
                    continue;

                const Mathematics::Vector3 cellMin(
                    boundsMin.x + static_cast<float>(cellX) * step.x,
                    boundsMin.y + static_cast<float>(cellY) * step.y,
                    boundsMin.z + static_cast<float>(cellZ) * step.z);
                const Mathematics::Vector3 cellMax = cellMin + step;

                qef.Reset();
                for (int edgeIndex = 0; edgeIndex < 12; ++edgeIndex)
                {
                    const int cornerA = kCellEdges[edgeIndex][0];
                    const int cornerB = kCellEdges[edgeIndex][1];
                    const float valA = cornerValues[static_cast<std::size_t>(cornerA)];
                    const float valB = cornerValues[static_cast<std::size_t>(cornerB)];
                    if ((valA < 0.0f) == (valB < 0.0f))
                        continue;

                    const Mathematics::Vector3 posA(
                        cellMin.x + static_cast<float>(kCornerOffsets[cornerA][0]) * step.x,
                        cellMin.y + static_cast<float>(kCornerOffsets[cornerA][1]) * step.y,
                        cellMin.z + static_cast<float>(kCornerOffsets[cornerA][2]) * step.z);
                    const Mathematics::Vector3 posB(
                        cellMin.x + static_cast<float>(kCornerOffsets[cornerB][0]) * step.x,
                        cellMin.y + static_cast<float>(kCornerOffsets[cornerB][1]) * step.y,
                        cellMin.z + static_cast<float>(kCornerOffsets[cornerB][2]) * step.z);
                    const Mathematics::Vector3 crossing = RefineEdgeCrossing(
                        program, posA, posB, valA, valB, settings.RootFindIterations);
                    const Mathematics::Vector3 normalVec = EstimateSdfNormal(
                        program, crossing, settings.NormalEpsilon);
                    qef.AddSample(crossing, normalVec);
                }

                if (qef.GetSampleCount() == 0u)
                    continue;

                const QefSolveResult solved = qef.Solve(
                    cellMin, cellMax, settings.QefRegularization, settings.ClampToCellBounds);
                if (solved.Clamped)
                    ++output.Stats.ClampedVertices;

                const SdfEvalResult vertexEval = EvaluateSdfProgram(program, solved.Position);
                const Mathematics::Vector3 vertexNormal = EstimateSdfNormal(
                    program, solved.Position, settings.NormalEpsilon);
                const std::uint32_t vertexId = static_cast<std::uint32_t>(output.Mesh.Vertices.size());
                output.Mesh.Vertices.push_back(solved.Position);
                output.Mesh.Normals.push_back(vertexNormal);
                output.Mesh.UVs.push_back(ComputeDominantPlaneUv(
                    solved.Position, vertexNormal, boundsMin, invSpan));
                output.Mesh.MaterialIds.push_back(vertexEval.MaterialId);
                cellToVertex[cellIndex(cellX, cellY, cellZ)] = vertexId;
                ++output.Stats.ActiveCells;
            }
        }
    }

    const float degAreaEps = settings.DegenerateAreaEpsilon;
    const auto emitTriangle = [&output, &settings, degAreaEps](std::uint32_t indexA,
                                                                 std::uint32_t indexB,
                                                                 std::uint32_t indexC) -> bool {
        if (indexA == indexB || indexB == indexC || indexC == indexA)
        {
            ++output.Stats.DroppedDegenerateTriangles;
            return false;
        }
        const float areaSq = TriangleAreaSquared4(
            output.Mesh.Vertices[indexA],
            output.Mesh.Vertices[indexB],
            output.Mesh.Vertices[indexC]);
        if (settings.DropDegenerateTriangles && areaSq <= degAreaEps)
        {
            ++output.Stats.DroppedDegenerateTriangles;
            return false;
        }
        output.Mesh.Indices.push_back(indexA);
        output.Mesh.Indices.push_back(indexB);
        output.Mesh.Indices.push_back(indexC);
        return true;
    };

    const auto emitQuad = [&output, &emitTriangle](std::uint32_t vert0,
                                                   std::uint32_t vert1,
                                                   std::uint32_t vert2,
                                                   std::uint32_t vert3,
                                                   bool flipWinding) {
        if (vert0 == kNoVertex || vert1 == kNoVertex || vert2 == kNoVertex || vert3 == kNoVertex)
            return;

        const std::uint32_t q0 = vert0;
        const std::uint32_t q1 = flipWinding ? vert3 : vert1;
        const std::uint32_t q2 = vert2;
        const std::uint32_t q3 = flipWinding ? vert1 : vert3;

        // Split along whichever diagonal maximizes the smaller triangle area for creased quads.
        const float minAreaDiag02 = std::min(
            TriangleAreaSquared4(output.Mesh.Vertices[q0], output.Mesh.Vertices[q1], output.Mesh.Vertices[q2]),
            TriangleAreaSquared4(output.Mesh.Vertices[q0], output.Mesh.Vertices[q2], output.Mesh.Vertices[q3]));
        const float minAreaDiag13 = std::min(
            TriangleAreaSquared4(output.Mesh.Vertices[q1], output.Mesh.Vertices[q2], output.Mesh.Vertices[q3]),
            TriangleAreaSquared4(output.Mesh.Vertices[q1], output.Mesh.Vertices[q3], output.Mesh.Vertices[q0]));

        bool emittedAny = false;
        if (minAreaDiag13 > minAreaDiag02)
        {
            emittedAny |= emitTriangle(q1, q2, q3);
            emittedAny |= emitTriangle(q1, q3, q0);
        }
        else
        {
            emittedAny |= emitTriangle(q0, q1, q2);
            emittedAny |= emitTriangle(q0, q2, q3);
        }

        if (emittedAny)
            ++output.Stats.EmittedQuads;
        else
            ++output.Stats.DroppedZeroQuads;
    };

    for (std::uint32_t axis = 0; axis < 3u; ++axis)
    {
        const std::uint32_t uAxis = (axis + 1u) % 3u;
        const std::uint32_t vAxis = (axis + 2u) % 3u;

        for (std::uint32_t coordZ = 0; coordZ < sampleDim; ++coordZ)
        {
            for (std::uint32_t coordY = 0; coordY < sampleDim; ++coordY)
            {
                for (std::uint32_t coordX = 0; coordX < sampleDim; ++coordX)
                {
                    std::uint32_t edgeStart[3] = {coordX, coordY, coordZ};
                    if (edgeStart[axis] >= cellDim)
                        continue;
                    if (edgeStart[uAxis] == 0u || edgeStart[uAxis] >= cellDim)
                        continue;
                    if (edgeStart[vAxis] == 0u || edgeStart[vAxis] >= cellDim)
                        continue;

                    std::uint32_t edgeEnd[3] = {coordX, coordY, coordZ};
                    edgeEnd[axis] += 1u;

                    const float startDist = fieldValues[sampleIndex(edgeStart[0], edgeStart[1], edgeStart[2])];
                    const float endDist = fieldValues[sampleIndex(edgeEnd[0], edgeEnd[1], edgeEnd[2])];
                    if ((startDist < 0.0f) == (endDist < 0.0f))
                        continue;

                    std::uint32_t adj0[3] = {coordX, coordY, coordZ};
                    adj0[uAxis] -= 1u;
                    adj0[vAxis] -= 1u;

                    std::uint32_t adj1[3] = {coordX, coordY, coordZ};
                    adj1[vAxis] -= 1u;

                    std::uint32_t adj2[3] = {coordX, coordY, coordZ};

                    std::uint32_t adj3[3] = {coordX, coordY, coordZ};
                    adj3[uAxis] -= 1u;

                    const bool flipWinding = (startDist >= 0.0f);
                    emitQuad(cellToVertex[cellIndex(adj0[0], adj0[1], adj0[2])],
                             cellToVertex[cellIndex(adj1[0], adj1[1], adj1[2])],
                             cellToVertex[cellIndex(adj2[0], adj2[1], adj2[2])],
                             cellToVertex[cellIndex(adj3[0], adj3[1], adj3[2])],
                             flipWinding);
                }
            }
        }
    }

    output.Topology = output.Mesh.AnalyzeTopology();
    return output;
}

} // namespace GameEngine::SdfAndProcgeo
