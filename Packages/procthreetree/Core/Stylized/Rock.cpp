#include "PlantBuilder.h"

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

// A cushion is one growing surface. The nap follows its shoulder and
// keeps the same light field and wind phase as the fibers beside it.
void PlantBuilder::MossCushion(Vector3 center, Vector3 radii, float lean, uint32_t shade, uint32_t light)
{
    Begin(Paint::Moss, shade);
    const auto dark = m_Color;
    Tint(light);
    const auto sun = m_Color;
    auto& mesh = m_Asset.Foliage;
    const float phase = kTurn * m_Phase;
    const float pendant = std::clamp(radii.y / radii.z - 1.0f, 0.0f, 1.0f);
    const float twist = Random(-0.31f, 0.39f);
    const float tilt = Random(-0.13f, 0.18f);
    const auto fiber = [&](float angle, float t, float lift, float offset, float glint, Vector2 uv, float flex) {
        const float a = angle + twist * t;
        const float x = std::cos(a), z = std::sin(a);
        const float arc = t * (0.25f * kTurn);
        // Strands keep falling past the lip while the bank curves back underneath.
        const float fall = std::max(0.0f, t - 0.81f);
        const float skirt = flex > 0 ? fall : 0;
        const float outward = t == 2 ? 0 : std::sin(arc) + 0.78f * skirt * skirt;
        const float rise = std::cos(arc);
        const float wave = 0.084f * std::sin(3 * a + phase) + 0.033f * std::cos(5 * a - phase);
        // Long, hanging ends draw together below the shoulder.
        const float taper = 1 - pendant * std::clamp((t - 0.55f) * 0.83f, 0.0f, 0.81f);
        const float span = outward * (1 + wave + lift) * taper;
        const float side = span * x - z * offset;
        const float depth = span * z + x * offset;
        const float bend = 0.56f * lean * (std::min(t, 1.0f) - 0.45f);
        const float underside = flex == 0 && rise < 0 ? 0.72f - 0.26f * pendant : 1;
        const float y = rise * (1 + lift) * underside + tilt * side + wave * outward * 0.43f - 0.60f * skirt;
        const auto p = center + Vector3{radii.x * (side + bend), radii.y * y, radii.z * depth};

        // Roll the normal from the crest to the skirt without a separate
        // specular edge on each thin blade. A broad highlight follows the ridge.
        const Vector3 normal{side * 0.49f - tilt, rise + 0.28f + skirt, depth * 0.63f};
        const float key = std::clamp(0.29f + 0.67f * rise - 0.18f * side + 0.12f * wave + glint, 0.0f, 1.0f);
        const float wash = std::clamp(0.83f + 0.31f * rise + glint, 0.47f, 1.21f);
        m_Color = {std::lerp(dark.r, sun.r, key) * wash, std::lerp(dark.g, sun.g, key) * wash,
                   std::lerp(dark.b, sun.b, key) * wash, 1};
        Point(mesh, p, normal, uv, flex);
    };

    // Close the bank behind its shoots. Continue the shoulder into a
    // shaded underside so no flat cut shows from below or between sprays.
    const int sectors = 9 + int(13 * Detail);
    const int rings = 5 + int(6 * Detail);
    for (int i = 0; i <= rings; ++i)
    {
        const float v = float(i) / rings;
        for (int j = 0; j <= sectors; ++j)
        {
            const float u = float(j) / sectors;
            // Allocate fewer texels to the compressed shoulder of the underside.
            const float along = v + 0.035f * std::sin(kTurn * v);
            fiber(phase + kTurn * (j % sectors) / sectors, 2 * v, -0.119f, 0, -0.018f, {u, along}, 0);
        }
        if (i == 1 || i == rings)
        {
            // Each pole needs just one triangle per sector.
            const auto first = static_cast<uint32_t>(mesh.Vertices.size()) - 2 * (sectors + 1);
            for (int j = 0; j < sectors; ++j)
            {
                const auto a = first + j;
                const auto b = a + sectors + 1;
                if (i == 1)
                    mesh.Indices.insert(mesh.Indices.end(), {a, b + 1, b});
                else
                    mesh.Indices.insert(mesh.Indices.end(), {a, a + 1, b});
            }
        }
        else if (i)
            Connect(mesh, sectors);
    }

    // Stagger the shoots radially and lift small families of them together.
    // The short upper sprays overlap the longer hanging fringe.
    const int count = std::max(14, int((23 + 99 * Detail) * Density));
    const int rows = 3 + int(6 * Detail);
    for (int i = 0; i < count; ++i)
    {
        const float a = i * kGoldenAngle + phase + Random(-0.067f, 0.067f);
        const float section = (i + 0.5f) / count;
        const float start = 0.023f + 0.733f * section;
        const float family = std::sin(a * 4 + phase);
        const float length = Random(0.43f, 0.627f) + 0.047f * family + 0.063f * pendant;
        const float spread = Random(0.029f, 0.056f);
        const float curl = Random(-0.096f, 0.096f);
        const float glint = Random(-0.08f, 0.081f);
        const float u = Random(0.15f, 0.85f);
        const float v = Random(0.017f, 0.27f);
        ++m_Asset.Stats.Leaves;
        for (int j = 0; j <= rows; ++j)
        {
            const float t = float(j) / rows;
            const float arch = 4 * t * (1 - t);
            const float lift = -0.139f + t * (0.198f + 0.061f * family) + arch * (0.099f + curl * 0.26f);
            const float width = spread * (0.17f + 0.87f * std::min(t * 3.0f, 1.0f) + 0.11f * arch) * (1 - 0.958f * t * t);
            for (float side : {-1.0f, 1.0f})
            {
                const float across = side * width;
                const Vector2 uv{u + across * 0.51f, v + t * length * 0.91f};
                fiber(a + curl * arch, start + length * t, lift, across, glint - across * 0.31f,
                      uv, 0.23f * t * t);
            }
            if (j)
                Connect(mesh, 1);
        }
    }
}

