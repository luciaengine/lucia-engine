#include "VegetationPaint.h"

#include "Vegetation.h"
#include "ProcThreeTreeMatsynth.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Noise/ValueNoise2D.h"
#include "Types/ColorUtils.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <nlohmann/json.hpp>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Math::Clamp01;
using Math::Fract;
using Math::Lerp;
using Math::SmoothStep;
using Mathematics::Vector2;
using Mathematics::Vector3;
using Noise::ValueLatticeHash;
using Noise::ValueNoise2D;

constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
constexpr uint32_t kTiles = 4;
constexpr float kMargin = 0.02f;

float UnitSetting(const nlohmann::json& object, const char* key, float fallback)
{
    const auto value = object.find(key);
    return value != object.end() && value->is_number() ? Clamp01(value->get<float>()) : fallback;
}

ColorSRGB Mix(ColorSRGB a, ColorSRGB b, float weight)
{
    return {Lerp(a.r, b.r, weight), Lerp(a.g, b.g, weight), Lerp(a.b, b.b, weight)};
}

// The atlas multiplies linear vertex color. Glaze shifts the hue of individual brush strokes
// toward amber or blue without replacing the plant's palette.
struct Stroke
{
    float Value;
    float Height;
    float Roughness;
    float Glaze = 0.0f;
    float Fleck = 0.0f;
    float Halo = 0.0f;
};

// Cracks follow the skin of a mature mushroom. Vary the gap and the
// relief between neighboring plates without adding geometry above the cap.
Stroke CrackedCap(float u, float v, uint32_t seed)
{
    const float wash = ValueNoise2D(u * 7, v * 13, seed);
    const float fiber = ValueNoise2D(u * 68, v * 61, seed + 2);
    const float x = u * 7.5f + 0.26f * wash + 0.05f * fiber;
    const float y = v * 7.5f + 0.29f * ValueNoise2D(13 * u, 6 * v, seed + 3);
    const int column = int(std::floor(x + 0.5f));
    const int row = int(std::floor(y + 0.5f));
    float nearest = 5, second = 5;
    for (int j = row - 1; j <= row + 1; ++j)
        for (int i = column - 1; i <= column + 1; ++i)
        {
            const float dx = x - i + (ValueLatticeHash(i, j, seed) - 0.5f) * 0.72f;
            const float dy = y - j + (ValueLatticeHash(i, j, seed + 1) - 0.5f) * 0.74f;
            const float d = dx * dx + dy * dy;
            second = std::min(second, std::max(nearest, d));
            nearest = std::min(nearest, d);
        }
    const float edge = std::hypot(u - 0.5f, v - 0.5f);
    const float gap = std::sqrt(second) - std::sqrt(nearest);
    const float width = 0.056f + 0.028f * fiber + 0.036f * wash;
    const float crack = SmoothStep(width + 0.037f, width * 0.24f, gap) * SmoothStep(0.5f, 0.40f, edge);
    const float rim = SmoothStep(0.44f, 0.5f, edge);
    return {0.92f + 0.11f * wash + 0.05f * fiber + 0.09f * crack,
            0.61f - 0.27f * crack - 0.17f * nearest, 0.72f, rim * 0.31f, crack + rim * 0.42f};
}

// A brush mark in each period, with width expressed as a fraction of that period.
float StrokeBand(float phase, float width)
{
    return SmoothStep(width, 0.25f * width, std::abs(Fract(phase + 0.5f) - 0.5f));
}

// Keep the grain continuous around a stem even at noninteger frequencies.
float Grain(float u, float v, float scale, uint32_t seed)
{
    const float noise = ValueNoise2D(u * scale, v, seed);
    if (u < 0.8f)
        return noise - 0.5f;
    return Lerp(noise, ValueNoise2D((u - 1) * scale, v, seed), SmoothStep(0.8f, 1.0f, u)) - 0.5f;
}

float Knot(Vector2 offset, float reach, float twist)
{
    if (std::abs(offset.x) >= reach || std::abs(offset.y) >= reach)
        return 0.0f;
    // A tight eye unwinds into the surrounding fibers without a hard seam.
    const float t = Clamp01(1 - offset.Length() / reach);
    const float turn = twist * t * t * (1.09f + 0.28f * t);
    return (std::cos(turn) - 1) * offset.x - std::sin(turn) * offset.y;
}

// Narrow, intermittent strokes dragged along the direction of growth. Keep the two scales
// aligned so that a broad stroke carries finer streaks of pigment along its length.
float Brush(float flow, float v, float detail, uint32_t seed)
{
    const float broad = Grain(Fract(flow), v * 3.8f, 19 * detail, seed);
    const float fine = Grain(Fract(flow + 0.009f * broad), v * 9, 55 * detail, seed + 1);
    return 0.68f * broad + 0.32f * fine;
}

// A staggered field of pointed marks. The two sides of each broken ridge
// carry different pigments, and its pressure falls off toward both ends.
float Gouge(float u, float v, float columns, float rows, uint32_t seed)
{
    const float y = v * rows;
    const int row = int(y);
    const float across = Fract(u + ValueLatticeHash(1, row, seed)) * columns;
    const int cell = int(across);
    const float pressure = ValueLatticeHash(cell, row, seed + 1);
    const float slope = ValueLatticeHash(cell, row, seed + 2) - 0.5f;
    const float t = Fract(y) - 0.5f;
    const float width = (0.25f + 0.24f * pressure) * (1 - 2 * std::abs(t));
    const float dx = Fract(across) - 0.5f - slope * t;
    const float cut = SmoothStep(width, 0.53f * width - 0.01f, std::abs(dx));
    const float shade = Lerp(0.84f, -1.0f, SmoothStep(-0.15f, 0.07f, dx));
    return shade * cut * pressure;
}

// A sliver of exposed wood splits away from a dark edge. Stagger each
// rank of marks so adjacent splinters end at different heights.
float Splinter(float across, float along, uint32_t seed)
{
    const int column = int(Fract(across) * 23);
    const float y = along * 7 + ValueLatticeHash(column, 0, seed);
    const int row = int(y);
    const float t = Fract(y);
    const float tilt = ValueLatticeHash(column, row, seed + 1);
    const float width = 0.21f * (1 - std::abs(t * 2 - 1));
    const float x = Fract(across * 23) - 0.5f - (t - 0.5f) * (tilt * 1.4f - 0.7f);
    const float mark = SmoothStep(width + 0.029f, width, std::abs(x));
    return mark * (ValueLatticeHash(column, row, seed + 2) - 0.5f);
}

// A broken ribbon has a lit plane, a split edge and two angled ends.
// Stagger the ends down each column so a whole row cannot break at once.
float BarkPlate(float u, float v, float columns, float rows, uint32_t seed)
{
    const float x = Fract(u) * columns;
    const int column = int(x);
    const float y = v * rows + ValueLatticeHash(column, 0, seed);
    const int row = int(y);
    const float pressure = ValueLatticeHash(column, row, seed + 1);
    const float t = Fract(y) - 0.5f;
    const float tilt = ValueLatticeHash(column, row, seed + 2) - 0.5f;
    const float dx = Fract(x) - 0.5f + tilt * (0.32f + t * 0.44f);
    const float radius = 0.34f - 0.41f * std::abs(t) + 0.13f * pressure;
    const float end = SmoothStep(0.49f, 0.43f, std::abs(t) + 0.45f * std::abs(dx - tilt * t));
    const float plane = SmoothStep(radius, radius - 0.08f, std::abs(dx));
    const float crack = SmoothStep(0.095f, 0.016f, std::abs(dx - radius * 0.64f));
    const float light = SmoothStep(0.14f, 0.02f, std::abs(dx + radius * 0.64f));
    return end * plane * (pressure * 0.86f - 0.43f + 0.47f * light - 0.77f * crack);
}

// Scatter overlapping spoon-shaped shoots. Each tip catches light along
// one shoulder, leaving the other half in the shadow of the row above.
float MossLeaves(float u, float v, float columns, float rows, uint32_t seed)
{
    const float y = (v + 1) * rows;
    float pile = 0;
    for (int row = int(y); row >= int(y) - 1; --row)
    {
        const float x = Fract(u + ValueLatticeHash(row, 0, seed)) * columns;
        const int col = int(x);
        const float lift = ValueLatticeHash(col, row, seed + 1);
        const float lean = ValueLatticeHash(col, row, seed + 2) - 0.5f;
        const float t = (y - row - 0.07f) / (1.08f + 0.71f * lift);
        if (t <= 0 || t >= 1)
            continue;
        const float dx = Fract(x) - 0.5f + lean * (t - 0.45f) * 0.53f;
        const float width = std::sqrt(t * (1 - t)) * (0.53f + 0.39f * t);
        const float leaf = SmoothStep(width + 0.035f, width - 0.035f, std::abs(dx));
        const float glint = SmoothStep(0.12f, 0.025f, std::abs(dx + width * 0.49f));
        pile = std::max(pile, leaf * (0.23f + 0.42f * t + 0.18f * lift + 0.17f * glint));
    }
    return pile;
}

