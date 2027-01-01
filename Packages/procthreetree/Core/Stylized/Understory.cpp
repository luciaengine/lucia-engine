#include "PlantBuilder.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Mathematics::Vector3;

constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
constexpr float kGoldenAngle = 2.39996323f;
constexpr uint32_t kSnow = 0xfffaff;
constexpr Vector3 kUp{0, 1, 0};

Vector3 Radial(float azimuth, float reach, float rise)
{
    return {std::cos(azimuth) * reach, rise, std::sin(azimuth) * reach};
}

void Curl(PlantBuilder& b, Vector3 start, float length, float radius, float side, uint32_t color)
{
    const Vector3 base = start + Vector3{side * radius, length, 0};
    std::vector<Vector3> stem{start, start + Vector3{-0.17f * side * radius, length * 0.6f, -0.02f}};
    for (int i = 0; i < 29; ++i)
    {
        const float angle = 3.14f - i * 0.39f;
        const float size = radius * (1.0f - i * 0.031f);
        stem.push_back(base + Vector3{side * size * std::cos(angle), size * std::sin(angle), i * radius * 0.006f});
    }
    b.Stem(stem, radius * 0.27f, radius * 0.1f, color, Paint::Stem, 6, 0.67f);
}

Vector3 Log(PlantBuilder& b, uint32_t wood, bool driftwood)
{
    const Vector3 foot{-0.44f, 0, -0.05f};
    const Vector3 top{0.46f, driftwood ? 0.53f : 0.61f, 0.19f};
    const Vector3 trunk = top - foot;
    b.Stem({foot, {-0.33f, 0.124f, 0.01f}, {-0.037f, 0.29f, 0.082f}, top}, 0.254f, 0.123f, wood);
    // Each raised seam starts in a flared root, then twists around the broken limb.
    for (int i = 0; i < 13; ++i)
    {
        const float angle = kTurn * i / 13;
        const Vector3 grain{-0.57f * std::cos(angle), 0.82f * std::cos(angle), std::sin(angle)};
        const Vector3 heel = foot + Radial(angle, b.Random(0.134f, 0.303f), 0);
        const Vector3 knee = foot + trunk * 0.27f + grain * 0.151f;
        const Vector3 twist = foot + trunk * 0.63f + grain * 0.158f + Radial(2 * angle, 0.04f, 0);
        const Vector3 tip = top + grain * 0.107f;
        const Vector3 splinter = trunk * b.Random(0.063f, 0.234f) + Radial(angle, 0.069f, 0);
        const uint32_t color = i % 3 ? wood : driftwood ? 0x9e7554 : 0xb37139;
        b.Stem({heel, knee, twist, tip, tip + splinter + grain * 0.051f},
               0.083f, 0.008f, color, Paint::Bark, 8);
        if (i % 3 == 0)
        {
            const Vector3 patch = heel + Vector3{0.026f, 0.029f, -0.039f};
            GroundCover(b, patch, b.Random(0.092f, 0.134f), 0x4c7021, 0x9dbc2e);
            Grass(b, patch, b.Random(0.114f, 0.22f), 0xacc437, 0x487822);
        }
    }
    for (int i = 0; i < 7; ++i)
    {
        const float t = (i + 0.41f) / 7.7f;
        const Vector3 patch = foot + trunk * t + Vector3{-0.064f, 0.146f, -0.101f};
        const bool rust = driftwood && i % 3 == 1;
        GroundCover(b, patch, b.Random(0.122f, 0.177f), rust ? 0x953719 : 0x588924, rust ? 0xff9517 : 0xb7d439);
    }
    return foot;
}

enum class Fungus
{
    Cup, Winter, Shiitake, Porcini, Bell, Termite, Ink
};

// Keep U fixed on each radial seam and measure V along the actual surface.
// Adjacent sweeps may duplicate a ring at a material boundary. A zero-length
// step there gives its two copies exactly the same texture coordinate.
void FitMushroomMeridians(Mesh& mesh, size_t first, size_t segments)
{
    const size_t stride = segments + 1;
    const size_t rows = (mesh.Vertices.size() - first) / stride;
    std::vector<float> distance(rows);
    for (size_t column = 0; column < stride; ++column)
    {
        const auto vertex = [&](size_t row) -> auto& {
            return mesh.Vertices[first + column + row * stride];
        };
        const float start = vertex(0).TexCoords[1];
        const float end = vertex(rows - 1).TexCoords[1];
        for (size_t row = 1; row < rows; ++row)
        {
            const auto& a = vertex(row - 1).Position;
            const auto& b = vertex(row).Position;
            const Vector3 delta{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            distance[row] = distance[row - 1] + delta.Length();
        }
        if (distance.back() > 0)
            for (size_t row = 1; row + 1 < rows; ++row)
                vertex(row).TexCoords[1] = std::lerp(start, end, distance[row] / distance.back());
    }
}

// Consecutive rings have a duplicate seam vertex so the painted grain can wrap.
template<class Emit>
void MushroomSurface(Mesh& mesh, int segments, int steps, bool reverse, Emit emit)
{
    for (int i = 0; i <= steps; ++i)
    {
        const float v = float(i) / steps;
        for (int j = 0; j <= segments; ++j)
            emit(float(j) / segments, v);
        if (!i)
            continue;
        const auto stride = static_cast<uint32_t>(segments + 1);
        const auto first = static_cast<uint32_t>(mesh.Vertices.size()) - 2 * stride;
        for (uint32_t a = first; a < first + stride - 1; ++a)
        {
            const auto c = a + stride;
            // A bowl or pad converges at a pole. Keep exactly one triangle per
            // segment at that end, even when the UVs split the pole into a ring.
            const auto open = [&](uint32_t j) {
                const auto& p = mesh.Vertices[j].Position;
                const auto& q = mesh.Vertices[j + 1].Position;
                return p[0] != q[0] || p[1] != q[1] || p[2] != q[2];
            };
            if (i != 1 || open(a))
                mesh.Indices.insert(mesh.Indices.end(), {a, reverse ? a+1 : c, reverse ? c : a+1});
            if (i != steps || open(c))
                mesh.Indices.insert(mesh.Indices.end(), {a+1, reverse ? c+1 : c, reverse ? c : c+1});
        }
    }
}

} // namespace

void PlantBuilder::Amanita(Vector3 foot, Vector3 brim, float width, float dome, float roll, float tilt)
{
    // Rotate the entire cap around its throat. The far lip can disappear behind
    // the stalk while the short inner gills and the hanging veil stay attached.
    roll += Random(-0.034f, 0.034f);
    tilt += Random(-0.026f, 0.026f);
    const Vector3 right{std::cos(roll), std::sin(roll), 0};
    const Vector3 depth{-std::sin(roll) * std::sin(tilt), std::cos(roll) * std::sin(tilt), std::cos(tilt)};
    const Vector3 axis = Vector3::Cross(depth, right).NormalizeOr(kUp);
    const Vector3 throat = brim - axis * (width * 0.29f);
    const float phase = Random(0, kTurn);
    const bool turned = tilt < -0.56f;
    const float cant = (turned ? 0.078f : 0.056f) + Random(-0.027f, 0.027f);
    const Vector3 stalkAxis = (throat - foot).NormalizeOr(kUp);
    const Vector3 across = Vector3::Cross(stalkAxis, {0, 0, 1}).NormalizeOr(right);
    const Vector3 back = Vector3::Cross(across, stalkAxis);
    const auto spine = [&](float t)
    {
        const float bow = std::sin(kTurn * 0.5f * t);
        return foot + (throat - foot) * t + Vector3{cant, 0, -0.04f} * (width * bow);
    };
    const int segments = 32 + int(138 * Detail);
    const int rows = 8 + int(14 * Detail);
    const float neck = width < 0.16f ? 0.381f : turned ? 0.27f : 0.234f;
    const auto radial = [&](float angle)
    {
        return right * std::cos(angle) + depth * std::sin(angle);
    };
    const auto ripple = [](float angle)
    {
        return 0.021f * std::sin(3 * angle) + 0.012f * std::sin(7 * angle) + 0.007f * std::cos(11 * angle);
    };
    auto& mesh = m_Asset.Foliage;
    Begin(Paint::Stem, 0xffd49d);
    m_Phase = phase / kTurn;
    const auto stalk = m_Color;
    MushroomSurface(mesh, segments / 2, rows, false, [&](float u, float v)
    {
        const float angle = kTurn * u + phase;
        const float bend = std::sin(v * kTurn * 0.5f);
        const float swell = 1.074f + 0.142f * bend - 0.386f * v;
        const float grain = std::sin(angle * 13 + 1.67f * bend) + 0.49f * std::sin(angle * 27 - v);
        const Vector3 center = spine(v);
        const Vector3 out = Radial(angle, 1, 0) * (1 - v * v) + radial(angle) * (v * v);
        const float light = 1.09f - 0.49f * v * v + 0.05f * grain - 0.198f * out.x;
        m_Color = {stalk.r * (light + 0.23f), stalk.g * light, stalk.b * (light - 0.17f * v), 1};
        Point(mesh, center + out * (width * neck * (swell + grain * 0.021f)), out + kUp * (0.25f * v),
              {u, v}, 0.061f * v);
    });
    Begin(Paint::Stem, 0xffdaa8);
    m_Phase = phase / kTurn;
    const auto skirt = m_Color;
    // The veil hangs from the throat and follows gravity rather than the
    // tilted cap. The lower edge must flare clear of the bowed stipe.
    const float hang = std::min(0.39f, width * (turned ? 0.491f : 0.321f) / (throat - foot).Length());
    MushroomSurface(mesh, segments, rows / 2, true, [&](float u, float v)
    {
        const float angle = kTurn * u + phase;
        const float pleat = std::cos(angle * 11 + 0.49f * v) + 0.45f * std::sin(17 * angle);
        const float spread = neck * (0.712f + v * v * (0.89f + 0.096f * pleat));
        const float drape = v * (1 + 0.076f * pleat + 0.12f * std::cos(4 * angle));
        const Vector3 out = radial(angle) * (1 - v) + (across * std::cos(angle) + back * std::sin(angle)) * v;
        const float light = 0.581f + 0.75f * v + 0.074f * pleat;
        m_Color = {skirt.r * (light + 0.224f), skirt.g * light, skirt.b * light, 1};
        const Vector3 center = spine(1 - hang * drape) + axis * (0.034f * width * (1 - v));
        Point(mesh, center + out * (spread * width),
              out + stalkAxis * (0.71f * v) + radial(angle + 1.57f) * (0.18f * pleat), {u, v}, 0.081f);
    });
    Begin(Paint::Gills, 0xf38b53);
    m_Phase = phase / kTurn;
    const auto gills = m_Color;
    const float fins = 20 + std::floor(21 * Detail);
    const float rollIn = turned ? 0.081f : 0.046f;
    MushroomSurface(mesh, segments, rows, false, [&](float u, float v)
    {
        const float a = kTurn * u + phase;
        const float r = 0.001f + 0.999f * v;
        const float turn = a + 0.137f * (1 - v) * (1 - v);
        const float fold = fins * a + 0.47f * std::sin(7 * a);
        const float flute = std::cos(fold);
        const float fin = 0.5f + 0.5f * flute;
        const float wave = ripple(turn);
        const float radius = r * (1 + wave * r - rollIn * r * r);
        const float relief = r * (1 - r);
        const float rise = -0.39f * (1 - r) * (1 - r) + (0.068f - 0.134f * fin) * relief +
                           (wave - 0.51f * rollIn) * r * r;
        // A warm reflected strip follows the stipe into the gills. Leave the
        // narrow recess at the edge dark against the red rolled margin.
        const float bounce = (1 - r) * (1 - r) + 0.16f * std::max(0.0f, -std::cos(turn));
        const float light = 0.49f + 0.32f * fin + 0.82f * bounce;
        m_Color = {gills.r * light, gills.g * light * (0.911f + 0.84f * bounce),
                   gills.b * light * (0.842f + 0.92f * bounce), 1};
        const Vector3 normal = radial(turn) * (0.84f * (1 - r)) - axis +
                               radial(turn + 1.57f) * (0.324f * std::sin(fold));
        Point(mesh, brim + (radial(turn) * radius + axis * rise) * width, normal, {u, v}, 0.061f + 0.079f * r);
    });
    Begin(Paint::Spots, 0xfff4df);
    m_Phase = phase / kTurn;
    const auto skin = m_Color;
    MushroomSurface(mesh, segments, rows, true, [&](float u, float v)
    {
        const float a = kTurn * u + phase;
        const float arc = v * kTurn * 0.25f;
        const float r = std::sin(arc);
        const float wave = ripple(a);
        const float lip = std::max(0.0f, (v - 0.874f) / 0.126f);
        const float radius = r * (1 + wave * r + 0.019f * std::sin(lip * kTurn * 0.5f) - rollIn * lip * lip);
        const float rise = dome * std::cos(arc) + width * (wave * r * r - 0.51f * rollIn * lip);
        const float light = 1.088f - 0.13f * lip + 0.19f * std::max(0.0f, -radial(a).x);
        m_Color = {skin.r * light, skin.g * light, skin.b * light, 1};
        // Advance the flakes by surface distance rather than projected radius.
        // This keeps their proportions as the cap turns under at its edge.
        const float tex = std::asin(v * (1.134f - 0.202f * v)) / 1.24f;
        const Vector3 normal = axis * std::cos(arc) + radial(a) * (r * dome / width);
        const float theta = u == 1 ? 0 : kTurn * u;
        Point(mesh, brim + radial(a) * (width * radius) + axis * rise, normal,
              {0.5f + 0.5f * tex * std::cos(theta), 0.5f + 0.5f * tex * std::sin(theta)}, 0.061f + 0.079f * r);
    });
}

