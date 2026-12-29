#include "WeedsField.h"

// Adapted from WeedsJS (https://github.com/maxliebscher/WeedsJS, MIT License,
// commit 67726edff2b001a8e9339b94774af5aaf0f39a2b).

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::WeedsJs
{
namespace
{

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPi = 3.14159265358979323846f;

float Sat(float x) noexcept
{
    return std::clamp(x, 0.0f, 1.0f);
}

float SmoothRamp(float a, float b, float x) noexcept
{
    if (std::fabs(b - a) < 1e-6f)
        return (x >= b) ? 1.0f : 0.0f;
    const float u = Sat((x - a) / (b - a));
    return u * u * (3.0f - 2.0f * u);
}

float Lerp(float a, float b, float t) noexcept
{
    return a + (b - a) * t;
}

// Clump spine attraction matching upstream attract() in src/grass.js.
float ApplyClumpAttraction(float& px,
                           float& pz,
                           float& layX,
                           float& layZ,
                           float spacing,
                           float strength,
                           uint32_t seed,
                           float extent) noexcept
{
    if (strength <= 0.001f || spacing <= 0.001f)
    {
        layX = 0.0f;
        layZ = 0.0f;
        return 0.0f;
    }

    const float u = px / spacing;
    const float v = pz / spacing;
    const int32_t ix = static_cast<int32_t>(std::floor(u));
    const int32_t iz = static_cast<int32_t>(std::floor(v));

    float dx = 0.0f;
    float dz = 0.0f;
    float core = 0.0f;
    float sum = 0.0f;
    float overlap = 0.0f;
    float lx = 0.0f;
    float lz = 0.0f;

    for (int32_t cx = ix - 1; cx <= ix + 1; ++cx)
    {
        for (int32_t cz = iz - 1; cz <= iz + 1; ++cz)
        {
            const uint32_t h = CellSeed(seed, cx, cz);
            const float a = static_cast<float>(cx) - u + (static_cast<float>(h & 0xFFFFu) + 0.5f) / 65536.0f;
            const float b = static_cast<float>(cz) - v + (static_cast<float>(h >> 16) + 0.5f) / 65536.0f;
            const float r2 = a * a + b * b;
            if (r2 >= 1.0f)
                continue;

            const uint32_t form = h * 0x68BC21EBu;
            const float radius = 0.64f + static_cast<float>((form >> 18) & 0xFFu) * (0.36f / 255.0f);
            if (r2 >= radius * radius)
                continue;

            const float axisAngle = static_cast<float>(form >> 26) * (kPi / 32.0f);
            const float ax = std::cos(axisAngle);
            const float az = std::sin(axisAngle);
            const float inv = 1.0f / radius;
            const float normal = (a * ax + b * az) * inv;
            const float along = (b * ax - a * az) * inv;
            const float elongation = static_cast<float>((form >> 10) & 0xFFu) / 255.0f;
            const float bow = (static_cast<float>((form >> 2) & 0xFFu) - 127.5f) * (0.92f / 127.5f);
            const float falloff = 1.0f - r2 * inv * inv;
            const float side = normal + bow * along * along * falloff;
            const float across = side * (1.14f + elongation * 1.35f);
            const float w = 1.0f - along * along - across * across;
            if (w <= 0.0f)
                continue;

            const float slide = 0.87f - 0.63f * elongation;
            const float pull = w * w * (0.85f + static_cast<float>(form & 3u) * 0.05f) * (1.56f - 0.56f * w);
            const float cross = (side - normal * slide) * radius;
            dx += (a * slide + ax * cross) * pull;
            dz += (b * slide + az * cross) * pull;

            const float slope = 2.0f * bow * along * (along * along - falloff);
            lx += (ax * slope - az) * pull;
            lz += (az * slope + ax) * pull;
            overlap += sum * pull;
            sum += pull;
            core += (1.0f - core) * pull;
        }
    }

    const float k = strength / (1.0f + overlap);
    const float ex = std::max(0.0f, 1.0f - (extent - std::fabs(px)) / spacing);
    const float ez = std::max(0.0f, 1.0f - (extent - std::fabs(pz)) / spacing);
    px += dx * k * spacing * (1.0f - ex * ex);
    pz += dz * k * spacing * (1.0f - ez * ez);
    layX = k * lx;
    layZ = k * lz;
    return core;
}

} // namespace

uint32_t CellSeed(uint32_t seed, int32_t x, int32_t z) noexcept
{
    uint32_t h = (seed ^ static_cast<uint32_t>(x)) * 0x9E3779B1u;
    h = (h ^ (h >> 16) ^ static_cast<uint32_t>(z)) * 0x85EBCA6Bu;
    h = (h ^ (h >> 13)) * 0xC2B2AE35u;
    return h ^ (h >> 16);
}

float CultivationNoise(float x, float z, uint32_t seed) noexcept
{
    const int32_t i = static_cast<int32_t>(std::floor(x));
    const int32_t j = static_cast<int32_t>(std::floor(z));
    const float u = SmoothRamp(0.0f, 1.0f, x - static_cast<float>(i));
    const float v = SmoothRamp(0.0f, 1.0f, z - static_cast<float>(j));

    const float a = static_cast<float>(static_cast<int32_t>(CellSeed(seed, i, j)));
    const float b = static_cast<float>(static_cast<int32_t>(CellSeed(seed, i + 1, j)));
    const float c = static_cast<float>(static_cast<int32_t>(CellSeed(seed, i, j + 1)));
    const float d = static_cast<float>(static_cast<int32_t>(CellSeed(seed, i + 1, j + 1)));
    return ((a + (b - a) * u) * (1.0f - v) + (c + (d - c) * u) * v) / 2147483648.0f;
}

float SurfaceNoise3D(uint32_t seed, float x, float y, float z) noexcept
{
    const int32_t u = static_cast<int32_t>(std::floor(x));
    const int32_t v = static_cast<int32_t>(std::floor(y));
    const int32_t w = static_cast<int32_t>(std::floor(z));
    const float px = SmoothRamp(0.0f, 1.0f, x - static_cast<float>(u));
    const float py = SmoothRamp(0.0f, 1.0f, y - static_cast<float>(v));
    const float pz = SmoothRamp(0.0f, 1.0f, z - static_cast<float>(w));

    auto slice = [&](int32_t k) -> float {
        const uint32_t s = seed ^ (static_cast<uint32_t>(k) * 0x923A1D2Bu);
        const float n00 = static_cast<float>(static_cast<int32_t>(CellSeed(s, u, v)));
        const float n10 = static_cast<float>(static_cast<int32_t>(CellSeed(s, u + 1, v)));
        const float n01 = static_cast<float>(static_cast<int32_t>(CellSeed(s, u, v + 1)));
        const float n11 = static_cast<float>(static_cast<int32_t>(CellSeed(s, u + 1, v + 1)));
        return Lerp(Lerp(n00, n10, px), Lerp(n01, n11, px), py);
    };

    return Sat(0.5f + Lerp(slice(w), slice(w + 1), pz) / 4294967296.0f);
}

FieldPatternSample SampleFieldPattern(float x,
                                      float z,
                                      uint32_t seed,
                                      float extent,
                                      const CultivationParams& params) noexcept
{
    const float soil = CultivationNoise(x * 0.28f + 0.219f, z * 0.31f - 0.36f, seed ^ 0xAA27u);
    const float rough = CultivationNoise(x * 1.073f + 0.45f, z * 1.16f + 0.183f, seed ^ 0x73FAu);
    const float patch = soil * 0.76f + rough * 0.24f;
    const float weakness = SmoothRamp(0.105f, 0.58f, -patch);
    const float edge = extent - std::max(std::fabs(x), std::fabs(z));
    const float turn = (params.Headland > 0.0f)
        ? (1.0f - SmoothRamp(params.Headland - 0.37f, params.Headland + 0.14f, edge))
        : 0.0f;
    const float track = (params.Tramlines > 0.0f)
        ? std::fabs(x - params.Tramlines * std::round(x / params.Tramlines))
        : 0.0f;
    const float wheel = (params.Tramlines > 0.0f)
        ? (1.0f - SmoothRamp(0.149f, 0.251f, std::fabs(track - 0.86f)))
        : 0.0f;
    const float loss = params.Gaps * weakness;
    const float dx = std::cos(params.BearingRad);
    const float dz = std::sin(params.BearingRad);
    const float along = x * dx + z * dz;
    const float across = z * dx - x * dz;
    const float gust = (params.Lodging > 0.0f)
        ? CultivationNoise(along * 0.229f, across * 0.515f + 0.39f, seed ^ 0xC721u)
        : 0.0f;

    FieldPatternSample out{};
    out.Fertility = Sat(0.5f + 0.5f * patch);
    out.Headland = turn;
    out.Wheel = wheel;
    out.Density = (edge < 0.0f) ? 0.0f : (1.0f - wheel) * (1.0f - 0.89f * turn) * (1.0f - loss);
    out.Height = (1.0f - 0.39f * loss) * (1.0f - 0.58f * turn) * (1.0f - 0.58f * wheel);
    out.MaturityOffset = -0.32f * params.Ripening * patch;
    out.Lodging = params.Lodging * SmoothRamp(0.092f, 0.473f, gust + 0.27f * rough + 0.21f * soil);
    out.BearingRad = params.BearingRad + 0.38f * rough + 0.58f * soil;
    return out;
}

void WindState::Advance(float deltaSeconds, float targetX, float targetZ) noexcept
{
    if (!std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f)
        return;
    constexpr float kResponse = 4.8f;
    const float alpha = -std::expm1(-kResponse * deltaSeconds);
    const float dx = (targetX - VelX) * alpha;
    const float dz = (targetZ - VelZ) * alpha;
    OffsetX += 2.0f * (targetX * deltaSeconds - dx / kResponse);
    OffsetZ += 2.0f * (targetZ * deltaSeconds - dz / kResponse);
    VelX += dx;
    VelZ += dz;
    if (std::fabs(targetX) < 1e-6f && std::fabs(targetZ) < 1e-6f && std::hypot(VelX, VelZ) < 0.0005f)
    {
        OffsetX += 2.0f * VelX / kResponse;
        OffsetZ += 2.0f * VelZ / kResponse;
        VelX = 0.0f;
        VelZ = 0.0f;
    }
}

float WindState::SampleGust(float worldX, float worldZ, float lag, float ripple) const noexcept
{
    const float wx = worldX - OffsetX + 2.0f * VelX * lag;
    const float wz = worldZ - OffsetZ + 2.0f * VelZ * lag;
    const float eddy = std::sin(wz * 1.39f - wx * 0.28f);
    const float front = std::sin(wx * 1.29f + wz * 0.52f + eddy * 1.26f);
    const float breeze = std::sin(wz * 2.43f - wx * 1.82f + eddy * 0.84f);
    return (front * 0.315f + breeze * (0.145f * ripple)) * GustScale + 0.51f;
}

Mathematics::Vector2 WindState::DirectionNormalized() const noexcept
{
    const float len = std::hypot(VelX, VelZ);
    if (len < 1e-5f)
        return Mathematics::Vector2(0.93f, 0.36f);
    return Mathematics::Vector2(VelX / len, VelZ / len);
}

float WindState::Strength() const noexcept
{
    return std::hypot(VelX, VelZ);
}

MarginSample SampleMarginHabitat(float x,
                                 float z,
                                 uint32_t seed,
                                 float width,
                                 float moisture,
                                 float disturbance) noexcept
{
    const float p = static_cast<float>(seed) * 0.127f;
    const float g = 0.5f
        + 0.27f * std::sin(1.47f * z + 0.93f * x + p + 0.86f * std::sin(2.23f * x - 0.73f * z))
        + 0.15f * std::sin(3.21f * x + 1.79f * z - p)
        + 0.08f * std::sin(6.11f * z - 4.29f * x);
    const float damp = Sat(moisture + 0.19f * std::sin(0.82f * x - 0.51f * z + p) + 0.12f * (g - 0.5f));
    const float open = Sat(disturbance + 0.47f * (g - 0.5f) + 0.10f * std::sin(z * 1.72f - x * 1.2f));
    const float d = x + width * 0.5f;
    const float sunlit = SmoothRamp(0.04f, 0.44f, d) * (1.0f - SmoothRamp(width - 0.09f, width + 0.60f, d));
    const float annuals = sunlit * (0.34f + 0.66f * open) * (1.0f - SmoothRamp(0.66f, 0.96f, damp));
    const float ribbon = 0.5f + 0.5f * std::sin(2.62f * z + 0.62f * x + 1.7f * std::cos(x * 3.13f - z * 0.7f + p));

    MarginSample out{};
    out.Distance = d;
    out.Moisture = damp;
    out.Disturbance = open;
    out.Poppy = annuals * (0.035f + 0.98f * SmoothRamp(0.36f, 0.79f, g)) * SmoothRamp(0.16f, 0.76f, open);
    out.Cornflower = annuals * (0.065f + 0.63f * (1.0f - g) * (1.0f - g)) * (0.55f + 0.45f * SmoothRamp(0.12f, 0.86f, d / std::max(0.1f, width)));
    out.Chamomile = annuals * (0.048f + 0.34f * ribbon * ribbon) * (1.0f - 0.67f * SmoothRamp(0.25f, 0.87f, d / std::max(0.1f, width)));
    return out;
}

std::vector<PlantPlacement> GenerateFieldPlacements(const FieldPlacementParams& params)
{
    std::vector<PlantPlacement> out;
    const int32_t maxCount = std::clamp(params.MaxInstances, 1, 2048);
    const float extent = std::clamp(params.Extent, 0.5f, 40.0f);
    const float jitter = std::clamp(params.Jitter, 0.0f, 1.0f);
    out.reserve(static_cast<std::size_t>(std::min(maxCount, 256)));

    if (params.Mode == FieldMode::Vineyard)
    {
        const VineyardLayoutResult layout = ComputeVineyardLayout(
            params.Training, params.RowSpacing, params.Spacing, 1.0f);
        const int32_t halfRows = std::max(0, static_cast<int32_t>(std::floor(extent / layout.RowSpacing)));
        const int32_t halfStocks = std::max(1, static_cast<int32_t>(std::floor(extent / layout.Spacing)));

        for (int32_t r = -halfRows; r <= halfRows && static_cast<int32_t>(out.size()) < maxCount; ++r)
        {
            const float x = static_cast<float>(r) * layout.RowSpacing;
            for (int32_t s = -halfStocks; s <= halfStocks && static_cast<int32_t>(out.size()) < maxCount; ++s)
            {
                const float z = static_cast<float>(s) * layout.Spacing;
                if (std::fabs(z) > extent)
                    continue;
                const uint32_t h = CellSeed(params.Seed, r, s);
                const float u1 = static_cast<float>(h & 0xFFFFu) / 65536.0f;
                const float u2 = static_cast<float>(h >> 16) / 65536.0f;

                if ((s + halfStocks) % layout.VinesPerBay == 0 && static_cast<int32_t>(out.size()) < maxCount)
                {
                    PlantPlacement post{};
                    post.Position = Mathematics::Vector3(x, 0.0f, z - layout.Spacing * 0.5f);
                    post.HeightScale = layout.PostHeight;
                    post.WidthScale = 1.0f;
                    post.AgeBias = 0.5f;
                    post.Kind = PlacementKind::VinePost;
                    out.push_back(post);
                }

                if (static_cast<int32_t>(out.size()) >= maxCount)
                    break;
                PlantPlacement stock{};
                stock.Position = Mathematics::Vector3(x, 0.0f, z);
                stock.YawRad = (u1 > 0.5f) ? kPi : 0.0f;
                stock.HeightScale = 0.90f + 0.22f * u2;
                stock.WidthScale = 0.92f + 0.18f * u1;
                stock.AgeBias = u2;
                stock.Kind = PlacementKind::VineStock;
                out.push_back(stock);
            }
        }
        return out;
    }

    const CultivationParams cult = GetCultivationParams(params.Cultivation);

    // Determine effective row and plant pitch based on mode and instance budget so the
    // patch always covers the requested extent cleanly without exhausting the cap in one corner.
    float rowSpacing = params.RowSpacing;
    float plantSpacing = params.Spacing;
    if (params.Mode == FieldMode::Grass)
    {
        const PlantProfile& prof = GetGrassProfile(params.Grass);
        if (rowSpacing <= 0.0f) rowSpacing = prof.RowSpacing;
        if (plantSpacing <= 0.0f) plantSpacing = prof.Spacing;
    }
    else if (params.Mode == FieldMode::RowCrop)
    {
        const PlantProfile& prof = GetPlantProfileByIndex(params.SpeciesIndex);
        if (rowSpacing <= 0.0f) rowSpacing = prof.RowSpacing;
        if (plantSpacing <= 0.0f) plantSpacing = prof.Spacing;
    }
    else if (params.Mode == FieldMode::TallGrass)
    {
        const PlantProfile* prof = FindPlantProfile(params.SpeciesIndex % 2 == 0 ? "hay" : "reeds");
        if (rowSpacing <= 0.0f) rowSpacing = prof ? prof->RowSpacing : 0.22f;
        if (plantSpacing <= 0.0f) plantSpacing = prof ? prof->Spacing : 0.22f;
    }
    else if (params.Mode == FieldMode::Wildflowers)
    {
        if (rowSpacing <= 0.0f) rowSpacing = 0.34f;
        if (plantSpacing <= 0.0f) plantSpacing = 0.34f;
    }
    else // SurfaceCover
    {
        if (rowSpacing <= 0.0f) rowSpacing = 0.35f;
        if (plantSpacing <= 0.0f) plantSpacing = 0.35f;
    }

    rowSpacing = std::max(0.05f, rowSpacing);
    plantSpacing = std::max(0.05f, plantSpacing);

    const float area = (2.0f * extent) * (2.0f * extent);
    const float cellsNeeded = area / (rowSpacing * plantSpacing);
    if (cellsNeeded > static_cast<float>(maxCount))
    {
        const float scale = std::sqrt(cellsNeeded / static_cast<float>(maxCount));
        rowSpacing *= scale;
        plantSpacing *= scale;
    }

    const int32_t halfRows = std::max(1, static_cast<int32_t>(std::floor(extent / rowSpacing)));
    const int32_t halfSteps = std::max(1, static_cast<int32_t>(std::floor(extent / plantSpacing)));

    for (int32_t r = -halfRows; r <= halfRows && static_cast<int32_t>(out.size()) < maxCount; ++r)
    {
        for (int32_t s = -halfSteps; s <= halfSteps && static_cast<int32_t>(out.size()) < maxCount; ++s)
        {
            const uint32_t h1 = CellSeed(params.Seed, r, s);
            const uint32_t h2 = CellSeed(params.Seed ^ 0x51A7u, r, s);
            const float u1 = (static_cast<float>(h1 & 0xFFFFu) + 0.5f) / 65536.0f;
            const float u2 = (static_cast<float>(h1 >> 16) + 0.5f) / 65536.0f;
            const float u3 = (static_cast<float>(h2 & 0xFFFFu) + 0.5f) / 65536.0f;
            const float u4 = (static_cast<float>(h2 >> 16) + 0.5f) / 65536.0f;

            float x = static_cast<float>(r) * rowSpacing + (u1 - 0.5f) * rowSpacing * jitter * 1.4f;
            float z = static_cast<float>(s) * plantSpacing + (u2 - 0.5f) * plantSpacing * jitter * 1.4f;
            if (params.Mode == FieldMode::RowCrop && cult.Broadcast)
            {
                x += (u3 - 0.5f) * rowSpacing * 0.75f;
                z += (u4 - 0.5f) * plantSpacing * 0.75f;
            }
            if (std::fabs(x) > extent || std::fabs(z) > extent)
                continue;

            PlantPlacement p{};
            p.YawRad = u4 * kTwoPi;
            p.AgeBias = u3;
            p.WidthScale = 0.80f + 0.40f * u2;
            p.HeightScale = 0.78f + 0.44f * u3;

            if (params.Mode == FieldMode::Grass)
            {
                const float clumpSpacing = std::max(0.45f, rowSpacing * 2.2f);
                p.ClumpCore = ApplyClumpAttraction(
                    x, z, p.LayX, p.LayZ, clumpSpacing, std::clamp(params.Clumping, 0.0f, 1.0f),
                    params.Seed ^ 0x1337u, extent);
                p.Kind = PlacementKind::GrassClump;
                p.HeightScale *= 0.90f + 0.25f * p.ClumpCore;
            }
            else if (params.Mode == FieldMode::RowCrop)
            {
                const FieldPatternSample pat = SampleFieldPattern(x, z, params.Seed, extent, cult);
                if (params.Cultivation != CultivationStyle::Rows && u4 > pat.Density)
                    continue;
                p.HeightScale *= pat.Height;
                p.AgeBias = Sat(p.AgeBias + pat.MaturityOffset);
                p.Lodging = pat.Lodging;
                p.LodgingBearingRad = pat.BearingRad;
                p.Kind = PlacementKind::CropPlant;
            }
            else if (params.Mode == FieldMode::Wildflowers)
            {
                const MarginSample m = SampleMarginHabitat(x, z, params.Seed, extent * 1.4f);
                const float total = m.Poppy + m.Cornflower + m.Chamomile;
                const float thresh = Sat(total * std::max(0.1f, params.FlowerDensity));
                if (u4 > thresh + 0.15f)
                    continue;
                const float pick = u1 * std::max(0.001f, total);
                if (pick < m.Poppy)
                    p.Kind = PlacementKind::Poppy;
                else if (pick < m.Poppy + m.Cornflower)
                    p.Kind = PlacementKind::Cornflower;
                else
                    p.Kind = PlacementKind::Chamomile;
                p.HeightScale *= 0.84f + 0.29f * m.Moisture;
            }
            else if (params.Mode == FieldMode::TallGrass)
            {
                p.Kind = PlacementKind::TallGrassClump;
            }
            else // SurfaceCover
            {
                const float group = SurfaceNoise3D(params.Seed ^ 131u, x * 2.4f, 0.0f, z * 2.4f);
                const float dome = SurfaceNoise3D(params.Seed ^ 715u, x * 9.3f, 0.0f, z * 9.3f);
                if (group < 0.28f)
                    continue;
                p.HeightScale = 0.45f + 0.95f * dome;
                p.WidthScale = 0.65f + 0.85f * group;
                p.Kind = PlacementKind::SurfaceTuft;
            }

            p.Position = Mathematics::Vector3(x, 0.0f, z);
            out.push_back(p);
        }
    }

    return out;
}

} // namespace GameEngine::WeedsJs