Stroke MossPile(float u, float v, float wash, float grain, float detail, uint32_t seed, int specimen)
{
    if (specimen == 6 || specimen == 99)
    {
        // Overlapping scales lean away from the stem on alternating sides.
        // Leave the broad highlight and shadow to the whole rosette.
        const float drift = 0.016f * wash + 0.007f * grain;
        const float left = MossLeaves(u + 0.36f * v + drift, v, 24, 11, seed + 5);
        const float right = MossLeaves(u - 0.42f * v + drift, v + 0.047f, 27, 13, seed + 7);
        const float scales = std::max(left, right);
        const float tips = SmoothStep(0.42f, 0.81f, scales + 0.14f * grain);
        const float fine = MossLeaves(u - drift, v, std::round(51 * detail), 29, seed + 11);
        return {0.764f + 0.21f * scales + 0.116f * tips + 0.086f * fine + 0.085f * wash,
                0.41f + 0.041f * scales + 0.019f * fine, 0.93f, 0.32f * scales - 0.12f, 0.84f, 0.33f * tips};
    }
    const bool cushion = specimen == 15 || specimen == 51;
    const bool star = specimen == 62 || specimen == 69 || specimen == 96;
    const float drift = u + 0.018f * wash + 0.006f * grain + v * 0.047f;
    const float domes = Grain(Fract(drift), v * 5, cushion ? 9 : 6, seed + 3);
    const float columns = std::round((star ? 31 : cushion ? 15 : 21) * detail);
    const float shoot = MossLeaves(drift, v + 0.045f * domes, columns, star ? 11 : 9, seed);
    const float tip = MossLeaves(drift - 0.08f * v, v, columns * 2, 19, seed + 14);
    const float sun = SmoothStep(-0.3f, 0.33f, domes + 0.53f * wash + 0.23f * grain);
    const float fleck = SmoothStep(0.46f, 0.81f, tip + 0.23f * grain);
    const float velvet = 0.38f + sun * 0.29f + 0.27f * shoot + 0.15f * tip + 0.12f * fleck + 0.079f * v;
    return {velvet, 0.32f + 0.14f * sun + 0.057f * shoot + 0.022f * tip, 0.92f - 0.12f * shoot,
            0.78f * sun + 0.45f * shoot - 0.52f + 0.19f * fleck, sun, fleck};
}

// The banana chart runs along U. Cross veins fan from the raised rib
// at V = 0.43 and turn toward the torn outer edge.
Stroke BananaGrain(float u, float v, float detail, uint32_t seed)
{
    const float d = std::abs(v - 0.43f);
    const float across = u - d * (0.36f - 0.22f * u) - d * d * 0.77f;
    const float streak = Grain(Fract(across), d * 13, 61 * detail, seed);
    const float wash = Grain(Fract(across), d * 6, 14, seed + 1);
    const float phase = 25 * across + 0.079f * wash;
    const float vein = StrokeBand(phase, 0.091f);
    const float fold = StrokeBand(phase + 0.14f, 0.19f);
    const float glaze = SmoothStep(-0.08f, 0.23f, wash + 0.31f * streak);
    return {0.815f + 0.142f * streak + 0.11f * glaze + 0.094f * vein - 0.048f * fold,
            0.47f + 0.043f * vein - 0.019f * fold + 0.059f * wash, 0.62f, glaze - 0.38f + vein};
}

Stroke RibbonLeaf(float u, float v, float detail, uint32_t seed)
{
    const float x = u - 0.5f + 0.014f * Grain(u, v * 3, 5, seed);
    const float wash = Grain(u, v * 4, 17, seed + 1);
    const float fiber = Grain(u, v * 7, 91 * detail, seed + 2);
    const float stripe = SmoothStep(0.057f, 0.035f, std::abs(x + 0.053f));
    const float crease = SmoothStep(0.035f, 0.006f, std::abs(x - 0.046f));
    return {0.79f + 0.2f * wash + 0.145f * fiber + 0.33f * stripe - 0.17f * crease + 0.11f * v,
            0.49f + 0.11f * stripe - 0.065f * crease + 0.04f * fiber, 0.57f, stripe + 0.59f * fiber, stripe};
}

// The long planes follow the trunk UVs through the bend. Break only one edge
// of a plane into shorter strokes, leaving room for uninterrupted color.
Stroke OakBark(float u, float v, float detail, uint32_t seed)
{
    const float swell = Grain(u, 1.94f * v, 6, seed);
    const float curl = Grain(u, 3.43f * v, 12, seed + 1);
    const float grain = Fract(u + 0.036f * swell + 0.012f * curl);
    const float drag = Grain(grain, 3.71f * v, 41 * detail, seed + 2);
    const float edge = Grain(grain, 9.2f * v, 66 * detail, seed + 3);
    const float wash = Grain(grain, 1.72f * v, 19, seed + 4);
    const float phase = 9 * grain + 0.13f * drag + 0.043f * edge + 0.19f;
    const float split = StrokeBand(phase, 0.098f + 0.11f * wash);
    const float bevel = StrokeBand(phase - 0.196f, 0.22f + 0.19f * curl);
    const float shoulder = StrokeBand(phase - 0.39f, 0.43f);
    const float cut = BarkStrokes(grain + 0.009f * edge, v * 0.69f, detail, seed);
    const float chip = Gouge(Fract(grain + v * 0.24f), v, 21, 9.4f, seed + 22);
    const float blade = Gouge(Fract(grain - v * 0.21f), v, 14, 8.6f, seed + 34);
    const float glint = SmoothStep(0.03f, 0.35f, drag + 0.38f * edge) * bevel;
    const float fissure = split * SmoothStep(-0.49f, 0.16f, curl + 0.46f * edge);
    // Chipped facets cross the longer strokes at an angle. A hard side
    // catches warm light while a softer side recedes into the grain.
    const float broken = Splinter(grain + 0.083f * v, v, seed + 7);
    const float face = SmoothStep(-0.15f, 0.08f, wash + 0.36f * drag);
    const float value = 0.714f + 0.074f * shoulder + 0.056f * bevel + 0.15f * wash + 0.133f * face
                      + 0.16f * drag + 0.072f * edge + 0.10f * glint - 0.214f * fissure + 0.31f * cut
                      + 0.18f * chip + 0.21f * blade + 0.29f * broken
                      + 0.26f * BarkPlate(grain, v, 19, 3.4f, seed + 41);
    const float height = 0.49f + 0.09f * shoulder + 0.038f * bevel - 0.092f * fissure + 0.024f * cut;
    return {value, height, 0.87f - 0.09f * bevel, 0.27f * bevel + 0.31f * wash - 0.26f * (1 - shoulder)};
}

// A shallow flake with a fractured leading edge. The shear changes at each
// break, so the lit plane ends obliquely rather than forming a raised tube.
float BarkFlake(float across, float along, float columns, float rows, uint32_t seed)
{
    const float x = Fract(across) * columns;
    const int column = int(x);
    const float y = along * rows + ValueLatticeHash(column, 0, seed);
    const int row = int(y);
    const float tilt = ValueLatticeHash(column, row, seed + 1) - 0.5f;
    const float pressure = ValueLatticeHash(column, row, seed + 2);
    const float v = Fract(y) - 0.5f;
    const float u = Fract(x) - 0.5f + tilt * v;
    const float tip = std::abs(v + 0.38f * u) + 0.18f * std::abs(u);
    const float side = std::abs(u) + 0.39f * std::abs(v - 0.09f);
    const float edge = std::max(tip - 0.33f, side - 0.31f);
    const float face = SmoothStep(0.055f, -0.013f, edge);
    const float split = SmoothStep(0.081f, 0.009f, std::abs(edge - 0.03f));
    const float light = SmoothStep(0.14f, -0.17f, u + 0.36f * v);
    const float fade = SmoothStep(0.5f, 0.4f, std::max(std::abs(v), std::abs(Fract(x) - 0.5f)));
    return fade * (face * (0.63f * pressure + 0.46f * light - 0.44f) - split * (0.47f - 0.32f * light));
}