// Each funnel grows out of a patch of the same ribbed pad. The outer ring of
// each patch follows a square in the shared grid. The inner ring is the stalk
// itself. This avoids planting separate spikes into the side of a cylinder.
void PlantBuilder::GrowTrumpets()
{
    struct Shoot
    {
        int X;
        int Z;
        Vector3 Brim;
        float Width;
    };
    constexpr Shoot kColony[]{
        {0, 0, {1.43f, 6.61f, 0}, 2.61f}, {1, 1, {2.71f, 4.44f, 0.76f}, 1.49f},
        {-1, -1, {-0.53f, 3.78f, -0.84f}, 1.48f}, {1, 0, {2.14f, 2.69f, -0.44f}, 0.98f},
        {-1, 0, {-1.62f, 2.06f, 0.39f}, 0.84f}, {1, -1, {1.58f, 1.18f, -0.65f}, 0.47f},
        {-1, 1, {-1.26f, 1.46f, 1.31f}, 0.66f}, {0, -1, {0.39f, 1.22f, -1.21f}, 0.48f},
        {0, 1, {}, 0}
    };
    const int count = std::min(8, 4 + int(2.49f * Density));
    const int side = 8 + 2 * int(13 * Detail);
    const int segments = 4 * side;
    const int steps = 4 + int(9 * Detail);
    const float colonyPhase = Random(0, 1);
    // The bottom of the gill swatch has no directional ribs. All nine
    // patches and the rolled underside meet on this common neutral line.
    constexpr float kPadEdge = 0.12f;
    auto& mesh = m_Asset.Foliage;
    // Sample relief in colony space, independent of the patch that owns the vertex.
    const auto padHeight = [&](float x, float z)
    {
        const float r = std::hypot(x, z);
        const float a = std::atan2(z, x);
        const float ridge = 0.5f + 0.5f * std::cos(9 * a + 0.46f * r * r + colonyPhase * kTurn);
        const float mound = 1 - std::clamp(r / 2.26f, 0.0f, 1.0f);
        return 0.069f + 0.35f * mound * mound + std::min(r, 1.0f) * (0.046f + 0.197f * ridge * ridge) * mound;
    };
    // Sample a square by integer edge number so neighbors agree bit for bit,
    // including the joins around the perimeter and at the texture wrap.
    const auto boundary = [&](int cx, int cz, int span, int j)
    {
        const int length = side * span;
        const int edge = (j + length / 2) % (4 * length);
        const int t = 2 * (edge % length) - length;
        const int x = edge < length ? length : edge < 2 * length ? -t : edge < 3 * length ? -length : t;
        const int z = edge < length ? t : edge < 2 * length ? length : edge < 3 * length ? -t : -length;
        const float u = float(2 * side * cx + x) / (3 * side);
        const float v = float(2 * side * cz + z) / (3 * side);
        const float px = u * std::sqrt(1 - 0.5f * v * v);
        const float pz = v * std::sqrt(1 - 0.5f * u * u);
        const float r2 = px * px + pz * pz;
        const float a = std::atan2(pz, px);
        const float fold = std::cos(9 * a + 1.12f * r2 + colonyPhase * kTurn) + 0.36f * std::cos(5 * a);
        const float radius = 1.54f + 0.27f * fold * r2;
        return Vector3{px * radius, padHeight(px * radius, pz * radius), pz * radius};
    };
    Tint(0xc67c68);
    const auto pad = m_Color;
    const auto padNormal = [&](Vector3 p) {
        const float dx = padHeight(p.x - 0.031f, p.z) - padHeight(p.x + 0.031f, p.z);
        const float dz = padHeight(p.x, p.z - 0.031f) - padHeight(p.x, p.z + 0.031f);
        return Vector3{dx, 0.062f, dz}.NormalizeOr(kUp);
    };
    for (int i = 0; i < 9; ++i)
    {
        const auto& shoot = kColony[i];
        const float width = i < count ? shoot.Width * Random(0.962f, 1.043f) : 0;
        const auto base = Vector3{shoot.X * 0.94f, 0.42f + 0.24f * width, shoot.Z * 0.94f};
        const auto perimeter = [&](float u) {
            return boundary(shoot.X, shoot.Z, 1, int(std::round(u * segments)));
        };
        const auto patchStart = mesh.Vertices.size();
        if (i >= count)
        {
            Begin(Paint::Gills, 0xc67c68);
            m_Phase = colonyPhase;
            MushroomSurface(mesh, segments, steps, false, [&](float u, float v) {
                auto point = perimeter(u) * (1 - v) + base * v;
                point.y = padHeight(point.x, point.z);
                Point(mesh, point, padNormal(point), {u, kPadEdge * (1 - v)}, 0);
            });
            FitMushroomMeridians(mesh, patchStart, segments);
            continue;
        }
        auto rim = shoot.Brim + Radial(kGoldenAngle * i, Random(-0.09f, 0.09f), Random(-0.12f, 0.12f));
        rim.x *= 0.69f + Shape * 0.31f;
        // Sweep from a spreading foot through the throat, around the rolled
        // lip, then back down into the bowl. Each key gives radius, progress
        // along the curved stalk, and height above the mouth in brim radii.
        constexpr Vector3 kProfile[]{
            {0.161f, 0, 0}, {0.143f, 0.13f, 0}, {0.126f, 0.32f, 0}, {0.146f, 0.51f, 0},
            {0.201f, 0.68f, 0}, {0.294f, 0.81f, 0}, {0.443f, 0.92f, 0},
            {0.657f, 1, -0.074f}, {0.823f, 1, -0.038f}, {0.948f, 1, -0.097f},
            {0.985f, 1, -0.141f}, {1, 1, -0.121f}, {0.984f, 1, -0.058f},
            {0.885f, 1, 0.019f}, {0.736f, 1, 0.049f}, {0.511f, 1, -0.022f},
            {0.281f, 1, -0.194f}, {0.126f, 1, -0.368f}, {0, 1, -0.461f}
        };
        constexpr int kLip = 11;
        constexpr int kLast = 18;
        const auto section = [&](float row)
        {
            row = std::clamp(row, 0.0f, float(kLast));
            const int j = std::min(int(row), kLast - 1);
            const float t = row - j;
            const auto first = kProfile[std::max(0, j - 1)];
            const auto a = kProfile[j];
            const auto b = kProfile[j + 1];
            const auto last = kProfile[std::min(j + 2, kLast)];
            const auto start = (b - first) * 0.5f;
            const auto end = (last - a) * 0.5f;
            return a + (start + ((b - a) * 3 - start * 2 - end +
                   ((a - b) * 2 + start + end) * t) * t) * t;
        };
        const auto axis = rim - base;
        const float phase = width > 2 ? Random(-0.49f, 0.49f) : Random(-3.12f, 3.12f);
        const float sway = (axis.x > 0 ? -1.0f : 1.0f) * Random(0.083f, 0.129f);
        const float roll = width > 2 ? 0.179f : -0.28f * axis.x / axis.y;
        const float tilt = width > 2 ? -0.046f : Random(-0.149f, -0.013f);
        const auto spine = [&](float t)
        {
            const float bend = t * t * (3 - 2 * t);
            const float curl = std::sin(kTurn * t) * width * sway;
            return base + Vector3{axis.x * bend + curl, axis.y * t, axis.z * bend - 0.39f * curl};
        };
        const auto ribs = [&](float a, float row)
        {
            return 19 * a + phase + 1.23f * std::sin(a * 3 + row * 0.32f) + 0.18f * row;
        };
        const auto surface = [&](float a, float row)
        {
            const auto ring = section(row);
            const float r = ring.x;
            const float t = ring.y;
            const float folds = 0.092f * (std::sin(5 * a + phase) + 0.41f * std::cos(8 * a - phase)
                                        + 0.154f * std::cos(13 * a + phase));
            const float flute = 0.029f * std::cos(ribs(a, row)) * (1 - r);
            const float radius = r * (1 + flute + 0.29f * r * folds);
            const float dip = roll * std::cos(a) + tilt * std::sin(a) + r * folds;
            return spine(t) + Radial(a, width * radius, width * (ring.z + r * t * t * dip));
        };
        for (int j = 0; j < 5; ++j)
            Collider(spine(kProfile[j].y), spine(kProfile[j + 1].y), width * kProfile[j + 1].x);

        Tint(0x9f6272);
        const auto foot = m_Color;
        const int subdivisions = 2 + int(7.5f * Detail);
        Begin(Paint::Gills, 0xc67c68);
        m_Phase = colonyPhase;
        MushroomSurface(mesh, segments, steps, false, [&](float u, float v)
        {
            const float a = u == 1 ? 0 : u * kTurn;
            const auto soil = perimeter(u);
            const auto stem = surface(a, 0);
            const float rise = v * v * v;
            const float pull = v * (2 - v);
            auto point = soil * (1 - pull) + stem * pull;
            point.y = std::lerp(padHeight(point.x, point.z), stem.y, rise);
            const auto along = surface(a, 0.027f) - stem;
            const auto across = surface(a + 0.009f, 0) - surface(a - 0.009f, 0);
            const auto neck = Vector3::Cross(along, across).NormalizeOr(kUp);
            const float blend = v * v * (3 - 2 * v);
            const auto normal = padNormal(point) * (1 - blend) + neck * blend;
            const float shine = 0.93f + 0.63f * (0.5f + 0.5f * std::cos(ribs(a, 0)));
            m_Color = {std::lerp(pad.r, foot.r * shine, blend), std::lerp(pad.g, foot.g * shine, blend),
                       std::lerp(pad.b, foot.b * shine, blend), 1};
            Point(mesh, point, normal, {u, std::lerp(kPadEdge, 1.0f, v)}, 0);
        });
        for (const bool inside : {false, true})
        {
            // The outside chart starts at the soil ring and continues up
            // the stalk to the rolled lip. The bowl starts a separate chart.
            const auto chart = inside ? mesh.Vertices.size() : patchStart;
            Begin(inside ? Paint::Cap : Paint::Gills, inside ? 0xff9d49 : 0xff8642);
            m_Phase = colonyPhase;
            const auto pigment = m_Color;
            const int rows = (inside ? kLast - kLip : kLip) * subdivisions;
            MushroomSurface(m_Asset.Foliage, segments, rows, inside, [&](float u, float v)
            {
                const float a = u == 1 ? 0 : u * kTurn;
                const float row = inside ? kLast - v * (kLast - kLip) : v * kLip;
                const auto ring = section(row);
                const auto point = row == kLast ? surface(0, row) : surface(a, row);
                // Both faces use the same tangent frame across the turn of the lip.
                const auto along = surface(a, row + 0.027f) - surface(a, row - 0.027f);
                const auto across = surface(a + 0.009f, row) - surface(a - 0.009f, row);
                const auto normal = Vector3::Cross(along, across).NormalizeOr(kUp);
                const float ridge = 0.5f + 0.5f * std::cos(ribs(a, row));
                const float edge = std::max(0.0f, 1 - std::abs(row - kLip) * 0.59f);
                const float throat = std::max(0.0f, 1 - std::abs(row - 4.3f) * 0.39f);
                const float transition = std::clamp((ring.y - 0.15f) * 2.45f, 0.0f, 1.0f);
                const float shine = inside ? 0.57f + v * 0.62f : 0.93f + 0.63f * ridge;
                const float gold = throat * (0.32f + 0.61f * ridge) + edge;
                m_Color = {std::lerp(foot.r, pigment.r, transition) * shine + 0.37f * gold,
                           std::lerp(foot.g, pigment.g, transition) * shine + 0.56f * gold,
                           std::lerp(foot.b, pigment.b, transition) * shine + 0.103f * gold, 1};
                Point(m_Asset.Foliage, point, normal, {u, v}, 0.14f * std::min(1.0f, ring.y));
            });
            FitMushroomMeridians(mesh, chart, segments);
        }
    }

    // Roll the scalloped outside edge into a flat underside, with no free rim.
    Begin(Paint::Gills, 0xc67c68);
    m_Phase = colonyPhase;
    const auto underside = mesh.Vertices.size();
    MushroomSurface(mesh, segments * 3, steps + 1, true, [&](float u, float v)
    {
        const auto edge = boundary(0, 0, 3, int(std::round(u * segments * 3)));
        const float t = std::min(1.0f, v * (steps + 1) / steps);
        const float turn = t * kTurn * 0.5f;
        const float reach = 1 + (0.15f + edge.y * 0.41f) * std::sin(turn);
        const auto point = v == 1 ? Vector3{} :
            Vector3{edge.x * reach, edge.y * (0.5f + 0.5f * std::cos(turn)), edge.z * reach};
        const auto normal = padNormal(edge) * std::cos(turn) + Vector3{edge.x, 0, edge.z} * std::sin(turn);
        Point(mesh, point, v == 1 ? kUp * -1 : normal, {u, kPadEdge * (1 - v)}, 0);
    });
    FitMushroomMeridians(mesh, underside, segments * 3);
}

// Both halves share the same scalloped rim. The outer ribs vanish at the lip.
void PlantBuilder::Trumpet(Vector3 base, Vector3 rim, float width, uint32_t color, uint32_t gills, float wave)
{
    constexpr int kBellMushrooms = 67;
    constexpr int kGoldenChanterelles = 5;
    constexpr int kWinterMushrooms = 40;
    if (m_Specimen == kBellMushrooms)
    {
        // An arched stalk suspends a fluted bell. Its translucent lip curls back
        // above the pale inner skirt, both with the same scallop phase.
        const float phase = Random(0, kTurn);
        const int steps = 5 + int(Detail * 14);
        const int segments = 22 + int(Detail * 76);
        auto& mesh = m_Asset.Foliage;
        for (const bool inside : {false, true})
        {
            Begin(inside ? Paint::Gills : Paint::Cap, inside ? gills : color);
            m_Phase = phase / kTurn;
            const auto pigment = m_Color;
            const auto chart = mesh.Vertices.size();
            MushroomSurface(mesh, segments, steps, !inside, [&](float u, float v)
            {
                const float a = u == 1 ? 0 : u * kTurn;
                const float fold = std::cos(a * 9 + phase);
                const float flute = fold + 0.21f * std::sin(a * 5 + phase);
                const float lip = v * v * v * v;
                const float radius = inside ? v * (1.13f - 0.13f * lip) : std::sqrt(v) * (0.826f + 0.174f * lip);
                const float y = inside ? -0.127f - 0.319f * v + 0.446f * lip * lip : (1 - v) - 0.091f * (v - lip);
                const Vector3 center = rim + (base - rim) * y;
                const float shift = wave * flute * lip - 0.245f * radius * std::sin(a);
                const Vector3 point = center + Radial(a, width * radius * (1 + 0.046f * flute), width * shift);
                const Vector3 normal = Radial(a, radius, inside ? -1.0f : 1 - v + lip * 0.39f)
                    + Radial(a + 1.57f, 0.206f * std::sin(9 * a + phase), 0);
                const float light = 0.73f + 0.197f * fold + 0.65f * v;
                m_Color = {pigment.r * light + 0.27f * lip, pigment.g * light + 0.35f * lip,
                           pigment.b * (1 + 0.146f * fold), 1};
                Point(mesh, point, normal, {u,v}, 0.13f * v);
            });
            FitMushroomMeridians(mesh, chart, segments);
        }
        return;
    }
    if (m_Specimen == kGoldenChanterelles || m_Specimen == kWinterMushrooms)
    {
        const int segments = 32 + int(111 * Detail);
        const int steps = 10 + int(21 * Detail);
        const float phase = Random(0, kTurn);
        const Vector3 axis = rim - base;
        const bool snow = m_Specimen == kWinterMushrooms;
        const float tilt = width > 0.26f ? 0.048f : Random(-0.19f, 0.05f);
        const float roll = -0.24f * axis.x / axis.y;
        const auto waveAt = [&](float angle)
        {
            return wave * (std::sin(5 * angle + phase) + 0.54f * std::cos(8 * angle - phase) +
                           0.23f * std::cos(13 * angle + phase));
        };
        auto& mesh = m_Asset.Foliage;
        for (const bool inside : {false, true})
        {
            Begin(inside ? (snow ? Paint::Snow : Paint::Cap) : Paint::Gills, inside ? (snow ? kSnow : color) : gills);
            m_Phase = phase / kTurn;
            const auto pigment = m_Color;
            const auto chart = mesh.Vertices.size();
            MushroomSurface(mesh, segments, steps, inside, [&](float u, float v)
            {
                const float a = u == 1 ? 0 : kTurn * u;
                const float flute = waveAt(a);
                const float fold = 22 * a + 0.62f * std::sin(a * 7) - 0.84f * v;
                const float ridge = 0.5f + 0.5f * std::cos(fold);
                const float bowl = v * v;
                const float neck = 0.147f - 0.069f * v + 0.023f * std::cos(fold) * v;
                const float r = inside ? v : neck + (1 - neck) * bowl * (0.31f + 0.69f * v);
                const float radius = r * (1 + 0.33f * flute * r);
                const float lip = std::max(0.0f, 1 - (1 - r) * 3.91f);
                const float elevation = (inside ? 1 : v) * (r * (roll * std::cos(a) + tilt * std::sin(a)) + flute * r * r);
                const float turn = 0.056f * std::sin(0.5f * kTurn * lip) - 0.029f * lip;
                const float t = v * (1.44f - 0.44f * v);
                // The snow follows the same folds and winding as the rim. It
                // rises into a single dome with a warm, exposed strip at its lip.
                const float cap = snow ? 0.29f * std::sqrt(std::max(0.0f, 1 - v * v)) : -0.469f * (1 - v) * (1 - v);
                const Vector3 center = inside ? rim + kUp * (width * cap) :
                    base + Vector3{axis.x * t * (0.62f + 0.38f * t), axis.y * t, axis.z * t};
                const Vector3 point = center + Radial(a, width * radius, width * (elevation + turn));
                const Vector3 normal = inside ? Radial(a, snow ? v * 0.79f : -0.716f * (1 - v), 1 - 0.53f * lip) :
                    Radial(a, 1 - 0.41f * r, -0.87f * r) + Radial(a + 1.57f, 0.261f * std::sin(fold), 0);
                const float sun = 0.19f * (1 - std::cos(a));
                const float light = inside ? 0.61f + 0.624f * v + sun : 0.89f + 0.396f * ridge + sun;
                const float edge = lip * lip;
                m_Color = {pigment.r * (light + 0.231f + 0.17f * edge),
                           pigment.g * (light + 0.351f * edge), pigment.b * light + 0.042f * edge, 1};
                if (snow && inside)
                {
                    const float border = std::clamp((v - 0.973f + 0.017f * std::sin(15 * a)) * 26, 0.0f, 1.0f);
                    m_Color = {pigment.r * (0.71f + sun), pigment.g * (0.86f + sun - 0.54f * border),
                               pigment.b * (1.05f - 0.91f * border), 1};
                }
                const float weight = inside ? 0.12f : 0.12f * t;
                const Mathematics::Vector2 uv = snow && inside ?
                    Mathematics::Vector2{0.5f + 0.49f * r * std::cos(a), 0.5f + 0.49f * r * std::sin(a)} :
                    Mathematics::Vector2{u, v};
                Point(mesh, point, normal, uv, weight);
            });
            // Snow uses an unbroken planar projection across the top.
            if (!snow || !inside)
                FitMushroomMeridians(mesh, chart, segments);
        }
        return;
    }
    const uint32_t segments = 18 + static_cast<uint32_t>(38 * Detail);
    const int steps = 7 + static_cast<int>(14 * Detail);
    const Vector3 axis = rim - base;
    const float phase = Random(0, kTurn);
    const float footRadius = std::min(axis.y * 0.16f, width * 0.25f);
    const float sway = Random(-0.094f, 0.094f);
    const bool golden = color == 0xffc149;
    const float tilt = color == 0xf13b22 ? 0.43f : golden ? -0.11f : 0.094f;
    auto& mesh = m_Asset.Foliage;
    for (bool inside : {false, true})
    {
        Begin(inside ? Paint::Cap : Paint::Gills, inside ? color : gills);
        m_Phase = phase / kTurn;
        const int rows = inside ? 5 + static_cast<int>(10 * Detail) : steps;
        const auto pigment = m_Color;
        const auto chart = mesh.Vertices.size();
        for (int i = 0; i <= rows; ++i)
        {
            const float s = static_cast<float>(i) / rows;
            const float t = s * (1.34f - 0.34f * s);
            const float bowl = 0.0004f + 0.9996f * s;
            const float neck = footRadius * (0.56f + 0.44f * (1 - t) * (1 - t));
            const float size = inside ? bowl * width : neck + (width - neck) * s * s * s;
            const float curl = std::sin(kTurn * t * 0.5f) * sway * width;
            const Vector3 center = inside ? rim - kUp * (axis.y * (1 - s * s) * 0.095f) :
                base + Vector3{axis.x * t * t * (3 - 2 * t) + curl, axis.y * t, axis.z * t};
            const float lip = std::max(0.0f, 1 - (1 - s) * 7);
            const float warmth = inside ? 0.34f + 0.66f * s : 1.0f;
            m_Color = {pigment.r * warmth, pigment.g * warmth + lip * 0.39f, pigment.b * warmth + lip * 0.105f, 1};
            for (uint32_t j = 0; j <= segments; ++j)
            {
                const float u = static_cast<float>(j) / segments;
                const float angle = u == 1 ? 0 : kTurn * u;
                const float flute = std::sin(5 * angle + phase) + 0.38f * std::cos(8 * angle - phase);
                const float outer = size / width;
                const float roll = golden ? 0.12f * std::sin(kTurn * 0.5f * lip) - 0.07f * lip : 0.0f;
                const float waveHeight = wave * flute * 0.78f + tilt * std::sin(angle) + roll;
                const float fold = inside ? 0 : 0.024f * std::cos(angle * 17 + t * 1.41f) * (1 - s);
                const float radius = size * (1 + outer * flute * wave * 0.42f + fold);
                const Vector3 position = center + Radial(angle, radius, width * outer * outer * waveHeight);
                const Vector3 normal = inside ? Radial(angle, -s * 0.34f, 1) :
                    Radial(angle, 1 - 0.37f * s * s, -s * s * 0.76f);
                Point(mesh, position, normal, {u, s}, (inside ? 0.12f : 0.12f * t));
            }
            if (!i)
                continue;
            const auto first = static_cast<uint32_t>(mesh.Vertices.size()) - 2 * (segments + 1);
            for (uint32_t a = first; a < first + segments; ++a)
            {
                const auto c = a + segments + 1;
                if (inside)
                    mesh.Indices.insert(mesh.Indices.end(), {a, a+1, c, a+1, c+1, c});
                else
                    mesh.Indices.insert(mesh.Indices.end(), {a, c, a+1, a+1, c, c+1});
            }
        }
        FitMushroomMeridians(mesh, chart, segments);
    }
}

