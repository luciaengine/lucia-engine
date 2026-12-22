// Adapted from SardineFish/raindrop-fx (MIT License, Copyright (c) 2021 SardineFish).
#include "Engine/Rendering/RaindropFxSimulator.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{
namespace
{
constexpr uint32_t kWindowGridX = 16u;
constexpr uint32_t kWindowGridY = 16u;
constexpr uint32_t kLensGridX = 24u;
constexpr uint32_t kLensGridY = 16u;
constexpr uint32_t kMaxWindowDrops = 600u;
constexpr uint32_t kMaxLensDrops = 960u;
constexpr float kPi = 3.14159265359f;

float Wrap01(float v)
{
    v = std::fmod(v, 1.0f);
    return (v < 0.0f) ? (v + 1.0f) : v;
}

uint32_t XorShift32(uint32_t& state)
{
    uint32_t x = state;
    if (x == 0u)
        x = 0x6D2B79F5u;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    state = x;
    return x;
}

float Length2D(const Mathematics::Vector2& v)
{
    return std::sqrt(v.x * v.x + v.y * v.y);
}

Mathematics::Vector2 SafeNormalize(const Mathematics::Vector2& v, const Mathematics::Vector2& fallback)
{
    const float lenSq = v.x * v.x + v.y * v.y;
    if (lenSq <= 1e-8f)
        return fallback;
    const float invLen = 1.0f / std::sqrt(lenSq);
    return {v.x * invLen, v.y * invLen};
}
} // namespace

float ComputeCameraLensRainOpticalScale(float focalLengthMm, float sensorHeightMm)
{
    constexpr float kRefFocalOverSensor = 0.8660254f; // 20.7846 mm / 24.0 mm (60 deg vertical FOV)
    const float safeFocal = std::max(focalLengthMm, 1.0f);
    const float safeSensor = std::max(sensorHeightMm, 1.0f);
    const float ratio = (safeFocal / safeSensor) / kRefFocalOverSensor;
    const float teleTerm = std::pow(ratio, 0.72f);
    const float ultraWideProximity = std::max(0.95f / std::max(ratio, 0.12f) - 1.0f, 0.0f);
    const float ultraWideBoost =
        0.62f * ultraWideProximity * ultraWideProximity / (0.30f + ultraWideProximity);
    return std::clamp(teleTerm + ultraWideBoost, 0.40f, 3.0f);
}

CameraLensRainOptics ComputeCameraLensRainOptics(float focalLengthMm,
                                                 float sensorHeightMm,
                                                 float apertureFStop,
                                                 float focusDistanceMeters)
{
    const float safeFocal = std::max(focalLengthMm, 1.0f);
    const float safeSensor = std::max(sensorHeightMm, 1.0f);
    const float safeAperture = std::clamp(apertureFStop, 1.0f, 32.0f);
    const float safeFocusMm = std::max(focusDistanceMeters * 1000.0f, 45.0f);

    const float frontElemDistMm = 35.0f + 0.55f * safeFocal;
    const float pupilMm = safeFocal / safeAperture;
    const float focusFactor = Math::Clamp01(std::abs(1.0f - frontElemDistMm / safeFocusMm));
    const float rawCoc = (safeFocal / safeSensor) * (pupilMm / frontElemDistMm) * focusFactor;
    const float cocExcess = std::max(rawCoc - 0.032f, 0.0f);
    const float physicalRadius = 0.30f * cocExcess;

    CameraLensRainOptics out{};
    out.OpticalScale = ComputeCameraLensRainOpticalScale(safeFocal, safeSensor);
    out.CocFraction = rawCoc;
    out.CocRadius = 0.078f * (1.0f - std::exp(-physicalRadius / 0.078f));
    out.Defocus = Math::Clamp01(1.0f - std::exp(-cocExcess * 2.6f));
    out.OpacityRetention = std::clamp(1.0f / (1.0f + cocExcess * 1.25f), 0.16f, 1.0f);
    out.MicroSprayVisibility = Math::Clamp01(1.0f / (1.0f + cocExcess * cocExcess * 36.0f));
    out.VeilHaze = std::clamp(out.Defocus * 0.24f * Math::SmoothStep(0.08f, 1.4f, cocExcess), 0.0f, 0.24f);
    const float wideOpen = 1.0f - Math::SmoothStep(1.8f, 6.5f, safeAperture);
    out.CatsEyeStrength = wideOpen * Math::SmoothStep(0.03f, 0.42f, cocExcess) * 0.55f;
    const float eqFocalMm = (safeFocal / safeSensor) * 24.0f;
    out.WideCornerStretch = (1.0f - Math::SmoothStep(10.0f, 22.0f, eqFocalMm)) * 0.55f;
    return out;
}

float ComputeCameraLensRainDefocus(float focalLengthMm, float sensorHeightMm, float apertureFStop)
{
    return ComputeCameraLensRainOptics(focalLengthMm, sensorHeightMm, apertureFStop, 10.0f).Defocus;
}

void RaindropFxSimulator::Reset()
{
    m_Particles.clear();
    m_Mist.clear();
    m_MicroBeads.clear();
    m_MistWidth = 0u;
    m_MistHeight = 0u;
    m_NextId = 1u;
    m_TotalTime = 0.0f;
    m_SpawnAccum = 0.0f;
    m_WindowWetness = 0.85f;
    m_OpticalScale = 1.0f;
    m_DropSizeScale = 1.0f;
}

