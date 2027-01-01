#include "PlantBuilder.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <nlohmann/json.hpp>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Mathematics::Vector3;

constexpr float kTurn = 2 * std::numbers::pi_v<float>;
constexpr float kGoldenAngle = 2.39996323f;
constexpr uint32_t kRedwood = 0xb45b37;
constexpr Vector3 kUp{0, 1, 0};

float Ramp(float a, float b, float t)
{
    const float f = std::clamp((t - a) / (b - a), 0.0f, 1.0f);
    return f * f * (3 - 2 * f);
}

// Each spray has a lit crest above a drooping, deeply shaded skirt.
// The short blades emerge in pairs down the length of a curved twig.
void Spray(PlantBuilder& b, Vector3 hub, float span, float sun)
{
    const int count = 7 + int(6 * b.Density);
    const float sweep = 3.1f * hub.x + 1.7f * hub.z;
    for (int i = 0; i < count; ++i)
    {
        const float a = i * kGoldenAngle + sweep;
        const float height = float(i) / count;
        const float extent = span * (1.33f - height * 0.58f) * b.Random(0.71f, 1.19f);
        const auto axis = Vector3{std::cos(a), 0, std::sin(a)};
        const auto side = Vector3{-axis.z, 0, axis.x};
        const auto shoulder = hub + axis * (0.46f * extent) + kUp * (span * (0.09f + 0.23f * height));
        const auto end = hub + axis * extent + kUp * (span * (0.27f * height - 0.12f));
        b.Stem({hub, shoulder, end}, 0.037f, 0.011f, 0x757025, Paint::Stem, 5, 0.31f);
        const int blades = 5 + int(5 * b.Density);
        for (int j = 0; j < blades; ++j)
        {
            const float t = (j + 0.5f) / blades;
            const auto start = t < 0.5f ? hub + (shoulder - hub) * (2 * t) : shoulder + (end - shoulder) * (2 * t - 1);
            const float drift = std::sin(a * 2.7f + j * 1.36f);
            const float lift = std::lerp(0.067f, -0.136f, t) + 0.041f * drift;
            const auto tip = start + (axis * (0.18f + 0.046f * drift) + side * (j % 2 ? 0.146f : -0.146f) + kUp * lift) * span;
            const float light = 0.48f * sun + 0.55f * height + b.Random(-0.15f, 0.14f);
            const auto color = light > 0.91f ? 0xeff133 : light > 0.68f ? 0xb1be18 : light > 0.43f ? 0x779221 : 0x3c5026;
            b.Leaf(start, tip, span * (0.094f - 0.039f * t), color, Paint::Leaf, 0.044f * span, b.Random(-0.63f, 0.57f));
        }
    }
}

struct Limb
{
    float Height;
    float Angle;
    float Length;
    float Rise;
    float Girth;
    float SpraySize;
};

void Bough(PlantBuilder& b, const Limb& limb, float reach)
{
    const float turn = limb.Angle + b.Random(-0.059f, 0.069f);
    const auto out = Vector3{std::cos(turn), 0, std::sin(turn)};
    const auto across = Vector3{-out.z, 0, out.x};
    const auto base = out * 0.73f + kUp * limb.Height;
    const auto delta = out * (limb.Length * reach);
    const float rise = limb.Rise * b.Random(0.92f, 1.06f);
    const auto elbow = base + delta * 0.32f + kUp * (rise * 0.45f);
    const auto wrist = base + delta * 0.49f + kUp * (rise * 0.38f) + across * 0.089f;
    const auto knuckle = base + delta * 0.66f + kUp * (rise * 0.43f) + across * 0.22f;
    const auto fork = base + delta * 0.81f + kUp * (rise * 0.66f);
    const auto tip = base + delta + kUp * rise;
    b.Stem({base, elbow, wrist, knuckle, fork, tip}, limb.Girth, 0.104f, kRedwood, Paint::Bark, 16);
    const float sun = 0.55f - 0.39f * out.x;
    Spray(b, tip, limb.SpraySize, sun);
    for (int j = 0; j < 4; ++j)
    {
        const auto start = j == 0 ? wrist : j == 1 ? knuckle : fork;
        const auto bend = start + across * (j % 2 ? 0.23f : -0.19f) + out * (j % 2 ? 0.13f : 0.31f)
                        + kUp * (j % 2 ? 0.32f : 0.19f);
        const auto end = bend + across * b.Random(-0.64f, 0.67f) + out * ((j - 1.5f) * 0.42f) + kUp * b.Random(0.52f, 0.94f);
        b.Stem({start, bend, end}, limb.Girth * 0.227f, 0.033f, kRedwood, Paint::Bark, 9);
        Spray(b, end, limb.SpraySize * b.Random(0.56f, 0.93f), sun - 0.075f * j);
    }
}
} // namespace

