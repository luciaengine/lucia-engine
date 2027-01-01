#include "PlantBuilder.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Mathematics::Vector3;
constexpr float kTurn = 2 * std::numbers::pi_v<float>;

uint32_t Blend(uint32_t a, uint32_t b, float t)
{
    uint32_t result = 0;
    for (int shift : {0, 8, 16})
        result |= uint32_t(std::lerp(float((a >> shift) & 255), float((b >> shift) & 255), t)) << shift;
    return result;
}

// Slices carry lateral bend, height and girth. Horizontal sections keep the inside
// of a heavy bend open even when the radius is larger than the turn of the spine.
constexpr Vector3 kSpine[] = {
    {-0.30f, 0, 1.71f}, {-0.42f, 0.62f, 1.81f}, {-0.28f, 1.47f, 1.61f},
    {0.19f, 2.32f, 1.48f}, {0.93f, 3.14f, 1.52f}, {1.02f, 3.75f, 1.41f},
    {0.49f, 4.32f, 1.47f}, {-0.51f, 4.99f, 1.12f}, {-0.67f, 5.57f, 0.66f},
    {-0.43f, 6.08f, 0.43f}, {-0.53f, 6.65f, 0.33f}, {0.04f, 7.18f, 0.19f},
    {-0.10f, 7.92f, 0.05f}
};

struct TreeSection
{
    Vector3 Size;
    Vector3 Slope;
};

TreeSection Section(float t)
{
    constexpr auto last = int(std::size(kSpine)) - 1;
    const int i = std::min(int(t), last - 1);
    const float u = t - i;
    const auto a = kSpine[i], b = kSpine[i + 1];
    const auto left = (b - kSpine[std::max(0, i - 1)]) * 0.5f;
    const auto right = (kSpine[std::min(last, i + 2)] - a) * 0.5f;
    const auto cubic = (a - b) * 2 + left + right;
    const auto quadratic = (b - a) * 3 - left * 2 - right;
    return {a + ((cubic * u + quadratic) * u + left) * u, (cubic * (3 * u) + quadratic * 2) * u + left};
}

// Each tuft follows the slope of its host. The short hanging tips break up the lower edge.
void Lichen(PlantBuilder& b, Vector3 start, Vector3 end, float depth, bool lit)
{
    const int count = 4 + int((end - start).Length() * (3 + 5 * b.Detail));
    const auto dark = lit ? 0x728510 : 0x445716;
    const auto light = lit ? 0xd3dc29 : 0xacc523;
    for (int i = 0; i <= count; ++i)
    {
        const float t = float(i) / count;
        const float r = depth * (0.33f + 3.5f * t * (1 - t)) * b.Random(0.82f, 1.17f);
        const auto center = start + (end - start) * t + Vector3{0, r * 0.44f, b.Random(-0.06f, 0.06f)};
        b.Oval(center, {1.31f * r, r * 0.61f, r}, Blend(dark, light, b.Random(0.61f, 0.98f)), Paint::Moss, 6);
        const int sprays = 1 + int(b.Detail * 4);
        for (int j = 0; j < sprays; ++j)
        {
            const float side = (j + 0.5f) * 1.64f / sprays - 0.82f;
            const float crest = 0.23f - 0.34f * side * side + 0.14f * std::sin(i * 2.4f + j);
            const float fall = 1.19f + 0.26f * std::sin(i + j * 2.7f) - 0.31f * side * side;
            const auto base = center + Vector3{side, crest, -0.83f + 0.51f * side * side} * r;
            const float lean = 0.81f * side + 0.57f * std::sin(t * 5.3f) + (lit ? -0.38f : 0.15f);
            MossTuft(b, base, r * fall * 0.73f, lean, dark, Blend(dark, light, 0.78f + 0.22f * std::cos(i + j * 1.7f)));
        }
    }
}