namespace
{
void Mushroom(PlantBuilder& b, Vector3 foot, float height, float angle, Fungus form)
{
    const bool bell = form == Fungus::Bell;
    const bool ink = form == Fungus::Ink;
    const bool stout = form == Fungus::Porcini;
    const bool cup = form == Fungus::Cup;
    const bool funnel = cup || form == Fungus::Winter;
    const bool termite = form == Fungus::Termite;
    const float radius = height * (stout ? 0.335f : ink || bell ? 0.051f : 0.133f);
    const float width = height * (bell ? 0.257f : ink ? 0.62f : cup ? 0.88f : stout ? 0.794f :
                                  form == Fungus::Winter ? 0.913f : 0.748f);
    const uint32_t stalk = bell ? 0x7dbaff : ink ? 0xc499de : funnel ? (cup ? 0xffaf79 : 0xffbb4e) : 0xf7deaf;
    const Vector3 hub = foot + Radial(angle, height * 0.24f, height);
    const Vector3 elbow = foot + Radial(angle - 1.44f, height * 0.11f, height * 0.49f);
    if (funnel)
    {
        const Vector3 rim = hub + kUp * (width * (cup ? 0.41f : 0.034f));
        b.Trumpet(foot, rim, width, cup ? 0xf13b22 : 0xffc149, cup ? 0xff9967 : 0xff9335, cup ? 0.077f : 0.125f);
        return;
    }
    if (bell)
    {
        std::vector<Vector3> arch;
        for (int j = 0; j <= 14; ++j)
        {
            const float t = j / 14.0f;
            arch.push_back(foot + Radial(angle, 0.59f * height * t * t, height * t * (2.59f - 1.62f * t)));
        }
        b.Stem(arch, radius, radius * 0.45f, stalk, Paint::Stem, 10, 0.22f);
        const Vector3 rim = arch.back() - kUp * (width * 0.91f);
        b.Trumpet(arch.back(), rim, width, 0x669fff, 0xa2fff1, 0.097f);
        return;
    }
    b.Stem({foot, elbow, hub}, radius, radius * 0.58f, stalk, Paint::Stem, 12);
    if (stout)
        b.Oval(foot + kUp * (height * 0.32f), {radius * 1.19f, height * 0.35f, radius * 1.18f}, stalk, Paint::Stem);
    const float dome = width * (ink ? 0.84f : termite ? 0.41f : 0.59f);
    const uint32_t skin = ink ? 0xa577b7 : termite ? 0xf5bd75 : form == Fungus::Shiitake ? 0x90412b : 0xc66a1f;
    const uint32_t gills = ink ? 0x422a57 : 0xffdc9f;
    const float slope = ink ? -0.19f : form == Fungus::Shiitake ? -0.015f : angle < 0 ? -0.41f : -0.12f;
    b.Cap(hub, {width, dome, width}, skin, gills, form == Fungus::Shiitake ? Paint::Spots : Paint::Cap,
          ink ? 0.14f : 0.033f, slope);
    if (termite)
        b.Stem({hub + kUp * (0.29f * width), hub + kUp * (0.79f * width)}, width * 0.51f, 0.019f * width, 0xe9a954, Paint::Cap, 16, 0.11f);
    if (ink)
    {
        for (int i = 0; i < 7; ++i)
        {
            const float theta = kGoldenAngle * i;
            const Vector3 edge = hub + Radial(theta, width * 0.92f, width * slope * std::sin(theta));
            const Vector3 drop = edge - kUp * (width * b.Random(0.11f, 0.45f));
            b.Stem({edge + kUp * (0.19f * width), drop}, 0.045f * width, 0.019f * width, 0x422145, Paint::Fruit, 5, 0.26f);
            b.Oval(drop, Vector3{0.056f, 0.082f, 0.056f} * width, 0x402044, Paint::Fruit, 7, 0.35f);
        }
    }
    if (form == Fungus::Shiitake)
    {
        const auto skirt = hub + (elbow - hub) * 0.43f;
        b.Cap(skirt, {radius * 1.47f, 0.078f * width, radius * 1.47f}, 0xffe6c6, 0xe7b985,
              Paint::Gills, 0.11f, slope);
    }
}

void WoodlandFungi(PlantBuilder& b, bool scarlet)
{
    const float spread = scarlet ? 0.499f : 0.393f;
    // The stipes share a bed of leaf litter. Keep the tall shoots behind them
    // and break up the contact line with small stones and curling blades.
    for (int i = 0; i < 13; ++i)
    {
        const float angle = kGoldenAngle * i;
        const Vector3 node = Radial(angle, b.Random(0.53f, 0.93f) * spread, 0.014f);
        const float size = b.Random(0.061f, 0.121f);
        b.Crag(node - kUp * 0.014f, {size, size * 0.46f, size * 0.69f}, i % 3 ? 0x86552e : 0xab6738);
        if (i % 3 == 0)
            GroundCover(b, node, size, 0x5b661c, 0x9ca726);
        for (int j = 0; j < 5; ++j)
        {
            const Vector3 end = node + Radial(j * kGoldenAngle, size * 1.31f, 0.009f);
            b.Leaf(node, end, size * 0.27f, j % 3 ? 0x788121 : 0xc07e39, Paint::Leaf, size * 0.32f, 0.74f);
        }
    }
    for (float side : {-1.0f, 1.0f})
    {
        const Vector3 anchor{0.721f * side * spread, 0.008f, -0.055f};
        for (int i = 0; i < int(12 * b.Density); ++i)
        {
            const float length = spread * b.Random(0.193f, 0.44f);
            const Vector3 end = anchor + Radial(i * kGoldenAngle, length, length * b.Random(0.11f, 0.91f));
            b.Leaf(anchor, end, length * 0.096f, i % 3 ? 0x637120 : 0xa2b133, Paint::Grass, 0.263f * length);
        }
    }
    GroundCover(b, {0, 0.016f, -0.268f}, 0.134f, 0x596416, 0x9aa628);
    for (int i = 0; i < 7; ++i)
    {
        const float side = i % 2 ? -1.0f : 1.0f;
        const Vector3 node{side * (0.117f + 0.043f * i), 0.029f, -0.166f - i * 0.013f};
        const float size = b.Random(0.078f, 0.136f);
        GroundCover(b, node, size, 0x576117, 0xa2ae24);
        if (i % 3)
        {
            const Vector3 off = node + Vector3{-0.069f * side, 0, -0.048f};
            const Vector3 tip = node + Vector3{0.122f * side, 0, -0.069f};
            b.Leaf(off, tip, 0.036f, 0xc07d3c, Paint::Leaf, 0.059f);
        }
        for (int j = 0; j < 5; ++j)
        {
            const Vector3 toe = node + Vector3{0, 0, 0.251f};
            const Vector3 end = toe + Radial(j * kGoldenAngle, 0.135f, b.Random(0.074f, 0.178f));
            b.Leaf(toe, end, 0.018f, j % 3 ? 0x607214 : 0x81921e, Paint::Grass, 0.073f);
        }
    }
    if (scarlet)
    {
        b.Amanita({-0.084f, 0, 0.116f}, {-0.082f, 0.651f, 0.119f}, 0.446f, 0.322f, 0.352f, -0.304f);
        b.Amanita({0.106f, 0, -0.008f}, {0.307f, 0.528f, -0.062f}, 0.324f, 0.245f, -0.546f, -0.778f);
        b.Amanita({-0.334f, 0, -0.139f}, {-0.371f, 0.296f, -0.14f}, 0.216f, 0.198f, 0.219f, -0.279f);
        if (b.Density > 0.62f)
            b.Amanita({0.008f, 0, -0.291f}, {-0.006f, 0.191f, -0.313f}, 0.118f, 0.109f, 0.047f, -0.046f);
        for (int i = 0; i < int((b.Density - 1.05f) * 4); ++i)
        {
            const Vector3 foot = Radial(i * kGoldenAngle, 0.294f, 0);
            b.Amanita(foot, foot + kUp * 0.112f, 0.091f, 0.08f, -0.239f, -0.157f);
        }
    }
    else
    {
        b.Trumpet({-0.137f, 0, 0.071f}, {0.068f, 0.626f, 0.049f}, 0.413f, 0xffb91b, 0xffad27, 0.093f);
        b.Trumpet({-0.134f, 0, -0.084f}, {-0.256f, 0.377f, -0.105f}, 0.176f, 0xffb814, 0xffae32, 0.103f);
        b.Trumpet({0.134f, 0, 0.018f}, {0.244f, 0.309f, 0.036f}, 0.133f, 0xffb92a, 0xffae3a, 0.103f);
        const int extra = int(std::round(b.Density * 2));
        for (int i = 0; i < extra; ++i)
        {
            const float side = i % 2 ? -1.0f : 1.0f;
            const Vector3 foot{side * (side > 0 ? 0.039f : 0.244f), 0, -0.227f + i * 0.097f};
            b.Trumpet(foot, foot + Vector3{side * 0.043f, b.Random(0.161f, 0.229f), 0}, 0.082f,
                      0xffbe24, 0xffa52f, 0.091f);
        }
    }
}

void Mushrooms(PlantBuilder& b, Fungus form)
{
    const bool log = form == Fungus::Cup || form == Fungus::Ink || form == Fungus::Shiitake;
    const bool winter = form == Fungus::Winter;
    const bool termite = form == Fungus::Termite;
    const bool bells = form == Fungus::Bell;
    const int count = std::max(3, 2 + static_cast<int>(std::round(b.Density *
        (bells || form == Fungus::Ink ? 5 : form == Fungus::Porcini || termite ? 1 : 2))));
    Vector3 base{};
    if (log)
        base = Log(b, form == Fungus::Ink ? 0x573246 : 0x884125, false);
    else if (termite)
        b.Crag({}, {0.41f, 0.12f, 0.31f}, 0xb95b32);
    else if (winter)
        b.Oval({}, {0.58f, 0.125f, 0.42f}, kSnow, Paint::Snow);
    else
        GroundCover(b, {}, 0.25f, bells ? 0x245d61 : 0x69762a, bells ? 0x5cabab : 0x99b33e);
    if (!log)
    {
        for (int i = 0; i < 10; ++i)
        {
            const Vector3 node = Radial(i * kGoldenAngle, b.Random(0.29f, 0.46f), 0);
            if (winter)
                b.Oval(node, {0.146f, 0.083f, 0.137f}, kSnow, Paint::Snow);
            else if (termite || i % 2 == 0)
                b.Crag(node, {0.118f, b.Random(0.041f, 0.094f), 0.09f}, termite ? 0xc36d37 : 0x935f38);
            else
                Grass(b, node, b.Random(0.081f, 0.18f), bells ? 0x5ebcb1 : 0xa6c32d, bells ? 0x276465 : 0x5d7928);
        }
    }
    if (log)
    {
        const bool cup = form == Fungus::Cup;
        const bool ink = form == Fungus::Ink;
        // The tall shelf sits behind the smaller pair, leaving a window under its rim.
        Mushroom(b, base + Vector3{0.45f, 0.38f, 0.04f}, ink ? 0.66f : cup ? 0.44f : 0.57f,
                 ink ? 0.35f : cup ? 0.74f : 2.53f, form);
        Mushroom(b, base + Vector3{0.14f, 0.18f, -0.064f}, ink ? 0.43f : 0.35f, 3.42f, form);
        Mushroom(b, base + Vector3{0.36f, 0.211f, -0.103f}, ink ? 0.301f : 0.218f, -0.58f, form);
        for (int i = 3; i < count; ++i)
        {
            const float t = float(i - 3) / std::max(1, count - 3);
            Mushroom(b, base + Vector3{0.57f * t, 0.072f + 0.34f * t, 0.14f * t - 0.15f},
                     b.Random(0.112f, 0.182f), i % 2 ? 3.54f : -0.62f, form);
        }
        return;
    }
    if (bells)
    {
        Mushroom(b, {-0.15f, 0, 0.06f}, 1.11f, 1.11f, form);
        Mushroom(b, {-0.069f, 0, -0.031f}, 0.889f, 3.86f, form);
        Mushroom(b, {0.003f, 0, -0.044f}, 0.617f, -1.22f, form);
        if (count > 3)
            Mushroom(b, {0.162f, 0, 0.031f}, 0.739f, 0.119f, form);
        for (int i = 4; i < count; ++i)
        {
            const float angle = i % 2 ? -0.16f : 3.47f;
            const float size = i < 6 ? b.Random(0.353f, 0.487f) : b.Random(0.12f, 0.284f);
            Mushroom(b, Radial(angle, i < 6 ? 0.17f : 0.392f, 0), size, angle, form);
        }
        for (int j = 0; j < 5; ++j)
            Grass(b, Radial(j * kGoldenAngle, 0.154f, 0), 0.277f, 0x5ca7a6, 0x315977);
        return;
    }
    for (int i = 0; i < count; ++i)
    {
        const float side = i % 2 ? 1.0f : -1.0f;
        const float angle = i == 0 ? -0.57f : side > 0 ? -0.41f : 3.36f;
        const float x = i == 0 ? 0 : i < 3 ? b.Random(0.25f, 0.34f) : b.Random(0.03f, 0.23f);
        const float y = winter || termite ? 0.058f : 0.0f;
        const Vector3 foot{side * x, y, i == 0 ? 0.057f : -0.06f - i * 0.048f};
        const float scale = i == 0 ? 1 : i == 1 ? 0.702f : i == 2 ? 0.612f : b.Random(0.348f, 0.512f);
        Mushroom(b, foot, 0.59f * scale, angle, form);
        if (winter || form == Fungus::Porcini || termite)
            Grass(b, foot + Vector3{0, 0.014f, -0.081f}, b.Random(0.161f, 0.247f), termite ? 0xeb9f38 : 0x9dab3a, 0x64732a);
    }
}

void Brackets(PlantBuilder& b, bool driftwood, bool orange)
{
    const Vector3 base = Log(b, driftwood ? 0xceb297 : 0x633626, driftwood);
    const int tiers = 2 + static_cast<int>(b.Density * (driftwood ? 2 : 2.7f));
    for (int i = 0; i < tiers; ++i)
    {
        const float t = (i + 0.56f) / tiers;
        const Vector3 root = base + Vector3{0.84f * t, 0.082f + t * (driftwood ? 0.46f : 0.59f), 0.217f * t - 0.125f};
        const float size = (i % 2 ? 0.32f : 0.227f) * b.Random(0.88f, 1.09f);
        if (orange)
        {
            const Vector3 lip = root + Vector3{-size * 0.51f, size * 1.11f, -0.132f};
            b.Trumpet(root, lip, size, 0xff9416, 0xff9918, 0.155f);
            const Vector3 bud = root + Vector3{0.149f, 0.138f, -0.157f};
            b.Trumpet(root, bud, 0.124f, 0xff9612, 0xffb52c, 0.117f);
            continue;
        }
        if (driftwood)
        {
            const Vector3 shelf = root + Vector3{0.106f, -0.049f, -0.068f};
            b.Cap(shelf, {size, size * 0.44f, size}, 0xda985d, 0xffedb5, Paint::Rings, 0.081f, -0.29f);
            continue;
        }
        // Alternate large and small fans. A tilted lip reveals the growth rings on the near side.
        for (int j = 0; j < 3; ++j)
        {
            const float width = size * (j == 0 ? 1.13f : 0.72f);
            const float offset = j == 1 ? 0.084f : j == 2 ? -0.064f : -0.138f;
            const Vector3 shelf = root + Vector3{offset, 0.12f - j * 0.056f, -0.086f - j * 0.052f};
            b.Cap(shelf, {width, width * 0.56f, width * 0.84f}, j == 1 ? 0xc48146 : 0xb04b25,
                  0xffe6aa, Paint::Rings, 0.102f, 0.34f + 0.049f * j);
        }
    }
}

void Puffballs(PlantBuilder& b)
{
    const int count = 2 + static_cast<int>(b.Density * 3);
    GroundCover(b, {}, 0.42f, 0x3e615b, 0x639482);
    for (int i = 0; i < count; ++i)
    {
        const float width = i == 0 ? 0.178f : i == 1 ? 0.141f : b.Random(0.081f, 0.119f);
        const float span = i == 0 ? 0.341f : i == 1 ? 0.406f : 0.218f;
        const Vector3 hub = Radial(i * kGoldenAngle, span, width * 1.27f);
        for (int j = 0; j < 5; ++j)
        {
            const Vector3 toe = hub + Radial(j * kGoldenAngle, width * 1.37f, -hub.y);
            b.Stem({hub, (hub + toe) * 0.5f - kUp * 0.039f, toe}, 0.016f, 0.002f, 0x9b6946, Paint::Stem, 6);
        }
        b.Oval(hub, Vector3{0.92f, 1.35f, 0.94f} * width, 0xffceac, Paint::Cap, 12, 0.29f);
        if (i % 2 != 0)
            continue;
        Rosette(b, hub, width * 1.18f, width * 1.59f, -width * 0.48f, width * 0.56f, 8, 0xc48673, 0xffd3a9, Paint::Petal);
        b.Oval(hub + kUp * width, Vector3{0.67f, 0.57f, 0.67f} * width, 0xffb519, Paint::Fruit, 8, 0.66f);
        for (int j = 0; j < 19; ++j)
        {
            const Vector3 spore = hub + Radial(j * kGoldenAngle, width * b.Random(0.1f, 1.3f), width * (1.72f + j * 0.138f));
            const float size = width * b.Random(0.027f, 0.105f);
            b.Oval(spore, {size, size, size}, 0xffb512, Paint::Fruit, 6, 0.8f);
        }
    }
}

enum class Carpet
{
    Cushion, Liverwort, Earthstar, Lichen, Petal, Starlight, Resurrection, Sundew
};

void Lichen(PlantBuilder& b, Vector3 start, float angle, float length, int generations)
{
    const Vector3 knee = start + Radial(angle - 0.39f, length * 0.57f, length * 0.45f);
    const Vector3 tip = start + Radial(angle, length * 0.95f, length);
    b.Stem({start, knee, tip}, length * 0.22f, length * 0.154f,
           generations > 2 ? 0x9eb0ba : 0xe9f7fe, Paint::Stem, 6, 0.41f);
    if (generations == 0)
    {
        b.Oval(tip, Vector3{0.33f, 0.51f, 0.33f} * length, 0xf0faff, Paint::Snow, 6);
        return;
    }
    Lichen(b, tip, angle + 1.28f, length * 0.73f, generations - 1);
    Lichen(b, tip, angle - 1.28f, length * 0.81f, generations - 1);
}

void FrostPatch(PlantBuilder& b, Vector3 summit)
{
    const int count = 8 + int(b.Density * 11);
    for (int i = 0; i < count; ++i)
    {
        const float angle = i * kGoldenAngle;
        const Vector3 root = summit + Radial(angle, 0.343f * std::sqrt(float(i) / count), -0.023f);
        Lichen(b, root, angle, b.Random(0.074f, 0.137f) * (1 - 0.27f * root.x), 4);
    }
    for (int i = 0; i < 10; ++i)
    {
        const Vector3 mound = i < 5 ? summit + Radial(i * kGoldenAngle, 0.364f, 0.012f) :
            Vector3{-0.412f, 0.234f, -0.154f} + Radial(i * kGoldenAngle, 0.158f, 0.021f);
        const float scale = b.Random(0.129f, 0.211f);
        GroundCover(b, mound, scale, 0x747e1b, 0xb5b72b);
        if (i % 3)
            b.Oval(mound + kUp * (scale * 0.55f), Vector3{1.14f, 0.48f, 0.98f} * scale, kSnow, Paint::Snow, 16);
        const Vector3 drift = Radial(i * kGoldenAngle, 0.523f, 0.011f);
        b.Oval(drift, {0.243f, 0.118f, 0.153f}, kSnow, Paint::Snow, 14);
    }
}

void StarMoss(PlantBuilder& b, Vector3 summit)
{
    // Follow the top and the near face so a rosette reads from above and in profile.
    for (int row = 0; row < 3; ++row)
    {
        const int count = 4 + int(b.Density * 3) - row;
        for (int i = 0; i < count; ++i)
        {
            const float t = float(i) / (count - 1) - 0.5f;
            const float lift = 0.19f - row * 0.144f - t * t * 0.46f + b.Random(-0.027f, 0.027f);
            const Vector3 hub = summit + Vector3{t * 0.94f - row * 0.094f, lift, -0.29f - row * 0.143f + t * t * 0.47f};
            const float size = b.Random(0.09f, 0.153f);
            b.Oval(hub, Vector3{1.12f, 0.84f, 0.77f} * size, 0x0b5b69, Paint::Moss, 11);
            const Vector3 bud = hub + Vector3{0, 0.029f, -0.78f * size};
            for (int j = 0; j < 19; ++j)
            {
                const float a = j * kGoldenAngle;
                const float radius = j < 11 ? 1.29f : 0.71f;
                const Vector3 end = bud + Vector3{radius * std::cos(a), radius * std::sin(a), b.Random(-0.56f, 0.14f)} * size;
                b.Leaf(bud, end, size * 0.089f, j < 11 ? 0x21d9d4 : 0x9ffff4, Paint::Grass, 0.013f);
            }
            b.Oval(bud + Vector3{0, 0, -0.018f}, Vector3{0.18f, 0.18f, 0.16f} * size, 0xfffddc, Paint::Fruit, 7);
            if (row == 0)
            {
                const Vector3 tip = hub + Vector3{0.091f, b.Random(0.21f, 0.37f), 0.033f};
                b.Stem({hub, tip + Vector3{-0.093f, -0.052f, 0}, tip + Vector3{-0.031f, 0.024f, 0}, tip},
                       0.006f, 0.004f, 0xffae3b, Paint::Stem, 5, 0.54f);
                b.Oval(tip, {0.016f, 0.025f, 0.016f}, 0xffc526, Paint::Fruit, 6, 0.67f);
            }
        }
    }
}

void Sundew(PlantBuilder& b, Vector3 base)
{
    for (int i = 0; i < 7; ++i)
    {
        const float angle = kGoldenAngle * i;
        const Vector3 hub = base + Radial(angle, b.Random(0.137f, 0.428f), 0.381f + 0.041f * i);
        const Vector3 bend = (hub + base) * 0.5f + Vector3{0, 0.101f, -0.024f};
        b.Stem({base, bend, hub}, 0.017f, 0.009f, 0xbc5121, Paint::Stem, 9, 0.34f);
        b.Oval(hub, {0.102f, 0.041f, 0.087f}, 0xd4bd37, Paint::Leaf, 10, 0.44f);
        for (int j = 0; j < 17; ++j)
        {
            const float theta = j * kTurn / 17;
            const Vector3 tip = hub + Radial(theta, 0.148f, b.Random(0.031f, 0.078f) + 0.057f * std::sin(theta));
            b.Stem({hub + Radial(theta, 0.048f, 0), tip}, 0.004f, 0.002f, 0xe1311f, Paint::Stem, 4, 0.51f);
            b.Oval(tip, {0.013f, 0.017f, 0.013f}, 0xfe2947, Paint::Fruit, 6, 0.6f);
        }
    }
}

// A cushion has a soft crown and a broken edge. Its fine leaves grow out of the
// local surface so they follow a sloped rock all the way around the overhang.
void Cushion(PlantBuilder& b, Vector3 hub, float radius, uint32_t shade, uint32_t light, bool fine)
{
    b.Oval(hub, Vector3{1.12f, 0.63f, 0.92f} * radius, shade, Paint::Moss, 12, 0.043f);
    const int leaves = int((fine ? 64 : 28) * b.Density);
    for (int i = 0; i < leaves; ++i)
    {
        const float y = 1 - 1.24f * float(i) / leaves;
        const float angle = i * kGoldenAngle;
        const Vector3 out = Radial(angle, std::sqrt(1 - y * y), y * 0.64f);
        const Vector3 root = hub + out * (radius * 0.91f);
        const Vector3 drift = Radial(angle - 0.54f, 0.21f, b.Random(-0.19f, 0.17f));
        const Vector3 tip = hub + (out * 1.15f + drift) * radius;
        b.Leaf(root, tip, radius * (fine ? 0.039f : 0.094f), y < 0 || i % 4 == 0 ? shade : light,
               Paint::Moss, radius * 0.088f, b.Random(-0.71f, 0.71f));
    }
}

void Earthstars(PlantBuilder& b)
{
    // Rosettes straddle the upper ledge, front face and foot of the sandstone.
    const Vector3 centers[] = {{-0.296f, 0.28f, -0.482f}, {0.269f, 0.526f, -0.277f}, {0.105f, 0.143f, -0.529f}};
    int index = 0;
    for (const Vector3& node : centers)
    {
        const float size = index++ == 0 ? 0.218f : 0.151f;
        for (int i = 0; i < 8; ++i)
        {
            const float a = i * kTurn / 8;
            const Vector3 tip = node + Vector3{std::cos(a), 0.67f * std::sin(a) - 0.226f, 0.64f * std::sin(a)} * size;
            b.Leaf(node, tip, size * 0.242f, i % 2 ? 0xffdc91 : 0xd79c56, Paint::Leaf, 0.25f * size);
        }
        const Vector3 pearl = node + Vector3{0, 0.184f, -0.201f} * size;
        b.Oval(pearl, Vector3{0.389f, 0.391f, 0.427f} * size, 0xedb76f, Paint::Fruit, 11, 0.24f);
        b.Oval(pearl + Vector3{0, 0.297f, -0.264f} * size, Vector3{0.12f, 0.067f, 0.095f} * size,
               0x5c3722, Paint::Stem, 8, 0.24f);
    }
}

void CarpetPatch(PlantBuilder& b, Carpet form)
{
    if (form == Carpet::Cushion)
    {
        b.Crag({}, {0.665f,0.58f,0.47f}, 0x868384, 0.192f, 0.71f, 10);
        b.WoodlandMoss({0.041f,0.529f,0}, {0.546f,0.551f,0.349f});
        WoodlandGroundCover(b, {-0.375f,0,-0.516f}, 0.147f, 0x354916, 0x92ad28);
        WoodlandGroundCover(b, {0.504f,0,-0.363f}, 0.129f, 0x3e5018, 0x94a928);
        Grass(b, {-0.433f,0.004f,-0.535f}, 0.112f, 0xb6cf20, 0x485714);
        return;
    }
    if (form == Carpet::Starlight)
    {
        b.Crag({}, {0.64f, 0.54f, 0.54f}, 0x394263, 0.14f, 0.73f);
        b.Crag({-0.44f, 0, -0.15f}, {0.3f, 0.28f, 0.33f}, 0x536279, -0.021f);
        const Vector3 summit{0.06f, 0.54f * 0.93f, 0};
        b.Oval(summit, {0.51f, 0.16f, 0.42f}, 0x126e72, Paint::Moss, 16, 0.04f);
        GroundCover(b, {-0.456f, 0.28f, -0.282f}, 0.24f, 0x126e72, 0x4bf6da);
        StarMoss(b, summit);
        return;
    }
    const bool desert = form == Carpet::Earthstar;
    const bool frost = form == Carpet::Lichen;
    const bool sundew = form == Carpet::Sundew;
    const bool dry = form == Carpet::Resurrection;
    const bool petal = form == Carpet::Petal;
    const bool scales = form == Carpet::Liverwort;
    if (sundew)
    {
        for (int i = 0; i < 13; ++i)
        {
            const float scale = std::sqrt(float(i) / 13);
            const Vector3 hub = Radial(i * kGoldenAngle, scale * 0.46f, 0.357f - scale * 0.225f);
            Cushion(b, hub, b.Random(0.178f, 0.272f), 0x79222a, i % 4 ? 0xd22d1e : 0x8caa37, true);
        }
        Sundew(b, {0, 0.189f, 0});
        return;
    }
    const uint32_t stone = desert ? 0xd37538 : dry ? 0x77523e : 0x667380;
    b.Crag({}, {0.67f, 0.56f, 0.514f}, stone, 0.219f, 0.61f, 9);
    b.Crag({-0.406f, 0, -0.155f}, {0.346f, 0.315f, 0.32f}, desert ? 0xb9582f : 0x5b636b, 0.119f);
    b.Crag({-0.239f, 0, -0.331f}, {0.254f, 0.202f, 0.219f}, stone, 0.071f);
    if (frost)
    {
        FrostPatch(b, {0.031f, 0.483f, 0});
        for (int i = 0; i < 6; ++i)
        {
            const float t = float(i) / 5;
            const Vector3 hub{0.37f - 0.809f * t, 0.524f - 0.23f * t, -0.273f - 0.195f * t};
            Cushion(b, hub, 0.16f, 0x71801f, 0xa2b133, true);
            b.Oval(hub + kUp * 0.103f, {0.142f, 0.067f, 0.127f}, kSnow, Paint::Snow, 13);
        }
        return;
    }

    // Follow the ridge diagonally. A few fingers trail over the face, leaving
    // exposed rock between them. The largest follows the off-center seam.
    for (int i = 0; i < 19; ++i)
    {
        const float r = std::sqrt(float(i) / 19);
        const Vector3 d = Radial(i * kGoldenAngle, r, 0);
        const Vector3 hub{0.129f + 0.465f * d.x, 0.595f + 0.088f * d.x - 0.121f * r * r, 0.341f * d.z};
        const bool russet = dry && d.x < 0;
        const uint32_t shade = desert ? 0x4f4739 : russet ? 0x91421f : 0x5d871b;
        const uint32_t light = desert ? 0xe87514 : russet ? 0xe59a57 : 0xbddd35;
        const float size = b.Random(0.14f, 0.213f) * (desert ? 0.81f : 1);
        Cushion(b, hub, size, shade, light, petal);
        if (dry)
            Rosette(b, hub + kUp * (size * 0.74f), size, -size * 0.32f, 0.093f, 0.034f, 11, shade, light);
        if (petal && i % 3 == 0)
        {
            const Vector3 center = hub + kUp * (size * 0.77f);
            b.Leaf(center, center + Radial(i * kGoldenAngle, 0.122f, 0.03f), 0.047f, 0xffacc0, Paint::Petal, 0.018f);
        }
        if (scales)
        {
            const Vector3 tip = hub + Vector3{0.047f * d.x, b.Random(0.226f, 0.369f), 0.024f};
            b.Stem({hub, tip - kUp * 0.056f, tip + Vector3{-0.019f, 0.014f, 0}, tip},
                   0.005f, 0.003f, 0xc3661c, Paint::Stem, 5, 0.54f);
            b.Oval(tip, {0.012f, 0.021f, 0.012f}, 0xf98020, Paint::Fruit, 6, 0.69f);
        }
    }
    for (int j = 0; j < 5; ++j)
    {
        const float center = j * 0.19f - 0.328f;
        const float reach = (j == 1 ? 0.479f : j == 0 ? 0.341f : b.Random(0.13f, 0.204f)) * (dry ? 0.53f : 1);
        const int steps = 2 + int(8 * reach);
        for (int i = 0; i < steps; ++i)
        {
            const float t = float(i) / steps;
            const Vector3 hub{center - 0.22f * t, 0.519f + center * 0.185f - reach * t,
                              -0.394f - 0.11f * t + 0.354f * center * center};
            const float size = (0.157f - 0.092f * t) * b.Random(0.89f, 1.13f);
            const bool russet = dry && center < 0;
            const uint32_t shade = desert ? 0x544437 : russet ? 0x8f4f2c : 0x537919;
            const uint32_t light = desert ? 0xff9519 : russet ? 0xe69756 : 0xb8cc2c;
            Cushion(b, hub, size, shade, light, petal);
            if (scales || dry || desert)
            {
                const Vector3 pad = hub + Vector3{0, 0.015f, -size * 0.94f};
                for (int k = 0; k < 9; ++k)
                {
                    const float angle = k * kGoldenAngle;
                    const Vector3 end = pad + Vector3{std::cos(angle), std::sin(angle) * 0.91f, -0.39f} * size;
                    b.Leaf(pad, end, size * (scales ? 0.42f : 0.174f), k % 3 ? light : shade, Paint::Petal,
                           size * (dry ? 0.38f : 0.07f), 0.25f * std::sin(angle));
                }
            }
            if (petal && (i + j) % 4 == 0)
                b.Leaf(hub + Vector3{0, 0.066f, -size}, hub + Vector3{-0.105f, 0, -size}, 0.039f,
                       0xffb7c8, Paint::Petal, 0.023f);
        }
    }
    if (desert)
        Earthstars(b);
    else
    {
        GroundCover(b, {0.421f, 0.027f, -0.33f}, 0.137f, 0x557c28, 0x9abb23);
        Grass(b, {-0.573f, 0.013f, -0.211f}, 0.19f, 0xaac732, 0x476823);
    }
}

void Nursery(PlantBuilder& b)
{
    b.Stem({{}, {-0.06f, 0.74f, 0}}, 0.67f, 0.43f, 0xae5929, Paint::Bark, 14);
    for (int i = 0; i < 12; ++i)
    {
        const float angle = i * kTurn / 12;
        const Vector3 foot = Radial(angle, 0.63f, 0);
        const Vector3 shoulder = Radial(angle, 0.37f, b.Random(0.63f, 0.84f));
        b.Stem({foot, shoulder}, 0.16f, 0.11f, i % 3 ? 0xbd612e : 0x8e4523, Paint::Bark, 8);
        if (i % 3 != 0)
            GroundCover(b, shoulder, 0.23f, 0x718817, 0xbedc32);
        if (i % 3 == 0)
            for (int j = 0; j < 5; ++j)
                GroundCover(b, shoulder + (foot - shoulder) * (0.18f * j), 0.14f, 0x6da31e, 0xb1d137);
    }
    GroundCover(b, {0, 0.78f, 0}, 0.37f, 0x6b9122, 0xbad531);
    for (int i = 0; i < 3; ++i)
    {
        const Vector3 foot = Radial(i * kGoldenAngle, 0.25f, 0.72f);
        const float height = i ? 0.53f : 0.82f;
        b.Stem({foot, foot + kUp * height}, 0.019f, 0.005f, 0xad5a22, Paint::Bark, 6, 0.44f);
        for (int tier = 0; tier < 5; ++tier)
            Rosette(b, foot + kUp * ((0.4f + 0.15f * tier) * height), (0.41f - 0.067f * tier) * height,
                -height * 0.089f, 0.04f, 0.052f * height, 8, 0x42691e, 0x9ab429, Paint::Pine);
    }
}

void Frond(PlantBuilder& b, Vector3 elbow, Vector3 end, float coil, float width,
           int steps, uint32_t color, bool sword)
{
    std::vector<Vector3> branch{{}};
    for (int j = 1; j <= steps; ++j)
    {
        const float t = float(j) / steps;
        branch.push_back(elbow * (2 * t * (1 - t)) + end * (t * t));
    }
    // Begin a fiddlehead on the vertical tangent of the stalk. Keep the
    // inside of the spiral bare so the curled silhouette has a clear opening.
    if (coil != 0)
    {
        for (int j = 1; j <= 36; ++j)
        {
            const float angle = 0.31f * j;
            const float radius = 1.0f - 0.0247f * j;
            branch.push_back(end + Vector3{coil * (1 - radius * std::cos(angle)),
                                            std::abs(coil) * radius * std::sin(angle), -0.003f * j});
        }
    }
    const float rake = sword ? 0.52f : coil != 0 ? 0.79f : 0.96f;
    const float blade = sword ? 0.251f : coil != 0 ? 0.48f : 0.321f;
    for (int j = 1; j < static_cast<int>(branch.size()); ++j)
    {
        const Vector3 node = branch[j];
        const Vector3 tangent = (node - branch[j - 1]).NormalizeOr(kUp);
        const Vector3 across = Vector3::Cross(tangent, {0, 0, 1}).NormalizeOr({1, 0, 0});
        const float t = float(j) / steps;
        const float taper = coil == 0 ? 0.33f + 0.67f * std::sin(0.5f * kTurn * t) :
            t < 1 ? 0.66f + 0.34f * std::sin(0.38f * kTurn * t) : 0.889f - 0.022f * (j - steps);
        for (float sign : {-1.0f, 1.0f})
        {
            if (t >= 1 && sign * coil > 0)
                continue;
            const float reach = taper * width * b.Random(0.897f, 1.073f);
            const Vector3 tip = node + (across * sign + tangent * rake) * reach;
            const Vector3 root = branch[j - 1] + (node - branch[j - 1]) * 0.47f;
            const float roll = sign * b.Random(0.16f, 0.71f);
            b.Leaf(root, tip, reach * blade, color, sword || coil == 0 ? Paint::Leaf : Paint::Petal, reach * 0.143f, roll);
        }
    }
    b.Stem(branch, coil != 0 ? 0.025f : 0.016f, 0.005f, color, Paint::Stem, 6, 0.49f);
}

void Fern(PlantBuilder& b, int habitat)
{
    const bool violet = habitat == 7;
    const bool mangrove = habitat == 3;
    const bool sword = habitat == 6;
    const uint32_t shade = violet ? 0x652985 : mangrove ? 0x6b881b : 0x267341;
    const uint32_t leaf = violet ? 0xc362d8 : mangrove ? 0xc1cd23 : 0x75b62a;
    if (violet)
    {
        Frond(b, {-0.265f, 0.71f, 0.102f}, {-0.231f, 1.13f, 0.129f}, 0.354f, 0.212f, 18, 0xa43ac8, false);
        Frond(b, {-0.521f, 0.37f, 0.059f}, {-0.527f, 0.73f, 0.048f}, 0.145f, 0.119f, 14, shade, false);
        Frond(b, {0.341f, 0.306f, -0.132f}, {0.331f, 0.604f, -0.163f}, 0.196f, 0.134f, 13, leaf, false);
    }
    if (mangrove)
    {
        Frond(b, {-0.31f, 0.62f, -0.019f}, {-0.349f, 1.177f, 0}, 0.133f, 0.097f, 16, shade, false);
        Frond(b, {-0.57f, 0.36f, 0.043f}, {-0.628f, 0.781f, 0.151f}, 0.111f, 0.083f, 13, leaf, false);
    }
    const int count = 3 + static_cast<int>(b.Density * (sword ? 9 : violet ? 2 : 5));
    for (int i = 0; i < count; ++i)
    {
        const float side = i % 2 ? -1.0f : 1.0f;
        const float fan = float(i + 1) / count;
        const float span = violet ? 0.69f : mangrove ? (side > 0 ? 0.98f : 0.69f) : sword ? 1.183f : 1.09f;
        const float height = b.Random(1.08f, 1.35f) * (1.05f - 0.98f * fan) * (violet ? 0.31f : 1.0f);
        const float reach = side * (0.157f + std::sin(1.65f * fan) * span);
        const float depth = b.Random(-0.15f, 0.15f) + 0.43f - 0.92f * fan;
        const float bend = violet ? 0.463f : 0.491f + 0.88f * (1 - fan);
        const Vector3 elbow{reach * 0.297f, height * 0.187f + bend, depth * 0.47f};
        const Vector3 tip{reach, height, depth};
        const uint32_t pigment = i % 3 == 2 ? shade : leaf;
        Frond(b, elbow, tip, 0, sword ? 0.174f : 0.181f, sword ? 20 : 13, pigment, sword);
    }
    GroundCover(b, {}, 0.36f, shade, leaf);
    Grass(b, {}, 0.361f, leaf, shade);
    if (!violet)
        Curl(b, {0, 0, -0.397f}, sword ? 0.782f : 0.594f, 0.118f, -1, leaf);
}

void ElephantEar(PlantBuilder& b)
{
    GroundCover(b, {}, 0.39f, 0x45792c, 0xadc737);
    Grass(b, {}, 0.54f, 0x7da634, 0x366530);
    const int leaves = 2 + static_cast<int>(b.Density * 3);
    for (int i = 0; i < leaves; ++i)
    {
        const float side = i % 2 ? -1.0f : 1.0f;
        const float height = i == 0 ? 1.55f : i == 1 ? 1.391f : b.Random(0.724f, 1.052f);
        const float spread = i < 2 ? 0.306f : b.Random(0.263f, 0.537f);
        const Vector3 joint{side * spread, height, i == 0 ? -0.216f : b.Random(-0.09f, 0.429f)};
        const Vector3 knee{joint.x * 0.19f, height * 0.674f, joint.z * 0.46f};
        b.Stem({{}, knee, joint}, 0.039f, 0.021f, 0x78972c, Paint::Stem, 9);
        const float drop = height * (i == 1 ? 0.377f : 0.641f);
        const Vector3 end = joint + Vector3{side * height * 0.488f, -drop, -0.426f};
        b.Leaf(joint, end, height * 0.479f, i % 2 ? 0x50852f : 0x367739, Paint::Leaf, height * 0.479f * 0.11f);
        const Vector3 rib = (joint + end) * 0.5f + Vector3{0, 0.053f, -0.028f};
        b.Stem({joint, rib, end}, 0.012f, 0.003f, 0xd7e86d, Paint::Stem, 6, 0.53f);
    }
}

enum class Vine
{
    Monstera, Trumpet, Glory, Winter, Rose, Pea, Flame, Moon
};

void FlameLily(PlantBuilder& b, Vector3 hub)
{
    for (int j = 0; j < 6; ++j)
    {
        const float angle = j * kTurn / 6;
        const float side = j < 3 ? -1.0f : 1.0f;
        const float span = (j % 3 + 1) * 0.133f;
        const Vector3 flare = hub + Vector3{side * span, 0.211f, std::sin(angle) * 0.255f};
        const Vector3 knee = flare + Vector3{side * 0.082f, 0.161f, 0};
        const Vector3 curl = flare + Vector3{-side * 0.043f, 0.477f - span * 0.49f, 0.076f};
        b.Leaf(hub, flare, 0.064f, 0xffb509, Paint::Petal, -0.037f);
        b.Leaf(flare, knee, 0.081f, 0xff7511, Paint::Petal, 0.012f);
        b.Leaf(flare, curl, 0.088f, j % 2 ? 0xf44b12 : 0xe82012, Paint::Leaf, 0.075f, side * 0.321f);
        b.Stem({hub, flare, knee, curl}, 0.022f, 0.004f, 0xfa571d, Paint::Petal, 7, 0.28f);
        const Vector3 tip = hub + Radial(angle + 0.156f, 0.517f, b.Random(-0.141f, 0.031f));
        const Vector3 bend = (hub + tip) * 0.5f - kUp * 0.105f;
        b.Stem({hub, bend, tip}, 0.011f, 0.005f, 0xffba24, Paint::Stem, 6, 0.47f);
        b.Oval(tip, {0.016f, 0.031f, 0.015f}, 0xdd6d17, Paint::Fruit, 6, 0.61f);
    }
}

void VineFlower(PlantBuilder& b, Vector3 hub, Vine form)
{
    if (form == Vine::Rose)
    {
        // Imbricated petals spiral inwards to a deep pink center.
        for (int j = 0; j < 27; ++j)
        {
            const float a = j * kGoldenAngle;
            const float r = 0.33f - 0.0097f * j;
            const Vector3 root = hub + Vector3{0, 0, -0.005f * j};
            const Vector3 tip = root + Vector3{std::cos(a), std::sin(a), -0.104f} * r;
            const uint32_t color = j < 10 ? 0xffb5aa : j < 18 ? 0xff7981 : 0xe73b61;
            b.Leaf(root, tip, 0.44f * r, color, Paint::Petal, 0.096f * r, 0.34f);
        }
    }
    else if (form == Vine::Flame)
        FlameLily(b, hub);
    else if (form == Vine::Pea)
    {
        for (int j = 0; j < 3; ++j)
        {
            const Vector3 end = hub + Radial(j * kGoldenAngle, 0.103f, 0.109f * j);
            b.Stem({hub, end}, 0.011f, 0.007f, 0x7f9227, Paint::Stem, 5, 0.4f);
            b.Flower(end, 0.146f, j ? 0xb578e3 : 0x955de1, 3, 0x7d4288);
        }
    }
    else
    {
        const bool moon = form == Vine::Moon;
        const bool trumpet = form == Vine::Trumpet;
        const float sign = hub.x > 0.633f ? 1.0f : -1.0f;
        const Vector3 rim = hub + Vector3{sign * (trumpet ? 0.228f : 0.127f), 0.198f, -0.269f};
        const uint32_t petal = trumpet ? 0xff4a21 : moon ? 0xfffef4 : 0xf65ca5;
        const float radius = trumpet ? 0.339f : 0.438f;
        const Vector3 neck = hub + (rim - hub) * 0.512f - kUp * 0.017f;
        b.Stem({hub, neck}, 0.031f, radius * 0.298f, moon ? 0xe6d65a : 0xff9f37, Paint::Petal, 14, 0.42f);
        b.Stem({neck, rim}, radius * 0.298f, radius * 0.694f, petal, Paint::Petal, 16, 0.42f);
        for (int j = 0; j < 5; ++j)
        {
            const float a = j * kTurn / 5 + 0.419f;
            const Vector3 tip = rim + Vector3{std::cos(a), std::sin(a), -0.25f} * radius;
            const Vector3 vein = (rim + tip) * 0.5f + Vector3{0, 0.013f, -0.022f};
            b.Leaf(rim, tip, radius * 0.542f, petal, Paint::Petal, 0.021f, 0.046f);
            b.Stem({rim, vein, tip}, 0.014f, 0.001f, moon ? 0xe4dd9d : 0xffbf9f, Paint::Stem, 5, 0.39f);
        }
        b.Flower(rim + Vector3{0, 0, -0.023f}, 0.081f, moon ? 0xffec80 : 0xffbd9d, 5, 0xffc42c);
    }
}

void Mycelium(PlantBuilder& b)
{
    constexpr uint32_t kRoot = 0xffdba8;
    constexpr float kThickness = 0.369f;
    b.Crag({}, {0.57f, 2.18f, kThickness}, 0x44435a, 0.65f, 0.36f, 8);
    const int shoots = 4 + static_cast<int>(b.Density * 4);
    for (float face : {-1.0f, 1.0f})
    {
        std::vector<Vector3> runner;
        for (int j = 0; j <= shoots; ++j)
        {
            const float t = static_cast<float>(j) / shoots;
            // Follow the widest fracture planes up to the shoulder. Only
            // the fine anchors dive into the rock behind the golden buds.
            const float crown = std::clamp((t - 0.79f) * 5, 0.0f, 1.0f);
            const float depth = kThickness * (1.13f - 0.32f * crown);
            const Vector3 anchor{0.65f * t, 1.933f * t, 0};
            const Vector3 node = anchor + Vector3{0.118f * std::sin(12.1f * t), 0, depth * face};
            runner.push_back(node);
            b.Stem({anchor, node}, 0.062f, 0.044f, kRoot, Paint::Stem, 7);
            const float side = j % 2 == 0 ? -1.0f : 1.0f;
            const Vector3 shoot = node + Vector3{side * b.Random(0.297f, 0.495f), 0.237f, face * 0.047f};
            const Vector3 elbow = node + Vector3{side * 0.139f, 0.149f, face * 0.029f};
            const Vector3 curl = shoot - Vector3{side * 0.052f, 0.086f, 0};
            b.Stem({node, elbow, curl, shoot}, 0.053f, 0.017f, kRoot, Paint::Stem, 10, 0.08f);
            const Vector3 fork = elbow + Vector3{side * 0.043f, 0.178f, face * 0.009f};
            if (j < shoots)
                b.Stem({elbow, fork, anchor + Vector3{0.25f * side, 0.38f, 0}}, 0.027f, 0.007f, kRoot, Paint::Stem, 9);
            const float size = b.Random(0.058f, 0.116f);
            b.Oval(shoot, Vector3{1, 1.17f, 1} * size, 0xffa512, Paint::Fruit, 14, 0.23f);
            b.Oval(shoot + Vector3{-0.41f, 0.36f, 0.75f * face} * size, Vector3{0.23f, 0.29f, 0.19f} * size, 0xffedb5, Paint::Fruit, 8, 0.24f);
            if (j < shoots && j % 3 != 1)
            {
                const Vector3 bud = fork + Vector3{side * 0.145f, 0.13f, face * 0.032f};
                b.Stem({fork, fork + kUp * 0.106f, bud}, 0.019f, 0.009f, kRoot, Paint::Stem, 9, 0.13f);
                b.Oval(bud, {0.047f, 0.052f, 0.047f}, 0xffbd36, Paint::Fruit, 12, 0.24f);
            }
        }
        b.Stem(runner, 0.088f, 0.029f, kRoot, Paint::Stem, 12);
        for (float side : {-1.0f, 1.0f})
        {
            const Vector3 heel{side * 0.281f, 0.116f, face * 0.427f};
            const Vector3 foot{side * 0.649f, 0, face * 0.253f};
            b.Stem({runner[1], heel, foot}, 0.066f, 0.008f, kRoot, Paint::Stem, 11);
            b.Stem({heel, heel + Vector3{side * 0.098f, -0.068f, face * 0.096f},
                    foot + Vector3{0.149f * side, 0, face * 0.209f}}, 0.034f, 0.004f, kRoot, Paint::Stem, 10);
        }
    }
}

void WoodlandIvy(PlantBuilder& b)
{
    // Mature shoots cross on the front of the snag. One younger runner
    // breaks free near the fork and hangs under its own weight.
    const float lean = b.Random(-0.087f, 0.091f);
    const auto at = [lean](float x, float y, float z) { return Vector3{x + lean * y, y, z}; };
    const auto fork = at(0.52f, 1.91f, 0);
    b.IvySupport({{}, at(0.17f, 0.92f, 0), at(0.36f, 1.54f, 0.08f), fork, at(0.94f, 2.32f, 0),
                  at(1.34f, 2.72f, 0.08f)});
    b.Stem({fork, at(1.11f, 2.16f, 0.07f), at(1.55f, 2.42f, 0)}, 0.144f, 0.019f, 0x915c35);
    const auto base = at(-0.23f, 0.37f, -0.31f);
    const auto knee = at(0.51f, 0.94f, -0.38f);
    const auto crook = at(0.41f, 0.52f, -0.35f);
    const auto toe = at(1.02f, 0.09f, -0.26f);
    const auto elbow = at(0.047f, 1.64f, -0.31f);
    const auto neck = at(0.21f, 1.97f, 0.04f);
    const auto crest = at(0.52f, 2.48f, -0.15f);
    const auto shoulder = at(0.29f, 2.26f, 0.03f);
    b.Stem({at(-0.27f, 0, -0.25f), base, at(0.11f, 0.66f, -0.38f),
            at(0.39f, 0.80f, -0.39f), knee, at(0.47f, 1.12f, -0.41f), at(0.25f, 1.37f, -0.40f),
            at(0.083f, 1.53f, -0.36f), elbow, at(0.093f, 1.80f, -0.16f), neck,
            shoulder, crest, at(0.73f, 2.42f, 0.01f), at(0.94f, 2.32f, 0)},
           0.068f, 0.021f, 0xab7139, Paint::Stem, 14);
    b.Stem({knee, at(0.43f, 0.75f, -0.39f), crook, at(0.91f, 0.35f, -0.34f),
            toe}, 0.047f, 0.026f, 0x9a6c38, Paint::Stem, 11);
    const auto low = at(-0.18f, 0.88f, -0.26f);
    const auto middle = at(0.23f, 1.31f, -0.28f);
    const auto high = at(0.68f, 1.69f, -0.21f);
    b.Stem({at(-0.17f, 0, 0.03f), at(-0.26f, 0.52f, -0.23f), low, middle, high, at(0.91f, 2.12f, 0.09f)},
           0.056f, 0.024f, 0xb28245, Paint::Stem, 13);
    const auto reach = at(1.25f, 1.57f, -0.18f);
    const auto drop = at(1.19f, 1.17f, -0.25f);
    const auto hook = at(1.61f, 0.74f, -0.31f);
    std::vector<Vector3> runner{at(0.75f, 2.1f, 0), at(1.07f, 1.95f, -0.09f), reach, drop,
                                at(1.26f, 0.91f, -0.29f), at(1.43f, 0.78f, -0.31f), hook};
    for (int i = 1; i <= 20; ++i)
    {
        const float t = i / 20.0f;
        const float angle = t * kTurn * 0.97f;
        const float radius = 0.132f - 0.111f * t;
        runner.push_back(at(1.61f + radius * std::sin(angle), 0.872f - radius * std::cos(angle), -0.31f + 0.07f * t));
    }
    b.Stem(runner, 0.019f, 0.005f, 0x899133, Paint::Stem, 9);
    const float scale = std::clamp(0.78f + 0.26f * b.Density, 0.71f, 1.22f);
    const auto sprout = [&](Vector3 from, Vector3 stem, float dx, float dy, float width, uint32_t color)
    {
        const auto bend = (from + stem) * 0.5f + kUp * b.Random(0.023f, 0.067f);
        b.Stem({from, bend, stem}, 0.014f, 0.007f, 0x849331, Paint::Stem, 9);
        const float size = scale * b.Random(0.89f, 1.09f);
        const auto tip = stem + Vector3{dx + dy * b.Random(-0.16f, 0.16f), dy, b.Random(-0.117f, 0.05f)} * size;
        b.IvyBlade(stem, tip, width * size, color, b.Random(-0.54f, 0.5f));
    };
    constexpr uint32_t light = 0xfcf058, lime = 0xd4e34c, green = 0x95bd46, shade = 0x6a9949;
    sprout(base, at(-0.45f, 0.40f, -0.44f), -0.19f, -0.32f, 0.22f, green);
    sprout(low, at(-0.27f, 0.88f, -0.46f), -0.17f, -0.31f, 0.21f, lime);
    sprout(crook, at(0.52f, 0.60f, -0.49f), 0.11f, -0.45f, 0.31f, green);
    sprout(elbow, at(-0.13f, 1.42f, -0.46f), -0.18f, -0.31f, 0.184f, green);
    sprout(high, at(0.86f, 1.73f, -0.32f), 0.16f, -0.28f, 0.17f, shade);
    sprout(high, at(0.71f, 1.67f, -0.41f), 0.02f, -0.32f, 0.19f, green);
    sprout(middle, at(0.47f, 1.76f, -0.53f), -0.20f, -0.36f, 0.28f, lime);
    sprout(shoulder, at(-0.05f, 2.18f, -0.38f), -0.18f, -0.45f, 0.31f, light);
    sprout(crest, at(0.51f, 2.36f, -0.39f), -0.15f, -0.34f, 0.25f, lime);
    sprout(crest, at(0.69f, 2.59f, -0.45f), 0.16f, -0.24f, 0.19f, green);
    sprout(reach, at(1.32f, 1.56f, -0.22f), 0.06f, -0.18f, 0.123f, lime);
    sprout(drop, at(1.16f, 1.23f, -0.30f), -0.12f, -0.16f, 0.13f, light);
    sprout(hook, at(1.68f, 0.70f, -0.33f), 0.02f, -0.16f, 0.09f, lime);
    if (b.Density > 0.46f)
    {
        sprout(toe, at(1.14f, 0.38f, -0.32f), 0.18f, -0.19f, 0.15f, shade);
        sprout(crest, at(0.26f, 2.56f, -0.32f), -0.26f, -0.18f, 0.19f, light);
        sprout(knee, at(0.6f, 0.89f, -0.32f), 0.2f, -0.19f, 0.15f, shade);
    }
    if (b.Density > 0.83f)
        sprout(base, at(-0.29f, 0.17f, -0.39f), -0.08f, -0.17f, 0.14f, lime);
}

void Climber(PlantBuilder& b, Vine form)
{
    const bool frost = form == Vine::Winter;
    const bool fern = form == Vine::Monstera;
    const bool flame = form == Vine::Flame;
    const bool pea = form == Vine::Pea;
    const bool paired = flame || form == Vine::Glory || form == Vine::Moon;
    const bool trumpet = form == Vine::Trumpet;
    const float lean = frost || fern ? 0.841f : paired ? 1.013f : 1.263f;
    const float radius = pea ? 0.174f : flame ? 0.137f : fern ? 0.317f : 0.275f;
    const uint32_t stem = frost ? 0xaf2d47 : fern ? 0xa56834 : 0x78972b;
    const uint32_t wood = frost ? 0xffe6c6 : form == Vine::Moon || form == Vine::Glory || pea ? 0xc6aa88 : 0x925930;
    const Paint bark = frost ? Paint::Birch : Paint::Bark;
    auto branch = [&](float t)
    {
        const float wave = std::sin(kTurn * t);
        return Vector3{lean * t - 0.086f * wave, 2.24f * t, 0.092f * wave};
    };
    const Vector3 top = branch(1);
    b.Stem({{}, branch(0.27f), branch(0.57f), branch(0.82f), top}, radius * 1.31f, radius * 0.65f, wood, bark, 12);
    for (int i = 0; i < 5; ++i)
    {
        const float a = i * kGoldenAngle;
        const Vector3 base = Radial(a, 1.54f * radius, 0);
        const Vector3 knee = branch(0.239f) + Radial(a + 0.38f, 1.18f * radius, 0);
        const Vector3 shoulder = branch(0.58f) + Radial(a + 1.09f, radius, 0);
        b.Stem({base, knee, shoulder, top}, 0.41f * radius, 0.113f * radius, wood, bark, 8);
    }
    if (frost)
        b.Oval({}, {0.41f, 0.094f, 0.32f}, kSnow, Paint::Snow);
    else
        GroundCover(b, {0, 0.024f, -0.13f}, 0.293f, 0x4c7328, 0x98b228);
    const Vector3 fork = branch(0.734f);
    b.Stem({fork, fork + Vector3{0.478f, 0.201f, 0.048f}, top + Vector3{0.382f, -0.056f, 0.082f}},
           0.095f, 0.038f, wood, bark);
    for (int i = 0; i < 7; ++i)
    {
        const Vector3 node = top + Radial(i * kGoldenAngle, radius * 0.48f, -0.063f);
        const Vector3 tip = node + Vector3{b.Random(0.06f, 0.229f), b.Random(0.094f, 0.363f), 0};
        b.Stem({node, tip}, radius * 0.31f, 0.011f, wood, bark, 5);
    }
    const int strands = fern || form == Vine::Rose ? 2 : 1;
    const int nodes = (fern ? 2 : 5) + static_cast<int>(std::round(b.Density * (fern ? 1 : paired ? 4 : 6)));
    for (int strand = 0; strand < strands; ++strand)
    {
        std::vector<Vector3> runner;
        for (int j = 0; j <= nodes * 3; ++j)
        {
            const float t = static_cast<float>(j) / (nodes * 3);
            const float angle = 2.11f * kTurn * t + strand * 2.81f - 1.56f;
            const Vector3 node = branch(t) + Radial(angle, radius * (1.59f - 0.68f * t), 0);
            runner.push_back(node);
            if (j % 3 || j == 0)
                continue;
            const float outward = strand == 0 ? -1.0f : 1.0f;
            const float side = std::cos(angle) < 0 ? -1.0f : 1.0f;
            const Vector3 shoot = fern ? Vector3{node.x + outward * 0.329f, node.y + 0.051f, -0.46f + 0.34f * node.z} :
                node + Radial(angle, b.Random(0.17f, 0.339f), 0.123f);
            const bool broad = frost || form == Vine::Glory || form == Vine::Moon;
            b.Stem({node, shoot}, 0.027f, 0.013f, stem, Paint::Stem, 6, broad || fern ? 0 : 0.4f);
            const uint32_t leaf = frost ? 0xaa2442 : j % 2 ? 0x3e8838 : 0x87b637;
            if (fern)
            {
                const float scale = b.Random(0.69f, 1.07f);
                const Vector3 tip = shoot + Vector3{outward * 0.659f, -std::min(shoot.y * 0.82f, 0.628f), -0.254f} * scale;
                b.SplitBlade(shoot, tip, 0.577f * scale, j % 2 ? 0x398242 : 0x89b320);
            }
            else
            {
                const float reach = flame ? 0.638f : frost ? 0.165f : paired ? 0.291f : 0.227f;
                const float drop = flame ? 0.197f : paired ? 0.483f : frost ? 0.426f : 0.318f;
                const Vector3 tip = shoot + Vector3{side * reach, -std::min(shoot.y, drop), -0.221f};
                const float roll = b.Random(-0.42f, 0.41f);
                const float size = pea ? 0.104f : flame ? 0.082f : frost ? 0.266f : paired ? 0.316f : 0.167f;
                if (broad)
                    b.IvyBlade(shoot, tip, size * b.Random(0.75f, 1.2f), leaf, roll);
                else
                    b.Leaf(shoot, tip, size, leaf, Paint::Leaf, flame ? 0.183f : 0.054f, roll);
                if (flame)
                    Curl(b, tip, 0.036f, 0.061f, -side, stem);
                if (pea || trumpet || form == Vine::Rose)
                    b.Leaf(shoot, shoot + Vector3{side * 0.399f, 0.013f, -0.164f}, size * 0.87f, leaf,
                           Paint::Leaf, 0.107f, -roll);
            }
            if (fern)
            {
                const Vector3 root = (node + shoot) * 0.5f;
                const float length = std::min(node.y * 0.95f, b.Random(0.46f, 1.36f));
                std::vector<Vector3> strandPath;
                for (int k = 0; k <= 13; ++k)
                {
                    const float u = k / 13.0f;
                    strandPath.push_back(root + Vector3{0.074f * std::sin(u * 8) * outward, -length * u, -0.149f * u});
                }
                b.Stem(strandPath, 0.021f, 0.004f, 0xa26433, Paint::Stem, 8, 0.46f);
            }
            else if (form == Vine::Rose && (j + strand * 6) % 12 == 0)
            {
                const Vector3 flower{shoot.x + side * 0.317f, shoot.y + 0.059f, -0.592f};
                const Vector3 elbow{flower.x - side * 0.183f, shoot.y + 0.132f, -0.357f};
                b.Stem({shoot, elbow, flower}, 0.025f, 0.013f, stem, Paint::Stem, 7, 0.24f);
                VineFlower(b, flower, form);
            }
            if (!fern && !flame && (j == 3 * (nodes - 2) || j == 9))
            {
                const float sign = (j == 9) != (strand == 1) ? 1.0f : -1.0f;
                const Vector3 bend = shoot + Vector3{0.31f * sign, 0.072f, -0.18f};
                const Vector3 end = shoot + Vector3{0.734f * sign, -std::min(0.339f, shoot.y * 0.82f), -0.27f};
                b.Stem({shoot, bend, end - Vector3{0.18f * sign, -0.027f, 0}, end}, 0.021f, 0.009f, stem, Paint::Stem, 9, 0.56f);
                const auto tip = bend + Vector3{0.16f * sign, -0.19f, -0.043f};
                if (broad)
                    b.IvyBlade(bend, tip, 0.146f, leaf, b.Random(-0.27f, 0.26f));
                else
                    b.Leaf(bend, tip, 0.104f, leaf);
                Curl(b, end, 0.076f, 0.084f, sign, stem);
            }
        }
        b.Stem(runner, fern ? 0.083f : 0.047f, 0.024f, stem, Paint::Stem, 9, 0.06f);
    }
    if (paired || trumpet || pea)
    {
        // A low right blossom balances the high left one. The supporting vine
        // still winds freely around the wood when density and seed change.
        const int flowers = paired ? 2 : 3;
        for (int i = 0; i < flowers; ++i)
        {
            const float side = i == 1 || (pea && i == 2) ? -1.0f : 1.0f;
            const float t = (i == 0 ? 0.258f : i == 1 ? 0.672f : pea ? 0.409f : 0.537f) + b.Random(-0.029f, 0.029f);
            const Vector3 base = branch(t) + Vector3{0, 0, -radius * 0.89f};
            const float spread = flame ? 0.621f : pea ? 0.874f : trumpet ? 0.412f : 0.476f;
            const Vector3 hub = base + Vector3{side * spread, 0.114f, -0.469f};
            const Vector3 bend = (base + hub) * 0.5f + kUp * 0.108f;
            b.Stem({base, bend, hub}, 0.031f, 0.016f, stem, Paint::Stem, 8, 0.22f);
            VineFlower(b, hub, form);
        }
        if (!pea)
        {
            const Vector3 base = branch(0.347f);
            const Vector3 bud = base + Vector3{-0.799f, flame ? -0.091f : 0.39f, -0.429f};
            b.Stem({base, base + Vector3{-0.571f, 0.209f, -0.21f}, bud}, 0.023f, 0.012f, stem, Paint::Stem, 9, 0.28f);
            b.Oval(bud, {0.063f, 0.167f, 0.068f}, flame ? 0xff8118 : trumpet ? 0xff5436 :
                   form == Vine::Moon ? 0xfff0ac : 0xfd629c, Paint::Petal, 10, 0.39f);
        }
    }
}

void Succulent(PlantBuilder& b, bool agave)
{
    if (!agave)
    {
        GroundCover(b, {}, 0.317f, 0x527729, 0xa2bb35);
        for (int tier = 0; tier < 4; ++tier)
        {
            const float reach = (0.734f - 0.093f * tier) * b.Shape;
            const int count = 4 + int(5 * b.Density);
            const float lift = tier == 0 ? 0.073f : 0.211f + 0.218f * tier;
            for (int i = 0; i < count; ++i)
            {
                const float a = i * kTurn / count + 1.62f * tier;
                const Vector3 root = Radial(a, 0.063f, tier * 0.018f);
                const Vector3 tip = Radial(a, reach, lift + b.Random(-0.053f, 0.156f));
                const float bow = 0.197f + 0.072f * tier;
                const float roll = b.Random(-0.79f, 0.75f);
                const uint32_t color = tier == 0 ? 0x50842a : i % 2 ? 0xb01738 : 0xef423c;
                b.Leaf(root, tip, 0.152f, color, Paint::Leaf, bow, roll);
                b.Leaf(root, tip, 0.014f, tier ? 0xffb338 : 0xc7d34e, Paint::Stem, bow + 0.039f, roll);
            }
        }
        return;
    }
    for (int tier = 0; tier < 4; ++tier)
    {
        const float reach = (0.68f - 0.134f * tier) * b.Shape;
        const int leaves = 4 + static_cast<int>(7 * b.Density);
        for (int i = 0; i < leaves; ++i)
        {
            const float angle = i * kTurn / leaves + 1.94f * tier;
            const Vector3 tip = Radial(angle, reach, 0.064f + 0.19f * tier + b.Random(-0.034f, 0.091f));
            const float roll = b.Random(-0.94f, 0.97f);
            b.Leaf({}, tip, 0.127f, 0x548987, Paint::Leaf, -0.025f, roll);
            b.Leaf({}, tip, 0.018f, 0xdbdf7b, Paint::Stem, -0.025f + 0.021f, roll);
            b.Stem({tip * 0.96f, tip * 1.04f}, 0.011f, 0.001f, 0x98432e, Paint::Stem, 5, 0.76f);
        }
    }
}

void Spines(PlantBuilder& b, Vector3 hub, Vector3 dimensions, int rows)
{
    for (int j = 1; j <= rows; ++j)
    {
        const float angle = j * kTurn / (2 * (rows + 1));
        for (int i = 0; i < 8; ++i)
        {
            const float yaw = i * kTurn / 8;
            const Vector3 offset = Radial(yaw, std::sin(angle) * 1.06f, std::cos(angle));
            const Vector3 node = hub + Vector3{dimensions.x * offset.x, dimensions.y * offset.y, dimensions.z * offset.z};
            for (float rise : {-0.33f, 0.17f, 0.72f})
            {
                const Vector3 tip = node + (offset + kUp * rise) * (0.19f * dimensions.y);
                b.Leaf(node, tip, dimensions.y * 0.034f, 0xffdd54, Paint::Grass);
            }
        }
    }
}

void Cacti(PlantBuilder& b, bool pear)
{
    const int count = 2 + static_cast<int>(b.Density * (pear ? 5 : 1));
    for (int i = 0; i < 10; ++i)
        b.Crag(Radial(i * kGoldenAngle, b.Random(0.24f, 0.47f), 0), {0.128f, 0.083f, 0.105f}, i % 2 ? 0xdb864e : 0xb15b30);
    Grass(b, {-0.21f, 0, -0.2f}, 0.23f, 0xefbd4f, 0xb1893a);
    Grass(b, {0.28f, 0, -0.17f}, 0.17f, 0xefbd4f, 0xb1893a);
    for (int i = 0; i < count; ++i)
    {
        const float angle = i * kGoldenAngle - 0.38f;
        const float size = i == 0 ? 0.38f : b.Random(0.21f, 0.29f);
        const Vector3 node = Radial(angle, i == 0 ? 0 : pear ? 0.29f : 0.52f, size + (pear && i > 0 ? b.Random(0, 0.64f) : 0));
        const Vector3 extent = Vector3{pear ? 0.68f : 0.91f, 1, pear ? 0.29f : 0.91f} * size;
        if (pear && i > 0)
            b.Stem({{0, 0.32f, 0}, node}, 0.096f, 0.046f, 0x538932, Paint::Cactus, 8);
        b.Oval(node, extent, pear ? 0x679f4b : 0x729030, Paint::Cactus, 24);
        Spines(b, node, extent, pear ? 3 : 8);
        const Vector3 bud = node + kUp * size;
        if (pear && i % 2 != 0)
            b.Oval(bud, {0.067f, 0.116f, 0.064f}, 0xe52536, Paint::Fruit, 8, 0.21f);
        else
            b.Flower(bud, size * 0.46f, 0xffde28, 9, 0xf49e1c);
    }
}

void JuniperSpray(PlantBuilder& b, Vector3 start, Vector3 tip, bool berries)
{
    const Vector3 axis = (tip - start).NormalizeOr(kUp);
    const Vector3 across = Vector3::Cross(axis, {0, 0, 1}).NormalizeOr({1, 0, 0});
    const Vector3 normal = Vector3::Cross(axis, across);
    b.Stem({start, tip}, 0.021f, 0.004f, 0x68442d, Paint::Bark, 6, 0.24f);
    const int count = 14 + int(22 * b.Density);
    for (int j = 0; j < count; ++j)
    {
        const float t = float(j) / count;
        const float angle = j * kGoldenAngle;
        const Vector3 node = start + (tip - start) * t;
        const Vector3 out = across * std::cos(angle) + normal * std::sin(angle);
        const float scale = b.Random(0.103f, 0.152f) * (1 - 0.41f * t);
        const Vector3 end = node + (axis * 0.89f + out) * scale;
        b.Leaf(node, end, scale * 0.127f, j % 3 ? 0x24605b : 0x58978a, Paint::Pine, 0.013f);
    }
    if (berries)
    {
        const Vector3 hub = start + (tip - start) * 0.53f + Vector3{0, 0.041f, -0.084f};
        for (int i = 0; i < 3; ++i)
            b.Oval(hub + Radial(i * kGoldenAngle, 0.044f, 0.023f * i), {0.042f, 0.045f, 0.043f}, 0x4365a1, Paint::Fruit, 9, 0.26f);
    }
}

void DwarfJuniper(PlantBuilder& b)
{
    for (int i = 0; i < 10; ++i)
    {
        const Vector3 mound = Radial(i * kGoldenAngle, b.Random(0.17f, 0.469f), 0.031f);
        b.Oval(mound, {0.214f, b.Random(0.081f, 0.167f), 0.201f}, kSnow, Paint::Snow, 12);
    }
    const Vector3 tips[] = {{0.23f, 0.766f, 0.18f}, {-0.45f, 0.578f, 0.031f}, {0.689f, 0.604f, 0.01f},
                            {-0.684f, 0.386f, -0.173f}, {0.631f, 0.277f, -0.297f}, {-0.368f, 0.287f, -0.382f}};
    int tier = 0;
    for (const Vector3& tip : tips)
    {
        const float side = tip.x < 0 ? -1.0f : 1.0f;
        const Vector3 elbow{tip.x * 0.52f, tip.y * 0.501f, tip.z * 0.6f};
        JuniperSpray(b, elbow * 0.3f, elbow, tier % 2 == 0);
        b.Stem({{}, elbow, tip}, 0.061f, 0.01f, 0x78502f, Paint::Bark, 8);
        for (int j = 0; j < 5; ++j)
        {
            const float t = j / 5.0f;
            const Vector3 start = elbow + (tip - elbow) * t;
            const float reach = (1 - t * 0.46f) * b.Random(0.15f, 0.278f);
            const Vector3 end = start + Radial(0.46f + j * kGoldenAngle, reach, reach * 0.52f) + Vector3{side * 0.11f, 0, 0};
            JuniperSpray(b, start, end, j == 2);
        }
        JuniperSpray(b, elbow, tip, false);
        if (tier++ > 0)
        {
            const Vector3 drift = elbow + Vector3{0.063f * side, 0.144f, -0.09f};
            b.Oval(drift, {0.154f, 0.063f, 0.118f}, kSnow, Paint::Snow, 12);
            b.Oval(drift + Vector3{0.114f * side, -0.028f, 0.018f}, {0.107f, 0.049f, 0.096f}, kSnow, Paint::Snow, 10);
        }
    }
}

void IcePlant(PlantBuilder& b)
{
    GroundCover(b, {-0.219f, 0.036f, 0}, 0.302f, 0x568129, 0xb7bf38);
    const int count = 5 + int(5 * b.Density);
    for (int i = 0; i < count; ++i)
    {
        const float angle = kGoldenAngle * i;
        const Vector3 base = Radial(angle, 0.244f, 0.012f);
        const float lift = i == 0 ? 0.708f : std::max(0.106f, 0.318f + 0.291f * std::cos(angle));
        const Vector3 tip = Radial(angle, i == 0 ? 0.352f : 0.644f, lift);
        const Vector3 elbow = (base + tip) * 0.5f + Vector3{-0.132f, 0.043f, 0};
        b.Stem({base, elbow, tip}, 0.043f, 0.017f, 0xbc5543, Paint::Stem, 8, 0.24f);
        for (int j = 1; j <= 7; ++j)
        {
            const float t = float(j) / 7;
            const Vector3 node = t < 0.5f ? base + (elbow - base) * (2 * t) : elbow + (tip - elbow) * (2 * t - 1);
            for (float sign : {-1.0f, 1.0f})
            {
                const Vector3 end = node + Radial(angle + sign * 0.876f, 0.183f, b.Random(0.104f, 0.241f));
                b.Leaf(node, end, 0.061f, j % 3 ? 0x7fa338 : 0xb1c434, Paint::Leaf, -0.042f);
                b.Leaf(node + (end - node) * 0.81f, end, 0.018f, 0xe66653, Paint::Leaf);
            }
        }
        if (i % 2 == 0)
        {
            const Vector3 bloom = tip + Vector3{0, 0.117f, -0.091f};
            b.Stem({tip, bloom}, 0.016f, 0.011f, 0xad4c42, Paint::Stem, 6, 0.38f);
            b.Flower(bloom, 0.169f, 0xff4c99, 22);
            b.Flower(bloom + Vector3{0, 0, -0.012f}, 0.118f, 0xff8eb4, 17);
        }
    }
}

void ShrubPatch(PlantBuilder& b, bool spiny)
{
    GroundCover(b, {}, 0.34f, 0x698731, 0xb6b738);
    const int count = 3 + static_cast<int>(6 * b.Density);
    for (int i = 0; i < count; ++i)
    {
        const float angle = i * kGoldenAngle;
        const float reach = spiny ? b.Random(0.193f, 0.554f) : b.Random(0.196f, 0.689f);
        const float height = spiny ? b.Random(0.37f, 1.01f) : 1 - reach * 0.97f + b.Random(-0.09f, 0.05f);
        std::vector<Vector3> path{{}};
        for (int j = 1; j <= 7; ++j)
        {
            const float t = j / 7.0f;
            const Vector3 node = Radial(angle + 0.22f * std::sin(t * kTurn), reach * (spiny ? std::min(t * 2, 1.0f) : t), height * t);
            path.push_back(node);
            if (spiny)
            {
                for (int thorn = 0; thorn < 4; ++thorn)
                    b.Stem({node, node + Radial(thorn * kTurn / 4, 0.14f, 0.06f)}, 0.021f, 0.002f, 0xdb813f, Paint::Stem, 5, 0.15f);
            }
            else
            {
                const float a = angle + (j % 2 ? 0.84f : -0.84f);
                const Vector3 fork = node + Radial(a, 0.077f, 0.081f);
                b.Stem({node, fork}, 0.016f, 0.027f, 0x8ca62c, Paint::Stem, 8, 0.31f);
                for (float sign : {-1.0f, 1.0f})
                {
                    const Vector3 end = fork + Radial(a + sign * 1.39f, 0.046f, b.Random(0.047f, 0.094f));
                    b.Stem({fork, end}, 0.014f, 0.022f, 0xb6c23a, Paint::Stem, 7, 0.31f);
                    b.Oval(end, {0.024f, 0.053f, 0.024f}, j > 4 || i % 4 == 2 ? 0xff4b3b : 0xd4ce36, Paint::Fruit, 8, 0.35f);
                }
            }
        }
        b.Stem(path, spiny ? 0.097f : 0.031f, spiny ? 0.067f : 0.016f, 0x679f43, spiny ? Paint::Cactus : Paint::Stem, spiny ? 6 : 9);
        if (spiny)
            for (int bud = 0; bud < 5; ++bud)
                b.Flower(path.back() + Radial(bud * kGoldenAngle, 0.061f, 0.043f), 0.054f, 0xffdb21);
    }
}

void Seedling(PlantBuilder& b)
{
    const Vector3 ankle{0.12f, 0.39f, 0};
    const Vector3 joint{0.047f, 0.79f, 0};
    const Vector3 toe{-0.602f, 0.049f, 0.031f};
    const Vector3 heel{-0.468f, 0.113f, 0.024f};
    b.Stem({toe, heel}, 0.027f, 0.094f, 0xb6652f, Paint::Stem, 14);
    b.Stem({heel, {-0.304f, 0.186f, 0.021f}, ankle}, 0.094f, 0.037f, 0xacc332, Paint::Stem, 14);
    b.Stem({ankle, {0.102f, 0.561f, 0}, joint}, 0.048f, 0.018f, 0x995031, Paint::Stem);
    const int roots = 3 + static_cast<int>(3 * b.Density);
    for (int i = 0; i < roots; ++i)
    {
        const float angle = kTurn * i / roots + b.Random(-0.15f, 0.15f);
        const float length = b.Random(0.223f, 0.367f);
        b.Stem({ankle, ankle + Radial(angle, length * 0.42f, -0.084f),
                ankle + Radial(angle + 0.14f, length * 0.83f, -0.211f), ankle + Radial(angle, length, -ankle.y)},
               0.041f, 0.009f, 0xa0602e);
    }
    for (float side : {-1.0f, 1.0f})
    {
        const Vector3 start = joint + Vector3{side * 0.058f, 0.093f, 0};
        const Vector3 tip = start + Vector3{side * 0.418f, side > 0 ? 0.35f : 0.27f, side * 0.084f};
        b.Stem({joint, start, (tip + start) * 0.5f + Vector3{0, 0.049f, -0.024f}},
               0.018f, 0.003f, 0xaacc35, Paint::Stem, 8, 0.36f);
        b.Leaf(start, tip, b.Random(0.142f, 0.158f), side > 0 ? 0x9cca39 : 0x689622, Paint::Leaf, 0.052f);
    }
}

void BambooShoots(PlantBuilder& b)
{
    GroundCover(b, {}, 0.38f, 0x9c6a37, 0xe7bd66);
    const int count = 2 + static_cast<int>(1.6f * b.Density);
    for (int i = 0; i < count; ++i)
    {
        const Vector3 base = Radial(i * kGoldenAngle, i == 0 ? 0 : 0.429f, 0);
        const float size = i == 0 ? 1 : b.Random(0.43f, 0.689f);
        const Vector3 axis = Radial(i * kGoldenAngle, -0.159f, 1) * size;
        b.Stem({base, base + axis}, 0.279f * size, 0.018f * size, 0xe7be68, Paint::Stem);
        for (int j = 0; j < 16; ++j)
        {
            const float t = j / 17.0f;
            const Vector3 node = base + axis * t;
            const float yaw = kGoldenAngle * j;
            const float radius = size * (0.29f - t * 0.269f);
            const Vector3 start = node + Radial(yaw, radius, 0);
            const Vector3 end = node + Radial(yaw + 0.443f, radius * 0.676f, (0.423f - t * 0.167f) * size);
            b.Leaf(start, end, size * (0.231f - 0.199f * t), j > 12 ? 0x98b621 : j % 2 ? 0x9b5266 : 0xeeb370,
                   Paint::Leaf, 0.04f, yaw);
            b.Stem({start, end}, 0.009f * size, 0.002f * size, 0xffca70, Paint::Stem, 5, 0.16f);
        }
    }
}

enum class GrassForm { Snowdrop, Iris, Marram, Thrift, Savanna, Cattail };

void Sedge(PlantBuilder& b, GrassForm form)
{
    const bool warm = form == GrassForm::Savanna;
    const bool wind = warm || form == GrassForm::Marram;
    const bool cold = form == GrassForm::Snowdrop;
    const bool iris = form == GrassForm::Iris;
    const bool tuft = form == GrassForm::Thrift;
    const uint32_t color = warm ? 0xe8a438 : cold ? 0x678836 : 0x89ae36;
    const uint32_t light = warm ? 0xffcf61 : cold ? 0x97ba3a : 0xbdd242;
    if (cold)
    {
        for (int i = 0; i < 13; ++i)
        {
            const float size = b.Random(0.112f, 0.233f);
            b.Oval(Radial(i * kGoldenAngle, b.Random(0.089f, 0.428f), 0.019f),
                   Vector3{1.25f, 0.48f, 0.97f} * size, kSnow, Paint::Snow, 13);
        }
    }
    else
        GroundCover(b, {}, 0.32f, warm ? 0xa06a34 : 0x68852a, light);
    const int blades = static_cast<int>(b.Density * (wind ? 97 : cold ? 14 : 49));
    for (int i = 0; i < blades; ++i)
    {
        const float angle = i * kGoldenAngle;
        const Vector3 node = Radial(angle, b.Random(0.028f, cold ? 0.146f : 0.244f), 0);
        const float length = tuft ? 0.51f : cold ? 0.57f : 1.03f;
        const float opening = b.Random(0.05f, 1.0f);
        const float span = length * (0.167f + 0.79f * opening);
        const float high = length * (1.116f - 0.651f * opening) * b.Random(0.834f, 1.14f);
        const Vector3 spread = Radial(angle, span, 0) + Vector3{wind ? 0.47f : 0, 0, 0};
        const float width = cold ? 0.043f : wind ? 0.023f : 0.036f;
        // One continuous tapered blade. The parabola reaches its crest at
        // high, then falls by a fraction proportional to the opening angle.
        const int steps = 8 + int(18 * b.Detail);
        const float bend = 1 + std::sqrt(0.83f * opening);
        std::vector<Vector3> blade;
        blade.reserve(steps + 1);
        for (int j = 0; j <= steps; ++j)
        {
            const float t = float(j) / steps;
            const float u = t * bend;
            blade.push_back(node + spread * (t * (0.319f + 0.681f * t)) + kUp * (high * u * (2 - u)));
        }
        b.Stem(blade, width, 0.0007f, i % 3 ? color : light, Paint::Grass, 5, 0.67f);
    }
    const int count = 2 + static_cast<int>(std::round(b.Density * (cold || iris ? 1 : wind ? 4 : 5)));
    for (int i = 0; i < count; ++i)
    {
        const float angle = i * kGoldenAngle;
        if (cold)
        {
            const float h = (i == 0 ? 1.05f : i == 1 ? 0.92f : 0.754f) * b.Random(0.93f, 1.06f);
            const float reach = (i % 2 ? -1.0f : 1.0f) * (i == 0 ? 0.211f : i <= 2 ? 0.55f : 0.319f);
            const Vector3 foot = Radial(angle, 0.066f, 0);
            std::vector<Vector3> stem;
            for (int j = 0; j <= 24; ++j)
            {
                const float t = j / 24.0f;
                const float rise = t * (2.617f - 1.734f * t);
                stem.push_back(foot + Vector3{reach * t * t, h * rise, -0.189f * t});
            }
            const Vector3 bloom = stem.back();
            b.Stem(stem, 0.019f, 0.009f, color, Paint::Stem, 10, 0.38f);
            b.Oval(bloom, {0.028f, 0.039f, 0.031f}, 0x99a820, Paint::Stem, 10, 0.41f);
            const Vector3 heart = bloom + Vector3{0, -0.114f, -0.042f};
            b.Oval(heart, {0.037f, 0.062f, 0.035f}, 0xffc235, Paint::Fruit, 10, 0.62f);
            for (int k = 0; k < 6; ++k)
            {
                const Vector3 tip = bloom + Radial(k * kTurn / 6, 0.157f, k % 2 ? -0.142f : -0.211f);
                b.Leaf(bloom, tip, 0.058f, k % 2 ? 0xe9e9ff : 0xfffef3, Paint::Petal, 0.026f, k * 0.16f);
            }
            continue;
        }
        const float height = iris ? (i == 0 ? 1.23f : 0.968f) : (tuft ? 0.89f : 1.158f) * b.Random(0.631f, 1.089f);
        const Vector3 base = Radial(angle, 0.133f, 0);
        const float fan = i % 2 ? -1.0f : 1.0f;
        const float lean = iris ? (i == 0 ? 0.0f : 0.49f * fan) : wind ? b.Random(0.31f, 1.02f) :
                           fan * b.Random(0.083f, tuft ? 0.505f : 0.516f);
        const Vector3 hub{lean, height, std::sin(angle) * 0.211f};
        const Vector3 middle = base + (hub - base) * 0.39f + kUp * (0.283f * height);
        b.Stem({base, middle, hub}, 0.013f, 0.007f, color, Paint::Stem, 10, 0.38f);
        if (iris)
        {
            Rosette(b, hub, 0.246f, -0.116f, 0.096f, 0.092f, 5, 0x562b91, 0x8255df, Paint::Petal);
            Rosette(b, hub, 0.142f, 0.196f, -0.014f, 0.082f, 4, 0x6731bb, 0xb289e6, Paint::Petal);
            b.Flower(hub + Vector3{0, 0.026f, -0.08f}, 0.038f, 0xffd322);
        }
        else if (tuft)
        {
            for (int j = 0; j < 14; ++j)
                b.Flower(hub + Radial(j * kGoldenAngle, 0.081f, j * 0.005f), 0.041f, j % 2 ? 0xff87a8 : 0xf55c8e);
        }
        else if (wind)
        {
            const Vector3 axis{0.39f, b.Random(-0.019f, 0.178f), -0.051f};
            b.Stem({hub, hub + axis}, 0.009f, 0.001f, 0xe39c37, Paint::Stem, 5, 0.61f);
            for (int j = 0; j < 23; ++j)
            {
                const Vector3 node = hub + axis * (j / 23.0f);
                const Vector3 end = node + Vector3{0.13f, 0.067f, 0} + Radial(j * kGoldenAngle, 0.017f, j % 2 ? -0.058f : 0.056f);
                b.Leaf(node, end, 0.018f, j % 3 ? 0xf7c66e : 0xffeca7, Paint::Grass);
            }
        }
        else
        {
            const Vector3 reed{lean * 0.24f, 0.41f, hub.z * 0.18f};
            b.Stem({hub, hub + reed}, 0.013f, 0.005f, 0xb59258, Paint::Stem, 6, 0.53f);
            b.Stem({hub, hub + reed * 0.697f}, 0.052f, 0.046f, 0x994922, Paint::Fruit, 14, 0.53f);
            for (float end : {0.0f, 0.697f})
                b.Oval(hub + reed * end, {0.051f, 0.063f, 0.051f}, 0x994922, Paint::Fruit, 12, 0.53f);
        }
    }
}

void Sorrel(PlantBuilder& b)
{
    GroundCover(b, {}, 0.343f, 0x7d712c, 0xc98e39);
    const int count = 3 + static_cast<int>(10 * b.Density);
    for (int i = 0; i < count; ++i)
    {
        const float angle = i * kGoldenAngle;
        const float height = b.Random(0.141f, 0.388f) + 0.11f * std::sin(angle);
        const Vector3 end = Radial(angle, b.Random(0.154f, 0.394f), height + 0.058f);
        b.Stem({{}, end}, 0.012f, 0.007f, 0x719725, Paint::Stem, 6, 0.26f);
        for (int j = 0; j < 3; ++j)
        {
            const float yaw = angle + j * kTurn / 3;
            for (float side : {-0.21f, 0.21f})
            {
                const Vector3 tip = end + Radial(yaw + side, 0.194f, 0.037f + 0.106f * std::sin(yaw));
                b.Leaf(end, tip, 0.068f, i % 2 ? 0x91bb24 : 0xb5ce32, Paint::Petal, 0.031f, side);
            }
        }
        if (i % 4 == 0)
        {
            const Vector3 bloom = Radial(angle, 0.221f, b.Random(0.709f, 0.898f));
            b.Stem({end, (end + bloom) * 0.5f + Vector3{-0.05f, 0.06f, 0}, bloom},
                   0.009f, 0.004f, 0xdf6a72, Paint::Stem, 6, 0.44f);
            b.Flower(bloom, 0.071f, 0xff86ad, 5, 0xf6c244);
            b.Oval(bloom + Vector3{0.041f, 0, 0.012f}, {0.037f, 0.052f, 0.033f}, 0xffbdd3, Paint::Petal, 9, 0.54f);
        }
    }
}

void LilyPads(PlantBuilder& b)
{
    const Vector3 collar{0, 0.672f, 0};
    const int count = 4 + static_cast<int>(b.Density * 4);
    for (int i = 0; i < count; ++i)
    {
        const float angle = i * kGoldenAngle;
        const float radius = b.Random(0.264f, 0.358f);
        const float pitch = b.Random(0.173f, 0.313f);
        const Vector3 node = collar + Radial(angle, 0.347f, 0.136f * std::sin(angle));
        b.Stem({collar, node}, 0.024f, 0.017f, 0xa66438, Paint::Stem, 7);
        b.Cap(node, {radius, 0.036f, 0.917f * radius}, i % 3 ? 0x40895d : 0x6da343, 0xb7644f,
              Paint::Leaf, 0.019f, pitch);
        for (int j = 0; j < 18; ++j)
        {
            const float a = j * kTurn / 18;
            const Vector3 edge{radius * std::cos(a), radius * pitch * std::sin(a), 0.917f * radius * std::sin(a)};
            b.Stem({node + kUp * 0.039f, node + edge * 0.71f + kUp * 0.029f, node + edge * 0.97f + kUp * 0.009f},
                   0.004f, 0.001f, 0xb4db6a, Paint::Stem, 5, 0.12f);
        }
    }
    // The small lateral roots leave the parent in alternate directions along the hanging arcs.
    for (int i = 0; i < 16; ++i)
    {
        const float angle = i * kGoldenAngle;
        const float reach = b.Random(0.176f, 0.464f);
        const float depth = b.Random(0.461f, 0.661f);
        std::vector<Vector3> roots{collar};
        for (int j = 1; j <= 8; ++j)
        {
            const float t = float(j) / 8;
            const float drift = 0.33f * std::sin(12 * t + angle);
            const Vector3 node = collar + Radial(angle + drift, reach * t, -depth * t);
            roots.push_back(node);
            if (j % 2)
            {
                const float side = j % 4 == 1 ? -1.0f : 1.0f;
                const Vector3 fork = node + Radial(angle + side, 0.064f, -0.052f);
                const Vector3 tip = fork + Radial(angle + 1.72f * side, 0.077f, -std::min(fork.y, 0.073f));
                b.Stem({node, fork, tip}, 0.007f, 0.001f, 0xe7a25b, Paint::Stem, 6, 0.28f);
            }
        }
        b.Stem(roots, 0.026f, 0.003f, i % 2 ? 0xe2934c : 0xba6a31, Paint::Stem, 7, 0.21f);
    }
    const Vector3 blossom = collar + Vector3{0, 0.151f, -0.238f};
    b.Stem({collar, blossom}, 0.071f, 0.051f, 0x618b30, Paint::Stem);
    Rosette(b, blossom, 0.338f, 0.114f, -0.024f, 0.089f, 16, 0xe4b5c3, 0xfff1de, Paint::Petal);
    Rosette(b, blossom, 0.281f, 0.237f, -0.049f, 0.087f, 11, 0xffe6ce, 0xfffcf4, Paint::Petal);
    Rosette(b, blossom, 0.117f, 0.148f, 0, 0.021f, 27, 0xf5971e, 0xffc724, Paint::Petal);
}
} // namespace

