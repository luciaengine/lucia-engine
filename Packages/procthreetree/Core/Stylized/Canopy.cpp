#include "PlantBuilder.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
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

// Vary the length, arch and secondary toes of each buttress independently.
void Buttresses(PlantBuilder& b, Vector3 collar, float radius, float reach, uint32_t wood, bool moss = false)
{
    const float phase = b.Random(0, kTurn);
    for (int i = 0; i < 7; ++i)
    {
        const float angle = phase + kTurn * i / 7 + b.Random(-0.15f, 0.15f);
        const float side = i % 2 ? 1.0f : -1.0f;
        const float length = reach * b.Random(0.68f, 1.13f);
        const auto hip = collar + Radial(angle - 0.11f * side, length * 0.18f, -collar.y * 0.18f);
        const auto ankle = collar + Radial(angle + 0.09f * side, length * 0.33f, -collar.y * 0.42f);
        const auto knee = collar + Radial(angle + 0.17f * side, length * 0.54f, -collar.y * b.Random(0.28f, 0.61f));
        const auto toe = collar + Radial(angle, length * 0.79f, radius * 0.34f - collar.y);
        const auto end = collar + Radial(angle - 0.059f * side, length, -collar.y);
        b.Stem({collar, hip, ankle, knee, toe, end}, radius * 0.67f, 0.236f * radius, wood, Paint::Bark, 12);
        if (i % 3 != 1)
        {
            const Vector3 ridge = knee + Radial(angle + 1.35f, radius * 0.28f, radius * 0.08f);
            const Vector3 outer = toe + Radial(angle + 1.52f, length * 0.18f, 0);
            b.Stem({ankle, ridge, outer, end + Radial(angle + 1.63f, length * 0.33f, 0)},
                radius * 0.35f, radius * 0.152f, wood, Paint::Bark, 9);
        }
        if (moss)
        {
            for (int patch = 0; patch < 3; ++patch)
            {
                const Vector3 center = knee + (toe - knee) * (patch * 0.31f) + kUp * (radius * (0.293f - 0.08f * patch));
                b.MossCushion(center, Vector3{0.37f, 0.22f, 0.34f} * radius, side, 0x426229, patch % 2 ? 0x93ad43 : 0xb7c634);
            }
            Grass(b, toe, radius * 0.43f, 0xb5c82f, 0x658829);
        }
    }
}

} // namespace

void Trunk(PlantBuilder& b, const std::vector<Vector3>& path, float base, float tip, uint32_t wood, Paint surface)
{
    b.Stem(path, base, tip, wood, surface, 16);
    for (size_t i = 1; i < path.size(); ++i)
    {
        const float fraction = (static_cast<float>(i) - 0.5f) / static_cast<float>(path.size() - 1);
        b.Collider(path[i - 1], path[i], std::lerp(base, tip, fraction) * 0.85f);
    }
}

void Rosette(PlantBuilder& b, Vector3 hub, float spread, float rise, float bow, float width, int count, uint32_t dark, uint32_t light, Paint surface)
{
    const float phase = b.Random(0, kTurn);
    const int leaves = std::max(3, static_cast<int>(count * b.Density));
    for (int i = 0; i < leaves; ++i)
    {
        const float fan = std::sin(phase + 1.31f * i);
        const float angle = phase + kGoldenAngle * i + 0.19f * fan;
        const float length = b.Random(0.63f, 1.17f);
        const Vector3 tip = hub + Radial(angle, length * spread, rise + spread * (b.Random(-0.15f, 0.2f) + 0.071f * fan));
        const float roll = b.Random(-0.85f, 0.85f);
        b.Leaf(hub, tip, width * length, fan + 0.42f * std::cos(angle) < -0.44f ? dark : light, surface, bow * length, roll);
    }
}

