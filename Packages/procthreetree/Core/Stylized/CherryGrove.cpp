#include "PlantBuilder.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Mathematics::Vector3;

constexpr float kTurn = 2 * std::numbers::pi_v<float>;
constexpr float kGoldenAngle = 2.39996323f;
constexpr Vector3 kUp{0, 1, 0};
}

// Sweep a folded blade along an arch. Use the actual lateral distance for U
// so the central rib and the outer veins do not pinch at the ends.
void PlantBuilder::GroveBlade(Vector3 start, Vector3 end, Vector3 arch, float width, float roll, uint32_t color, Paint paint)
{
    Begin(paint, color);
    ++m_Asset.Stats.Leaves;
    const auto tint = m_Color;
    const bool ivory = paint == Paint::Petal;
    const float lean = std::sin(kTurn * m_Phase);
    width *= 1 + 0.13f * lean;
    const auto delta = end - start;
    const float length = std::max(0.01f, delta.Length());
    const int steps = 6 + int(13 * Detail);
    const int half = 2 + int(4 * Detail);
    auto& mesh = m_Asset.Foliage;
    for (int i = 0; i <= steps; ++i)
    {
        const float t = float(i) / steps;
        const float curve = 4 * t * (1 - t);
        const auto center = start + delta * t + arch * curve;
        const auto tangent = (delta + arch * (4 - 8 * t)).NormalizeOr(kUp);
        const auto side = Vector3::Cross(tangent, {0, 0, -1}).NormalizeOr({1, 0, 0});
        const float turn = roll * (0.53f + t) + 0.22f * lean * curve;
        const auto across = side * std::cos(turn) + Vector3::Cross(tangent, side) * std::sin(turn);
        const auto normal = Vector3::Cross(across, tangent);
        const float shape = ivory ? std::sqrt(curve) * (0.48f + 0.88f * t) : curve * (1.13f - 0.49f * t);
        const float span = width * (0.018f + shape);
        for (int j = -half; j <= half; ++j)
        {
            const float f = float(j) / half;
            const float fold = ivory ? 0.38f * f * f : -0.37f * std::abs(f);
            const float slope = ivory ? 0.76f * f : j == 0 ? 0 : std::copysign(0.37f, -f);
            const auto point = center + (across * f + normal * fold) * span;
            const float rim = j == half || j == -half ? 0.64f : 1;
            const float face = ivory ? 0.68f + 0.53f * curve + 0.29f * t : (j == 0 ? 1.5f : j > 0 ? 0.69f : 1.11f);
            m_Color = {tint.r * face * (ivory ? 1 : rim), tint.g * face * rim, tint.b * face * rim * rim, 1};
            Point(mesh, point, normal - across * slope, {0.5f + f * span / length, 0.076f * m_Phase + t * (0.91f - 0.042f * lean)}, 0.26f + 0.34f * t);
        }
        if (i)
            Connect(mesh, 2 * half);
    }
}