void PlantBuilder::IvySupport(const std::vector<Vector3>& path)
{
    if (path.size() < 2)
        return;
    auto& vertices = m_Asset.Wood.Vertices;
    const auto first = vertices.size();
    Stem(path, 0.37f, 0.131f, 0x886141, Paint::Bark, 23);
    // Fracture the wood along the grain. Use the same spatial displacement
    // on the side chart and end disk, including all duplicated seam points.
    const auto tip = path.back();
    const auto axis = (tip - path[path.size() - 2]).NormalizeOr(kUp);
    const auto across = Vector3::Cross(axis, {0, 0, 1}).NormalizeOr({1, 0, 0});
    for (size_t i = first; i < vertices.size(); ++i)
    {
        auto& vertex = vertices[i];
        auto& p = vertex.Position;
        const Vector3 local{p[0] / m_Spread, p[1] / m_Size, p[2] / m_Size};
        const auto delta = local - tip;
        const float fade = std::clamp(1 + 2.5f * Vector3::Dot(delta, axis), 0.0f, 1.0f);
        if (fade == 0)
            continue;
        const float x = Vector3::Dot(delta, across);
        constexpr float depth = 0.044f;
        const float split = depth * std::sin(83 * x) + 0.027f * std::cos(48 * x);
        const float distance = split * fade * fade;
        p[0] += axis.x * distance * m_Spread;
        p[1] += axis.y * distance * m_Size;
        p[2] += axis.z * distance * m_Size;
        const float slope = depth * 83 * std::cos(83 * x) - 0.027f * 48 * std::sin(48 * x);
        const auto gradient = across * (slope * fade * fade) + axis * (5 * fade * split);
        auto& n = vertex.Normal;
        const Vector3 normal{n[0] * m_Spread / m_Size, n[1], n[2]};
        auto adjusted = normal - gradient * (Vector3::Dot(normal, axis) / (1 + Vector3::Dot(gradient, axis)));
        adjusted.x *= m_Size / m_Spread;
        adjusted = adjusted.NormalizeOr(axis);
        for (int j = 0; j < 3; ++j)
            n[j] = adjusted[j];
    }
}

