#include "PlantBuilder.h"

#include "Mathematics/BezierCurve.h"
#include "Noise/ValueNoise2D.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Mathematics::Vector2;
using Mathematics::Vector3;

constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
constexpr float kGoldenAngle = 2.39996323f;
constexpr Vector3 kUp{0, 1, 0};

Vector3 Around(float angle, float radius, float height)
{
    return {radius * std::cos(angle), height, radius * std::sin(angle)};
}

struct Fracture
{
    Vector3 Base;
    Vector3 Heel;
    Vector3 Shoulder;
    Vector3 Lip;
};

struct StoneCorner
{
    Vector3 Position;
    Vector2 UV;
};

struct StoneFace
{
    StoneCorner Corners[3];
};
} // namespace

// Start inside the cushion and sweep over its rim. The long shaded blade
// carries the shorter, finer highlights across the lip into the hanging tips.
void MossTuft(PlantBuilder& b, Vector3 base, float length, float lean, uint32_t shade, uint32_t light)
{
    const float drift = b.Random(-0.33f, 0.33f);
    const float turn = lean + drift;
    const auto strand = [&](float offset, float angle, float span, float width, float bow, uint32_t color) {
        const auto start = base + Vector3{offset, 0.38f * offset, -0.44f * std::abs(offset)} * length;
        const auto tip = start + Vector3{std::sin(angle), -std::cos(angle), -0.51f} * (span * length);
        b.Leaf(start, tip, width * length, color, Paint::Moss, bow * length, angle * 0.36f);
    };
    const float fan = std::sin(16 * drift);
    strand(0, turn, 0.86f + drift, 0.125f, 0.14f, shade);
    strand(0.094f, turn + 0.38f, 0.63f - drift, 0.082f, 0.17f, light);
    strand(-0.13f, turn - 0.43f, 0.55f + 0.21f * fan, 0.072f, 0.15f, light);
}

// A star of leafy shoots shares one attachment and wind phase. The outer
// shoots bend under their own weight while the new ones curl into the light.
void PlantBuilder::MossCushion(Vector3 center, Vector3 radii, float lean, uint32_t shade, uint32_t light, Vector3 face)
{
    Begin(Paint::Moss, shade);
    const auto dark = m_Color;
    Tint(light);
    const auto sun = m_Color;
    auto& mesh = m_Asset.Foliage;
    const auto seed = static_cast<uint32_t>(m_Phase * 16777216.0f);
    const auto up = face.NormalizeOr(kUp);
    const auto depth = Vector3::Cross({1, 0, 0}, up).NormalizeOr({0, 0, 1});
    const auto right = Vector3::Cross(up, depth);
    // Tiny accents on tree roots retain the same branching pattern with
    // fewer shoots than the close-up study and ground colonies.
    const bool root = m_Specimen < 99 && m_Specimen % 9 < 4;
    const bool ground = center.y == 0 && !root;
    const int count = root ? 12 + int(4 * Detail) : std::max(14, int((24 + 34 * Detail) * Density));
    const int rows = 3 + int((root ? 3 : 5) * Detail);
    for (int i = 0; i < count; ++i)
    {
        // Keep the placement of the rest of the colony independent of LOD.
        const auto jitter = [&](int channel) { return Noise::ValueLatticeHash(i, channel, seed); };
        const float angle = kTurn * m_Phase + kGoldenAngle * i + 0.19f * (jitter(0) - 0.5f);
        const float x = std::cos(angle), z = std::sin(angle);
        const auto axis = right * x + depth * z;
        const auto side = depth * x - right * z;
        const float age = 0.12f + 0.88f * jitter(1);
        const float reach = ground ? 0.32f + 0.36f * age : 0.49f + 0.44f * age;
        // A creeping colony roots along a patch of soil. On a hanging
        // runner the same shoots radiate from a single attachment.
        const float distance = ground ? std::sqrt(jitter(44)) : 0;
        const auto origin = center + (right * (radii.x * x * 0.91f) + depth * (radii.z * z * 0.73f)) * distance;
        const auto along = (right * (radii.x * x) + depth * (radii.z * z)) * reach;
        const float length = along.Length();
        const float curl = (jitter(2) - 0.5f) * 0.29f;
        const float fall = age * (0.31f + 0.34f * jitter(3));
        const float spread = (root ? 0.064f : ground ? 0.078f : 0.015f) + 0.013f * jitter(4);
        const float glint = 0.235f * (jitter(5) - 0.5f);
        const float u = 0.19f + jitter(6) * 0.62f;
        const float v = 0.04f + jitter(7) * 0.17f;
        const float scale = 0.44f + 0.21f * reach;
        const auto point = [&](float t, float offset, float lightBias) {
            const float arch = 4 * t * (1 - t);
            const float rise = ground ? (0.71f - 0.11f * distance + 0.18f * jitter(45)) * t + 0.22f * arch :
                                        (0.19f - 0.23f * age) * t + 0.092f * arch;
            const auto p = origin + along * (t + 0.073f * arch) + side * (length * (curl * arch + offset))
                         + right * (radii.x * lean * 0.21f * t) + (up * rise - kUp * (fall * t * t)) * radii.y;
            const auto normal = up * (1 - 0.64f * t) + axis * (0.49f * t) + kUp * 0.23f;
            const float key = ground ? std::clamp(0.045f + glint + (0.63f + 0.26f * m_Phase) * t + 0.11f * arch, 0.0f, 1.0f) :
                std::clamp(0.83f + glint + lightBias + 0.13f * arch
                - (age * 0.52f + 0.37f + 0.11f * axis.x - 0.21f * axis.y) * t, 0.068f, 1.0f);
            const float wash = 1.02f + glint - 0.24f * age * t;
            m_Color = {std::lerp(dark.r, sun.r, key) * wash, std::lerp(dark.g, sun.g, key) * wash,
                       std::lerp(dark.b, sun.b, key) * wash, 1};
            Point(mesh, p, normal, {u + offset * scale, v + t * scale}, std::min(0.21f, length * 2.4f) * t * t);
        };

        ++m_Asset.Stats.Leaves;
        const auto start = static_cast<uint32_t>(mesh.Vertices.size());
        point(0, 0, 0);
        for (int j = 1; j < rows; ++j)
        {
            const float t = float(j) / rows;
            const float width = spread * 4 * t * (1 - t);
            point(t, -width, 0.045f);
            point(t, width, -0.035f);
            if (j == 1)
                mesh.Indices.insert(mesh.Indices.end(), {start, start + 2, start + 1});
            else
                Connect(mesh, 1);
        }
        const auto tip = static_cast<uint32_t>(mesh.Vertices.size());
        point(1, 0, 0);
        mesh.Indices.insert(mesh.Indices.end(), {tip - 2, tip - 1, tip});

        // A leaflet forks from one vertex on the central shoot. It shares
        // that attachment under wind and has its own curved, tapered blade.
        for (int j = 1; j < rows - (root ? 1 : 0); ++j)
        {
            const float t = float(j) / rows;
            const float width = spread * 4 * t * (1 - t);
            for (int k = 0; k < 2; ++k)
            {
                const float sign = k ? 1.0f : -1.0f;
                const float size = (0.73f + 0.49f * jitter(8 + 2 * j + k)) * (1 - 0.39f * t);
                const float span = size * (0.076f + 0.063f * jitter(30 + j));
                const float end = std::min(t + 0.29f * size, 1.0f);
                const float mid = std::lerp(t, end, 0.42f);
                const float offset = sign * (width + span * 0.63f);
                const float feather = 0.035f * size;
                const auto base = start + 2 * j - 1 + k;
                const auto first = static_cast<uint32_t>(mesh.Vertices.size());
                point(mid, offset - feather, 0.087f);
                point(mid, offset + feather, 0.025f);
                point(end, sign * (width + span), 0.11f);
                mesh.Indices.insert(mesh.Indices.end(), {base, first + 1, first, first, first + 1, first + 2});
            }
        }
    }
}