// A buttress divides above the soil. Form two curved shoulders with their
// own landings so the inner arch stays open and both feet have real depth.
void Buttress(PlantBuilder& b, std::vector<Vector3> path, Vector3 landing, float radius, bool lit)
{
    for (size_t i = 1; i < path.size(); ++i)
        path[i].z += b.Random(-0.09f, 0.09f);
    b.Stem(path, radius, radius * 0.44f, lit ? 0xc97440 : 0x9b6653, Paint::Bark, 22);
    const auto a = path[1] + Vector3{0, radius * 0.76f, -radius * 0.31f};
    const auto c = path[2] + Vector3{0, radius * 0.62f, -radius * 0.44f};
    Lichen(b, a, c, radius * 0.32f, lit);

    const float fork = b.Random(0.35f, 0.48f);
    const auto shoulder = path[1] + (path[2] - path[1]) * fork;
    const auto span = landing - shoulder;
    const auto knuckle = shoulder + span * 0.43f + Vector3{0, radius * 0.41f, -radius * 0.24f};
    const auto heel = shoulder + span * 0.8f + Vector3{0, radius * 0.31f, -radius * 0.14f};
    b.Stem({path[1], shoulder, knuckle, heel, landing}, radius * 0.62f,
           radius * 0.32f, lit ? 0x995022 : 0x6d4029, Paint::Bark, 16);
}

void Roots(PlantBuilder& b)
{
    Buttress(b, {{-0.8f,1.3f,0}, {-2.29f,0.86f,0.14f}, {-3.18f,0.99f,0.1f}, {-3.93f,0.56f,-0.2f},
                 {-4.57f,0.39f,-0.53f}, {-4.89f,0,-0.52f}}, {-2.82f,0,-0.25f}, 0.44f, true);
    Buttress(b, {{-0.76f,2.1f,-0.42f}, {-1.85f,1.19f,-0.62f}, {-2.44f,0.56f,-0.67f},
                 {-3.21f,0.32f,-0.9f}, {-3.73f,0,-1.08f}}, {-2.73f,0,-1.17f}, 0.46f, true);

    // Keep an opening under the large shoulder and a second one farther back.
    Buttress(b, {{0.93f,2.38f,0.16f}, {1.89f,1.03f,-0.28f}, {2.76f,1.12f,-0.32f}, {3.32f,0.84f,-0.34f},
                 {3.72f,0.35f,-0.31f}, {4.13f,0,-0.32f}}, {2.16f,0,0.12f}, 0.55f, false);
    Buttress(b, {{2.08f,1.01f,0.17f}, {3.35f,0.77f,0.47f}, {4.25f,0.53f,0.52f}, {4.85f,0.40f,0.52f},
                 {5.16f,0,0.15f}}, {4.11f,0,0.21f}, 0.39f, false);
    Buttress(b, {{0.88f,2.85f,0.19f}, {0.48f,1.89f,-0.55f}, {1.12f,1.22f,-1.05f},
                 {1.85f,0.82f,-1.26f}, {2.63f,0,-1.15f}}, {1.75f,0,-1.41f}, 0.56f, false);

    Buttress(b, {{0.16f,2.77f,0.12f}, {-0.98f,1.87f,-0.88f}, {-1.46f,1.08f,-1.56f},
                 {-2.16f,0.65f,-1.62f}, {-2.65f,0,-1.74f}}, {-1.74f,0,-1.97f}, 0.58f, true);
    // Span the foreground fork with one continuous sweep. The grain
    // follows the arch from the left foot to the right, across its crown.
    const float crest = b.Random(1.085f, 1.18f);
    const float drift = b.Random(-0.09f, 0.09f);
    const auto arch = Vector3{-0.76f + drift,crest,-2.16f};
    b.Stem({{0.21f,2.82f,-0.17f}, {-0.42f,1.99f,-0.48f}, {-0.79f,1.51f,-1.21f}, arch},
           0.63f, 0.29f, 0xd58148, Paint::Bark, 20);
    const float left = b.Random(-1.99f,-1.85f);
    const float right = b.Random(0.85f,1.02f);
    b.Stem({{left,0,-2.15f},{-1.38f,0.43f,-2.23f},{-1.16f,0.92f,-2.24f}, arch,
            {-0.36f,0.91f,-2.19f},{0.04f,0.66f,-2.18f},{0.43f,0.34f,-2.14f},{right,0,-2.07f}},
           0.329f, 0.326f, 0xdf8c53, Paint::Bark, 28);
    b.Stem({{-0.66f,1.31f,-1.08f}, {-0.14f,1.01f,-1.5f}, {0.61f,0.48f,-1.67f},{1.27f,0,-1.74f}},
           0.37f, 0.214f, 0xb36a43, Paint::Bark, 16);
    Lichen(b, arch + Vector3{-0.35f,0.33f,0}, arch + Vector3{0.12f,0.46f,0}, 0.18f, true);
    for (float x : {-2.7f, 0.12f, 1.88f})
        b.Stem({{0,1.25f,0.5f},{x * 0.47f,0.71f,1.56f},{x * 0.83f,0.54f,2.67f},{x,0,3.8f}},
               0.68f, 0.275f, 0x815137, Paint::Bark, 16);
    for (int i = 0; i < int(18 * b.Density); ++i)
    {
        const float x = b.Random(-4.83f, 4.35f);
        const float z = -2.57f + std::abs(x) * 0.23f;
        Grass(b, {x,0.12f,z}, b.Random(0.22f, 0.49f), x < 0 ? 0xffde30 : 0x93942b, 0x6e6c19);
    }
}

