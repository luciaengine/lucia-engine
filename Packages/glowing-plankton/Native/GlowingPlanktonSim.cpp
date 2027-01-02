// Adapted from Aureliengmz/Glowing-plankton, MIT, Copyright (c) 2027 Lumaris. See ../Licenses/LICENSE.txt.
#include "GlowingPlanktonSim.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::GlowingPlankton
{
namespace
{

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
constexpr std::uint64_t kDemoSwirlPointerId = 0xDEADBEEF0001ULL;

// Mulberry32 PRNG matching upstream src/main.js
struct Mulberry32
{
    std::uint32_t state = 0u;
    explicit Mulberry32(std::uint32_t seed) : state(seed) {}
    double operator()() noexcept
    {
        state += 0x6d2b79f5u;
        std::uint32_t t = state;
        t = (t ^ (t >> 15u)) * (1u | t);
        t = (t + ((t ^ (t >> 7u)) * (61u | t))) ^ t;
        return static_cast<double>(t ^ (t >> 14u)) / 4294967296.0;
    }
};

float WrapAngle(float a) noexcept
{
    return std::atan2(std::sin(a), std::cos(a));
}

} // namespace

QualityConfig GetQualityConfig(QualityTier tier) noexcept
{
    if (tier == QualityTier::Balanced)
    {
        return {
            .VelSize = 176u,
            .JacobiIters = 12u,
            .RipSize = 512u,
            .PlkSize = 384u,
            .PartSize = 128u,
            .RockTexSize = 512u,
            .DispersionWeights = {135.14f, 5.19f, 27.05f, 2.89f, 5.17f, 0.90f, 5.89f},
        };
    }
    return {
        .VelSize = 224u,
        .JacobiIters = 18u,
        .RipSize = 768u,
        .PlkSize = 640u,
        .PartSize = 256u,
        .RockTexSize = 1024u,
        .DispersionWeights = {222.16f, 0.0f, 45.58f, 3.38f, 7.64f, 2.02f, 2.18f},
    };
}

std::vector<float> BuildInitialSpectrumH0(std::uint32_t n, float domainLen)
{
    Mulberry32 rnd(7u);
    auto gauss = [&rnd]() -> double {
        const double u1 = std::max(rnd(), 1e-9);
        const double u2 = rnd();
        return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi_v<double> * u2);
    };

    const double kp = 2.0 * std::numbers::pi_v<double> / 0.78;
    const double kc = 2.0 * std::numbers::pi_v<double> / 0.05;
    const double kSw = 2.0 * std::numbers::pi_v<double> / 1.9;
    const std::size_t count = static_cast<std::size_t>(n) * n;
    std::vector<double> re(count, 0.0);
    std::vector<double> im(count, 0.0);
    double s2 = 0.0;

    for (std::uint32_t m = 0u; m < n; ++m)
    {
        for (std::uint32_t j = 0u; j < n; ++j)
        {
            const double nx = (j < n / 2u) ? static_cast<double>(j) : static_cast<double>(j) - static_cast<double>(n);
            const double mz = (m < n / 2u) ? static_cast<double>(m) : static_cast<double>(m) - static_cast<double>(n);
            const double kx = 2.0 * std::numbers::pi_v<double> * nx / domainLen;
            const double kz = 2.0 * std::numbers::pi_v<double> * mz / domainLen;
            const double k = std::hypot(kx, kz);
            double P = 0.0;
            if (k > 1e-6)
            {
                const double b = std::exp(-0.5 * std::pow(std::log(k / kp) / 0.42, 2.0));
                const double ta = 0.03 * std::exp(-std::pow(kp / k, 2.0)) * std::exp(-std::pow(k / kc, 2.0));
                const double sw = 0.7 * std::exp(-0.5 * std::pow(std::log(k / kSw) / 0.32, 2.0));
                const double c = (kx * 0.28 + kz * 0.96) / k;
                P = ((b + ta + sw) * (0.25 + 0.75 * c * c) * (c < 0.0 ? 0.3 : 1.0)) / (k * k * k * k);
            }
            const double a = std::sqrt(P * 0.5);
            const std::size_t idx = static_cast<std::size_t>(m) * n + j;
            re[idx] = gauss() * a;
            im[idx] = gauss() * a;
            s2 += 2.0 * k * k * (re[idx] * re[idx] + im[idx] * im[idx]);
        }
    }

    const double sc = (s2 > 0.0) ? (0.062 / std::sqrt(s2)) : 0.0;
    std::vector<float> out(count * 4u, 0.0f);
    for (std::uint32_t m = 0u; m < n; ++m)
    {
        for (std::uint32_t j = 0u; j < n; ++j)
        {
            const std::size_t i = static_cast<std::size_t>(m) * n + j;
            const std::size_t conjIdx = static_cast<std::size_t>((n - m) % n) * n + ((n - j) % n);
            out[i * 4u + 0u] = static_cast<float>(re[i] * sc);
            out[i * 4u + 1u] = static_cast<float>(im[i] * sc);
            out[i * 4u + 2u] = static_cast<float>(re[conjIdx] * sc);
            out[i * 4u + 3u] = static_cast<float>(-im[conjIdx] * sc);
        }
    }
    return out;
}

