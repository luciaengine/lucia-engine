#include "Rendering/Core/EulerianFlowSolver.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

// Adapted from RaySynapse engine/device/flow.hpp and flow.slang
// (MIT License, Copyright (c) 2026 georgevibing and contributors,
//  https://github.com/georgevibing/raysynapse/tree/d1572622bc64f60a27dc20725aca8b873c279552).

namespace GameEngine
{
namespace Rendering
{
namespace
{

constexpr uint32 kGroupX = 8u;
constexpr uint32 kGroupY = 4u;
constexpr uint32 kGroupZ = 4u;

void SetError(std::string* outError, const char* msg)
{
    if (outError)
        *outError = msg;
}

bool IsFiniteVec4(const Mathematics::Vector4& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::isfinite(v.w);
}

uint32 CellIndex(uint32 x, uint32 y, uint32 z, uint32 nx, uint32 ny)
{
    return x + nx * (y + ny * z);
}

Mathematics::Vector4 MinVec4(const Mathematics::Vector4& a, const Mathematics::Vector4& b)
{
    return Mathematics::Vector4(
        std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w));
}

Mathematics::Vector4 MaxVec4(const Mathematics::Vector4& a, const Mathematics::Vector4& b)
{
    return Mathematics::Vector4(
        std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w));
}

Mathematics::Vector4 LerpVec4(const Mathematics::Vector4& a, const Mathematics::Vector4& b, float t)
{
    return Mathematics::Vector4(
        Math::Lerp(a.x, b.x, t),
        Math::Lerp(a.y, b.y, t),
        Math::Lerp(a.z, b.z, t),
        Math::Lerp(a.w, b.w, t));
}

Mathematics::Vector4 SampleTransport(
    const std::vector<Mathematics::Vector4>& data,
    uint32 nx,
    uint32 ny,
    uint32 nz,
    float backX,
    float backY,
    float backZ,
    bool quadratic)
{
    const float qx = std::clamp(backX, 0.0f, static_cast<float>(nx - 1u));
    const float qy = std::clamp(backY, 0.0f, static_cast<float>(ny - 1u));
    const float qz = std::clamp(backZ, 0.0f, static_cast<float>(nz - 1u));

    const uint32 cx = std::min(static_cast<uint32>(qx), nx - 2u);
    const uint32 cy = std::min(static_cast<uint32>(qy), ny - 2u);
    const uint32 cz = std::min(static_cast<uint32>(qz), nz - 2u);
    const float wx = qx - static_cast<float>(cx);
    const float wy = qy - static_cast<float>(cy);
    const float wz = qz - static_cast<float>(cz);

    const uint32 dy = nx;
    const uint32 dz = nx * ny;
    const uint32 a = CellIndex(cx, cy, cz, nx, ny);
    const uint32 b = a + dy;
    const uint32 d = a + dz;
    const uint32 e = d + dy;

    const Mathematics::Vector4 a0 = data[a], a1 = data[a + 1u];
    const Mathematics::Vector4 b0 = data[b], b1 = data[b + 1u];
    const Mathematics::Vector4 d0 = data[d], d1 = data[d + 1u];
    const Mathematics::Vector4 e0 = data[e], e1 = data[e + 1u];

    const Mathematics::Vector4 linear = LerpVec4(
        LerpVec4(LerpVec4(a0, a1, wx), LerpVec4(b0, b1, wx), wy),
        LerpVec4(LerpVec4(d0, d1, wx), LerpVec4(e0, e1, wx), wy),
        wz);
    if (!quadratic)
        return linear;

    const uint32 mx = std::clamp(static_cast<uint32>(qx + 0.5f), 1u, nx - 2u);
    const uint32 my = std::clamp(static_cast<uint32>(qy + 0.5f), 1u, ny - 2u);
    const uint32 mz = std::clamp(static_cast<uint32>(qz + 0.5f), 1u, nz - 2u);
    const uint32 mid = CellIndex(mx, my, mz, nx, ny);
    const Mathematics::Vector4 twice = data[mid] * 2.0f;
    const float ex = 0.5f * wx * (1.0f - wx);
    const float ey = 0.5f * wy * (1.0f - wy);
    const float ez = 0.5f * wz * (1.0f - wz);
    Mathematics::Vector4 corrected = linear -
        ((data[mid - 1u] + data[mid + 1u] - twice) * ex +
         (data[mid - dy] + data[mid + dy] - twice) * ey +
         (data[mid - dz] + data[mid + dz] - twice) * ez);

    const Mathematics::Vector4 low = MinVec4(MinVec4(MinVec4(a0, a1), MinVec4(b0, b1)),
                                             MinVec4(MinVec4(d0, d1), MinVec4(e0, e1)));
    const Mathematics::Vector4 high = MaxVec4(MaxVec4(MaxVec4(a0, a1), MaxVec4(b0, b1)),
                                              MaxVec4(MaxVec4(d0, d1), MaxVec4(e0, e1)));

    const auto blendChannel = [](float lin, float cor, float lo, float hi) {
        const float w = 1.0f - 0.42f * Math::SmoothStep(0.11f, 0.46f, hi - lo);
        return Math::Lerp(lin, std::clamp(cor, lo, hi), w);
    };
    return Mathematics::Vector4(
        blendChannel(linear.x, corrected.x, low.x, high.x),
        blendChannel(linear.y, corrected.y, low.y, high.y),
        blendChannel(linear.z, corrected.z, low.z, high.z),
        blendChannel(linear.w, corrected.w, low.w, high.w));
}

} // namespace