void PlantBuilder::GrowSequoia()
{
    const float flare = m_Recipe.value("rootFlare", 1.0f);
    const float hollow = m_Recipe.value("hollowWidth", 1.0f);
    const float fracture = m_Recipe.value("crownBreak", 1.0f);
    const float relief = m_Recipe.value("barkRelief", 1.0f);
    const float reach = m_Recipe.value("limbReach", 1.0f);
    const float seed = Random(-0.35f, 0.35f);
    const int sides = 16 * (6 + int(13 * Detail));
    const int rows = 32 + int(108 * Detail);
    const int lip = sides / 16;
    constexpr float kHeight = 11.59f;
    auto& wood = m_Asset.Wood;
    Begin(Paint::Bark, kRedwood);
    const auto red = m_Color;
    const auto first = static_cast<uint32_t>(wood.Vertices.size());

    // A single corrugated wall runs from the roots to the splintered rim.
    // Raise the front and back of the first ring to cut the passage, then
    // connect those two lips through the dark interior of the trunk.
    const auto surface = [&](float a, float t) {
        const float x = -std::sin(a);
        const float front = -std::cos(a);
        const float gap = std::clamp(std::abs(x) / std::sin(kTurn / 16), 0.0f, 1.0f);
        // Short tongues of bark hang over the shoulders of the opening.
        const float chip = Ramp(0.17f, 0.94f, std::sin(51 * a + seed) + 0.34f * std::sin(23 * a));
        const float arch = (3.39f - 0.29f * chip) * (1 - 0.11f * gap - 0.89f * gap * gap * gap)
                           * (1 - 0.056f * gap * std::sin(33 * a + seed));
        const float crown = Ramp(0.21f, 0.51f, 0.45f + 0.44f * std::sin(12 * a + seed) + 0.115f * std::sin(24 * a)) * 0.63f
                          + 0.35f + 0.13f * std::sin(7 * a);
        const float y = kHeight * t + arch * (1 - t) * (1 - t) + crown * fracture * Ramp(0.87f, 1, t);
        const float h = y / kHeight;
        const float foot = std::max(0.0f, 1 - y / 6.7f);
        const float twist = a + 0.043f * std::sin(1.13f * y + 3 * a) + 0.17f * foot;
        const float channel = 0.5f + 0.5f * std::sin(12 * twist + seed);
        const float plane = 0.064f * std::sin(19 * twist + seed) + 0.037f * std::sin(36 * a - 0.56f * y);
        const float rib = relief * (plane + channel * channel * (0.119f + foot * 0.49f));
        const float r = 2.81f - 1.56f * h + rib + 0.16f * std::sin(h * (kTurn * 0.5f));
        const float heel = 1 - Ramp(0, 3.89f, y);
        const float knee = 1 - Ramp(0.1f, 1.02f, std::abs(y - 1.39f + 0.29f * std::sin(9 * a)));
        const float toes = 1 - Ramp(0, 0.88f, y);
        const float spread = flare * (foot * foot * 1.33f + heel * 0.59f + knee * 0.72f + toes * 0.44f + heel * channel * 0.71f);
        const float bank = Ramp(0.31f, 0.83f, std::abs(x));
        const float ridge = Ramp(0.16f, 0.62f, std::abs(x)) * (1 - bank);
        const float toe = 0.63f * heel * std::cos(a * 19 + y) + 0.31f * std::sin(9 * twist + y);
        const float width = std::lerp(1.0f, hollow, (1 - Ramp(0.38f, 0.89f, std::abs(x))) * (1 - Ramp(0, 5, y)));
        // Twist the front pair of flutes around the passage as they climb.
        // The displacement vanishes at the sill and in the crown.
        const float drift = 0.063f * std::sin(0.84f * y + 0.44f) * Ramp(0, 2, y) * (1 - Ramp(5, 9, y));
        const float sweep = 0.43f + 0.38f * foot - 0.37f * h;
        const float fold = 1 - Ramp(0.04f, 0.21f, std::abs(std::abs(x) - sweep));
        const float seam = fold * (1 - Ramp(4.1f, 8.6f, y));
        // Lift a curved knuckle from the fluted wall. The two toes share
        // both positions and UVs with the bank all the way to the ground.
        const float turn = std::abs(x) - (0.66f + 0.13f * std::sin(y * 2.4f + x));
        const float crest = 1 - Ramp(0.018f, 0.23f, std::abs(turn));
        const float toeRidge = 1 - Ramp(0.012f, 0.11f, std::abs(turn + 0.27f));
        const float knuckle = crest * (1.21f * knee + 0.92f * heel) + toeRidge * (0.94f * toes + 0.34f * knee);
        // Round the jambs by widening the middle of the opening. The
        // easing goes to zero at the same two endpoints on both lips.
        const float jamb = x * (1.0f + 0.72f * (1 - gap) * (1 - Ramp(0, 0.32f, t)));
        return Vector3{jamb * (r + spread * (0.36f + 0.64f * bank)) * width + drift, y,
                       front * (r + 0.38f * spread + ridge * (1.05f + toe) * foot + 1.08f * seam + knuckle * Ramp(0.35f, 0.58f, std::abs(x)))};
    };
    for (int row = 0; row <= rows; ++row)
    {
        const float t = float(row) / rows;
        for (int j = 0; j <= sides; ++j)
        {
            const float u = float(j) / sides;
            // Keep the chart seam on the flank, clear of both mouths.
            const float a = kTurn * float((j + sides / 4) % sides) / sides;
            const auto p = surface(a, t);
            const auto du = surface(a + 0.012f, t) - surface(a - 0.012f, t);
            const auto dv = surface(a, t + 0.004f) - surface(a, t - 0.004f);
            const auto n = Vector3::Cross(du, dv).NormalizeOr(kUp);
            const float sun = std::clamp(0.27f - 0.29f * n.x + 0.69f * n.y - p.x * 0.119f, 0.0f, 1.0f);
            const float face = 0.5f + 0.5f * std::cos(23 * a + 0.41f * p.y + seed);
            const float path = 0.43f + 0.38f * std::max(0.0f, 1 - p.y / 6.7f) - 0.37f * p.y / kHeight;
            const float flute = 1 - Ramp(0.014f, 0.15f, std::abs(std::abs(std::sin(a)) - path));
            const float ridge = flute * (1 - Ramp(4.7f, 8.44f, p.y)) * Ramp(0, 1.9f, p.y);
            const float beam = 1.14f * ridge * (0.73f + 0.27f * face) * (p.x < 0 ? 1 : 0.41f)
                              + sun * sun * (0.39f + 0.61f * face) * (1 - 0.61f * Ramp(5, 9, p.y)) * Ramp(-0.25f, 2.4f, p.y);
            const float cleft = 1 - Ramp(0.0f, 0.039f, std::abs(std::abs(std::sin(a)) - path - 0.14f));
            const float dark = (0.52f + 0.38f * face) * (1 - 0.57f * cleft);
            m_Color = {red.r * (dark + 2.34f * beam), red.g * (dark + 2.36f * beam), red.b * (dark + 1.78f * beam), 1};
            const float undercut = (1 - Ramp(0, 0.044f + 0.026f * face, t)) *
                                   (1 - Ramp(0.36f, 0.46f, std::abs(std::sin(a))));
            m_Color.r *= 1 - 0.77f * undercut;
            m_Color.g *= 1 - 0.70f * undercut;
            m_Color.b *= 1 - 0.46f * undercut;
            // Match vertical texel density to the circumference of the
            // fluted wall. The arch needs the actual height of the raised
            // lip. Keep half of the broken tip relief in the chart too,
            // so a splinter cannot drag an entire row toward its peak.
            const float h = std::lerp(p.y / kHeight, t, 0.48f * Ramp(0.45f, 0.86f, t));
            const float v = h * (0.35f + h * (0.26f + 0.104f * h));
            const float grain = u + 0.058f * std::sin(2 * a) * (h - 0.39f);
            Point(wood, p, n, {grain, v}, 0);
        }
        if (row)
            Connect(wood, sides);
    }
    // The arch and the knuckles share a lifted rim. Retain the flared
    // chart through the first quarter so the solver cannot pull grain
    // from one side of the opening across a neighboring toe.
    IndexTrunk(rows, sides, rows / 4);
    const auto ringIndex = [&](int row, int j) {
        return first + row * (sides + 1) + (j + 3 * sides / 4) % sides;
    };
    const auto ringPoint = [&](int row, int j) {
        const auto& p = wood.Vertices[ringIndex(row, j)].Position;
        return Vector3{p[0] / m_Spread, p[1] / m_Size, p[2] / m_Size};
    };
    Begin(Paint::Bark, 0x63554c);
    const auto charcoal = m_Color;
    const int depth = 14 + int(36 * Detail);
    for (int i = 0; i <= depth; ++i)
    {
        const float f = float(i) / depth;
        const float recess = std::sin(f * (kTurn * 0.5f));
        const auto start = wood.Vertices.size();
        float length = 0;
        Vector3 last;
        for (int j = -lip; j <= lip; ++j)
        {
            const auto p = ringPoint(0, j);
            const auto q = ringPoint(0, sides / 2 - j);
            auto point = p + (q - p) * f;
            if (i == depth)
                point = q;
            else if (i > 0)
            {
                point.x *= 1 - 0.70f * recess;
                point.y *= 1 - 0.607f * recess;
            }
            const float shade = 0.23f + 1.44f * (1 - recess);
            m_Color = {charcoal.r * shade, charcoal.g * shade, charcoal.b * shade, 1};
            const float side = float(j) / lip;
            if (j != -lip)
                length += (point - last).Length();
            last = point;
            Point(wood, point, {side, -1 + std::abs(side), 2 * f - 1}, {0, f}, 0);
            auto& v = wood.Vertices.back();
            v.TexCoords[0] = length;

            // Roll the outer grain into the passage. Both lips have exact
            // ring correspondences, including the chipped upper edge.
            const auto source = ringIndex(0, f < 0.5f ? j : sides / 2 - j);
            const auto& edge = wood.Vertices[source];
            const auto target = wood.Vertices.size() - 1;
            const float blend = Ramp(0, 0.36f + 0.12f * std::cos(j * kTurn * 5 / lip), recess);
            wood.TexCoords1[2 * target] = edge.TexCoords[0];
            wood.TexCoords1[2 * target + 1] = std::max(0.005f, edge.TexCoords[1] - recess * 0.034f);
            wood.Color0[4 * target + 3] = blend;
            Vector3 normal;
            for (int k = 0; k < 3; ++k)
            {
                auto& color = wood.Color0[4 * target + k];
                color = std::lerp(wood.Color0[4 * source + k], color, blend);
                normal[k] = std::lerp(edge.Normal[k], v.Normal[k], blend);
            }
            normal = normal.NormalizeOr(kUp);
            for (int k = 0; k < 3; ++k)
                v.Normal[k] = blend == 0 ? edge.Normal[k] : normal[k];
        }
        // The middle of the passage is much smaller than its entrance.
        // Measure the curve to keep texels even around both shoulders.
        for (size_t j = start; j < wood.Vertices.size(); ++j)
        {
            auto& u = wood.Vertices[j].TexCoords[0];
            const float width = std::min(0.96f, length / 10);
            u = (0.5f + width * (u / length - 0.5f)) * 0.25f;
        }
        if (i)
            Connect(wood, 2 * lip, true);
    }
    // Unfold each splinter in its own plane. A planar projection from
    // above would pinch all of the steep fractures into narrow streaks.
    Begin(Paint::Stem, 0x723e2a);
    const Vector3 center{0, kHeight - 0.22f, 0};
    for (int j = 0; j < sides; ++j)
    {
        const auto p = ringPoint(rows, j);
        const auto q = ringPoint(rows, j + 1);
        const auto tangent = (p - center).NormalizeOr(kUp);
        const auto normal = Vector3::Cross(tangent, q - center).NormalizeOr(kUp);
        const auto side = Vector3::Cross(normal, tangent);
        const float span = 0.78f / std::max((p - center).Length(), (q - center).Length());
        const auto firstCorner = static_cast<uint32_t>(wood.Vertices.size());
        for (auto corner : {center, p, q})
        {
            const auto delta = (corner - center) * span;
            Point(wood, corner, normal, {0.11f + Vector3::Dot(delta, tangent), 0.08f + Vector3::Dot(delta, side)}, 0);
        }
        wood.Indices.insert(wood.Indices.end(), {firstCorner, firstCorner + 1, firstCorner + 2});
    }
    Collider({0, 3.11f, 0}, {0, kHeight, 0}, 1.13f);
    for (float side : {-1.0f, 1.0f})
        Collider({side * 1.89f * hollow, 0, 0}, {side * 0.89f * hollow, 3.11f, 0}, 0.72f);

    // Interpolate on the same triangles as the flared trunk. A creeping
    // mat shares the surface through every fold, including at low detail.
    const auto onBark = [&](float angle, float height) {
        const float u = (1 + angle / kTurn) * sides;
        const int col = int(u) % sides;
        const float x = u - int(u);
        const float y = height * rows;
        const int row = int(y);
        const float f = y - row;
        const auto a = ringPoint(row, col), b = ringPoint(row, col + 1);
        const auto c = ringPoint(row + 1, col), d = ringPoint(row + 1, col + 1);
        return (x + f <= 1) ? a + (b - a) * x + (c - a) * f :
                              d + (c - d) * (1 - x) + (b - d) * (1 - f);
    };
    for (int i = 0; i < 15; ++i)
    {
        const float sign = i % 2 ? 1 : -1;
        const float angle = sign * (0.49f + (i / 2) * 0.41f);
        const float height = Random(0.14f, 0.382f);
        const float length = std::min(height - 0.006f, 0.18f + 0.065f * std::cos(i * kGoldenAngle));
        const int half = 2 + int(5 * Detail);
        const int steps = 14 + int(38 * Detail);
        const auto center = [&](float t) {
            return angle + sign * (0.15f * t + 0.037f * std::sin(5 * t + i));
        };
        Begin(Paint::Moss, 0x879813);
        const auto mat = wood.Vertices.size();
        const auto tint = m_Color;
        for (int j = 0; j <= steps; ++j)
        {
            const float t = float(j) / steps;
            const float h = height - t * length;
            const float spread = std::sqrt(4 * t * (1 - t)) * (0.081f + 0.017f * std::sin(13 * t + i));
            for (int k = -half; k <= half; ++k)
            {
                const float f = float(k) / half;
                const float tuft = std::sin(27 * t + 5 * f + i) * std::cos(11 * f - 14 * t);
                const float turn = center(t) + f * (0.004f + spread * (1 + 0.13f * tuft));
                const auto p = onBark(turn, h);
                const auto du = onBark(turn + 0.01f, h) - onBark(turn - 0.01f, h);
                const auto dv = onBark(turn, h + 0.003f) - onBark(turn, h - 0.003f);
                const auto n = Vector3::Cross(du, dv).NormalizeOr(kUp);
                const float pile = (1 - f * f) * spread * (1.21f + 0.38f * tuft);
                const float light = std::clamp(0.84f + 0.39f * n.y - 0.35f * n.x + 0.32f * tuft - 0.23f * t, 0.31f, 1.61f);
                m_Color = {tint.r * light * light, tint.g * light, tint.b, 1};
                Point(wood, p + n * (pile - 0.017f), n, {0.5f + f * (0.014f + 1.69f * spread), 1 - t}, 0);
            }
            if (j)
                Connect(wood, half * 2, true);
        }
        MossFringe(mat, steps, half, 0.237f, false);
    }
    for (float side : {-1.0f, 1.0f})
        for (int i = 0; i < 21; ++i)
        {
            const float run = Random(0.45f, 5.19f);
            const auto soil = Vector3{side * run * flare, 0.033f, -4.39f + run * 0.13f};
            const float radius = Random(0.085f, 0.232f);
            MossCushion(soil, {1.38f * radius, radius, radius}, side, 0x606913, 0xcad62c);
            Grass(*this, soil, radius * 1.67f, 0xbfcd28, 0x70871b);
        }
    constexpr Limb kLimbs[] = {
        {6.91f, 3.18f, 4.12f, 0.94f, 0.44f, 1.29f}, {8.35f, 2.86f, 3.44f, 1.58f, 0.58f, 1.42f},
        {10.28f, 3.57f, 2.72f, 1.39f, 0.54f, 0.88f}, {7.89f, -0.09f, 3.87f, 1.64f, 0.59f, 1.46f},
        {9.39f, 0.24f, 3.36f, 1.68f, 0.53f, 1.38f}, {8.69f, 4.51f, 1.51f, 0.91f, 0.39f, 0.92f},
        {6.93f, 1.21f, 2.34f, 0.89f, 0.45f, 0.96f}, {9.84f, 1.94f, 1.87f, 1.13f, 0.42f, 0.89f}};
    for (float side : {-1.0f, 1.0f})
    {
        const Vector3 start{side * 1.23f, 6.37f, 0.53f};
        const Vector3 elbow{side * 2.37f, 6.42f, 0.68f};
        const Vector3 tip{side * 3.31f, 6.03f, 0.47f};
        Stem({start, elbow, tip}, 0.22f, 0.053f, kRedwood, Paint::Bark, 11);
        Spray(*this, tip, 0.82f, 0.18f);
    }
    for (const auto& limb : kLimbs)
        Bough(*this, limb, reach);

    // Divide the two front ribs above ground. Keep the inner toe outside
    // the passage even at the widest opening and the smallest root flare.
    for (float sign : {-1.0f, 1.0f})
    {
        const float span = 0.53f + 0.47f * flare;
        const float shift = 0.84f * (hollow - 1);
        const auto foot = [&](float x, float y, float z) {
            return Vector3{sign * (x * span + shift), y, z};
        };
        const float lift = sign < 0 ? 0.21f : 0;
        const auto trunk = foot(1.34f, 4.12f + lift, -1.32f);
        const auto shoulder = foot(1.61f, 2.92f + lift, -2.72f);
        const auto crest = foot(2.26f, 2.07f + lift, -3.76f);
        const auto heel = foot(3.43f, 1.36f, -4.36f);
        Stem({trunk, shoulder, crest, heel, foot(4.29f, 0.84f, -4.52f), foot(4.73f, 0.41f, -4.61f),
              foot(4.96f, 0, -4.75f)}, 0.56f, 0.314f, sign < 0 ? 0xd47338 : 0x984427, Paint::Bark, 20);
        Stem({shoulder, crest, foot(2.55f, 1.56f, -4.31f), foot(2.56f, 1.09f, -4.72f),
              foot(2.19f, 0.47f, -5.06f), foot(2.01f, 0, -5.27f)},
             0.44f, 0.242f, sign < 0 ? 0xd87a36 : 0xb4592d, Paint::Bark, 18);
        Stem({crest, foot(2.67f, 1.54f, -4.29f), foot(2.99f, 1.05f, -4.72f),
              foot(3.44f, 0.68f, -4.98f), foot(3.61f, 0.34f, -5.17f), foot(3.69f, 0, -5.28f)},
             0.32f, 0.19f, 0xb4542a, Paint::Bark, 16);
    }
}
}