GlowingPlanktonSim::GlowingPlanktonSim(std::uint32_t seed)
    : m_Rng(seed ? seed : 1337u)
{
    Reset(false);
}

float GlowingPlanktonSim::Rand01() noexcept
{
    m_Rng += 0x6d2b79f5u;
    std::uint32_t t = m_Rng;
    t = (t ^ (t >> 15u)) * (1u | t);
    t = (t + ((t ^ (t >> 7u)) * (61u | t))) ^ t;
    return static_cast<float>(t ^ (t >> 14u)) / 4294967296.0f;
}

float GlowingPlanktonSim::SampleShore(float x, float z) const noexcept
{
    return m_ShoreSampler ? m_ShoreSampler(x, z) : -0.6f;
}

void GlowingPlanktonSim::Reset(bool queueWelcomeSwirl)
{
    m_Time = 0.0f;
    m_RipAcc = 0.0f;
    m_Calm = 99.0f;
    m_AmbientTimer = 2.8f;
    m_SwirlActive = false;
    m_SwirlElapsed = 0.0f;
    m_PendingPlopEvents = 0u;
    m_LastPlopStrength = 0.0f;

    m_Pointers.clear();
    m_Fingers.clear();
    m_Impacts.clear();
    m_Jets.clear();
    m_Rings.clear();
    m_Later.clear();
    m_Drops.clear();

    m_Fishes = {{
        {-0.5f, -3.6f, 0.4f, 0.36f, 0.3f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f},
        {1.1f, -5.2f, 2.6f, 0.30f, 0.3f, 2.0f, 0.0f, 0.0f, 2.7f, 0.0f, 0.0f},
        {-0.9f, -7.2f, -0.7f, 0.42f, 0.3f, 4.0f, 0.0f, 0.0f, 4.4f, 0.0f, 0.0f},
    }};

    if (queueWelcomeSwirl)
    {
        QueueDemoSwirl();
    }
}

void GlowingPlanktonSim::SetPointer(std::uint64_t id, float x, float z, float camDist, bool down)
{
    const float clampedX = std::clamp(x, -5.6f, 5.6f);
    const float clampedZ = std::clamp(z, -10.8f, 0.5f);
    auto it = m_Pointers.find(id);
    if (it == m_Pointers.end())
    {
        m_Pointers.emplace(id, PointerState{true, clampedX, clampedZ, clampedX, clampedZ, camDist});
        if (down && SampleShore(clampedX, clampedZ) < 0.0f)
        {
            Plop(clampedX, clampedZ, 0.62f);
        }
    }
    else
    {
        it->second.On = true;
        it->second.tx = clampedX;
        it->second.tz = clampedZ;
        it->second.Dist = camDist;
    }
}

void GlowingPlanktonSim::ReleasePointer(std::uint64_t id)
{
    m_Pointers.erase(id);
}

void GlowingPlanktonSim::ClearPointers()
{
    m_Pointers.clear();
}