void PlantBuilder::SplitBlade(Vector3 stem, Vector3 tip, float halfWidth, uint32_t color)
{
    Begin(Paint::Leaf, color);
    ++m_Asset.Stats.Leaves;
    const auto along = (tip - stem).NormalizeOr({0, -1, 0});
    const auto across = Vector3::Cross(along, {0, 0, -1}).NormalizeOr({1, 0, 0});
    const auto face = Vector3::Cross(across, along);
    auto& mesh = m_Asset.Foliage;
    const auto tint = m_Color;
    const float phase = kTurn * m_Phase;
    const int steps = 3 + static_cast<int>(Detail * 6);
    const int half = 4 + static_cast<int>(Detail * 9);
    const int rows = 5 * steps;
    // Keep a single continuous midrib. Open the outer face strips between
    // adjacent lobes, leaving an occasional bridge on the younger blades.
    for (int i = 0; i <= rows; ++i)
    {
        const float t = static_cast<float>(i) / rows;
        const float envelope = (0.52f + 0.61f * std::sin(3.47f * t)) * (1 - 0.956f * t * t);
        const float notch = std::abs(std::sin(5 * t * 3.14f));
        for (int j = -half; j <= half; ++j)
        {
            const float s = static_cast<float>(j) / half;
            const float x = s * envelope * (0.92f + 0.079f * notch + 0.045f * s * std::sin(phase + 4 * t));
            const float shoulder = 0.266f * std::sin(3.92f * std::abs(x)) * std::pow(1 - t, 2.0f);
            const float y = t - shoulder + 0.225f * x * x;
            const float arch = 0.51f * y * (1 - y) - 0.24f * x * x + 0.13f * x * std::sin(phase);
            const auto point = stem + (tip - stem) * y + across * (x * halfWidth) + face * (arch * halfWidth);
            const auto normal = face + along * (0.61f * y - 0.30f) + across * (0.48f * x - 0.13f * std::sin(phase));
            const float ridge = j == 0 ? 0.69f * (1 - t) : 0;
            m_Color = {tint.r + ridge * (0.69f - tint.r), tint.g + ridge * (0.81f - tint.g), tint.b, 1};
            Point(mesh, point, normal, {0.5f + 0.46f * x, 0.24f + 0.71f * y}, 0.78f * t + 0.19f * std::abs(x));
            if (!i || j == -half)
                continue;
            const int column = j > 0 ? j : 1 - j;
            const int slot = i / steps;
            const int hinge = 1 + (slot + (j > 0 ? 1 : 0)) % 2;
            if (i % steps == 0 && i < rows && column > hinge &&
                (column < half || slot != 1 || std::sin(phase + j) > 0))
                continue;
            const auto d = static_cast<uint32_t>(mesh.Vertices.size()) - 1;
            const auto a = d - (2 * half + 2);
            mesh.Indices.insert(mesh.Indices.end(), {a, a + 1, d - 1, a + 1, d, d - 1});
        }
    }
}