namespace
{
void Tassel(PlantBuilder& b, Vector3 hub, float length, uint32_t color, uint32_t highlight, float width, bool petals)
{
    const Vector3 middle = hub + Radial(b.Random(0, kTurn), length * 0.08f, -length * 0.44f);
    const Vector3 end = hub + Radial(b.Random(0, kTurn), length * 0.09f, -length);
    b.Stem({hub, middle, end}, width * 0.32f, width * 0.04f, color, Paint::Stem, 5, 0.55f);
    const int count = 6 + static_cast<int>(b.Density * 7);
    for (int i = 0; i < count; ++i)
    {
        const float fraction = static_cast<float>(i) / count;
        const float scale = 1.0f - 0.62f * fraction;
        const Vector3 node = fraction < 0.5f ? hub + (middle - hub) * (2 * fraction) : middle + (end - middle) * (2 * fraction - 1);
        const Vector3 tip = node + Radial(kGoldenAngle * i, width * 1.9f * scale, -length * (petals ? 0.17f : 0.31f) * scale);
        b.Leaf(node, tip, width * scale, i % 3 ? color : highlight, petals ? Paint::Petal : Paint::Leaf, width * 0.4f, b.Random(-0.75f, 0.75f));
    }
}

enum class Crown
{
    Maple, Willow, Jungle, Coral, Ironwood, Rose, Mangrove, Silver, Hibiscus, SnowPine,
    Wisteria, Cedar, Cypress, Strawberry, Baobab, Acacia, Swamp, Lantern
};

struct Palette
{
    uint32_t Wood;
    uint32_t Shade;
    uint32_t Leaf;
    uint32_t Sun;
};

struct CanopyStyle
{
    Crown Form;
    Palette Colors;
    float Spread;
    float Depth;
    float Height;
    int Arms;
    float Lean = 0;
};

// Each bud carries its own whorl. The outer leaves extend beyond the shaded crown interior.
void Bud(PlantBuilder& b, const CanopyStyle& style, Vector3 hub, float radius, int index)
{
    const auto [wood, shade, leaf, sun] = style.Colors;
    const auto form = style.Form;
    const bool narrow = form == Crown::SnowPine || form == Crown::Cedar || form == Crown::Swamp;
    const bool exposed = form == Crown::Rose || form == Crown::Ironwood || form == Crown::Silver || form == Crown::Baobab;
    const float width = radius * (narrow ? 0.142f : form == Crown::Jungle ? 0.254f : 0.28f);
    constexpr float flatten = 0.33f;
    const Paint surface = narrow ? Paint::Pine : form == Crown::Wisteria ? Paint::Grass : Paint::Leaf;
    if (!exposed)
    {
        b.Oval(hub, Vector3{0.69f, flatten * 0.57f, 0.65f} * radius, shade, surface, 12, 0.17f);
        Rosette(b, hub, radius, -0.28f * radius, 0.11f * radius, width * 1.24f, narrow ? 16 : 12, shade, leaf, surface);
    }
    const Vector3 top = hub + kUp * (exposed ? 0 : radius * flatten * 0.72f);
    Rosette(b, top, radius * 0.89f, (exposed ? 0.36f : 0.08f) * radius, 0.13f * radius,
        width, narrow ? 14 : 9, leaf, sun, surface);
    if (form == Crown::Jungle)
    {
        const int leaves = 5 + static_cast<int>(b.Density * 11);
        for (int i = 0; i < leaves; ++i)
        {
            const float angle = i * kGoldenAngle + index;
            const float length = radius * b.Random(0.58f, 0.86f);
            const Vector3 start = hub + Radial(angle, length * 0.41f, radius * b.Random(0.1f, 0.28f));
            const Vector3 tip = start + Radial(angle, length, b.Random(-0.18f, 0.19f) * radius);
            b.Leaf(start, tip, length * 0.32f, i % 4 ? leaf : sun, Paint::Leaf, length * 0.16f, b.Random(-0.87f, 0.87f));
        }
    }
    if (form == Crown::Hibiscus)
    {
        if (index % 5 == 0)
        {
            const auto center = hub + Vector3{-0.09f, 0.13f, -0.75f} * radius;
            b.Stem({hub, center}, radius * 0.056f, radius * 0.03f, leaf, Paint::Stem, 6, 0.28f);
            b.Flower(center, radius * 0.69f, 0xffdb43, 5, 0xc72a23);
            const auto pollen = center + Vector3{-0.23f, 0.51f, -0.39f} * radius;
            b.Stem({center, pollen}, 0.032f, 0.022f, 0xdd2318, Paint::Petal, 5, 0.29f);
            b.Oval(pollen, Vector3{0.06f, 0.08f, 0.06f} * radius, 0xe43419, Paint::Petal, 7, 0.29f);
        }
        else if (index % 5 == 3)
            b.Leaf(top, top + Vector3{0.26f, 0.58f, -0.13f} * radius, radius * 0.093f, 0xff4526, Paint::Petal);
    }
    else if (form == Crown::Rose)
    {
        Rosette(b, hub, radius * 1.68f, -0.46f * radius, 0.63f * radius,
                radius * 0.39f, 9, shade, leaf);
        const auto tip = hub + Vector3{0.16f, 0.53f, -0.55f} * radius;
        b.Stem({hub, tip}, 0.053f, 0.031f, 0xb44c42, Paint::Stem, 7, 0.24f);
        if (index % 3 == 0)
            b.Flower(tip, radius * 1.19f, 0xff4878, 5, 0xffb432);
        else
            b.Oval(tip, Vector3{0.15f, 0.36f, 0.15f} * radius, 0xdb1c53, Paint::Petal, 10, 0.46f);
    }
    else if (form == Crown::Ironwood)
    {
        for (int i = 0; i < 4; ++i)
        {
            const auto bloom = top + Radial(i * kGoldenAngle - 1.57f, 0.59f * radius, radius * 0.39f);
            b.Flower(bloom, radius * 0.21f, i % 2 ? 0xbc4cb6 : 0xff90f1, 5, 0xb63244);
        }
    }
    else if (form == Crown::Maple)
    {
        for (int i = 0; i < 5; ++i)
        {
            const Vector3 center = top + Radial(i * kGoldenAngle, radius * 0.5f, 0.04f);
            for (int lobe = -2; lobe <= 2; ++lobe)
            {
                const Vector3 tip = center + Radial(i * kGoldenAngle + lobe * 0.55f, radius * (0.57f - 0.07f * std::abs(lobe)), radius * b.Random(0.0f, 0.25f));
                b.Leaf(center, tip, radius * 0.095f, i % 2 ? sun : leaf, Paint::Leaf, radius * 0.09f);
            }
        }
    }
    else if (form == Crown::Coral)
    {
        const auto fork = top + kUp * (radius * 0.43f);
        b.Stem({hub, fork}, radius * 0.084f, radius * 0.037f, wood, Paint::Bark, 6);
        const int florets = 5 + static_cast<int>(6 * b.Density);
        for (int i = 0; i < florets; ++i)
        {
            const float angle = i * kGoldenAngle;
            const float reach = b.Random(0.29f, 1.07f);
            const auto tip = fork + Radial(angle, radius * reach, radius * (1.21f - reach * 0.69f));
            const auto crook = (fork + tip) * 0.5f + kUp * (0.13f * radius);
            const auto anther = tip + (tip - fork) * 0.19f;
            b.Stem({fork, crook, tip}, radius * 0.054f, radius * 0.112f, i % 2 ? 0xff5028 : 0xe42412, Paint::Petal, 6, 0.7f);
            b.Stem({tip, anther}, 0.013f, 0.009f, 0xfc5413, Paint::Petal, 4, 0.7f);
            b.Oval(anther, {0.031f, 0.037f, 0.031f}, 0xffb534, Paint::Petal, 6, 0.67f);
        }
    }
    else if (form == Crown::SnowPine)
    {
        b.Oval(top + kUp * (0.066f * radius), Vector3{1.15f, 0.245f, 0.84f} * radius, kSnow, Paint::Snow, 21, 0.14f);
        for (int i = -1; i <= 1; ++i)
        {
            const auto clump = top + Vector3{0.483f * i, i ? 0.154f : 0.211f, 0.13f * i} * radius;
            b.Oval(clump, Vector3{0.569f, 0.213f, 0.57f} * radius, 0xf4f3ff, Paint::Snow, 15, 0.14f);
        }
    }
    else if (form == Crown::Wisteria || form == Crown::Swamp || form == Crown::Cedar)
    {
        const bool lilac = form == Crown::Wisteria;
        const bool moss = form == Crown::Swamp;
        const float length = lilac ? 3.18f : moss ? 2.97f : 1.71f;
        const int locks = moss ? 2 : 3;
        for (int i = 0; i < locks; ++i)
        {
            const Vector3 node = hub + Radial(i * kTurn / locks + index, radius * 0.48f, 0);
            const float size = length * b.Random(0.38f, 1.06f);
            Tassel(b, node, std::min(size, node.y * 0.82f), lilac ? 0xb275d4 : moss ? 0x90a69d : leaf,
                lilac ? 0xe9baff : moss ? 0xdce3c8 : sun, radius * (moss ? 0.047f : lilac ? 0.135f : 0.1f), lilac);
        }
    }
    else if (form == Crown::Jungle && index % 2 == 0)
    {
        const float length = b.Random(0.9f, 2.9f);
        const Vector3 low = hub + Vector3{0.22f, -length, 0};
        const Vector3 other = hub + Vector3{0.58f, 0, 0};
        b.Stem({hub, low, low + Vector3{0.24f, 0.06f, 0.04f}, other}, 0.036f, 0.03f, shade, Paint::Moss, 6, 0.45f);
        for (int i = 1; i < 7; ++i)
        {
            const Vector3 node = hub + (low - hub) * (i / 7.0f);
            b.Leaf(node, node + Vector3{i % 2 ? -0.13f : 0.13f, -0.22f, -0.07f}, 0.08f, leaf);
        }
    }
    else if (form == Crown::Lantern || form == Crown::Mangrove || form == Crown::Baobab ||
        form == Crown::Strawberry)
    {
        const bool longPod = form == Crown::Baobab || form == Crown::Mangrove;
        const bool glow = form == Crown::Lantern;
        const float length = longPod ? 0.44f : glow ? 0.29f : 0.16f;
        const uint32_t fruit = glow ? 0xffb620 : form == Crown::Strawberry ? 0xf35415 :
            form == Crown::Baobab ? 0xb26b32 : 0xbac547;
        const int count = longPod || glow ? 1 : 3;
        for (int i = 0; i < count; ++i)
        {
            const float widthScale = glow ? 0.21f : form == Crown::Mangrove ? 0.047f : 0.12f;
            const float drop = glow ? b.Random(0.61f, 0.82f) : b.Random(0.34f, 0.6f);
            const Vector3 pod = hub + Radial(i * kGoldenAngle - 1.5f, std::min(radius, 0.37f), -drop);
            b.Stem({hub, pod}, 0.024f, 0.012f, wood, Paint::Stem, 5, 0.25f);
            b.Oval(pod, {widthScale, length, widthScale}, fruit, Paint::Fruit, 14, 0.43f);
            if (glow)
            {
                const Vector3 pointed = pod - kUp * 0.41f;
                b.Stem({pod, pointed}, widthScale, 0.009f, 0xffda4c, Paint::Petal, 8, 0.5f);
                b.Oval(pod + Vector3{0, -0.07f, -0.12f}, {0.095f, 0.14f, 0.07f}, 0xfff8b1, Paint::Petal, 7, 0.5f);
            }
        }
    }
}

// A willow shoot droops progressively. Supporting stems follow the same nodes as
// the leaf pairs so a breeze can carry the ends without opening gaps at the base.
void WillowSpray(PlantBuilder& b, Vector3 hub, float angle, float length, float spread, const Palette& palette)
{
    const int strands = 4 + static_cast<int>(2.5f * b.Density);
    for (int i = 0; i < strands; ++i)
    {
        const float turn = angle + kGoldenAngle * i;
        const float scale = b.Random(0.72f, 1.22f);
        const float fall = std::min(length * scale, hub.y - 0.53f);
        const float reach = b.Random(0.37f, 1.06f) * spread;
        const float sway = b.Random(-0.41f, 0.37f);
        const auto blade = i % 3 == 0 ? palette.Shade : palette.Leaf;
        const int steps = 6 + static_cast<int>(fall * 2.26f);
        std::vector<Vector3> strand;
        for (int j = 0; j <= steps; ++j)
        {
            const float t = float(j) / steps;
            const float curve = 1 - std::pow(1 - t, 3.7f);
            const auto node = hub + Radial(turn + sway * t, curve * reach, 0.31f * reach * curve * (1 - t) - fall * t * t)
                                  + Vector3{0.11f * std::sin(kTurn * t) + sway * t * t, 0, 0};
            strand.push_back(node);
            const float width = (0.135f - 0.1f * t * t) * scale;
            const float drop = std::min(node.y - 0.12f, (0.41f + 0.33f * t) * scale);
            const float side = j % 2 == 0 ? 1 : -1;
            const auto end = node + Radial(turn + side * (0.48f + t * 0.57f),
                width * (2.26f - 0.83f * t), -drop);
            const auto color = (std::cos(turn) < -0.3f || i % 4 == 1) && j % 5 != 0 ? palette.Sun : blade;
            b.Leaf(node, end, width, color, Paint::Leaf, width * 0.66f, side * b.Random(0.12f, 0.53f));
        }
        b.Stem(strand, 0.019f, 0.003f, palette.Shade, Paint::Stem, 4, 0.61f);
    }
}

// Branch targets define negative spaces between the big forks. Secondary forks,
// stems, crown widths and the depth of each spray are grown independently.
struct Scaffold
{
    int Joint;
    Vector3 Tip;
    float Radius;
};

void WoodlandForks(PlantBuilder& b, const CanopyStyle& style, const std::vector<Vector3>& path, float radius)
{
    const bool willow = style.Form == Crown::Willow;
    const std::vector<Scaffold> frame = willow ? std::vector<Scaffold>{
        {1, {3.04f, 4.65f, -0.5f}, 1.04f}, {1, {2.13f, 5.37f, 1.65f}, 0.78f},
        {2, {-2.15f, 4.12f, -1.32f}, 0.89f}, {2, {-2.98f, 4.36f, 1.08f}, 0.86f},
        {3, {-2.87f, 5.94f, -0.11f}, 0.92f}, {3, {-1.06f, 5.03f, 2.67f}, 0.78f},
        {4, {-1.49f, 6.62f, -0.64f}, 0.91f}, {4, {0.37f, 7.79f, 1.02f}, 1.03f},
        {4, {1.19f, 7.48f, -1.17f}, 0.87f}, {4, {2.44f, 6.37f, 0.65f}, 0.75f}
    } : std::vector<Scaffold>{
        {1, {0.47f, 1.06f, -0.71f}, 0.29f}, {2, {4.82f, 1.61f, 0.23f}, 0.74f},
        {2, {3.15f, 2.83f, -0.96f}, 0.81f}, {3, {0.92f, 3.02f, 1.58f}, 0.57f},
        {3, {-1.21f, 2.48f, 0.65f}, 0.53f}, {4, {-0.84f, 3.56f, -0.36f}, 0.65f},
        {4, {0.55f, 4.57f, 1.45f}, 0.86f}, {4, {1.35f, 5.03f, -0.37f}, 1.08f},
        {4, {2.32f, 4.59f, 0.4f}, 0.68f}
    };
    int index = 0;
    for (const auto& arm : frame)
    {
        const auto base = path[arm.Joint];
        const auto& target = arm.Tip;
        const auto tip = Vector3{target.x * b.Shape, target.y, target.z * b.Shape}
                       + Radial(b.Random(0, kTurn), 0.19f, b.Random(-0.19f, 0.2f));
        const auto delta = tip - base;
        const float angle = std::atan2(delta.z, delta.x);
        const float size = arm.Radius * b.Random(0.91f, 1.06f);
        const bool sweeping = !willow && arm.Joint == 2;
        const float arch = willow ? size * 0.74f : sweeping ? 0.48f : 0.18f;
        const float limb = radius * size * (arm.Joint == 1 ? 0.62f : arm.Joint == 2 ? 0.45f : 0.32f);
        const auto elbow = base + delta * 0.31f + Radial(angle + 1.47f, 0.27f, arch);
        const auto joint = base + delta * 0.57f + Radial(angle - 1.52f, 0.18f, sweeping ? 0.08f : arch + 0.17f);
        const auto wrist = base + delta * 0.81f + Radial(angle + 1.32f, 0.17f, willow ? 0.55f : -0.08f);
        if (willow)
            b.Stem({base, elbow, joint, wrist, tip}, limb, limb * 0.09f, style.Colors.Wood, Paint::Bark, 12);
        else
        {
            const auto bend = (joint + wrist) * 0.5f + Radial(angle + 1.1f, 0.13f, -0.18f);
            const auto spur = (wrist + tip) * 0.5f + Radial(angle - 1.1f, 0.11f, 0.12f);
            b.Stem({base, elbow, joint, bend, wrist, spur, tip}, limb, limb * 0.08f, style.Colors.Wood, Paint::Bark, 12);
        }
        const int twigs = willow ? 2 : 5;
        for (int i = 0; i < twigs; ++i)
        {
            const auto from = i == 0 && !sweeping ? joint : i <= 1 && !willow ? wrist : tip;
            const float turn = angle + kTurn * i / twigs + b.Random(-0.39f, 0.43f);
            const float rise = willow ? 0.18f : 0.27f;
            const auto end = (i == 0 && !sweeping ? from : tip) + Radial(turn, size * b.Random(0.37f, willow ? 0.9f : 1.01f),
                size * (rise + b.Random(-0.22f, 0.26f)));
            const auto node = from + (end - from) * 0.49f + Radial(turn - 1.47f, 0.11f, willow ? 0.33f : -0.13f);
            b.Stem({from, node, end}, limb * 0.32f, 0.014f, style.Colors.Wood, Paint::Bark, 8, 0.09f);
            if (willow)
            {
                const float fall = size * b.Random(2.46f, 4.43f);
                if (i == 1)
                {
                    const auto lock = tip + kUp * (size * 0.22f);
                    b.Stem({tip, lock}, 0.064f, 0.018f, style.Colors.Leaf, Paint::Stem, 6, 0.25f);
                    WillowSpray(b, lock, turn + 1.33f, fall * 0.85f, size * 0.63f, style.Colors);
                }
                WillowSpray(b, end, turn, fall, size * 0.87f, style.Colors);
            }
            else
                Bud(b, style, end, size * b.Random(0.71f, 1.06f), index++);
        }
    }
}

// A parasol crown follows a low arch across its whole width. Laterals can
// point backwards, but their leaflets all end on the same shallow envelope.
void ThornCrown(PlantBuilder& b, const CanopyStyle& style, const std::vector<Vector3>& path)
{
    const auto wood = style.Colors.Wood;
    const float span = style.Spread * b.Shape * 1.17f;
    const float top = path.back().y + style.Height + 0.94f;
    for (int i = 0; i < style.Arms; ++i)
    {
        const float turn = i * kGoldenAngle + b.Random(-0.15f, 0.16f);
        const float radial = std::sqrt(1.0f - float(i) / style.Arms);
        const float length = span * radial;
        const auto fork = path[2 + i % 3];
        auto hub = Radial(turn, length, top - radial * radial * 1.18f);
        hub.x += style.Lean;
        hub.z *= style.Depth;
        const auto elbow = fork + (hub - fork) * 0.3f + Radial(turn + 1.49f, 0.32f, 0.24f);
        const auto wrist = fork + (hub - fork) * 0.62f + Radial(turn - 1.57f, 0.35f, -0.46f);
        const auto joint = fork + (hub - fork) * 0.77f + kUp * 0.16f;
        const float radius = 0.104f + 0.139f * radial;
        b.Stem({fork, elbow, wrist, joint, hub}, radius, 0.026f, wood, Paint::Bark, 10);
        // Keep dry thorny spurs below the broad, sunlit crown.
        for (int spur = 0; spur < 3; ++spur)
        {
            const auto from = spur == 0 ? elbow : wrist;
            const float direction = turn + (spur - 1) * 0.86f;
            const auto heel = from + Radial(direction, 0.56f, -0.27f);
            const auto tip = heel + Radial(direction + 0.19f, b.Random(0.28f, 0.91f), 0.04f);
            b.Stem({from, heel, tip}, radius * 0.41f, 0.006f, wood, Paint::Bark, 6);
            b.Stem({heel, heel + Radial(direction - 0.35f, 0.19f, -0.21f)}, 0.033f, 0.002f, wood, Paint::Bark, 4);
        }
        for (int j = 0; j < 6; ++j)
        {
            const float yaw = turn + j * 1.0472f;
            const auto from = j < 2 ? wrist : j == 2 ? joint : hub;
            auto tip = (j < 2 ? joint : hub) + Radial(yaw, b.Random(0.59f, 1.52f), 0);
            const float crownRadius = (tip.x * tip.x + tip.z * tip.z) / (span * span);
            tip.y = top - std::min(crownRadius, 2.0f) * 1.08f + b.Random(-0.12f, 0.14f);
            const auto knuckle = from + (tip - from) * 0.55f + Radial(yaw + 1.51f, 0.18f, -0.19f);
            b.Stem({from, knuckle, tip}, 0.063f, 0.009f, wood, Paint::Bark, 7, 0.08f);
            const float size = b.Random(0.81f, 1.34f) * std::sqrt(b.Shape);
            const float bow = 0.084f * size;
            b.Oval(tip, {size * 0.74f, bow * 1.34f, size * 0.69f}, 0x63741a, Paint::Leaf, 10, 0.14f);
            Rosette(b, tip, size, -0.095f, bow, 0.127f * size, 15, 0x56631c, 0x99a623, Paint::Pine);
            Rosette(b, tip + kUp * bow, size * 0.97f, 0.013f, bow, 0.102f * size, 12,
                0xa2a81f, j % 3 ? 0xc5ca25 : 0xe7d638, Paint::Pine);
        }
    }
}

// Maritime wind prunes the outer canopy. Every tip has a lee side, including
// the branches that emerge on the windward face of the trunk.
void CoastalCrown(PlantBuilder& b, const CanopyStyle& style, const std::vector<Vector3>& path)
{
    const auto wood = style.Colors.Wood;
    const Scaffold arms[] = {
        {2, {4.78f, 2.67f, -0.13f}, 0.78f}, {2, {4.18f, 3.74f, 1.06f}, 0.97f},
        {2, {3.15f, 3.27f, -1.32f}, 0.83f}, {3, {2.54f, 4.93f, -0.38f}, 0.94f},
        {3, {3.77f, 5.39f, 0.82f}, 1.01f}, {3, {-0.77f, 4.84f, 0.76f}, 1.08f},
        {4, {-0.93f, 5.71f, -0.11f}, 0.95f}, {4, {0.72f, 6.09f, 1.19f}, 1.11f},
        {4, {1.31f, 5.47f, -1.65f}, 1.05f}, {4, {2.64f, 5.76f, -0.14f}, 1.07f}
    };
    for (const auto& arm : arms)
    {
        const auto start = path[arm.Joint];
        const auto tip = Vector3{arm.Tip.x * b.Shape, arm.Tip.y, arm.Tip.z * b.Shape}
                       + Radial(b.Random(0, kTurn), 0.18f, b.Random(-0.16f, 0.17f));
        const auto delta = tip - start;
        const auto hinge = start + delta * 0.32f + Vector3{-0.41f, 0.42f, 0.22f};
        const auto elbow = start + delta * 0.61f + Vector3{-0.17f, -0.02f, -0.07f};
        const auto wrist = start + delta * 0.82f + Vector3{0.04f, -0.26f, 0.13f};
        const float radius = arm.Radius * (arm.Joint == 2 ? 0.39f : 0.25f);
        b.Stem({start, hinge, elbow, wrist, tip}, radius, 0.05f, wood, Paint::Bark, 11);
        for (int i = 0; i < 6; ++i)
        {
            const float angle = i * kGoldenAngle;
            const auto from = i < 2 ? elbow : i == 2 ? wrist : tip;
            const auto end = from + Radial(angle, b.Random(0.37f, 0.69f), b.Random(0.27f, 0.5f))
                                  + Vector3{b.Random(0.21f, 0.63f), 0, 0};
            const auto mid = from + (end - from) * 0.52f + Vector3{0.15f, -0.14f, 0.14f};
            b.Stem({from, mid, end}, 0.095f, 0.013f, wood, Paint::Bark, 8, 0.09f);
            const float size = arm.Radius * b.Random(0.84f, 1.19f) * std::sqrt(b.Shape);
            b.Oval(end, {size * 0.74f, 0.21f * size, 0.58f * size}, style.Colors.Shade, Paint::Pine, 9, 0.17f);
            const int fans = 6 + static_cast<int>(10 * b.Density);
            for (int j = 0; j < fans; ++j)
            {
                const float along = float(j) / fans;
                const float twist = -1.08f + along * 2.16f;
                const float reach = (1.1f + 0.79f * std::cos(twist * 1.4f)) * size;
                const auto needle = end + Radial(twist, reach, size * b.Random(0.03f, 0.42f));
                const auto light = arm.Tip.x < 1 ? 0xa7ba26 : 0x668d24;
                const auto shade = j % 2 ? 0x144b32 : 0x215729;
                b.Leaf(end, needle, size * 0.18f, shade, Paint::Pine, 0.14f * size, twist * 0.37f);
                if (j % 2 == 0)
                    b.Leaf(end + kUp * (size * 0.12f), needle + kUp * (size * 0.1f), 0.132f * size,
                        j % 4 ? light : 0x3e7826, Paint::Pine, size * 0.21f, twist * 0.67f);
            }
        }
    }
}

std::vector<Scaffold> CrownShelves(Crown form)
{
    if (form == Crown::Coral)
        return {
            {1, {-1.97f, 1.21f, -0.29f}, 0.49f}, {2, {2.65f, 1.88f, 0.28f}, 0.76f},
            {2, {1.03f, 2.31f, -0.94f}, 0.47f}, {3, {-1.42f, 2.69f, 0.47f}, 0.69f},
            {4, {0.39f, 3.94f, -0.28f}, 0.92f}, {4, {1.66f, 3.54f, 0.73f}, 0.58f}
        };
    if (form == Crown::Lantern)
        return {
            {2, {2.98f, 1.65f, -0.34f}, 0.81f}, {2, {1.43f, 1.47f, 0.87f}, 0.66f},
            {2, {-1.85f, 2.17f, -0.19f}, 0.72f}, {3, {-0.77f, 2.77f, 0.74f}, 0.61f},
            {4, {2.38f, 3.49f, -0.36f}, 0.76f}, {4, {0.98f, 4.18f, 0.24f}, 0.93f}
        };
    return form == Crown::SnowPine ? std::vector<Scaffold>{
        {2, {3.41f, 1.94f, -0.81f}, 0.79f}, {2, {2.65f, 2.27f, 1.26f}, 0.92f},
        {2, {-3.29f, 2.48f, 0.24f}, 0.64f}, {2, {-2.37f, 3.42f, -0.46f}, 1.03f},
        {3, {2.61f, 4.26f, 0.08f}, 0.91f}, {3, {-0.21f, 4.13f, 1.27f}, 0.59f},
        {4, {-0.62f, 4.91f, -0.46f}, 0.83f}, {4, {1.19f, 5.31f, 0.28f}, 0.98f}
    } : std::vector<Scaffold>{
        {2, {-2.61f, 0.93f, -0.43f}, 0.49f}, {2, {-1.28f, 1.94f, 0.51f}, 0.84f},
        {2, {-0.59f, 2.41f, -0.84f}, 0.86f}, {3, {2.89f, 1.76f, 0.13f}, 0.68f},
        {3, {2.52f, 2.87f, 0.21f}, 0.79f}, {4, {1.78f, 3.68f, 0.75f}, 0.82f},
        {4, {0.96f, 3.39f, -0.79f}, 0.95f}, {4, {-0.49f, 3.08f, 0.45f}, 0.69f}
    };
}

// Each shelf grows from the returning side of a bend. Distribute the buds along
// the outer limb, leaving the space underneath the bend open.
void SweptCrown(PlantBuilder& b, const CanopyStyle& style, const std::vector<Vector3>& path)
{
    const bool snowy = style.Form == Crown::SnowPine;
    const bool open = style.Form == Crown::Lantern || style.Form == Crown::Coral;
    const int count = open ? 3 : 5;
    const auto wood = style.Colors.Wood;
    int index = 0;
    for (const auto& shelf : CrownShelves(style.Form))
    {
        const auto start = path[shelf.Joint];
        const auto end = Vector3{shelf.Tip.x * b.Shape, shelf.Tip.y, shelf.Tip.z * b.Shape}
                       + Radial(b.Random(0, kTurn), 0.13f, b.Random(-0.09f, 0.09f));
        const auto delta = end - start;
        const float side = delta.x > 0 ? 1.0f : -1.0f;
        const auto elbow = start + delta * 0.26f + Vector3{side * 0.19f, 0.13f, 0.19f};
        const auto wrist = start + delta * 0.58f + Vector3{side * 0.03f, -0.16f, -0.13f};
        const auto joint = start + delta * 0.81f + Vector3{0, 0.05f, 0.11f};
        const float width = shelf.Radius * (snowy || open ? 0.25f : 0.19f);
        b.Stem({start, elbow, wrist, joint, end}, width, 0.03f, wood, Paint::Bark, 12);
        for (int j = 0; j < count; ++j)
        {
            const auto base = j == count - 1 ? wrist : j < 2 ? end : joint;
            const float lateral = j == 0 ? 0.35f : b.Random(-0.47f, 0.46f);
            const auto tip = base + Vector3{side * lateral,
                snowy ? b.Random(0.25f, 0.34f) : b.Random(0.17f, 0.45f), j % 2 ? 0.48f : -0.56f} * shelf.Radius;
            const auto crook = (base + tip) * 0.5f + Vector3{0.12f * side, -0.09f, 0};
            b.Stem({base, crook, tip}, width * 0.43f, 0.016f, wood, Paint::Bark, 7);
            Bud(b, style, tip, shelf.Radius * b.Random(0.77f, 1.06f), index++);
        }
    }
}

// Spiral the fork planes so the gaps between branches survive at oblique view angles.
void Branches(PlantBuilder& b, const CanopyStyle& style, const std::vector<Vector3>& path, float radius)
{
    const bool umbrella = style.Form == Crown::Wisteria;
    const bool windswept = style.Form == Crown::Ironwood;
    const bool sparse = style.Form == Crown::Rose;
    const bool horizontal = umbrella || windswept;
    const bool dainty = style.Form == Crown::Ironwood || style.Form == Crown::Silver;
    const bool arch = style.Form == Crown::Cedar || style.Form == Crown::Swamp;
    const float spread = style.Spread * b.Shape;
    const float phase = b.Random(-0.37f, 0.37f);
    const bool evergreen = style.Form == Crown::Jungle || style.Form == Crown::Cedar || style.Form == Crown::Swamp;
    const bool silvery = style.Form == Crown::Silver;
    const int arms = style.Arms;
    for (int i = 0; i < arms; ++i)
    {
        const float tier = static_cast<float>(i) / (arms - 1);
        const float angle = phase + kGoldenAngle * i;
        const Vector3 base = path[path.size() - 3 + static_cast<size_t>(tier * 2.8f)];
        const float rise = style.Height * tier + b.Random(-0.18f, 0.22f);
        const float length = spread * (1.0f - (umbrella || evergreen ? 0.25f : 0.49f) * tier) * b.Random(0.84f, 1.14f);
        const float drift = style.Lean * (0.6f + 0.4f * tier);
        Vector3 bud = path.back() + Vector3{drift + length * std::cos(angle), rise, style.Depth * length * std::sin(angle)};
        if (umbrella)
            bud.y = path.back().y + style.Height + b.Random(-0.23f, 0.23f) - 0.28f * std::abs(bud.x) - std::max(0.0f, -bud.x - 0.6f) * 0.49f;
        if (windswept)
        {
            // Alternating shelves leave arcs of open sky above the lower limbs.
            const float side = i % 3 == 0 || i % 3 == 2 ? 1.0f : -1.0f;
            const float extent = i % 3 == 2 ? 0.41f : 1.0f;
            bud.x = drift + length * side * extent + 1.35f;
            bud.y = 3.49f * tier + 1.32f + (i % 3 == 2 ? 0.23f : 0);
        }
        if (style.Form == Crown::Cedar)
            bud.y += 0.77f * tier;
        if (style.Form == Crown::Jungle || style.Form == Crown::Swamp)
        {
            bud.x += i % 3 == 0 ? 0.68f : -0.32f;
            bud.y += tier < 0.24f ? -0.55f : std::sin(i * 3.65f) * 0.47f;
        }
        const Vector3 delta = bud - base;
        const Vector3 elbow = base + Vector3{delta.x * 0.36f, delta.y * 0.45f, delta.z * 0.45f}
            + Radial(angle + 1.15f, 0.24f, arch ? 0.64f : horizontal ? 0.29f : -0.31f);
        const Vector3 joint = base + delta * 0.68f + Radial(angle - 1.1f, 0.22f, arch ? 0.78f : horizontal ? -0.13f : 0.08f);
        const float limb = radius * (0.435f - tier * 0.204f)
            * (dainty ? 0.71f : style.Form == Crown::Baobab ? 0.65f : 1.0f);
        const Vector3 bend = elbow + (joint - elbow) * 0.55f + Radial(angle + 1.36f, 0.27f, i % 2 ? -0.26f : 0.33f);
        b.Stem({base, elbow, bend, joint, bud}, limb, limb * 0.14f, style.Colors.Wood, Paint::Bark, 12);
        if (windswept)
        {
            const Vector3 thorn = elbow + Radial(angle + 0.71f, 0.65f, -0.4f);
            b.Stem({elbow, thorn, thorn + Radial(angle, 0.47f, 0.14f)}, limb * 0.38f, 0.008f, style.Colors.Wood);
            b.Stem({thorn, thorn + Radial(angle - 0.21f, 0.26f, -0.23f)}, limb * 0.22f, 0.006f, style.Colors.Wood);
        }
        const int twigs = windswept ? 5 : dainty ? 7 : sparse || style.Form == Crown::Baobab ? 2 : 5;
        const float size = style.Spread * (windswept ? 0.159f : silvery ? 0.193f : dainty ? 0.122f : evergreen ? 0.257f : 0.225f);
        for (int j = 0; j < twigs; ++j)
        {
            const float twist = angle + kTurn * j / twigs + b.Random(-0.28f, 0.28f);
            const float twigLength = size * b.Random(0.6f, windswept ? 2.19f : 1.72f);
            const Vector3 origin = j == 0 && !sparse ? joint : j == 1 && windswept ? bend : bud;
            const Vector3 offset = Radial(twist, twigLength, size * b.Random(-0.02f, horizontal ? 0.36f : 0.84f));
            const Vector3 tip = origin + offset + Vector3{windswept ? twigLength * 0.79f : 0.0f, 0, 0};
            const Vector3 node = origin + (tip - origin) * 0.6f + kUp * (size * (arch ? 0.54f : -0.12f));
            b.Stem({origin, node, tip}, limb * 0.35f, 0.016f, style.Colors.Wood, Paint::Bark, 9, 0.08f);
            Bud(b, style, tip, size * b.Random(0.72f, 1.2f), i * twigs + j);
        }
    }
}

void PropRoots(PlantBuilder& b, Vector3 hub, float reach, float radius, uint32_t wood, int count)
{
    for (int i = 0; i < count; ++i)
    {
        const float angle = kTurn * i / count + b.Random(-0.16f, 0.16f);
        const float length = reach * b.Random(0.64f, 1.14f);
        const Vector3 elbow = hub + Radial(angle + 0.22f, length * 0.62f, -0.21f * hub.y);
        const Vector3 end = hub + Radial(angle, length, -hub.y);
        b.Stem({hub, elbow, hub + Radial(angle + 0.11f, length * 0.89f, -0.56f * hub.y), end}, radius,
            radius * 0.43f, wood, Paint::Bark, 11);
        if (i % 2 == 0)
            b.Stem({elbow, end * 0.77f + kUp * 0.36f, end * 0.73f}, radius * 0.55f, radius * 0.32f, wood);
    }
}

void WildOlive(PlantBuilder& b)
{
    constexpr uint32_t kBark = 0xbba68e;
    const Vector3 hip{-0.57f, 1.09f, 0.21f};
    const Vector3 shoulder{0.25f, 2.31f, -0.07f};
    const Vector3 fork{1.83f, 2.17f, -0.31f};
    const Vector3 arch{2.72f, 2.68f, 0.38f};
    // Two live buttresses flare away from the core, leaving hollow windows
    // under the shoulder and between the two exposed leaders.
    Trunk(b, {{}, hip, shoulder, {0.07f, 3.17f, 0.24f}}, 0.87f, 0.27f, kBark);
    Trunk(b, {{2.77f, 0, -0.07f}, {2.21f, 0.53f, -0.1f}, fork, shoulder, hip}, 0.54f, 0.38f, kBark);
    Trunk(b, {shoulder, {1.38f, 2.52f, 0}, {2.09f, 3.16f, 0.33f}, arch, fork}, 0.35f, 0.16f, kBark);
    Buttresses(b, hip, 0.74f, 2.46f, kBark, true);
    Buttresses(b, {2.21f, 0.53f, -0.1f}, 0.61f, 2.27f, kBark, true);
    constexpr Vector3 kLeaders[]{{-0.66f, 4.93f, -0.65f}, {0.66f, 5.34f, 1.37f},
        {2.1f, 5.66f, 0.14f}, {1.54f, 4.46f, -1.41f}, {3.89f, 4.93f, 0.38f},
        {4.61f, 4.11f, -0.61f}, {3.55f, 2.85f, -0.77f}, {4.39f, 3.37f, 1.33f}};
    for (int i = 0; i < 8; ++i)
    {
        const auto start = i < 4 ? shoulder : i == 6 ? fork : arch;
        auto tip = kLeaders[i] + Radial(kGoldenAngle * i, 0.27f, b.Random(-0.25f, 0.27f));
        tip.x += (b.Shape - 1) * (tip.x - start.x);
        const auto elbow = start + (tip - start) * 0.49f + Vector3{-0.37f, 0.39f, -0.09f};
        const auto wrist = start + (tip - start) * 0.69f + Vector3{0.07f, 0.15f, 0.26f};
        b.Stem({start, elbow, wrist, tip}, i < 4 ? 0.25f : 0.15f, 0.041f, kBark, Paint::Bark, 12);
        for (int j = 0; j < 2 + int(2 * b.Density); ++j)
        {
            const auto root = j == 0 ? elbow : j == 1 ? wrist : tip;
            const float yaw = kGoldenAngle * (i + j);
            const auto reach = Radial(yaw, 0.81f, b.Random(0.09f, 0.87f)) + Vector3{1.06f, 0, 0};
            const auto mid = root + reach * 0.48f + Vector3{-0.04f, 0.17f, -0.06f};
            b.Stem({root, mid, root + reach}, 0.041f, 0.007f, kBark, Paint::Bark, 7, 0.22f);
            for (int leaf = 0; leaf < 9; ++leaf)
            {
                const auto node = leaf < 4 ? root + (mid - root) * (leaf * 0.25f) : mid + (root + reach - mid) * ((leaf - 4) * 0.25f);
                const auto axis = Radial(yaw + leaf * 2.81f, 0.39f, leaf % 2 ? 0.42f : -0.23f);
                b.Leaf(node, node + axis + reach * 0.19f, 0.083f, leaf % 2 ? 0xbccb91 : 0x698772, Paint::Leaf, 0.074f, b.Random(-0.59f, 0.59f));
            }
            if (i % 2 == 0 && j == 2)
            {
                for (int k = 0; k < 4; ++k)
                {
                    const auto fruit = mid + Radial(k * kGoldenAngle, 0.18f, -0.26f - k * 0.041f);
                    b.Stem({mid, fruit}, 0.014f, 0.009f, 0x6d6639, Paint::Stem, 6, 0.27f);
                    b.Oval(fruit, {0.113f, 0.163f, 0.117f}, k % 2 ? 0x684061 : 0x473655, Paint::Fruit, 11, 0.45f);
                }
            }
        }
    }
}

void Broadleaf(PlantBuilder& b, const CanopyStyle& style, float radius, float height, float bend)
{
    const auto wood = style.Colors.Wood;
    const Crown form = style.Form;
    const bool stilt = form == Crown::Mangrove;
    const bool braided = form == Crown::Ironwood;
    const bool column = form == Crown::Baobab || form == Crown::Rose;
    const float joint = stilt ? 1.92f : 0;
    const float curve = bend * b.Shape * b.Random(0.84f, 1.16f) * (stilt ? 0.68f : 1.0f);
    const float tilt = b.Random(-0.14f, 0.18f);
    const float step = (height - joint) * 0.25f;
    std::vector<Vector3> path{
        {0, joint, 0}, {-0.41f * curve, joint + step, tilt}, {0.26f * curve, joint + step * 2, 0.12f},
        {0.58f * curve, joint + step * 3, -0.15f}, {-0.12f * curve, height, tilt}};
    if (form == Crown::Wisteria)
    {
        path[1] = {0.33f * curve, 1.19f, tilt};
        path[2] = {-0.44f * curve, 2.16f, 0.23f};
        path[3] = {0.12f * curve, 3.17f, -0.17f};
        path[4] = {0.56f * curve, height, tilt};
    }
    else if (form == Crown::Willow)
        path[1].x = -0.36f;
    else if (form == Crown::Lantern || form == Crown::Coral)
    {
        path[1] = {-0.33f * curve, 0.66f, tilt};
        path[2] = {-0.71f * curve, 1.43f, -0.19f};
        path[3] = {-0.36f * curve, 2.26f, 0.11f};
        path[4] = {0.28f * curve, 3.17f, tilt};
    }
    else if (form == Crown::Hibiscus)
    {
        path[1] = {-0.33f * curve, 0.53f, tilt};
        path[2] = {-0.82f * curve, 1.29f, -0.07f};
        path[3] = {-1.39f * curve, 1.97f, 0.07f};
        path[4] = {-0.81f * curve, 2.61f, tilt};
    }
    else if (form == Crown::SnowPine)
    {
        path[1] = {0.64f * curve, 1.27f, tilt};
        path[2] = {0.14f * curve, 2.68f, -0.08f};
        path[3] = {-0.94f * curve, 3.64f, 0.23f};
        path[4] = {-0.58f * curve, 4.65f, tilt};
    }
    else if (form == Crown::Ironwood)
    {
        path[1] = {0.37f * curve, 0.79f, tilt};
        path[2] = {0.69f * curve, 1.53f, -0.19f};
        path[3] = {0.31f * curve, 2.26f, 0.11f};
        path[4] = {-0.41f * curve, 2.97f, tilt};
    }
    else if (form == Crown::Cypress)
    {
        path[1] = {-0.34f * curve, 1.17f, tilt};
        path[2] = {0.33f * curve, 2.39f, -0.11f};
        path[3] = {0.22f * curve, 3.14f, 0.12f};
        path[4] = {0.56f * curve, 4.21f, 0.19f};
        b.Crag({}, {2.67f, 0.87f, 1.86f}, 0x776b59, -0.24f, 0.49f);
        for (int i = 0; i < 8; ++i)
        {
            const auto rock = Radial(kGoldenAngle * i, b.Random(1.29f, 2.34f), 0);
            const float height = b.Random(0.41f, 0.89f);
            b.Crag(rock, {1.03f, height, 0.74f}, 0x7d786c, -0.16f);
            b.Oval(rock + kUp * height, {0.49f, 0.12f, 0.36f}, i % 3 ? 0x768320 : 0xeaa533, Paint::Moss);
        }
    }
    else if (form == Crown::Maple)
    {
        path[1] = {0.05f * curve, 0.58f, tilt};
        path[2] = {-0.27f * curve, 1.89f, 0.12f};
        path[3] = {-0.08f * curve, 2.27f, -0.09f};
        path[4] = {-0.23f * curve, 2.86f, tilt};
    }
    if (form == Crown::Wisteria)
    {
        b.WisteriaTrunk(path, radius, wood);
        Branches(b, style, path, radius);
        return;
    }
    const float foot = column ? radius * 1.24f : radius;
    const auto base = path[0];
    // Keep the five attachment points for the crown. Additional centers carry
    // the trunk and its bark ridges smoothly through each reversal.
    auto spine = path;
    if (form == Crown::Maple)
    {
        spine = {path[0], path[1], {-0.24f * curve, 0.95f, tilt}, {-0.49f * curve, 1.32f, 0.03f},
                 path[2], path[3], path[4], {0.08f * curve, 3.39f, 0.03f}, {0.72f * curve, 4.28f, -0.12f}};
    }
    if (column)
    {
        // Continue the swollen trunk into the leading fork. The taper now
        // closes within the crown instead of leaving a cut across its top.
        spine.push_back(path.back() + Vector3{0.29f, 0.37f, 0.09f} * radius);
        spine.push_back(path.back() + Vector3{0.47f, 0.51f, 0.12f} * radius);
    }
    Trunk(b, spine, foot, radius * (column || form == Crown::Maple ? 0.09f : 0.31f), wood);
    if (stilt)
        PropRoots(b, base, 3.37f, 0.31f, wood, 10);
    else
    {
        const float reach = form == Crown::Willow ? 3.17f :
            std::max(radius * 1.64f, std::min(radius * 4.85f, style.Spread * 1.28f));
        auto collar = path[1];
        if (form == Crown::Willow || form == Crown::Cypress || form == Crown::Acacia)
            collar = (path[0] + path[1]) * 0.5f;
        Buttresses(b, collar, radius, reach, wood, form == Crown::Jungle);
        if (form == Crown::Willow || form == Crown::Acacia)
        {
            for (int i = 0; i < 7; ++i)
            {
                const auto point = Radial(kGoldenAngle * i, radius * b.Random(1.09f, 2.71f), 0);
                Grass(b, point, b.Random(0.17f, 0.34f), form == Crown::Willow ? 0xa2b934 : 0xd3932f, 0x7d8f25);
            }
        }
    }
    if (braided || form == Crown::Jungle || form == Crown::Willow)
    {
        for (int i = 0; i < 5; ++i)
        {
            std::vector<Vector3> ribbon;
            const float scale = braided && i == 1 ? 1.46f : 0.91f;
            for (size_t j = 0; j < spine.size(); ++j)
            {
                const float t = float(j) / (spine.size() - 1);
                const float taper = 1.0f - t * 0.72f;
                const float twist = i * kTurn / 5 + t * 3.48f;
                ribbon.push_back(spine[j] + Radial(twist, radius * taper * scale, 0));
            }
            b.Stem(ribbon, radius * 0.34f, radius * 0.085f, wood, Paint::Bark, 11);
        }
    }
    if (column)
    {
        for (int i = 0; i < 7; ++i)
        {
            const float turn = i * kGoldenAngle;
            const auto toe = Radial(turn, radius * 1.79f, 0);
            const auto heel = Radial(turn + 0.08f, radius * 1.52f, 0.29f * radius);
            const auto belly = path[1] + Radial(turn + 0.29f, radius * 1.03f, 0);
            const auto neck = path[2] + Radial(turn + 0.48f, radius * 0.91f, 0);
            const auto top = path[3] + Radial(turn + 0.74f, radius * 0.57f, 0);
            b.Stem({path[4], top, neck, belly, heel, toe}, radius * 0.47f, radius * 0.16f, wood, Paint::Bark, 15);
        }
    }
    if (form == Crown::Cypress || form == Crown::Ironwood)
    {
        const auto hip = path[1] + Vector3{radius * 1.71f, 0.15f, -0.75f};
        const auto arch = path[2] + Vector3{radius * 1.92f, 0.78f, -0.18f};
        const auto toe = Vector3{radius * 3.27f, 0, -0.58f};
        b.Stem({toe, hip, arch, path[3]}, radius * 0.59f, radius * 0.3f, wood, Paint::Bark, 14);
    }
    if (form == Crown::SnowPine)
    {
        const auto heel = path[1] + Vector3{-0.57f, 0.15f, -0.32f};
        b.Stem({path[3], path[2], heel, {0.79f, 0.47f, -0.58f}, {2.79f, 0, -0.59f}},
               0.41f, 0.09f, wood, Paint::Bark, 13);
        for (int i = 0; i < 19; ++i)
        {
            const auto center = Radial(i * kGoldenAngle, b.Random(1.23f, 2.84f), 0);
            const float size = b.Random(0.66f, 1.31f);
            b.Crag(center, Vector3{1.1f, 0.85f, 0.76f} * size, 0x7d777a);
            b.Oval(center + kUp * (size * 0.76f), Vector3{1.09f, 0.39f, 0.79f} * size, kSnow, Paint::Snow, 13);
        }
    }
    if (form == Crown::Jungle)
    {
        for (int i = 0; i < 9; ++i)
        {
            const float angle = kTurn * i / 9;
            const Vector3 toe = Radial(angle, b.Random(4.29f, 5.57f), 0);
            const auto upper = path[2] + Radial(angle + 0.24f, 0.89f, 0);
            const auto knee = Radial(angle, 2.17f, 1.83f);
            const auto ankle = Radial(angle - 0.15f, 3.31f, 0.81f);
            b.Stem({path[3], upper, knee, ankle, toe}, 0.69f, 0.09f, wood, Paint::Bark, 13);
            b.Stem({upper, knee, ankle, toe + Radial(angle + 1.46f, 0.76f, 0)}, 0.43f, 0.07f, 0x84922a, Paint::Moss);
        }
        for (const Vector3& node : {Vector3{-1.57f, 5.67f, -1.23f}, Vector3{1.96f, 4.17f, -1.39f}, Vector3{-2.88f, 1.57f, -1.05f}})
        {
            const auto origin = node.y > 5 ? path[3] : node.y > 3 ? path[2] : path[1];
            b.Stem({origin, (origin + node) * 0.5f - kUp * 0.33f, node}, 0.42f, 0.19f, wood);
            Rosette(b, node, 1.63f, 0.14f, 0.49f, 0.19f, 17, 0x407635, 0x83a729);
            Rosette(b, node, 1.17f, 0.91f, 0.26f, 0.21f, 12, 0xbf1845, 0xff3036, Paint::Petal);
            Rosette(b, node, 0.46f, 1.23f, 0.09f, 0.14f, 6, 0xff3541, 0xff8925, Paint::Petal);
        }
    }
    if (form == Crown::Silver || form == Crown::Swamp)
    {
        const bool swamp = form == Crown::Swamp;
        for (int i = 0; i < 28; ++i)
        {
            const Vector3 knee = Radial(kGoldenAngle * i, b.Random(1.3f, 2.8f), 0);
            const float length = b.Random(0.28f, swamp ? 1.49f : 0.81f);
            b.Stem({knee, knee + kUp * length}, swamp ? 0.21f : 0.077f, 0.022f, wood, Paint::Bark, 7);
        }
    }
    if (form == Crown::Hibiscus)
    {
        PropRoots(b, path[2], 2.01f, 0.23f, wood, 7);
        b.Stem({path[3], path[2], {-0.21f, 0.61f, -0.41f}, {-1.65f, 0.52f, 0.34f}, {-2.51f, 0, 0.68f}},
            0.29f, 0.05f, wood, Paint::Bark, 11);
    }
    if (form == Crown::Hibiscus || form == Crown::SnowPine || form == Crown::Lantern ||
        form == Crown::Coral)
    {
        SweptCrown(b, style, path);
        return;
    }
    if (form == Crown::Maple || form == Crown::Willow)
        WoodlandForks(b, style, path, radius);
    else if (form == Crown::Cypress)
        CoastalCrown(b, style, path);
    else if (form == Crown::Acacia)
        ThornCrown(b, style, path);
    else
        Branches(b, style, path, radius);
}

enum class Conifer { Spruce, Fir, Redwood, Hemlock, Shore };

// Successive flattened fans overlap like shingles along a sweeping bough.
// The central rib carries long needles and the outermost sprays turn upward.
void NeedleBough(PlantBuilder& b, Conifer form, Vector3 node, float angle, float reach, uint32_t wood)
{
    const bool snowy = form == Conifer::Fir;
    const bool spruce = form == Conifer::Spruce;
    const bool redwood = form == Conifer::Redwood;
    const bool hemlock = form == Conifer::Hemlock;
    const float fall = spruce ? 0.71f + 0.52f * reach : snowy ? 0.26f + 0.49f * reach :
                       redwood ? 0.37f + 0.43f * reach : 0.33f * reach;
    const float lift = reach * (spruce ? b.Random(0.08f, 0.14f) : snowy ? 0.026f : -0.07f);
    const float twist = b.Random(-0.15f, 0.14f);
    const float start = redwood ? 0.18f : 0.085f;
    const int fans = 3 + static_cast<int>(2.5f * b.Density);
    const auto dark = spruce || snowy ? 0x103e4b : 0x235438;
    const auto mid = spruce || snowy ? 0x286457 : 0x507f27;
    const auto light = spruce || snowy ? 0x87ae77 : 0xb9c938;
    std::vector<Vector3> branch{node};
    for (int i = 0; i <= fans; ++i)
    {
        const float t = std::lerp(start, 1.0f, float(i) / fans);
        const float s = 1 - t;
        const float height = spruce ? -fall * t * (1.69f - 0.69f * t) + lift * t * t * t * t :
                                      -fall * (1 - s * s) + lift * t * t * t;
        const auto hub = node + Radial(angle + twist * t, t * reach, height);
        branch.push_back(hub);
        const float extra = hemlock ? 0 : spruce ? 0.18f : 0.12f;
        const float size = (extra + reach * (0.33f + s * 0.29f)) * b.Random(0.91f, 1.08f);
        const float tip = (spruce ? 0.098f : -0.28f) - (spruce ? 1.37f : 0.86f) * s;
        const float width = size * (spruce ? 0.126f + s * 0.061f : redwood ? 0.142f : 0.13f);
        const float curl = (spruce ? -0.125f : 0.09f) * size;
        for (int j = -2; j <= 2; ++j)
        {
            const float turn = angle + twist * t + j * 0.43f;
            const float drop = size * (tip - 0.12f * std::abs(j) + b.Random(-0.07f, 0.08f));
            const auto leaf = hub + Radial(turn, size * (1 - std::abs(j) * 0.123f), drop);
            b.Leaf(hub, leaf, width, j == 0 ? mid : dark, Paint::Pine, curl, j * 0.23f);
            if (j % 2 == 0 && !snowy)
            {
                const auto sunlit = leaf + kUp * (size * (j == 0 ? 0.16f : 0.087f));
                b.Leaf(hub, sunlit, width * 0.58f, j == -2 || (i + j) % 4 == 0 ? light : mid,
                       Paint::Pine, curl + size * 0.053f, 0.38f + j * 0.21f);
            }
        }
        if (snowy)
        {
            const auto cap = hub + kUp * (size * 0.077f);
            b.Oval(cap, {size * 0.59f, size * 0.27f, size * 0.55f}, 0xf6f5ff, Paint::Snow, 9, 0.22f);
            for (int k = -1; k <= 1; ++k)
            {
                const auto edge = cap + Radial(angle + k * 0.62f, size * 0.86f, size * tip);
                b.Leaf(cap, edge, width * 2.45f, k == 1 ? 0xdcdff5 : kSnow, Paint::Snow, size * 0.11f, k * 0.37f);
            }
        }
    }
    if (!hemlock)
    {
        // Long, overlapping combs conceal the internode at the top and separate
        // into little upward hooks at the outer edge of the skirt.
        const int blades = snowy ? 3 : 5;
        for (int j = 0; j < blades; ++j)
        {
            const float across = float(j) / (blades - 1) - 0.5f;
            const float length = reach * ((spruce ? 1.19f : 1.01f) - 0.39f * std::abs(across));
            const auto end = node + Radial(angle + across * 0.98f + twist, length, -fall * (spruce ? 1.09f : 1.05f));
            const auto base = node + kUp * 0.065f;
            const float thickness = 0.082f + reach * (spruce ? 0.118f : 0.086f);
            const auto tint = snowy ? 0xe9efff : j == 0 ? light : j == 1 ? mid : dark;
            b.Leaf(base, end, thickness, tint, snowy ? Paint::Snow : Paint::Pine,
                -fall * ((spruce ? 0.19f : 0.12f) + 0.07f * across), across * 0.67f);
        }
    }
    b.Stem(branch, 0.021f + 0.034f * reach, 0.009f, wood, Paint::Bark, 6, 0.21f);
}

void ConiferTier(PlantBuilder& b, Conifer form, Vector3 node, float azimuth, float reach, uint32_t wood)
{
    const bool shore = form == Conifer::Shore;
    if (!shore)
    {
        NeedleBough(b, form, node, azimuth, reach, wood);
        return;
    }
    const float rise = reach * b.Random(-0.04f, 0.14f);
    const uint32_t dark = 0x245137;
    const uint32_t light = 0x91b330;
    const int fans = 4 + static_cast<int>(3 * b.Density);
    std::vector<Vector3> branch{node};
    for (int i = 0; i < fans; ++i)
    {
        const float s = std::lerp(0.25f, 1.0f, float(i) / (fans - 1));
        const float bow = s * (1 - s);
        branch.push_back(node + Radial(azimuth + 0.19f * std::sin(kTurn * s), s * reach,
            rise * s - 0.24f * reach * bow + 0.08f * std::sin(10 * s)));
    }
    b.Stem(branch, 0.086f, 0.021f, wood, Paint::Bark, 11);
    for (int i = 0; i < fans; ++i)
    {
        const float t = (i + 1.0f) / fans;
        const auto origin = branch[i + 1];
        const auto hub = origin + Radial(azimuth + (i % 2 ? 1.32f : -1.32f), reach * 0.092f, 0.15f);
        b.Stem({origin, hub}, 0.045f, 0.016f, wood, Paint::Bark, 7);
        const float size = reach * (0.17f + 0.09f * std::sin(t * 3.14f)) + 0.16f;
        for (int j = -2; j <= 2; ++j)
        {
            const float angle = azimuth + 0.92f * j;
            const float extension = size * b.Random(0.81f, 1.21f);
            const Vector3 end = hub + Radial(angle, extension, size * (0.37f + b.Random(-0.15f, 0.16f)));
            const bool highlight = (i * 3 + j) % 4 == 0;
            b.Leaf(hub, end, size * 0.139f, highlight ? light : dark, Paint::Pine,
                size * -0.19f, b.Random(-0.87f, 0.87f));
        }
        for (int j = -2; j <= 2; ++j)
        {
            const auto needle = hub + Radial(azimuth + 0.42f * j, size, size * b.Random(0.51f, 0.9f));
            b.Leaf(hub, needle, size * 0.083f, j % 3 ? 0x729121 : 0xc5ca39, Paint::Pine, -size * 0.1f);
        }
    }
    for (int i = 0; i < 2; ++i)
    {
        const auto start = branch[i ? fans / 2 + 1 : 2];
        const auto cone = start + Vector3{0.12f, -0.39f, -0.16f};
        b.Stem({start, cone}, 0.035f, 0.012f, wood, Paint::Stem, 6);
        b.Oval(cone, {0.126f, 0.213f, 0.126f}, 0x854020, Paint::Bark, 12, 0.21f);
    }
}

void GrowConifer(PlantBuilder& b, Conifer form)
{
    const bool shore = form == Conifer::Shore;
    const bool hemlock = form == Conifer::Hemlock;
    const bool pole = form == Conifer::Redwood;
    const bool hook = form == Conifer::Spruce || form == Conifer::Fir;
    const bool spruce = form == Conifer::Spruce;
    const uint32_t wood = pole ? 0xb34a25 : 0x825038;
    const float foot = hemlock ? 1.57f : 0.0f;
    const float height = pole ? 12 : hemlock ? 6.7f : spruce ? 9.84f : 8;
    const float radius = pole ? 0.44f : hemlock ? 0.39f : 0.265f;
    std::vector<Vector3> trunk;
    const int levels = shore ? 5 : hook ? 10 : hemlock ? 8 : 14;
    const float direction = b.Random(0.8f, 1.35f);
    for (int i = 0; i <= levels; ++i)
    {
        const float t = i / static_cast<float>(levels);
        const float lean = shore ? 1.92f * t : hook ? std::pow(t, 6.0f) * 0.53f : hemlock ? -0.47f * t : t * 0.05f;
        const float sway = 0.052f;
        const Vector3 node{direction * lean + sway * std::sin(i * 1.4f), std::lerp(foot, height, t), std::sin(i * 0.91f) * sway};
        trunk.push_back(node);
        if (i < (hemlock || pole ? 4 : shore ? 2 : 3))
            continue;
        const int arms = shore ? 3 : pole ? 6 : hook ? 8 : 6;
        for (int j = 0; j < arms; ++j)
        {
            const float angle = shore ? (j - 1) * 0.87f + b.Random(-0.17f, 0.17f) :
                kTurn * j / arms + i * kGoldenAngle + b.Random(-0.13f, 0.16f);
            const float reach = shore ? 3.92f : pole ? 2.36f : hemlock ? 3.75f : spruce ? 2.16f : 2.37f;
            const float taper = 1.0f - t * (shore ? 0.36f : hemlock ? 0.75f : pole ? 0.872f : spruce ? 0.897f : 0.838f);
            const float variance = b.Random(hook || pole ? 0.87f : 0.75f, 1.15f);
            const float offset = (shore || j % 2 == 0 ? 0.0f : b.Random(-0.13f, 0.15f));
            ConiferTier(b, form, node + kUp * offset, angle, reach * taper * b.Shape * variance, wood);
        }
        if (shore)
            b.Stem({node, node + Vector3{-0.43f, -0.045f, -0.09f}, node + Vector3{-0.65f, -0.28f, -0.18f}}, 0.06f, 0.011f, wood);
    }
    Trunk(b, trunk, radius, 0.042f, wood);
    if (hook)
    {
        const auto tip = trunk.back();
        const float arc = spruce ? 1.38f : 1.0f;
        const std::vector<Vector3> crook{tip, tip + Vector3{0.25f, 0.32f, 0} * arc, tip + Vector3{0.61f, 0.39f, 0} * arc,
            tip + Vector3{0.85f, 0.17f, 0} * arc, tip + Vector3{0.79f, -0.02f, 0} * arc, tip + Vector3{0.68f, 0.01f, 0} * arc};
        b.Stem(crook, 0.077f, 0.012f, 0x487864, Paint::Pine, 11, 0.6f);
        for (int i = 0; i < 10; ++i)
        {
            const auto base = tip + (crook[1] - tip) * (i / 10.0f);
            const auto blade = base + Radial(i * kGoldenAngle, 0.33f, -0.81f + i * 0.046f);
            b.Leaf(base, blade, 0.077f, i % 3 ? 0x40755d : 0xa2bd66, Paint::Pine, -0.08f);
        }
        for (float side : {1.0f, -1.0f})
            b.Stem({trunk[1], trunk[1] + Vector3{0.39f * side, -0.41f, 0.14f},
                    trunk[1] + Vector3{0.62f * side, -0.54f, 0.27f}}, 0.051f, 0.007f, wood);
    }
    if (pole)
    {
        for (int i = 0; i < 13; ++i)
        {
            const auto tip = trunk.back() + Radial(i * kGoldenAngle, 0.22f, b.Random(0.17f, 0.58f));
            b.Leaf(trunk.back(), tip, 0.072f, i % 2 ? 0x579224 : 0xa2b531, Paint::Pine);
        }
    }
    if (hemlock)
    {
        b.Stem({{-3.24f, 0.54f, 0}, {0, 0.54f, 0}, {3.28f, 0.62f, 0}}, 0.71f, 0.58f, wood);
        for (int i = 0; i < 17; ++i)
        {
            const float side = i % 2 ? 1.0f : -1.0f;
            const Vector3 splinter{3.11f * side, 0.54f + 0.36f * std::sin(i * kGoldenAngle), std::cos(i * kGoldenAngle) * 0.38f};
            b.Stem({splinter, splinter + Vector3{side * b.Random(0.27f, 0.72f), 0.07f, 0.11f}}, 0.26f, 0.066f, wood);
        }
        for (int i = 0; i < 13; ++i)
        {
            const float depth = b.Random(-0.32f, 0.31f);
            b.Oval({(i - 6) * 0.52f, 1.12f, depth}, {0.52f, b.Random(0.14f, 0.33f), 0.48f}, i % 2 ? 0x7d9e26 : 0xafd83c, Paint::Moss);
        }
        PropRoots(b, trunk.front(), 2.57f, 0.31f, wood, 8);
    }
    else
    {
        const auto collar = hook || pole || shore ? trunk[1] * 0.58f : trunk[1];
        const float reach = spruce ? 6.04f : hook || pole || shore ? 4.12f : 3.0f;
        Buttresses(b, collar, radius, radius * reach, wood);
        if (form == Conifer::Fir)
        {
            for (int i = 0; i < 6; ++i)
            {
                const auto center = Radial(kGoldenAngle * i, 0.79f, 0);
                b.Oval(center, {0.64f, 0.18f, 0.42f}, i % 2 ? kSnow : 0xe9eeff, Paint::Snow, 9);
            }
        }
        else if (hook || pole || shore)
        {
            for (int i = 0; i < 9; ++i)
                Grass(b, Radial(kGoldenAngle * i, radius * b.Random(1.57f, 2.81f), 0), 0.21f, 0x98b430, 0x456f21);
        }
    }
}

enum class Palm { Joshua, Screw, Doum, Aloe };

void TreeFern(PlantBuilder& b)
{
    const Vector3 hub{0.25f, 4.7f, 0};
    Trunk(b, {{}, {-0.16f, 1.7f, 0}, {0.09f, 3.17f, 0.1f}, hub}, 0.35f, 0.29f, 0x9d5429);
    Buttresses(b, {0, 0.84f, 0}, 0.36f, 1.24f, 0x9d5429);
    const int fronds = 6 + static_cast<int>(9 * b.Density);
    for (int i = 0; i < fronds; ++i)
    {
        const float angle = kGoldenAngle * i;
        const float reach = b.Random(2.06f, 3.11f) * b.Shape;
        const float sag = b.Random(-0.15f, 2.43f);
        const float height = b.Random(2.82f, 4.73f);
        std::vector<Vector3> branch;
        for (int j = 0; j <= 15; ++j)
        {
            const float s = j / 15.0f;
            const Vector3 joint = hub + Radial(angle, s * reach, height * s - (height + sag) * s * s);
            branch.push_back(joint);
            if (j < 2)
                continue;
            const float size = (0.39f + 0.48f * std::sin(s * kTurn * 0.5f)) * (1.0f - s * 0.54f);
            for (float side : {-1.0f, 1.0f})
            {
                const Vector3 end = joint + Radial(angle + side * 1.27f, size, -size * 0.33f);
                b.Leaf(joint, end, size * 0.303f, i % 2 ? 0x93bd32 : 0x599333, Paint::Leaf, size * 0.15f, 0.68f * std::sin(angle));
            }
        }
        b.Stem(branch, 0.06f, 0.012f, 0x759022, Paint::Stem, 6, 0.43f);
    }
    std::vector<Vector3> fiddlehead{hub, hub + Vector3{-0.24f, 1.4f, 0}};
    for (int i = 0; i < 32; ++i)
    {
        const float angle = 3.14f - i * 0.36f;
        const float radius = 0.68f - i * 0.018f;
        fiddlehead.push_back(hub + Vector3{0.25f + radius * std::cos(angle), 2.2f + radius * std::sin(angle), 0.02f * i});
    }
    b.Stem(fiddlehead, 0.13f, 0.058f, 0x9eba22, Paint::Stem, 7, 0.24f);
    for (int i = 0; i < 80; ++i)
    {
        const float angle = kGoldenAngle * i;
        const float t = i / 80.0f;
        const Vector3 collar = hub + Radial(angle, 0.16f, -t * 3.9f) - Vector3{0.41f * t, 0, 0};
        b.Leaf(collar, collar + Radial(angle, 0.41f, -0.66f), 0.15f, i % 2 ? 0xdb8739 : 0xbf6323, Paint::Bark);
    }
}

void PalmHead(PlantBuilder& b, Palm form, Vector3 hub, float scale, bool flowering)
{
    const bool doum = form == Palm::Doum;
    const bool screw = form == Palm::Screw;
    const bool joshua = form == Palm::Joshua;
    if (doum)
        Rosette(b, hub, scale * 0.74f, -scale * 0.79f, 0.18f * scale, scale * 0.14f, 29, 0x986039, 0xd19943, Paint::Grass);
    if (doum)
    {
        // A fan palm carries pleated blades above its skirt of old leaves.
        // Overlapping wedges share a petiole but open at different angles.
        for (int i = 0; i < 7; ++i)
        {
            const float turn = i * kGoldenAngle;
            const auto stalk = Radial(turn, scale * 0.39f, scale * (i < 3 ? 0.48f : 0.12f));
            const auto node = hub + stalk;
            b.Stem({hub, node}, 0.048f, 0.026f, 0x887421, Paint::Stem, 7, 0.17f);
            const int blades = 6 + int(6 * b.Density);
            const auto forward = Radial(turn, 1, 0);
            const auto side = Radial(turn + kTurn * 0.25f, 1, 0);
            for (int j = -blades; j <= blades; ++j)
            {
                const float arc = j * 1.33f / blades;
                const float rise = i < 3 ? 0.91f : 0.47f;
                const float reach = scale * b.Random(0.82f, 1.04f);
                const auto tip = node + (forward * (1.14f - rise) + side * std::sin(arc) +
                    kUp * (rise * std::cos(arc) - (i < 3 ? 0.01f : 0.41f))) * reach;
                b.Leaf(node, tip, reach * 0.135f, j % 3 ? 0x82982a : 0xc3c62c, Paint::Grass, reach * 0.16f, 0.63f * arc);
            }
        }
        return;
    }
    const int belts = screw ? 2 : 4;
    for (int tier = 0; tier < belts; ++tier)
    {
        const float rise = screw ? -0.82f : joshua ? -0.59f : -0.31f;
        const float spread = screw ? 1.22f : joshua ? 1.21f : 1.0f;
        const float arch = screw ? 0.87f : joshua ? 0.017f : -0.13f;
        Rosette(b, hub, scale * (spread - 0.18f * tier), scale * (rise + 0.44f * tier), scale * arch,
            scale * (joshua ? 0.128f : 0.14f), joshua ? 21 : 14, form == Palm::Aloe ? 0x316059 : joshua ? 0x2d5239 : 0x498130,
            form == Palm::Aloe ? 0x84a45c : joshua && tier < 2 ? 0x65772b : 0xafc638, Paint::Grass);
    }
    if (!flowering)
        return;
    if (screw)
    {
        const Vector3 core = hub - kUp * 1.07f;
        b.Stem({hub, core}, 0.085f, 0.05f, 0x6f8029, Paint::Stem);
        b.Oval(core, {0.48f, 0.57f, 0.48f}, 0xdb711b, Paint::Fruit);
        for (int i = 0; i < 51; ++i)
        {
            const float v = i * 0.04f - 1;
            const Vector3 node = core + Radial(i * kGoldenAngle, 0.44f * std::sqrt(std::max(0.0f, 1 - v * v)), v * 0.54f);
            b.Oval(node, {0.128f, 0.133f, 0.128f}, i % 2 ? 0xffc61d : 0xea9623, Paint::Fruit, 6, 0.18f);
        }
    }
    else
    {
        b.Stem({hub, hub + kUp * 1.72f}, 0.06f, 0.022f, 0x8c9329, Paint::Stem, 6, 0.3f);
        for (int i = 0; i < 36; ++i)
        {
            const Vector3 node = hub + kUp * (1.02f + 0.02f * i);
            const float size = 0.29f - 0.005f * i;
            const Vector3 tip = node + Radial(kGoldenAngle * i, size * 0.85f, -size);
            b.Leaf(node, tip, 0.085f, joshua ? 0xffebad : i < 22 ? 0xef4e12 : 0xff9827, Paint::Petal);
        }
    }
}

void DesertFloor(PlantBuilder& b, float scale)
{
    for (int i = 0; i < 15; ++i)
    {
        const auto foot = Radial(i * kGoldenAngle, scale * b.Random(0.42f, 1.0f), 0);
        const float span = scale * b.Random(0.15f, 0.31f);
        if (i % 2)
            b.Crag(foot, Vector3{1, 0.94f, 0.75f} * span, i % 3 ? 0xc36636 : 0x994b37, 0.21f, 0.34f);
        else
            Grass(b, foot, span * 0.93f, 0xd9ae28, 0x888825);
    }
}

void JoshuaTree(PlantBuilder& b)
{
    constexpr uint32_t kWood = 0xb66534;
    const Vector3 knee{0.46f, 1.32f, 0.17f};
    const Vector3 fork{0.07f, 2.91f, -0.12f};
    const Vector3 split{1.04f, 3.79f, 0.24f};
    Trunk(b, {{}, knee, fork, split}, 0.53f, 0.29f, kWood);
    Buttresses(b, knee, 0.54f, 1.49f, kWood);
    constexpr Vector3 kCrowns[]{{-0.47f, 5.09f, 0.21f}, {1.73f, 6.09f, -0.27f},
        {-1.83f, 3.49f, -0.53f}, {2.79f, 4.06f, 0.83f}, {1.76f, 2.14f, -0.73f}};
    constexpr float kScales[]{1.14f, 1.41f, 0.83f, 0.82f, 0.77f};
    for (int i = 0; i < 5; ++i)
    {
        const auto start = i == 4 ? knee : i % 2 ? split : fork;
        auto head = kCrowns[i] + Radial(i * kGoldenAngle, 0.18f, b.Random(-0.19f, 0.19f));
        head.x *= b.Shape;
        const auto bend = start + (head - start) * 0.45f + Vector3{i % 2 ? 0.19f : -0.37f, -0.21f, 0.24f};
        const auto wrist = head - kUp * (i < 2 ? 0.82f : 0.49f) + Vector3{-0.16f, 0, -0.08f};
        Trunk(b, {start, bend, wrist, head}, i < 2 ? 0.31f : 0.22f, 0.146f, kWood);
        // Old copper leaves cling to the limbs in shaggy, overlapping skirts.
        const int blades = 42 + int(43 * b.Density);
        for (int j = 0; j < blades; ++j)
        {
            const float angle = j * kGoldenAngle;
            const float t = float(j) / blades;
            const auto center = t < 0.5f ? head + (wrist - head) * (2 * t) : wrist + (bend - wrist) * (2 * t - 1);
            const auto base = center + Radial(angle, 0.146f + t * 0.071f, 0);
            b.Leaf(base, base + Radial(angle, 0.24f, -b.Random(0.47f, 0.74f)),
                   0.096f, j % 3 ? 0xb5682b : 0xdf9942, Paint::Grass, 0.092f);
        }
        PalmHead(b, Palm::Joshua, head, kScales[i], i == 0);
    }
    DesertFloor(b, 1.74f);
}

// Long leaves unfurl from a single pseudostem. Elevation, arc, width and depth
// follow leaf age. The small shoots use the same blade at a younger growth stage.
void WildBanana(PlantBuilder& b)
{
    const Vector3 heart{-0.21f, 3.47f, 0.13f};
    Trunk(b, {{}, {-0.41f, 1.24f, 0}, {-0.34f, 2.45f, 0}, heart, heart + kUp * 0.47f},
          0.73f, 0.075f, 0x9b6928, Paint::Bark);
    struct Blade
    {
        Vector3 Shoulder;
        Vector3 Arch;
        Vector3 Tip;
        float Width;
        uint32_t Color;
    };
    constexpr Blade kBlades[]{
        {{0.12f, 5.34f, 0.32f}, {0.59f, 8.26f, 0.34f}, {1.88f, 8.17f, 0.26f}, 1.03f, 0x92ac1a},
        {{-0.32f, 5.03f, 0.42f}, {-1.47f, 8.41f, 1.38f}, {-2.96f, 7.16f, 0.69f}, 0.89f, 0x93aa14},
        {{-0.71f, 4.52f, 0.11f}, {-3.51f, 6.99f, 0.24f}, {-4.16f, 5.59f, -0.5f}, 0.86f, 0x91af19},
        {{0.69f, 4.57f, 1.1f}, {3.53f, 6.59f, 1.17f}, {4.1f, 3.42f, 0.8f}, 0.78f, 0x548320},
        {{0.03f, 4.97f, -0.61f}, {3.03f, 8.27f, -0.89f}, {4.1f, 6.08f, -1.31f}, 1.07f, 0xacc51d},
        {{-0.81f, 3.53f, 1.01f}, {-2.37f, 5.25f, 0.94f}, {-2.93f, 3.17f, 0.47f}, 0.43f, 0x7d9a1f},
        {{-0.18f, 4.41f, 0.65f}, {-0.48f, 6.42f, 2.64f}, {0.46f, 6.36f, 3.41f}, 0.73f, 0x5c8523},
        {{0.02f, 3.81f, -0.31f}, {0.26f, 5.69f, -2.29f}, {1.42f, 4.24f, -2.93f}, 0.52f, 0x628921}
    };
    const int count = std::clamp(5 + int(2.5f * b.Density), 5, 8);
    for (int i = 0; i < count; ++i)
    {
        const auto& blade = kBlades[i];
        const float reach = b.Random(0.94f, 1.06f) * (0.65f + b.Shape * 0.35f);
        const auto petiole = heart * 0.47f + blade.Shoulder * 0.53f;
        b.Stem({heart - kUp * 1.73f, heart, petiole, blade.Shoulder}, 0.167f, 0.049f,
               i % 2 ? 0xb9c432 : 0x9fac17, Paint::Grass, 12, 0.082f);
        const Vector3 end{blade.Tip.x * reach, blade.Tip.y + b.Random(-0.15f, 0.15f), blade.Tip.z};
        b.BananaBlade(blade.Shoulder, blade.Arch, end, blade.Width, blade.Color);
    }
    // Old sheaths peel back as the younger inner stem rises through them.
    for (int i = 0; i < 13; ++i)
    {
        const float a = i * kGoldenAngle;
        const auto foot = Radial(a, 0.75f, 0.02f);
        const auto joint = heart * 0.61f + Radial(a + 0.67f, 0.53f, b.Random(-0.72f, 0.61f));
        const auto hook = joint + Radial(a + 0.86f, 0.57f, b.Random(0.38f, 1.47f));
        const auto tip = hook + Radial(a + 0.95f, 0.43f, b.Random(-0.44f, 0.06f));
        const auto fold = (foot + joint) * 0.5f + Radial(a + 0.31f, 0.16f, 0);
        b.Stem({foot, fold, joint, hook, tip}, 0.233f, 0.013f, i % 3 ? 0xb7621f : 0x8e4625, Paint::Stem, 14);
        b.Leaf(fold, hook, 0.237f, i % 3 ? 0xc3792f : 0xefab33, Paint::Grass, 0.29f);
    }
    for (int i = 0; i < 17; ++i)
    {
        const auto foot = Radial(i * kGoldenAngle, b.Random(0.55f, 1.34f), 0);
        Grass(b, foot, b.Random(0.23f, 0.65f), 0x9ab427, 0x558624);
    }
    for (float side : {-1.0f, 1.0f})
    {
        const auto base = Vector3{side * 1.12f - 0.39f, 0, -0.35f};
        const auto hub = base + Vector3{side * 0.12f, side < 0 ? 1.66f : 1.09f, 0};
        b.Stem({base, hub}, 0.21f, 0.05f, 0xa2a52c, Paint::Stem);
        for (int i = 0; i < 5; ++i)
        {
            const float a = (side < 0 ? 3.23f : 0.17f) + i * kGoldenAngle;
            const auto leaf = hub + Radial(a, 0.32f, 0.09f);
            b.Stem({base + Radial(a, 0.193f, 0), hub, leaf}, 0.11f, 0.044f, 0x96a526, Paint::Grass, 10, 0.11f);
            b.BananaBlade(leaf, leaf + Radial(a, 0.96f, b.Random(0.91f, 1.48f)),
                          leaf + Radial(a, 1.48f, b.Random(-0.75f, 0.62f)), 0.32f, 0x88af24);
        }
        GroundCover(b, base, 0.83f, 0x65761a, 0xa6bf22);
    }

    // The stalk hooks down before the packed tiers of yellow florets. Red bracts
    // fold away from a pointed purple bud, leaving the stamens visible below.
    const Vector3 hook{1.67f, 4.98f, -0.94f};
    const Vector3 bunch{2.19f, 3.98f, -1.08f};
    b.Stem({heart, {0.62f, 4.59f, -0.52f}, hook, {2.1f, 4.79f, -1}, bunch}, 0.135f, 0.062f,
           0xb1ab2a, Paint::Stem, 13, 0.07f);
    for (int i = 0; i < 6; ++i)
    {
        const float t = float(i) / 6;
        const auto node = hook + Vector3{0.52f * t * (2 - t), -t * t, -0.14f * t};
        b.Oval(node, {0.173f, 0.11f, 0.15f}, i % 2 ? 0xe7bd23 : 0xaf9414, Paint::Fruit, 11, 0.07f);
    }
    b.BananaBud(bunch);
    for (int tier = 0; tier < 2; ++tier)
        for (int i = 0; i < 7; ++i)
        {
            const float a = (i + tier * 0.53f) * kTurn / 7;
            const auto hub = bunch - kUp * (tier * 0.26f);
            const auto tip = hub + Radial(a, 0.84f - tier * 0.17f, -0.49f);
            b.Leaf(hub, tip, 0.245f, tier ? 0xa32138 : 0xd33928, Paint::Petal, 0.165f, 0.46f);
            for (int j = 0; j < 3; ++j)
            {
                const float yaw = a + (j - 1) * 0.22f;
                const auto flower = hub + Radial(yaw, 0.46f, -0.51f);
                b.Leaf(hub, flower, 0.069f, 0xffb120, Paint::Petal, 0.057f);
                b.Oval(flower, {0.047f, 0.063f, 0.045f}, 0xffd148, Paint::Petal, 7, 0.12f);
            }
        }
}

void GrowPalm(PlantBuilder& b, Palm form)
{
    const bool screw = form == Palm::Screw;
    const bool doum = form == Palm::Doum;
    const Vector3 collar{0.07f, screw ? 1.32f : doum ? 4.4f : 2.91f, 0};
    const uint32_t wood = screw ? 0xcc8d54 : 0xe39261;
    if (screw)
        PropRoots(b, collar, 2.1f, 0.21f, wood, 7);
    else
    {
        Buttresses(b, {0, 0.69f, 0}, 0.41f, 1.32f, wood);
        Trunk(b, {{}, {0.26f, collar.y * 0.5f, 0}, collar}, 0.47f, 0.25f, wood);
    }
    const int count = doum ? 2 : form == Palm::Aloe ? 6 : 3;
    for (int i = 0; i < count; ++i)
    {
        const float angle = doum ? i * kTurn / 2 : kGoldenAngle * i;
        const float height = doum ? (i == 0 ? 2.41f : 3.31f) : i == 0 ? 4.0f : b.Random(1.25f, 3.22f);
        const float spread = doum ? 1.72f : i == 0 ? 0.33f : b.Random(1.47f, 2.74f);
        const Vector3 head = collar + Radial(angle, spread * b.Shape, height);
        const Vector3 elbow = collar + Radial(angle - 0.39f, spread * 0.7f, height * 0.34f);
        Trunk(b, {collar, elbow, head - kUp * (0.34f * height), head}, 0.275f, 0.2f, wood);
        PalmHead(b, form, head, doum ? 1.51f : screw ? 1.61f : 1.0f,
            i == 0 || form == Palm::Aloe);
    }
}

void Saguaro(PlantBuilder& b)
{
    constexpr uint32_t kRind = 0x448c74;
    constexpr Vector3 kHeads[]{{0.41f, 6.84f, 0}, {-2.15f, 4.77f, 0.21f},
        {2.31f, 5.86f, 0.38f}, {1.86f, 2.98f, -0.81f}};
    const float bend = b.Random(0.39f, 0.59f);
    const auto middle = [bend](float t)
    {
        return Vector3{0.41f * t - bend * std::sin(kTurn * t), t * 6.84f, 0};
    };
    for (int arm = 0; arm < 4; ++arm)
    {
        const float radius = arm == 0 ? 1.01f : arm == 1 ? 0.61f : arm == 2 ? 0.45f : 0.364f;
        Vector3 top = kHeads[arm];
        const float level = arm == 1 ? 0.426f : arm == 2 ? 0.68f : 0.274f;
        if (arm == 0)
        {
            std::vector<Vector3> axis;
            for (int step = 0; step <= 8; ++step)
                axis.push_back(middle(step / 8.0f));
            Trunk(b, axis, radius * 0.94f, radius, kRind, Paint::Cactus);
        }
        else
        {
            top.x *= 0.75f + 0.25f * b.Shape;
            top.y += b.Random(-0.15f, 0.15f);
            const auto base = middle(level);
            const auto elbow = Vector3{top.x, base.y + 0.52f, top.z};
            const auto turn = base + (elbow - base) * 0.67f - kUp * 0.31f;
            Trunk(b, {base, turn, elbow, top}, radius, radius, kRind, Paint::Cactus);
        }
        b.Oval(top, {radius, 0.93f * radius, radius}, kRind, Paint::Cactus, 16);
        const int rows = 2 + static_cast<int>(b.Density * (arm == 0 ? 7 : 2));
        for (int i = 0; i < rows; ++i)
        {
            const float t = float(i) / (rows - 1);
            const auto node = arm == 0 ? middle(1 - 0.91f * t) : top - kUp * ((top.y - 6.84f * level - 0.48f) * t);
            for (int j = 0; j < 8; ++j)
            {
                const float theta = j * kTurn / 8;
                const Vector3 base = node + Radial(theta, radius, 0);
                for (int needle = 0; needle < 6; ++needle)
                {
                    const float turn = needle * kTurn / 6;
                    const auto spur = Radial(theta + 1.57f, 0.18f * std::sin(turn), 0.18f * std::cos(turn));
                    b.Leaf(base, base + Radial(theta, 0.19f, 0) + spur, 0.029f, 0xffbd3f, Paint::Grass);
                }
            }
        }
        b.Flower(top + kUp * (radius * 0.88f), radius * 0.67f, 0xfff3c7, 8);
    }
    DesertFloor(b, 2.97f);
}

void Bamboo(PlantBuilder& b)
{
    for (int i = -2; i <= 2; ++i)
    {
        constexpr float kHeights[]{6.47f, 7.8f, 5.57f, 4.16f, 2.71f};
        const float height = kHeights[i + 2] + b.Random(-0.24f, 0.25f);
        const float lean = b.Shape * b.Random(1.46f, 1.68f) * height / 7.0f * (i > 0 ? 0.71f : i == -1 ? 1.03f : 0.86f);
        const float radius = i == -1 ? 0.244f : 0.171f - std::abs(i) * 0.012f;
        const Vector3 foot{i * 0.59f, 0, std::sin(i * kGoldenAngle) * 0.48f};
        std::vector<Vector3> path{foot};
        for (int j = 1; j <= 8; ++j)
        {
            const float t = j / 8.0f;
            const Vector3 node = foot + Vector3{lean * t * t - height * 0.24f * t * (1 - t), height * t, 0.34f * t};
            path.push_back(node);
            const float joint = radius * (1.11f - 0.37f * t);
            const auto direction = (node - path[j - 1]).NormalizeOr(kUp);
            b.Stem({node - direction * 0.079f, node}, joint * 0.93f, joint, 0x677812, Paint::Stem, 15);
            b.Stem({node, node + direction * 0.052f}, joint, joint * 0.92f, 0xffdc65, Paint::Stem, 15);
            if (j != 8 && !(i < 0 && j == 6) && !(i == -1 && j == 4))
                continue;
            const float side = i == -2 || (i == -1 && j == 4) ? -1.0f : 1.0f;
            const float length = j == 8 && i == -1 ? 2.58f : i == -2 || j == 4 ? 0.53f : 0.74f;
            const auto reach = Vector3{side * length, 0.24f, b.Random(-0.69f, 0.77f)};
            const auto arch = node + reach * 0.53f + kUp * 0.34f;
            b.Stem({node, arch, node + reach}, 0.039f, 0.008f, 0x709a18, Paint::Stem, 7, 0.2f);
            const int blades = 3 + int((length > 2 ? 11 : 5) * b.Density);
            for (int k = 0; k < blades; ++k)
            {
                const float along = float(k) / (blades - 1);
                const auto anchor = along < 0.5f ? node + (arch - node) * (along * 2) :
                    arch + (node + reach - arch) * (along * 2 - 1);
                const float sweep = k % 3 == 0 ? 0.94f : 0.59f;
                const auto blade = Vector3{side * sweep, k % 3 ? b.Random(-0.95f, -0.41f) : 0.086f, b.Random(-0.52f, 0.48f)};
                b.GroveBlade(anchor, anchor + blade, kUp * 0.19f, 0.138f, b.Random(-0.35f, 0.45f),
                             k % 3 ? 0x69921c : 0xbed42b, Paint::Grass);
            }
        }
        Trunk(b, path, radius, radius * 0.64f, i % 2 ? 0x598c0f : 0x86ac28, Paint::Stem);
        Grass(b, foot, 0.83f, 0x9db132, 0x658829);
    }
    b.Stem({{1.98f, 0, 0}, {2.32f, 1.13f, 0}}, 0.24f, 0.02f, 0xabb52a, Paint::Stem);
    for (int j = 0; j < 8; ++j)
    {
        const auto node = Vector3{1.98f, 0, 0} + Vector3{0.34f, 1.13f, 0} * (j * 0.11f);
        b.Leaf(node + Radial(j * kGoldenAngle, 0.19f - j * 0.016f, 0), node + Vector3{0.14f, 0.44f, 0},
               0.17f - j * 0.013f, j % 2 ? 0xb77337 : 0xc49945, Paint::Stem);
    }
}

void SnowBank(PlantBuilder& b, Vector3 base, float width)
{
    for (int j = 0; j < 11; ++j)
    {
        const auto foot = base + Radial(j * kGoldenAngle, width * j * 0.091f, 0);
        const float span = width * b.Random(0.33f, 0.63f);
        const float rise = span * (0.66f - j * 0.046f);
        b.Crag(foot, {span, rise, span}, 0x7d777a);
        b.Oval(foot + kUp * rise, {span, span * 0.26f, span}, kSnow, Paint::Snow, 12);
    }
}

void BirchFan(PlantBuilder& b, Vector3 base, float angle, float length, float width, int depth)
{
    const auto joint = base + Radial(angle + b.Random(-0.49f, 0.49f), length * 0.43f, length * 0.34f);
    const auto end = base + Radial(angle, length * b.Shape, length * b.Random(0.61f, 1.05f));
    b.Stem({base, joint, end}, width, width * 0.47f, depth == 3 ? 0xf1d3ac : 0xb85d2a,
           depth == 3 ? Paint::Birch : Paint::Bark, 6, depth ? 0 : 0.41f);
    if (!depth)
        return;
    if (depth >= 2)
        b.Stem({joint + kUp * width, end + kUp * width * 0.53f}, width * 0.54f, width * 0.23f, kSnow, Paint::Snow, 6);
    BirchFan(b, end, angle - b.Random(0.21f, 0.77f), length * 0.72f, width * 0.57f, depth - 1);
    BirchFan(b, joint, angle + b.Random(0.49f, 1.69f), length * 0.76f, width * 0.53f, depth - 1);
    if (depth == 1)
        BirchFan(b, end, angle + 1.2f, length * 0.55f, width * 0.47f, 0);
}

void PaperBirches(PlantBuilder& b)
{
    constexpr Vector3 kLeaders[]{{0.52f, 6.72f, -0.07f}, {-1.18f, 4.64f, 0.27f},
                                {1.31f, 3.83f, 0.78f}, {1.97f, 4.34f, -0.21f}};
    for (int i = 0; i < 4; ++i)
    {
        const float thickness = i ? 0.146f : 0.405f;
        const Vector3 base{i == 1 ? -0.79f : i * 0.32f, 0, i == 0 ? -0.35f : 0};
        const auto top = kLeaders[i] + Radial(i * kGoldenAngle, 0.18f, b.Random(-0.29f, 0.29f));
        const auto hip = base + (top - base) * 0.39f - Vector3{0.25f, 0, 0};
        const auto elbow = hip + (top - hip) * 0.53f + Vector3{0.08f, 0, 0.23f};
        Trunk(b, {base, hip, elbow, top}, thickness, thickness * 0.41f, 0xfff5dc, Paint::Birch);
        const int arms = 5 + int((i ? 3 : 7) * b.Density);
        for (int j = 0; j < arms; ++j)
        {
            const auto start = j == 0 ? hip : j <= 3 ? elbow : top;
            const float length = b.Random(0.59f, 0.88f) * (i ? 0.81f : 1);
            BirchFan(b, start, j * kGoldenAngle + i, length, i ? 0.063f : 0.078f, 3);
        }
        SnowBank(b, base, i ? 0.74f : 1.48f);
    }
}

void WinterForks(PlantBuilder& b, bool coral)
{
    const uint32_t wood = coral ? 0x923f9e : 0x673c43;
    const auto surface = coral ? Paint::Stem : Paint::Bark;
    const std::vector<Vector3> spine{{}, {-0.34f, 1, 0}, {0.23f, 1.93f, 0.17f}, {-0.19f, 3.15f, 0.31f},
        {0.32f, 4.26f, 0}, {0.79f, 5.25f, -0.41f}, {0.58f, 6.23f, -0.17f}};
    Trunk(b, spine, coral ? 0.68f : 0.53f, 0.106f, wood, surface);
    Buttresses(b, spine[1], 0.58f, 2.26f, wood);
    if (!coral)
        SnowBank(b, {}, 1.69f);

    // Shelves alternate across the crooked leader. Fruit hangs below the
    // branch tips, whereas the luminous coral buds curl upward.
    constexpr Vector3 kSpans[]{{2.14f, 1.45f, 0.49f}, {-2.15f, 0.57f, -0.73f},
        {3.15f, 0.69f, -0.43f}, {-1.36f, 0.97f, 1.29f}, {2.46f, 0.65f, 1.02f},
        {-1.77f, 0.89f, -0.11f}, {1.34f, 1.04f, -0.71f}, {-1.16f, 0.28f, 0.73f}};
    for (int i = 0; i < 8; ++i)
    {
        const auto start = spine[1 + (i * 5 + 2) / 7];
        auto delta = kSpans[i];
        delta.x *= b.Shape * b.Random(0.92f, 1.1f);
        const auto elbow = start + delta * 0.31f + Vector3{0, coral ? -0.13f : 0.39f, -0.15f};
        const auto wrist = start + delta * 0.62f + Vector3{0, -0.08f, 0.24f};
        const auto end = start + delta;
        const float radius = (coral ? 0.309f : 0.197f) - 0.013f * i;
        b.Stem({start, elbow, wrist, end}, radius, coral ? 0.091f : 0.052f, wood, surface, 11);
        if (!coral)
            b.Stem({elbow + kUp * radius * 0.74f, wrist + kUp * radius * 0.46f, end + kUp * 0.043f},
                   radius * 0.36f, 0.013f, kSnow, Paint::Snow, 6);
        for (int j = 0; j < 3 + int(3 * b.Density); ++j)
        {
            const auto node = j == 0 ? elbow : j == 1 ? wrist : j == 2 ? (elbow + wrist) * 0.5f : end;
            const float yaw = j * kGoldenAngle + i;
            const float sign = delta.x > 0 ? 1 : -1;
            const auto fork = node + Radial(yaw, 0.39f, b.Random(0.14f, 0.55f)) + Vector3{sign * 0.18f, 0, 0};
            const auto tip = fork + Radial(yaw - 0.67f, 0.33f, b.Random(0.04f, 0.39f));
            b.Stem({node, fork, tip}, coral ? 0.137f : 0.058f, coral ? 0.064f : 0.023f, wood, surface, 7, 0.19f);
            for (int k = 0; k < 3; ++k)
            {
                const auto bud = tip + Radial(yaw + k * kGoldenAngle, 0.33f, b.Random(0.12f, 0.43f));
                b.Stem({tip, bud}, coral ? 0.074f : 0.019f, coral ? 0.043f : 0.01f, wood, surface, 6, 0.27f);
                if (coral)
                    b.Oval(bud, {0.134f, 0.154f, 0.134f}, 0xffb9ec, Paint::Fruit, 10, 0.39f);
            }
            if (coral || j % 2 == 0)
                continue;
            const auto pendant = node + Radial(yaw, 0.26f, -0.31f);
            b.Stem({node, pendant}, 0.029f, 0.017f, wood, Paint::Stem, 6, 0.27f);
            for (int k = 0; k < 10; ++k)
            {
                const auto berry = pendant + Radial(kGoldenAngle * k, 0.29f - 0.014f * k, -0.14f - 0.031f * k);
                b.Stem({pendant, berry}, 0.014f, 0.006f, 0x9b4421, Paint::Stem, 4, 0.41f);
                b.Oval(berry, {0.122f, 0.12f, 0.122f}, k % 3 ? 0xf12b22 : 0xb11325, Paint::Fruit, 10, 0.45f);
            }
        }
    }
}

void MarshWillow(PlantBuilder& b)
{
    for (int i = 0; i < 2; ++i)
    {
        const float sign = i ? 1.0f : -1.0f;
        const Vector3 knee{sign * 0.43f, 1.11f, 0};
        const Vector3 hub{sign * 0.91f, i ? 2.19f : 2.69f, i ? 0.31f : -0.37f};
        Trunk(b, {{}, knee, hub + Vector3{0.31f, -0.46f, 0}, hub}, 0.63f, 0.51f, 0x774552);
        Buttresses(b, knee, 0.52f, 1.56f, 0x774552, true);
        b.Oval(hub, {0.57f, 0.29f, 0.57f}, 0x96a336, Paint::Moss, 11);
        const int stems = 5 + int(6 * b.Density);
        for (int j = 0; j < stems; ++j)
        {
            const float turn = j * kGoldenAngle;
            const auto tip = hub + Radial(turn, b.Shape * 1.53f, b.Random(2.35f, 4.22f)) + Vector3{1.02f, 0, 0};
            const auto bend = hub + (tip - hub) * 0.47f - Vector3{0.32f, 0, 0};
            b.Stem({hub, bend, tip}, 0.066f, 0.014f, 0xc48557, Paint::Bark, 8, 0.28f);
            for (int k = 0; k < 6; ++k)
            {
                const auto bud = k < 2 ? hub + (bend - hub) * (0.56f + k * 0.22f) : bend + (tip - bend) * ((k - 2) / 3.0f);
                const auto end = bud + Radial(turn + k * kGoldenAngle, 0.27f, 0.35f);
                b.Leaf(bud, end, 0.086f, k % 2 ? 0xb9c23f : 0x87a136);
                if (k >= 4)
                    b.Oval(bud, {0.089f, 0.172f, 0.089f}, 0xf1dfba, Paint::Snow, 10, 0.52f);
            }
        }
    }
}

void CaveMushroom(PlantBuilder& b)
{
    constexpr uint32_t kStalk = 0xeacdac;
    const Vector3 top{0.12f, 5.48f, 0};
    Trunk(b, {{}, {-0.41f, 1.34f, 0}, {0.62f, 2.92f, 0.18f}, {-0.31f, 4.13f, 0}, top}, 1.27f, 0.62f, kStalk, Paint::Gills);
    Buttresses(b, {-0.41f, 1.34f, 0}, 1.29f, 3.42f, kStalk);
    b.Cap(top, {4.21f, 1.81f, 3.64f}, 0x215da2, 0x42ebdb, Paint::Spots, 0.077f, -0.29f);
    const int count = 2 + static_cast<int>(7 * b.Density);
    for (int i = 0; i < count; ++i)
    {
        const Vector3 foot = Radial(kGoldenAngle * i, b.Random(0.82f, 2.29f), 0.04f);
        const float height = b.Random(0.67f, 2.31f);
        const Vector3 tip = foot + Radial(kGoldenAngle * i, 0.38f, height);
        b.Stem({foot, foot + kUp * (height * 0.65f), tip}, 0.19f, 0.09f, kStalk, Paint::Stem);
        b.Cap(tip, Vector3{0.43f, 0.26f, 0.43f} * height, 0x215da2, 0x62efc8, Paint::Spots, 0.043f, -0.28f);
    }
}

void Shelves(PlantBuilder& b)
{
    constexpr uint32_t kWood = 0x59364c;
    const std::vector<Vector3> path{{}, {-0.33f, 1.53f, 0}, {0.37f, 2.8f, 0.21f}, {0.58f, 3.91f, 0}, {-0.46f, 5.32f, 0}, {-0.28f, 6.74f, 0}};
    Trunk(b, path, 1.21f, 0.45f, kWood);
    Buttresses(b, path[1], 0.97f, 3.05f, kWood);
    const int count = 4 + static_cast<int>(4 * b.Density);
    for (int i = 0; i < count; ++i)
    {
        const bool hero = i == 0 || i == 2;
        const float angle = hero ? b.Random(3.21f, 3.64f) : i % 2 ? b.Random(-0.67f, 0.61f) : kGoldenAngle * i;
        const float size = hero ? b.Random(2.23f, 2.71f) : b.Random(0.54f, 1.41f);
        const Vector3 node = path[1 + i * 4 / count];
        const Vector3 hub = node + Radial(angle, 0.63f * size + b.Shape * 0.94f, i % 2 == 0 ? 0.61f : -0.21f);
        b.Stem({node, hub}, 0.29f, 0.13f, kWood);
        b.Cap(hub, {size, size * 0.57f, size}, 0x206d83, 0x4fe8d3, Paint::Cap, 0.047f, -0.24f);
        for (int j = 0; j < 9; ++j)
        {
            const float yaw = angle + (j - 4) * 0.39f;
            const Vector3 origin = hub + Radial(yaw, 0.81f * size, size * (-0.097f - 0.25f * std::sin(yaw)));
            const Vector3 drop = origin - kUp * b.Random(0.52f, 1.39f);
            b.Stem({origin, drop}, 0.012f, 0.009f, 0xffdc5c, Paint::Stem, 4, 0.58f);
            b.Oval(drop, {0.052f, 0.068f, 0.052f}, 0xffbf22, Paint::Fruit, 6, 0.58f);
        }
    }
    const auto crown = path.back() + Vector3{-0.83f, 0.14f, 0.57f};
    b.Cap(crown, {1.38f, 0.58f, 1.41f}, 0x318eaf, 0x6eeddd, Paint::Cap, 0.053f, -0.23f);
    b.Stem({path[4], path.back(), {0.37f, 7.61f, 0.14f}}, 0.56f, 0.11f, kWood);
}

void Lotus(PlantBuilder& b)
{
    constexpr uint32_t kBark = 0x957043;
    constexpr Vector3 kPads[]{
        {0.86f, 5.86f, -0.15f}, {2.53f, 4.93f, 0.76f},
        {-1.49f, 4.91f, -0.67f}, {2.15f, 3.99f, -0.54f}, {-2.15f, 3.27f, -0.19f},
        {-0.17f, 3.44f, 1.85f}, {2.64f, 2.41f, -0.46f}, {-2.41f, 2.09f, 0.63f},
        {0.61f, 2.61f, 1.51f}};
    constexpr float kRadii[]{0, 0, 1.88f, 1.45f, 1.38f, 1.11f, 1.04f, 0.76f, 0.94f};
    const Vector3 collar{0, 1.11f, 0};
    PropRoots(b, collar, 3.37f, 0.26f, kBark, 12);
    for (int i = 0; i < 9; ++i)
    {
        const float angle = i * kGoldenAngle;
        const auto top = Vector3{kPads[i].x * b.Shape, kPads[i].y, kPads[i].z}
                       + Radial(angle, b.Random(0.06f, 0.24f), b.Random(-0.15f, 0.13f));
        const auto base = collar + Radial(angle, 0.67f, -0.39f);
        const auto lower = collar + Radial(angle + 1.42f, 0.74f, 0.19f);
        const auto joint = Radial(angle + 2.48f, 0.81f, 1.41f + 0.27f * (top.y - 1.41f));
        const auto upper = top + Vector3{-0.24f * top.x, -0.37f * (top.y - joint.y), -0.29f * top.z};
        const auto knee = Radial(angle - 0.42f, 1.57f, 0.94f);
        b.Stem({lower, base, knee, Radial(angle, 2.48f, 0)}, 0.31f, 0.095f, kBark, Paint::Bark, 10);
        if (i % 3 == 0)
            b.Oval(knee + kUp * 0.15f, {0.37f, 0.16f, 0.35f}, 0x92af36, Paint::Moss);
        Trunk(b, {base, lower, joint, upper, top}, 0.26f, 0.068f, i % 2 ? kBark : 0x877447);
        if (i == 0)
        {
            Rosette(b, top, 1.71f, 0.37f, -0.16f, 0.36f, 15, 0xad79be, 0xebbfec, Paint::Petal);
            Rosette(b, top, 1.17f, 0.94f, -0.16f, 0.29f, 11, 0xd695c3, 0xfff1de, Paint::Petal);
            Rosette(b, top, 0.39f, 0.83f, 0, 0.065f, 24, 0xff8922, 0xffcd28, Paint::Petal);
        }
        else if (i == 1)
        {
            b.Stem({top, top + kUp * 0.49f}, 0.21f, 0.5f, 0xb2b942, Paint::Fruit, 12);
            for (int j = 0; j < 9; ++j)
                b.Oval(top + Radial(j * kGoldenAngle, 0.18f + j * 0.028f, 0.49f), {0.074f, 0.04f, 0.074f}, 0x5d6334, Paint::Fruit, 6);
        }
        else
        {
            const float radius = b.Random(0.94f, 1.06f) * kRadii[i];
            const float tilt = b.Random(0.11f, 0.29f);
            b.Cap(top, {radius, 0.11f, radius}, i % 2 ? 0x338770 : 0x589747, 0x426939, Paint::Leaf, 0.041f, tilt);
            for (int j = 0; j < 17; ++j)
            {
                const float turn = j * kTurn / 17;
                const float slope = tilt * radius * std::sin(turn);
                const auto center = top + kUp * 0.116f;
                const auto mid = top + Radial(turn, radius * 0.53f, 0.098f + slope * 0.53f);
                const auto edge = top + Radial(turn, radius * 0.94f, 0.04f + slope * 0.94f);
                b.Stem({center, mid, edge}, 0.016f * radius, 0.004f, 0xa2bf63, Paint::Stem, 4, 0.14f);
            }
        }
    }
}

} // namespace