Stroke CherryBark(float u, float v, float detail, uint32_t seed)
{
    const float wash = Grain(u, 7 * v, 11, seed);
    const float brush = Grain(u, 34 * v, 51 * detail, seed + 1);
    const float flow = Fract(u + 0.028f * wash + 0.007f * brush);
    const float plane = Grain(flow, 8 * v, 19, seed + 2);
    const float chip = BarkFlake(flow + 0.16f * v, v, 17, 11, seed + 3);
    const float scale = BarkFlake(flow - 0.27f * v, v, 29, 19, seed + 6);
    const float crack = StrokeBand(flow * 13 + 0.31f * plane + 0.14f * brush, 0.13f)
                      * SmoothStep(-0.31f, 0.13f, wash - plane);
    const float fine = BarkStrokes(flow - 0.11f * v, 2.71f * v, detail, seed + 10);
    // Stagger the short lenticels across the older wood. Their pale upper
    // edges interrupt the grain without displacing the neighboring fibers.
    const float y = v * 31;
    const int row = int(y);
    const float x = Fract(u + ValueLatticeHash(row, 0, seed + 13)) * 11;
    const float size = ValueLatticeHash(int(x), row, seed + 14);
    const float dx = Fract(x) - 0.5f;
    const float dy = Fract(y) - 0.5f - dx * 0.26f + 0.09f * brush;
    const float scar = SmoothStep(0.72f, 0.9f, size) *
                       SmoothStep(0.21f, 0.058f, std::abs(dy) + 1.94f * dx * dx);
    const float facet = 0.48f * chip + 0.32f * scale + 0.31f * fine - 0.24f * crack;
    const float value = 0.82f + 0.19f * plane + 0.16f * brush + 0.13f * wash + facet + 0.37f * scar;
    return {value, 0.51f + 0.098f * facet + 0.068f * plane + 0.047f * scar,
            0.86f - 0.12f * scar, 0.46f * plane + 0.38f * chip - 0.26f * crack + 0.72f * scar};
}

// Fractures wander along the fibers. Thin shadow cuts sit alongside
// wider faces with staggered ends, all periodic across the wrap.
Stroke RedwoodBark(float u, float v, float detail, uint32_t seed)
{
    const float bend = Grain(u, 3 * v, 9, seed);
    const float ripple = Grain(u, 17 * v, 43, seed + 3);
    const float grain = Fract(u + 0.021f * bend + 0.004f * ripple);
    const float panel = Grain(grain, 3.8f * v, 33, seed + 11);
    const float brush = Grain(grain, 9 * v, 85 * detail, seed + 12);
    const float notch = Splinter(grain, v, seed);
    const float pressure = 0.55f + 0.45f * SmoothStep(-0.49f, 0.29f, panel + 0.43f * ripple);
    const float line = 23 * grain + 0.13f * panel + 0.071f * brush;
    const float split = StrokeBand(line, 0.129f) * pressure;
    const float lip = StrokeBand(line - 0.185f, 0.19f) * pressure;
    const float cuts = BarkStrokes(grain, v, detail, seed + 7);
    // The flared base covers a wider surface per texel. Break the broad
    // planes into shorter, staggered scales near the ground.
    const float foot = 1 - SmoothStep(0.12f, 0.48f, v);
    const float scales = BarkPlate(grain, v, 53, 14, seed + 15);
    const float value = 0.846f + 0.24f * panel + 0.16f * brush - 0.29f * split + 0.17f * lip
                      + 0.27f * notch + 0.29f * cuts + 0.043f * ripple + 0.36f * scales * foot
                      + 0.46f * BarkPlate(grain, v, 29, 5.3f, seed + 12);
    return {value, 0.54f + 0.11f * panel - 0.153f * split + 0.081f * lip + 0.037f * cuts,
            0.84f - 0.14f * lip, 0.46f * lip - 0.38f * split + 0.33f * panel};
}

Stroke Blossom(float u, float v, uint32_t seed)
{
    const float fan = (u - 0.5f) / (0.35f + v);
    const float pigment = Grain(u, 8 * v, 39, seed);
    const float vein = StrokeBand(fan * 6.5f + 0.024f * pigment, 0.116f) * (1 - v);
    const float wash = 0.92f + 0.091f * v + 0.046f * pigment - 0.088f * vein;
    return {wash, 0.52f + 0.034f * vein, 0.81f, 0.29f * vein};
}

Stroke OakLeaf(float u, float v, float detail, uint32_t seed)
{
    const float x = std::abs(u - 0.5f);
    const float rib = SmoothStep(0.014f, 0.002f, x) * (1 - v * v);
    const float flow = v - x * (0.32f + 0.57f * v) - x * x * 0.074f;
    const float vein = std::min({std::abs(flow - 0.023f), std::abs(flow - 0.164f),
                                 std::abs(flow - 0.451f), std::abs(flow - 0.771f)});
    const float branches = SmoothStep(0.0092f, 0.001f, vein) * SmoothStep(0.47f, 0.14f, x);
    const float dapples = Grain(u, flow * 6, 6, seed);
    const float brush = Grain(u, flow * 19, 9 * detail, seed + 1);
    const float facet = Gouge(Fract(v - x * 0.46f), x * 2, 12, 3, seed + 2);
    const float wash = 0.809f + 0.111f * v + 0.14f * x + 0.124f * dapples + 0.067f * brush + 0.061f * facet;
    const float light = (0.76f * rib + 0.49f * branches) * (0.84f + 0.24f * dapples);
    const float flush = SmoothStep(0.04f, 0.81f, v + 0.76f * x + 0.36f * dapples + 0.18f * facet);
    return {wash + 0.26f * light, 0.49f + 0.042f * rib + 0.018f * branches,
            0.72f, 0.47f * light, flush, light};
}

Stroke Bark(float u, float v, float wash, float detail, uint32_t seed, int specimen)
{
    const Vector2 first{u - 0.25f, v - 0.26f - 0.43f * ValueLatticeHash(2, 1, seed)};
    const Vector2 second{u - 0.72f, v - 0.32f - 0.43f * ValueLatticeHash(7, 4, seed)};
    const Vector2 third{u - 0.49f, v - 0.13f - 0.14f * ValueLatticeHash(3, 5, seed)};
    const float curl = Knot(first, 0.22f, 7.9f) + Knot(second, 0.18f, -5.7f) + Knot(third, 0.084f, 4.9f);
    const bool smooth = specimen == 20 || specimen == 21 || specimen == 28 || specimen == 81;
    const bool wetland = specimen == 27 || specimen == 90 || specimen == 91;
    const float bend = 0.061f * Grain(u, v * 2.4f, 4, seed) + 0.024f * wash;
    const float flow = Fract(u + bend + (smooth ? 0.045f : 0.13f) * curl);
    const float drag = Brush(flow, v, detail, seed + 10);
    const float ribbon = Grain(flow, v * 1.8f, 10, seed + 5);

    // Offset each fissure independently. Varying pressure lets it taper to nothing, leaving
    // stretches of uninterrupted wood. The raised edge catches light on just one side.
    const float lane = 12 * flow;
    const float center = 0.30f + 0.4f * ValueLatticeHash(static_cast<int>(lane), 3, seed);
    const float distance = Fract(lane) - center + 0.18f * drag;
    const float pressure = SmoothStep(-0.48f, 0.19f, wash - 0.59f * ribbon + 0.27f * drag);
    const float width = 0.059f + 0.102f * pressure;
    const float cleft = SmoothStep(width, 0.0f, std::abs(distance)) * pressure;
    const float lip = SmoothStep(0.096f, 0.009f, std::abs(distance - width)) * (0.32f + pressure);
    const float recess = SmoothStep(0.25f, 0.04f, std::abs(distance + 0.065f)) * pressure;

    // Break the raised strips into overlapping slivers. The thin cuts start
    // close to a main fissure, sweep away and disappear under the next strip.
    const float fibers = Grain(flow, v * 15, 97 * detail, seed + 17);
    const float split = flow * 29 + 0.46f * drag + 0.29f * ribbon + 0.08f * fibers;
    const float splitLength = SmoothStep(-0.21f, 0.23f, drag - wash + 0.16f * fibers);
    const float cut = StrokeBand(split, 0.106f) * splitLength;
    const float gold = StrokeBand(split - 0.16f, 0.13f) * (1 - 0.67f * splitLength);
    const float chip = SmoothStep(0.057f, 0.29f, drag + 0.36f * ribbon + 0.16f * fibers);
    const float sweep = 5 * flow + 0.23f * wash + 0.11f * drag;
    const float crest = StrokeBand(sweep, 0.18f) - 0.88f * StrokeBand(sweep + 0.22f, 0.17f);
    const float eye = SmoothStep(0.055f, 0.003f, std::min(first.Length(), second.Length()));
    const float relief = 0.24f * ribbon + 0.19f * drag + 0.19f * lip - 0.29f * cleft - 0.107f * recess;
    const float streaks = 0.15f * gold - 0.211f * cut + 0.149f * fibers + 0.14f * crest;
    const float plate = BarkPlate(flow, v, wetland ? 27 : 18, smooth ? 2.7f : 4.7f, seed + 41);
    const float tone = smooth ? 0.61f : 1.0f;
    const float broken = tone * (0.67f * relief + 0.54f * streaks + 0.47f * plate - 0.18f * eye);
    return {0.811f + broken + 0.107f * chip + 0.124f * wash,
            0.54f + tone * (0.66f * relief + 0.25f * streaks + 0.082f * plate - 0.17f * eye),
            0.86f - 0.14f * chip, 0.48f * drag + 0.33f * chip + 0.82f * plate - cleft + 0.36f * crest};
}