void PlantBuilder::IvyBlade(Vector3 stem, Vector3 tip, float halfWidth, uint32_t color, float roll)
{
    using Mathematics::Vector2;
    Begin(Paint::Leaf, color);
    ++m_Asset.Stats.Leaves;
    const auto along = (tip - stem).NormalizeOr({0, -1, 0});
    const auto lateral = Vector3::Cross(along, {0, 0, -1}).NormalizeOr({1, 0, 0});
    const auto across = lateral * std::cos(roll) + Vector3::Cross(along, lateral) * std::sin(roll);
    const auto face = Vector3::Cross(across, along);
    const float length = (tip - stem).Length();
    const float twist = std::sin(kTurn * m_Phase);
    const float sweep = std::cos(kTurn * m_Phase);
    // Quadratic arcs from the basal cleft around one shoulder, the short
    // side point, its sinus and the longer, slightly concave terminal lobe.
    const bool heart = m_Specimen == 98 || m_Specimen == 34;
    const bool frost = m_Specimen == 44;
    const auto tint = m_Color;
    const Vector2 outline[] = {
        {0.517f, 0.189f}, {0.605f, 0.035f}, {0.717f, 0.071f},
        {0.812f, 0.094f}, {0.860f, 0.197f}, {0.865f, 0.226f}, {0.833f, 0.240f},
        {0.952f, 0.294f}, {0.915f, 0.542f}, {0.908f, 0.585f}, {0.884f, 0.582f},
        {0.802f, 0.581f}, {0.741f, 0.536f}, {0.714f, 0.517f}, {0.708f, 0.563f},
        {0.693f, 0.753f}, {0.594f, 0.859f}, {0.538f, 0.915f}, {0.500f, 0.970f}};
    const Vector2 cordate[] = {
        {0.54f, 0.162f}, {0.654f, 0.013f}, {0.784f, 0.062f},
        {0.894f, 0.096f}, {0.909f, 0.223f}, {0.928f, 0.336f}, {0.87f, 0.46f},
        {0.826f, 0.556f}, {0.72f, 0.652f}, {0.654f, 0.708f}, {0.587f, 0.79f},
        {0.517f, 0.882f}, {0.50f, 0.97f}};
    const Vector2 center{0.50f, 0.25f};
    const int steps = 2 + static_cast<int>(5 * Detail);
    const int curves = heart ? 6 : 9;
    const int half = curves * steps;
    const int rings = 2 + static_cast<int>(5 * Detail) + (frost ? 1 : 0);
    auto& mesh = m_Asset.Foliage;
    const auto anchor = static_cast<uint32_t>(mesh.Vertices.size());
    Point(mesh, stem, face - along * 0.34f, center, 0);
    // Fan the surface out from a single fixed petiole. Deform its physical
    // coordinates only so each painted vein follows its own lobe as it twists.
    for (int ring = 1; ring <= rings; ++ring)
    {
        const float radius = frost && ring < rings ? 0.95f * ring / (rings - 1) : static_cast<float>(ring) / rings;
        for (int j = -half; j <= half; ++j)
        {
            const int sample = half - std::abs(j);
            const int arc = std::min(curves - 1, sample / steps);
            const float t = static_cast<float>(sample - arc * steps) / steps;
            const auto* curve = (heart ? cordate : outline) + 2 * arc;
            const auto edge = curve[0] * ((1 - t) * (1 - t)) + curve[1] * (2 * t * (1 - t)) + curve[2] * (t * t);
            Vector2 uv = center + (edge - center) * radius;
            if (j < 0)
                uv.x = 1 - uv.x;
            const float x = (uv.x - center.x) / 0.42f;
            const float y = (uv.y - center.y) / 0.72f;
            const float arch = y * (1 - y);
            const float bend = 0.34f * arch - 0.083f * x * x + 0.11f * twist * x * y;
            const float lengthen = 0.105f * x * x * sweep + 0.118f * twist * x;
            // Unequal shoulders, side lobes and curvature along the tip.
            // Deform the whole fan smoothly to keep the vein chart intact.
            const float ripple = 0.021f * x * std::sin(15 * y + kTurn * m_Phase);
            const float flank = x * (1 + 0.114f * twist * x + 0.23f * sweep * y) + ripple;
            const auto point = stem + (tip - stem) * (y + lengthen) +
                across * (halfWidth * (flank + 0.48f * sweep * arch)) + face * (length * bend);
            const auto normal = face + along * (0.68f * y - 0.34f - 0.11f * twist * x) +
                across * ((length / halfWidth) * (0.166f * x - 0.11f * twist * y));
            if (frost && ring == rings)
            {
                const float ice = std::clamp(0.81f - y + 0.29f * std::sin(j * 7.59f + twist * 6), 0.1f, 1.0f);
                m_Color = {tint.r + ice * (1 - tint.r), tint.g + ice * (1 - tint.g), tint.b + ice * (1 - tint.b), 1};
            }
            Point(mesh, point, normal, uv, radius * (0.29f + 0.52f * y));
        }
        if (ring == 1)
        {
            for (int j = 0; j < 2 * half; ++j)
                mesh.Indices.insert(mesh.Indices.end(), {anchor, anchor + j + 2, anchor + j + 1});
        }
        else
            Connect(mesh, 2 * half);
    }
}

