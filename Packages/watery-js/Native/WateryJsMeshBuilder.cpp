#include "WateryJsMeshBuilder.h"

#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Types/Fnv1a.h"
#include "WateryJsSimulation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <vector>

namespace GameEngine::WateryJs
{
namespace
{

constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;
constexpr float kDegToRad = 0.01745329252f;

std::uint64_t HashFloatBits(std::uint64_t h, float v)
{
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

void ComputeTangent(const Mathematics::Vector3& normal, float outTangent[4])
{
    Mathematics::Vector3 up = (std::fabs(normal.y) > 0.9f)
                                  ? Mathematics::Vector3(1.0f, 0.0f, 0.0f)
                                  : Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    // cross(up, normal)
    float tx = up.y * normal.z - up.z * normal.y;
    float ty = up.z * normal.x - up.x * normal.z;
    float tz = up.x * normal.y - up.y * normal.x;
    const float len = std::sqrt(tx * tx + ty * ty + tz * tz);
    if (len > 1e-6f)
    {
        tx /= len;
        ty /= len;
        tz /= len;
    }
    else
    {
        tx = 1.0f;
        ty = 0.0f;
        tz = 0.0f;
    }
    outTangent[0] = tx;
    outTangent[1] = ty;
    outTangent[2] = tz;
    outTangent[3] = 1.0f;
}

Vertex MakeVertex(const Mathematics::Vector3& pos,
                  const Mathematics::Vector3& nrm,
                  float u,
                  float v)
{
    Vertex vert{};
    vert.Position[0] = pos.x;
    vert.Position[1] = pos.y;
    vert.Position[2] = pos.z;
    vert.Normal[0] = nrm.x;
    vert.Normal[1] = nrm.y;
    vert.Normal[2] = nrm.z;
    vert.TexCoords[0] = u;
    vert.TexCoords[1] = v;
    ComputeTangent(nrm, vert.Tangent);
    return vert;
}

void RecomputeSmoothNormals(Mesh& mesh)
{
    std::vector<Mathematics::Vector3> accum(mesh.Vertices.size(), Mathematics::Vector3(0.0f, 0.0f, 0.0f));
    for (std::size_t i = 0u; i + 2u < mesh.Indices.size(); i += 3u)
    {
        const std::uint32_t i0 = mesh.Indices[i + 0u];
        const std::uint32_t i1 = mesh.Indices[i + 1u];
        const std::uint32_t i2 = mesh.Indices[i + 2u];
        if (i0 >= mesh.Vertices.size() || i1 >= mesh.Vertices.size() || i2 >= mesh.Vertices.size())
            continue;
        const auto& a = mesh.Vertices[i0].Position;
        const auto& b = mesh.Vertices[i1].Position;
        const auto& c = mesh.Vertices[i2].Position;
        const float ex1 = b[0] - a[0], ey1 = b[1] - a[1], ez1 = b[2] - a[2];
        const float ex2 = c[0] - a[0], ey2 = c[1] - a[1], ez2 = c[2] - a[2];
        const float nx = ey1 * ez2 - ez1 * ey2;
        const float ny = ez1 * ex2 - ex1 * ez2;
        const float nz = ex1 * ey2 - ey1 * ex2;
        for (std::uint32_t idx : {i0, i1, i2})
        {
            accum[idx].x += nx;
            accum[idx].y += ny;
            accum[idx].z += nz;
        }
    }
    for (std::size_t i = 0u; i < mesh.Vertices.size(); ++i)
    {
        const float len = std::sqrt(accum[i].x * accum[i].x + accum[i].y * accum[i].y + accum[i].z * accum[i].z);
        Mathematics::Vector3 n(0.0f, 1.0f, 0.0f);
        if (len > 1e-6f)
            n = Mathematics::Vector3(accum[i].x / len, accum[i].y / len, accum[i].z / len);
        mesh.Vertices[i].Normal[0] = n.x;
        mesh.Vertices[i].Normal[1] = n.y;
        mesh.Vertices[i].Normal[2] = n.z;
        ComputeTangent(n, mesh.Vertices[i].Tangent);
    }
}

WaveSampleParams BuildWaveParams(const Components::WateryWaterBody& comp)
{
    const float rad = comp.WindAngleDegrees * kDegToRad;
    WaveSampleParams p{};
    p.WindSpeed = comp.WindSpeed;
    p.WindDirX = std::cos(rad);
    p.WindDirZ = std::sin(rad);
    p.WaterLevel = 0.0f;
    p.TemperatureC = comp.TemperatureC;
    p.FlowDirX = p.WindDirX;
    p.FlowDirZ = p.WindDirZ;
    p.FlowSpeed = comp.FlowSpeed;
    return p;
}

void BuildLakeMesh(Mesh& mesh, const Components::WateryWaterBody& comp, WaterBodyStats& stats)
{
    const WaveSampleParams waveParams = BuildWaveParams(comp);
    const float iceFactor = Ramp(0.0f, -4.0f, comp.TemperatureC);
    const float liquidFactor = 1.0f - iceFactor * 0.92f;
    const float windAmp = std::clamp(0.15f + std::max(0.0f, comp.WindSpeed) * 0.08f, 0.12f, 1.4f) * liquidFactor;
    float foamSum = 0.0f;
    float peakY = -std::numeric_limits<float>::infinity();

    if (comp.UsePondOutline)
    {
        // Radial-ring pond mesh matching createPondGeometry() in src/water-surface.js
        constexpr int kOutlinePts = 24;
        const int rings = std::clamp(comp.Segments / 4, 4, 24);
        const float rx = comp.Width * 0.5f;
        const float rz = comp.Depth * 0.5f;
        std::array<std::array<float, 2>, kOutlinePts> outline{};
        const float seedPhase = static_cast<float>(comp.Seed % 997u) * 0.017f;
        for (int i = 0; i < kOutlinePts; ++i)
        {
            const float a = (static_cast<float>(i) / static_cast<float>(kOutlinePts)) * kTwoPi;
            const float warp = 1.0f + 0.14f * std::sin(a * 3.0f + seedPhase) + 0.08f * std::cos(a * 5.0f - seedPhase * 0.7f);
            outline[static_cast<std::size_t>(i)] = {std::cos(a) * rx * warp, std::sin(a) * rz * warp};
        }

        const WaveSample cSample = SampleWaveHeight(0.0f, 0.0f, comp.TimePhase, waveParams);
        mesh.Vertices.push_back(MakeVertex({0.0f, cSample.Height, 0.0f}, {cSample.Nx, cSample.Ny, cSample.Nz}, 0.5f, 0.5f));
        peakY = std::max(peakY, cSample.Height);

        for (int r = 1; r <= rings; ++r)
        {
            const float t = static_cast<float>(r) / static_cast<float>(rings);
            const float k = 1.0f - std::pow(1.0f - t, 1.6f);
            const float edgeAtten = Ramp(1.0f, 0.75f, k);
            for (int i = 0; i < kOutlinePts; ++i)
            {
                const auto& pt = outline[static_cast<std::size_t>(i)];
                const float x = pt[0] * k;
                const float z = pt[1] * k;
                const WaveSample s = SampleWaveHeight(x, z, comp.TimePhase, waveParams);
                const float fbm = (SampleSurfaceFbm(x * 0.35f + waveParams.WindDirX * comp.TimePhase * 0.35f,
                                                    z * 0.35f + waveParams.WindDirZ * comp.TimePhase * 0.35f) - 0.5f) *
                                  0.12f * windAmp;
                const float y = (s.Height + fbm) * edgeAtten;
                const float u = 0.5f + x / std::max(comp.Width, 1.0f);
                const float v = 0.5f + z / std::max(comp.Depth, 1.0f);
                mesh.Vertices.push_back(MakeVertex({x, y, z}, {s.Nx, s.Ny, s.Nz}, u, v));
                peakY = std::max(peakY, y);
                foamSum += std::clamp((1.0f - edgeAtten) * 0.8f + std::max(0.0f, y) * 0.4f, 0.0f, 1.0f) * comp.FoamStrength;

                const std::uint32_t j = static_cast<std::uint32_t>((i + 1) % kOutlinePts);
                const std::uint32_t o = 1u + static_cast<std::uint32_t>((r - 1) * kOutlinePts);
                if (r == 1)
                {
                    mesh.Indices.push_back(0u);
                    mesh.Indices.push_back(o + j);
                    mesh.Indices.push_back(o + static_cast<std::uint32_t>(i));
                }
                else
                {
                    const std::uint32_t q = o - static_cast<std::uint32_t>(kOutlinePts);
                    mesh.Indices.push_back(q + static_cast<std::uint32_t>(i));
                    mesh.Indices.push_back(o + j);
                    mesh.Indices.push_back(o + static_cast<std::uint32_t>(i));
                    mesh.Indices.push_back(q + static_cast<std::uint32_t>(i));
                    mesh.Indices.push_back(q + j);
                    mesh.Indices.push_back(o + j);
                }
            }
        }
    }
    else
    {
        const int segs = std::clamp(comp.Segments, 8, 96);
        const int cols = segs + 1;
        mesh.Vertices.reserve(static_cast<std::size_t>(cols * cols));
        mesh.Indices.reserve(static_cast<std::size_t>(segs * segs * 6));

        for (int iz = 0; iz <= segs; ++iz)
        {
            const float v = static_cast<float>(iz) / static_cast<float>(segs);
            const float z = (v - 0.5f) * comp.Depth;
            for (int ix = 0; ix <= segs; ++ix)
            {
                const float u = static_cast<float>(ix) / static_cast<float>(segs);
                const float x = (u - 0.5f) * comp.Width;
                const WaveSample s = SampleWaveHeight(x, z, comp.TimePhase, waveParams);
                const float fbm = (SampleSurfaceFbm(x * 0.35f + waveParams.WindDirX * comp.TimePhase * 0.35f,
                                                    z * 0.35f + waveParams.WindDirZ * comp.TimePhase * 0.35f) - 0.5f) *
                                  0.12f * windAmp;
                const float y = s.Height + fbm;
                mesh.Vertices.push_back(MakeVertex({x, y, z}, {s.Nx, s.Ny, s.Nz}, u, v));
                peakY = std::max(peakY, y);
                foamSum += std::clamp(std::max(0.0f, y) * 1.4f, 0.0f, 1.0f) * comp.FoamStrength;
            }
        }

        for (int iz = 0; iz < segs; ++iz)
        {
            for (int ix = 0; ix < segs; ++ix)
            {
                const std::uint32_t a = static_cast<std::uint32_t>(iz * cols + ix);
                const std::uint32_t b = a + 1u;
                const std::uint32_t c = a + static_cast<std::uint32_t>(cols);
                const std::uint32_t d = c + 1u;
                mesh.Indices.push_back(a);
                mesh.Indices.push_back(c);
                mesh.Indices.push_back(b);
                mesh.Indices.push_back(b);
                mesh.Indices.push_back(c);
                mesh.Indices.push_back(d);
            }
        }
    }

    RecomputeSmoothNormals(mesh);
    stats.PeakHeight = std::isfinite(peakY) ? peakY : 0.0f;
    stats.MeanFoam = mesh.Vertices.empty() ? 0.0f : foamSum / static_cast<float>(mesh.Vertices.size());
}

void BuildRiverMesh(Mesh& mesh, const Components::WateryWaterBody& comp, WaterBodyStats& stats)
{
    // Centripetal Catmull-Rom meandering river course matching createCourseGeometry() + rapids relief.
    struct PathPt { float X; float Y; float Z; float W; };
    const float seedPhase = static_cast<float>(comp.Seed % 733u) * 0.031f;
    const int controlCount = 6;
    std::vector<PathPt> path;
    path.reserve(controlCount);
    for (int i = 0; i < controlCount; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(controlCount - 1);
        const float x = (t - 0.5f) * comp.RiverLength;
        const float z = std::sin(t * kTwoPi * 1.15f + seedPhase) * comp.RiverMeander +
                        0.35f * std::cos(t * kTwoPi * 2.2f - seedPhase) * comp.RiverMeander;
        const float y = (1.0f - t) * comp.RiverLength * comp.RiverSlope;
        const float w = comp.RiverWidth * (0.78f + 0.42f * t + 0.14f * std::sin(t * kPi * 3.0f + seedPhase));
        path.push_back({x, y, z, w});
    }

    auto gap = [](const PathPt& a, const PathPt& b) -> float {
        return std::max(1e-4f, std::sqrt(std::hypot(b.X - a.X, b.Z - a.Z)));
    };
    auto blend = [](float a, float b, float u, float v, float t) -> float {
        return ((v - t) * a + (t - u) * b) / std::max(1e-6f, v - u);
    };

    const int segsPerSpan = std::clamp(comp.Segments / 4, 4, 16);
    const int across = std::clamp(comp.Segments / 6, 4, 14);
    std::vector<PathPt> rows;
    rows.reserve(static_cast<std::size_t>((controlCount - 1) * segsPerSpan + 1));

    for (std::size_t i = 0u; i + 1u < path.size(); ++i)
    {
        const PathPt& b = path[i];
        const PathPt& c = path[i + 1u];
        const PathPt a = (i > 0u) ? path[i - 1u] : PathPt{2.0f * b.X - c.X, b.Y, 2.0f * b.Z - c.Z, b.W};
        const PathPt d = (i + 2u < path.size()) ? path[i + 2u] : PathPt{2.0f * c.X - b.X, c.Y, 2.0f * c.Z - b.Z, c.W};
        const float t1 = gap(a, b);
        const float t2 = t1 + gap(b, c);
        const float t3 = t2 + gap(c, d);
        const int extra = (i + 2u == path.size()) ? 1 : 0;
        for (int k = 0; k < segsPerSpan + extra; ++k)
        {
            const float s = static_cast<float>(k) / static_cast<float>(segsPerSpan);
            const float t = t1 + (t2 - t1) * s;
            auto on = [&](float av, float bv, float cv, float dv) -> float {
                const float A = blend(av, bv, 0.0f, t1, t);
                const float B = blend(bv, cv, t1, t2, t);
                const float C = blend(cv, dv, t2, t3, t);
                return blend(blend(A, B, 0.0f, t2, t), blend(B, C, t1, t3, t), t1, t2, t);
            };
            rows.push_back({on(a.X, b.X, c.X, d.X),
                            b.Y + (c.Y - b.Y) * s,
                            on(a.Z, b.Z, c.Z, d.Z),
                            b.W + (c.W - b.W) * s});
        }
    }

    float along = 0.0f;
    float foamSum = 0.0f;
    float peakY = -std::numeric_limits<float>::infinity();
    const float iceFactor = Ramp(0.0f, -4.0f, comp.TemperatureC);
    const float liquidFactor = 1.0f - iceFactor * 0.9f;
    const float flowVel = std::max(0.4f, comp.FlowSpeed + 0.8f);

    for (std::size_t i = 0u; i < rows.size(); ++i)
    {
        const PathPt& p = rows[i];
        const PathPt& q = rows[i > 0u ? i - 1u : 0u];
        const PathPt& r = rows[i + 1u < rows.size() ? i + 1u : rows.size() - 1u];
        const float len = std::max(1e-4f, std::hypot(r.X - q.X, r.Z - q.Z));
        const float tx = (r.X - q.X) / len;
        const float tz = (r.Z - q.Z) / len;
        if (i > 0u)
            along += std::hypot(p.X - q.X, p.Z - q.Z);

        for (int k = 0; k <= across; ++k)
        {
            const float v = static_cast<float>(k) / static_cast<float>(across);
            const float side = (v - 0.5f) * p.W;
            const float bankEdge = 1.0f - std::pow(std::fabs(2.0f * v - 1.0f), 2.0f);
            const float px = p.X - tz * side;
            const float pz = p.Z + tx * side;

            const float parcel = SampleRapidsParcel(px * 0.25f, pz * 0.25f,
                                                    tx * flowVel, tz * flowVel,
                                                    comp.TimePhase, comp.RapidsCalm);
            const float riffle = (0.045f + 0.035f * comp.WindSpeed) * bankEdge * liquidFactor *
                                 (parcel + 0.35f * parcel * parcel);
            const float py = p.Y + riffle;
            mesh.Vertices.push_back(MakeVertex({px, py, pz}, {0.0f, 1.0f, 0.0f}, along * 0.1f, v));
            peakY = std::max(peakY, py);
            foamSum += std::clamp((1.0f - bankEdge) * 0.55f + std::max(0.0f, parcel) * 0.65f, 0.0f, 1.0f) *
                       comp.FoamStrength;

            if (i > 0u && k > 0)
            {
                const std::uint32_t e = static_cast<std::uint32_t>(i * static_cast<std::size_t>(across + 1) + static_cast<std::size_t>(k));
                const std::uint32_t stride = static_cast<std::uint32_t>(across + 1);
                mesh.Indices.push_back(e - stride - 1u);
                mesh.Indices.push_back(e - 1u);
                mesh.Indices.push_back(e - stride);
                mesh.Indices.push_back(e - stride);
                mesh.Indices.push_back(e - 1u);
                mesh.Indices.push_back(e);
            }
        }
    }

    RecomputeSmoothNormals(mesh);
    stats.PeakHeight = std::isfinite(peakY) ? peakY : 0.0f;
    stats.MeanFoam = mesh.Vertices.empty() ? 0.0f : foamSum / static_cast<float>(mesh.Vertices.size());
}

void BuildBreakingWaveMesh(Mesh& mesh, const Components::WateryWaterBody& comp, WaterBodyStats& stats)
{
    // Overturned curling breaker cross-section from src/surf-zone.js lip table.
    static constexpr std::array<std::array<float, 2>, 24u> kLip{{
        {-3.6f, 0.0f}, {-2.9f, 0.05f}, {-2.2f, 0.23f}, {-1.45f, 0.49f}, {-0.82f, 0.77f}, {-0.18f, 0.97f},
        {0.36f, 1.055f}, {0.79f, 0.991f}, {1.092f, 0.84f}, {1.247f, 0.624f}, {1.242f, 0.532f},
        {1.158f, 0.512f}, {0.949f, 0.683f}, {0.653f, 0.769f}, {0.429f, 0.697f}, {0.291f, 0.51f},
        {0.302f, 0.283f}, {0.465f, 0.094f}, {0.736f, 0.014f}, {1.061f, 0.0f}, {1.55f, 0.0f}, {2.12f, 0.0f}, {2.87f, 0.0f}, {3.6f, 0.0f},
    }};
    static constexpr std::array<float, 24u> kTip{{
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.045f, 0.18f, 0.51f, 0.86f, 1.0f, 0.987f,
        0.68f, 0.28f, 0.05f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
    }};

    auto sampleLipCubic = [](int channel, float s) -> float {
        const float f = std::clamp(s, 0.0f, 1.0f) * static_cast<float>(kLip.size() - 1u);
        const int j = std::min(static_cast<int>(kLip.size()) - 2, static_cast<int>(std::floor(f)));
        const float u = f - static_cast<float>(j);
        auto read = [&](int idx) -> float {
            const std::size_t clamped = static_cast<std::size_t>(std::clamp(idx, 0, static_cast<int>(kLip.size()) - 1));
            return channel == 2 ? kTip[clamped] : kLip[clamped][static_cast<std::size_t>(channel)];
        };
        const float a = read(j - 1);
        const float b = read(j);
        const float c = read(j + 1);
        const float e = read(j + 2);
        return b + 0.5f * u * ((c - a) + u * (2.0f * a - 5.0f * b + 4.0f * c - e + u * (3.0f * (b - c) + e - a)));
    };

    const int cols = std::clamp(comp.Segments, 12, 96);
    const int rows = std::clamp(comp.Segments, 24, 96);
    const float H = comp.WaveHeight;
    const float L = comp.WaveLength;
    const float width = comp.Width;
    const float curl = Ramp(0.15f, 0.78f, comp.WavePhase);
    const float seedShift = static_cast<float>(comp.Seed % 101u) * 0.07f;

    // Shoaling gain modulates crest steepness near shore
    const ShoalingResult shoal = SolveShoaling(std::max(0.4f, comp.WaterDepth * 0.6f), kTwoPi / std::max(L, 1.0f));
    const float shoalGain = std::clamp(shoal.Gain, 0.85f, 1.65f);

    float peakY = -std::numeric_limits<float>::infinity();
    float maxTurnback = 0.0f;
    float foamSum = 0.0f;

    for (int i = 0; i < cols; ++i)
    {
        const float u = static_cast<float>(i) / static_cast<float>(cols - 1);
        const float x = (u - 0.5f) * width;
        const float edgeTaper = 1.0f - Ramp(0.32f, 0.5f, std::fabs(u - 0.5f));
        const float obliquity = std::sin(u * kPi * 2.0f + seedShift) * 0.25f;
        const float localCurl = std::clamp(curl * (0.72f + 0.45f * edgeTaper), 0.0f, 1.0f);

        float lastZ = -std::numeric_limits<float>::infinity();
        float columnTurnback = 0.0f;
        for (int j = 0; j < rows; ++j)
        {
            const float v = static_cast<float>(j) / static_cast<float>(rows - 1);
            const float lipZ = sampleLipCubic(0, v);
            const float lipY = std::max(0.0f, sampleLipCubic(1, v));
            const float tipW = std::clamp(sampleLipCubic(2, v), 0.0f, 1.0f);
            const float restZ = (v - 0.5f) * L;
            const float swellY = H * shoalGain * edgeTaper * 0.65f * std::exp(-((v - 0.42f) / 0.16f) * ((v - 0.42f) / 0.16f));

            const float z = restZ + (lipZ * (L / 7.2f) - restZ) * localCurl + obliquity;
            const float y = swellY + (lipY * H * shoalGain - swellY) * localCurl;
            const float runup = std::max(0.0f, (v - 0.68f) * comp.BeachSlope * L * 0.35f);
            const float finalY = y + runup * 0.15f;

            if (j > 0 && z < lastZ)
                columnTurnback += lastZ - z;
            lastZ = z;

            mesh.Vertices.push_back(MakeVertex({x, finalY, z}, {0.0f, 1.0f, 0.0f}, u, v));
            peakY = std::max(peakY, finalY);
            const float foam = std::clamp((tipW * 1.15f + (v > 0.72f ? (v - 0.72f) * 2.2f : 0.0f)) * localCurl, 0.0f, 1.0f) *
                               comp.FoamStrength;
            foamSum += foam;
        }
        maxTurnback = std::max(maxTurnback, columnTurnback);
    }

    for (int i = 0; i + 1 < cols; ++i)
    {
        for (int j = 0; j + 1 < rows; ++j)
        {
            const std::uint32_t a = static_cast<std::uint32_t>(i * rows + j);
            const std::uint32_t b = a + 1u;
            const std::uint32_t c = static_cast<std::uint32_t>((i + 1) * rows + j);
            const std::uint32_t d = c + 1u;
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(c);
            mesh.Indices.push_back(d);
        }
    }

    RecomputeSmoothNormals(mesh);
    stats.PeakHeight = std::isfinite(peakY) ? peakY : 0.0f;
    stats.BreakerTurnback = maxTurnback;
    stats.MeanFoam = mesh.Vertices.empty() ? 0.0f : foamSum / static_cast<float>(mesh.Vertices.size());
}

void AppendQuad(Mesh& mesh,
                const Mathematics::Vector3& p0,
                const Mathematics::Vector3& p1,
                const Mathematics::Vector3& p2,
                const Mathematics::Vector3& p3,
                const Mathematics::Vector3& nrm)
{
    const std::uint32_t base = static_cast<std::uint32_t>(mesh.Vertices.size());
    mesh.Vertices.push_back(MakeVertex(p0, nrm, 0.0f, 0.0f));
    mesh.Vertices.push_back(MakeVertex(p1, nrm, 1.0f, 0.0f));
    mesh.Vertices.push_back(MakeVertex(p2, nrm, 1.0f, 1.0f));
    mesh.Vertices.push_back(MakeVertex(p3, nrm, 0.0f, 1.0f));
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 1u);
    mesh.Indices.push_back(base + 2u);
    mesh.Indices.push_back(base + 0u);
    mesh.Indices.push_back(base + 2u);
    mesh.Indices.push_back(base + 3u);
}

void BuildIceSheetMesh(Mesh& mesh, const Components::WateryWaterBody& comp, WaterBodyStats& stats)
{
    // Connected-edge fractured ice sheet matching src/ice/fracture.js + src/ice/sheet.js.
    const IceFractureGraph graph = BuildIceFractureGraph(comp.Seed);
    const IceEdgeState edgeState = EvaluateIceEdgeResponse(comp.IceAge, comp.IceForce, comp.IceThickness);
    const float scale = comp.IceScale;
    const float visualThickness = std::max(0.06f, comp.IceThickness * scale * 2.8f);

    float peakY = -std::numeric_limits<float>::infinity();
    std::uint32_t pieceCount = 0u;

    for (const IceFracturePiece& piece : graph.Pieces)
    {
        if (piece.Polygon.size() < 3u)
            continue;
        ++pieceCount;

        const IceShardPose pose = EvaluateIceShardPose(piece, edgeState);
        const float pin = pose.Pinned;
        const float load = edgeState.Drop * pin;
        const float lean = (edgeState.Pitch + std::atan(edgeState.Bend / edgeState.Hinge)) * pin;
        const float rz = pose.Rz + lean;
        const float rx = pose.Rx;
        const float ry = pose.Ry;

        // Build simple XYZ rotation matrix
        const float cx = std::cos(rx), sx = std::sin(rx);
        const float cy = std::cos(ry), sy = std::sin(ry);
        const float cz = std::cos(rz), sz = std::sin(rz);

        auto xform = [&](float lx, float ly, float lz) -> Mathematics::Vector3 {
            const float dx = lx - piece.CenterX;
            const float dy = ly;
            const float dz = lz - piece.CenterZ;
            // Rotate X -> Y -> Z
            const float y1 = dy * cx - dz * sx;
            const float z1 = dy * sx + dz * cx;
            const float x2 = dx * cy + z1 * sy;
            const float z2 = -dx * sy + z1 * cy;
            const float x3 = x2 * cz - y1 * sz;
            const float y3 = x2 * sz + y1 * cz;
            const float descent = load * std::max(0.0f, 1.0f + piece.CenterX / edgeState.Hinge);
            return Mathematics::Vector3((x3 + piece.CenterX + pose.X) * scale,
                                        (y3 + pose.Y - descent) * scale,
                                        (z2 + piece.CenterZ + pose.Z) * scale);
        };

        const std::size_t n = piece.Polygon.size();
        const float topY = 0.231f * visualThickness / scale;
        const float botY = topY - visualThickness / scale;

        // Centroid fan triangulation for top and bottom faces (fast, clean, zero raw pointers).
        const Mathematics::Vector3 topCenter = xform(piece.CenterX, topY, piece.CenterZ);
        const Mathematics::Vector3 botCenter = xform(piece.CenterX, botY, piece.CenterZ);
        peakY = std::max(peakY, topCenter.y);

        const std::uint32_t topCenterIdx = static_cast<std::uint32_t>(mesh.Vertices.size());
        mesh.Vertices.push_back(MakeVertex(topCenter, {0.0f, 1.0f, 0.0f}, 0.5f, 0.5f));
        const std::uint32_t topRingStart = static_cast<std::uint32_t>(mesh.Vertices.size());
        for (std::size_t i = 0u; i < n; ++i)
        {
            const Mathematics::Vector3 p = xform(piece.Polygon[i][0], topY, piece.Polygon[i][1]);
            peakY = std::max(peakY, p.y);
            mesh.Vertices.push_back(MakeVertex(p, {0.0f, 1.0f, 0.0f}, piece.Polygon[i][0] * 0.5f + 0.5f, piece.Polygon[i][1] * 0.5f + 0.5f));
        }
        for (std::size_t i = 0u; i < n; ++i)
        {
            const std::uint32_t a = topRingStart + static_cast<std::uint32_t>(i);
            const std::uint32_t b = topRingStart + static_cast<std::uint32_t>((i + 1u) % n);
            mesh.Indices.push_back(topCenterIdx);
            mesh.Indices.push_back(b);
            mesh.Indices.push_back(a);
        }

        const std::uint32_t botCenterIdx = static_cast<std::uint32_t>(mesh.Vertices.size());
        mesh.Vertices.push_back(MakeVertex(botCenter, {0.0f, -1.0f, 0.0f}, 0.5f, 0.5f));
        const std::uint32_t botRingStart = static_cast<std::uint32_t>(mesh.Vertices.size());
        for (std::size_t i = 0u; i < n; ++i)
        {
            const Mathematics::Vector3 p = xform(piece.Polygon[i][0], botY, piece.Polygon[i][1]);
            mesh.Vertices.push_back(MakeVertex(p, {0.0f, -1.0f, 0.0f}, piece.Polygon[i][0] * 0.5f + 0.5f, piece.Polygon[i][1] * 0.5f + 0.5f));
        }
        for (std::size_t i = 0u; i < n; ++i)
        {
            const std::uint32_t a = botRingStart + static_cast<std::uint32_t>(i);
            const std::uint32_t b = botRingStart + static_cast<std::uint32_t>((i + 1u) % n);
            mesh.Indices.push_back(botCenterIdx);
            mesh.Indices.push_back(a);
            mesh.Indices.push_back(b);
        }

        // Closed fractured rim walls
        for (std::size_t i = 0u; i < n; ++i)
        {
            const std::size_t next = (i + 1u) % n;
            const Mathematics::Vector3 t0 = xform(piece.Polygon[i][0], topY, piece.Polygon[i][1]);
            const Mathematics::Vector3 t1 = xform(piece.Polygon[next][0], topY, piece.Polygon[next][1]);
            const Mathematics::Vector3 b0 = xform(piece.Polygon[i][0], botY, piece.Polygon[i][1]);
            const Mathematics::Vector3 b1 = xform(piece.Polygon[next][0], botY, piece.Polygon[next][1]);
            const float ex = t1.x - t0.x;
            const float ez = t1.z - t0.z;
            const float el = std::max(1e-5f, std::hypot(ex, ez));
            AppendQuad(mesh, t0, t1, b1, b0, {ez / el, 0.0f, -ex / el});
        }
    }

    stats.IcePieceCount = pieceCount;
    stats.IceStress = edgeState.Stress;
    stats.PeakHeight = std::isfinite(peakY) ? peakY : 0.0f;
}

} // namespace

std::uint64_t HashWateryWaterBody(const Components::WateryWaterBody& comp)
{
    Components::WateryWaterBody clean = comp;
    SanitizeWaterBodyComponent(clean);

    std::uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, clean.Seed);
    h = Hashing::HashCombine(h, clean.Kind);
    h = Hashing::HashCombine(h, clean.Preset);
    h = Hashing::HashCombine(h, clean.UsePondOutline ? 1ull : 0ull);
    h = Hashing::HashCombine(h, clean.CastsShadows ? 1ull : 0ull);
    h = HashFloatBits(h, clean.Width);
    h = HashFloatBits(h, clean.Depth);
    h = Hashing::HashCombine(h, static_cast<std::uint64_t>(clean.Segments));
    h = HashFloatBits(h, clean.WaterDepth);
    h = HashFloatBits(h, clean.WindSpeed);
    h = HashFloatBits(h, clean.WindAngleDegrees);
    h = HashFloatBits(h, clean.FlowSpeed);
    h = HashFloatBits(h, clean.TimePhase);
    h = HashFloatBits(h, clean.TemperatureC);
    h = HashFloatBits(h, clean.Clarity);
    h = HashFloatBits(h, clean.FoamStrength);
    h = HashFloatBits(h, clean.CausticsStrength);
    h = HashFloatBits(h, clean.ShoreFade);
    h = HashFloatBits(h, clean.Ior);
    h = HashFloatBits(h, clean.ShaftStrength);
    h = HashFloatBits(h, clean.RiverLength);
    h = HashFloatBits(h, clean.RiverWidth);
    h = HashFloatBits(h, clean.RiverSlope);
    h = HashFloatBits(h, clean.RiverMeander);
    h = HashFloatBits(h, clean.RapidsCalm);
    h = HashFloatBits(h, clean.WaveHeight);
    h = HashFloatBits(h, clean.WaveLength);
    h = HashFloatBits(h, clean.WavePhase);
    h = HashFloatBits(h, clean.BeachSlope);
    h = HashFloatBits(h, clean.IceThickness);
    h = HashFloatBits(h, clean.IceForce);
    h = HashFloatBits(h, clean.IceAge);
    h = HashFloatBits(h, clean.IceScale);
    h = Hashing::HashCombine(h, clean.Revision);
    return h == 0u ? 1u : h;
}