Stroke IvyLeaf(float u, float v, float wash, float grain)
{
    // Match the palmate blade chart. The outer ribs curve up into the two
    // shoulders, the next pair sweeps out to the short side points.
    const float x = std::abs(u - 0.5f);
    const float y = v - 0.25f;
    const float reach = Clamp01(x / 0.42f);
    const float side = y - reach * (0.32f - 0.338f * (1 - reach));
    const float shoulder = y + x * (0.56f + 0.26f * (1 - reach));
    const float rib = SmoothStep(0.018f - 0.016f * Clamp01(y), 0, x) * SmoothStep(-0.02f, 0, y);
    const float lobe = SmoothStep(0.02f - 0.015f * reach, 0, std::abs(side));
    const float basal = SmoothStep(0.016f, 0, std::abs(shoulder)) * SmoothStep(0.7f, 0.13f, reach);
    const float fork = SmoothStep(0.015f, 0, std::abs(y - (u > 0.5f ? 0.20f : 0.24f) - x * (0.48f + x))) *
                       SmoothStep(0.23f, 0.04f, x);
    const float veins = std::max({rib, lobe, 0.59f * basal, (u > 0.5f ? 0.36f : 0.19f) * fork}) *
                        (0.89f + 0.17f * wash - 0.18f * reach);
    const float sun = SmoothStep(0.08f, -0.02f, u - 0.5f) * SmoothStep(-0.06f, 0.11f, side);
    const float fold = SmoothStep(0.24f, 0, std::abs(side)) * (1 - reach);
    const float paint = 0.813f + 0.071f * wash + 0.037f * grain + 0.086f * fold + 0.109f * sun;
    return {paint + 0.154f * veins, 0.50f + 0.079f * veins + 0.093f * fold, 0.68f,
            0.16f * sun - 0.17f * reach, Clamp01(veins + 0.51f * sun + 0.19f * fold)};
}

Stroke SplitLeaf(float u, float v, float wash, float grain)
{
    // Bend each lateral vein into the tissue between the split margins.
    const float x = std::abs(u - 0.5f) / 0.46f;
    const float y = (v - 0.24f) / 0.71f - 0.225f * x * x;
    const float shoulder = 0.266f * std::sin(3.92f * x);
    float t = y;
    for (int i = 0; i < 3; ++i)
        t = Clamp01(t + (y + shoulder * (1 - t) * (1 - t) - t) / (1 + 2 * shoulder * (1 - t)));
    const float rib = SmoothStep(0.026f - 0.017f * t, 0, x);
    const float band = 5 * t + 0.55f;
    const float vein = StrokeBand(band, 0.11f) * SmoothStep(0.86f, 0.09f, x);
    const float ridge = 0.063f * std::cos(kTurn * (band + 0.095f));
    const float paint = 0.88f + ridge + 0.091f * wash + 0.037f * grain;
    return {paint + 0.17f * rib + 0.13f * vein, 0.54f + ridge + 0.08f * rib, 0.69f,
            0.23f * vein - 0.24f * x};
}

Stroke Blade(Paint paint, float u, float v, float wash, float grain, float detail, uint32_t seed, int specimen)
{
    if ((specimen == 8 || specimen == 44 || specimen == 34 || specimen == 98) && paint == Paint::Leaf)
        return IvyLeaf(u, v, wash, grain);
    if (specimen == 17 && paint == Paint::Leaf)
        return SplitLeaf(u, v, wash, grain);
    if (specimen == 12 && paint == Paint::Grass)
        return BananaGrain(u, v, detail, seed);
    if ((specimen == 14 || specimen == 24) && paint != Paint::Pine)
        return RibbonLeaf(u, v, detail, seed);
    const float side = u - 0.5f + 0.046f * wash * v * (1 - v);
    const float distance = std::abs(side);
    const float ribWidth = 0.038f - 0.028f * v;
    const float rib = SmoothStep(ribWidth, 0.002f, distance);
    const float shadow = SmoothStep(0.021f, 0.f, std::abs(side + ribWidth)) * (1 - 0.82f * v);
    const float rim = SmoothStep(0.459f + 0.03f * wash, 0.499f, distance);
    const float tint = 0.145f * wash + 0.058f * grain + 0.19f * SmoothStep(0.02f, 0.85f, v);
    const float fan = side * (paint == Paint::Petal ? 1.27f - v * 0.72f : 1.0f);
    const float drag = Brush(fan + wash * 0.056f, v, detail, seed + 7);
    if (paint == Paint::Grass || paint == Paint::Petal)
    {
        const float fold = SmoothStep(0.37f, 0.04f, std::abs(fan + 0.08f + 0.1f * wash));
        const float satin = SmoothStep(0.12f, 0.34f, drag + 0.19f * fold);
        return {0.728f + tint + 0.19f * drag + 0.09f * fold + 0.07f * rib + 0.092f * rim + 0.08f * satin,
                0.44f + 0.11f * rib + 0.08f * fold + 0.17f * drag, 0.68f - 0.14f * satin, fold - 0.4f};
    }

    const float fold = SmoothStep(-0.14f, 0.067f, side + wash * 0.053f);
    if (paint == Paint::Pine)
    {
        const float glint = SmoothStep(0.023f, 0.22f, drag + 0.26f * wash) * v;
        const float needles = StrokeBand(7 * fan + 0.18f * wash + 0.45f * v * side, 0.13f);
        const float sunlight = needles * SmoothStep(-0.25f, 0.35f, v - 0.46f + drag);
        return {0.665f + tint + 0.085f * fold + 0.215f * drag + 0.2f * rib + 0.14f * glint + 0.16f * sunlight,
                0.44f + 0.17f * drag + 0.15f * rib + 0.1f * needles, 0.76f, glint + 0.6f * rib + sunlight};
    }

    // Fan the main veins from a common petiole on a heart-shaped leaf.
    // Fine leaflets keep a single pale spine and shallow side folds.
    const bool fanLeaf = specimen == 16 || specimen == 30 || specimen == 92 || specimen == 97;
    const bool leaflet = specimen == 7 || specimen == 10 || specimen == 17 || specimen == 31 ||
                         specimen == 46 || specimen == 60 || specimen == 70 || specimen == 82;
    const float slope = fanLeaf ? 0.42f : leaflet ? 1.19f : 0.74f;
    const float vein = fanLeaf ? (v - 0.32f - distance * (slope + distance * 0.43f)) / (1 + distance * 0.84f)
                                : (v - distance * (slope - 0.59f * distance)) / (1 + distance * 0.37f);
    const float count = fanLeaf ? 6.7f : leaflet ? 3.7f : 4.6f;
    const float lines = count * vein + 0.036f * wash + (side < 0 ? 0.13f : 0.0f);
    const float reach = SmoothStep(0.49f, 0.085f, distance);
    const float veins = StrokeBand(lines, 0.061f - 0.08f * distance) * reach;
    const float crease = StrokeBand(lines + 0.096f, 0.12f) * reach;
    const float cross = StrokeBand(lines * 3.0f - 4.7f * distance + 0.15f * grain, 0.064f);
    const float branch = cross * SmoothStep(0.05f, 0.23f, distance) * SmoothStep(0.44f, 0.09f, Fract(lines));
    const float stroke = Gouge(Fract(vein + 0.009f * wash), distance, 16, 5, seed + 8);
    const float dapple = SmoothStep(0.014f, 0.25f, wash + 0.16f * grain + stroke * 0.4f);
    const float light = rib + (leaflet ? 0.23f : fanLeaf ? 1.21f : 0.63f) * veins + 0.16f * branch;
    const float sheen = Grain(Fract(vein + 0.004f * grain), distance * 10, 39 * detail, seed + 32);
    const float washValue = 0.69f + 0.055f * fold + 0.141f * v + 0.078f * wash + 0.103f * dapple + 0.107f * sheen;
    return {washValue + 0.29f * light - 0.062f * crease + 0.12f * rim + (fanLeaf ? 0.042f : 0.093f) * stroke + 0.064f * drag,
            0.47f + 0.078f * rib + (leaflet ? 0.017f : 0.049f) * veins - 0.024f * crease + 0.045f * tint,
            0.72f - 0.09f * dapple, 0.82f * light + 0.39f * rim + wash - 0.36f * shadow, dapple, light};
}

struct Fleck
{
    float Distance = 1;
    float Light = 0;
    float Fold = 0;
};