void PlantBuilder::WoodlandMoss(Vector3 origin, Vector3 radii)
{
    const auto position = [&](float x, float y, float z) {
        return origin + Vector3{x * radii.x, y * radii.y, z * radii.z};
    };
    // Two ridges of overlapping stars with a shallow trough between them.
    // The stalks rise from the same centers as the shoots.
    const int count = 36 + int(22 * Density);
    for (int i = 0; i < count; ++i)
    {
        const float angle = kGoldenAngle * i + Random(-0.057f, 0.057f);
        const float r = std::sqrt(float(i) / count);
        const auto d = Around(angle, r, 0);
        const float ridge = 0.063f * std::sin(7.7f * d.z - 1.4f * d.x - 1.2f);
        const float height = 0.18f * d.x + 0.087f + 0.25f * (1 - r * r) + ridge;
        const auto hub = position(d.x, height, d.z);
        const float radius = radii.x * Random(0.244f, 0.359f);
        const Vector3 face{0.68f * d.x - 0.23f, 1, 1.25f * d.z - 0.44f};
        const bool shaded = ridge < -0.024f || d.z > 0.61f;
        const float sweep = 0.4f * d.x - 0.42f;
        // Creeping stems tether the mat to the rock even on the steep side.
        const auto root = position(d.x * 0.66f, -0.31f, d.z * 0.69f);
        Stem({root, hub}, radius * 0.068f, radius * 0.031f, 0x53610d, Paint::Moss, 4);
        MossCushion(hub, Vector3{1.16f, 0.76f, 1.02f} * radius, sweep,
                    0x40530b, shaded ? 0x90a313 : 0xf2fc49, face);
        if (i % 2 || d.z < -0.49f)
            continue;
        const float length = Random(0.21f, 0.45f) * radii.x;
        const float lean = 0.52f * d.x + Random(-0.26f, 0.23f);
        const auto crest = hub + Vector3{lean,1,0.08f} * length;
        const auto end = crest + Vector3{lean * 0.19f + 0.042f,-0.05f,-0.061f} * length;
        Stem({hub, hub + Vector3{lean * 0.31f,0.68f,0} * length, crest, end},
               0.005f * radii.x, 0.0026f * radii.x, 0xa44614, Paint::Stem, 9, 0.54f);
        // The entire capsule rides on the stalk tip. Giving it another
        // flutter phase would tear it free even in a light breeze.
        auto& wind = m_Asset.Foliage.TexCoords1;
        const auto first = wind.size();
        Oval(end, Vector3{0.014f, 0.025f, 0.014f} * radii.x, 0xef621f, Paint::Fruit, 10, 0.54f);
        for (size_t j = first; j < wind.size(); j += 2)
        {
            wind[j] = wind[first - 2];
            wind[j + 1] = wind[first - 1];
        }
    }

    // Fork the trailing stems over the lip and taper the shoots as each
    // branch runs out. Keep the support narrow enough to show bare stone.
    constexpr float drops[] = {0.21f, 0.10f, 0.25f, 0.49f, 0.71f, 0.18f, 0.23f, 0.13f, 0.10f};
    for (int j = 0; j < int(std::size(drops)); ++j)
    {
        const float x = 0.237f * (j - 4) - 0.048f;
        const float drop = drops[j] * Random(0.88f, 1.09f);
        const int steps = 4 + int(drop * 12);
        const float edge = -0.91f + 0.36f * x * x;
        std::vector<Vector3> runner{position(x * 0.72f, -0.17f, edge * 0.49f)};
        const float drift = Random(-0.16f, 0.038f);
        for (int i = 0; i <= steps; ++i)
        {
            const float t = float(i) / steps;
            const float wave = 0.04f * std::sin(5 * t + j);
            const auto hub = position(x + t * drift + wave, 0.145f * x + 0.143f - t * drop,
                                      edge - 0.38f * std::sqrt(t) - 0.19f * drop * t);
            runner.push_back(hub);
            const float radius = radii.x * (0.218f - 0.184f * t);
            const float sweep = 0.41f * x - 0.37f + 7 * wave;
            const Vector3 face{0.46f * x, 0.93f - 1.75f * t, -1};
            const auto light = t > 0.48f ? 0x91a012 : 0xc8d925;
            // The growing tip is a tapering feather, with short alternating
            // leaves pointed down the runner instead of a terminal rosette.
            if (t > 0.73f)
            {
                auto& wind = m_Asset.Foliage.TexCoords1;
                const size_t first = wind.size();
                for (int k = 0; k < 8; ++k)
                {
                    const float length = radius * Random(0.75f, 1.36f);
                    const auto tip = hub + Around(k * kGoldenAngle + i, length * 0.58f, -length);
                    Leaf(hub, tip, 0.056f * length, k % 2 ? light : 0x667509, Paint::Moss, length * 0.16f);
                }
                for (size_t v = first; v < wind.size(); v += 2)
                {
                    wind[v] *= 0.14f * (1 - 0.58f * t);
                    wind[v + 1] = wind[first + 1];
                }
                continue;
            }
            MossCushion(hub, Vector3{1.16f, 0.86f, 1} * radius, sweep, 0x435509, light, face);
            if (i > 0 && i < steps && i % 2)
            {
                const float side = (i + 2 * j) % 4 == 1 ? -1.0f : 1.0f;
                const auto fork = hub + Vector3{0.71f * side, -0.56f, -0.19f} * radius;
                Stem({hub, fork}, radius * 0.074f, radius * 0.026f, 0x52670d, Paint::Moss, 4);
                MossCushion(fork, Vector3{0.62f, 0.49f, 0.54f} * radius, side, 0x394909, light, face);
            }
        }
        Stem(runner, radii.x * 0.007f, radii.x * 0.001f, 0x758308, Paint::Moss, 5);
    }
}