void PlantBuilder::WisteriaTrunk(const std::vector<Vector3>& path, float radius, uint32_t color)
{
    // Keep the entire braid on one surface. The flutes unwind and spread
    // outward near the soil, so a separate root cannot end across the grain.
    const int steps = 7 + int(22 * Detail);
    const int sides = 48 + int(108 * Detail);
    const int count = int(path.size()) - 1;
    const auto surface = [&](int i, float t, float angle) {
        const auto p = path[i];
        const auto q = path[i + 1];
        const auto start = (q - path[std::max(0, i - 1)]) * 0.5f;
        const auto end = (path[std::min(count, i + 2)] - p) * 0.5f;
        const auto center = p + (start + ((q - p) * 3 - start * 2 - end + ((p - q) * 2 + start + end) * t) * t) * t;
        const float h = center.y / path.back().y;
        const float foot = std::clamp(1 - center.y / 1.23f, 0.0f, 1.0f);
        const float turn = angle + 1.96f * h;
        const float rib = 0.5f + 0.5f * std::cos(7 * angle + 0.34f * std::sin(13 * h));
        const float thickness = radius * (1.13f - 0.63f * h - 0.46f * std::pow(h, 6.0f));
        const float heel = foot * foot * (3 - 2 * foot);
        const float toe = heel * (0.64f + 1.07f * rib) + 0.21f * foot * foot;
        const float r = thickness * (0.81f + 0.37f * rib) + toe;
        return center + Vector3{r * std::cos(turn), 0, -r * std::sin(turn)};
    };
    Begin(Paint::Bark, color);
    const auto base = m_Color;
    auto& wood = m_Asset.Wood;
    for (int row = 0; row <= count * steps; ++row)
    {
        const int i = std::min(row / steps, count - 1);
        const float t = float(row - steps * i) / steps;
        for (int j = 0; j <= sides; ++j)
        {
            const float u = float(j) / sides;
            const float a = j == sides ? 0 : kTurn * u;
            const auto point = surface(i, t, a);
            const auto du = surface(i, t, a + 0.012f) - surface(i, t, a - 0.012f);
            const auto dv = surface(i, t + 0.008f, a) - surface(i, t - 0.008f, a);
            const float light = 0.91f + 0.43f * std::cos(a * 7) + 0.18f * std::sin(a * 19 + point.y);
            const float h = point.y / path.back().y;
            m_Color = {base.r * light, base.g * light, base.b * light, 1};
            Point(wood, point, Vector3::Cross(du, dv), {u, h * (0.62f + h * 0.38f)}, 0);
        }
        if (row)
            Connect(wood, sides);
    }
    FitBarkChart(wood, wood.Vertices.size() - (count * steps + 1) * (sides + 1), count * steps, sides);
    CloseWoodTip(sides, kUp);
    for (int i = 0; i < count; ++i)
        Collider(path[i], path[i + 1], radius * (0.9f - 0.51f * i / count));
    for (int i = 0; i < 13; ++i)
    {
        const auto foot = surface(0, 0, kGoldenAngle * i);
        Grass(*this, foot, Random(0.13f, 0.31f), 0xb8c72a, 0x7d9227);
    }
}