// A spray hangs from a branch end. Short, muted leaves turn back into the
// canopy. The longer blades at the front divide the light into a few large planes.
void Spray(PlantBuilder& b, Vector3 hub, float size, float sun, float lean)
{
    const auto cool = Blend(0x2d512e, 0x797714, sun);
    const auto olive = Blend(0x789131, 0xe0b912, sun);
    const auto glow = Blend(0xb6b52b, 0xffe445, sun);
    const int count = 3 + int(b.Density * 4);
    for (int i = 0; i < count; ++i)
    {
        const float turn = kTurn * i / count + b.Random(-0.3f, 0.3f);
        const float length = size * b.Random(0.65f, 0.96f);
        const auto tip = hub + Vector3{std::cos(turn), b.Random(-0.85f, -0.21f), std::sin(turn) + 0.47f} * length;
        b.Leaf(hub, tip, length * 0.31f, i % 2 ? cool : Blend(0x1e310e, olive, 0.14f),
               Paint::Leaf, 0.067f * length, b.Random(-0.8f, 0.8f));
    }
    const float sweep = std::sin(4.5f * hub.x + 2.71f * hub.y);
    const auto start = hub + Vector3{0, 0.05f, -0.08f} * size;
    for (int i = 0; i < 6; ++i)
    {
        constexpr float angles[] = {2.81f, 0.53f, 3.41f, -0.26f, -1.07f, 3.96f};
        const float angle = angles[i] + lean + b.Random(-0.26f, 0.26f) + 0.37f * sweep;
        const float length = size * b.Random(0.78f, 1.21f) * (i < 2 ? 0.86f : 1.04f);
        const float z = i < 2 ? 0.18f : i < 4 ? -0.51f : -0.92f;
        const auto tip = start + Vector3{std::cos(angle), 0.52f * std::sin(angle), z} * length;
        const float light = std::clamp(0.55f - 0.38f * std::cos(angle) + b.Random(-0.15f, 0.14f), 0.0f, 1.0f);
        const auto color = light < 0.5f ? Blend(cool, olive, light * 2) : Blend(olive, glow, light * 2 - 1);
        const auto node = start + Vector3{0.15f * std::cos(angle), 0.13f * sweep, -0.075f * (i % 3)} * size;
        b.Leaf(node, tip, length * b.Random(0.254f, 0.361f), color, Paint::Leaf,
               b.Random(0.025f, 0.092f) * length, b.Random(-0.46f, 0.46f));
    }
}