void PlantBuilder::Crag(Vector3 foot, Vector3 span, uint32_t color, float lean, float crown, int sides)
{
    constexpr int kMaxCorners = 12;
    sides = std::clamp(static_cast<int>(std::round(std::lerp(4.0f, static_cast<float>(sides), Detail))), 4, kMaxCorners);
    Mesh& mesh = m_Asset.Wood;
    Begin(Paint::Stone, color);
    const ColorLinear pigment = m_Color;
    const bool woodland = m_Specimen == 6 || (m_Specimen == 99 && span.y > 0.5f);
    const Vector3 peak = foot + Vector3{lean, span.y, 0};
    std::array<Fracture, kMaxCorners> ribs{};
    std::array<std::array<float, 8>, kMaxCorners> lighting{};
    const auto shape = [&](auto& ring) {
        const float phase = Random(0, kTurn);
        const float slope = Random(-0.15f, 0.15f);
        // Consume a fixed number of samples so mesh detail never moves the next stone.
        for (int i = 0; i < kMaxCorners; ++i)
        {
            for (auto& plane : lighting[i])
                plane = Random(0.85f, 1.07f);
            const float angle = phase - kTurn * (i + Random(-0.15f, 0.15f)) / sides;
            const Vector3 rim = Vector3{span.x * std::cos(angle), 0, span.z * std::sin(angle)} * Random(0.82f, 1.09f);
            const float bevel = Random(0.11f, 0.24f);
            const float seam = Random(0.54f, 0.76f) + std::cos(angle) * slope;
            auto& rib = ring[i];
            rib.Base = foot + rim * Random(0.77f, 0.98f);
            rib.Heel = foot + (peak - foot) * bevel + rim;
            rib.Shoulder = foot + (peak - foot) * seam + rim * Random(0.78f, 1.0f);
            rib.Lip = foot + (peak - foot) * (0.95f + slope * std::cos(angle) * 0.4f) + rim * crown;
            if (woodland)
            {
                // A chipped shelf projects from the shady edge of the mat.
                rib.Shoulder = foot + (peak - foot) * (0.13f + seam * 0.86f + 0.074f * std::cos(angle * 2.0f)) + rim * (0.95f + 0.053f * std::cos(angle * 3));
                rib.Lip = rib.Lip + rim * 0.017f;
                rib.Heel.x -= span.x * 0.071f;
                rib.Heel.y = std::lerp(foot.y, rib.Heel.y, 0.81f);
                rib.Shoulder.x -= 0.053f * span.x;
                rib.Shoulder.z = std::lerp(foot.z, rib.Shoulder.z, 0.948f);
            }
        }
    };
    shape(ribs);
    if (m_Specimen == 6)
    {
        // Combine the lower outcrop with the main ledge before meshing.
        // Retaining both growth samples also preserves the spore positions.
        std::array<Fracture, kMaxCorners> toe{};
        Begin(Paint::Stone, color);
        shape(toe);
        for (int i = 0; i < sides; ++i)
        {
            auto& rib = ribs[i];
            const auto d = rib.Base - foot;
            const float left = std::clamp(-1.13f * d.x / span.x - 0.41f * d.z / span.z, 0.0f, 1.0f);
            const float weight = left * left * (3 - 2 * left);
            const float reach = (toe[i].Heel - foot).Length() * weight;
            rib.Base = rib.Base + Vector3{-0.21f, 0, -0.024f} * reach;
            rib.Heel = rib.Heel + Vector3{-0.19f, 0.045f, -0.031f} * reach;
            rib.Shoulder = rib.Shoulder + Vector3{-0.14f, -0.15f, -0.029f} * reach;
            rib.Lip.y = std::lerp(rib.Lip.y, foot.y + span.y * 0.79f, weight);
        }
    }
    // Unfold each wall from the bottom edge through its bevels. Using the
    // physical lengths keeps thin shelves and long leaning crystals at the
    // same texel density in both directions. Each diagonal stays continuous.
    const auto scaled = [&](Vector3 delta)
    {
        return Vector3{delta.x * m_Spread, delta.y * m_Size, delta.z * m_Size};
    };
    if (woodland)
    {
        // Round the weathered ledge along and across the ribs. Both
        // strips evaluate the identical surface and normals at their
        // shared edges. Split the UVs only on the two side ridges.
        int start = 0;
        for (int i = 1; i < sides; ++i)
            if (ribs[i].Heel.x > ribs[start].Heel.x)
                start = i;
        const int steps = 3 + int(Detail * 5);
        const int rows = 3 * steps;
        const auto surface = [&](int col, int row) {
            const int i = col / steps;
            const float u = float(col % steps) / steps;
            const int j = std::min(row / steps, 2);
            const float v = float(row - j * steps) / steps;
            const auto edge = [&](int index) {
                const auto& rib = ribs[(index + sides) % sides];
                const Vector3 knots[] = {rib.Base, rib.Base, rib.Heel, rib.Shoulder, rib.Lip, peak};
                return Math::CatmullRom(knots[j], knots[j+1], knots[j+2], knots[j+3], v);
            };
            auto point = Math::CatmullRom(edge(i-1), edge(i), edge(i+1), edge(i+2), u);
            point.y = std::max(foot.y, point.y);
            return point;
        };
        const auto tint = [&](Vector3 point, Vector3 normal) {
            const float h = (point.y - foot.y) / span.y;
            const float exposure = (0.53f + 0.41f * h) * (0.85f + 0.47f * std::max(0.0f, normal.y));
            m_Color = {pigment.r * exposure, pigment.g * exposure, pigment.b * (exposure + 0.056f * (1 - h)), 1};
        };
        const int half = sides / 2;
        for (int back = 0; back < 2; ++back)
        {
            const int columns = (back ? sides - half : half) * steps;
            const auto column = [&](int x) { return ((start + back * half) * steps + x) % (sides * steps); };
            std::vector<float> run(columns + 1);
            for (int i = 1; i <= columns; ++i)
                run[i] = run[i - 1] + scaled(surface(column(i), steps) - surface(column(i - 1), steps)).Length();
            const auto first = static_cast<uint32_t>(mesh.Vertices.size());
            std::vector<float> rise(columns + 1);
            for (int j = 0; j <= rows; ++j)
            {
                for (int i = 0; i <= columns; ++i)
                {
                    const int col = column(i);
                    const auto point = surface(col, j);
                    const auto below = j ? surface(col, j - 1) : point;
                    const auto above = j < rows ? surface(col, j + 1) : point;
                    const auto around = surface(column(i + 1), j) - surface(column(i - 1), j);
                    auto n = Vector3::Cross(around, above - below).NormalizeOr(kUp);
                    if (j == rows)
                        n = (n + kUp * 1.42f).NormalizeOr(kUp);
                    tint(point, n);
                    rise[i] += scaled(point - below).Length();
                    const float u = 0.02f + 0.96f * run[i] / run.back();
                    Point(mesh, point, n, {u, 0}, 0);
                    mesh.Vertices.back().TexCoords[1] = rise[i];
                }
                if (j)
                    Connect(mesh, columns);
            }
            const float v0 = (back != (foot.x < -0.02f)) ? 0.52f : 0.02f;
            for (int i = 0; i <= columns; ++i)
                for (int j = 0; j <= rows; ++j)
                {
                    auto& v = mesh.Vertices[first + j * (columns + 1) + i].TexCoords[1];
                    v = (1.02f + 0.96f * (v0 + 0.46f * v / rise[i])) * 0.25f;
                }
            // Carry the rim normals into the cap, with a planar chart
            // so the last ring of stone never collapses to a texture line.
            for (int j : {0, rows})
            {
                const auto origin = j ? peak : foot;
                const auto axis = j ? kUp : kUp * -1;
                const auto base = static_cast<uint32_t>(mesh.Vertices.size());
                tint(origin, axis);
                Point(mesh, origin, axis, {0.5f, 0.5f}, 0);
                for (int i = 0; i <= columns; ++i)
                {
                    const auto point = surface(column(i), j);
                    const auto& p = mesh.Vertices[first + j * (columns + 1) + i].Normal;
                    const Vector3 n{p[0] * m_Spread / m_Size, p[1], p[2]};
                    tint(point, n);
                    const float scale = 0.37f / std::max(span.x, span.z);
                    Point(mesh, point, n, {0.5f + (point.x - origin.x) * scale, 0.5f + (point.z - origin.z) * scale}, 0);
                    if (i)
                    {
                        const uint32_t v = base + i;
                        mesh.Indices.insert(mesh.Indices.end(), {base, j ? v : v + 1, j ? v + 1 : v});
                    }
                }
            }
        }
        return;
    }
    const auto unfold = [&](StoneCorner a, StoneCorner b, Vector3 point)
    {
        const auto axis = scaled(b.Position - a.Position).NormalizeOr({1, 0, 0});
        const auto edge = (b.UV - a.UV).Normalize();
        const auto delta = scaled(point - a.Position);
        const auto across = Vector2{-edge.y, edge.x};
        return StoneCorner{point, a.UV + edge * Vector3::Dot(delta, axis) +
                                  across * Vector3::Cross(axis, delta).Length()};
    };

    // The top and base each form a fan with one seam. Walk them in opposite
    // directions so the outside of every triangle has the same UV winding.
    const StoneCorner bottom{foot, {}};
    const StoneCorner top{peak, {}};
    const auto initial = scaled(ribs[0].Base - foot);
    StoneCorner base{ribs[0].Base, {initial.x, initial.z}};
    const auto crownEdge = scaled(ribs[0].Lip - peak);
    const float azimuth = std::atan2(-crownEdge.z, crownEdge.x);
    StoneCorner lip{ribs[0].Lip, Vector2{std::cos(azimuth), std::sin(azimuth)} * crownEdge.Length()};
    std::array<std::array<StoneFace, 8>, kMaxCorners> charts{};
    Vector2 low{}, high{};
    for (int i = 0; i < sides; ++i)
    {
        const auto& left = ribs[i];
        const auto& right = ribs[(i + 1) % sides];
        const auto nextBase = unfold(base, bottom, right.Base);
        const auto nextLip = unfold(top, lip, right.Lip);
        const float half = 0.5f * scaled(right.Base - left.Base).Length();
        const float start = -0.5f * span.y * m_Size;
        const StoneCorner a{left.Base, {-half, start}};
        const StoneCorner b{right.Base, {half, start}};
        const auto c = unfold(a, b, left.Heel);
        const auto d = unfold(c, b, right.Heel);
        const auto e = unfold(c, d, right.Shoulder);
        const auto f = unfold(c, e, left.Shoulder);
        const auto g = unfold(f, e, left.Lip);
        const auto h = unfold(g, e, right.Lip);
        charts[i] = {{
            {{bottom, nextBase, base}},
            {{a, b, c}}, {{b, d, c}},
            {{c, d, e}}, {{c, e, f}},
            {{f, e, g}}, {{e, h, g}},
            {{lip, nextLip, top}}
        }};
        base = nextBase;
        lip = nextLip;
        for (const auto& face : charts[i])
            for (const auto& corner : face.Corners)
            {
                low.x = std::min(low.x, corner.UV.x);
                low.y = std::min(low.y, corner.UV.y);
                high.x = std::max(high.x, corner.UV.x);
                high.y = std::max(high.y, corner.UV.y);
            }
    }

    // Fit the whole set to the stone tile with one uniform scale. Keep hard
    // normals across fracture lines and preserve the original triangle order.
    const float scale = 0.94f / std::max(high.x - low.x, high.y - low.y);
    const auto center = (high + low) * 0.5f;
    for (int i = 0; i < sides; ++i)
    {
        size_t plane = 0;
        for (const auto& face : charts[i])
        {
            const auto& corners = face.Corners;
            const auto normal = Vector3::Cross(corners[1].Position - corners[0].Position,
                corners[2].Position - corners[0].Position).NormalizeOr(kUp);
            const float light = lighting[i][plane++];
            for (const auto& [point, flat] : corners)
            {
                const float y = (point.y - foot.y) / span.y;
                const float exposure = light * (0.54f + 0.46f * y);
                m_Color = {pigment.r * exposure, pigment.g * exposure, pigment.b * (exposure + 0.14f * (1 - y)), 1};
                const auto uv = Vector2{0.5f, 0.5f} + (flat - center) * scale;
                mesh.Indices.push_back(static_cast<uint32_t>(mesh.Vertices.size()));
                Point(mesh, point, normal, uv, 0);
            }
        }
    }
}

