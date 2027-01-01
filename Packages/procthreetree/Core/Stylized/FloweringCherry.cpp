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
constexpr uint32_t kCherryWood = 0x804d3f;

// Center, height and half-width of successive cross sections. The two
// reversals carry the grain from the exposed root up to the open fork.
constexpr Vector3 kSections[] = {
    {-0.82f, 0, 1.66f}, {-0.68f, 0.42f, 1.58f}, {-0.34f, 0.94f, 1.30f},
    {0.09f, 1.52f, 1.01f}, {0.37f, 2.14f, 1.07f}, {0.33f, 2.79f, 1.02f},
    {-0.14f, 3.38f, 1.11f}, {-0.91f, 3.97f, 0.97f}, {-1.35f, 4.52f, 0.68f},
    {-1.28f, 4.98f, 0.47f}, {-0.98f, 5.33f, 0.35f}, {-0.57f, 5.56f, 0.28f},
    {-0.07f, 5.66f, 0.243f}, {0.47f, 5.51f, 0.207f}, {0.91f, 5.86f, 0.165f},
    {1.61f, 6.21f, 0.112f}, {2.56f, 6.63f, 0.034f}
};

Vector3 Section(int i, float t)
{
    const auto a = kSections[i];
    const auto b = kSections[i + 1];
    const auto da = (b - kSections[std::max(0, i - 1)]) * 0.5f;
    const auto db = (kSections[std::min(int(std::size(kSections)) - 1, i + 2)] - a) * 0.5f;
    return a + (da + ((b - a) * 3 - da * 2 - db + ((a - b) * 2 + da + db) * t) * t) * t;
}

void RootBank(PlantBuilder& b)
{
    // One return root arches back into the hill, leaving daylight beneath
    // the outer lip. Rear roots stay behind the trunk in the front view.
    const auto root = [&](std::vector<Vector3> path, float radius, float heel) {
        b.Stem(path, radius, heel, 0x925c45, Paint::Bark, 23);
    };
    root({{0.29f, 3.16f, 0}, {1.33f, 2.71f, 0}, {1.98f, 2.32f, 0.02f},
          {2.17f, 1.81f, 0.07f}, {2.15f, 1.19f, 0.11f}, {2.54f, 0.63f, 0.18f}, {3.41f, 0, 0.26f}}, 0.66f, 0.21f);
    root({{0.14f, 1.83f, -0.23f}, {0.33f, 0.89f, -0.46f}, {1.48f, 0.67f, -0.63f},
          {2.19f, 0.38f, -0.81f}, {2.65f, 0, -0.98f}}, 0.66f, 0.19f);
    root({{-0.05f, 1.44f, 0.09f}, {1.04f, 0.69f, 0}, {2.08f, 0.59f, 0.03f},
          {3.31f, 0.32f, 0.06f}, {4.17f, 0, 0.08f}}, 0.63f, 0.16f);
    root({{0.08f, 2.74f, 0}, {-0.81f, 2.04f, 0.04f}, {-1.72f, 1.59f, 0.03f}, {-2.67f, 1.17f, 0.05f},
          {-3.18f, 0.67f, 0.05f}, {-4.03f, 0.4f, 0.02f}, {-4.48f, 0, 0}}, 0.68f, 0.12f);
    for (int i = 0; i < 4; ++i)
    {
        const float side = (i - 1.5f) * 0.86f;
        root({{-0.5f, 1.64f, 0}, {side - 0.46f, 0.89f, 1.04f}, {side * 1.65f, 0.52f, 1.91f},
              {side * 1.87f, 0, 2.69f}}, 0.59f, 0.19f);
    }
    root({{-1.4f, 1.1f, 0.02f}, {-2.33f, 0.72f, 0.12f}, {-3.14f, 0.43f, 0.32f}, {-3.72f, 0, 0.41f}}, 0.63f, 0.28f);
    for (int i = 0; i < 19; ++i)
    {
        const float x = b.Random(-4.23f, 4.03f);
        const float size = b.Random(0.12f, 0.43f);
        b.Crag({x, 0, -2.14f + std::abs(x) * 0.41f}, {size, 1.14f * size, size * 0.84f},
               i % 2 ? 0x988074 : 0x645858, 0.08f);
    }
}