void Limb(PlantBuilder& b, std::vector<Vector3> path, float radius, float size, float sun, float lean)
{
    for (size_t i = 1; i < path.size(); ++i)
        path[i] = path[i] + Vector3{b.Random(-0.08f,0.08f), b.Random(-0.061f,0.061f), b.Random(-0.08f,0.08f)};
    b.Stem(path, radius, 0.022f, Blend(0x744435, 0xbb652e, sun), Paint::Bark, 14);
    Spray(b, path.back(), size, sun, lean);
    if (radius < 0.16f)
        return;

    const auto elbow = path[path.size() - 3];
    for (float direction : {-1.0f, 1.0f})
    {
        const auto node = elbow + (path.back() - elbow) * 0.53f;
        const auto fork = node + Vector3{direction * size * 0.59f, 0.17f, size * 0.54f};
        const auto tip = fork + Vector3{direction * size * 0.22f, size * 0.34f, size * 0.37f};
        b.Stem({elbow, node, fork, tip}, radius * 0.29f, 0.018f, 0x774524, Paint::Bark, 9);
        Spray(b, tip, 0.68f * size, std::clamp(sun - direction * 0.39f, 0.0f, 1.0f), direction * 0.31f);
    }
}

void Branches(PlantBuilder& b)
{
    // The low reach dips under the weight of the leaves before turning up at the end.
    Limb(b, {{-0.44f,4.22f,0}, {-1.36f,4.52f,0.1f}, {-1.76f,4.36f,0.2f}, {-2.15f,3.8f,0.3f},
             {-2.73f,3.92f,0.31f}, {-3.29f,3.68f,0.3f}, {-3.88f,3.79f,0.37f}, {-4.07f,4.11f,0.42f}},
             0.32f, 1.12f, 0.87f, 0.48f);
    Limb(b, {{-2.69f,3.91f,0.3f}, {-2.46f,4.26f,0.25f}, {-2.65f,4.59f,0.03f}, {-3.16f,4.8f,-0.46f}},
             0.135f, 1.17f, 0.77f, 0.33f);
    Limb(b, {{-3.1f,3.76f,0.29f}, {-3.42f,3.68f,0.07f}, {-3.69f,3.23f,-0.12f}, {-3.91f,3.14f,-0.2f}},
             0.083f, 0.58f, 0.68f, 0.36f);

    Limb(b, {{0.14f,4.37f,-0.49f}, {-1.06f,4.9f,-0.57f}, {-1.48f,5.25f,-0.4f}, {-1.78f,5.91f,-0.42f},
             {-2.36f,6.03f,-0.42f}, {-2.72f,6.23f,-0.53f}, {-3.31f,5.86f,-0.65f}, {-3.91f,6.1f,-0.95f},
             {-4.14f,6.87f,-1.02f}}, 0.47f, 1.21f, 0.94f, 0.34f);
    Limb(b, {{-1.6f,5.67f,-0.43f}, {-1.61f,6.36f,-0.47f}, {-1.89f,6.72f,-0.89f}, {-1.95f,7.53f,-1.4f}},
             0.22f, 1.47f, 0.92f, 0.27f);
    Limb(b, {{-0.6f,5.49f,0.1f}, {-1.22f,6.61f,0.66f}, {-1.52f,7.17f,0.78f}, {-1.65f,7.86f,0.66f},
             {-2.28f,8.43f,0.36f}}, 0.31f, 1.24f, 0.88f, 0.21f);

    Limb(b, {{-0.64f,5.39f,0.07f}, {-0.21f,6.06f,-0.07f}, {0.74f,6.52f,-0.21f}, {1.07f,6.88f,-0.36f},
             {0.91f,7.46f,-1.51f}, {1.24f,8.61f,-1.86f}}, 0.28f, 1.59f, 0.71f, -0.11f);
    Limb(b, {{-0.5f,6.37f,0.09f}, {-0.21f,6.81f,0.1f}, {0.47f,7.18f,0.12f}, {0.73f,7.87f,0.41f},
             {1.16f,8.61f,0.32f}}, 0.23f, 1.06f, 0.76f, 0.12f);
    Limb(b, {{0,7.14f,0}, {-0.31f,7.6f,-0.29f}, {-0.69f,7.86f,-0.84f}, {-0.28f,8.43f,-1.21f}},
             0.15f, 1.19f, 0.91f, 0.4f);

    Limb(b, {{1.32f,3.67f,0.12f}, {1.35f,4.47f,0.13f}, {2.05f,5.1f,0.24f}, {2.18f,5.55f,0.3f},
             {1.86f,5.87f,0.27f}, {2.05f,6.38f,0.19f}, {2.44f,6.76f,0.29f}, {2.61f,7.39f,0.37f}},
             0.56f, 1.32f, 0.16f, -0.23f);
    Limb(b, {{1.89f,5.91f,0.3f}, {1.96f,6.39f,0.35f}, {1.71f,6.63f,0.32f}, {1.08f,6.48f,0.2f}},
             0.14f, 0.66f, 0.13f, -0.41f);
    Limb(b, {{1.55f,4.64f,0.1f}, {2.29f,5.01f,0.13f}, {2.85f,5.24f,0.16f}, {3.27f,5.16f,0.2f},
             {3.61f,5.5f,0.05f}, {4.08f,5.46f,-0.03f}, {4.63f,5.88f,-0.21f}, {5.02f,5.81f,-0.39f}},
             0.29f, 0.84f, 0.01f, -0.46f);
    Limb(b, {{2.31f,5.02f,0.08f}, {2.61f,5.47f,-0.19f}, {3.17f,5.81f,-0.41f}, {3.8f,6.59f,-0.9f},
             {4.06f,7.28f,-1.23f}}, 0.21f, 1.5f, 0.22f, -0.33f);
    Limb(b, {{3.05f,5.21f,0.17f}, {3.48f,4.71f,0.24f}, {4.02f,4.8f,0.28f}, {4.55f,4.5f,0.17f}},
             0.13f, 0.63f, 0.04f, -0.18f);
    Limb(b, {{1.1f,2.7f,0.69f}, {1.89f,2.97f,0.92f}, {2.46f,3.26f,1.08f}, {2.88f,3.33f,1.16f}},
             0.16f, 1.0f, 0.0f, -0.21f);

    // Shaded, lower forks extend the foliage downward in overlapping tiers.
    // These are behind the primary sprays, so the top planes catch the sun.
    Limb(b, {{-3.68f,6.03f,-0.8f}, {-3.02f,6.27f,0}, {-2.46f,6.45f,0.69f}},
             0.109f, 1.12f, 0.36f, 0.12f);
    Limb(b, {{-3.42f,5.91f,-0.64f}, {-3.62f,5.66f,-0.29f}, {-4.3f,5.71f,0.11f}},
             0.101f, 0.93f, 0.54f, 0.37f);
    Limb(b, {{-3.34f,3.76f,0.38f}, {-3.67f,3.48f,0.47f}, {-4.13f,3.38f,0.51f}},
             0.092f, 0.87f, 0.52f, 0.24f);
    Limb(b, {{-1.42f,4.49f,0.22f}, {-1.84f,4.86f,0.53f}, {-2.29f,4.89f,0.76f}},
             0.112f, 0.82f, 0.28f, 0.09f);
    Limb(b, {{0.12f,6.19f,0.05f}, {0.25f,6.67f,0.19f}, {0.69f,7.23f,0.03f}},
             0.126f, 1.24f, 0.17f, -0.18f);
    Limb(b, {{3.63f,5.49f,0.04f}, {3.91f,5.92f,0.23f}, {4.05f,6.19f,0.49f}},
             0.116f, 1.29f, 0.03f, -0.16f);
    Limb(b, {{3.39f,5.31f,0.08f}, {3.13f,5.83f,0.16f}, {3.15f,6.55f,0.21f}},
             0.13f, 1.09f, 0.16f, 0.24f);
    Limb(b, {{0.93f,6.71f,-0.4f}, {1.14f,7.01f,-0.67f}, {1.23f,7.63f,-1.34f}},
             0.103f, 0.91f, 0.05f, 0.11f);
    Limb(b, {{3.63f,5.51f,-0.12f}, {4.31f,5.73f,0.27f}, {4.54f,5.53f,0.32f}},
             0.087f, 0.81f, 0.09f, -0.28f);
    Limb(b, {{-1.42f,5.57f,-0.27f}, {-1.59f,5.86f,0.16f}, {-1.86f,6.45f,0.38f}},
             0.102f, 1.06f, 0.44f, 0.36f);
    for (float side : {-1.0f, 1.0f})
        Limb(b, {{-0.49f,5.51f,0.27f}, {side * 0.42f,5.99f,1.11f}, {side * 0.69f,6.31f,2.12f},
                 {side * 1.48f,6.58f,2.89f}, {side * 1.75f,7.12f,3.36f}}, 0.34f, 1.18f, 0.33f - side * 0.27f, side * 0.29f);
}
}