namespace
{
void Scree(PlantBuilder& b, float radius, uint32_t light, uint32_t dark)
{
    const int count = static_cast<int>(b.Density * 18);
    for (int i = 0; i < count; ++i)
    {
        const float angle = i * kGoldenAngle;
        const float size = radius * b.Random(0.044f, 0.19f);
        const Vector3 foot = Around(angle, radius * b.Random(0.69f, 1.27f), 0);
        b.Crag(foot, {size * 1.38f, size * b.Random(0.52f, 1.31f), size}, i % 2 ? light : dark);
    }
}

// Lay a continuous cushion over the edge, then break its silhouette into trailing fronds.
void MossFringe(PlantBuilder& b, Vector3 base, float size, float drop, uint32_t shade, uint32_t light)
{
    const int clumps = 7 + static_cast<int>(b.Density * 7);
    for (int i = 0; i < clumps; ++i)
    {
        const float angle = -2.91f + 2.45f * i / (clumps - 1);
        const float trail = b.Random(0.13f, 0.72f) * drop;
        const Vector3 lip = base + Around(angle, size * 0.94f, 0.017f * size);
        const Vector3 shoulder = lip + Around(angle, 0.17f * size, -0.29f * trail);
        const Vector3 toe = lip + Around(angle + 0.19f, 0.27f * size, -trail);
        b.Oval(lip, Vector3{0.29f, 0.19f, 0.28f} * size, shade, Paint::Moss, 8, 0.028f);
        b.Stem({lip, shoulder, toe}, 0.149f * size, 0.013f * size, shade, Paint::Moss, 6, 0.14f);
        for (int j = 0; j < 11; ++j)
        {
            const float t = j / 11.0f;
            const Vector3 node = shoulder + (toe - shoulder) * t;
            const float width = size * (0.19f - 0.12f * t);
            const Vector3 tip = node + Around(angle + j * kGoldenAngle, width, -width * 0.92f);
            b.Leaf(node, tip, width * 0.23f, j % 3 ? light : shade, Paint::Moss, width * 0.21f);
        }
    }
}
} // namespace

