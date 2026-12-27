// Provenance: Adapted from dxu/water-shader-lab (docs/sheets.mjs, docs/spray.mjs,
// commit bf1067cab3e03102cfd21e085b76300ed6147f71) under the MIT License
// (Copyright (c) 2026 dxu).

#include "Ocean/ShallowWaterSpray.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Ocean
{
namespace
{
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kGravity = 9.81f;

size_t SheetIndex(uint32_t row, int col)
{
    const int wrapped = (col + static_cast<int>(kShallowWaterSheetAround)) % static_cast<int>(kShallowWaterSheetAround);
    return static_cast<size_t>(row) * kShallowWaterSheetAround + static_cast<size_t>(wrapped);
}

} // namespace

float ShallowWaterSpray::Random01()
{
    m_Seed = m_Seed * 1664525u + 1013904223u;
    return static_cast<float>(m_Seed) / 4294967296.0f;
}

void ShallowWaterSpray::Clear()
{
    m_TrailCount = 0.0f;
    m_NextBow = 0.0f;
    m_ActiveSheetCount = 0u;
    m_Sheets.clear();
    m_Droplets.clear();
    m_Requests.clear();
    m_SheetVertices.clear();
    m_DropletsGPU.clear();
}

void ShallowWaterSpray::CastSheet(const ShallowWaterImpact& hit)
{
    if (m_Sheets.size() >= kShallowWaterMaxSheets)
        m_Sheets.erase(m_Sheets.begin());

    Sheet s{};
    s.Hit = hit;
    s.Age = 0.0f;
    s.Cols.resize(kShallowWaterSheetAround);
    const float strength = std::sqrt(std::max(0.01f, hit.Power));
    const float duration = strength * (hit.Entry ? 0.16f : 0.131f);

    for (uint32_t i = 0u; i < kShallowWaterSheetAround; ++i)
    {
        const float angle = kTwoPi * static_cast<float>(i) / static_cast<float>(kShallowWaterSheetAround) + hit.Phase;
        const float b = angle + 0.11f * std::cos(4.0f * angle + hit.Phase);
        const float arc = 0.44f * std::sin(3.0f * b + hit.Phase) +
                          0.27f * std::cos(5.0f * b - hit.Phase) +
                          0.18f * std::sin(8.0f * b - 3.0f * hit.Phase);
        const float finger = 0.52f * std::cos(12.0f * angle - hit.Phase) +
                             0.33f * std::sin(19.0f * angle + hit.Phase) +
                             0.24f * std::cos(31.0f * angle + 2.0f * hit.Phase);
        SheetCol c{};
        c.Nx = std::cos(angle);
        c.Nz = std::sin(angle);
        c.Lift = strength * (hit.Entry ? 2.16f : 1.99f) * (1.055f + 0.33f * arc + 0.136f * finger);
        c.Side = 0.18f * std::cos(6.0f * b - hit.Phase) + 0.052f * std::sin(18.0f * angle + hit.Phase);
        c.Spread = (hit.Entry ? 1.68f : 1.56f) + 0.32f * std::cos(4.0f * b - 2.0f * hit.Phase) +
                   0.26f * arc + 0.091f * finger;
        c.Start = 0.004f + 0.009f * (1.0f - arc);
        c.End = c.Start + duration * (0.93f + 0.14f * arc);
        c.Offset = 0.018f * arc + 0.007f * finger;
        c.Arc = arc;
        c.Finger = finger;
        if (hit.Bow.Active)
        {
            const float front = c.Nx * hit.Bow.Nx + c.Nz * hit.Bow.Nz;
            const float lobe = std::max(0.0f, 1.0f - std::pow((front - 0.54f) / 0.5f, 2.0f));
            c.Lift *= lobe * 0.91f;
            c.Spread *= 0.79f;
            c.Active = lobe > 0.03f;
        }
        else
        {
            c.Active = true;
        }
        s.Cols[i] = c;
    }

    s.StrengthAt.assign(kShallowWaterSheetPoints, 0.0f);
    for (uint32_t j = 0u; j < kShallowWaterSheetRows; ++j)
    {
        const float u = static_cast<float>(j) / static_cast<float>(kShallowWaterSheetRows - 1u);
        for (uint32_t i = 0u; i < kShallowWaterSheetAround; ++i)
        {
            const SheetCol& c = s.Cols[i];
            if (!c.Active)
                continue;
            const float t = kTwoPi * static_cast<float>(i) / static_cast<float>(kShallowWaterSheetAround) + hit.Phase;
            const float spots = 0.41f * std::sin(11.0f * t + u * 11.0f + hit.Phase) +
                                0.33f * std::sin(17.0f * t - u * 14.0f - hit.Phase) +
                                0.28f * std::cos(t * 24.0f + u * 9.0f) +
                                0.15f * std::cos(38.0f * t - u * 23.0f - hit.Phase);
            s.StrengthAt[SheetIndex(j, static_cast<int>(i))] =
                strength * (0.145f + 0.021f * c.Arc + 0.017f * c.Finger + 0.053f * spots +
                            0.045f * u + (hit.Entry ? 0.017f : 0.0f));
        }
    }

    s.Edge.assign(kShallowWaterSheetPoints, 1.0f);
    s.Origin.assign(kShallowWaterSheetPoints * 6u, 0.0f);
    s.Born.assign(kShallowWaterSheetPoints, 0u);
    m_Sheets.push_back(std::move(s));
}

void ShallowWaterSpray::Launch(float x, float z, float vx, float vy, float vz,
                               float r, float light, float age, float y, bool hasY,
                               const ShallowWaterSimulation& sim)
{
    if (m_Droplets.size() >= kShallowWaterMaxDroplets)
        return;
    Droplet d{};
    d.X = x;
    d.Z = z;
    d.Y = hasY ? y : (sim.SampleWaveHeightOnlyLocal(x, z) + r * 0.48f);
    d.Vx = vx;
    d.Vy = vy;
    d.Vz = vz;
    d.R = r;
    d.Light = light;
    d.Age = age;
    m_Droplets.push_back(d);
}

void ShallowWaterSpray::Detach(float x, float y, float z, float vx, float vy, float vz,
                               float stretch, bool lip, float dt, bool beading,
                               const ShallowWaterSimulation& sim)
{
    if (m_Droplets.size() >= kShallowWaterMaxDroplets)
        return;
    if (Random01() > (lip ? 0.76f : 0.079f))
        return;
    if (y < sim.SampleWaveHeightOnlyLocal(x, z) + 0.006f)
        return;

    const float r = (0.0047f + 0.0045f * Random01()) / (1.0f + stretch * 0.113f);
    if (beading)
        vy += 0.09f + 0.56f * Random01();
    Launch(x, z, vx + 0.17f * RandomSigned(), vy + 0.24f * RandomSigned(), vz + 0.17f * RandomSigned(),
           r, 0.7f + 0.3f * Random01(), -dt, y, true, sim);
    if (Random01() < 0.61f)
    {
        Launch(x, z, vx + 0.36f * RandomSigned(), vy + 0.57f * RandomSigned(), vz + 0.36f * RandomSigned(),
               r * 0.48f, 0.83f, -dt, y, true, sim);
    }
}

void ShallowWaterSpray::OnImpact(const ShallowWaterImpact& hit)
{
    CastSheet(hit);
    const int count = static_cast<int>(std::ceil((hit.Entry ? 21.0f : 14.0f) * hit.Power));
    for (int i = 0; i < count; ++i)
    {
        const float theta = kTwoPi * (static_cast<float>(i) + 0.43f * RandomSigned()) /
                            static_cast<float>(std::max(1, count)) + hit.Phase;
        SprayRequest q{};
        q.Hit = hit;
        q.Time = 0.022f + 0.048f * Random01();
        q.Theta = theta;
        q.Lift = 1.84f + Random01();
        q.Spread = 1.24f + 0.73f * Random01();
        q.Count = 7;
        q.Center = false;
        m_Requests.push_back(q);
    }
    if (!hit.Entry)
    {
        for (int i = 0; i < 5; ++i)
        {
            SprayRequest q{};
            q.Hit = hit;
            q.Time = 0.135f + 0.033f * Random01();
            q.Theta = kTwoPi * Random01();
            q.Lift = 1.21f + 0.69f * Random01();
            q.Spread = 0.23f + 0.48f * Random01();
            q.Count = 7;
            q.Center = true;
            m_Requests.push_back(q);
        }
    }
}

void ShallowWaterSpray::Shed(const SprayRequest& q, const ShallowWaterSimulation& sim)
{
    const float nx = std::cos(q.Theta);
    const float nz = std::sin(q.Theta);
    const float target = q.Center ? 0.0f : (q.Hit.Radius + q.Hit.Speed * q.Hit.Age);

    float level = -1.0e9f;
    float r = 0.0f;
    for (int j = -4; j <= 4; ++j)
    {
        const float d = std::max(0.0f, target + static_cast<float>(j) * 0.013f);
        const float h = sim.SampleLocal(q.Hit.X + d * nx, q.Hit.Z + d * nz);
        if (h > level)
        {
            level = h;
            r = d;
        }
    }
    if (level < 0.002f)
        return;

    const float rootP = std::sqrt(std::max(0.01f, q.Hit.Power));
    const float energy = rootP * std::clamp(0.76f + level * 4.6f, 0.72f, 1.38f);
    const float outward = q.Spread * energy;
    for (int j = 0; j < q.Count; ++j)
    {
        const bool mist = !q.Center || j > 3;
        const float side = (mist ? 0.028f : 0.013f) * RandomSigned();
        const float radius = mist ? (0.0014f + 0.0022f * Random01()) : (0.00245f + 0.0037f * Random01());
        const float tangent = (mist ? 0.48f : 0.135f) * RandomSigned();
        const float speed = outward + (mist ? 0.62f : 0.21f) * RandomSigned();
        const float vy = std::clamp(q.Lift * energy + (mist ? 0.93f : 0.38f) * RandomSigned(), 0.33f, 2.8f);
        const float ox = r + 0.018f * RandomSigned();
        Launch(q.Hit.X + ox * nx - side * nz, q.Hit.Z + ox * nz + side * nx,
               speed * nx - tangent * nz, vy, speed * nz + tangent * nx,
               radius * rootP, 0.67f + 0.33f * Random01(), -0.015f * Random01(), 0.0f, false, sim);
    }
}

void ShallowWaterSpray::Trail(float localX, float localZ, float radius,
                              float vx, float vz, float vy, float simTime)
{
    const float speed = std::hypot(vx, vz);
    const float drive = std::min(2.65f, std::max(0.0f, speed - 0.38f) + std::abs(vy) * 0.39f);
    if (drive < 0.025f)
        return;
    m_TrailCount += (8.0f + drive * 95.0f) / 60.0f;
    const float heading = std::atan2(vz, vx);

    if (speed > 1.28f && simTime >= m_NextBow)
    {
        m_NextBow = simTime + 0.105f;
        ShallowWaterImpact bowHit{};
        bowHit.X = localX;
        bowHit.Z = localZ;
        bowHit.Radius = radius + 0.007f;
        bowHit.Speed = 0.26f;
        bowHit.Power = 0.14f * speed;
        bowHit.Phase = heading + Random01() * kTwoPi;
        bowHit.Bow = {true, vx / speed, vz / speed, vx, vz};
        CastSheet(bowHit);
    }

    while (m_TrailCount >= 1.0f && m_Droplets.size() < kShallowWaterMaxDroplets)
    {
        m_TrailCount -= 1.0f;
        const float sign = RandomSigned() >= 0.0f ? 1.0f : -1.0f;
        const float angle = heading + sign * (0.66f + 0.72f * Random01());
        const float nx = std::cos(angle);
        const float nz = std::sin(angle);
        const float kick = 0.17f + drive * (0.16f + Random01() * 0.32f);
        Droplet d{};
        d.X = localX + nx * (radius + 0.012f);
        d.Z = localZ + nz * (radius + 0.012f);
        d.Y = 0.005f;
        d.Vx = vx * 0.62f + nx * kick;
        d.Vy = 0.12f + Random01() * (0.24f + 0.52f * drive);
        d.Vz = vz * 0.62f + nz * kick;
        d.R = 0.0018f + 0.0048f * Random01();
        d.Light = 0.83f;
        d.Age = 0.0f;
        m_Droplets.push_back(d);
    }
}

void ShallowWaterSpray::StepSheets(float dt, const ShallowWaterSimulation& sim)
{
    m_SheetVertices.clear();
    m_ActiveSheetCount = 0u;
    if (m_Sheets.empty())
        return;

    m_SheetVertices.reserve(m_Sheets.size() * kShallowWaterSheetPoints);
    size_t alive = 0u;

    for (size_t sIdx = 0u; sIdx < m_Sheets.size(); ++sIdx)
    {
        Sheet& s = m_Sheets[sIdx];
        s.Age += dt;
        const bool expiredByImpact = s.Hit.Id != 0u && sim.IsImpactExpired(s.Hit.Id);
        if (s.Age > 0.36f || expiredByImpact)
            continue;

        const size_t baseOffset = m_SheetVertices.size();
        m_SheetVertices.resize(baseOffset + kShallowWaterSheetPoints);

        const float vx = s.Hit.Bow.Active ? s.Hit.Bow.Vx : 0.0f;
        const float vz = s.Hit.Bow.Active ? s.Hit.Bow.Vz : 0.0f;
        const float age = s.Age;

        for (uint32_t i = 0u; i < kShallowWaterSheetAround; ++i)
        {
            SheetCol& c = s.Cols[i];
            const float d = s.Hit.Radius + age * s.Hit.Speed + c.Offset;
            const float x = s.Hit.X + d * c.Nx + vx * age;
            const float z = s.Hit.Z + d * c.Nz + vz * age;
            const float y = sim.SampleLocal(x, z);
            const float lastHeight = c.HasHeight ? c.Height : y;
            c.Height = y;
            c.HasHeight = true;

            for (uint32_t j = 0u; j < kShallowWaterSheetRows; ++j)
            {
                const size_t k = SheetIndex(j, static_cast<int>(i));
                const size_t o = k * 6u;
                const float u = static_cast<float>(j) / static_cast<float>(kShallowWaterSheetRows - 1u);
                const float a = age - c.Start - u * (c.End - c.Start);
                auto& dst = m_SheetVertices[baseOffset + k];
                if (a <= 0.0f || j == kShallowWaterSheetRows - 1u || !c.Active)
                {
                    dst.PosLocalEdge = {x, y - 0.012f, z, 0.0f};
                    continue;
                }
                if (!s.Born[k])
                {
                    s.Born[k] = 1u;
                    const float roll = std::exp(-u * 9.0f);
                    const float spread = c.Spread * (1.0f - 0.28f * std::sin(kPi * u)) + 0.255f * roll +
                                         0.077f * std::sin(11.0f * u + s.Hit.Phase + 3.0f * c.Arc) +
                                         0.051f * std::sin(15.0f * u + 2.0f * c.Finger);
                    const float side = c.Side * (1.0f - 0.9f * u) + 0.075f * std::sin(12.0f * u + 6.0f * c.Arc);
                    s.Origin[o + 0u] = x - (c.Nx * s.Hit.Speed + vx) * a;
                    s.Origin[o + 1u] = Math::Lerp(y, lastHeight, a / std::max(dt, 1.0e-4f)) - 0.004f;
                    s.Origin[o + 2u] = z - (c.Nz * s.Hit.Speed + vz) * a;
                    s.Origin[o + 3u] = c.Nx * spread - c.Nz * side + vx * 0.76f;
                    s.Origin[o + 4u] = c.Lift * (1.0f - 0.65f * u - 0.155f * roll) +
                                       0.085f * std::sin(8.0f * u + c.Arc * 3.0f) +
                                       0.036f * std::cos(19.0f * u + 4.0f * c.Finger);
                    s.Origin[o + 5u] = c.Nz * spread + c.Nx * side + vz * 0.76f;
                }
                dst.PosLocalEdge = {
                    s.Origin[o + 0u] + a * s.Origin[o + 3u],
                    s.Origin[o + 1u] + a * (s.Origin[o + 4u] - 0.5f * kGravity * a),
                    s.Origin[o + 2u] + a * s.Origin[o + 5u],
                    0.0f,
                };
            }
        }

        bool remains = false;
        const float areaScale = 0.000065f + 0.002f * s.Hit.Radius;
        for (uint32_t j = 0u; j < kShallowWaterSheetRows; ++j)
        {
            const float u = static_cast<float>(j) / static_cast<float>(kShallowWaterSheetRows - 1u);
            for (uint32_t i = 0u; i < kShallowWaterSheetAround; ++i)
            {
                const size_t k = SheetIndex(j, static_cast<int>(i));
                const SheetCol& c = s.Cols[i];
                const auto& l = m_SheetVertices[baseOffset + SheetIndex(j, static_cast<int>(i) - 1)].PosLocalEdge;
                const auto& r = m_SheetVertices[baseOffset + SheetIndex(j, static_cast<int>(i) + 1)].PosLocalEdge;
                const size_t topIdx = (j == 0u) ? k : (k - kShallowWaterSheetAround);
                const size_t botIdx = (j == kShallowWaterSheetRows - 1u) ? k : (k + kShallowWaterSheetAround);
                const auto& top = m_SheetVertices[baseOffset + topIdx].PosLocalEdge;
                const auto& bot = m_SheetVertices[baseOffset + botIdx].PosLocalEdge;

                const float ax = r.x - l.x, ay = r.y - l.y, az = r.z - l.z;
                const float bx = bot.x - top.x, by = bot.y - top.y, bz = bot.z - top.z;
                const float nx = ay * bz - az * by;
                const float ny = az * bx - ax * bz;
                const float nz = ax * by - ay * bx;
                const float area = std::sqrt(nx * nx + ny * ny + nz * nz);
                const float inv = 1.0f / std::max(1.0e-7f, area);

                const float stretch = std::min(4.0f, area / areaScale);
                const float left = s.StrengthAt[k] - age - 0.008f * stretch;
                const float old = s.Edge[k];
                const float margin = s.Edge[k] = std::min(left, old - dt * 0.58f);
                const float release = age - c.Start - u * (c.End - c.Start);

                auto& dst = m_SheetVertices[baseOffset + k];
                dst.PosLocalEdge.w = std::min(margin / 0.024f, release / 0.022f + 0.25f);
                dst.NormalU = {nx * inv, ny * inv, nz * inv, u};
                dst.StretchPad = {stretch, 0.0f, 0.0f, 0.0f};
                if (margin > 0.0f)
                    remains = true;

                const bool beading = (j == 1u && (i % 3u) == 0u && release >= 0.031f &&
                                      release < 0.031f + dt && margin > 0.0f);
                if ((beading || (old > 0.0f && margin <= 0.0f)) && s.Born[k] && release > 0.005f)
                {
                    const size_t o = k * 6u;
                    Detach(dst.PosLocalEdge.x, dst.PosLocalEdge.y, dst.PosLocalEdge.z,
                           s.Origin[o + 3u], s.Origin[o + 4u] - kGravity * release, s.Origin[o + 5u],
                           stretch, j == 0u || beading, dt, beading, sim);
                }
            }
        }

        if (remains)
        {
            if (alive != sIdx)
                m_Sheets[alive] = std::move(s);
            ++alive;
        }
        else
        {
            m_SheetVertices.resize(baseOffset);
        }
    }

    m_Sheets.resize(alive);
    m_ActiveSheetCount = static_cast<uint32_t>(alive);
}

void ShallowWaterSpray::Step(float dt, ShallowWaterSimulation& sim,
                             const Mathematics::Vector3& bodyLocalPos, float bodyRadius, bool hasBody)
{
    StepSheets(dt, sim);

    size_t delayed = 0u;
    for (size_t i = 0u; i < m_Requests.size(); ++i)
    {
        SprayRequest& q = m_Requests[i];
        if (q.Hit.Id != 0u && sim.IsImpactExpired(q.Hit.Id))
            continue;
        q.Hit.Age += dt;
        if (q.Hit.Age >= q.Time)
        {
            Shed(q, sim);
        }
        else
        {
            if (delayed != i)
                m_Requests[delayed] = q;
            ++delayed;
        }
    }
    m_Requests.resize(delayed);

    m_DropletsGPU.clear();
    m_DropletsGPU.reserve(m_Droplets.size());
    const float bodyRadSq = bodyRadius * bodyRadius;

    size_t live = 0u;
    for (size_t i = 0u; i < m_Droplets.size(); ++i)
    {
        Droplet d = m_Droplets[i];
        d.Age += dt;
        const float interval = std::min(dt, d.Age);
        const float damping = std::exp(-0.00185f * interval / std::max(d.R, 1.0e-4f));
        const float oldY = d.Y;
        d.X += interval * d.Vx;
        d.Z += interval * d.Vz;
        d.Y += interval * (d.Vy - 0.5f * kGravity * interval);
        d.Vx *= damping;
        d.Vz *= damping;
        d.Vy = (d.Vy - interval * kGravity) * damping;

        if (hasBody)
        {
            const float dx = d.X - bodyLocalPos.x;
            const float dy = d.Y - bodyLocalPos.y;
            const float dz = d.Z - bodyLocalPos.z;
            if (dx * dx + dy * dy + dz * dz < bodyRadSq)
                continue;
        }

        const float h = sim.SampleWaveHeightOnlyLocal(d.X, d.Z);
        if ((d.Y < h && d.Age > 0.024f) || d.Age > 1.4f)
        {
            if (d.R > 0.0039f && d.Vy < -0.2f && oldY >= h - 0.016f)
            {
                const float force = std::clamp(std::pow(d.R / 0.009f, 2.0f) * (-d.Vy) * 0.28f, 0.047f, 0.52f);
                sim.Push(d.X, d.Z, 0.028f + d.R * 3.9f, -force, force * 0.82f);
            }
            continue;
        }

        const float speed = std::sqrt(d.Vx * d.Vx + d.Vy * d.Vy + d.Vz * d.Vz);
        const float stretch = 1.0f + 0.15f * speed + 1.48f * std::exp(-32.0f * d.Age) +
                              0.08f * std::sin(64.0f * d.Age + d.Light * 56.0f);

        ShallowWaterDropletGPU gpu{};
        gpu.PosLocalRadius = {d.X, d.Y, d.Z, d.R};
        gpu.VelStretch = {d.Vx, d.Vy, d.Vz, stretch};
        gpu.LustrePad = {d.Light, 0.0f, 0.0f, 0.0f};
        m_DropletsGPU.push_back(gpu);
        m_Droplets[live++] = d;
    }
    m_Droplets.resize(live);
}

} // namespace GameEngine::Ocean