// Paint in the cap's projected disk, including neighboring cells so a
// scalloped flake can cross a cell boundary without a straight clipped edge.
Fleck CapFleck(float u, float v, float detail, uint32_t seed, bool scarlet)
{
    const float angle = kTurn * u;
    const Vector2 disk = Vector2{std::cos(angle), std::sin(angle)} * (3.77f * std::sin(v * 1.24f));
    const int column = static_cast<int>(std::floor(disk.x));
    const int row = static_cast<int>(std::floor(disk.y));
    Fleck flake;
    Vector2 offset{};
    float radius = 0;
    for (int y = row - 1; y <= row + 1; ++y)
        for (int x = column - 1; x <= column + 1; ++x)
        {
            Vector2 delta{disk.x - x - 0.22f - 0.56f * ValueLatticeHash(x, y, seed),
                          disk.y - y - 0.22f - 0.56f * ValueLatticeHash(x, y, seed + 1)};
            if (scarlet)
            {
                // Flecks of the broken veil split along the umbrella's circumference.
                const float along = delta.x * std::cos(angle) + delta.y * std::sin(angle);
                const float across = delta.y * std::cos(angle) - delta.x * std::sin(angle);
                const float stretch = SmoothStep(0.06f, 0.36f, v);
                delta = {delta.x + stretch * (0.26f * along * std::cos(angle) + 0.21f * across * std::sin(angle)),
                         delta.y + stretch * (0.26f * along * std::sin(angle) - 0.21f * across * std::cos(angle))};
            }
            const float size = ValueLatticeHash(x, y, seed + 2);
            const float reach = scarlet ? 0.094f + 0.344f * size * size : 0.061f + 0.32f * size * size;
            const float gap = delta.Length() - reach;
            if (gap < flake.Distance)
            {
                flake.Distance = gap;
                radius = reach;
                offset = delta;
            }
        }
    if (flake.Distance > 0.25f)
        return flake;
    const float theta = std::atan2(offset.y, offset.x);
    const float lobes = std::cos(6 * theta + 17 * radius) + 0.82f * std::sin(11 * theta);
    const float chip = ValueNoise2D(disk.x * 17 * detail, disk.y * 17 * detail, seed + 6) - 0.5f;
    flake.Distance += radius * (0.091f * lobes + 0.21f * chip);
    flake.Light = std::clamp((-0.57f * offset.x + 0.82f * offset.y) / radius, -1.0f, 1.0f);
    const float vane = StrokeBand(theta * 1.909859f + 0.18f * chip, 0.24f);
    flake.Fold = lobes * 0.032f + chip * 0.123f + (vane - 0.33f) * 0.115f;
    return flake;
}

Stroke Mushroom(Paint paint, float u, float v, float wash, float grain, float detail, uint32_t seed, bool caverns)
{
    const float flow = u + 0.028f * wash + 0.062f * v * (1 - v);
    const float drag = Brush(flow, v, detail, seed + 9);
    const float rings = v + 0.061f * wash + 0.023f * drag;
    const float rim = SmoothStep(0.91f, 0.98f, rings);
    if (paint == Paint::Gills)
    {
        if (!caverns)
        {
            // Broad primary lamellae turn into the stem. Shorter folds reach
            // inward from the rim, with a thin strip of transmitted warm light.
            const float bend = 0.18f * wash + 0.21f * drag;
            const float fan = 17 * u + bend + 0.38f * v * (1 - v);
            const float spread = SmoothStep(0.27f, 0.63f, v + 0.22f * wash);
            const float primary = StrokeBand(fan, 0.194f);
            const float split = StrokeBand(fan - 0.48f - 0.16f * wash, 0.137f) * spread;
            const float lip = StrokeBand(fan + 0.177f, 0.139f) + 0.51f * spread * StrokeBand(fan - 0.39f, 0.12f);
            const float relief = (0.177f * primary + 0.119f * split - 0.107f * lip) *
                                 (0.39f + 0.61f * spread) * (1 - 0.78f * rim);
            return {0.931f + 0.058f * rim - relief + 0.115f * drag + 0.071f * wash,
                    0.64f - relief + 0.061f * drag, 0.767f, 0.29f + 0.19f * lip - 0.84f * relief};
        }
        const float swell = Grain(Fract(flow), 2 * v, 7, seed + 2);
        const float flutes = 13 * flow + 0.16f * drag + 0.58f * swell;
        const float spread = SmoothStep(0.13f, 0.58f, v + 0.48f * swell);
        const float fold = StrokeBand(flutes, 0.24f + 0.22f * wash);
        const float slit = StrokeBand(flutes + 0.026f, 0.087f) * (0.81f - 0.34f * wash);
        // Short secondary gills grow out of the creases and fan apart at the rim.
        const float branch = flutes - spread * (0.48f + 0.26f * swell);
        const float fork = StrokeBand(branch, 0.126f) * spread;
        const float lip = StrokeBand(flutes - 0.14f, 0.11f) + StrokeBand(branch - 0.13f, 0.09f) * spread;
        const float ridge = (0.16f * fold + 0.17f * slit + 0.21f * fork - 0.11f * lip) *
                            (0.24f + 0.76f * spread) * (1 - rim);
        // Radial charts meet on the common foot. Fade the stripes and their
        // normal relief together before the texture coordinates converge.
        const float relief = SmoothStep(0.135f, 0.30f, v);
        return {0.821f + 0.122f * v + relief * (-ridge + 0.105f * rim + 0.16f * drag + 0.092f * wash),
                0.61f + relief * (0.14f * drag - ridge), 0.79f, relief * (0.74f + 0.25f * lip - 1.35f * ridge)};
    }
    if (paint == Paint::Rings)
    {
        const float band = StrokeBand(rings * (3.3f + 1.6f * rings), 0.32f);
        const float lip = StrokeBand(rings * 8 + 0.07f * grain, 0.17f);
        const float ridge = 0.079f * lip - 0.21f * band + 0.12f * drag;
        return {0.83f + v * 0.12f + ridge * 1.26f + 0.14f * wash + 0.13f * rim,
                0.54f + ridge, 0.82f, 0.72f * lip + rim - 0.8f * band};
    }
    const bool scarlet = paint == Paint::Spots && !caverns;
    const auto fleck = paint == Paint::Spots ? CapFleck(u, v, detail, seed, scarlet) : Fleck{};
    const float spot = SmoothStep(0.018f, -0.017f, fleck.Distance);
    const float halo = SmoothStep(0.17f, -0.01f, fleck.Distance);
    const float bevel = SmoothStep(0.074f, 0.004f, std::abs(fleck.Distance + 0.025f));
    const float cast = SmoothStep(0.085f, 0.009f, fleck.Distance) * (0.5f - 0.5f * fleck.Light);
    const float thread = Grain(Fract(flow + 0.012f * drag), 24 * v, 99 * detail, seed + 12);
    const float stroke = 0.21f * wash + 0.19f * drag + 0.102f * grain + 0.104f * thread;
    const float brush = SmoothStep(0.0f, 0.5f, v) * stroke;
    if (scarlet)
    {
        const float edge = SmoothStep(0.83f, 0.979f, v + 0.057f * wash);
        const float veil = spot * (1 - edge);
        const float skin = 0.939f - 0.089f * v + 0.088f * edge + 0.74f * brush;
        const float cream = 0.975f + 0.72f * fleck.Fold + 0.059f * fleck.Light + 0.096f * bevel * fleck.Light;
        return {Lerp(skin - 0.036f * halo - 0.167f * cast, cream, veil),
                0.51f + 0.54f * brush + (0.207f + 0.58f * fleck.Fold) * veil - 0.047f * cast,
                0.49f + 0.27f * veil, Lerp(0.41f * drag + 0.28f * edge, 0.158f, veil), veil, halo};
    }
    const float skin = 0.965f - 0.17f * v + 0.18f * rim + brush;
    const float cream = 0.945f + fleck.Fold + 0.082f * fleck.Light + 0.139f * bevel * fleck.Light;
    const float tone = Lerp(skin - 0.068f * halo - 0.28f * cast, cream, spot);
    return {tone, 0.51f + brush + (0.24f + fleck.Fold) * spot - 0.09f * cast + 0.07f * bevel, 0.57f + 0.19f * spot,
            Lerp(1.6f * drag + 0.65f * rim, 0.23f - 0.2f * fleck.Light, spot), spot, halo};
}

// A broken fissure with a lit upper lip. The flanks change direction at
// different depths, and the opening narrows to a hairline at either end.
float StoneFissure(float u, float v, uint32_t seed)
{
    const float x = u * 6.1f;
    const float y = v * 5.2f;
    const int column = int(std::floor(x)), row = int(std::floor(y));
    float result = 0;
    for (int j = row - 1; j <= row + 1; ++j)
        for (int i = column - 1; i <= column + 1; ++i)
        {
            const float size = ValueLatticeHash(i, j, seed);
            const float t = (y - j - ValueLatticeHash(i, j, seed + 1)) / (0.32f + 0.63f * size);
            if (std::abs(t) >= 0.5f)
                continue;
            const float slope = 0.093f + ValueLatticeHash(i, j, seed + 2) * 0.94f;
            const float bend = 0.17f - 0.51f * ValueLatticeHash(i, j, seed + 3);
            const float center = i + ValueLatticeHash(i, j, seed + 4) - slope * t +
                                 bend * (std::abs(t + 0.19f) - 1.57f * std::abs(t - 0.039f) + std::abs(t - 0.16f));
            const float width = 0.007f + (0.009f + size * 0.031f) * (1 - 2 * std::abs(t));
            const float d = x - center;
            const float shadow = SmoothStep(width * 1.39f, width * 0.23f, std::abs(d));
            const float glint = SmoothStep(width * 1.94f, 0.0f, std::abs(d - 1.52f * width));
            const float tip = SmoothStep(0.5f, 0.19f, std::abs(t));
            result += (glint * 0.86f - shadow) * tip * (0.23f + 0.77f * size);
        }
    return result;
}