void WoodlandGroundCover(PlantBuilder& b, Vector3 base, float size, uint32_t shade, uint32_t light)
{
    const int count = 6 + int(5 * b.Density);
    for (int i = 0; i < count; ++i)
    {
        const float spread = std::sqrt(float(i) / count);
        const auto d = Around(i * kGoldenAngle, spread, 0);
        const float radius = size * b.Random(0.43f, 1.01f) * (1.1f - 0.41f * spread);
        const auto node = Vector3{base.x, 0, base.z} + Vector3{d.x * 0.88f, 0, d.z * 0.68f} * size;
        b.MossCushion(node, Vector3{1, 1.23f + 0.29f * std::cos(i * 2.71f), 0.92f} * radius, d.x, shade, light);
    }
}

void GroundCover(PlantBuilder& b, Vector3 base, float size, uint32_t shade, uint32_t light, bool spores)
{
    if (size >= 0.31f && base.y > size * 0.66f)
        MossFringe(b, base, size, std::min(base.y * 0.94f, size * 1.28f), shade, light);
    const int count = std::max(3, static_cast<int>(b.Density * 13));
    for (int i = 0; i < count; ++i)
    {
        const float spread = std::sqrt(static_cast<float>(i) / count);
        const float scale = size * b.Random(0.23f, 0.47f);
        const Vector3 node = base + Around(i * kGoldenAngle, spread * size, size * (0.12f - spread * 0.175f + (spores ? 0.22f * (1 - spread * spread) : 0)));
        b.Oval(node, {scale, 0.42f * scale, 0.91f * scale}, i % 3 ? shade : light, Paint::Moss, 10, 0.04f);
        const int blades = spores ? 14 + int(43 * b.Detail) : 14;
        for (int j = 0; j < blades; ++j)
        {
            const Vector3 tip = node + Around(j * kGoldenAngle, scale * 1.12f, b.Random(-0.15f, 0.56f) * scale);
            b.Leaf(node + kUp * (0.31f * scale), tip, (spores ? 0.046f : 0.088f) * scale, j % 3 ? light : shade, Paint::Moss, 0.23f * scale);
        }
        if (spores)
        {
            const Vector3 tip = node + Around(i * kGoldenAngle, 0.39f * size, b.Random(0.41f, 0.69f) * size);
            const Vector3 bend = node + (tip - node) * 0.86f + kUp * (0.116f * size);
            b.Stem({node, bend, tip}, 0.011f * size, 0.006f * size, 0xac511a, Paint::Stem, 4, 0.48f);
            b.Oval(tip, Vector3{0.024f, 0.05f, 0.025f} * size, 0xf58528, Paint::Fruit, 6, 0.76f);
        }
    }
}