WateryJsMeshOutput BuildWateryWaterBodyMesh(const Components::WateryWaterBody& comp)
{
    Components::WateryWaterBody clean = comp;
    SanitizeWaterBodyComponent(clean);

    auto mesh = std::make_shared<Mesh>();
    mesh->Name = "WateryWaterBody";

    WaterBodyStats stats{};
    const auto kind = static_cast<WaterBodyKind>(clean.Kind);
    switch (kind)
    {
    case WaterBodyKind::River:
        BuildRiverMesh(*mesh, clean, stats);
        break;
    case WaterBodyKind::BreakingWave:
        BuildBreakingWaveMesh(*mesh, clean, stats);
        break;
    case WaterBodyKind::IceSheet:
        BuildIceSheetMesh(*mesh, clean, stats);
        break;
    case WaterBodyKind::Lake:
    default:
        BuildLakeMesh(*mesh, clean, stats);
        break;
    }

    stats.VertexCount = static_cast<std::uint32_t>(mesh->Vertices.size());
    stats.TriangleCount = static_cast<std::uint32_t>(mesh->Indices.size() / 3u);

    const Mathematics::BoundingBox bounds =
        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*mesh);
    mesh->MinBounds[0] = bounds.center.x - bounds.halfExtents.x;
    mesh->MinBounds[1] = bounds.center.y - bounds.halfExtents.y;
    mesh->MinBounds[2] = bounds.center.z - bounds.halfExtents.z;
    mesh->MaxBounds[0] = bounds.center.x + bounds.halfExtents.x;
    mesh->MaxBounds[1] = bounds.center.y + bounds.halfExtents.y;
    mesh->MaxBounds[2] = bounds.center.z + bounds.halfExtents.z;

    const WaterPresetParams& preset = GetWaterPreset(static_cast<WaterPreset>(clean.Preset));
    const Mathematics::Vector4 shallow = HexToLinearRgba(preset.ShallowHex, 1.0f);
    const Mathematics::Vector4 deep = HexToLinearRgba(preset.DeepHex, 1.0f);
    const float blendT = std::clamp(1.0f - clean.Clarity * 0.5f, 0.0f, 1.0f);
    const float iceBlend = (kind == WaterBodyKind::IceSheet) ? 0.92f : Ramp(0.0f, -4.0f, clean.TemperatureC) * 0.85f;

    Mathematics::Vector4 baseColor(
        shallow.x + (deep.x - shallow.x) * blendT,
        shallow.y + (deep.y - shallow.y) * blendT,
        shallow.z + (deep.z - shallow.z) * blendT,
        std::clamp(0.72f + (1.0f - clean.Clarity) * 0.22f, 0.65f, 0.96f));
    if (iceBlend > 0.001f)
    {
        baseColor.x = baseColor.x + (0.68f - baseColor.x) * iceBlend;
        baseColor.y = baseColor.y + (0.81f - baseColor.y) * iceBlend;
        baseColor.z = baseColor.z + (0.90f - baseColor.z) * iceBlend;
        baseColor.w = 0.95f;
    }

    WateryJsMeshOutput out{};
    out.CpuMesh = std::move(mesh);
    out.LocalBounds = bounds;
    out.BaseColor = baseColor;
    out.Roughness = std::clamp(0.06f + clean.WindSpeed * 0.015f + iceBlend * 0.34f, 0.04f, 0.55f);
    out.Metallic = 0.02f;
    out.DoubleSided = true;
    out.IsTreeOrFoliage = false;
    out.Hash = HashWateryWaterBody(clean);
    out.Stats = stats;
    return out;
}

} // namespace GameEngine::WateryJs