void GrowCanopy(PlantBuilder& b, int habitat, int slot)
{
    // Four canopy specimens per habitat in sheet order, before the understory.
    switch (habitat * 4 + slot)
    {
    case 0:
        b.GrowOak();
        break;
    case 1:
        GrowConifer(b, Conifer::Spruce);
        break;
    case 2:
        Broadleaf(b, {Crown::Maple, {0x9c5330, 0xb13519, 0xe94b13, 0xff932d}, 3.16f, 0.65f, 2.97f, 8, 1.38f}, 0.47f, 2.68f, 1.54f);
        break;
    case 3:
        Broadleaf(b, {Crown::Willow, {0xd5a57c, 0x577a37, 0x9ebd51, 0xd4e97c}, 2.95f, 0.95f, 2.28f, 9}, 0.54f, 5.26f, -1.02f);
        break;
    case 4:
        Broadleaf(b, {Crown::Jungle, {0x94502c, 0x0d563c, 0x39862a, 0x9cc732}, 4.28f, 0.86f, 2.44f, 10}, 1.32f, 6.78f, -0.75f);
        break;
    case 5:
        TreeFern(b);
        break;
    case 6:
        Broadleaf(b, {Crown::Coral, {0xad6235, 0x4c6228, 0x69932c, 0x9ec139}, 2.97f, 0.83f, 2.41f, 8, 0.67f}, 0.61f, 3.41f, 1.41f);
        break;
    case 7:
        WildBanana(b);
        break;
    case 8:
        Saguaro(b);
        break;
    case 9:
        JoshuaTree(b);
        break;
    case 10:
        Broadleaf(b, {Crown::Ironwood, {0xd6ac87, 0x8c8072, 0x9da48b, 0xbbc5ab}, 3.65f, 0.65f, 2.27f, 10, 1.77f}, 0.69f, 2.23f, -1.45f);
        break;
    case 11:
        Broadleaf(b, {Crown::Rose, {0xdea472, 0x264f2c, 0x679223, 0x9aca3a}, 2.18f, 0.9f, 2.07f, 7}, 1.04f, 2.88f, 0.34f);
        break;
    case 12:
        Broadleaf(b, {Crown::Mangrove, {0xaf5930, 0x4d7620, 0x86b82a, 0xc4d943}, 2.88f, 0.96f, 2.17f, 8}, 0.67f, 4.28f, 1.29f);
        break;
    case 13:
        Broadleaf(b, {Crown::Silver, {0xd2b399, 0x627461, 0x839d83, 0xbdc7a2}, 2.62f, 0.77f, 2.82f, 9}, 0.61f, 3.47f, -1.49f);
        break;
    case 14:
        GrowPalm(b, Palm::Screw);
        break;
    case 15:
        Broadleaf(b, {Crown::Hibiscus, {0xac7a4d, 0x436a22, 0x699531, 0xbacf2b}, 3.44f, 0.71f, 1.74f, 8, 0.72f}, 0.59f, 2.34f, -1.46f);
        break;
    case 16:
        Broadleaf(b, {Crown::SnowPine, {0xb26645, 0x264451, 0x357467, 0x6da25d}, 3.56f, 0.77f, 3.79f, 9, 0.63f}, 0.89f, 3.05f, -1.7f);
        break;
    case 17:
        PaperBirches(b);
        break;
    case 18:
        GrowConifer(b, Conifer::Fir);
        break;
    case 19:
        WinterForks(b, false);
        break;
    case 20:
        b.GrowCherry();
        break;
    case 21:
        Bamboo(b);
        break;
    case 22:
        Broadleaf(b, {Crown::Wisteria, {0xa66c46, 0x4d7429, 0x8faf25, 0xcce139}, 3.21f, 0.86f, 1.61f, 9}, 0.63f, 4.13f, 1.17f);
        break;
    case 23:
        b.GrowMagnolia();
        break;
    case 24:
        b.GrowSequoia();
        break;
    case 25:
        GrowConifer(b, Conifer::Redwood);
        break;
    case 26:
        Broadleaf(b, {Crown::Cedar, {0xa7502b, 0x1e4d32, 0x59862e, 0xa6c12a}, 3.64f, 0.79f, 3.86f, 9}, 0.94f, 4.62f, -0.98f);
        break;
    case 27:
        GrowConifer(b, Conifer::Hemlock);
        break;
    case 28:
        CaveMushroom(b);
        break;
    case 29:
        b.GrowTrumpets();
        break;
    case 30:
        WinterForks(b, true);
        break;
    case 31:
        Shelves(b);
        break;
    case 32:
        Broadleaf(b, {Crown::Cypress, {0xc59e79, 0x185338, 0x4d832e, 0x91b42b}, 3.81f, 0.66f, 2.49f, 10, 2.56f}, 0.8f, 3.81f, 1.7f);
        break;
    case 33:
        GrowConifer(b, Conifer::Shore);
        break;
    case 34:
        WildOlive(b);
        break;
    case 35:
        Broadleaf(b, {Crown::Strawberry, {0xce6238, 0x355f23, 0x689522, 0xafd229}, 2.83f, 0.8f, 2.41f, 7, 1.96f}, 0.51f, 2.64f, 1.22f);
        break;
    case 36:
        Broadleaf(b, {Crown::Baobab, {0xc99b78, 0x54701a, 0x92ad24, 0xc6ce23}, 3.46f, 0.77f, 2.36f, 11}, 2.13f, 5.93f, 0.52f);
        break;
    case 37:
        Broadleaf(b, {Crown::Acacia, {0x89522f, 0x65751e, 0xa5ad1a, 0xe1ca36}, 4.61f, 0.91f, 1.59f, 11, 0.47f}, 0.42f, 3.41f, 1.03f);
        break;
    case 38:
        GrowPalm(b, Palm::Doum);
        break;
    case 39:
        GrowPalm(b, Palm::Aloe);
        break;
    case 40:
        Broadleaf(b, {Crown::Swamp, {0x9b5934, 0x194243, 0x387877, 0x74a794}, 3.67f, 0.87f, 3.26f, 8}, 1.22f, 5.72f, 0.93f);
        break;
    case 41:
        MarshWillow(b);
        break;
    case 42:
        Broadleaf(b, {Crown::Lantern, {0x7d463a, 0x19283e, 0x283f52, 0x557483}, 3.1f, 0.8f, 2.92f, 7, 1.12f}, 0.63f, 2.71f, 1.86f);
        break;
    case 43:
        Lotus(b);
        break;
    }
}
} // namespace GameEngine::ProcThreeTree