void PlantBuilder::WoodlandMoss(Vector3 origin, Vector3 radii)
{
    const auto position = [&](float x, float y, float z) {
        return origin + Vector3{x * radii.x, y * radii.y, z * radii.z};
    };
    const auto cushion = [&](Vector3 hub, float radius, float lean, bool shaded) {
        const auto shade = shaded ? 0x4c5c0c : 0x758511;
        const auto light = shaded ? 0x99ac15 : 0xe7ee33;
        MossCushion(hub, Vector3{1.13f, 0.66f, 1.01f} * radius, lean, shade, light);
    };

    // High overlapping hummocks soften the ridge. Bend the spore stalks
    // outward before they nod toward the ground.
    const int count = 19 + int(7 * Density);
    for (int i = 0; i < count; ++i)
    {
        const float angle = kGoldenAngle * i;
        const float r = std::sqrt(float(i) / count);
        const auto d = Around(angle, r, 0);
        const auto hub = position(d.x, 0.24f * d.x + 0.29f * (1 - r * r), d.z);
        const float radius = radii.x * Random(0.23f,0.33f);
        cushion(hub, radius, 0.53f * d.x - 0.34f, d.z > 0.18f);
        if (i % 4 == 0)
            continue;
        const float length = Random(0.35f, 0.65f) * radii.x;
        const float lean = 0.49f * d.x + Random(-0.17f,0.12f);
        const auto crest = hub + Vector3{lean,1,0.08f} * length;
        const auto end = crest + Vector3{lean * 0.19f + 0.042f,-0.05f,-0.061f} * length;
        Stem({hub, hub + Vector3{lean * 0.31f,0.68f,0} * length, crest, end},
               0.006f * radii.x, 0.003f * radii.x, 0x973b10, Paint::Stem, 7, 0.54f);
        // The entire capsule rides on the stalk tip. Giving it another
        // flutter phase would tear it free even in a light breeze.
        auto& wind = m_Asset.Foliage.TexCoords1;
        const auto first = wind.size();
        Oval(end, Vector3{0.016f, 0.029f, 0.017f} * radii.x, 0xe75a19, Paint::Fruit, 7, 0.54f);
        for (size_t j = first; j < wind.size(); j += 2)
        {
            wind[j] = wind[first - 2];
            wind[j + 1] = wind[first - 1];
        }
    }

    // Only a few banks spill down the front. Leave strips of bare stone
    // between them, with the longest tongue growing into the central cleft.
    constexpr float drops[] = {0.31f, 0.13f, 0.33f, 0.67f, 0.33f, 0.14f, 0.28f, 0.16f, 0.10f};
    for (int j = 0; j < int(std::size(drops)); ++j)
    {
        const float x = 0.227f * (j - 4);
        const float drop = drops[j] * Random(0.86f,1.08f);
        const int steps = 2 + int(drop * 7);
        const float edge = -0.91f + 0.36f * x * x;
        std::vector<Vector3> runner{position(x, 0.21f * x, edge * 0.49f)};
        for (int i = 0; i <= steps; ++i)
        {
            const float t = float(i) / steps;
            const auto hub = position(x - t * 0.11f, 0.23f * x + 0.092f - t * drop,
                                      edge - 0.41f * std::sqrt(t) - 0.21f * drop * t);
            const float radius = radii.x * (0.21f - 0.127f * t * t);
            runner.push_back(hub + Vector3{0,0,radius * 0.18f});
            const float sweep = 0.36f * x - 0.24f + 0.25f * std::sin(4 * t + j);
            const float taper = 1 - 0.32f * t;
            const auto shape = Vector3{1.15f * taper, 0.71f + 0.99f * drop * t, taper};
            MossCushion(hub, shape * radius, sweep, 0x475908, i > steps / 2 ? 0x939e12 : 0xd4e323);
        }
        Stem(runner, radii.x * 0.107f, radii.x * 0.028f, 0x63740c, Paint::Moss, 9, 0.065f);
    }
}