void PlantBuilder::GrowMagnolia()
{
    // Fork the bare wood below the four blossom tiers. A lateral starts on
    // a parent node, so changes to the leader carry all its buds with it.
    const auto bud = [&](Vector3 from, Vector3 to, float scale) {
        const auto direction = (to - from).NormalizeOr(kUp);
        const auto axis = (direction + kUp * 0.68f).NormalizeOr(kUp);
        const auto end = to + axis * scale;
        const auto swell = (end + to) * 0.5f;
        const auto shoulder = to + axis * (0.42f * scale);
        Stem({from, from + (to - from) * 0.53f - kUp * 0.063f, to}, 0.034f, 0.016f, 0x7d3935, Paint::Bark, 7);
        Stem({to, shoulder, swell, end}, 0.067f * scale, 0.018f * scale, 0xe7a460, Paint::Petal, 10, 0.29f);
        for (int k = 0; k < 4; ++k)
        {
            const float angle = k * kTurn / 4;
            const auto side = Vector3{std::cos(angle), 0, std::sin(angle)};
            GroveBlade(to, end, side * (0.178f * scale), scale * 0.17f, -angle,
                       k == 3 ? 0xffe6c6 : 0xeab072, Paint::Petal);
        }
        GroveBlade(to, shoulder + Vector3{0.12f, 0, -0.06f}, {0, 0, -0.05f}, scale * 0.119f, 0.14f, 0x985230, Paint::Stem);
    };
    const auto flower = [&](Vector3 hub, float radius) {
        // Narrow base, broad spoon tips, and translucent folds around the heart.
        const float turn = Random(-0.18f, 0.18f);
        for (int k = 0; k < 9; ++k)
        {
            const float a = k * kTurn / 9 + turn + Random(-0.11f, 0.11f);
            const float reach = radius * Random(0.88f, 1.09f);
            const float lift = std::sin(a);
            const auto delta = Vector3{std::cos(a), lift * 0.86f + 0.09f, 0.54f * lift + Random(-0.17f, 0.13f)} * reach;
            const float bow = 0.19f - 0.16f * std::abs(lift);
            GroveBlade(hub, hub + delta, Vector3{0, bow, -0.096f} * reach, reach * 0.214f,
                       Random(-0.31f, 0.35f), k % 3 ? 0xfff3e8 : 0xffdfce, Paint::Petal);
        }
        const auto heart = hub + Vector3{0, 0.014f, -0.08f} * radius;
        for (int k = 0; k < 10 + int(13 * Detail); ++k)
        {
            const float spread = Random(0.036f, 0.195f);
            const float x = spread * std::cos(k * kGoldenAngle);
            const float z = spread * std::sin(k * kGoldenAngle);
            const auto tip = heart + Vector3{x, 0.42f - spread, z - 0.14f} * radius;
            Stem({heart, heart + (tip - heart) * 0.55f + Vector3{x, 0, z} * 0.21f, tip},
                 0.019f * radius, 0.009f * radius, k % 3 ? 0xff3946 : 0xa61639, Paint::Petal, 6, 0.32f);
            Oval(tip, Vector3{0.017f, 0.031f, 0.017f} * radius, k % 2 ? 0xffad43 : 0xff7533, Paint::Petal, 6, 0.38f);
        }
    };
    const float lean = Random(-0.09f, 0.09f);
    const auto spur = [&](Vector3 from, Vector3 reach, float size) {
        const auto node = from + reach * Random(0.87f, 1.08f);
        bud(from, node, size);
        const float side = reach.x < 0 ? 1 : -1;
        GroveBlade(from, from + Vector3{side * 0.2f, 0.24f, -0.16f}, {0, 0.047f, 0}, 0.066f, 0.4f, 0xa0a517, Paint::Grass);
    };
    const auto shoot = [&](std::vector<Vector3> branch, float width, float radius) {
        for (auto& node : branch)
            node.x += lean * node.y;
        if (branch.front().y == 0)
            Trunk(*this, branch, width, 0.038f, 0x793939, Paint::Bark);
        else
            Stem(branch, width, 0.023f, 0x82423c, Paint::Bark, 11);
        const int last = int(branch.size()) - 1;
        for (int i = 1; i < last; ++i)
        {
            const float angle = i * kGoldenAngle + branch.back().x;
            const auto side = Vector3{std::cos(angle), 0, std::sin(angle)};
            if (i == last - 1 || Random(0, 1) < Density * 0.58f)
                spur(branch[i], side * Random(0.27f, 0.59f) + kUp * 0.29f, Random(0.28f, 0.49f));
        }
        if (radius > 0)
            flower(branch.back(), radius);
        else
            spur(branch.back(), (branch.back() - branch[last - 1]) * 0.28f, Random(0.51f, 0.73f));
    };
    shoot({{0,0,0}, {-0.08f,1.08f,0}, {-0.42f,1.77f,0.12f}, {-0.09f,2.77f,0.27f},
           {-0.04f,3.54f,0.24f}, {-0.14f,4.52f,-0.06f}}, 0.128f, 0.99f);
    shoot({{-0.04f,3.54f,0.24f}, {0.42f,4.08f,0.43f}, {0.49f,4.47f,0.35f},
           {0.96f,4.81f,0.26f}, {1.21f,5.42f,0.16f}}, 0.069f, 0.83f);
    shoot({{0.11f,0,0}, {0.26f,1.39f,0.09f}, {0.66f,2.02f,0.04f},
           {1.29f,2.46f,0}, {1.58f,3.33f,-0.21f}}, 0.115f, 1.04f);
    shoot({{-0.17f,0,-0.12f}, {-0.49f,0.84f,-0.17f}, {-0.71f,1.47f,-0.21f},
           {-0.69f,2.21f,-0.36f}, {-0.84f,2.72f,-0.46f}}, 0.088f, 0.88f);
    shoot({{-0.42f,1.77f,0.12f}, {-0.58f,3.17f,0.47f}, {-0.91f,3.94f,0.45f}, {-1.43f,4.4f,0.39f}}, 0.056f, 0);
    shoot({{0.42f,4.08f,0.43f}, {1.12f,4.24f,0.52f}, {1.68f,4.46f,0.67f}, {2.21f,5.01f,0.54f}}, 0.057f, 0);
    shoot({{0.26f,1.39f,0.09f}, {0.89f,1.9f,-0.06f}, {1.88f,2.08f,-0.13f}, {2.39f,2.2f,-0.26f}}, 0.055f, 0);
    shoot({{-0.49f,0.84f,-0.17f}, {-0.91f,1.29f,-0.3f}, {-1.4f,1.53f,-0.37f}}, 0.049f, 0);
    shoot({{-0.14f,4.52f,-0.06f}, {-0.28f,5.44f,0}}, 0.049f, 0);
    shoot({{1.29f,2.46f,0}, {1.89f,2.86f,0.42f}, {2.42f,3.87f,0.51f}}, 0.051f, 0);
    shoot({{0,0,0.08f}, {0.56f,0.91f,0.42f}, {1.37f,1.48f,0.54f}}, 0.082f, 0);
    for (int i = -3; i <= 3; ++i)
        Grass(*this, {i * 0.28f, 0, -0.14f}, Random(0.29f, 0.55f), 0xc3ca41, 0x79932a);
}
}