std::optional<EulerianFlowLayout> ComputeEulerianFlowLayout(
    const EulerianFlowParams& params,
    std::string* outError)
{
    if (!IsFiniteVec4(params.GridAndCellSize) || !IsFiniteVec4(params.OriginAndDeltaTime) ||
        !IsFiniteVec4(params.InflowAndSpeedLimit) || !IsFiniteVec4(params.Options))
    {
        SetError(outError, "Flow parameters must be finite");
        return std::nullopt;
    }

    uint32 dims[3]{};
    for (int i = 0; i < 3; ++i)
    {
        const float d = params.GridAndCellSize[i];
        if (d < static_cast<float>(kEulerianFlowMinDim) ||
            d > static_cast<float>(kEulerianFlowMaxDim) ||
            d != std::floor(d))
        {
            SetError(outError, "Flow grid dimensions must be integers in [3, 2048]");
            return std::nullopt;
        }
        dims[i] = static_cast<uint32>(d);
    }

    if (params.GridAndCellSize.w <= 0.0f || params.OriginAndDeltaTime.w <= 0.0f ||
        params.InflowAndSpeedLimit.w < 0.0f || params.Options.x < 0.0f || params.Options.x > 1.0f ||
        (params.Options.y != 0.0f && params.Options.y != 1.0f))
    {
        SetError(outError, "Check flow spacing, delta time, speed cap, pressure retention, and advection flag");
        return std::nullopt;
    }

    const uint64 cells = static_cast<uint64>(dims[0]) * static_cast<uint64>(dims[1]) * static_cast<uint64>(dims[2]);
    if (cells > kEulerianFlowMaxCells)
    {
        SetError(outError, "Flow grid exceeds 2^28 cells");
        return std::nullopt;
    }

    EulerianFlowLayout layout{};
    layout.CellCount = static_cast<uint32>(cells);
    layout.GroupCountX = (dims[0] + kGroupX - 1u) / kGroupX;
    layout.GroupCountY = (dims[1] + kGroupY - 1u) / kGroupY;
    layout.GroupCountZ = (dims[2] + kGroupZ - 1u) / kGroupZ;
    layout.FieldBufferBytes = cells * sizeof(Mathematics::Vector4);
    layout.PressureBufferBytes = cells * sizeof(Mathematics::Vector2);
    return layout;
}