// Both half-turns of the outcrop end just inside their atlas strips.
// Ease the local chips into a shared wash before the side ridges.
float StoneInterior(float u)
{
    return SmoothStep(0.035f, 0.092f, std::min(u, 1 - u));
}

// Fractures break the outcrop into short, overlapping facets. Offset
// the two layers of cuts so their ends and highlights never line up.
Stroke WoodlandStone(float u, float v, float detail, uint32_t seed)
{
    const float along = 1 + 0.59f * u - 0.81f * v;
    const float across = 0.59f * v + 0.81f * u;
    const float tooth = ValueNoise2D(along * 57, across * 103, seed + 3) - 0.5f;
    const float wash = ValueNoise2D(along * 5, across * 11, seed + 2) - 0.5f;
    const float x = 9.3f * along + 0.081f * wash;
    const float y = 12.7f * across + 0.036f * tooth;
    const int column = int(std::floor(x + 0.5f));
    const int row = int(std::floor(y + 0.5f));
    float closest = 8, second = 8, plane = 0, nextPlane = 0, slope = 0;
    for (int j = row - 1; j <= row + 1; ++j)
        for (int i = column - 1; i <= column + 1; ++i)
        {
            const float dx = x - i + (ValueLatticeHash(i, j, seed) - 0.5f) * 0.86f;
            const float dy = y - j + (ValueLatticeHash(i, j, seed + 1) - 0.5f) * 0.83f;
            const float d = dx * dx + dy * dy;
            if (d >= second)
                continue;
            const float tilt = dy * 0.78f - dx * 0.36f;
            const float value = ValueLatticeHash(i, j, seed + 4) - 0.5f + 0.42f * tilt;
            if (d < closest)
            {
                nextPlane = plane;
                second = closest;
                closest = d;
                slope = tilt;
                plane = value;
            }
            else
            {
                nextPlane = value;
                second = d;
            }
        }
    plane = Lerp(plane, nextPlane, 0.5f * SmoothStep(0.072f, 0.0f, second - closest));
    const float lip = SmoothStep(0.13f, 0.046f, second - closest) * SmoothStep(0.0f, 0.031f, second - closest) * slope;
    const float sliver = Gouge(across + along * 0.31f, along, 32, 13, seed + 6);
    const float strike = Gouge(across - along * 0.34f, along, 93 * detail, 34 * detail, seed + 11);
    const float chip = BarkPlate(across - 0.21f * along, along, 48 * detail, 21, seed + 17);
    const float flake = ValueNoise2D(along * 73 * detail, across * 146 * detail, seed + 8) - 0.5f;
    const float cut = StoneFissure(u, v, seed + 31);
    const float ochre = SmoothStep(0.21f, 0.71f, wash + 0.21f * plane + 0.34f * flake);
    const float brush = 0.087f * tooth + 0.096f * flake;
    const float edge = 0.24f * lip + 0.072f * sliver + 0.082f * strike + 0.078f * chip + 0.72f * cut;
    const float interior = StoneInterior(u);
    const float ridge = (u < 0.5f) == (v < 0.5f) ? 2.0f : 5.0f;
    const float sharedWash = ValueNoise2D(Fract(2 * v) * 9, ridge, seed + 21) - 0.5f;
    const float tone = Lerp(0.945f + 0.16f * sharedWash, 0.945f + 0.29f * plane + 0.11f * wash + brush + edge, interior);
    return {tone, 0.50f + interior * (0.016f * plane + 0.049f * edge),
            0.88f - interior * 0.09f * plane, interior * (0.32f * ochre + 0.092f * plane) - 0.061f, interior * ochre};
}

Stroke PaintSurface(Paint paint, float u, float v, float detail, uint32_t seed, bool caverns, int specimen)
{
    const float wash = Grain(u, v * 5, 6, seed + 3);
    const float grain = Grain(u, v * 13 * detail, 27 * detail, seed + 4);
    switch (paint)
    {
    case Paint::Bark:
        return Bark(u, v, wash, detail, seed, specimen);
    case Paint::Leaf:
    case Paint::Petal:
    case Paint::Pine:
    case Paint::Grass:
        return Blade(paint, u, v, wash, grain, detail, seed, specimen);
    case Paint::Spots:
    case Paint::Cap:
    case Paint::Gills:
    case Paint::Rings:
        return Mushroom(paint, u, v, wash, grain, detail, seed, caverns);
    case Paint::Moss:
        return MossPile(u, v, wash, grain, detail, seed, specimen);
    case Paint::Stone:
    {
        if (specimen == 6 || specimen == 99)
            return WoodlandStone(u, v, detail, seed);
        const float plane = u - 0.53f * v + 0.13f * wash + 0.026f * grain;
        const float strata = Grain(Fract(plane), v * 2.4f, 12, seed);
        const float chips = Grain(Fract(plane), v * 9, 41 * detail, seed + 2);
        const float edge = strata + 0.24f * chips + 0.16f * wash;
        const float facet = SmoothStep(-0.098f, 0.054f, edge);
        const float crack = SmoothStep(0.039f, 0.004f, std::abs(edge)) * SmoothStep(-0.18f, 0.22f, wash);
        const float glint = SmoothStep(0.12f, 0.32f, chips + grain * 0.46f) * facet;
        const float relief = 0.103f * facet + 0.11f * chips + 0.18f * wash - 0.19f * crack;
        return {0.804f + relief + 0.14f * glint, 0.446f + relief, 0.84f - 0.19f * glint,
                0.78f * glint + wash - 0.25f};
    }
    case Paint::Birch:
    {
        const float sheet = v + 0.053f * wash + 0.012f * grain;
        const float seam = Grain(u, sheet * 17, 7, seed);
        const float scar = SmoothStep(0.18f, 0.32f, seam + 0.31f * grain);
        const float peel = SmoothStep(0.11f, 0.34f, Grain(u, sheet * 44 * detail, 5, seed + 6));
        const float curl = sheet * 26 + 0.33f * grain + 0.43f * seam;
        const float lift = SmoothStep(-0.2f, 0.26f, wash + 0.5f * peel);
        const float split = StrokeBand(curl, 0.099f) * lift;
        const float lip = StrokeBand(curl + 0.148f, 0.17f) * lift;
        return {0.93f - 0.5f * scar - 0.14f * peel + 0.18f * seam + 0.09f * grain + 0.12f * lip - 0.23f * split,
                0.52f - 0.21f * scar - 0.09f * peel + 0.13f * seam + 0.15f * lip - 0.09f * split,
                0.79f, 0.54f * peel - 0.82f * scar + 0.45f * lip};
    }
    case Paint::Cactus:
    {
        const float axis = u * 8 + wash * 0.14f;
        const float rib = StrokeBand(axis, 0.49f);
        const float bud = StrokeBand(axis, 0.13f) * StrokeBand(v * 8 + wash * 0.5f, 0.19f);
        const float fiber = Grain(Fract(u + 0.024f * wash), v * 5, 43 * detail, seed + 2);
        return {0.727f + 0.22f * rib + 0.16f * fiber + 0.09f * wash + 0.19f * bud,
                0.3f + 0.38f * rib + 0.16f * bud + 0.08f * fiber, 0.70f, rib - 0.49f + 0.84f * bud};
    }
    case Paint::Fruit:
    {
        const Vector2 offset{(u - 0.19f) * 1.7f, v - 0.72f};
        const float sheen = SmoothStep(0.17f, 0.039f, offset.Length() + 0.057f * grain);
        return {0.756f + 0.19f * v + 0.16f * wash + 0.29f * sheen + 0.12f * grain,
                0.5f + 0.08f * wash + 0.09f * grain, 0.42f - 0.16f * sheen, v - 0.49f};
    }
    case Paint::Stem:
    {
        if (specimen == 8)
        {
            const float ridge = std::cos(kTurn * (24 * u + 0.084f * wash));
            const float stroke = Brush(u * 7 + 0.023f * wash, v, detail, seed + 6);
            const float paint = 0.82f + 0.135f * ridge + 0.23f * stroke;
            return {paint, 0.50f + 0.063f * ridge, 0.73f, 0.33f * ridge};
        }
        const float drag = Brush(u + 0.067f * wash, 0.61f * v, detail, seed + 6);
        const float fiber = SmoothStep(0.06f, 0.29f, drag + 0.16f * grain);
        return {0.88f + 0.18f * wash + 0.23f * drag + 0.069f * fiber + 0.041f * grain,
                0.5f + 0.11f * wash + 0.19f * drag, 0.74f, 1.12f * drag + 0.34f * fiber};
    }
    case Paint::Snow:
    {
        const float drift = Grain(u, 3.2f * v + 0.36f * wash, 4, seed);
        const float powder = Grain(u, v * 81, 77 * detail, seed + 2);
        const float sparkle = SmoothStep(0.355f, 0.487f, powder + grain * 0.21f);
        const float crest = SmoothStep(-0.38f, 0.32f, drift + 0.47f * wash + 0.12f * grain);
        return {0.837f + 0.131f * crest + 0.042f * grain + 0.135f * sparkle,
                0.48f + 0.085f * drift + 0.022f * powder + 0.031f * sparkle, 0.96f - 0.19f * sparkle,
                -0.85f + 0.82f * crest + 0.37f * sparkle};
    }
    }
    return {1, 0.5f, 0.8f};
}