void GlowingPlanktonSim::Plop(float x, float z, float strength)
{
    const float k = std::max(0.15f, strength);
    m_Jets.push_back({x, z, 0.23f + 0.05f * k, k});
    m_Rings.push_back({x, z, 0.0f, k});
    for (int i = 0; i < 3; ++i)
    {
        m_Impacts.push_back({
            x + (Rand01() - 0.5f) * 0.02f * k,
            z + (Rand01() - 0.5f) * 0.02f * k,
            0.062f + 0.05f * k,
            0.068f * k,
        });
    }
    if (m_Rings.size() > kMaxRings)
    {
        m_Rings.erase(m_Rings.begin());
    }
    m_Later.push_back({x, z, 0.05f + 0.05f * k, 0.08f * k, 3.4f * k});
    for (int i = 0; i < 4; ++i)
    {
        const float q = Rand01() * kTwoPi;
        const float d = (0.07f + 0.12f * Rand01()) * k;
        m_Later.push_back({
            x + std::cos(q) * d,
            z + std::sin(q) * d,
            0.022f + 0.03f * Rand01(),
            (0.03f + 0.03f * Rand01()) * k,
            3.0f * k,
        });
    }

    const int dropCount = static_cast<int>(std::lround(44.0f * k));
    for (int i = 0; i < dropCount && m_Drops.size() < kMaxDrops; ++i)
    {
        const float a = Rand01() * kTwoPi;
        const float s = (0.12f + 0.75f * Rand01()) * k;
        const float up = (1.0f + 1.5f * Rand01()) * std::sqrt(k);
        const float rRand = Rand01();
        const float bRand = Rand01();
        m_Drops.push_back({
            x + std::cos(a) * 0.03f,
            0.02f,
            z + std::sin(a) * 0.03f,
            0.0025f + 0.01f * rRand * rRand * rRand * rRand,
            std::cos(a) * s,
            up,
            std::sin(a) * s,
            0.35f + 1.9f * bRand * bRand,
        });
    }
    m_Calm = 0.0f;
    ++m_PendingPlopEvents;
    m_LastPlopStrength = k;
}

void GlowingPlanktonSim::TriggerRandomSplash()
{
    const float x = (Rand01() - 0.5f) * 1.4f;
    const float z = -2.8f - Rand01() * 1.7f;
    Plop(x, z, 0.9f + 0.25f * Rand01());
}

void GlowingPlanktonSim::QueueDemoSwirl()
{
    m_SwirlActive = true;
    m_SwirlElapsed = 0.0f;
    m_SwirlDuration = 2.6f;
    m_Pointers.erase(kDemoSwirlPointerId);
}

void GlowingPlanktonSim::PushSeg(std::vector<StrokeSegment>& segs,
                                 float ax, float az, float bx, float bz,
                                 float r, float f, float vx, float vz, float g) const
{
    if (segs.size() < kMaxSegs)
    {
        segs.push_back({ax, az, bx, bz, r, f, vx, vz, g});
    }
}

void GlowingPlanktonSim::StepSwirl(float dt)
{
    if (!m_SwirlActive)
        return;

    m_SwirlElapsed += dt;
    const float u = m_SwirlElapsed / std::max(m_SwirlDuration, 0.1f);
    if (u >= 1.0f)
    {
        m_SwirlActive = false;
        ReleasePointer(kDemoSwirlPointerId);
        return;
    }

    // Smooth S-curve stroke across the foreground cove brushing boulder_01's front-left face (matches landscape.jpg).
    const float x = -0.90f + 1.45f * u + 0.16f * std::sin(u * kTwoPi * 1.0f);
    const float z = -2.95f + 0.70f * u - 0.22f * std::sin(u * kPi) + 0.14f * std::cos(u * kTwoPi * 1.1f);
    const float dist = std::sqrt(x * x + z * z + 1.38f * 1.38f);
    SetPointer(kDemoSwirlPointerId, x, z, dist, u < 0.04f);
    if (std::abs(u - 0.62f) < dt * 0.6f)
    {
        Plop(std::min(x, 0.36f), z, 0.88f);
    }
}

