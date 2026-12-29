#include "GroundsJsDeformation.h"
#include "GroundsJsCatalog.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace GameEngine::GroundsJs
{
namespace
{

float Saturate(float x)
{
    return std::max(0.0f, std::min(1.0f, x));
}

float Smooth(float a, float b, float x)
{
    if (std::abs(b - a) < 1e-8f)
        return x >= b ? 1.0f : 0.0f;
    const float t = Saturate((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

float Cubic(float t)
{
    return t * t * (3.0f - 2.0f * t);
}

int32_t PositiveMod(int32_t value, int32_t mod)
{
    const int32_t r = value % mod;
    return r < 0 ? r + mod : r;
}

int32_t FloorDiv(int32_t a, int32_t b)
{
    return static_cast<int32_t>(std::floor(static_cast<double>(a) / static_cast<double>(b)));
}

struct StampShapeDefaults
{
    float Width = 0.145f;
    float Length = 0.305f;
    float LoadFactor = 0.77f;
    float CornerRatio = 0.85f;
};

StampShapeDefaults GetShapeDefaults(StampKind kind)
{
    switch (kind)
    {
    case StampKind::Foot:   return {0.145f, 0.305f, 0.77f, 0.85f};
    case StampKind::Body:   return {0.520f, 1.650f, 0.46f, 0.85f};
    case StampKind::Tyre:   return {0.285f, 0.360f, 0.65f, 0.24f};
    case StampKind::Sledge: return {0.085f, 1.120f, 0.49f, 0.46f};
    default:                return {0.145f, 0.305f, 0.77f, 0.85f};
    }
}

struct RoundedBoxPart
{
    float OffsetU = 0.0f;
    float OffsetV = 0.0f;
    float HalfU = 0.0f;
    float HalfV = 0.0f;
    float Radius = 0.0f;
};

} // namespace

float GroundsDeformationField::Grain(int32_t x, int32_t z, uint32_t seed)
{
    uint32_t h = static_cast<uint32_t>(x) * 0x5f356495u ^ static_cast<uint32_t>(z) * 0x2c1b3c6du ^ seed;
    h = (h ^ (h >> 16u)) * 0x7feb352du;
    h = (h ^ (h >> 15u)) * 0x846ca68bu;
    h = h ^ (h >> 16u);
    return static_cast<float>(h) / 4294967296.0f;
}

float GroundsDeformationField::Noise(float x, float z, uint32_t seed)
{
    const int32_t i = static_cast<int32_t>(std::floor(x));
    const int32_t j = static_cast<int32_t>(std::floor(z));
    const float u = Smooth(0.0f, 1.0f, x - static_cast<float>(i));
    const float v = Smooth(0.0f, 1.0f, z - static_cast<float>(j));
    const float top = Grain(i, j, seed) * (1.0f - u) + Grain(i + 1, j, seed) * u;
    const float bot = Grain(i, j + 1, seed) * (1.0f - u) + Grain(i + 1, j + 1, seed) * u;
    return (top * (1.0f - v) + bot * v) - 0.5f;
}

GroundsDeformationField::GroundsDeformationField(const GroundsDeformationConfig& config)
    : m_Material(config.Material)
    , m_Soil(GetSoilParameters(config.Material))
    , m_Depth(config.Depth > 0.0f ? config.Depth : GetSoilParameters(config.Material).Depth)
    , m_Size(std::max(1.0f, config.Size))
    , m_Relief(std::max(0.0f, config.Relief))
    , m_Seed(config.Seed)
    , m_HeightFn(config.HeightFn)
{
    int32_t res = std::clamp(config.Resolution, 64, 512);
    res = (res / 32) * 32;
    if (res < 64)
        res = 64;
    m_SizeN = res;
    m_Half = res / 2;
    m_Cell = m_Size / static_cast<float>(m_SizeN);
    m_Span = std::max(1, std::min(m_Half - 1, static_cast<int32_t>(std::lround(0.115f / m_Cell))));

    const std::size_t count = static_cast<std::size_t>(m_SizeN) * static_cast<std::size_t>(m_SizeN);
    m_Data.resize(count);
    m_Active.assign(count, 0);
    m_Slot.assign(count, -1);
    m_Moving.assign(count, 0u);
    m_Flux.assign(count, 0.0f);
    m_RimIndices.assign(count, 0);
    m_RimWeights.assign(count, 0.0f);

    SetWeather(config.Snowfall, config.Wind);
    Move(config.CenterX, config.CenterZ);
    UpdateStats();
}

int32_t GroundsDeformationField::Index(int32_t i, int32_t j) const noexcept
{
    return PositiveMod(i, m_SizeN) + PositiveMod(j, m_SizeN) * m_SizeN;
}

int32_t GroundsDeformationField::WrapCoord(int32_t address, int32_t center) const noexcept
{
    return address - FloorDiv(address - center + m_Half, m_SizeN) * m_SizeN;
}

float GroundsDeformationField::EvalBaseHeight(int32_t i, int32_t j) const
{
    const float x = static_cast<float>(i) * m_Cell;
    const float z = static_cast<float>(j) * m_Cell;
    const float authored = m_HeightFn ? m_HeightFn(x, z) : 0.0f;
    if (m_Relief <= 0.0f)
        return authored;

    const float u = x * 0.84f + z * 0.54f;
    const float v = z * 0.84f - x * 0.54f;
    const float bank = Noise(u * 0.23f + 31.7f, v * 0.43f + 4.3f, m_Seed);
    const float wind = Noise(u * 0.55f, v * 1.4f + bank, m_Seed + 13u);
    const float crust = Noise(x * 3.6f, z * 4.3f, m_Seed + 37u);
    float bed = 0.0f;
    if (m_Material == ReactiveMaterial::Snow)
        bed = bank * 0.31f + wind * 0.087f + crust * 0.014f;
    else if (m_Material == ReactiveMaterial::Mud)
        bed = bank * 0.073f + wind * 0.044f + crust * 0.025f + Noise(x * 9.1f, z * 9.1f, m_Seed + 49u) * 0.011f;
    else
        bed = bank * 0.09f + wind * 0.032f + crust * 0.006f;

    return authored + m_Relief * bed;
}

void GroundsDeformationField::Evict(int32_t k)
{
    const int32_t s = m_Slot[static_cast<std::size_t>(k)];
    if (s >= 0)
    {
        const int32_t last = m_Active[static_cast<std::size_t>(--m_Used)];
        m_Active[static_cast<std::size_t>(s)] = last;
        m_Slot[static_cast<std::size_t>(last)] = s;
        m_Slot[static_cast<std::size_t>(k)] = -1;
    }
    CellSample& cell = m_Data[static_cast<std::size_t>(k)];
    cell.Delta = 0.0f;
    cell.Compaction = 0.0f;
    cell.Water = 0.0f;
    m_Flux[static_cast<std::size_t>(k)] = 0.0f;
    m_Moving[static_cast<std::size_t>(k)] = 0u;
}

void GroundsDeformationField::Wake(int32_t k, uint8_t ticks)
{
    const std::size_t idx = static_cast<std::size_t>(k);
    if (m_Slot[idx] < 0)
    {
        m_Slot[idx] = m_Used;
        m_Active[static_cast<std::size_t>(m_Used++)] = k;
    }
    if (ticks > m_Moving[idx])
        m_Moving[idx] = ticks;
    m_Settling = true;
}

void GroundsDeformationField::LoadRect(int32_t x0, int32_t z0, int32_t x1, int32_t z1, bool retain)
{
    for (int32_t j = z0; j < z1; ++j)
    {
        for (int32_t i = x0; i < x1; ++i)
        {
            const int32_t k = Index(i, j);
            const std::size_t idx = static_cast<std::size_t>(k);
            if (retain && m_Slot[idx] >= 0)
            {
                const int32_t oldI = WrapCoord(k % m_SizeN, m_CenterI);
                const int32_t oldJ = WrapCoord(k / m_SizeN, m_CenterJ);
                const CellSample& old = m_Data[idx];
                if (m_History.Size() >= static_cast<std::size_t>(kHistoryCapacity))
                    m_History.Clear();
                m_History.InsertOrAssign({oldI, oldJ}, {old.Delta, old.Compaction, old.Water, m_RefillTotal});
            }
            Evict(k);
            CellSample& cell = m_Data[idx];
            cell.BaseHeight = EvalBaseHeight(i, j);
            if (retain)
            {
                const HistoryKey key{i, j};
                if (const HistoryEntry* saved = m_History.Find(key))
                {
                    const float amount = std::max(0.0f, m_RefillTotal - saved->RefillAtSave);
                    const float d = (saved->Delta < 0.0f)
                                        ? std::min(0.0f, saved->Delta + amount)
                                        : std::max(0.0f, saved->Delta - amount * 0.44f);
                    const float pack = std::max(0.0f, saved->Compaction - amount / m_Depth);
                    const float water = std::min(std::max(0.0f, -d), saved->Water);
                    if (d != 0.0f || pack != 0.0f || water != 0.0f)
                    {
                        cell.Delta = d;
                        cell.Compaction = pack;
                        cell.Water = water;
                        Wake(k, 0u);
                    }
                    m_History.Erase(key);
                }
            }
        }
    }
}

bool GroundsDeformationField::Move(float x, float z)
{
    if (!std::isfinite(x) || !std::isfinite(z))
        return false;
    const int32_t i = static_cast<int32_t>(std::lround(x / m_Cell));
    const int32_t j = static_cast<int32_t>(std::lround(z / m_Cell));
    if (m_Initialized && i == m_CenterI && j == m_CenterJ)
        return false;

    const bool retain = m_Initialized && (std::abs(i - m_CenterI) < m_SizeN) && (std::abs(j - m_CenterJ) < m_SizeN);
    if (!retain)
        m_History.Clear();

    const int32_t x0 = i - m_Half;
    const int32_t z0 = j - m_Half;
    const int32_t x1 = i + m_Half;
    const int32_t z1 = j + m_Half;

    if (!m_Initialized || std::abs(i - m_CenterI) >= m_SizeN || std::abs(j - m_CenterJ) >= m_SizeN)
    {
        LoadRect(x0, z0, x1, z1, retain);
    }
    else
    {
        const int32_t prevX0 = m_CenterI - m_Half;
        const int32_t prevX1 = m_CenterI + m_Half;
        const int32_t prevZ0 = m_CenterJ - m_Half;
        const int32_t prevZ1 = m_CenterJ + m_Half;
        if (i > m_CenterI) LoadRect(prevX1, z0, x1, z1, retain);
        if (i < m_CenterI) LoadRect(x0, z0, prevX0, z1, retain);
        const int32_t l = std::max(x0, prevX0);
        const int32_t r = std::min(x1, prevX1);
        if (j > m_CenterJ) LoadRect(l, prevZ1, r, z1, retain);
        if (j < m_CenterJ) LoadRect(l, z0, r, prevZ0, retain);
    }

    m_CenterI = i;
    m_CenterJ = j;
    m_Initialized = true;
    UpdateStats();
    return true;
}

void GroundsDeformationField::SetWeather(float snowfall, float wind)
{
    m_Snowfall = std::max(0.0f, std::isfinite(snowfall) ? snowfall : 0.0f);
    m_Wind = std::clamp(std::isfinite(wind) ? wind : 0.0f, 0.0f, 1.0f);
}

bool GroundsDeformationField::Stamp(const StampMark& mark)
{
    const float pressure = std::isfinite(mark.Pressure) ? mark.Pressure : 0.0f;
    if (pressure <= 0.0f)
        return false;

    const float norm = std::hypot(mark.DirX, mark.DirZ);
    if (!std::isfinite(mark.X) || !std::isfinite(mark.Z) || !std::isfinite(norm) || norm <= 1e-6f)
        return false;

    const StampShapeDefaults shape = GetShapeDefaults(mark.Kind);
    const float w = ((mark.Width > 0.0f) ? mark.Width : shape.Width) * 0.5f;
    const float l = ((mark.Length > 0.0f) ? mark.Length : shape.Length) * 0.5f;
    const float fromX = mark.HasSweep ? mark.FromX : mark.X;
    const float fromZ = mark.HasSweep ? mark.FromZ : mark.Z;
    const float sx = mark.X - fromX;
    const float sz = mark.Z - fromZ;
    const float span2 = sx * sx + sz * sz;
    const float fx = mark.DirX / norm;
    const float fz = mark.DirZ / norm;
    const bool isFoot = (mark.Kind == StampKind::Foot);
    const bool isWheel = (mark.Kind == StampKind::Tyre);
    const bool isSole = isFoot && !mark.Drag;
    const bool isSnow = (m_Material == ReactiveMaterial::Snow);
    const bool isSand = (m_Material == ReactiveMaterial::Sand);

    std::array<RoundedBoxPart, 3> parts{};
    int partCount = 1;
    if (isSole)
    {
        partCount = 3;
        parts[0] = {0.0f, -l * 0.62f, w * 0.81f, l * 0.38f, std::min(w * 0.70f, l * 0.36f)};
        parts[1] = {mark.Side * w * 0.025f, l * 0.43f, w, l * 0.57f, std::min(w * 0.88f, l * 0.50f)};
        parts[2] = {mark.Side * w * 0.23f, -l * 0.18f, w * 0.64f, l * 0.35f, std::min(w * 0.42f, l * 0.26f)};
    }
    else
    {
        parts[0] = {0.0f, 0.0f, w, l, std::min(w, l) * shape.CornerRatio};
    }

    const float wall = isSnow ? 0.052f : (isSand ? 0.031f : 0.027f);
    const float toe = 0.74f * std::min(w, l);
    const float lugStart = isWheel ? -0.40f : -0.45f;
    const float lugSpan = (isWheel ? 0.30f : 0.18f) - lugStart;
    const float edgeStart = isWheel ? 0.72f : 0.11f;
    const float edgeSpan = (isWheel ? 0.96f : 0.67f) - edgeStart;
    const float power = Saturate(pressure);
    const float rake = isWheel ? Saturate(std::max(0.0f, mark.Slip) * 3.0f) : 0.0f;
    const float load = std::min(0.98f, power * (shape.LoadFactor + 0.15f * Saturate(mark.Impact) + 0.28f * rake));
    const float lip = (isSnow ? 0.117f : (isSand ? 0.095f : 0.067f)) + 0.05f * load + 0.04f * rake;
    const float shoulder = isSnow ? (m_Depth * load * (mark.Drag ? 0.16f : 0.104f)) : 0.0f;
    const float margin = lip + shoulder + 0.03f;
    const float rx = std::abs(fz) * w + std::abs(fx) * l + margin;
    const float rz = std::abs(fx) * w + std::abs(fz) * l + margin;

    const int32_t left = std::max(m_CenterI - m_Half, static_cast<int32_t>(std::ceil((std::min(mark.X, fromX) - rx) / m_Cell)));
    const int32_t right = std::min(m_CenterI + m_Half - 1, static_cast<int32_t>(std::floor((std::max(mark.X, fromX) + rx) / m_Cell)));
    const int32_t back = std::max(m_CenterJ - m_Half, static_cast<int32_t>(std::ceil((std::min(mark.Z, fromZ) - rz) / m_Cell)));
    const int32_t front = std::min(m_CenterJ + m_Half - 1, static_cast<int32_t>(std::floor((std::max(mark.Z, fromZ) + rz) / m_Cell)));
    const float blur = std::max(wall, m_Cell * 0.78f);

    float cut = 0.0f;
    float weightSum = 0.0f;
    std::size_t rimCount = 0u;

    for (int32_t j = back; j <= front; ++j)
    {
        for (int32_t i = left; i <= right; ++i)
        {
            const float wx = static_cast<float>(i) * m_Cell;
            const float wz = static_cast<float>(j) * m_Cell;
            const float px = wx - mark.X;
            const float pz = wz - mark.Z;
            const float t = (span2 > 1e-12f) ? Saturate(-(px * sx + pz * sz) / span2) : 0.0f;
            const float ax = px + t * sx;
            const float az = pz + t * sz;
            const float u = fx * az - fz * ax;
            const float v = fx * ax + fz * az;

            float gap = std::numeric_limits<float>::infinity();
            for (int b = 0; b < partCount; ++b)
            {
                const RoundedBoxPart& part = parts[static_cast<std::size_t>(b)];
                const float a = std::abs(u - part.OffsetU) - part.HalfU + part.Radius;
                const float c = std::abs(v - part.OffsetV) - part.HalfV + part.Radius;
                const float outside = std::hypot(std::max(0.0f, a), std::max(0.0f, c));
                gap = std::min(gap, std::min(0.0f, std::max(a, c)) + outside - part.Radius);
            }
            if (gap > margin)
                continue;

            const float fleck = Grain(static_cast<int32_t>(std::floor(wx * 47.0f)),
                                      static_cast<int32_t>(std::floor(wz * 47.0f)),
                                      m_Seed + 13u);
            const float block = Noise(wx * 12.7f, wz * 12.7f, m_Seed + 31u) + 0.5f;
            const float fracture = 0.39f * (fleck - 0.5f) + 1.26f * (block - 0.5f);
            const float shelf = isSnow ? Noise(wx * 5.2f, wz * 5.2f, m_Seed + 97u) : 0.0f;
            gap += (fracture * (isSnow ? 0.049f : 0.024f) + shelf * 0.042f) *
                   Cubic(Saturate((gap + toe) / (0.008f + toe)));

            const int32_t k = Index(i, j);
            CellSample& cell = m_Data[static_cast<std::size_t>(k)];
            const float old = cell.Delta;
            const float pack = cell.Compaction;
            const float contact = 1.0f - Cubic(Saturate((gap + blur * 0.45f) /
                                                        (blur + shoulder * (1.0f + shelf * 0.96f) + blur * 0.45f)));

            if (contact > 0.002f)
            {
                float tread = 0.0f;
                if (isWheel || isSole)
                {
                    const float phase = isWheel
                                            ? (mark.Travel + fx * px + fz * pz - std::abs(u) * 0.72f + (u < 0.0f ? 0.021f : 0.0f)) * 49.5f
                                            : (v - 0.53f * std::abs(u) + (u > 0.0f ? 0.008f : 0.0f)) * 84.0f;
                    const float lug = Cubic(Saturate((std::sin(phase) - lugStart) / lugSpan));
                    const float edge = Cubic(Saturate((std::abs(u) / w - edgeStart) / edgeSpan));
                    tread = isWheel ? (0.25f + 0.75f * lug) * (1.0f - 0.78f * edge) : (0.86f * lug + 0.14f * edge);
                }
                const float target = load * (0.984f + 0.016f * fleck + (isWheel ? 0.095f : 0.024f) * (block - 0.5f)) * contact;
                const float groove = (isWheel ? 0.022f : (isSole ? 0.011f : 0.0f)) * (tread - 0.5f) * contact * power;
                const float deepen = pack * (isWheel ? 0.11f : 0.08f) + rake * 0.12f;
                const float next = std::min(old, -std::min(m_Depth, m_Depth * target * (1.0f + deepen) + groove));
                if (next < old)
                {
                    cut += (old - next);
                    cell.Delta = next;
                    const float pattern = ((isSole || isWheel) && !isSnow)
                                              ? 1.0f - ((m_Material == ReactiveMaterial::WetSand) ? 0.37f : 0.16f) * (1.0f - tread)
                                              : 1.0f;
                    cell.Compaction = std::max(pack, std::min(1.0f, target * pattern + 0.24f * pack * contact));
                    cell.Water *= (1.0f - contact * 0.85f);
                    Wake(k, m_Soil.Ticks);
                }
            }

            if (gap > shoulder + blur * 0.65f && gap < shoulder + lip && old >= 0.0f && pack < 0.05f)
            {
                const float d = (gap - shoulder) / lip;
                const float bank = 1.0f - Cubic(std::min(1.0f, std::abs(d - 0.42f) / 0.57f));
                const float crumb = isSnow ? std::max(0.075f, 0.62f + fracture * 1.18f + shelf * 0.62f)
                                           : (0.85f + fracture * 0.68f);
                const float weight = bank * crumb * (1.0f - 0.32f * v / (l + lip));
                if (weight > 0.0f && rimCount < m_RimIndices.size())
                {
                    m_RimIndices[rimCount] = k;
                    m_RimWeights[rimCount] = weight;
                    ++rimCount;
                    weightSum += weight;
                }
            }
        }
    }

    if (cut < 1e-10f)
        return false;

    const float scale = (weightSum > 0.0f) ? (cut * m_Soil.Rim / weightSum) : 0.0f;
    const float limit = m_Depth * (isSnow ? 0.174f : 0.37f);
    for (std::size_t h = 0u; h < rimCount; ++h)
    {
        const int32_t k = m_RimIndices[h];
        CellSample& cell = m_Data[static_cast<std::size_t>(k)];
        if (cell.Delta < 0.0f)
            continue;
        cell.Delta = std::min(limit, cell.Delta + m_RimWeights[h] * scale * Saturate(1.0f - cell.Delta / limit));
        Wake(k, m_Soil.Ticks);
    }

    ++m_Stats.Stamps;
    UpdateStats();
    return true;
}

void GroundsDeformationField::Spill(int32_t k, uint8_t ticks)
{
    const int32_t row = k / m_SizeN;
    const int32_t col = k - row * m_SizeN;
    const int32_t i = PositiveMod(col - m_CenterI + m_Half, m_SizeN);
    const int32_t j = PositiveMod(row - m_CenterJ + m_Half, m_SizeN);
    if (i <= 0 || j <= 0 || i >= m_SizeN - 1 || j >= m_SizeN - 1)
        return;

    const std::size_t idx = static_cast<std::size_t>(k);
    const CellSample& self = m_Data[idx];
    const float h = self.BaseHeight + self.Delta;
    const bool isSnow = (m_Material == ReactiveMaterial::Snow);

    if (isSnow && i >= m_Span && j >= m_Span && i < m_SizeN - m_Span && j < m_SizeN - m_Span)
    {
        const float alongX = std::max(m_Data[static_cast<std::size_t>(Index(col - m_Span, row))].Delta,
                                      m_Data[static_cast<std::size_t>(Index(col + m_Span, row))].Delta);
        const float alongZ = std::max(m_Data[static_cast<std::size_t>(Index(col, row - m_Span))].Delta,
                                      m_Data[static_cast<std::size_t>(Index(col, row + m_Span))].Delta);
        const float rib = self.Delta - std::min(alongX, alongZ) - 0.053f;
        if (rib > 0.0f)
            m_Flux[idx] -= std::min(m_Cell * 0.54f, rib * 0.19f);
    }

    const int32_t count = m_SizeN * m_SizeN;
    const std::array<int32_t, 4> neighbors = {
        col ? (k - 1) : (k + m_SizeN - 1),
        (col == m_SizeN - 1) ? (k - m_SizeN + 1) : (k + 1),
        row ? (k - m_SizeN) : (k + count - m_SizeN),
        (row == m_SizeN - 1) ? (k - count + m_SizeN) : (k + m_SizeN)
    };

    int32_t best = -1;
    float excess = 0.0f;
    const float slope = (self.Delta > 0.0f) ? std::min(m_Soil.Repose, isSnow ? 1.09f : 0.86f) : m_Soil.Repose;
    for (int32_t to : neighbors)
    {
        const CellSample& nb = m_Data[static_cast<std::size_t>(to)];
        const float drop = h - nb.BaseHeight - nb.Delta - slope * m_Cell;
        if (drop > excess)
        {
            best = to;
            excess = drop;
        }
    }
    if (best < 0 || excess < 0.00015f)
        return;

    const float amount = std::min({excess * (self.Delta > 0.0f ? 0.17f : m_Soil.Flow),
                                   std::max(0.0f, m_Depth + self.Delta),
                                   m_Cell * 0.26f});
    m_Flux[idx] -= amount;
    m_Flux[static_cast<std::size_t>(best)] += amount;
    Wake(best, ticks);
}

void GroundsDeformationField::Tick()
{
    ++m_Stats.Ticks;
    const bool isSnow = (m_Material == ReactiveMaterial::Snow);
    const bool isMud = (m_Material == ReactiveMaterial::Mud);
    const float windScale = isSnow ? 0.003f : ((m_Material == ReactiveMaterial::Sand) ? 0.0014f : 0.00008f);
    const float fill = kFixedStep * ((isSnow ? m_Snowfall : 0.0f) + m_Wind * windScale);
    if (fill > 0.0f)
        m_RefillTotal += fill;

    if (m_Used == 0 || (!m_Settling && fill <= 0.0f))
        return;

    const int32_t length = m_Used;
    bool dirty = false;
    bool pending = false;

    for (int32_t a = 0; a < length; ++a)
    {
        const int32_t k = m_Active[static_cast<std::size_t>(a)];
        if (m_Moving[static_cast<std::size_t>(k)] > 0u)
        {
            const uint8_t nextTicks = --m_Moving[static_cast<std::size_t>(k)];
            Spill(k, nextTicks);
        }
    }

    for (int32_t a = m_Used - 1; a >= 0; --a)
    {
        const int32_t k = m_Active[static_cast<std::size_t>(a)];
        const std::size_t idx = static_cast<std::size_t>(k);
        CellSample& cell = m_Data[idx];
        float h = cell.Delta;
        float pack = cell.Compaction;
        float water = cell.Water;

        if (m_Flux[idx] != 0.0f)
        {
            h = std::max(-m_Depth, h + m_Flux[idx]);
            m_Flux[idx] = 0.0f;
            if (isSnow)
                pack = std::max(pack, -h / m_Depth);
        }
        if (m_Moving[idx] > 0u)
            pending = true;
        if (fill > 0.0f)
        {
            h = (h < 0.0f) ? std::min(0.0f, h + fill) : std::max(0.0f, h - fill * 0.44f);
            pack = std::max(0.0f, pack - fill / m_Depth);
        }
        if (isMud)
        {
            const float level = std::max(0.0f, std::min(0.036f, -h - m_Depth * 0.29f));
            water = std::min(std::max(0.0f, -h), water + (level - water) * 0.021f);
            if (std::abs(level - water) < 0.00001f)
                water = level;
            else
                pending = true;
        }

        if (h != cell.Delta || pack != cell.Compaction || water != cell.Water)
        {
            cell.Delta = h;
            cell.Compaction = pack;
            cell.Water = water;
            dirty = true;
        }
        if (m_Moving[idx] == 0u && h == 0.0f && pack == 0.0f && water == 0.0f)
            Evict(k);
    }

    m_Settling = pending;
    if (dirty || static_cast<uint32_t>(m_Used) != m_Stats.ActiveCells)
        UpdateStats();
}

int32_t GroundsDeformationField::Step(float seconds)
{
    const float clamped = std::clamp(std::isfinite(seconds) ? seconds : 0.0f, 0.0f, 60.0f);
    m_Debt += clamped * 60.0f;
    const int32_t steps = static_cast<int32_t>(std::floor(m_Debt + 1e-6f));
    m_Debt -= static_cast<float>(steps);
    for (int32_t i = 0; i < steps; ++i)
        Tick();
    m_ElapsedSteps += static_cast<uint64_t>(steps);
    return steps;
}

void GroundsDeformationField::Clear()
{
    while (m_Used > 0)
        Evict(m_Active[static_cast<std::size_t>(m_Used - 1)]);
    m_History.Clear();
    m_Settling = false;
    m_Debt = 0.0f;
    m_RefillTotal = 0.0f;
    m_ElapsedSteps = 0u;
    m_Stats.Ticks = 0u;
    m_Stats.Stamps = 0u;
    UpdateStats();
}

GroundSample GroundsDeformationField::SurfaceAt(float x, float z) const
{
    GroundSample out{};
    const char* name = GetReactiveMaterialName(m_Material);
    out.SurfaceName = name;
    out.Material = name;
    out.Kind = (m_Material == ReactiveMaterial::WetSand) ? "sand" : name;
    out.Hard = false;

    if (!std::isfinite(x) || !std::isfinite(z))
        return out;

    const float fx = x / m_Cell;
    const float fz = z / m_Cell;
    const bool inside = (std::abs(fx - static_cast<float>(m_CenterI)) < static_cast<float>(m_Half - 1)) &&
                        (std::abs(fz - static_cast<float>(m_CenterJ)) < static_cast<float>(m_Half - 1));
    if (!inside)
    {
        const float h = EvalBaseHeight(static_cast<int32_t>(std::lround(fx)),
                                       static_cast<int32_t>(std::lround(fz)));
        out.Height = h;
        out.Undisturbed = h;
        out.Wet = m_Soil.Wet;
        out.Grip = m_Soil.Grip;
        out.Resistance = m_Soil.Drag;
        out.Cover = (m_Material == ReactiveMaterial::Snow) ? 1.0f : 0.0f;
        return out;
    }

    int32_t i = static_cast<int32_t>(std::floor(fx));
    int32_t j = static_cast<int32_t>(std::floor(fz));
    float u = fx - static_cast<float>(i);
    float v = fz - static_cast<float>(j);
    int32_t sign = 1;
    if (u + v > 1.0f)
    {
        ++i;
        ++j;
        u = 1.0f - u;
        v = 1.0f - v;
        sign = -1;
    }
    const float w = 1.0f - u - v;

    const CellSample& sa = m_Data[static_cast<std::size_t>(Index(i, j))];
    const CellSample& sb = m_Data[static_cast<std::size_t>(Index(i + sign, j))];
    const CellSample& sc = m_Data[static_cast<std::size_t>(Index(i, j + sign))];

    const float a = sa.BaseHeight + sa.Delta;
    const float b = sb.BaseHeight + sb.Delta;
    const float c = sc.BaseHeight + sc.Delta;
    const float y = w * a + u * b + v * c;
    const float offset = w * sa.Delta + u * sb.Delta + v * sc.Delta;
    const float pressure = w * sa.Compaction + u * sb.Compaction + v * sc.Compaction;
    const float water = w * sa.Water + u * sb.Water + v * sc.Water;

    const float nx = static_cast<float>(sign) * (a - b) / m_Cell;
    const float nz = static_cast<float>(sign) * (a - c) / m_Cell;
    const float slope = std::hypot(nx, nz);
    const float inv = 1.0f / std::sqrt(1.0f + slope * slope);

    out.Height = y;
    out.Undisturbed = y - offset;
    out.SinkDepth = std::max(0.0f, -offset);
    out.Compaction = pressure;
    out.WaterDepth = water;
    out.Normal = {nx * inv, inv, nz * inv};
    out.Cover = (m_Material == ReactiveMaterial::Snow)
                    ? Saturate(1.0f + std::min(offset, 0.0f) / m_Depth * 0.7f)
                    : 0.0f;
    out.Wet = Saturate(m_Soil.Wet + water * 6.0f);
    out.Resistance = Saturate(m_Soil.Drag * (1.0f - 0.67f * pressure) + 2.0f * water);
    out.Grip = Saturate(m_Soil.Grip + ((m_Material == ReactiveMaterial::Snow) ? -0.23f : 0.15f) * pressure - 5.0f * water);
    out.Slide = Smooth(out.Grip * 0.56f, std::max(0.55f, out.Grip * 1.36f), slope);
    return out;
}

float GroundsDeformationField::At(float x, float z) const
{
    return SurfaceAt(x, z).Height;
}

void GroundsDeformationField::UpdateStats()
{
    m_Stats.ActiveCells = static_cast<uint32_t>(m_Used);
    ++m_Stats.Revision;
    m_Stats.MemoryBytes = m_Data.size() * sizeof(CellSample) +
                          m_Active.size() * sizeof(int32_t) +
                          m_Slot.size() * sizeof(int32_t) +
                          m_Moving.size() * sizeof(uint8_t) +
                          m_Flux.size() * sizeof(float) +
                          m_RimIndices.size() * sizeof(int32_t) +
                          m_RimWeights.size() * sizeof(float) +
                          m_History.Size() * sizeof(HistoryEntry);
}

} // namespace GameEngine::GroundsJs