GeneratedTexture Atlas(const char* name, bool srgb, uint32_t extent)
{
    GeneratedTexture texture;
    texture.Name = name;
    texture.Srgb = srgb;
    texture.Width = texture.Height = extent;
    auto& mip = texture.Mips.emplace_back();
    mip.Width = mip.Height = extent;
    mip.Data.resize(extent * extent * 4);
    return texture;
}

uint8_t Byte(float value)
{
    return static_cast<uint8_t>(Clamp01(value) * 255.0f + 0.5f);
}

void WriteColor(GeneratedTexture& texture, size_t index, ColorSRGB color)
{
    uint8_t* pixel = texture.Mips.front().Data.data() + index;
    pixel[0] = Byte(color.r);
    pixel[1] = Byte(color.g);
    pixel[2] = Byte(color.b);
    pixel[3] = 255;
}

void PaintRelief(GeneratedTextureSet& maps, uint32_t size, bool illustration, float modelRelief)
{
    auto& albedo = maps.Albedo.Mips.front().Data;
    auto& source = illustration ? albedo : maps.Orm.Mips.front().Data;
    auto& destination = illustration ? albedo : maps.Normal.Mips.front().Data;
    const uint32_t extent = size * kTiles;
    const size_t stride = extent * 4;
    const float strength = static_cast<float>(size) / (128.0f * 255.0f);
    for (uint32_t y = 0; y < extent; ++y)
    {
        for (uint32_t x = 0; x < extent; ++x)
        {
            // Differentiate only within this material. Illustrations temporarily carry height
            // in the color map's unused alpha channel, models keep it in the packed map.
            const size_t index = (y * extent + x) * 4 + 3;
            const float dx = source[index - (x % size ? 4 : 0)] - source[index + ((x + 1) % size ? 4 : 0)];
            const float dy = source[index - (y % size ? stride : 0)] - source[index + ((y + 1) % size ? stride : 0)];
            const Vector3 normal = Vector3{dx * strength, dy * strength, 1}.Normalize();
            if (illustration || modelRelief > 0)
            {
                // Pick out ridges with a warm skim of light and leave the creases cool.
                const float skim = std::clamp(-0.67f * normal.x + 0.44f * normal.y, -0.29f, 0.33f);
                const auto tile = static_cast<Paint>(x / size + y / size * kTiles);
                const float tooth = tile == Paint::Moss ? 0.32f : tile == Paint::Leaf ? 0.53f : 1.0f;
                const float light = tooth * (illustration ? skim : modelRelief * skim);
                const float glint = std::max(0.0f, light);
                albedo[index - 3] = Byte(albedo[index - 3] / 255.0f * (1 + light) + 0.13f * glint);
                albedo[index - 2] = Byte(albedo[index - 2] / 255.0f * (1 + 0.86f * light) + 0.09f * glint);
                albedo[index - 1] = Byte(albedo[index - 1] / 255.0f * (1 + 0.51f * light));
            }
            if (!illustration)
            {
                destination[index - 3] = Byte(0.5f + 0.5f * normal.x);
                destination[index - 2] = Byte(0.5f + 0.5f * normal.y);
                destination[index - 1] = Byte(0.5f + 0.5f * normal.z);
                destination[index] = 255;
            }
        }
    }
}

} // namespace

float StoneStrokes(float u, float v, uint32_t seed)
{
    // Short, broken marks pick out the top of a chip. Their direction
    // turns away from the fracture at the bevel of the stone.
    const float along = 1 + 0.57f * u - 0.82f * v;
    const float across = 0.82f * u + 0.57f * v;
    const float edge = Gouge(across + 0.21f * along, along, 79, 19, seed);
    const float tooth = Gouge(across - 0.18f * along, along, 158, 53, seed + 3);
    const float dry = ValueNoise2D(along * 251, across * 619, seed + 7);
    const float mark = 0.43f * edge + 0.25f * tooth + (dry - 0.5f) * (0.25f + 0.57f * std::abs(edge));
    return StoneInterior(u) * mark;
}

float BarkStrokes(float across, float along, float detail, uint32_t seed)
{
    const float u = Fract(across);
    const float v = along + 1;
    const float broad = Gouge(u, v, 23, 5.7f, seed + 6);
    const float drag = Gouge(u, v, 39, 8.9f, seed + 9);
    const float broken = Gouge(u + 0.059f * v, v, std::round(56 * detail), 15, seed + 15);
    const float fiber = Gouge(u - 0.092f * v, v, std::round(78 * detail), 25, seed + 19);
    return 0.91f * broad + 0.71f * drag + 0.49f * broken + 0.25f * fiber;
}

VegetationPaint::VegetationPaint(const nlohmann::json& recipe)
{
    const int specimen = recipe.value("specimen", -1);
    m_Specimen = specimen;
    m_Oak = specimen == 0;
    m_Canopy = HasRigidTrunk(specimen);
    m_Seed = static_cast<uint32_t>(recipe.value("seed", 0));
    // Geometry detail sets the atlas budget. Reference detail only changes the brushwork.
    const float quality = UnitSetting(recipe, "detail", 0.65f);
    m_TileSize = quality < 0.35f ? 64u : quality < 0.85f ? 256u : 384u;
    const auto style = recipe.find("style");
    if (style != recipe.end() && style->is_object())
    {
        const auto palette = style->find("palette");
        if (palette != style->end() && palette->is_array())
        {
            for (const auto& entry : *palette)
            {
                if (m_Count == m_Palette.size())
                    break;
                if (entry.is_number_integer() && entry >= 0 && entry <= 0xffffff)
                    m_Palette[m_Count++] = ColorHSV::FromARGB(0xff000000u | entry.get<uint32_t>());
            }
        }
        m_Influence = UnitSetting(recipe, "influence", 0.8f);
        const float contrast = UnitSetting(*style, "contrast", 0.5f);
        const float detail = UnitSetting(*style, "detail", 0.5f);
        m_Contrast = Lerp(1.0f, 0.54f + 0.92f * contrast, m_Influence);
        m_BrushDetail = Lerp(1.0f, 0.56f + 0.88f * detail, m_Influence);
        if (m_Count)
        {
            auto darkest = *std::min_element(m_Palette.begin(), m_Palette.begin() + m_Count,
                                             [](ColorHSV a, ColorHSV b) { return a.v < b.v; });
            darkest.v = 1.0f;
            m_Shadow = Mix(m_Shadow, darkest.ToSRGB(), 0.55f * m_Influence);
        }
    }
    constexpr int kCaverns = 7;
    m_Caverns = SpecimenHabitat(recipe.value("specimen", 0)) == kCaverns;
    m_Redwoods = SpecimenHabitat(recipe.value("specimen", 0)) == 6;
    m_CherryGrove = SpecimenHabitat(recipe.value("specimen", 0)) == 5;
    m_Cap = ColorHSV::FromARGB(Tint(m_Caverns ? 0x1556a5 : m_CherryGrove ? 0x995031 : 0xea3830)).ToSRGB();
    m_Fleck = ColorHSV::FromARGB(Tint(m_Caverns ? 0x80ffff : 0xffdfae)).ToSRGB();
}

uint32_t VegetationPaint::Tint(uint32_t rgb) const
{
    if (!m_Count || m_Influence == 0.0f)
        return rgb;
    const auto source = ColorHSV::FromARGB(0xff000000u | rgb);
    float best = 10.0f;
    ColorHSV target;
    for (size_t i = 0; i < m_Count; ++i)
    {
        const auto& candidate = m_Palette[i];
        const float difference = std::abs(source.h - candidate.h);
        const float hue = std::min(difference, 360.0f - difference) / 180.0f;
        const float value = source.v - candidate.v;
        const float saturation = source.s - candidate.s;
        const float distance = value * value + 0.47f * saturation * saturation + 2 * source.s * candidate.s * hue * hue;
        if (distance < best)
        {
            best = distance;
            target = candidate;
        }
    }
    target.v = Lerp(target.v, source.v, 0.33f);
    const ColorSRGB tint = Mix(source.ToSRGB(), target.ToSRGB(), m_Influence);
    return ColorUtils::PackArgbRounded(tint.r, tint.g, tint.b, 0.0f);
}