void PlantBuilder::Shelf(Vector3 center, float radius)
{
    struct Ring
    {
        float Width;
        float Height;
        uint32_t Tint;
    };
    constexpr Ring rings[] = {
        {0.005f,0.34f,0xfb8a2f}, {0.27f,0.29f,0xed6723}, {0.59f,0.17f,0xcd4316}, {0.95f,0.052f,0xea5d1f},
        {0.99f,0.016f,0xffe6b9}, {1,-0.056f,0xffd9a8}, {0.91f,-0.081f,0xffc787},
        {0.87f,-0.105f,0xd07f3d}, {0.44f,-0.36f,0xac4c18}, {0.005f,-0.48f,0x8c421b}
    };
    const int sides = 10 + int(32 * Detail);
    const float spread = m_Spread / m_Size;
    const auto position = [&](size_t i, int j)
    {
        const float a = j == sides ? 0 : kTurn * j / sides;
        const float wave = 0.041f * std::sin(a * 5) + 0.021f * std::cos(a * 9);
        const float x = std::cos(a) * rings[i].Width * (1 + wave);
        const float z = std::sin(a) * rings[i].Width * 0.84f;
        const float y = rings[i].Height - 0.156f * z + wave * rings[i].Width * 0.7f;
        return Vector3{x,y,z};
    };
    const auto distance = [spread](Vector3 a, Vector3 b)
    {
        auto delta = b - a;
        delta.x *= spread;
        return delta.Length();
    };

    // The lip turns through vertical at the pale outer ring. Projecting it
    // onto either cap would pinch the stripes and then reverse their winding.
    // Unroll each half with the same physical scale as the cap and underside.
    std::vector<float> rim(sides + 1);
    for (int j = 1; j <= sides; ++j)
        rim[j] = rim[j - 1] + distance(position(5, j - 1), position(5, j));
    const int split = sides / 2;
    const float scale = 0.94f / std::max(rim[split], rim[sides] - rim[split]);
    std::array<float, std::size(rings)> phases{};
    for (size_t i = 0; i < std::size(rings); ++i)
    {
        Begin(Paint::Rings, rings[i].Tint);
        phases[i] = m_Phase;
    }
    const auto band = [&](size_t first, size_t last, int start, int end, bool lip)
    {
        for (size_t i = first; i <= last; ++i)
        {
            Tint(rings[i].Tint);
            m_Phase = phases[i];
            const float slope = i < 4 ? 1.7f : i > 6 ? -1.3f : 0.3f;
            for (int j = start; j <= end; ++j)
            {
                const auto p = position(i, j);
                float across = (first == 0 ? -p.x : p.x) * spread;
                float along = p.z;
                if (lip)
                {
                    across = rim[j] - 0.5f * (rim[start] + rim[end]);
                    // Retain the painted stripe sampled by the front or
                    // back of the shelf, centered on the middle of its rim.
                    along = (start == 0 ? 0.84f : -0.84f) - 0.105f;
                    for (size_t row = first; row < i; ++row)
                        along += distance(position(row, j), position(row + 1, j));
                }
                Point(m_Asset.Wood, center + p * radius, {p.x,slope,p.z},
                      {0.5f + scale * across, 0.5f + scale * along}, 0);
            }
            if (i > first)
                Connect(m_Asset.Wood, end - start);
        }
    };
    band(0, 3, 0, sides, false);
    band(3, 6, 0, split, true);
    band(3, 6, split, sides, true);
    band(6, std::size(rings) - 1, 0, sides, false);
}