void GrowUnderstory(PlantBuilder& b, int habitat, int slot)
{
    // Five understory specimens per habitat in sheet order.
    switch (habitat * 5 + slot)
    {
    case 0:
        WoodlandFungi(b, true);
        break;
    case 1:
        WoodlandFungi(b, false);
        break;
    case 2:
        CarpetPatch(b, Carpet::Cushion);
        break;
    case 3:
        Fern(b, habitat);
        break;
    case 4:
        WoodlandIvy(b);
        break;
    case 5:
        Mushrooms(b, Fungus::Cup);
        break;
    case 6:
        Succulent(b, false);
        break;
    case 7:
        CarpetPatch(b, Carpet::Liverwort);
        break;
    case 8:
        ElephantEar(b);
        break;
    case 9:
        Climber(b, Vine::Monstera);
        break;
    case 10:
        Cacti(b, true);
        break;
    case 11:
        Cacti(b, false);
        break;
    case 12:
        Succulent(b, true);
        break;
    case 13:
        CarpetPatch(b, Carpet::Earthstar);
        break;
    case 14:
        Climber(b, Vine::Trumpet);
        break;
    case 15:
        Fern(b, habitat);
        break;
    case 16:
        Brackets(b, false, true);
        break;
    case 17:
        ShrubPatch(b, false);
        break;
    case 18:
        Climber(b, Vine::Glory);
        break;
    case 19:
        Seedling(b);
        break;
    case 20:
        Mushrooms(b, Fungus::Winter);
        break;
    case 21:
        DwarfJuniper(b);
        break;
    case 22:
        CarpetPatch(b, Carpet::Lichen);
        break;
    case 23:
        Sedge(b, GrassForm::Snowdrop);
        break;
    case 24:
        Climber(b, Vine::Winter);
        break;
    case 25:
        Mushrooms(b, Fungus::Shiitake);
        break;
    case 26:
        BambooShoots(b);
        break;
    case 27:
        CarpetPatch(b, Carpet::Petal);
        break;
    case 28:
        Sedge(b, GrassForm::Iris);
        break;
    case 29:
        Climber(b, Vine::Rose);
        break;
    case 30:
        Brackets(b, false, false);
        break;
    case 31:
        Mushrooms(b, Fungus::Porcini);
        break;
    case 32:
        Fern(b, habitat);
        break;
    case 33:
        Sorrel(b);
        break;
    case 34:
        Nursery(b);
        break;
    case 35:
        Mushrooms(b, Fungus::Bell);
        break;
    case 36:
        Puffballs(b);
        break;
    case 37:
        CarpetPatch(b, Carpet::Starlight);
        break;
    case 38:
        Fern(b, habitat);
        break;
    case 39:
        Mycelium(b);
        break;
    case 40:
        Sedge(b, GrassForm::Marram);
        break;
    case 41:
        Sedge(b, GrassForm::Thrift);
        break;
    case 42:
        IcePlant(b);
        break;
    case 43:
        Brackets(b, true, false);
        break;
    case 44:
        Climber(b, Vine::Pea);
        break;
    case 45:
        Sedge(b, GrassForm::Savanna);
        break;
    case 46:
        Mushrooms(b, Fungus::Termite);
        break;
    case 47:
        Climber(b, Vine::Flame);
        break;
    case 48:
        CarpetPatch(b, Carpet::Resurrection);
        break;
    case 49:
        ShrubPatch(b, true);
        break;
    case 50:
        Sedge(b, GrassForm::Cattail);
        break;
    case 51:
        Mushrooms(b, Fungus::Ink);
        break;
    case 52:
        CarpetPatch(b, Carpet::Sundew);
        break;
    case 53:
        LilyPads(b);
        break;
    case 54:
        Climber(b, Vine::Moon);
        break;
    }
}
} // namespace GameEngine::ProcThreeTree