void MossSeam(PlantBuilder& b, Vector3 start, Vector3 end, float size)
{
    const int count = 2 + int((end - start).Length() / size);
    for (int i = 0; i <= count; ++i)
    {
        const float t = float(i) / count;
        const float sweep = std::sin(kTurn * t) * 0.38f + std::sin(17 * t) * 0.22f;
        const auto center = start + (end - start) * t + Vector3{0, sweep, 0.39f * std::cos(i * kGoldenAngle)} * size;
        const float r = size * b.Random(0.43f, 1.28f);
        const float lean = 0.51f * std::cos(i * kGoldenAngle) - 0.33f;
        b.MossCushion(center, Vector3{1.71f, 1.41f, 1.63f} * r, lean, 0x586511,
                      i % 3 ? 0xc3ca0c : 0xe7e935, {lean, 0.81f, -0.53f});
    }
}

void Spur(PlantBuilder& b, Vector3 node, Vector3 direction)
{
    const auto tip = node + direction;
    b.Stem({node, node + direction * 0.49f + Vector3{0, 0.078f, 0}, tip}, 0.044f, 0.013f, kCherryWood, Paint::Bark, 7);
    for (int j = 0; j < 4; ++j)
    {
        const auto base = node + direction * ((1.0f + j) / 4);
        const auto bud = base + Vector3{direction.x * 0.15f, b.Random(0.09f, 0.31f), b.Random(-0.15f, 0.1f)};
        b.Stem({base, bud}, 0.023f, 0.012f, 0x9a3e39, Paint::Stem, 5, 0.21f);
        b.Oval(bud, {0.078f, 0.11f, 0.077f}, j % 2 ? 0xf34568 : 0xff8292, Paint::Petal, 8, 0.39f);
        const auto leaf = base + Vector3{direction.x * 0.44f, j % 2 ? -0.18f : 0.19f, b.Random(-0.21f, 0.08f)};
        b.Leaf(base, leaf, 0.091f, j % 2 ? 0x8c9016 : 0xb9c332, Paint::Leaf, 0.092f);
    }
}
} // namespace

void PlantBuilder::CherryBloom(Vector3 hub, float radius, Vector3 face, uint32_t color)
{
    // The five overlapping petals share a wind phase. Keep a cleft in the
    // broad end and cup both edges around the fine filaments in the throat.
    Begin(Paint::Petal, color);
    radius *= m_Recipe.value("blossomSize", 1.0f);
    const float cup = m_Recipe.value("petalCup", 1.0f);
    const auto pink = m_Color;
    const auto phase = m_Phase;
    const auto right = Vector3::Cross(face, {0, 1, 0}).NormalizeOr({1, 0, 0});
    const auto up = Vector3::Cross(right, face);
    const int steps = 4 + int(8 * Detail);
    const int half = 1 + int(4 * Detail);
    Mesh& mesh = m_Asset.Foliage;
    for (int i = 0; i < 5; ++i)
    {
        const float angle = kTurn * (i * 0.2f + phase);
        const auto out = right * std::cos(angle) + up * std::sin(angle);
        const auto across = up * std::cos(angle) - right * std::sin(angle);
        const float reach = Random(0.88f, 1.12f);
        const float tilt = Random(0.06f, 0.42f);
        ++m_Asset.Stats.Leaves;
        for (int row = 0; row <= steps; ++row)
        {
            const float t = float(row) / steps;
            const float width = 0.023f + (0.173f + 0.319f * t) * std::sqrt(4 * t * (1 - t));
            for (int j = -half; j <= half; ++j)
            {
                const float f = float(j) / half;
                const float side = f * width;
                const float along = t * reach - 0.108f * t * t * std::max(0.0f, 1 - 4 * std::abs(side));
                const float curl = (t * tilt + 0.48f * side * side + side * 0.11f) * cup;
                const auto point = hub + (out * along + across * side + face * curl) * radius;
                const float edge = 0.49f + 0.69f * t + 0.18f * f * f;
                m_Color = {pink.r * (1.02f + 0.09f * t), pink.g * edge, pink.b * edge, 1};
                Point(mesh, point, face - across * side - out * (tilt * 0.5f), {0.5f + side, 0.88f * along}, 0.32f + t * 0.17f);
            }
            if (row)
                Connect(mesh, 2 * half);
        }
    }
    const auto filaments = mesh.Vertices.size();
    const auto center = hub + face * (0.069f * radius);
    Oval(center, Vector3{0.092f, 0.092f, 0.08f} * radius, 0xff6742, Paint::Fruit, 7, 0.32f);
    for (int k = 0; k < int(8 * Detail); ++k)
    {
        const auto ray = right * std::cos(k * kGoldenAngle) + up * std::sin(k * kGoldenAngle);
        const auto tip = center + (ray * 0.326f + face * 0.18f) * radius;
        Stem({center, tip}, 0.017f * radius, 0.011f * radius, 0xffb378, Paint::Stem, 3, 0.32f);
        Oval(tip, Vector3{0.035f, 0.035f, 0.035f} * radius, 0xffcb61, Paint::Fruit, 4, 0.32f);
    }
    for (size_t i = filaments; i < mesh.Vertices.size(); ++i)
        mesh.TexCoords1[i * 2 + 1] = phase;
}

