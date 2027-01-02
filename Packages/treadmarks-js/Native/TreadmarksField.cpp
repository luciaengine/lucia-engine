// Ported from lucia-engine/TreadmarksJS (MIT License, commit 49f4bdd7c42af6c4daadf1a1713e6e8a277796af).
// Copyright (c) 2026-2027 Max Liebscher. See Packages/treadmarks-js/Licenses/TreadmarksJS-MIT.txt.
#include "TreadmarksField.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::Treadmarks
{
namespace
{

constexpr SurfacePresetInfo kPresets[] = {
    {"asphalt", "Asphalt Skid Marks", "Black rubber skid marks and wet spray films on road asphalt.",
     SurfaceKind::Asphalt, 0.002f, 0.015f, 0.0f},
    {"snow", "Deep Snow Tracks", "Cohesive deformable snow bed with raised rims, flaking, and settling.",
     SurfaceKind::Snow, 0.095f, 0.01f, 0.0f},
    {"clay", "Wet Clay Ruts", "Plastic clay deformation with tread lug pickup and road carry-out.",
     SurfaceKind::Clay, 0.065f, 0.012f, 0.45f},
    {"dust", "Dry Sand & Dust", "Granular sand/dust displacement with loose rim collapse and ejecta plumes.",
     SurfaceKind::Dust, 0.045f, 0.015f, 0.0f},
    {"leaves", "Fallen Leaves", "Clearable autumn leaf litter layer with rolling pickup and damp soil reveal.",
     SurfaceKind::Leaves, 0.03f, 0.015f, 0.25f},
    {"puddle", "Rain Puddle", "Submerged shallow basin with concentric capillary ripple waves and splash rings.",
     SurfaceKind::Puddle, 0.025f, 0.015f, 1.0f},
};

float Clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

float Smoothstep(float a, float b, float x) noexcept
{
    if (std::fabs(b - a) < 1e-6f)
        return x >= b ? 1.0f : 0.0f;
    const float t = Clamp01((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

float NextRand01(std::uint32_t& state) noexcept
{
    state = state * 1664525u + 1013904223u;
    return static_cast<float>(state >> 8u) / 16777216.0f;
}

std::pair<float, float> DefaultContactSize(const ContactSample& s) noexcept
{
    if (s.Kind == ContactKind::Tyre)
        return {0.275f, 0.27f};
    if (s.Kind == ContactKind::Sphere)
        return {0.24f, 0.24f};
    if (s.Kind == ContactKind::Blade)
        return {0.045f, 0.31f};
    switch (s.Sole)
    {
    case SoleProfile::Barefoot: return {0.104f, 0.256f};
    case SoleProfile::Paw: return {0.082f, 0.098f};
    case SoleProfile::Hoof: return {0.127f, 0.138f};
    case SoleProfile::Sledge: return {0.043f, 0.31f};
    default: return {0.115f, 0.29f};
    }
}

std::string_view SoundKeyForSurface(SurfaceKind kind) noexcept
{
    switch (kind)
    {
    case SurfaceKind::Asphalt: return "asphalt";
    case SurfaceKind::Snow: return "snow";
    case SurfaceKind::Clay: return "mud";
    case SurfaceKind::Dust: return "sand";
    case SurfaceKind::Leaves: return "leaves";
    case SurfaceKind::Puddle: return "water";
    }
    return "earth";
}

} // namespace

const SurfacePresetInfo* GetSurfacePresets(std::size_t& outCount)
{
    outCount = std::size(kPresets);
    return kPresets;
}

const char* SurfaceKindToString(SurfaceKind kind)
{
    switch (kind)
    {
    case SurfaceKind::Asphalt: return "asphalt";
    case SurfaceKind::Snow: return "snow";
    case SurfaceKind::Clay: return "clay";
    case SurfaceKind::Dust: return "dust";
    case SurfaceKind::Leaves: return "leaves";
    case SurfaceKind::Puddle: return "puddle";
    }
    return "snow";
}

const char* ContactKindToString(ContactKind kind)
{
    switch (kind)
    {
    case ContactKind::Foot: return "foot";
    case ContactKind::Tyre: return "tyre";
    case ContactKind::Sphere: return "sphere";
    case ContactKind::Blade: return "blade";
    }
    return "tyre";
}

const char* SoleProfileToString(SoleProfile sole)
{
    switch (sole)
    {
    case SoleProfile::Boot: return "boot";
    case SoleProfile::Barefoot: return "barefoot";
    case SoleProfile::Paw: return "paw";
    case SoleProfile::Hoof: return "hoof";
    case SoleProfile::Sledge: return "sledge";
    }
    return "boot";
}

const char* TyreTreadToString(TyreTread tread)
{
    switch (tread)
    {
    case TyreTread::Truck: return "truck";
    case TyreTread::Van: return "van";
    case TyreTread::Bike: return "bike";
    case TyreTread::Smooth: return "smooth";
    }
    return "truck";
}

TreadmarksField::TreadmarksField(const TreadmarksConfig& config)
{
    Reset(config);
}

void TreadmarksField::Reset(const TreadmarksConfig& config)
{
    m_Config = config;
    m_Config.Resolution = std::clamp(m_Config.Resolution, 32u, 512u);
    m_Config.CellSize = std::max(0.002f, m_Config.CellSize);
    m_Config.Levels = std::clamp(m_Config.Levels, 1u, 4u);
    m_Config.MaxSink = std::max(0.001f, m_Config.MaxSink);
    m_Res = m_Config.Resolution;
    m_Cell = m_Config.CellSize;
    m_SeedState = config.Seed ? config.Seed : 17u;
    AllocateGrid();
    Clear();
}

void TreadmarksField::AllocateGrid()
{
    const std::size_t count = static_cast<std::size_t>(m_Res) * m_Res;
    m_Offset.assign(count, 0.0f);
    m_Compaction.assign(count, 0.0f);
    m_Marks.assign(count, 0.0f);
    m_LeafCover.assign(count, m_Config.Kind == SurfaceKind::Leaves ? 1.0f : 0.0f);
    m_Moisture.assign(count, m_Config.Kind == SurfaceKind::Puddle ? 1.0f : m_Config.Wetness);
    m_Damage.assign(count, 0.0f);
    m_Rings.assign(kMaxRings, RippleRing{});
    m_Particles.assign(kMaxParticles, EjectaParticle{});
    m_Slots.assign(32u, SlotState{});
}

void TreadmarksField::Clear()
{
    std::fill(m_Offset.begin(), m_Offset.end(), 0.0f);
    std::fill(m_Compaction.begin(), m_Compaction.end(), 0.0f);
    std::fill(m_Marks.begin(), m_Marks.end(), 0.0f);
    std::fill(m_LeafCover.begin(), m_LeafCover.end(), m_Config.Kind == SurfaceKind::Leaves ? 1.0f : 0.0f);
    std::fill(m_Moisture.begin(), m_Moisture.end(), m_Config.Kind == SurfaceKind::Puddle ? 1.0f : m_Config.Wetness);
    std::fill(m_Damage.begin(), m_Damage.end(), 0.0f);
    std::fill(m_Rings.begin(), m_Rings.end(), RippleRing{});
    std::fill(m_Particles.begin(), m_Particles.end(), EjectaParticle{});
    std::fill(m_Slots.begin(), m_Slots.end(), SlotState{});
    m_PendingSounds.clear();
    m_StampCount = 0u;
    m_Active = false;
}

float TreadmarksField::GetHalfExtent() const
{
    return 0.5f * static_cast<float>(m_Res) * m_Cell;
}

bool TreadmarksField::WorldToCell(float x, float z, float& outU, float& outV) const
{
    const float half = GetHalfExtent();
    outU = (x + half) / m_Cell;
    outV = (z + half) / m_Cell;
    return outU >= -4.0f && outV >= -4.0f && outU <= static_cast<float>(m_Res) + 4.0f &&
           outV <= static_cast<float>(m_Res) + 4.0f;
}

float TreadmarksField::EvalProfile(const ContactSample& s, float u, float t, float width, float length) const
{
    const float r = std::sqrt(u * u + t * t);
    if (s.Kind == ContactKind::Sphere)
        return std::max(0.0f, 1.0f - r * r);
    if (s.Kind == ContactKind::Blade)
        return std::fabs(u) <= 1.0f && std::fabs(t) <= 1.0f ? (1.0f - 0.15f * std::fabs(u)) : 0.0f;
    if (s.Kind == ContactKind::Tyre)
    {
        if (std::fabs(u) > 1.0f || std::fabs(t) > 1.0f)
            return 0.0f;
        const float edge = Smoothstep(1.0f, 0.72f, std::fabs(u)) * Smoothstep(1.0f, 0.65f, std::fabs(t));
        float lug = 1.0f;
        if (s.Tread == TyreTread::Truck)
        {
            const float chevron = std::sin((t * length * 28.0f + std::fabs(u) * 2.2f));
            lug = 0.72f + 0.28f * (chevron > 0.0f ? 1.0f : 0.25f);
        }
        else if (s.Tread == TyreTread::Van)
        {
            const float groove = std::cos(u * 9.5f);
            lug = 0.78f + 0.22f * Smoothstep(-0.2f, 0.4f, groove);
        }
        else if (s.Tread == TyreTread::Bike)
        {
            lug = 0.65f + 0.35f * (std::sin(t * 24.0f) > 0.0f ? 1.0f : 0.0f);
        }
        (void)width;
        return edge * lug;
    }

    // Foot profiles (boot, barefoot, paw, hoof, sledge).
    if (s.Sole == SoleProfile::Paw)
    {
        const float pad = std::max(0.0f, 1.0f - ((u * u) / 0.35f + ((t - 0.2f) * (t - 0.2f)) / 0.18f));
        float toes = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            const float tx = -0.6f + 0.4f * static_cast<float>(i);
            const float ty = (i == 0 || i == 3) ? -0.35f : -0.58f;
            toes = std::max(toes, 1.0f - (((u - tx) * (u - tx)) / 0.055f + ((t - ty) * (t - ty)) / 0.065f));
        }
        return std::max(pad, toes);
    }
    if (s.Sole == SoleProfile::Hoof)
    {
        const float d = std::sqrt(u * u * 1.05f + t * t);
        const float wall = Smoothstep(0.62f, 0.85f, d) * Smoothstep(1.0f, 0.88f, d);
        return wall * 0.95f + 0.25f * Smoothstep(0.75f, 0.2f, d);
    }
    // Boot / barefoot dual-lobe footprint with arch narrowing.
    const float archPinch = 1.0f - 0.32f * std::exp(-t * t * 9.0f);
    const float ellip = (u * u) / (archPinch * archPinch) + t * t;
    const float base = Smoothstep(1.0f, 0.72f, ellip);
    const float heelGap = std::exp(-std::pow(t - 0.18f, 2.0f) * 35.0f) * 0.42f;
    return std::max(0.0f, base * (1.0f - heelGap));
}

void TreadmarksField::Track(std::uint32_t slot, const ContactSample& sample, bool release)
{
    if (slot >= m_Slots.size())
        m_Slots.resize(slot + 1u);
    auto& st = m_Slots[slot];
    ContactSample s = sample;
    if (!s.HasFrom && st.Valid)
    {
        s.FromX = st.LastX;
        s.FromZ = st.LastZ;
        s.HasFrom = true;
    }
    (void)Stamp(s, slot);
    if (release)
    {
        st.Valid = false;
    }
    else
    {
        st.Valid = true;
        st.LastX = sample.X;
        st.LastZ = sample.Z;
    }
}

bool TreadmarksField::Stamp(const ContactSample& sample, std::uint32_t slot)
{
    if (sample.Pressure <= 0.0f)
        return false;
    if (slot >= m_Slots.size())
        m_Slots.resize(slot + 1u);
    auto& st = m_Slots[slot];

    const auto [defW, defL] = DefaultContactSize(sample);
    const float width = sample.Width > 0.0f ? sample.Width : defW;
    const float length = sample.Length > 0.0f ? sample.Length : defL;
    const float fromX = sample.HasFrom ? sample.FromX : sample.X;
    const float fromZ = sample.HasFrom ? sample.FromZ : sample.Z;
    const float vx = sample.X - fromX;
    const float vz = sample.Z - fromZ;
    const float dist = std::hypot(vx, vz);

    float fx = sample.DirX;
    float fz = sample.DirZ;
    if (dist > 1e-4f)
    {
        fx = vx / dist;
        fz = vz / dist;
    }
    else
    {
        const float norm = std::hypot(fx, fz);
        if (norm > 1e-5f)
        {
            fx /= norm;
            fz /= norm;
        }
        else
        {
            fx = 0.0f;
            fz = -1.0f;
        }
    }
    const float rx = -fz;
    const float rz = fx;

    const float halfW = width * 0.5f;
    const float halfL = length * 0.5f;
    const float rimMargin = std::max(halfW, halfL) * 0.55f;
    const float pad = std::max(halfW, halfL) + rimMargin;
    const float minX = std::min(fromX, sample.X) - pad;
    const float maxX = std::max(fromX, sample.X) + pad;
    const float minZ = std::min(fromZ, sample.Z) - pad;
    const float maxZ = std::max(fromZ, sample.Z) + pad;

    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    if (!WorldToCell(minX, minZ, u0, v0) && !WorldToCell(maxX, maxZ, u1, v1))
        return false;
    (void)WorldToCell(maxX, maxZ, u1, v1);

    const int xStart = std::max(0, static_cast<int>(std::floor(u0)));
    const int xEnd = std::min(static_cast<int>(m_Res) - 1, static_cast<int>(std::ceil(u1)));
    const int zStart = std::max(0, static_cast<int>(std::floor(v0)));
    const int zEnd = std::min(static_cast<int>(m_Res) - 1, static_cast<int>(std::ceil(v1)));
    if (xStart > xEnd || zStart > zEnd)
        return false;

    const float half = GetHalfExtent();
    const float targetSink =
        (m_Config.Kind == SurfaceKind::Asphalt) ? 0.0f
        : m_Config.MaxSink * std::clamp(sample.Pressure, 0.0f, 1.5f) *
              (sample.Kind == ContactKind::Tyre ? 0.92f : 0.85f);
    const float rimRatio = (m_Config.Kind == SurfaceKind::Snow) ? 0.36f
                         : (m_Config.Kind == SurfaceKind::Clay) ? 0.42f
                         : (m_Config.Kind == SurfaceKind::Dust) ? 0.28f
                         : (m_Config.Kind == SurfaceKind::Leaves) ? 0.18f
                                                                  : 0.12f;

    float deepest = 0.0f;
    for (int gz = zStart; gz <= zEnd; ++gz)
    {
        const float wz = (static_cast<float>(gz) + 0.5f) * m_Cell - half;
        for (int gx = xStart; gx <= xEnd; ++gx)
        {
            const float wx = (static_cast<float>(gx) + 0.5f) * m_Cell - half;
            const float segT = (dist > 1e-5f) ? std::clamp(((wx - fromX) * fx + (wz - fromZ) * fz) / dist, 0.0f, 1.0f) : 0.0f;
            const float cx = fromX + fx * (segT * dist);
            const float cz = fromZ + fz * (segT * dist);
            const float dx = wx - cx;
            const float dz = wz - cz;
            const float across = (dx * rx + dz * rz) / std::max(1e-4f, halfW);
            const float along = (dx * fx + dz * fz) / std::max(1e-4f, halfL);
            const std::size_t idx = static_cast<std::size_t>(gz) * m_Res + static_cast<std::size_t>(gx);

            const float imprint = EvalProfile(sample, across, along, width, length);
            if (imprint > 0.0f)
            {
                if (m_Config.Kind == SurfaceKind::Asphalt)
                {
                    const float slipFactor = std::clamp(std::fabs(sample.Slip) + 0.15f * sample.Impact, 0.15f, 1.0f);
                    m_Marks[idx] = std::max(m_Marks[idx], Clamp01(imprint * slipFactor * sample.Pressure));
                    m_Compaction[idx] = std::max(m_Compaction[idx], imprint * 0.5f);
                }
                else
                {
                    const float desired = -targetSink * imprint;
                    if (desired < m_Offset[idx])
                    {
                        m_Offset[idx] = desired;
                        deepest = std::max(deepest, -desired);
                    }
                    m_Compaction[idx] = std::max(m_Compaction[idx], Clamp01(imprint));
                    m_Damage[idx] = std::max(m_Damage[idx], Clamp01(imprint * 0.85f));
                    if (m_Config.Kind == SurfaceKind::Leaves)
                        m_LeafCover[idx] = std::max(0.0f, m_LeafCover[idx] - imprint * 0.9f);
                    if (m_Config.Kind == SurfaceKind::Clay)
                    {
                        st.PickupCoating = std::min(1.0f, st.PickupCoating + 0.03f * imprint);
                        m_Moisture[idx] = std::max(m_Moisture[idx], 0.45f + 0.45f * imprint);
                    }
                    else if (st.PickupCoating > 0.01f)
                    {
                        m_Marks[idx] = std::max(m_Marks[idx], st.PickupCoating * imprint);
                    }
                }
            }
            else if (m_Config.Kind != SurfaceKind::Asphalt && m_Offset[idx] >= 0.0f && m_Compaction[idx] < 0.25f)
            {
                // Displaced shoulder / raised rim around the cavity (do not refill an already compacted rut).
                const float rOuter = std::hypot(across * 0.85f, along * 0.72f);
                if (rOuter > 0.78f && rOuter < 1.72f)
                {
                    const float bell = std::sin(Clamp01((rOuter - 0.78f) / 0.94f) * std::numbers::pi_v<float>);
                    const float lift = targetSink * rimRatio * bell * bell;
                    m_Offset[idx] = std::min(m_Config.MaxSink * 0.6f, std::max(m_Offset[idx], lift));
                    if (m_Config.Kind == SurfaceKind::Leaves)
                        m_LeafCover[idx] = std::min(1.4f, m_LeafCover[idx] + 0.18f * bell);
                }
            }
        }
    }

    // Carry-out decay for coating picked up from clay/mud.
    if (m_Config.Kind != SurfaceKind::Clay && st.PickupCoating > 0.0f)
    {
        st.DistanceCarried += dist;
        st.PickupCoating *= std::exp(-std::max(0.01f, dist) * 0.35f);
    }
    if (m_Config.Kind == SurfaceKind::Leaves && sample.Kind != ContactKind::Blade && st.LeavesStuck < 9u)
    {
        if (sample.Speed > 0.1f && NextRand01(m_SeedState) < 0.35f)
            ++st.LeavesStuck;
    }

    if (m_Config.Kind == SurfaceKind::Puddle || m_Config.Wetness > 0.55f)
        SpawnRing(sample.X, 0.0f, sample.Z, std::clamp(0.35f + sample.Impact * 0.65f + sample.Speed * 0.08f, 0.2f, 1.0f));
    if (sample.Speed > 0.25f || sample.Impact > 0.2f)
        SpawnEjecta(sample, deepest);
    EmitSound(sample, deepest);

    ++m_StampCount;
    m_Active = true;
    return true;
}

void TreadmarksField::SpawnRing(float x, float y, float z, float energy)
{
    auto& r = m_Rings[m_NextRing++ % kMaxRings];
    r.X = x;
    r.Y = y;
    r.Z = z;
    r.Age = 0.0f;
    r.Energy = Clamp01(energy);
    r.Radius = 0.046f;
    r.Active = true;
}

void TreadmarksField::SpawnEjecta(const ContactSample& s, float depth)
{
    if (m_Config.Kind == SurfaceKind::Asphalt && m_Config.Wetness <= 0.1f && s.Impact <= 0.1f)
        return;
    const int count = (s.Impact > 0.4f) ? 6 : 3;
    for (int i = 0; i < count; ++i)
    {
        auto& p = m_Particles[m_NextParticle++ % kMaxParticles];
        const float ang = NextRand01(m_SeedState) * 2.0f * std::numbers::pi_v<float>;
        const float spd = (0.4f + 0.9f * NextRand01(m_SeedState)) * std::max(0.5f, s.Speed * 0.45f);
        p.Position = {s.X, depth > 0.0f ? -depth * 0.5f : 0.01f, s.Z};
        p.Velocity = {std::cos(ang) * spd * 0.5f - s.DirX * spd * 0.3f,
                      0.7f + 1.1f * NextRand01(m_SeedState) + s.Impact * 0.8f,
                      std::sin(ang) * spd * 0.5f - s.DirZ * spd * 0.3f};
        p.Age = 0.0f;
        p.Lifetime = 0.35f + 0.35f * NextRand01(m_SeedState);
        p.Size = 0.008f + 0.016f * NextRand01(m_SeedState);
        p.Active = true;
    }
}

void TreadmarksField::EmitSound(const ContactSample& s, float depth)
{
    FootSoundEvent ev;
    ev.MaterialKey = std::string(SoundKeyForSurface(m_Config.Kind));
    ev.Variant = (++m_Serial) % 3u;
    ev.SinkDepth = depth;
    ev.Speed = s.Speed;
    ev.Impact = std::clamp(s.Impact > 0.0f ? s.Impact : 0.28f + s.Speed * 0.138f, 0.0f, 1.0f);
    ev.Landing = s.Impact > 0.7f;
    const float deep = Clamp01(depth / 0.35f);
    ev.Gain = (s.Kind == ContactKind::Tyre ? 0.044f + 0.068f * Clamp01(s.Speed / 8.0f) : 0.23f + 0.40f * ev.Impact) *
              (1.0f + 0.24f * deep);
    ev.PlaybackRate = 0.984f + 0.032f * std::sin(3.21f * static_cast<float>(m_Serial)) - 0.155f * deep;
    m_PendingSounds.push_back(std::move(ev));
}

void TreadmarksField::Update(float dtSeconds)
{
    const float dt = std::clamp(dtSeconds, 0.0f, 0.25f);
    if (dt <= 0.0f)
        return;

    bool anyActive = false;

    // Ripple ring propagation (matches upstream `rings.js`).
    for (auto& r : m_Rings)
    {
        if (!r.Active)
            continue;
        r.Age += dt;
        if (r.Age >= 0.88f)
        {
            r.Active = false;
            r.Energy = 0.0f;
            continue;
        }
        r.Radius = 0.046f + 0.495f * r.Age + 0.109f * (1.0f - std::exp(-7.0f * r.Age));
        anyActive = true;
    }

    // Ejecta ballistic integration.
    for (auto& p : m_Particles)
    {
        if (!p.Active)
            continue;
        p.Age += dt;
        if (p.Age >= p.Lifetime)
        {
            p.Active = false;
            continue;
        }
        p.Velocity[1] -= 9.81f * dt;
        p.Position[0] += p.Velocity[0] * dt;
        p.Position[1] += p.Velocity[1] * dt;
        p.Position[2] += p.Velocity[2] * dt;
        if (p.Position[1] < 0.0f)
        {
            p.Position[1] = 0.0f;
            p.Velocity[1] *= -0.15f;
            p.Velocity[0] *= 0.5f;
            p.Velocity[2] *= 0.5f;
        }
        anyActive = true;
    }

    // Weather refill / snow settling / leaf recovery.
    const float refill = m_Config.WeatherRefillRate;
    if (refill > 0.0f)
    {
        const float factor = std::exp(-refill * dt);
        for (std::size_t i = 0; i < m_Offset.size(); ++i)
        {
            if (std::fabs(m_Offset[i]) > 1e-5f)
            {
                m_Offset[i] *= factor;
                anyActive = true;
            }
            if (m_Marks[i] > 1e-4f)
            {
                m_Marks[i] *= factor;
                anyActive = true;
            }
        }
    }
    if (m_Config.Kind == SurfaceKind::Leaves && m_Config.LeafRecoverySec > 0.0f)
    {
        const float alpha = dt / m_Config.LeafRecoverySec;
        for (float& lc : m_LeafCover)
        {
            if (std::fabs(lc - 1.0f) > 1e-3f)
            {
                lc += (1.0f - lc) * std::min(1.0f, alpha * 0.25f);
                anyActive = true;
            }
        }
    }

    m_Active = anyActive;
}

SurfaceSample TreadmarksField::SurfaceAt(float x, float z) const
{
    SurfaceSample out{};
    const float half = GetHalfExtent();
    const float fx = (x + half) / m_Cell - 0.5f;
    const float fz = (z + half) / m_Cell - 0.5f;
    if (fx < 0.0f || fz < 0.0f || fx >= static_cast<float>(m_Res - 1u) || fz >= static_cast<float>(m_Res - 1u))
        return out;

    const int x0 = static_cast<int>(std::floor(fx));
    const int z0 = static_cast<int>(std::floor(fz));
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);

    auto bilerp = [&](const std::vector<float>& grid) -> float {
        const float a = grid[static_cast<std::size_t>(z0) * m_Res + x0];
        const float b = grid[static_cast<std::size_t>(z0) * m_Res + x0 + 1];
        const float c = grid[static_cast<std::size_t>(z0 + 1) * m_Res + x0];
        const float d = grid[static_cast<std::size_t>(z0 + 1) * m_Res + x0 + 1];
        return (a * (1.0f - tx) + b * tx) * (1.0f - tz) + (c * (1.0f - tx) + d * tx) * tz;
    };

    out.HeightOffset = bilerp(m_Offset);
    out.SinkDepth = std::max(0.0f, -out.HeightOffset);
    out.RimHeight = std::max(0.0f, out.HeightOffset);
    out.Compaction = bilerp(m_Compaction);
    out.MarkIntensity = bilerp(m_Marks);
    out.LeafCover = bilerp(m_LeafCover);
    out.Moisture = bilerp(m_Moisture);
    if (m_Config.Kind == SurfaceKind::Puddle)
        out.WaterDepth = std::max(0.0f, 0.008f + out.SinkDepth);
    return out;
}

PickupState TreadmarksField::GetPickupState(std::uint32_t slot) const
{
    if (slot >= m_Slots.size())
        return {};
    return {m_Slots[slot].PickupCoating, m_Slots[slot].DistanceCarried, m_Slots[slot].LeavesStuck};
}

float TreadmarksField::GetTotalDisplacedVolume() const
{
    double vol = 0.0;
    const double area = static_cast<double>(m_Cell) * static_cast<double>(m_Cell);
    for (float h : m_Offset)
        vol += std::fabs(static_cast<double>(h)) * area;
    return static_cast<float>(vol);
}

float TreadmarksField::GetMaxSinkDepth() const
{
    float best = 0.0f;
    for (float h : m_Offset)
        best = std::max(best, -h);
    return best;
}

void TreadmarksField::SynthesizeFootstepPcm(std::vector<float>& outSamples,
                                            std::uint32_t sampleRate,
                                            std::string_view materialKey,
                                            std::uint32_t variant,
                                            float sinkDepth)
{
    struct MatParams
    {
        float baseHz, decay, count, hz, spread, noise;
    };
    MatParams p{92.0f, 65.0f, 21.0f, 912.0f, 0.154f, 0.285f};
    if (materialKey == "stone") p = {174, 42, 4, 1850, .077f, .105f};
    else if (materialKey == "asphalt") p = {142, 57, 12, 1200, .093f, .162f};
    else if (materialKey == "earth") p = {107, 63, 18, 739, .131f, .246f};
    else if (materialKey == "leaves") p = {103, 75, 56, 2570, .176f, .39f};
    else if (materialKey == "mud") p = {84, 52, 22, 428, .156f, .34f};
    else if (materialKey == "snow") p = {77, 68, 46, 1310, .193f, .49f};
    else if (materialKey == "sand") p = {89, 72, 39, 2040, .207f, .28f};
    else if (materialKey == "water") p = {83, 57, 53, 858, .217f, .34f};

    constexpr float kDuration = 0.31f;
    const std::size_t len = static_cast<std::size_t>(std::ceil(kDuration * static_cast<float>(sampleRate)));
    outSamples.assign(len, 0.0f);
    if (len == 0u || sampleRate == 0u)
        return;

    const float deep = Clamp01(sinkDepth / 0.35f);
    const float damp = p.decay * (1.0f - 0.28f * deep);
    const float freq = p.hz * (1.0f - 0.22f * deep);
    const float roll = p.noise * (1.0f + 0.25f * deep);
    std::uint32_t s = 0x5d1a42u + 37u * variant + static_cast<std::uint32_t>(p.baseHz) * 109u;
    constexpr float kTau = 2.0f * std::numbers::pi_v<float>;
    const float heel = kTau * p.baseHz * (0.91f + 0.165f * NextRand01(s));
    const float toe = 0.038f + 0.033f * NextRand01(s);
    const float rate = static_cast<float>(sampleRate);
    const float low = 1.0f - std::exp(-kTau * freq * 0.4f / rate);
    const float mid = 1.0f - std::exp(-kTau * freq * 1.1f / rate);
    float u = 0.0f, v = 0.0f;

    for (std::size_t i = 0; i < len; ++i)
    {
        const float t = static_cast<float>(i) / rate;
        const float b = t - toe;
        const float raw = NextRand01(s) * 2.0f - 1.0f;
        u += low * (raw - u);
        v += mid * (raw - v);
        const float thud = std::exp(-damp * t);
        const float env = std::min(1.0f, t * 800.0f);
        const float body = (0.118f * std::sin(heel * t * (1.17f - 0.9f * t)) + 0.24f * u) * thud;
        const float land = b > 0.0f ? (0.076f * std::sin(0.82f * heel * b) + 0.16f * u) *
                                          std::exp(-1.32f * damp * b) * std::min(1.0f, b * 470.0f)
                                    : 0.0f;
        const float brush = roll * (0.44f * thud + std::exp(-17.0f * std::fabs(b))) * (v - u);
        outSamples[i] = (body + land + brush) * env;
    }

    const std::size_t fade = std::min(len, static_cast<std::size_t>(std::floor(rate * 0.015f)));
    for (std::size_t i = 0; i < fade; ++i)
        outSamples[len - 1u - i] *= static_cast<float>(i) / static_cast<float>(std::max<std::size_t>(1u, fade));
}

} // namespace GameEngine::Treadmarks