void RaindropFxSimulator::Seed(uint32_t seed)
{
    m_RngState = (seed != 0u) ? seed : 0x6D2B79F5u;
}

float RaindropFxSimulator::NextRand()
{
    return static_cast<float>(XorShift32(m_RngState) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float RaindropFxSimulator::RandRange(float lo, float hi)
{
    return Math::Lerp(lo, hi, NextRand());
}

Mathematics::Vector2 RaindropFxSimulator::ParticleSize(const RaindropFxParticle& d) const
{
    const float sqrtM = std::sqrt(std::max(d.Mass, 0.0f)) / std::max(d.Density, 0.1f);
    return {(d.Spread.x + 1.0f) * sqrtM, (d.Spread.y + 1.0f) * sqrtM};
}

float RaindropFxSimulator::MergeDistance(const RaindropFxParticle& d, float colliderScale) const
{
    const Mathematics::Vector2 s = ParticleSize(d);
    return s.x * (1.0f + d.Spread.x * 0.35f) * 0.58f * colliderScale;
}

void RaindropFxSimulator::AddParticle(const RaindropFxParticle& particle)
{
    RaindropFxParticle copy = particle;
    if (copy.Id == 0u)
        copy.Id = m_NextId++;
    m_Particles.push_back(copy);
}

void RaindropFxSimulator::MergeParticles(RaindropFxParticle& winner, const RaindropFxParticle& loser)
{
    const float mW = std::max(winner.Mass, 1e-8f);
    const float mL = std::max(loser.Mass, 1e-8f);
    const float totalMass = mW + mL;
    winner.Velocity.x = (winner.Velocity.x * mW + loser.Velocity.x * mL) / totalMass;
    winner.Velocity.y = (winner.Velocity.y * mW + loser.Velocity.y * mL) / totalMass;
    winner.Position.x = (winner.Position.x * mW + loser.Position.x * mL) / totalMass;
    winner.Position.y = (winner.Position.y * mW + loser.Position.y * mL) / totalMass;
    winner.Mass = totalMass;
    // Slight lateral and vertical spread pulse simulates liquid coalescence oscillation.
    const float pulse = std::min(0.32f, 0.14f + 0.25f * (mL / totalMass));
    winner.Spread.x = std::min(0.45f, std::max(winner.Spread.x, pulse * 0.65f));
    winner.Spread.y = std::min(0.95f, std::max(winner.Spread.y, pulse));
}

void RaindropFxSimulator::TrySplitTrail(RaindropFxParticle& d, float minMass, float trailSizeLo, float trailSizeHi,
                                        float trailDistLo, float trailDistHi, float trailDensity,
                                        float trailSpreadScale, float initialVelScale,
                                        std::vector<RaindropFxParticle>& spawned)
{
    const float dx = d.Position.x - d.LastTrailPos.x;
    const float dy = d.Position.y - d.LastTrailPos.y;
    if (dx * dx + dy * dy < d.NextTrailDist * d.NextTrailDist)
        return;

    if (d.Mass < minMass)
    {
        d.LastTrailPos = d.Position;
        return;
    }

    const Mathematics::Vector2 sz = ParticleSize(d);
    const float speed = Length2D(d.Velocity);
    const Mathematics::Vector2 dir = SafeNormalize(d.Velocity, {0.0f, 1.0f});
    const float trailSize = sz.x * RandRange(trailSizeLo, trailSizeHi);
    const float trailMass = (trailSize * trailDensity) * (trailSize * trailDensity);
    if (trailMass >= d.Mass * 0.35f)
        return;

    RaindropFxParticle bead{};
    const float sideJitter = RandRange(-sz.x * 0.22f, sz.x * 0.22f);
    bead.Position.x = d.Position.x - dir.x * (sz.y * 0.35f) + (-dir.y) * sideJitter;
    bead.Position.y = d.Position.y - dir.y * (sz.y * 0.35f) + dir.x * sideJitter;
    bead.Velocity = {d.Velocity.x * initialVelScale, d.Velocity.y * initialVelScale};
    bead.Density = trailDensity;
    bead.Mass = trailMass;
    bead.Spread = {0.06f, std::min(1.1f, speed * trailSpreadScale)};
    bead.LastTrailPos = bead.Position;
    bead.NextTrailDist = RandRange(trailDistLo, trailDistHi);
    bead.NextRandomTime = m_TotalTime + RandRange(0.2f, 0.8f);
    bead.Age = 0.35f;
    bead.Id = m_NextId++;
    bead.ParentId = d.Id;
    bead.IsTrail = true;

    d.Mass -= trailMass;
    d.LastTrailPos = d.Position;
    d.NextTrailDist = RandRange(trailDistLo, trailDistHi);
    spawned.push_back(bead);
}

void RaindropFxSimulator::RemoveDestroyed()
{
    size_t write = 0u;
    for (size_t i = 0u; i < m_Particles.size(); ++i)
    {
        if (!m_Particles[i].Destroyed)
            m_Particles[write++] = m_Particles[i];
    }
    m_Particles.resize(write);
}

void RaindropFxSimulator::TrySpawnWindowDrops(float dt, float intensity, float dropSizeScale)
{
    const float clampedIntensity = Math::Clamp01(intensity);
    if (clampedIntensity <= 0.001f)
        return;
    const float spawnRate = (12.0f + 58.0f * clampedIntensity);
    m_SpawnAccum += dt * spawnRate;
    (void)dropSizeScale;

    while (m_SpawnAccum >= 1.0f && m_Particles.size() < kMaxWindowDrops)
    {
        m_SpawnAccum -= 1.0f;
        const bool isHero = NextRand() < 0.28f;
        const float radius = isHero ? RandRange(0.011f, 0.016f) : RandRange(0.0065f, 0.012f);
        RaindropFxParticle d{};
        d.Position = {NextRand(), RandRange(-0.02f, 0.96f)};
        d.Density = 1.0f;
        d.Mass = radius * radius;
        d.Spread = {0.45f, 0.45f};
        d.LastTrailPos = d.Position;
        d.NextTrailDist = RandRange(0.016f, 0.028f);
        d.NextRandomTime = m_TotalTime + RandRange(0.10f, 0.40f);
        d.Resistance = RandRange(0.0f, 1.0f) * 2.2f * 0.00055f;
        d.Shifting = (NextRand() < 0.5f ? -1.0f : 1.0f) * RandRange(0.02f, 0.14f);
        d.Id = m_NextId++;
        m_Particles.push_back(d);
    }
    if (m_Particles.size() >= kMaxWindowDrops)
        m_SpawnAccum = std::min(m_SpawnAccum, 1.0f);
}

void RaindropFxSimulator::ResolveWindowCollisions()
{
    const uint32_t cellCount = kWindowGridX * kWindowGridY;
    if (m_Grid.size() != cellCount)
        m_Grid.resize(cellCount);
    for (auto& cell : m_Grid)
        cell.clear();

    for (uint32_t i = 0u; i < m_Particles.size(); ++i)
    {
        const auto& d = m_Particles[i];
        if (d.Destroyed)
            continue;
        const uint32_t gx = static_cast<uint32_t>(std::clamp(static_cast<int>(std::floor(Wrap01(d.Position.x) * kWindowGridX)), 0, static_cast<int>(kWindowGridX) - 1));
        const uint32_t gy = static_cast<uint32_t>(std::clamp(static_cast<int>(std::floor(d.Position.y * kWindowGridY)), 0, static_cast<int>(kWindowGridY) - 1));
        m_Grid[gy * kWindowGridX + gx].push_back(i);
    }

    for (uint32_t i = 0u; i < m_Particles.size(); ++i)
    {
        auto& a = m_Particles[i];
        if (a.Destroyed)
            continue;
        const int gx = std::clamp(static_cast<int>(std::floor(Wrap01(a.Position.x) * kWindowGridX)), 0, static_cast<int>(kWindowGridX) - 1);
        const int gy = std::clamp(static_cast<int>(std::floor(a.Position.y * kWindowGridY)), 0, static_cast<int>(kWindowGridY) - 1);
        const float ra = MergeDistance(a, m_DropSizeScale);

        for (int oy = -1; oy <= 1; ++oy)
        {
            const int ny = gy + oy;
            if (ny < 0 || ny >= static_cast<int>(kWindowGridY))
                continue;
            for (int ox = -1; ox <= 1; ++ox)
            {
                const int nx = (gx + ox + static_cast<int>(kWindowGridX)) % static_cast<int>(kWindowGridX);
                const auto& bucket = m_Grid[static_cast<size_t>(ny) * kWindowGridX + static_cast<size_t>(nx)];
                for (uint32_t j : bucket)
                {
                    if (j == i)
                        continue;
                    auto& b = m_Particles[j];
                    if (b.Destroyed)
                        continue;
                    if (a.ParentId == b.Id || b.ParentId == a.Id ||
                        (a.ParentId != 0u && a.ParentId == b.ParentId))
                        continue;

                    float dx = a.Position.x - b.Position.x;
                    if (dx > 0.5f)
                        dx -= 1.0f;
                    else if (dx < -0.5f)
                        dx += 1.0f;
                    const float dy = a.Position.y - b.Position.y;
                    const float threshold = ra + MergeDistance(b, m_DropSizeScale);
                    if (dx * dx + dy * dy < threshold * threshold)
                    {
                        if (a.Mass >= b.Mass)
                        {
                            // Bring loser into winner's wrapped neighborhood before averaging.
                            RaindropFxParticle bLocal = b;
                            bLocal.Position.x = a.Position.x - dx;
                            MergeParticles(a, bLocal);
                            a.Position.x = Wrap01(a.Position.x);
                            b.Destroyed = true;
                        }
                        else
                        {
                            RaindropFxParticle aLocal = a;
                            aLocal.Position.x = b.Position.x + dx;
                            MergeParticles(b, aLocal);
                            b.Position.x = Wrap01(b.Position.x);
                            a.Destroyed = true;
                            break;
                        }
                    }
                }
                if (a.Destroyed)
                    break;
            }
            if (a.Destroyed)
                break;
        }
    }
}

void RaindropFxSimulator::StepWindow(float dt, float intensity, float speedScale, float dropSizeScale)
{
    const float clampedDt = std::clamp(dt, 0.0f, 0.05f);
    if (clampedDt <= 0.0f)
        return;

    const float speed = std::clamp(speedScale, 0.0f, 4.0f);
    m_WindowWetness = Math::Clamp01(intensity);
    m_DropSizeScale = std::clamp(dropSizeScale, 0.25f, 2.0f);
    const float stepDt = clampedDt * speed;
    if (stepDt <= 0.0f)
        return;
    m_TotalTime += stepDt;

    TrySpawnWindowDrops(stepDt, intensity, m_DropSizeScale);

    constexpr float kGravity = 2.2f;
    constexpr float kMaxResistMass = 0.0135f * 0.0135f * 3.0f;
    constexpr float kEvaporateRate = 0.0000045f;
    std::vector<RaindropFxParticle> spawned;
    spawned.reserve(24u);

    for (auto& d : m_Particles)
    {
        if (d.Destroyed)
            continue;
        d.Age += stepDt;
        if (d.NextRandomTime <= m_TotalTime)
        {
            d.NextRandomTime = m_TotalTime + RandRange(0.10f, 0.40f);
            d.Resistance = RandRange(0.0f, 1.0f) * kGravity * kMaxResistMass;
            d.Shifting = (NextRand() < 0.5f ? -1.0f : 1.0f) * RandRange(0.02f, 0.14f);
        }

        const float dens2 = std::max(d.Density * d.Density, 0.02f);
        d.Mass -= kEvaporateRate * dens2 * stepDt * (d.IsTrail ? 1.5f : 0.7f);
        if (d.Mass <= 0.0f || ParticleSize(d).x <= 0.0018f)
        {
            d.Destroyed = true;
            continue;
        }

        const float netForce = std::max(0.0f, kGravity * d.Mass - d.Resistance);
        const float accelY = netForce / d.Mass;
        d.Velocity.y = std::min(1.35f, d.Velocity.y + accelY * stepDt);
        d.Velocity.y *= std::exp(-1.1f * stepDt);
        if (d.Resistance > kGravity * d.Mass)
            d.Velocity.y *= std::exp(-12.0f * stepDt);
        d.Velocity.x = std::abs(d.Velocity.y) * d.Shifting;

        d.Position.x = Wrap01(d.Position.x + d.Velocity.x * stepDt);
        d.Position.y += d.Velocity.y * stepDt;
        if (d.Position.y > 1.08f)
        {
            d.Destroyed = true;
            continue;
        }

        const float stretchTarget = 0.58f * (2.0f / kPi) * std::atan(std::abs(d.Velocity.y) * 4.5f);
        d.Spread.y = std::max(d.Spread.y, stretchTarget);
        const float shrink = std::pow(0.012f, stepDt);
        d.Spread.x *= shrink;
        d.Spread.y *= shrink;

        if (!d.IsTrail && d.Velocity.y > 0.04f)
            TrySplitTrail(d, 0.00008f, 0.32f, 0.52f, 0.016f, 0.028f, 0.22f, 0.55f, 0.02f, spawned);
    }

    for (const auto& s : spawned)
    {
        if (m_Particles.size() < kMaxWindowDrops + 128u)
            m_Particles.push_back(s);
    }

    ResolveWindowCollisions();
    RemoveDestroyed();
}

void RaindropFxSimulator::EnsureMistAndMicroBeads(uint32_t width, uint32_t height)
{
    if (m_MistWidth == width && m_MistHeight == height && m_Mist.size() == size_t(width) * size_t(height))
        return;

    m_MistWidth = width;
    m_MistHeight = height;
    m_Mist.assign(size_t(width) * size_t(height), 0.85f);
    m_HeightScratch.assign(size_t(width) * size_t(height), 0.0f);
    m_GradXScratch.assign(size_t(width) * size_t(height), 0.0f);
    m_GradYScratch.assign(size_t(width) * size_t(height), 0.0f);

    uint32_t savedRng = m_RngState;
    m_RngState = 0xA511E9B3u;
    m_MicroBeads.clear();
    m_MicroBeads.reserve(420u);
    for (uint32_t i = 0u; i < 420u; ++i)
    {
        MicroBead b{};
        b.X = NextRand();
        b.Y = NextRand();
        b.Radius = RandRange(0.0045f, 0.0105f);
        m_MicroBeads.push_back(b);
    }
    m_RngState = savedRng;
}

void RaindropFxSimulator::BakeWindowFieldRGBA8(std::vector<uint8_t>& outRgba, uint32_t width, uint32_t height, float dt)
{
    if (width == 0u || height == 0u)
        return;
    EnsureMistAndMicroBeads(width, height);

    const size_t pixelCount = size_t(width) * size_t(height);
    std::fill(m_HeightScratch.begin(), m_HeightScratch.end(), 0.0f);
    std::fill(m_GradXScratch.begin(), m_GradXScratch.end(), 0.0f);
    std::fill(m_GradYScratch.begin(), m_GradYScratch.end(), 0.0f);

    auto splatWrapped = [&](float cx, float cy, float rx, float ry, float weight)
    {
        if (rx <= 1e-5f || ry <= 1e-5f)
            return;
        const float fw = static_cast<float>(width);
        const float fh = static_cast<float>(height);
        const int halfW = static_cast<int>(std::ceil(rx * fw)) + 1;
        const int halfH = static_cast<int>(std::ceil(ry * fh)) + 1;
        const int centerX = static_cast<int>(std::floor(cx * fw));
        const int centerY = static_cast<int>(std::floor(cy * fh));
        const float invRx = 1.0f / rx;
        const float invRy = 1.0f / ry;

        for (int dy = -halfH; dy <= halfH; ++dy)
        {
            const int py = (centerY + dy + static_cast<int>(height) * 4) % static_cast<int>(height);
            const float udy = (static_cast<float>(centerY + dy) + 0.5f) / fh - cy;
            const float ny = udy * invRy;
            const float ny2 = ny * ny;
            if (ny2 >= 1.0f)
                continue;
            const size_t row = static_cast<size_t>(py) * width;
            for (int dx = -halfW; dx <= halfW; ++dx)
            {
                const int px = (centerX + dx + static_cast<int>(width) * 4) % static_cast<int>(width);
                const float udx = (static_cast<float>(centerX + dx) + 0.5f) / fw - cx;
                const float nx = udx * invRx;
                const float r2 = nx * nx + ny2;
                if (r2 >= 1.0f)
                    continue;
                const float oneMinus = 1.0f - r2;
                const float h = oneMinus * oneMinus * weight;
                const float factor = -4.0f * oneMinus * weight;
                const size_t idx = row + static_cast<size_t>(px);
                m_HeightScratch[idx] += h;
                m_GradXScratch[idx] += factor * nx * invRx;
                m_GradYScratch[idx] += factor * ny * invRy;
            }
        }
    };

    for (const auto& d : m_Particles)
    {
        if (d.Destroyed)
            continue;
        const Mathematics::Vector2 sz = ParticleSize(d);
        splatWrapped(Wrap01(d.Position.x), Wrap01(d.Position.y),
                     sz.x * 1.45f * m_DropSizeScale, sz.y * 1.60f * m_DropSizeScale, 1.0f);
    }

    // Slowly re-condense fog on the glass where rain intensity is active.
    const float recondense = std::max(0.0f, dt) * (m_WindowWetness > 0.01f ? (1.0f / 22.0f) : (-1.0f / 10.0f));
    for (size_t i = 0u; i < pixelCount; ++i)
    {
        float m = Math::Clamp01(m_Mist[i] + recondense);
        if (m_HeightScratch[i] > 0.30f)
            m = std::max(0.0f, m - std::max(0.35f, (m_HeightScratch[i] - 0.30f) * 3.5f));
        m_Mist[i] = m;
    }

    // Add fine static micro-beads only where mist hasn't been freshly wiped away.
    for (const auto& b : m_MicroBeads)
    {
        const uint32_t bx = static_cast<uint32_t>(std::clamp(static_cast<int>(b.X * width), 0, static_cast<int>(width) - 1));
        const uint32_t by = static_cast<uint32_t>(std::clamp(static_cast<int>(b.Y * height), 0, static_cast<int>(height) - 1));
        if (m_Mist[size_t(by) * width + bx] < 0.28f)
            continue;
        splatWrapped(b.X, b.Y, b.Radius * m_DropSizeScale, b.Radius * 1.08f * m_DropSizeScale, 0.62f);
    }

    outRgba.resize(pixelCount * 4u);
    constexpr float kNormalScale = 0.018f;
    for (size_t i = 0u; i < pixelCount; ++i)
    {
        const float h = m_HeightScratch[i];
        const float liquid = Math::SmoothStep(0.26f, 0.54f, h);
        const float nx = std::clamp(-m_GradXScratch[i] * kNormalScale, -1.0f, 1.0f) * liquid;
        const float ny = std::clamp(-m_GradYScratch[i] * kNormalScale, -1.0f, 1.0f) * liquid;
        const size_t o = i * 4u;
        outRgba[o + 0u] = static_cast<uint8_t>(Math::Clamp01(nx * 0.5f + 0.5f) * 255.0f + 0.5f);
        outRgba[o + 1u] = static_cast<uint8_t>(Math::Clamp01(ny * 0.5f + 0.5f) * 255.0f + 0.5f);
        outRgba[o + 2u] = static_cast<uint8_t>(Math::Clamp01(liquid) * 255.0f + 0.5f);
        outRgba[o + 3u] = static_cast<uint8_t>(Math::Clamp01(m_Mist[i]) * 255.0f + 0.5f);
    }
}

void RaindropFxSimulator::TrySpawnLensDrops(float dt, const CameraLensMotionInput& in)
{
    const float clampedIntensity = Math::Clamp01(in.Intensity);
    if (clampedIntensity <= 0.001f)
        return;

    const float aspect = std::max(in.AspectRatio, 0.5f);
    const float upFactor = Math::Clamp01(in.PitchUp);
    const float downFactor = Math::Clamp01(-in.PitchUp);
    const float pitchExposure =
        std::clamp(0.55f + 2.35f * upFactor * (0.45f + 0.55f * upFactor) - 0.49f * downFactor, 0.06f, 2.90f);
    const float speedBoost = 1.0f + std::clamp(in.ForwardSpeed / 20.0f, 0.0f, 0.85f);
    const float spawnRate = (22.0f + 78.0f * clampedIntensity) * pitchExposure * speedBoost;
    m_SpawnAccum += dt * spawnRate;

    while (m_SpawnAccum >= 1.0f && m_Particles.size() < kMaxLensDrops)
    {
        m_SpawnAccum -= 1.0f;
        // Bias larger drops toward the lens perimeter while letting rain hit the whole lens face-on when looking up.
        const float centerAllow = std::clamp(0.28f + 0.72f * upFactor +
                                             0.25f * Math::Clamp01(in.ForwardSpeed / 15.0f),
                                             0.28f, 1.0f);
        float px = RandRange(0.02f * aspect, 0.98f * aspect);
        float py = RandRange(0.02f, 0.98f);
        const float cx = aspect * 0.5f;
        const float dx = (px - cx) / std::max(cx, 0.5f);
        const float dy = (py - 0.5f) * 2.0f;
        const float radial = std::sqrt(dx * dx + dy * dy);
        if (radial < 0.42f && NextRand() > centerAllow)
        {
            const float angle = RandRange(0.0f, 2.0f * kPi);
            const float pushR = RandRange(0.45f, 1.02f);
            px = std::clamp(cx + std::cos(angle) * pushR * cx, 0.02f * aspect, 0.98f * aspect);
            py = std::clamp(0.5f + std::sin(angle) * pushR * 0.5f, 0.02f, 0.98f);
        }

        const bool isHero = NextRand() < (0.24f + 0.16f * std::min(radial, 1.0f) + 0.22f * upFactor);
        const float skySizeBoost = 1.0f + 0.14f * upFactor;
        const float radius = (isHero ? RandRange(0.0060f, 0.0094f) : RandRange(0.0036f, 0.0064f)) * skySizeBoost;
        RaindropFxParticle d{};
        d.Position = {px, py};
        d.Density = 1.0f;
        d.Mass = radius * radius;
        d.Spread = {0.45f + 0.95f * upFactor, 0.45f + 0.95f * upFactor};
        d.LastTrailPos = d.Position;
        d.NextTrailDist = RandRange(0.011f, 0.020f);
        d.NextRandomTime = m_TotalTime + RandRange(0.10f, 0.40f);
        d.Resistance = RandRange(0.0f, 1.0f) * 2.2f * 0.00055f;
        d.Shifting = (NextRand() < 0.5f ? -1.0f : 1.0f) * RandRange(0.02f, 0.14f);
        d.Id = m_NextId++;
        m_Particles.push_back(d);

        // When looking up into the storm, face-on impacts burst into radial satellite splash specks.
        if (upFactor > 0.18f && m_Particles.size() + 6u < kMaxLensDrops)
        {
            const float splashChance = std::clamp((upFactor - 0.12f) * (isHero ? 0.95f : 0.45f), 0.0f, 0.90f);
            if (NextRand() < splashChance)
            {
                const uint32_t satCount = 3u + static_cast<uint32_t>(RandRange(0.0f, 3.99f));
                const float baseAngle = RandRange(0.0f, 2.0f * kPi);
                for (uint32_t s = 0u; s < satCount && m_Particles.size() < kMaxLensDrops; ++s)
                {
                    const float ang = baseAngle +
                                      (2.0f * kPi * static_cast<float>(s) / static_cast<float>(satCount)) +
                                      RandRange(-0.35f, 0.35f);
                    const float ca = std::cos(ang);
                    const float sa = std::sin(ang);
                    const float satRadius = radius * RandRange(0.20f, 0.38f);
                    const float ringDist = radius * RandRange(1.25f, 2.25f);
                    const float burstSpeed = RandRange(0.16f, 0.46f) * upFactor;

                    RaindropFxParticle sat{};
                    sat.Position = {std::clamp(d.Position.x + ca * ringDist, 0.01f * aspect, 0.99f * aspect),
                                    std::clamp(d.Position.y + sa * ringDist, 0.01f, 0.99f)};
                    sat.Velocity = {ca * burstSpeed, sa * burstSpeed};
                    sat.Density = 0.25f;
                    sat.Mass = (satRadius * sat.Density) * (satRadius * sat.Density);
                    sat.Spread = {0.15f, 0.55f};
                    sat.LastTrailPos = sat.Position;
                    sat.NextTrailDist = 0.05f;
                    sat.NextRandomTime = m_TotalTime + RandRange(0.2f, 0.8f);
                    sat.Resistance = 2.2f * 0.00055f * 1.4f;
                    sat.Age = 0.28f; // Past splash crown window; behaves as ejected micro-droplet.
                    sat.Id = m_NextId++;
                    sat.ParentId = d.Id;
                    sat.IsTrail = true;
                    m_Particles.push_back(sat);
                }
            }
        }
    }
    if (m_Particles.size() >= kMaxLensDrops)
        m_SpawnAccum = std::min(m_SpawnAccum, 1.0f);
}

void RaindropFxSimulator::ResolveCameraLensCollisions(float aspectRatio)
{
    const float aspect = std::max(aspectRatio, 0.5f);
    const uint32_t cellCount = kLensGridX * kLensGridY;
    if (m_Grid.size() != cellCount)
        m_Grid.resize(cellCount);
    for (auto& cell : m_Grid)
        cell.clear();

    for (uint32_t i = 0u; i < m_Particles.size(); ++i)
    {
        const auto& d = m_Particles[i];
        if (d.Destroyed)
            continue;
        const uint32_t gx = static_cast<uint32_t>(std::clamp(static_cast<int>(std::floor((d.Position.x / aspect) * kLensGridX)), 0, static_cast<int>(kLensGridX) - 1));
        const uint32_t gy = static_cast<uint32_t>(std::clamp(static_cast<int>(std::floor(d.Position.y * kLensGridY)), 0, static_cast<int>(kLensGridY) - 1));
        m_Grid[gy * kLensGridX + gx].push_back(i);
    }

    for (uint32_t i = 0u; i < m_Particles.size(); ++i)
    {
        auto& a = m_Particles[i];
        if (a.Destroyed)
            continue;
        const int gx = std::clamp(static_cast<int>(std::floor((a.Position.x / aspect) * kLensGridX)), 0, static_cast<int>(kLensGridX) - 1);
        const int gy = std::clamp(static_cast<int>(std::floor(a.Position.y * kLensGridY)), 0, static_cast<int>(kLensGridY) - 1);
        const float combinedScale = m_OpticalScale * m_DropSizeScale;
        const float ra = MergeDistance(a, combinedScale);

        for (int oy = -1; oy <= 1; ++oy)
        {
            const int ny = gy + oy;
            if (ny < 0 || ny >= static_cast<int>(kLensGridY))
                continue;
            for (int ox = -1; ox <= 1; ++ox)
            {
                const int nx = gx + ox;
                if (nx < 0 || nx >= static_cast<int>(kLensGridX))
                    continue;
                const auto& bucket = m_Grid[static_cast<size_t>(ny) * kLensGridX + static_cast<size_t>(nx)];
                for (uint32_t j : bucket)
                {
                    if (j == i)
                        continue;
                    auto& b = m_Particles[j];
                    if (b.Destroyed)
                        continue;
                    if (a.ParentId == b.Id || b.ParentId == a.Id ||
                        (a.ParentId != 0u && a.ParentId == b.ParentId))
                        continue;

                    const float dx = a.Position.x - b.Position.x;
                    const float dy = a.Position.y - b.Position.y;
                    const float threshold = ra + MergeDistance(b, combinedScale);
                    if (dx * dx + dy * dy < threshold * threshold)
                    {
                        if (a.Mass >= b.Mass)
                        {
                            MergeParticles(a, b);
                            b.Destroyed = true;
                        }
                        else
                        {
                            MergeParticles(b, a);
                            a.Destroyed = true;
                            break;
                        }
                    }
                }
                if (a.Destroyed)
                    break;
            }
            if (a.Destroyed)
                break;
        }
    }
}

void RaindropFxSimulator::StepCameraLens(float dt, const CameraLensMotionInput& in)
{
    const float clampedDt = std::clamp(dt, 0.0f, 0.05f);
    if (clampedDt <= 0.0f)
        return;

    m_TotalTime += clampedDt;
    m_OpticalScale = std::clamp(in.OpticalScale, 0.25f, 3.5f);
    m_DropSizeScale = std::clamp(in.DropSizeScale, 0.25f, 2.0f);
    const float aspect = std::max(in.AspectRatio, 0.5f);
    const Mathematics::Vector2 center{aspect * 0.5f, 0.5f};

    TrySpawnLensDrops(clampedDt, in);

    constexpr float kBaseGravity = 2.2f;
    constexpr float kMaxResistMass = 0.0135f * 0.0135f * 3.0f;
    constexpr float kEvaporateRate = 0.0000045f;
    if (Length2D(in.GravityScreen) > 0.05f)
        m_LastGravityDir = SafeNormalize(in.GravityScreen, {0.0f, 1.0f});
    // GravityScreen already carries exact tangential magnitude cos(pitch) under every 3D camera rotation.
    const Mathematics::Vector2 gravAccel{in.GravityScreen.x * kBaseGravity,
                                         in.GravityScreen.y * kBaseGravity};
    const Mathematics::Vector2 whipAccel{in.RotationalKick.x * 1.05f, in.RotationalKick.y * 1.05f};
    const Mathematics::Vector2 lateralAccel{-in.LateralVel.x * 0.055f, -in.LateralVel.y * 0.055f};
    const Mathematics::Vector2 windAccel{in.WorldWindScreen.x * 0.045f, in.WorldWindScreen.y * 0.045f};
    const float fwdSpeed = std::clamp(in.ForwardSpeed, 0.0f, 35.0f);
    const float motionImpulse = Length2D(whipAccel) + Length2D(lateralAccel) +
                                std::abs(in.RollRate) * 1.1f + fwdSpeed * 0.22f;

    std::vector<RaindropFxParticle> spawned;
    spawned.reserve(24u);

    for (auto& d : m_Particles)
    {
        if (d.Destroyed)
            continue;
        d.Age += clampedDt;
        if (d.NextRandomTime <= m_TotalTime)
        {
            d.NextRandomTime = m_TotalTime + RandRange(0.10f, 0.40f);
            d.Resistance = RandRange(0.0f, 1.0f) * kBaseGravity * kMaxResistMass;
            d.Shifting = (NextRand() < 0.5f ? -1.0f : 1.0f) * RandRange(0.02f, 0.14f);
        }

        const float dens2 = std::max(d.Density * d.Density, 0.02f);
        const float skyWetKeep = (in.Intensity > 0.05f) ? (1.0f - 0.65f * Math::Clamp01(in.PitchUp)) : 1.0f;
        d.Mass -= kEvaporateRate * dens2 * clampedDt * (d.IsTrail ? 1.4f : 0.6f) * skyWetKeep;
        if (d.Mass <= 0.0f || ParticleSize(d).x <= 0.0018f)
        {
            d.Destroyed = true;
            continue;
        }

        const Mathematics::Vector2 fromCenter{d.Position.x - center.x, d.Position.y - center.y};
        const float radialDist = Length2D(fromCenter);
        const Mathematics::Vector2 radialDir = SafeNormalize(fromCenter, {0.0f, 1.0f});

        Mathematics::Vector2 accel{gravAccel.x + whipAccel.x + lateralAccel.x + windAccel.x,
                                   gravAccel.y + whipAccel.y + lateralAccel.y + windAccel.y};
        // Convex front-element curvature gently encourages rim drops toward the edge;
        // bulbous fisheye lenses increase radial shedding toward the perimeter.
        const float fisheyeDome = Math::Clamp01(in.FisheyeStrength);
        if (radialDist > 0.25f)
        {
            const float rimSlope = (0.06f + 0.16f * fisheyeDome) * radialDist;
            accel.x += radialDir.x * rimSlope;
            accel.y += radialDir.y * rimSlope;
        }

        if (fwdSpeed > 0.3f)
        {
            const float aeroMag = (0.40f + 1.15f * radialDist) * fwdSpeed * 0.16f;
            accel.x += radialDir.x * aeroMag;
            accel.y += radialDir.y * aeroMag;
        }

        if (std::abs(in.RollRate) > 0.02f)
        {
            const float rollLag = -in.RollRate * 1.0f;
            accel.x += (-fromCenter.y) * rollLag + radialDir.x * (in.RollRate * in.RollRate * radialDist * 0.30f);
            accel.y += ( fromCenter.x) * rollLag + radialDir.y * (in.RollRate * in.RollRate * radialDist * 0.30f);
        }

        const float stictionBreak = 1.0f / (1.0f + motionImpulse * 0.75f);
        const float effectiveResist = d.Resistance * stictionBreak;
        const float forceMag = Length2D(accel) * d.Mass;
        if (forceMag > effectiveResist)
        {
            const float netScale = (forceMag - effectiveResist) / std::max(forceMag, 1e-8f);
            d.Velocity.x += accel.x * netScale * clampedDt;
            d.Velocity.y += accel.y * netScale * clampedDt;
            // Subtle meandering perpendicular to current motion.
            const Mathematics::Vector2 moveDir = SafeNormalize(d.Velocity, {0.0f, 1.0f});
            const float speedNow = Length2D(d.Velocity);
            d.Velocity.x += (-moveDir.y) * d.Shifting * speedNow * clampedDt * 1.15f;
            d.Velocity.y += moveDir.x * d.Shifting * speedNow * clampedDt * 1.15f;
        }
        else if (motionImpulse > 0.5f)
        {
            // Even smaller clinging drops experience inertial shear/slip during rapid camera rotation so they never look glued.
            const float slipScale = d.IsTrail ? 0.045f : 0.12f;
            const float rotAccelX = whipAccel.x + (std::abs(in.RollRate) > 0.02f ? (-fromCenter.y) * (-in.RollRate * 1.0f) : 0.0f);
            const float rotAccelY = whipAccel.y + (std::abs(in.RollRate) > 0.02f ? ( fromCenter.x) * (-in.RollRate * 1.0f) : 0.0f);
            d.Velocity.x += rotAccelX * slipScale * clampedDt;
            d.Velocity.y += rotAccelY * slipScale * clampedDt;
        }
        else
        {
            const float brake = std::exp(-12.0f * clampedDt);
            d.Velocity.x *= brake;
            d.Velocity.y *= brake;
        }

        const float damp = std::exp(-1.1f * clampedDt);
        d.Velocity.x *= damp;
        d.Velocity.y *= damp;
        const float speed = Length2D(d.Velocity);
        if (speed > 2.2f)
        {
            const float s = 2.2f / speed;
            d.Velocity.x *= s;
            d.Velocity.y *= s;
        }

        d.Position.x += d.Velocity.x * clampedDt;
        d.Position.y += d.Velocity.y * clampedDt;
        if (d.Position.x < -0.10f || d.Position.x > aspect + 0.10f ||
            d.Position.y < -0.10f || d.Position.y > 1.10f)
        {
            d.Destroyed = true;
            continue;
        }

        const float stretchTarget = 0.58f * (2.0f / kPi) * std::atan(speed * 4.2f);
        d.Spread.y = std::max(d.Spread.y, stretchTarget);
        const float shrink = std::pow(0.012f, clampedDt);
        d.Spread.x *= shrink;
        d.Spread.y *= shrink;

        if (!d.IsTrail && speed > 0.04f)
            TrySplitTrail(d, 0.000032f, 0.32f, 0.50f, 0.011f, 0.020f, 0.22f, 0.62f, 0.02f, spawned);
    }

    for (const auto& s : spawned)
    {
        if (m_Particles.size() < kMaxLensDrops + 96u)
            m_Particles.push_back(s);
    }

    ResolveCameraLensCollisions(aspect);
    RemoveDestroyed();
}

void RaindropFxSimulator::PackGpuLensDrops(std::vector<GpuLensRaindrop>& outDrops, uint32_t maxCount) const
{
    outDrops.clear();
    if (maxCount == 0u)
        return;
    outDrops.reserve(std::min<size_t>(m_Particles.size(), maxCount));

    for (const auto& d : m_Particles)
    {
        if (d.Destroyed || outDrops.size() >= maxCount)
            continue;
        const Mathematics::Vector2 sz = ParticleSize(d);
        const float combinedScale = m_OpticalScale * m_DropSizeScale;
        const float scaledX = sz.x * combinedScale;
        const float scaledY = sz.y * combinedScale;
        const float baseRadius = std::max(scaledX, 0.001f);
        const float speed = Length2D(d.Velocity);
        const Mathematics::Vector2 dir = (speed >= 0.015f)
                                             ? Mathematics::Vector2{d.Velocity.x / speed, d.Velocity.y / speed}
                                             : m_LastGravityDir;
        GpuLensRaindrop g{};
        g.PosX = d.Position.x;
        g.PosY = d.Position.y;
        g.RadiusX = scaledX * 0.76f;
        g.RadiusY = std::max(scaledY * 0.82f, scaledX * 0.76f);
        g.DirX = dir.x;
        g.DirY = dir.y;
        g.Age = d.Age;
        g.SizeNorm = std::clamp(baseRadius / 0.010f, 0.15f, 1.0f);
        outDrops.push_back(g);
    }
}

} // namespace GameEngine::Engine::Renderer