void PlantBuilder::GrowCherry()
{
    const int sides = 25 + int(91 * Detail);
    const int steps = 2 + int(8 * Detail);
    const int sections = int(std::size(kSections)) - 1;
    const float bend = Random(0.93f, 1.06f);
    Begin(Paint::Bark, kCherryWood);
    const float phase = m_Phase * kTurn;
    // Rotate the same rings through the leading fork. Cutting the stem
    // horizontally here used to expose the end of one grain chart against another.
    constexpr float kTurnAtRing[] = {0,0,0,0,0,0,0,0,0,0.27f,0.86f,1.19f,1.58f,1.37f,1.01f,1.13f,1.16f};
    static_assert(std::size(kTurnAtRing) == std::size(kSections));
    const auto surface = [&](int i, float t, float angle) {
        const auto section = Section(i, t);
        const float turn = std::lerp(kTurnAtRing[i], kTurnAtRing[i + 1], t);
        const float z = 0.21f * std::clamp((i + t - 10) * 0.33f, 0.0f, 1.0f);
        const float sweep = section.y * 0.77f + angle;
        const float r = section.z * (1 + 0.061f * std::cos(7 * angle + sweep) + 0.036f * std::cos(5 * sweep + phase));
        // The two front buttresses grow out of the same rings as the
        // trunk. Carry the grain across the shoulder and flare at the soil.
        const float u = std::clamp(1 - section.y / 3.19f, 0.0f, 1.0f);
        const float spread = u * u * (3 - 2 * u);
        const float toe = u * u * u * u;
        const auto ridge = [&](float direction) {
            const float edge = 1 - std::cos(angle - direction);
            return spread / (1 + 41 * edge + 630 * edge * edge);
        };
        const float left = ridge(2.03f + 0.34f * u);
        const float right = ridge(1.69f - 0.61f * toe);
        const float radius = r + (0.83f + 0.39f * toe) * left + (0.68f + 0.46f * toe) * right;
        const float across = radius * std::cos(angle);
        return Vector3{section.x * bend + across * std::cos(turn), section.y - across * std::sin(turn),
                       z - 0.89f * radius * std::sin(angle)};
    };
    // Use the same world distance per texel around the trunk and along
    // its bend. Ease both dimensions across the flared heel to limit
    // shear where its perimeter grows rapidly. Do not spend extra texels
    // on the narrow, tapering leader.
    const auto density = [](float radius) { return std::sqrt(1.11f / std::max(radius, 1.11f)); };
    std::vector<float> arc(steps * sections + 1);
    auto previous = kSections[0];
    for (int row = 1; row <= steps * sections; ++row)
    {
        const int i = (row - 1) / steps;
        const auto current = Section(i, float(row - i * steps) / steps);
        auto delta = current - previous;
        delta.x *= bend;
        arc[row] = arc[row - 1] + delta.Length() * density(current.z);
        previous = current;
    }
    Tint(0x865248);
    const auto wood = m_Color;
    for (int row = 0; row <= steps * sections; ++row)
    {
        const int i = std::min(sections - 1, row / steps);
        const float t = float(row - i * steps) / steps;
        const auto section = Section(i, t);
        const float wrap = std::min(1.0f, kTurn * section.z * density(section.z) / arc.back());
        for (int j = 0; j <= sides; ++j)
        {
            const float u = float(j) / sides;
            const float grain = 0.5f + wrap * (u - 0.5f);
            const float a = kTurn * ((j == sides ? 0 : u) - 0.25f);
            const auto point = surface(i, t, a);
            const auto around = surface(i, t, a + 0.01f) - surface(i, t, a - 0.01f);
            const auto along = surface(i, t + 0.01f, a) - surface(i, t - 0.01f, a);
            const float sun = std::clamp(0.24f - 0.68f * std::cos(a) + 0.21f * std::cos(a * 8 + section.y), 0.0f, 1.0f);
            const float light = sun * std::clamp(1.37f - section.y * 0.35f, 0.18f, 1.0f);
            const float foot = std::clamp(0.43f + 1.29f * section.y, 0.43f, 1.0f);
            // Fractured planes break up the sunlight along the outer turn.
            const float twist = a + 0.12f * std::sin(section.y * 2.71f + phase);
            const float chip = std::cos(twist * 23 + 1.9f * section.y) * std::sin(section.y * 11 + 4 * a);
            const float bevel = std::clamp(1.0f + chip * 0.47f, 0.68f, 1.4f);
            const float flush = std::clamp(1.09f - 0.29f * section.y, 0.0f, 1.0f);
            m_Color = wood;
            m_Color.r *= foot * bevel * (0.68f + 0.14f * flush + 4.21f * light);
            m_Color.g *= foot * bevel * (0.61f + 0.12f * flush + 4.09f * light);
            m_Color.b *= foot * bevel * (0.58f + 1.59f * light);
            Point(m_Asset.Wood, point, Vector3::Cross(around, along).NormalizeOr({0, 0, -1}), {grain, arc[row] / arc.back()}, 0);
        }
        if (row)
            Connect(m_Asset.Wood, sides);
        if (row % steps == 0 && row < steps * sections)
            Collider({bend * kSections[i].x, kSections[i].y, 0}, {bend * kSections[i+1].x, kSections[i+1].y, 0},
                     section.z * 0.71f);
    }
    IndexTrunk(sections * steps, sides);
    CloseWoodTip(sides, {0.91f, 0.41f, 0});
    RootBank(*this);
    // Scaffold branches cross behind the main bend. Short laterals fork
    // back into the light, separating the four tiers of bloom.
    const auto limb = [&](std::vector<Vector3> path, float radius) {
        Stem(path, radius, 0.046f, kCherryWood, Paint::Bark, 15);
    };
    limb({{0.21f, 2.77f, 0}, {1.21f, 2.57f, 0.12f}, {2.07f, 2.4f, 0.3f}, {2.56f, 2.88f, 0.18f}, {3.11f, 2.78f, 0.12f},
          {3.71f, 3.21f, 0.04f}, {4.45f, 3.04f, 0}}, 0.29f);
    limb({{2.64f, 2.79f, 0.16f}, {3.17f, 2.42f, 0.07f}, {3.64f, 2.61f, -0.05f}, {4.24f, 2.48f, 0.06f}, {4.71f, 2.66f, 0}}, 0.103f);
    limb({{-2.48f, 3.54f, -0.12f}, {-2.85f, 3.89f, -0.49f}, {-3.52f, 3.63f, -0.61f}, {-4.34f, 3.95f, -0.31f}}, 0.112f);
    limb({{-1.75f, 5.51f, 0.06f}, {-2.37f, 5.21f, -0.1f}, {-2.95f, 5.29f, -0.27f}, {-3.17f, 5.81f, -0.31f}}, 0.077f);
    limb({{2.52f, 2.84f, 0.18f}, {3.16f, 2.4f, 0.29f}, {3.78f, 2.19f, 0.31f}, {4.28f, 1.94f, 0.28f}}, 0.113f);
    limb({{0, 3.58f, 0}, {0.82f, 4.24f, 0.17f}, {1.52f, 3.81f, 0.14f}, {2.07f, 4.09f, 0.2f}, {2.54f, 4.23f, 0.22f},
          {3.16f, 4.71f, 0.22f}, {4, 4.68f, 0.27f}}, 0.226f);
    limb({{2.5f, 4.21f, 0.23f}, {2.36f, 4.81f, 0.13f}, {1.68f, 4.98f, -0.03f}, {1.25f, 4.81f, -0.1f}}, 0.132f);
    limb({{-0.04f, 2.85f, 0}, {-1.09f, 3.34f, 0.16f}, {-1.78f, 3.24f, 0.18f}, {-2.37f, 3.74f, 0.25f},
          {-3.1f, 3.7f, 0.14f}, {-3.77f, 3.31f, 0.02f}}, 0.38f);
    limb({{-1.85f, 3.31f, 0.18f}, {-2.44f, 3.14f, 0.23f}, {-3.1f, 3.26f, 0.26f}, {-3.83f, 3.07f, 0.22f}, {-4.28f, 3.32f, 0}}, 0.125f);
    limb({{-1.34f, 4.45f, 0}, {-1.69f, 5.32f, -0.01f}, {-2.23f, 5.66f, 0.19f}, {-2.93f, 5.58f, 0.24f}, {-3.58f, 5.88f, 0}}, 0.235f);
    limb({{-0.66f, 5.49f, 0.14f}, {-1.12f, 6.07f, 0.12f}, {-1.13f, 6.56f, 0.04f}, {-2.29f, 6.92f, 0}}, 0.164f);
    limb({{0.91f, 5.86f, 0.24f}, {0.62f, 6.28f, 0.37f}, {-0.06f, 6.45f, -0.21f}}, 0.143f);

    // Each lateral carries a shaded fan of blossoms and a few larger,
    // fully open flowers. Rear fans continue around the crown in depth.
    const auto fan = [&](Vector3 hub, float span, float size, float yaw) {
        const Vector3 axis{std::cos(yaw), 0, std::sin(yaw)};
        const Vector3 front{axis.z, 0, -axis.x};
        const int count = 4 + int(7 * Density);
        const auto fork = hub + Vector3{0, 0.44f, 0};
        Stem({hub, fork - axis * (0.32f * span), fork - axis * span}, 0.097f, 0.028f, kCherryWood, Paint::Bark, 10);
        Stem({hub, fork + axis * (0.47f * span), fork + axis * span}, 0.093f, 0.03f, kCherryWood, Paint::Bark, 10);
        for (int i = 0; i < count; ++i)
        {
            const float t = (i + Random(0.07f, 0.93f)) * 2 / count - 1;
            const auto stalk = hub + axis * (t * span) + Vector3{0, 0.44f * std::min(1.0f, std::abs(t) * 2.7f), 0};
            const float lift = size * (0.52f - t * t * 0.73f + Random(-0.72f, 0.55f));
            const auto bloom = fork + axis * (t * span) + Vector3{0, lift, 0} + front * Random(-0.19f, 0.13f);
            const auto face = (front + axis * Random(-0.92f, 0.92f) + Vector3{0, Random(-0.51f, 0.81f), 0}).NormalizeOr(front);
            Stem({stalk, bloom}, 0.022f, 0.009f, 0xa54435, Paint::Stem, 4, 0.28f);
            CherryBloom(bloom, size * Random(0.77f, 1.15f), face, i % 3 ? 0xff8292 : 0xff5d73);
            if (i % 2 || i == 2)
            {
                const auto center = bloom + front * (0.66f * size) + Vector3{0, Random(-0.16f, 0.17f), 0};
                Stem({bloom, center}, 0.017f, 0.009f, 0xbd5345, Paint::Stem, 4, 0.28f);
                CherryBloom(center, size * Random(0.73f, 1.04f), (front + face).NormalizeOr(front),
                            i % 4 == 1 ? 0xffb5c3 : 0xffe6df);
            }
        }
    };
    fan({-3.54f, 3.48f, 0.09f}, 1.14f, 0.413f, -0.23f);
    fan({-2.37f, 3.71f, 0.18f}, 0.84f, 0.35f, 0.26f);
    fan({-1.6f, 3.96f, -0.68f}, 0.51f, 0.337f, -0.42f);
    fan({3.45f, 3.05f, 0.05f}, 1.31f, 0.395f, 0.16f);
    fan({2.17f, 4.56f, 0.13f}, 1.18f, 0.43f, -0.18f);
    fan({3.73f, 4.66f, 0.25f}, 1.03f, 0.39f, 0.15f);
    fan({-3.14f, 5.62f, 0.19f}, 0.87f, 0.37f, 0.31f);
    fan({-2.15f, 5.69f, 0.15f}, 0.81f, 0.37f, -0.11f);
    fan({-1.44f, 6.37f, 0.04f}, 1.01f, 0.45f, 0.18f);
    fan({0.15f, 6.31f, -0.14f}, 0.96f, 0.456f, -0.31f);
    fan({1.09f, 6.62f, 0.19f}, 0.95f, 0.434f, 0.12f);
    fan({2.09f, 6.55f, 0.17f}, 0.69f, 0.42f, -0.23f);
    for (int i = 0; i < 4; ++i)
    {
        const float side = i % 2 ? 1 : -1;
        const auto node = i < 2 ? Vector3{0.12f, 3.31f, 0} : Vector3{-1.14f, 4.92f, 0};
        const auto end = node + Vector3{side * 0.79f, 1.06f + (i < 2 ? 0.36f : -0.37f) * side, 2.27f};
        limb({node, node + Vector3{side * 0.27f, 0.55f, 1.05f}, end}, 0.192f);
        fan(end, 0.86f, 0.36f, side * 2.34f);
    }
    fan({-3.79f, 3.01f, -0.38f}, 0.58f, 0.31f, 0.13f);
    fan({4.02f, 2.54f, -0.09f}, 0.67f, 0.287f, -0.19f);
    fan({-0.01f, 5.93f, -0.05f}, 0.67f, 0.328f, 0.16f);
    // Short downward forks carry the smaller pendant blossoms under
    // the outer canopy, leaving the space between branches open.
    const auto spray = [&](Vector3 from, Vector3 end) {
        const auto fork = from + (end - from) * 0.58f + Vector3{0, -0.113f, 0};
        limb({from, fork, end}, 0.073f);
        fan(end, 0.49f, 0.234f, Random(-0.19f, 0.22f));
    };
    spray({1.61f, 6.21f, 0.29f}, {1.99f, 5.94f, 0.05f});
    spray({-2.23f, 5.66f, 0.19f}, {-2.92f, 5.23f, -0.26f});
    spray({2.56f, 2.88f, 0.18f}, {2.28f, 2.89f, -0.13f});
    spray({-2.37f, 3.74f, 0.25f}, {-1.35f, 3.61f, -0.89f});
    Spur(*this, {3.89f, 4.66f, 0.27f}, {0.87f, 0.28f, 0.02f});
    Spur(*this, {-3.77f, 3.31f, 0.02f}, {-0.77f, -0.13f, -0.22f});
    Spur(*this, {1.69f, 6.37f, -0.19f}, {0.04f, 0.97f, 0.17f});
    Spur(*this, {0.11f, 5.85f, -0.19f}, {-0.65f, 0.67f, -0.21f});
    Spur(*this, {-1.51f, 6.51f, -0.21f}, {0.5f, 0.97f, 0.05f});
    Spur(*this, {-2.92f, 3.72f, 0.04f}, {-0.55f, 0.58f, -0.11f});
    Spur(*this, {2.65f, 4.52f, 0.03f}, {-1.42f, 0.46f, 0.11f});
    Spur(*this, {-3.41f, 3.77f, 0.03f}, {-1.17f, 0.69f, 0});
    Spur(*this, {-3.52f, 5.89f, 0}, {-0.88f, 0.13f, 0});
    Spur(*this, {-2.19f, 6.85f, 0}, {-0.84f, 0.02f, 0});
    Spur(*this, {2.47f, 6.73f, 0}, {1.31f, -0.11f, 0.07f});
    Spur(*this, {3.68f, 3.28f, 0.04f}, {1.33f, 0.31f, 0.08f});
    Spur(*this, {3.76f, 2.19f, 0.29f}, {0.82f, -0.42f, -0.08f});
    Spur(*this, {-0.05f, 6.97f, -0.06f}, {0.79f, 0.65f, 0.02f});
    MossSeam(*this, {-2.86f, 1.63f, -0.42f}, {-0.68f, 2.72f, -0.66f}, 0.218f);
    MossSeam(*this, {0.82f, 3.39f, -0.87f}, {2.09f, 2.72f, -0.47f}, 0.184f);
    MossSeam(*this, {-4.03f, 0.58f, -0.31f}, {-2.67f, 1.41f, -0.45f}, 0.186f);
    MossSeam(*this, {-1.66f, 0.33f, -1.97f}, {-0.51f, 0.39f, -1.88f}, 0.213f);
    MossSeam(*this, {1.84f, 1.09f, 0}, {2.92f, 0.62f, -0.21f}, 0.131f);
    MossSeam(*this, {-1.01f, 4.66f, -0.64f}, {-0.19f, 3.89f, -0.79f}, 0.118f);
    MossSeam(*this, {0.61f, 4.26f, 0}, {1.13f, 4.23f, 0}, 0.082f);
    MossSeam(*this, {-1.32f, 0.41f, -2.01f}, {-0.85f, 0.68f, -1.7f}, 0.205f);
    MossSeam(*this, {1.19f, 0.33f, -1.83f}, {1.58f, 0.23f, -1.7f}, 0.14f);
    for (int i = 0; i < int(22 * Density); ++i)
    {
        const float side = i % 2 ? 1 : -1;
        const float t = Random(0.0f, 1.0f);
        Vector3 base = side > 0 ? Vector3{1.27f + 1.05f * t, 0.93f - 0.39f * t, -1.13f} :
                                        Vector3{-1.53f - t, 1.63f - 0.85f * t, -0.79f};
        base.y += Random(-0.109f, 0.081f);
        const auto tip = base + Vector3{Random(0.16f, 0.33f) * side, Random(-0.15f, 0.071f), -0.02f};
        Leaf(base, tip, 0.075f, i % 2 ? 0xff81a1 : 0xffd5de, Paint::Petal, 0.058f, Random(-0.7f, 0.7f));
    }
    for (int i = 0; i < int(67 * Density); ++i)
    {
        const bool falling = i < 9;
        const float side = i % 2 ? -1 : 1;
        const float x = side * Random(falling ? 2.78f : 0, 4.17f);
        const float height = falling ? Random(1.05f, 3.41f) : (i % 3 ? 0.12f : 0.22f);
        const Vector3 start{x, height, -2.36f + std::abs(x) * 0.37f};
        const auto tip = start + Vector3{side * Random(0.14f, 0.33f), falling ? Random(-0.11f, 0.2f) : 0.032f, 0.08f};
        Leaf(start, tip, 0.086f, i % 3 ? 0xffa4bd : 0xffd5d9, Paint::Petal, 0.027f, Random(-0.78f, 0.78f));
    }
}
}