void PlantBuilder::Crag(Vector3 foot, Vector3 span, uint32_t color, float lean, float crown, int sides)
{
    constexpr int kMaxCorners = 12;
    sides = std::clamp(static_cast<int>(std::round(std::lerp(4.0f, static_cast<float>(sides), Detail))), 4, kMaxCorners);
    Mesh& mesh = m_Asset.Wood;
    Begin(Paint::Stone, color);
    const ColorLinear pigment = m_Color;
    const float phase = Random(0, kTurn);
    const float slope = Random(-0.15f, 0.15f);
    const Vector3 peak = foot + Vector3{lean, span.y, 0};
    std::array<Fracture, kMaxCorners> ribs{};
    // Consume a fixed number of samples so mesh detail never moves the next stone.
    std::array<std::array<float, 8>, kMaxCorners> lighting{};
    for (int i = 0; i < kMaxCorners; ++i)
    {
        for (auto& plane : lighting[i])
            plane = Random(0.85f, 1.07f);
        const float angle = phase - kTurn * (i + Random(-0.15f, 0.15f)) / sides;
        const Vector3 rim = Vector3{span.x * std::cos(angle), 0, span.z * std::sin(angle)} * Random(0.82f, 1.09f);
        const float bevel = Random(0.11f, 0.24f);
        const float seam = Random(0.54f, 0.76f) + std::cos(angle) * slope;
        auto& rib = ribs[i];
        rib.Base = foot + rim * Random(0.77f, 0.98f);
        rib.Heel = foot + (peak - foot) * bevel + rim;
        rib.Shoulder = foot + (peak - foot) * seam + rim * Random(0.78f, 1.0f);
        rib.Lip = foot + (peak - foot) * (0.95f + slope * std::cos(angle) * 0.4f) + rim * crown;
    }
    // Unfold each wall from the bottom edge through its bevels. Using the
    // physical lengths keeps thin shelves and long leaning crystals at the
    // same texel density in both directions. Each diagonal stays continuous.
    const auto scaled = [&](Vector3 delta)
    {
        return Vector3{delta.x * m_Spread, delta.y * m_Size, delta.z * m_Size};
    };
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
    }
    else
    {
        GroundCover(b, summit, 0.87f, 0x627f23, 0xb5c92e, !garden);
        GroundCover(b, {-1.09f, height * 0.48f, -0.32f}, 0.46f, 0x467226, 0x9abb23);
    }
    GroundCover(b, {0.66f, 0.051f, -0.92f}, 0.34f, 0x597922, 0xb5c92e);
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