void GlowingPlanktonSim::StepFish(float dt, float t, const Components::GlowingPlankton& settings,
                                  std::vector<StrokeSegment>& segs)
{
    const std::size_t count = static_cast<std::size_t>(std::clamp(settings.FishCount, 0, static_cast<int>(kMaxFish)));
    const float fleeRadius = std::clamp(settings.FishFleeRadius, 0.1f, 3.0f);

    for (std::size_t i = 0u; i < count; ++i)
    {
        FishState& f = m_Fishes[i];
        f.next -= dt;
        if (f.next < 0.0f)
        {
            f.next = 2.5f + Rand01() * 5.0f;
            f.burst = 1.0f;
            f.tw = (Rand01() - 0.5f) * 1.6f;
        }
        f.burst *= std::exp(-dt * 1.1f);
        f.fear *= std::exp(-dt * 1.6f);
        f.sp += (0.24f + 1.05f * f.burst - f.sp) * std::min(1.0f, dt * 4.0f);
        f.tw *= std::exp(-dt * 0.8f);

        float turn = f.tw + 0.5f * std::sin(t * 0.37f + f.ph);
        constexpr float cx0 = 0.0f;
        constexpr float cz0 = -4.6f;
        const float dx = (f.x - cx0) / 2.6f;
        const float dz = (f.z - cz0) / 3.0f;
        const float out = dx * dx + dz * dz;
        if (out > 1.0f)
        {
            turn += 2.4f * WrapAngle(std::atan2(cz0 - f.z, cx0 - f.x) - f.a) * std::min(1.0f, out - 1.0f + 0.3f);
        }

        for (float s : {0.45f, 0.9f})
        {
            const float l = SampleShore(f.x + std::cos(f.a + 0.5f) * s, f.z + std::sin(f.a + 0.5f) * s);
            const float r = SampleShore(f.x + std::cos(f.a - 0.5f) * s, f.z + std::sin(f.a - 0.5f) * s);
            if (std::max(l, r) > -0.28f)
            {
                turn += (l > r) ? -3.6f : 3.6f;
            }
        }

        for (const auto& [id, p] : m_Pointers)
        {
            (void)id;
            if (!p.On)
                continue;
            const float d = std::hypot(p.x - f.x, p.z - f.z);
            if (d < fleeRadius)
            {
                f.burst = std::max(f.burst, 1.5f);
                f.fear = 1.0f;
                turn += 5.0f * WrapAngle(std::atan2(f.z - p.z, f.x - p.x) - f.a);
            }
        }

        f.a += std::clamp(turn, -4.0f, 4.0f) * dt;
        f.ph += dt * (5.0f + 14.0f * f.sp);
        f.b = std::sin(f.ph) * (0.5f + 0.6f * f.sp);
        const float ox = f.x;
        const float oz = f.z;
        const float c = std::cos(f.a);
        const float s = std::sin(f.a);
        f.x += c * f.sp * dt;
        f.z += s * f.sp * dt;
        const float w = std::cos(f.ph) * 0.35f * f.sp;
        const float tx = -c * f.len * 0.35f;
        const float tz = -s * f.len * 0.35f;

        PushSeg(
            segs,
            ox + tx, oz + tz,
            f.x + tx * 0.2f, f.z + tz * 0.2f,
            0.05f, 0.0f,
            (c * f.sp * 0.75f - s * w) * (0.3f + 0.7f * f.fear),
            (s * f.sp * 0.75f + c * w) * (0.3f + 0.7f * f.fear),
            f.fear * std::max(0.0f, f.sp - 0.2f) * 1.5f);
    }
}