std::vector<EulerianFlowDispatch> BuildEulerianFlowSchedule(uint32 pressureIterations)
{
    std::vector<EulerianFlowDispatch> schedule;
    schedule.reserve(static_cast<size_t>(pressureIterations) + 3u);

    // 1. Advect velocity & scalar field: slot 0 -> slot 1
    schedule.push_back(EulerianFlowDispatch{EulerianFlowKernel::Advect, 0u, 1u, 0u, 1u, 0u, 1u});
    // 2. Compute divergence from slot 1 into pressure slot 1 (reading slot 0 for warm start)
    schedule.push_back(EulerianFlowDispatch{EulerianFlowKernel::Divergence, 1u, 0u, 1u, 0u, 0u, 1u});

    // 3. Jacobi pressure solve ping-ponging pressure slots.
    uint32 pRead = 1u;
    uint32 pWrite = 0u;
    for (uint32 iter = 0; iter < pressureIterations; ++iter)
    {
        schedule.push_back(EulerianFlowDispatch{EulerianFlowKernel::Pressure, 1u, 0u, 1u, 0u, pRead, pWrite});
        std::swap(pRead, pWrite);
    }

    // 4. Project velocity slot 1 -> slot 0 using converged pressure in pRead; copy field slot 1 -> slot 0.
    schedule.push_back(EulerianFlowDispatch{EulerianFlowKernel::Project, 1u, 0u, 1u, 0u, pRead, pWrite});
    return schedule;
}