void VegetationPaint::Generate(GeneratedTextureSet& maps, bool pixel, const GeneratedAsset* illustration) const
{
    // Each species owns its brush pattern. A sheet only needs tiles that
    // are sampled by the specimen, including the hidden animation layers.
    std::array<bool, kTiles * kTiles> used{};
    if (illustration)
    {
        for (const auto* mesh : {&illustration->Wood, &illustration->Foliage})
            for (const auto& vertex : mesh->Vertices)
            {
                const auto x = std::min(kTiles - 1, uint32_t(Clamp01(vertex.TexCoords[0]) * kTiles));
                const auto y = std::min(kTiles - 1, uint32_t(Clamp01(vertex.TexCoords[1]) * kTiles));
                used[y * kTiles + x] = true;
            }
    }
    // A continuous stone strip spans half a boulder. Supersample the
    // illustration to retain chipped edges at close range.
    const bool ledge = illustration && (m_Specimen == 6 || m_Specimen == 99);
    const uint32_t size = pixel ? std::max(32u, m_TileSize / 4) : ledge ? m_TileSize * 2 : m_TileSize;
    const uint32_t extent = size * kTiles;
    maps = {};
    maps.Albedo = Atlas("vegetation_albedo", true, extent);
    if (!illustration)
    {
        maps.Normal = Atlas("vegetation_normal", false, extent);
        maps.Orm = Atlas("vegetation_orm", false, extent);
        maps.Scatter = Atlas("vegetation_scatter", true, extent);
    }
    const float scale = 1.0f / static_cast<float>(size);
    for (uint32_t tile = 0; tile < kTiles * kTiles; ++tile)
    {
        if (illustration && !used[tile])
            continue;
        const auto paint = static_cast<Paint>(tile);
        const float transmission = paint == Paint::Petal || paint == Paint::Grass ? 0.93f :
                                   paint == Paint::Leaf || paint == Paint::Pine ? 0.79f : 0.14f;
        for (uint32_t y = 0; y < size; ++y)
        {
            const float v = Clamp01(((y + 0.5f) * scale - kMargin) / (1 - 2 * kMargin));
            for (uint32_t x = 0; x < size; ++x)
            {
                const float u = Clamp01(((x + 0.5f) * scale - kMargin) / (1 - 2 * kMargin));
                // Polar brush coordinates belong in the paint pass. On the
                // mesh a disk avoids compressing every flake at the apex.
                float across = u;
                float along = v;
                if (paint == Paint::Spots && !m_CherryGrove)
                {
                    across = Fract(std::atan2(v - 0.5f, u - 0.5f) / kTurn + 1);
                    along = Clamp01(Vector2{u - 0.5f, v - 0.5f}.Length() * 2);
                }
                Stroke stroke = m_CherryGrove && paint == Paint::Spots ? CrackedCap(u, v, m_Seed) :
                                      m_CherryGrove && paint == Paint::Petal ? Blossom(u, v, m_Seed) :
                                      m_Redwoods && paint == Paint::Bark ? RedwoodBark(u, v, m_BrushDetail, m_Seed) :
                                      m_Oak && paint == Paint::Rings ? Stroke{0.97f + 0.12f * Grain(u, v * 3, 11, m_Seed), 0.51f, 0.69f} :
                                      m_Oak && paint == Paint::Leaf ? OakLeaf(u, v, m_BrushDetail, m_Seed) :
                                      m_Specimen == 45 && paint == Paint::Bark ? CherryBark(u, v, m_BrushDetail, m_Seed) :
                                      (m_Oak || m_CherryGrove) && paint == Paint::Bark ? OakBark(u, v, m_BrushDetail, m_Seed) :
                                      PaintSurface(paint, across, along, m_BrushDetail, m_Seed + tile, m_Caverns, m_Specimen);
                if (paint == Paint::Bark && m_Canopy && !m_Oak && m_Specimen != 45)
                {
                    // Preserve the long fibers under a shorter layer of broken
                    // pigment. V covers the full length of the growth axis.
                    const float slant = m_Redwoods ? 0.14f : 0.29f;
                    const float chip = BarkFlake(u + slant * v, v, 19, 13, m_Seed + 47);
                    const float cut = BarkFlake(u - slant * v, v, 37, 21, m_Seed + 51);
                    const float facets = 0.34f * chip + 0.23f * cut;
                    stroke.Value = 0.84f + 0.77f * (stroke.Value - 0.84f) + facets;
                    stroke.Height = 0.51f + 0.46f * (stroke.Height - 0.51f) + 0.093f * facets;
                }
                float tone = Clamp01(0.92f + m_Contrast * (stroke.Value - 0.92f));
                if (paint == Paint::Bark && m_Canopy && !illustration)
                {
                    // Short, overlapping cuts sit on top of the long ridges.
                    // Keep the wrap periodic by using whole repeats around the trunk.
                    const float cut = BarkStrokes(u + 0.063f * v, v, m_BrushDetail, m_Seed + 13);
                    const float tooth = BarkStrokes(3 * u + 0.09f * v, v * 3.7f, m_BrushDetail, m_Seed + 3);
                    // Broad oak plates carry fewer cross cuts than splintered redwood.
                    tone = Clamp01(tone + (m_Oak ? 0.21f : 1.0f) * (0.29f * cut + 0.19f * tooth));
                }
                if (!illustration && !pixel && (m_Specimen == 6 || m_Specimen == 99) && paint == Paint::Stone)
                    tone = Clamp01(tone + 0.31f * StoneStrokes(u, v, m_Seed));
                if (pixel)
                    tone = std::round(tone * 7) / 7;
                ColorSRGB pigment{1, 1, 1};
                if ((m_Specimen == 6 || m_Specimen == 99) && paint == Paint::Stone)
                    pigment = Mix({0.92f, 0.94f, 1}, {1, 0.91f, 0.81f}, stroke.Fleck);
                if (m_Specimen == 8 && paint == Paint::Leaf)
                    pigment = Mix({0.52f, 0.91f, 1}, {1, 1, 0.59f}, stroke.Fleck);
                if (m_Oak && paint == Paint::Leaf)
                {
                    const float spring = Clamp01(stroke.Fleck + stroke.Halo + 0.39f * m_Influence);
                    pigment = Mix({0.52f, 0.72f, 1}, {1, 1, 1}, spring);
                }
                if (paint == Paint::Moss)
                    pigment = Mix({0.78f, 0.88f, 1}, {1, 1, 0.73f}, Clamp01(stroke.Fleck + 0.29f * stroke.Halo));
                if (paint == Paint::Spots)
                {
                    const auto ground = m_Caverns ? Mix(m_Cap, m_Fleck, 0.34f * stroke.Halo) : m_Cap;
                    pigment = Mix(ground, m_Fleck, stroke.Fleck);
                }
                const float glaze = std::clamp(stroke.Glaze, -1.0f, 1.0f) * (1 - 0.57f * m_Influence);
                const ColorSRGB cool = paint == Paint::Snow ? ColorSRGB{0.82f, 0.85f, 1} : ColorSRGB{0.78f, 0.88f, 1};
                const ColorSRGB warm = paint == Paint::Bark ? ColorSRGB{1, 0.926f, 0.64f} : ColorSRGB{1, 0.96f, 0.77f};
                const ColorSRGB hue = glaze > 0 ? warm : cool;
                const auto light = Mix(Mix(m_Shadow, {1, 1, 1}, tone), hue, std::abs(glaze));
                const ColorSRGB color{pigment.r * tone * light.r, pigment.g * tone * light.g,
                                      pigment.b * tone * light.b};
                const size_t index = (((tile / kTiles) * size + y) * extent + (tile % kTiles) * size + x) * 4;
                WriteColor(maps.Albedo, index, color);
                if (illustration)
                {
                    maps.Albedo.Mips.front().Data[index + 3] = Byte(stroke.Height);
                    continue;
                }
                WriteColor(maps.Scatter, index, {color.r * transmission, color.g * transmission, color.b * transmission});
                uint8_t* orm = maps.Orm.Mips.front().Data.data() + index;
                orm[0] = Byte(0.74f + 0.26f * SmoothStep(0.12f, 0.5f, stroke.Height));
                orm[1] = Byte(stroke.Roughness + (1 - tone) * 0.12f);
                orm[2] = 0;
                orm[3] = Byte(stroke.Height);
            }
        }
    }
    PaintRelief(maps, size, illustration != nullptr, m_Oak ? 0.36f : m_Canopy ? 1.0f : 0.0f);
    if (illustration)
    {
        auto& bytes = maps.Albedo.Mips.front().Data;
        for (size_t i = 3; i < bytes.size(); i += 4)
            bytes[i] = 255;
        if (!pixel)
            maps.Albedo = BuildGeneratedTextureWithMips(maps.Albedo.Name, extent, extent, true, false, bytes.data());
    }
}

} // namespace GameEngine::ProcThreeTree