void GlowingPlanktonSim::StepDrops(float dt)
{
    for (std::size_t i = m_Jets.size(); i-- > 0u;)
    {
        Jet& j = m_Jets[i];
        j.timer -= dt;
        if (j.timer > 0.0f)
            continue;
        const Jet finished = j;
        m_Jets.erase(m_Jets.begin() + static_cast<std::ptrdiff_t>(i));

        for (int n = 0; n < 2; ++n)
        {
            m_Impacts.push_back({finished.x, finished.z, 0.042f, -0.075f * finished.strength});
        }
        for (int n = 0; n < 7 && m_Drops.size() < kMaxDrops; ++n)
        {
            m_Drops.push_back({
                finished.x + (Rand01() - 0.5f) * 0.02f,
                0.03f + 0.012f * static_cast<float>(n),
                finished.z + (Rand01() - 0.5f) * 0.02f,
                0.012f - 0.0011f * static_cast<float>(n),
                (Rand01() - 0.5f) * 0.1f,
                (0.75f + 0.16f * static_cast<float>(n)) * std::sqrt(finished.strength),
                (Rand01() - 0.5f) * 0.1f,
                0.7f + 0.5f * Rand01(),
            });
        }
    }

    for (std::size_t i = m_Drops.size(); i-- > 0u;)
    {
        SplashDrop& d = m_Drops[i];
        d.vy -= 9.81f * dt;
        d.x += d.vx * dt;
        d.y += d.vy * dt;
        d.z += d.vz * dt;
        if (d.y < 0.0f && d.vy < 0.0f)
        {
            if (SampleShore(d.x, d.z) < 0.0f && m_Later.size() < 8u)
            {
                m_Later.push_back({d.x, d.z, 0.028f, 0.01f, 1.5f});
                m_Impacts.push_back({d.x, d.z, 0.036f, 0.007f + 0.6f * d.r});
            }
            m_Drops.erase(m_Drops.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

std::pair<float, float> GlowingPlanktonSim::EvalRoller(float t, float offset) noexcept
{
    constexpr float T0 = 17.0f;
    const float u = std::fmod(std::max(0.0f, t + offset), T0) / T0;
    const float s = std::pow(std::max(0.0f, std::sin(kPi * std::min(1.0f, u * 1.05f))), 1.4f) * (u < 0.95f ? 1.0f : 0.0f);
    return {-46.0f + u * 35.0f, s};
}

PlanktonStepOutput GlowingPlanktonSim::Step(float rawDt, const Components::GlowingPlankton& settings)
{
    const float dt = std::clamp(rawDt * std::max(0.0f, settings.PlaybackSpeed), 0.004f, 0.04f);
    m_Time += dt;

    if (settings.Activity != AmbientActivity::Calm && !m_SwirlActive && m_Pointers.empty())
    {
        m_AmbientTimer -= dt;
        if (m_AmbientTimer <= 0.0f)
        {
            if (settings.Activity == AmbientActivity::ActiveSwirls && Rand01() < 0.55f)
            {
                QueueDemoSwirl();
                m_AmbientTimer = 4.2f + Rand01() * 2.5f;
            }
            else
            {
                TriggerRandomSplash();
                m_AmbientTimer = (settings.Activity == AmbientActivity::ActiveSwirls)
                    ? (2.2f + Rand01() * 2.0f)
                    : (3.8f + Rand01() * 3.5f);
            }
        }
    }

    StepSwirl(dt);

    PlanktonStepOutput out{};
    out.Time = m_Time;
    out.Dt = dt;
    out.PlopEvents = m_PendingPlopEvents;
    out.LastPlopStrength = m_LastPlopStrength;
    m_PendingPlopEvents = 0u;

    std::vector<StrokeSegment> segs;
    segs.reserve(kMaxSegs);
    float stir = 0.0f;
    bool touchActive = false;
    float touchX = 0.0f;
    float touchZ = -4.6f;

    for (auto& [id, p] : m_Pointers)
    {
        (void)id;
        if (!p.On)
            continue;
        const float k = 1.0f - std::exp(-dt * 22.0f);
        const float ox = p.x;
        const float oz = p.z;
        p.x += (p.tx - p.x) * k;
        p.z += (p.tz - p.z) * k;
        const float vx = (p.x - ox) / dt;
        const float vz = (p.z - oz) / dt;
        const float sp = std::hypot(vx, vz);
        const float c = std::min(1.0f, 2.4f / (sp + 1e-4f));
        stir = std::max(stir, sp);
        touchActive = true;
        touchX = p.x;
        touchZ = p.z;
        if (sp > 0.02f)
        {
            PushSeg(segs, ox, oz, p.x, p.z,
                    0.037f + 0.0145f * p.Dist,
                    0.0055f * std::min(1.0f, sp),
                    vx * c, vz * c,
                    std::min(6.5f, 1.8f + sp * 4.4f));
        }
    }
    out.StirSpeed = stir;

    StepFish(dt, m_Time, settings, segs);
    StepDrops(dt);

    while (!m_Later.empty() && segs.size() < kMaxSegs)
    {
        const LaterSeg l = m_Later.front();
        m_Later.erase(m_Later.begin());
        PushSeg(segs, l.x, l.z, l.x, l.z, l.r, l.f, 0.0f, 0.0f, l.g);
    }

    out.SegCount = static_cast<std::uint32_t>(std::min(segs.size(), kMaxSegs));
    for (std::uint32_t i = 0u; i < out.SegCount; ++i)
    {
        out.Segs[i] = segs[i];
    }

    // Ripple fixed 60 Hz substeps with calm sleep (> 9 seconds).
    for (const auto& [id, p] : m_Pointers)
    {
        if (p.On && !m_Fingers.contains(id))
        {
            m_Fingers.emplace(id, FingerState{p.x, p.z, 0.0f, 0.0f});
        }
    }
    m_RipAcc = std::min(m_RipAcc + dt * 60.0f, 4.0f);
    for (int n = static_cast<int>(std::floor(m_RipAcc)); n > 0; --n, m_RipAcc -= 1.0f)
    {
        RippleSubstepData sub{};
        int fi = 0;
        std::vector<std::uint64_t> toErase;
        for (auto& [id, f] : m_Fingers)
        {
            const auto pit = m_Pointers.find(id);
            const bool on = (pit != m_Pointers.end() && pit->second.On);
            const float ox = f.x;
            const float oz = f.z;
            const float od = f.d;
            if (on)
            {
                f.x += (pit->second.x - f.x) / static_cast<float>(n);
                f.z += (pit->second.z - f.z) / static_cast<float>(n);
                f.R = 0.062f + 0.0225f * pit->second.Dist;
                f.d = std::min(1.0f, f.d + 0.3f);
            }
            else
            {
                f.d = std::max(0.0f, f.d - 0.25f);
            }
            if (fi < static_cast<int>(kMaxFingers))
            {
                sub.Fing[fi * 4 + 0] = ox;
                sub.Fing[fi * 4 + 1] = oz;
                sub.Fing[fi * 4 + 2] = f.x;
                sub.Fing[fi * 4 + 3] = f.z;
                sub.FingP[fi * 4 + 0] = od;
                sub.FingP[fi * 4 + 1] = f.d;
                sub.FingP[fi * 4 + 2] = f.R;
                sub.FingP[fi * 4 + 3] = 0.0f;
                ++fi;
            }
            if (!on && f.d <= 0.0f)
            {
                toErase.push_back(id);
            }
        }
        for (std::uint64_t id : toErase)
        {
            m_Fingers.erase(id);
        }

        const std::size_t impCount = std::min(m_Impacts.size(), kMaxImpacts);
        for (std::size_t i = 0u; i < impCount; ++i)
        {
            sub.Imp[i * 4 + 0] = m_Impacts[i].x;
            sub.Imp[i * 4 + 1] = m_Impacts[i].z;
            sub.Imp[i * 4 + 2] = m_Impacts[i].r;
            sub.Imp[i * 4 + 3] = m_Impacts[i].depth;
        }
        if (impCount > 0u)
        {
            m_Impacts.erase(m_Impacts.begin(), m_Impacts.begin() + static_cast<std::ptrdiff_t>(impCount));
        }

        if (!m_Fingers.empty() || sub.Imp[2] > 0.0f)
        {
            m_Calm = 0.0f;
        }
        else if ((m_Calm += 1.0f / 60.0f) > kRippleSleepSeconds)
        {
            continue;
        }
        out.RippleSubsteps.push_back(sub);
    }

    // Rings
    for (std::size_t i = m_Rings.size(); i-- > 0u;)
    {
        m_Rings[i].age += dt;
        if (m_Rings[i].age > 1.6f)
        {
            m_Rings.erase(m_Rings.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    for (std::size_t i = 0u; i < m_Rings.size() && i < kMaxRings; ++i)
    {
        out.Rings[i * 4 + 0] = m_Rings[i].x;
        out.Rings[i * 4 + 1] = m_Rings[i].z;
        out.Rings[i * 4 + 2] = m_Rings[i].age;
        out.Rings[i * 4 + 3] = m_Rings[i].strength;
    }

    // Fish
    std::uint32_t fleeing = 0u;
    for (std::size_t i = 0u; i < kMaxFish; ++i)
    {
        const FishState& f = m_Fishes[i];
        out.Fish[i * 4 + 0] = f.x;
        out.Fish[i * 4 + 1] = f.z;
        out.Fish[i * 4 + 2] = f.a;
        out.Fish[i * 4 + 3] = f.len;
        out.FishBend[i] = f.b;
        out.Telemetry.FishXZAngle[i * 3 + 0] = f.x;
        out.Telemetry.FishXZAngle[i * 3 + 1] = f.z;
        out.Telemetry.FishXZAngle[i * 3 + 2] = f.a;
        if (f.fear > 0.05f)
            ++fleeing;
    }

    const auto r0 = EvalRoller(m_Time, 3.0f);
    const auto r1 = EvalRoller(m_Time, 11.5f);
    out.Rollers = {r0.first, r0.second, r1.first, r1.second};

    out.Drops = m_Drops;
    out.Telemetry.Time = m_Time;
    out.Telemetry.CalmTimer = m_Calm;
    out.Telemetry.WaveSleeping = (m_Calm > kRippleSleepSeconds);
    out.Telemetry.ActiveDrops = static_cast<std::uint32_t>(m_Drops.size());
    out.Telemetry.ActiveRings = static_cast<std::uint32_t>(m_Rings.size());
    out.Telemetry.ActiveSegs = out.SegCount;
    out.Telemetry.FleeingFishCount = fleeing;
    out.Telemetry.StirSpeed = stir;
    out.Telemetry.TouchActive = touchActive;
    out.Telemetry.TouchX = touchX;
    out.Telemetry.TouchZ = touchZ;
    return out;
}

} // namespace GameEngine::GlowingPlankton