void PlantBuilder::GrowOak()
{
    const int sides = 17 + int(58 * Detail);
    const int rows = 18 + int(82 * Detail);
    const float phase = Random(-0.49f, 0.49f);
    const float bend = Random(0.94f, 1.06f);
    // Measure the bent spine in the same proportions as the emitted mesh.
    // A row covers more wood through the S bend than on the upright leader.
    const float spread = m_Spread / m_Size;
    std::vector<float> distance(rows + 1);
    auto previous = kSpine[0];
    for (int i = 1; i <= rows; ++i)
    {
        const auto section = Section(float(i) / rows * (std::size(kSpine) - 1)).Size;
        const auto delta = section - previous;
        distance[i] = distance[i - 1] + Vector3{delta.x * bend * spread, delta.y, delta.z}.Length();
        previous = section;
    }
    Begin(Paint::Bark, 0x71412e);
    for (int i = 0; i <= rows; ++i)
    {
        const float v = float(i) / rows;
        const auto [trunk, slope] = Section(v * (std::size(kSpine) - 1));
        const float alongGrain = distance[i] / distance.back();
        // Keep the full wrap across the exposed trunk. Narrow it gradually
        // above the fork, holding the sunlit front of the chart in place.
        const float leader = std::clamp((v - 0.56f) / 0.44f, 0.0f, 1.0f);
        const float wrap = 1 - 0.931f * leader * leader * (3 - 2 * leader);
        const float stretch = (1 - spread) / ((1 + spread) * 2 * kTurn);
        for (int j = 0; j <= sides; ++j)
        {
            const float u = float(j) / sides;
            const float angle = kTurn * u + 0.12f * std::sin(v * 14 + phase) + 0.027f * std::sin(24 * v + phase);
            const float x = std::cos(angle), z = -std::sin(angle);
            const float ridge = 7 * angle + 2.3f * v;
            const float hollow = 5 * angle - v;
            const float furrow = 0.054f * std::sin(ridge) + 0.038f * std::cos(hollow);
            const float radius = trunk.z * (1 + furrow);
            // Carry the sunlit plane through the S bend, then cool the next
            // ridge as it turns away from the light under the canopy.
            const float flute = std::clamp(0.5f + 6.0f * furrow, 0.0f, 1.0f);
            const float exposure = std::clamp(1.65f - v * 2.81f, 0.12f, 1.0f);
            const float sun = std::clamp(0.24f - 0.61f * x - 0.15f * z + 2.45f * furrow, 0.0f, 1.0f);
            // A strip of exposed wood runs up from the left root. Its edges
            // narrow into the darker upper fork, following the grain.
            const float edge = 0.341f + 0.024f * std::sin(v * 13.0f + phase);
            const float length = std::clamp(1.0f - std::abs(v - 0.212f) * 7.12f, 0.0f, 1.0f);
            const float streak = std::clamp(0.38f + length - std::abs(u - edge) * 29, 0.0f, 1.0f) * length;
            const auto shade = Blend(0x623d30, 0x936056, flute);
            const auto warm = Blend(0xa05a36, 0xffa968, exposure);
            Tint(Blend(Blend(shade, warm, sun), 0xffad6e, streak * 0.43f));
            const float foot = std::clamp(trunk.y * 0.79f, 0.0f, 1.0f);
            const float glow = 0.19f + foot * (0.81f + exposure * sun * (0.06f + 0.25f * flute) + streak * 0.13f);
            m_Color.r *= glow;
            m_Color.g *= glow;
            m_Color.b *= glow;
            // Follow the elliptical section. Soften the angular derivative
            // of the flutes so the baked grain remains visible in side light.
            const float dr = trunk.z * (0.378f * std::cos(ridge) - 0.19f * std::sin(hollow)) * 0.58f;
            const Vector3 around{radius * z + dr * x, 0, (dr * z - radius * x) * 0.86f};
            const float taper = slope.z * (1 + furrow);
            const Vector3 along{bend * slope.x + taper * x, slope.y, taper * z * 0.86f};
            auto normal = Vector3::Cross(around, along);
            normal.y *= 0.53f;
            // Spread the grain over the broad faces and compress it at the sides.
            const float grain = u + (0.017f + stretch) * std::sin(2 * kTurn * u);
            Point(m_Asset.Wood, {trunk.x * bend + radius * x, trunk.y, radius * z * 0.86f},
                  normal, {std::lerp(0.25f, grain, wrap), alongGrain}, 0);
        }
        if (i)
            Connect(m_Asset.Wood, sides);
    }
    IndexTrunk(rows, sides);
    for (size_t i = 1; i < std::size(kSpine); ++i)
    {
        const auto a = kSpine[i - 1], b = kSpine[i];
        Collider({a.x * bend,a.y,0}, {b.x * bend,b.y,0}, b.z * 0.77f);
    }
    Roots(*this);
    Branches(*this);
    Lichen(*this, {0.38f,4.79f,-0.94f}, {1.57f,4.22f,-1.02f}, 0.26f, false);
    Lichen(*this, {-1.62f,2.04f,-0.92f}, {-0.69f,2.71f,-0.88f}, 0.22f, true);
    Lichen(*this, {-1.39f,1.24f,-1.85f}, {-1.04f,1.70f,-1.67f}, 0.22f, true);
    Lichen(*this, {-0.36f,1.16f,-2.29f}, {0.27f,0.92f,-2.14f}, 0.21f, true);
    Lichen(*this, {1.37f,4.86f,0.03f}, {2.01f,5.14f,-0.23f}, 0.14f, false);
    Lichen(*this, {-1.58f,5.77f,-0.55f}, {-0.91f,5.43f,-0.66f}, 0.11f, false);
    Lichen(*this, {2.29f,1.52f,-0.64f}, {3.03f,1.49f,-0.52f}, 0.16f, false);
    Lichen(*this, {-2.42f,0.81f,-1.98f}, {-1.83f,1.17f,-1.93f}, 0.17f, true);
    for (const auto& foot : {Vector3{-4.56f,0.07f,-0.83f}, Vector3{-2.19f,0.09f,-2.16f},
                             Vector3{1.37f,0.07f,-2.08f}, Vector3{2.83f,0.055f,-0.62f}, Vector3{4.81f,0.057f,0.03f}})
        Grass(*this, foot, 0.23f, foot.x < 0 ? 0xf6d935 : 0x8c9524, 0x707316);
    Shelf({1.94f,3.46f,-1.05f}, 0.488f);
    Shelf({1.43f,3.06f,-1.41f}, 0.49f);
    Shelf({1.37f,1.08f,-1.71f}, 0.39f);
}
}