void Grass(PlantBuilder& b, Vector3 base, float length, uint32_t light, uint32_t dark)
{
    const int count = static_cast<int>(b.Density * 27);
    for (int i = 0; i < count; ++i)
    {
        const float spread = b.Random(0.11f, 0.75f);
        const Vector3 offset = Around(kGoldenAngle * i, spread, b.Random(0.53f, 1.17f) - 0.59f * spread);
        const float bend = length * b.Random(0.02f, 0.26f);
        b.Leaf(base, base + offset * length, 0.065f * length, i % 2 ? light : dark, Paint::Grass, bend, b.Random(-0.88f, 0.88f));
    }
}

namespace
{
void ForestStone(PlantBuilder& b, int habitat)
{
    const bool fern = habitat == 6;
    const bool garden = habitat == 5;
    const float height = fern ? 2.18f : garden ? 0.72f : 1.23f;
    const uint32_t stone = fern ? 0x8c7164 : garden ? 0x92979c : 0x888d94;
    const uint32_t shade = fern ? 0x675248 : garden ? 0x53616b : 0x4d596f;
    const float lean = garden ? -0.13f : 0.36f;
    b.Crag({}, {1.37f, height, 1.07f}, stone, lean, 0.72f, 10);
    b.Crag({-1.08f, 0, -0.18f}, {0.72f, 0.53f * height, 0.75f}, shade, -0.1f);
    b.Collider({-0.8f, height * 0.38f, 0}, {0.79f, 0.5f * height, 0}, std::min(height * 0.45f, 0.71f));
    Scree(b, 1.36f, stone, shade);
    const Vector3 summit{lean - 0.22f, 0.96f * height, -0.15f};
    if (habitat == 0)
    {
        b.WoodlandMoss(summit, {0.97f,0.69f,0.75f});
        b.WoodlandMoss({-1.03f,0.596f,-0.25f}, {0.46f,0.39f,0.47f});
        WoodlandGroundCover(b, {0.66f, 0.051f, -0.92f}, 0.34f, 0x597922, 0xb5c92e);
    }
    else
    {
        GroundCover(b, summit, 0.87f, 0x627f23, 0xb5c92e, !garden);
        GroundCover(b, {-1.09f, height * 0.48f, -0.32f}, 0.46f, 0x467226, 0x9abb23);
        GroundCover(b, {0.66f, 0.051f, -0.92f}, 0.34f, 0x597922, 0xb5c92e);
    }
    Grass(b, {-0.41f, 0, -1.02f}, 0.36f, 0xb8cc33, 0x739023);
    if (garden)
    {
        for (int i = 0; i < 13; ++i)
        {
            const Vector3 center = summit + Around(i * kGoldenAngle, 0.04f * i, 0.32f - 0.019f * i);
            b.Leaf(center, center + Around(i, 0.12f, -0.02f), 0.044f, i % 3 ? 0xffb3c2 : 0xffdfdb, Paint::Petal);
        }
    }
    if (fern)
    {
        for (int i = 0; i < 9; ++i)
        {
            const float angle = i * kGoldenAngle;
            const float reach = b.Random(0.64f, 1.18f);
            std::vector<Vector3> branch{summit};
            for (int j = 1; j <= 9; ++j)
            {
                const float t = j / 9.0f;
                const Vector3 node = summit + Around(angle, reach * t, t * (2.09f - 1.96f * t));
                branch.push_back(node);
                for (float side : {-1.0f, 1.0f})
                {
                    const Vector3 tip = node + Around(angle + side * 1.16f, 0.25f * (1.18f - t), 0.029f);
                    b.Leaf(node, tip, 0.069f * (1.23f - t), i % 2 ? 0x86bd39 : 0x528725);
                }
            }
            b.Stem(branch, 0.02f, 0.004f, 0x699824, Paint::Stem, 5, 0.61f);
        }
    }
}

void JungleBasalt(PlantBuilder& b)
{
    for (int i = 0; i < 7; ++i)
    {
        const Vector3 foot = i == 0 ? Vector3{} : Around(i * kTurn / 6, 0.87f, 0);
        const float height = i == 0 ? 2.41f : b.Random(0.58f, 1.86f);
        b.Crag(foot, {0.58f, height, 0.58f}, i % 2 ? 0x5d6576 : 0x414f5d, 0.16f, 0.94f, 6);
        b.Collider(foot + kUp * 0.25f, foot + kUp * (height - 0.22f), 0.39f);
        if (i % 3 == 0)
            GroundCover(b, foot + Vector3{0.16f, height * 0.96f, 0}, 0.48f, 0x386f34, 0x95bd2d);
    }
    for (int i = 0; i < 3; ++i)
    {
        std::vector<Vector3> vine;
        for (int j = 0; j <= 13; ++j)
        {
            const Vector3 node = Around(i * kTurn / 3 + j * 0.06f, 0.31f + 0.19f * std::min(j, 2), 2.48f - 0.154f * j);
            vine.push_back(node);
            b.Leaf(node, node + Around(j * kGoldenAngle, 0.18f, -0.31f), 0.13f, j % 2 ? 0x428237 : 0x93c23b);
        }
        b.Stem(vine, 0.041f, 0.013f, 0x758829, Paint::Stem, 6, 0.34f);
    }
}

void Strata(PlantBuilder& b, int habitat)
{
    const bool frost = habitat == 4;
    const bool desert = habitat == 2;
    const uint32_t top = frost ? 0x8597ae : desert ? 0xd7864f : 0x627977;
    const uint32_t bottom = frost ? 0x364761 : desert ? 0xad4f35 : 0x44465a;
    const int count = desert ? 9 : 6;
    const float layer = frost ? 0.32f : desert ? 0.48f : 0.19f;
    Vector3 shelf{};
    for (int i = 0; i < count; ++i)
    {
        const float taper = 1 - static_cast<float>(i) / count;
        const float width = (desert ? 0.32f : 0.78f) + b.Random(0.62f, 0.92f) * taper;
        const float lean = b.Random(-0.12f, 0.19f);
        b.Crag(shelf, {width, layer, width * 0.87f}, i % 2 ? top : bottom, lean, 0.87f);
        if (frost && i % 2 != 0)
            b.Oval(shelf + Vector3{lean - 0.28f, layer * 0.79f, -0.09f}, {width * 0.91f, 0.21f, width * 0.82f}, 0xf8faff, Paint::Snow);
        shelf = shelf + Vector3{lean, 0.77f * layer, 0};
    }
    b.Collider({0, layer, 0}, shelf - kUp * layer, desert ? 0.46f : 0.76f);
    Scree(b, 1.34f, top, bottom);
    if (desert)
    {
        Grass(b, {-1.1f, 0, -0.31f}, 0.64f, 0xefcd79, 0xa45525);
        Grass(b, {0.71f, 0, -0.84f}, 0.33f, 0xf1ba4a, 0xb97635);
    }
    else if (frost)
        Grass(b, {-1.34f, 0, -0.39f}, 0.45f, 0xacbaba, 0x5e8082);
    else
    {
        GroundCover(b, shelf, 0.62f, 0x508044, 0x9ec240);
        Grass(b, {-1.36f, 0, -0.23f}, 1.4f, 0x6da564, 0x396754);
    }
}

void Coast(PlantBuilder& b, bool arch)
{
    const uint32_t base = arch ? 0x857a76 : 0xb9a98b;
    const uint32_t highlight = arch ? 0xc3ac91 : 0xf0d4a9;
    if (arch)
    {
        for (float side : {-1.0f, 1.0f})
        {
            const Vector3 foot{side * 1.79f, 0, 0};
            const Vector3 ledge{side * 1.43f, 1.77f, 0.02f};
            b.Crag(foot, {0.91f, 2.31f, 1.11f}, base, -side * 0.38f, 0.81f);
            b.Crag(ledge, {0.87f, 1.32f, 0.96f}, highlight, -side * 0.73f, 0.82f);
            b.Crag(foot + Vector3{side * 0.73f, 0, -0.37f}, {0.81f, 0.97f, 0.82f}, highlight);
            b.Collider(foot + kUp * 0.4f, ledge + kUp * 0.29f, 0.72f);
        }
        b.Crag({0, 2.35f, 0}, {1.86f, 1.05f, 1.02f}, base, 0.1f, 0.88f, 10);
        b.Collider({-1.6f, 2.79f, 0}, {1.6f, 2.79f, 0}, 0.41f);
        GroundCover(b, {-0.21f, 3.26f, -0.11f}, 0.74f, 0x709249, 0xb2c546);
        Grass(b, {-0.28f, 3.29f, 0}, 0.72f, 0xd1bb59, 0x938443);
    }
    else
    {
        b.Crag({}, {1.37f, 1.1f, 0.94f}, highlight, 0.43f, 0.73f);
        b.Crag({-1.07f, 0, -0.41f}, {0.79f, 0.79f, 0.83f}, base, -0.14f);
        b.Collider({-0.8f, 0.5f, 0}, {1.06f, 0.5f, 0}, 0.44f);
        GroundCover(b, {-1.22f, 0.7f, -0.23f}, 0.52f, 0x40805d, 0x72b441);
        for (int i = 0; i < 13; ++i)
        {
            const Vector3 node = Vector3{0.25f, 1, 0} + Around(i * kGoldenAngle, 0.34f, -0.09f);
            const Vector3 tip = node + Around(i * kGoldenAngle, b.Random(0.13f, 0.42f), 0.52f);
            b.Stem({node, tip}, 0.045f, 0.024f, 0x6ab045, Paint::Stem, 6, 0.49f);
            b.Oval(tip, {0.067f, 0.13f, 0.064f}, 0xf07f5b, Paint::Fruit, 6, 0.54f);
        }
    }
    Scree(b, arch ? 2.27f : 1.36f, base, highlight);
}

void Geode(PlantBuilder& b)
{
    constexpr uint32_t kShale = 0x413459;
    b.Crag({}, {1.46f, 0.72f, 1.22f}, kShale, 0, 0.92f, 11);
    b.Crag({0, 0.28f, 0.47f}, {1.23f, 1.67f, 0.61f}, 0x614578, -0.19f, 0.47f, 9);
    b.Collider({-0.81f, 0.4f, 0}, {0.81f, 0.4f, 0}, 0.59f);
    const int count = 6 + static_cast<int>(b.Density * 12);
    for (int i = 0; i < count; ++i)
    {
        const float side = b.Random(-1.0f, 1.0f);
        const float depth = b.Random(-0.88f, 0.24f);
        const Vector3 node{side * 0.94f, 0.42f, depth};
        const float width = b.Random(0.13f, 0.28f);
        const float length = width * (7.4f + 2.3f * depth);
        const float lean = length * side * 0.48f;
        const uint32_t color = i % 3 ? 0x43f2dc : 0xba8cff;
        b.Crag(node, {width, length, width}, color, lean, 0.12f, 6);
        b.Crag(node + Vector3{lean * 0.66f, length * 0.66f, 0}, {0.84f * width, 0.35f * length, 0.84f * width},
            i % 3 ? 0x9dffff : 0xf5c1ff, 0.34f * lean, 0.056f, 6);
    }
    GroundCover(b, {-1.05f, 0.53f, -0.43f}, 0.51f, 0x2a9490, 0x62efe3, true);
    Scree(b, 1.41f, 0x6f618c, kShale);
}

void Kopje(PlantBuilder& b)
{
    constexpr uint32_t kOchre = 0xd99b58;
    constexpr uint32_t kClay = 0x985e37;
    b.Crag({-0.7f, 0, 0}, {1.41f, 1.62f, 1.21f}, kClay, -0.24f, 0.55f);
    b.Crag({0.91f, 0, 0.25f}, {1.19f, 1.38f, 1.29f}, kOchre, -0.36f, 0.78f);
    b.Crag({-0.21f, 1.23f, 0}, {1.31f, 1.39f, 0.91f}, 0xbf7a43, 0.27f, 0.61f);
    b.Crag({0.07f, 2.48f, 0}, {1.54f, 0.99f, 0.98f}, kOchre, 0.42f, 0.65f);
    b.Collider({-0.99f, 0.61f, 0}, {1.02f, 0.61f, 0}, 0.65f);
    b.Collider({0, 1.19f, 0}, {0.18f, 2.92f, 0}, 0.69f);
    Scree(b, 1.85f, kClay, kOchre);
    Grass(b, {-1.8f, 0, -0.44f}, 0.96f, 0xf3cb56, 0xbd6e1d);
    Grass(b, {0.53f, 0, -0.92f}, 0.69f, 0xf9df81, 0xcc902f);
    Grass(b, {1.12f, 1.16f, 0}, 0.52f, 0xe7bd38, 0xb49231);
}
} // namespace

void GrowRock(PlantBuilder& builder, int habitat)
{
    switch (habitat)
    {
    case 0:
    case 5:
    case 6:
        ForestStone(builder, habitat);
        break;
    case 1:
        JungleBasalt(builder);
        break;
    case 2:
    case 4:
    case 10:
        Strata(builder, habitat);
        break;
    case 3:
    case 8:
        Coast(builder, habitat == 8);
        break;
    case 7:
        Geode(builder);
        break;
    case 9:
        Kopje(builder);
        break;
    }
}
} // namespace GameEngine::ProcThreeTree