bool StepEulerianFlowCpu(
    const EulerianFlowParams& params,
    uint32 pressureIterations,
    std::vector<Mathematics::Vector4>& velocity,
    std::vector<Mathematics::Vector4>& field,
    std::vector<Mathematics::Vector2>& pressure,
    std::string* outError)
{
    const auto layoutOpt = ComputeEulerianFlowLayout(params, outError);
    if (!layoutOpt)
        return false;

    const uint32 n = layoutOpt->CellCount;
    if (velocity.size() != n || field.size() != n || pressure.size() != n)
    {
        SetError(outError, "Solver buffers must match grid cell count");
        return false;
    }

    const uint32 nx = static_cast<uint32>(params.GridAndCellSize.x);
    const uint32 ny = static_cast<uint32>(params.GridAndCellSize.y);
    const uint32 nz = static_cast<uint32>(params.GridAndCellSize.z);
    const uint32 dy = nx;
    const uint32 dz = nx * ny;
    const float dtOverH = params.OriginAndDeltaTime.w / params.GridAndCellSize.w;
    const bool quadratic = params.Options.y != 0.0f;
    const float retain = params.Options.x;
    const float speedCap = params.InflowAndSpeedLimit.w;

    std::vector<Mathematics::Vector4> velSlots[2] = {velocity, velocity};
    std::vector<Mathematics::Vector4> fieldSlots[2] = {field, field};
    std::vector<Mathematics::Vector2> pressSlots[2] = {pressure, pressure};

    const auto schedule = BuildEulerianFlowSchedule(pressureIterations);
    for (const EulerianFlowDispatch& pass : schedule)
    {
        const auto& vIn = velSlots[pass.ReadVelocitySlot];
        auto& vOut = velSlots[pass.WriteVelocitySlot];
        const auto& fIn = fieldSlots[pass.ReadFieldSlot];
        auto& fOut = fieldSlots[pass.WriteFieldSlot];
        const auto& pIn = pressSlots[pass.ReadPressureSlot];
        auto& pOut = pressSlots[pass.WritePressureSlot];

        for (uint32 z = 0; z < nz; ++z)
        {
            for (uint32 y = 0; y < ny; ++y)
            {
                for (uint32 x = 0; x < nx; ++x)
                {
                    const uint32 i = CellIndex(x, y, z, nx, ny);
                    if (pass.Kernel == EulerianFlowKernel::Advect)
                    {
                        const Mathematics::Vector4 v = vIn[i];
                        const float bx = static_cast<float>(x) - v.x * dtOverH;
                        const float by = static_cast<float>(y) - v.y * dtOverH;
                        const float bz = static_cast<float>(z) - v.z * dtOverH;
                        vOut[i] = SampleTransport(vIn, nx, ny, nz, bx, by, bz, false);
                        fOut[i] = SampleTransport(fIn, nx, ny, nz, bx, by, bz, quadratic);
                    }
                    else if (pass.Kernel == EulerianFlowKernel::Divergence)
                    {
                        const Mathematics::Vector4 v = vIn[i];
                        if (v.w < -1.5f)
                        {
                            pOut[i] = Mathematics::Vector2(0.0f, kEulerianFlowSolidPressureMarker);
                            continue;
                        }
                        float fx = v.x, fy = v.y, fz = v.z;
                        if (x + 1u < nx && vIn[i + 1u].w < -1.5f) fx = 0.0f;
                        if (y + 1u < ny && vIn[i + dy].w < -1.5f) fy = 0.0f;
                        if (z + 1u < nz && vIn[i + dz].w < -1.5f) fz = 0.0f;
                        float ix = x > 0u ? vIn[i - 1u].x : params.InflowAndSpeedLimit.x;
                        float iy = y > 0u ? vIn[i - dy].y : params.InflowAndSpeedLimit.y;
                        float iz = z > 0u ? vIn[i - dz].z : params.InflowAndSpeedLimit.z;
                        const float initial = retain > 0.0f ? retain * pIn[i].x : 0.0f;
                        pOut[i] = Mathematics::Vector2(initial, (fx - ix) + (fy - iy) + (fz - iz));
                    }
                    else if (pass.Kernel == EulerianFlowKernel::Pressure)
                    {
                        Mathematics::Vector2 p = pIn[i];
                        if (p.y != kEulerianFlowSolidPressureMarker)
                        {
                            const auto neighbor = [&](uint32 j) {
                                const Mathematics::Vector2 np = pIn[j];
                                return np.y == kEulerianFlowSolidPressureMarker ? p.x : np.x;
                            };
                            float s = x > 0u ? neighbor(i - 1u) : p.x;
                            s += y > 0u ? neighbor(i - dy) : p.x;
                            s += z > 0u ? neighbor(i - dz) : p.x;
                            s += x + 1u < nx ? neighbor(i + 1u) : p.x;
                            s += y + 1u < ny ? neighbor(i + dy) : p.x;
                            s += z + 1u < nz ? neighbor(i + dz) : p.x;
                            p.x = (s - p.y) / 6.0f;
                        }
                        pOut[i] = p;
                    }
                    else
                    {
                        const Mathematics::Vector2 p = pIn[i];
                        Mathematics::Vector4 v = vIn[i];
                        if (p.y != kEulerianFlowSolidPressureMarker)
                        {
                            const auto projectFace = [&](uint32 j, float faceV) {
                                const Mathematics::Vector2 np = pIn[j];
                                return np.y == kEulerianFlowSolidPressureMarker ? 0.0f : (faceV + p.x - np.x);
                            };
                            v.x = x + 1u < nx ? projectFace(i + 1u, v.x) : (v.x + p.x);
                            v.y = y + 1u < ny ? projectFace(i + dy, v.y) : (v.y + p.x);
                            v.z = z + 1u < nz ? projectFace(i + dz, v.z) : (v.z + p.x);
                            if (speedCap > 0.0f)
                            {
                                const float speed = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
                                const float scale = std::min(1.0f, speedCap / std::max(0.001f, speed));
                                v.x *= scale;
                                v.y *= scale;
                                v.z *= scale;
                            }
                        }
                        else
                        {
                            v = Mathematics::Vector4(0.0f, 0.0f, 0.0f, 0.0f);
                        }
                        vOut[i] = v;
                        fOut[i] = fIn[i];
                    }
                }
            }
        }
    }

    velocity = std::move(velSlots[0]);
    field = std::move(fieldSlots[0]);
    pressure = std::move(pressSlots[schedule.back().ReadPressureSlot]);
    return true;
}

} // namespace Rendering
} // namespace GameEngine
