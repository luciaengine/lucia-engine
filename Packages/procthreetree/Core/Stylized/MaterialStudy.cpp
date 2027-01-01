#include "MaterialStudy.h"

#include "ConceptColor.h"
#include "Mathematics/Interpolation.h"
#include "Noise/ValueNoise2D.h"
#include "PlantBuilder.h"
#include "PlantIllustration.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include <nlohmann/json.hpp>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Math::Clamp01;
using Math::Fract;
using Math::SmoothStep;
using Mathematics::Vector3;
using Noise::ValueLatticeHash;
using Noise::ValueNoise2D;

enum class Motif
{
    Bark, Leaf, Needle, Moss, Cap, Flower, Stone, Cactus, Fruit, Birch, Snow, Bamboo, Raceme,
    Rings, Gills, Coral
};

struct Study
{
    int Slot;
    Motif Subject;
    uint32_t Base;
    uint32_t Accent;
};

constexpr Study kStudies[kHabitatCount][6] = {
    {{0,Motif::Bark,0xaf6138,0x713823}, {0,Motif::Leaf,0x467325,0xacc331}, {1,Motif::Needle,0x24605a,0x7ca66c},
     {2,Motif::Leaf,0xb32718,0xed5d16}, {6,Motif::Moss,0x799a18,0xc6ce28}, {4,Motif::Cap,0xdf3727,0xffefc6}},
    {{0,Motif::Bark,0x995638,0x633b31}, {1,Motif::Needle,0x519424,0xb5dc39}, {2,Motif::Flower,0xdb2e16,0xff6026},
     {5,Motif::Leaf,0xe7390c,0xfac033}, {6,Motif::Moss,0x338233,0x82cc21}, {8,Motif::Leaf,0x0b7048,0x4ab735}},
    {{0,Motif::Cactus,0x418774,0xbcc094}, {1,Motif::Bark,0xcc9559,0x93634a}, {2,Motif::Bark,0xe0b57d,0x926447},
     {3,Motif::Flower,0xe72360,0xff867a}, {6,Motif::Leaf,0x398da3,0x9acecd}, {7,Motif::Stone,0x9e593c,0xff9930}},
    {{0,Motif::Bark,0xc1643e,0x963824}, {1,Motif::Leaf,0x339244,0x9ed745}, {2,Motif::Needle,0x3e8731,0xadce5b},
     {2,Motif::Fruit,0xc8741a,0xffb429}, {3,Motif::Flower,0xf9bd29,0xffdf59}, {6,Motif::Coral,0x6bb35c,0xe66348}},
    {{0,Motif::Needle,0x316370,0xe2f3ff}, {1,Motif::Birch,0xfff0d7,0xc2b7ae}, {2,Motif::Snow,0xacc5e2,0xfefbff},
     {3,Motif::Fruit,0xcc1225,0xf64816}, {6,Motif::Coral,0x8cabb1,0xe3f6ec}, {8,Motif::Leaf,0x89213f,0xdb6159}},
    {{0,Motif::Bark,0x623944,0x472939}, {0,Motif::Flower,0xffadbe,0xffe6e2}, {1,Motif::Bamboo,0x538c27,0xd7d568},
     {2,Motif::Raceme,0x754cba,0xd89bee}, {6,Motif::Moss,0x589624,0xb4db3d}, {4,Motif::Cap,0x985032,0xf9d29c}},
    {{0,Motif::Bark,0xc96537,0x7d3529}, {3,Motif::Rings,0xa45d31,0xe0a362}, {2,Motif::Needle,0x176545,0x7dac3a},
     {4,Motif::Rings,0x8f4d2c,0xdd8a49}, {7,Motif::Leaf,0x499927,0xb0cc35}, {8,Motif::Moss,0x6d8b15,0xc0c638}},
    {{0,Motif::Cap,0x0c5172,0x6fffff}, {0,Motif::Gills,0x148b97,0x70fff0}, {1,Motif::Gills,0xc96027,0xffbb60},
     {2,Motif::Coral,0x9d58bb,0xf5a7ec}, {3,Motif::Rings,0x13566a,0x42c6bb}, {8,Motif::Fruit,0xf47f18,0xffdf56}},
    {{0,Motif::Bark,0xdcc598,0x96745f}, {0,Motif::Needle,0x1b5740,0x77ae58}, {2,Motif::Leaf,0x59775a,0xadbf8e},
     {3,Motif::Bark,0xcf7043,0x9e4527}, {3,Motif::Fruit,0xd03c19,0xff9017}, {6,Motif::Leaf,0x439272,0x90c790}},
    {{0,Motif::Bark,0xb39d83,0x79625c}, {1,Motif::Needle,0x729525,0xc2cc3f}, {2,Motif::Leaf,0x578521,0xb3b833},
     {3,Motif::Raceme,0xf54716,0xffac20}, {4,Motif::Needle,0xcc862d,0xffce65}, {8,Motif::Cactus,0x66862c,0xc5c142}},
    {{0,Motif::Bark,0x7a4846,0x48303b}, {0,Motif::Raceme,0x76938a,0xb9cbb6}, {2,Motif::Fruit,0xc67414,0xffda19},
     {3,Motif::Leaf,0x287777,0x88b280}, {5,Motif::Gills,0x523378,0xbf78bd}, {6,Motif::Coral,0x8f3034,0xff6153}}
};

void BalanceStudy(GeneratedMip& image, int studyIndex, bool pixel)
{
    ColorBalance balance;
    for (size_t i = 0; i < image.Data.size(); i += 4)
        balance.Measure(&image.Data[i]);
    balance.Fit(kMaterialPigments[studyIndex]);
    const int width = int(image.Width);
    const int height = int(image.Height);
    RegionalLight light(width, height);
    // The oak bark generator already paints the sunward face directly.
    if (studyIndex != 0)
    {
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                light.Measure(x, y, &image.Data[4 * (y * width + x)], balance);
        light.Fit(kMaterialLight[studyIndex]);
    }
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            auto* p = &image.Data[4 * (y * width + x)];
            const auto offset = light.Sample(x, y);
            const float weight = RegionalLight::Weight(p);
            for (int c = 0; c < 3; ++c)
            {
                const float tone = std::clamp(balance.Adjusted(p, c) + weight * offset[c], 0.0f, 255.0f);
                p[c] = static_cast<uint8_t>(tone + 0.5f);
            }
        }
    ColorBalance finish;
    if (studyIndex != 0)
    {
        for (size_t i = 0; i < image.Data.size(); i += 4)
            finish.Measure(&image.Data[i]);
        finish.Fit(kMaterialPigments[studyIndex]);
    }
    for (size_t i = 0; i < image.Data.size(); i += 4)
        for (int c = 0; c < 3; ++c)
        {
            float tone = finish.Adjusted(&image.Data[i], c, 0.72f);
            if (pixel)
                tone = 255.0f * std::round(tone * (8.0f / 255)) / 8;
            image.Data[i + c] = static_cast<uint8_t>(tone + 0.5f);
        }
    if (!pixel)
        EmphasizeStrokes(image, studyIndex == 4 ? 0.12f : 1.0f);
}

// A cap or a knot in close-up covers a small fraction of its UV island.
// Evaluate the grain at the study's pixel density so individual strokes stay
// sharp even when a low-detail or pixel preset has a tiny material atlas.
struct Surface
{
    Vector3 Base;
    Vector3 Accent;
    Vector3 Sun;
    Vector3 Moss;
    uint32_t Seed;
    int Habitat;
    int Slot;
};

Vector3 Blend(Vector3 a, Vector3 b, float weight)
{
    return a + (b - a) * Clamp01(weight);
}

float Band(float phase, float halfWidth)
{
    return SmoothStep(halfWidth, halfWidth * 0.19f, std::abs(Fract(phase + 0.5f) - 0.5f));
}

float Drag(float line, float along, uint32_t seed)
{
    const float fibers = ValueNoise2D(line * 82, along * 8, seed);
    const float broken = ValueNoise2D(line * 185, along * 28, seed + 1);
    const float brush = ValueNoise2D(line * 26, along * 4, seed + 2);
    return 0.42f * fibers + 0.21f * broken + 0.37f * brush - 0.5f;
}

// A raised cushion sits in the fissure. The fine shoots lean away from its
// crest, and the overhanging edge casts a broken shadow on the timber.
Vector3 BarkMoss(const Surface& p, Vector3 wood, float x, float y)
{
    const bool right = x > 0.5f;
    const bool lower = y > 0.5f;
    const float dx = x - (right ? 0.984f : lower ? 0.089f : 0.108f);
    const float dy = y - (right ? 0.245f : lower ? 0.856f : 0.174f);
    const float u = right ? 0.84f * dx + 0.55f * dy : 0.69f * dx - 0.724f * dy;
    const float v = right ? 0.84f * dy - 0.55f * dx : 0.69f * dy + 0.724f * dx;
    if (std::abs(u) > 0.27f || std::abs(v) > 0.17f)
        return wood;
    const float mound = ValueNoise2D(u * 18, v * 13, p.Seed + 32);
    const float clump = ValueNoise2D(38 * u, 39 * v, p.Seed + 33);
    const float nap = ValueNoise2D(86 * u, 164 * (v + u * (mound - 0.57f)), p.Seed + 34);
    const float tips = ValueNoise2D(173 * (u + v * 0.71f), 63 * v, p.Seed + 35);
    const float ridge = v + 0.031f * (mound - 0.51f);
    const float along = u / (right ? 0.153f : 0.207f);
    const float spread = 0.049f * mound + 0.036f * clump + 0.034f * nap + 0.029f * tips;
    const float edge = spread - std::abs(ridge) - along * along * 0.077f;
    const float shade = SmoothStep(-0.06f, 0.025f, edge + ridge * 0.26f);
    const float light = Clamp01(0.52f - ridge * 6.6f - 0.62f * along * along +
                                0.51f * (clump - 0.5f) + 0.72f * (nap - 0.39f) + 0.39f * (tips - 0.5f));
    const auto tuft = Blend(p.Moss * 0.19f, p.Moss * 0.99f, light);
    return Blend(wood * (1 - 0.48f * shade), Blend(tuft, p.Sun, SmoothStep(0.74f, 1, light) * 0.24f),
                 SmoothStep(-0.005f, 0.009f, edge));
}

Vector3 OakGrain(const Surface& p, float x, float y)
{
    const auto seed = p.Seed;
    const float wave = ValueNoise2D(4 * x, 5 * y, seed + 3) - 0.5f;
    const float dx = x - 0.671f + 0.022f * wave + 0.038f * (ValueLatticeHash(3, 5, seed) - 0.5f);
    const float dy = y - 0.503f + 0.037f * (ValueLatticeHash(2, 1, seed) - 0.5f);
    const float distance = std::sqrt(dx * dx + dy * dy);
    const float along = dy - 0.31f * dx;
    const float flow = dx + dy * 0.72f + 0.039f * wave + 0.033f * std::sin(8 * along + 3 * dx);

    // Broad, sloping flats carry the light. The short chisel marks shear away
    // from the grain, with a different angle and length for each patch.
    const float tilt = ValueNoise2D(9 * flow, 4 * along, seed + 5) - 0.5f;
    const float line = flow + 0.036f * tilt;
    const float pressure = ValueNoise2D(line * 37, along * 8, seed + 17);
    const float bristle = ValueNoise2D(line * 142, along * 25, seed + 12);
    const float drag = Drag(line, along, seed + 9);
    const float facet = SmoothStep(0.43f, 0.59f, pressure + 0.21f * drag);
    const float grain = 0.17f * drag + 0.085f * (facet - 0.5f) + 0.082f * (bristle - 0.5f);
    const float phase = flow * 3.8f + 0.052f * std::sin(12 * flow + 2 * along) + 0.04f * tilt + 0.56f;
    const float split = Band(phase, 0.125f + 0.086f * tilt);
    const float lip = Band(phase + 0.31f, 0.35f + 0.12f * tilt);
    const float chip = Band(11 * line - 2.1f * along, 0.12f) * SmoothStep(0.5f, 0.8f, pressure);
    const float crack = Band(6.7f * line + along * 0.83f, 0.069f) * SmoothStep(0.53f, 0.17f, pressure);
    const auto shadow = p.Accent * 0.46f + Vector3{0.018f, 0.024f, 0.058f};
    const float face = 0.65f + 0.27f * tilt - 0.39f * y + 0.58f * grain;
    const auto wood = Blend(shadow, p.Base, face + 0.42f * lip - 0.65f * split);
    const float streak = SmoothStep(0.20f, 0.06f, std::abs(x + 0.72f * y - 0.48f));
    const float sun = 0.13f + 1.14f * streak + 0.34f * lip;
    const float brush = 0.24f + 0.32f * lip + 0.16f * chip + 0.64f * grain + 0.18f * tilt;
    auto color = Blend(wood, p.Sun, sun * brush - 0.37f * split - 0.09f * y);
    const float strokes = BarkStrokes(line * 0.49f, 0.84f * along, 1, seed);
    color = color * (1 + 0.87f * grain - 0.27f * crack + strokes * 0.47f);

    // Increase the pitch as the knot unwinds. Periodic marks in this frame
    // wrap across the atan2 seam, following the curl all the way to its eye.
    const float angle = std::atan2(dy, dx) / (2 * std::numbers::pi_v<float>);
    const float r = std::sqrt(dx * dx + dy * dy * 0.72f) + 0.011f * tilt * SmoothStep(0, 0.07f, distance);
    const float hook = SmoothStep(0.055f, 0.17f, r) * SmoothStep(0.03f, -0.13f, dx);
    const float spiral = 3.85f * std::sqrt(r) - angle + 0.03f + 0.16f * wave - 0.32f * dy * hook;
    const float groove = Band(spiral, 0.079f + 0.091f * tilt);
    const float rim = Band(spiral - 0.29f, 0.24f + 0.16f * tilt);
    const float light = Clamp01(0.21f + 1.98f * dx + 2 * dy);
    const float glint = SmoothStep(0.05f, -0.092f, dy + dx * 0.8f) * SmoothStep(0.27f, 0.15f, r)
                      * SmoothStep(0.046f, 0.12f, r);
    const float fiber = 0.067f * Band(spiral * 4 + 0.89f * wave, 0.25f) + 0.042f * Band(spiral * 9 + tilt, 0.14f);
    const float fleck = BarkStrokes(Fract(spiral) * 0.21f, 1.61f * dy, 1, seed + 2)
                      * SmoothStep(0.0f, 0.09f, std::abs(Fract(spiral + 0.5f) - 0.5f));
    const float eye = SmoothStep(0.11f, 0.02f, r);
    const float value = 0.32f + 0.22f * light + 0.37f * rim + 0.26f * tilt - 0.73f * groove;
    const auto plane = Blend(shadow, p.Base, value);
    const float gleam = rim * (0.13f + 0.63f * light) + 0.60f * glint - 0.21f * eye - 0.27f * groove;
    const float slash = Band(spiral + 0.49f + 0.29f * wave, 0.093f) * SmoothStep(-0.15f, 0.29f, tilt);
    const auto knot = Blend(plane, p.Sun, gleam) * (0.96f + fiber + 0.37f * fleck - 0.15f * eye - 0.47f * slash);
    const float curl = SmoothStep(0.287f, 0.205f, distance + 0.015f * wave - 0.21f * dx + 0.26f * dy);
    const float edge = SmoothStep(0.12f, -0.084f, dx) * SmoothStep(-0.02f, 0.09f, dy);
    const auto shaded = Blend(color, shadow, edge * 0.28f);
    const auto swept = Blend(shaded, knot, curl);
    // A chipped ridge peels away from the lower turn of the knot.
    const float sweep = x + 1.19f * y + 0.044f * std::sin(13 * y) + 0.014f * tilt;
    const float outer = SmoothStep(0.56f, 0.69f, y) * SmoothStep(0.93f, 0.74f, y);
    const float shadowEdge = SmoothStep(0.077f, 0.01f, std::abs(sweep - 1.31f)) * outer;
    const float peel = SmoothStep(0.10f, 0.02f, std::abs(sweep - 1.425f)) * outer;
    const auto honey = Blend(p.Base, p.Sun, 0.56f + 0.83f * grain + 0.28f * strokes);
    const auto lightWood = Blend(swept, honey, peel * 0.92f + streak * 0.31f);
    const auto bark = Blend(lightWood, shadow, shadowEdge * 0.78f)
                    * (1 + 0.14f * strokes * (1 - 0.83f * curl));
    return BarkMoss(p, bark, x, y);
}

// Cherry lenticels grow across the grain in loose diagonal ranks. Sample
// the closest rank in each row, keeping the long axis nearly level.
Vector3 CherryGrain(const Surface& p, float x, float y)
{
    const auto seed = p.Seed;
    const float sweep = x + 0.81f * y;
    const float along = y - 0.52f * x;
    const float bend = ValueNoise2D(sweep * 6, along * 4, seed) - 0.5f;
    const float fleck = ValueNoise2D(sweep * 84, along * 54, seed + 1) - 0.5f;
    const float line = sweep + 0.047f * bend + 0.005f * fleck;
    const float drag = Drag(line, along, seed + 3);
    const float plane = ValueNoise2D(line * 23, along * 7, seed + 6) - 0.5f;
    const float phase = line * 3.78f - 0.12f * along + 0.19f * plane + 0.29f;
    const float split = Band(phase, 0.18f + 0.12f * bend);
    const float ridge = Band(phase - 0.42f, 0.43f);
    const float flake = BarkStrokes(line * 0.41f - 0.074f * along, 1.57f * along, 1, seed + 7);
    const float notch = BarkStrokes(line * 0.89f + 0.29f * along, 2.71f * along, 1, seed + 8);
    const float chip = SmoothStep(0.08f, 0.19f, plane + 0.61f * flake + 0.29f * drag);
    const float crack = Band(line * 18 + along * 1.48f + 0.21f * plane, 0.093f) *
                        SmoothStep(0.23f, -0.07f, plane - drag);
    const float sun = 0.53f + 0.43f * ridge - 0.27f * x + 0.21f * bend;
    const float glaze = 0.12f + 0.31f * ridge + 0.17f * chip + 0.48f * drag + 0.19f * plane;
    const auto dark = p.Accent * 0.49f;
    const auto lit = Blend(p.Base, p.Sun, glaze * sun);
    auto color = Blend(lit, dark, 0.81f * split + 0.49f * crack);
    color = color * (1 + 0.56f * flake + 0.38f * notch + 0.17f * fleck + 0.27f * drag);

    const int row = int(y * 10);
    const float cy = (row + 0.34f + 0.31f * ValueLatticeHash(0, row, seed + 12)) * 0.1f;
    const int rank = int(std::floor((x + 1.46f * cy - 0.39f) / 0.54f + 0.5f));
    const float cx = 0.39f + 0.54f * rank - 1.46f * cy + 0.072f * (ValueLatticeHash(rank, row, seed + 13) - 0.5f);
    const float size = ValueLatticeHash(rank, row, seed + 14);
    const float dx = (x - cx) / (0.047f + 0.055f * size);
    const float tilt = ValueLatticeHash(rank, row, seed + 15) - 0.5f;
    const float dy = (y - cy + 0.006f * dx * tilt) / (0.011f + 0.010f * size) + 0.17f * fleck;
    const float edge = dx * dx + dy * dy;
    const float cast = dx * dx + (dy - 0.32f) * (dy - 0.32f);
    color = Blend(color, dark, 0.77f * SmoothStep(1.69f, 1.03f, cast));
    const float cut = SmoothStep(0.47f, 0.11f, std::abs(dy + 0.28f * dx + 0.47f * drag));
    const float nick = SmoothStep(-0.19f, 0.13f, fleck + 0.46f * drag + 0.19f * dx);
    const auto peach = Blend(p.Base, p.Sun, 0.79f - 0.31f * dy + 0.52f * fleck - 0.52f * nick * cut);
    const auto scar = peach + Vector3{0.12f, 0.17f, 0.23f} * SmoothStep(0.23f, -0.32f, dy + fleck);
    color = Blend(color, scar, SmoothStep(1.09f, 0.77f, edge));
    const float moss = std::min(sweep - 0.25f, 1.63f - sweep) + 0.081f * bend + 0.073f * fleck;
    if (moss < 0.085f)
    {
        const float frond = ValueNoise2D(89 * along, 17 * sweep, seed + 15);
        const auto tips = p.Moss * (0.28f + 0.84f * frond + 0.47f * fleck);
        color = Blend(color * (1 - 0.41f * SmoothStep(0.085f, 0.02f, moss)), tips,
                      SmoothStep(0.018f, -0.014f, moss + 0.13f * (frond - 0.5f)));
    }
    return color;
}

Vector3 WoodStudy(const Surface& p, float x, float y)
{
    if (p.Habitat == 0)
        return OakGrain(p, x, y);
    if (p.Habitat == 5)
        return CherryGrain(p, x, y);
    const auto seed = p.Seed;
    const bool knot = (p.Habitat == 8 && p.Slot == 0) || (p.Habitat == 2 && p.Slot == 2);
    const bool peeling = (p.Habitat == 8 && p.Slot == 3) || (p.Habitat == 2 && p.Slot == 1);
    const float ripple = ValueNoise2D(x * 3, y * 4, seed) - 0.5f;
    const float dx = x - 0.63f - 0.073f * ValueLatticeHash(3, 5, seed);
    const float dy = y - 0.45f - 0.15f * ValueLatticeHash(2, 1, seed);
    const float distance = std::sqrt(dx * dx + dy * dy);
    const float turn = knot ? 8.67f * std::pow(std::max(0.0f, 1 - distance * 2.45f), 2.44f) : 0;
    const float across = dx * std::cos(turn) - dy * std::sin(turn);
    const float along = dy * std::cos(turn) + dx * std::sin(turn);
    const float lean = p.Habitat == 6 ? 0.19f : p.Habitat == 8 ? 0.84f : 0.62f;
    const float flow = across + along * lean + 0.10f * ripple + 0.037f * std::sin(along * 10 + across * 4);
    const float drag = Drag(flow, along, seed + 2);
    const float streak = ValueNoise2D(flow * 57, along * 12, seed + 9) - 0.5f;
    const float phase = flow * 3.49f + 0.16f * std::sin(flow * 11 + along * 3) + 0.08f * drag;
    const float ridge = Fract(phase);
    const float groove = Band(phase, 0.105f) + 0.37f * Band(phase, 0.26f);
    const float curl = Band(phase - 0.184f, 0.18f);
    const float warmth = SmoothStep(0.20f, 0.77f, 1 - ridge + 0.34f * drag);
    const float cut = Band(flow * 19 + 0.31f * ripple + 0.33f * drag, 0.058f);
    const float length = SmoothStep(-0.19f, 0.25f, drag + streak * 0.57f);
    const float fissure = Band(flow * 8.3f + along * 0.36f + 0.07f * streak, 0.065f) * (1 - length);
    const float vein = Band(flow * 45 + 0.32f * drag + 0.27f * along, 0.093f) * length;
    const auto cool = p.Accent * 0.59f + Vector3{0.02f, 0.018f, 0.068f};
    // Cut back across the long ribbons. Keep the knot and peeling edges
    // continuous, but break their highlights into shorter overlapping facets.
    const float chip = BarkStrokes(flow * 0.43f + 0.12f * along, 1.36f * along, 1, seed + 18);
    const float shard = BarkStrokes(flow * 0.87f - 0.23f * along, 2.73f * along, 1, seed + 23);
    const float plane = 0.78f - 0.22f * x - 0.14f * y + 0.37f * drag + 0.13f * ripple + 0.29f * chip;
    auto color = Blend(cool, p.Base, plane + 0.31f * warmth - 0.71f * groove);
    const float chisel = Band(flow * 6 + 0.43f * along + 0.11f * drag, 0.15f) * length;
    const float blaze = (0.34f * curl + 0.12f * warmth + 0.26f * vein + 0.44f * drag + 0.22f * chisel) *
                        (1.21f - 0.63f * x - 0.26f * y);
    color = Blend(color, p.Sun, blaze * (0.86f + 0.64f * chip) - 0.36f * groove);
    color = color * (1 + 0.31f * chip + 0.27f * shard);
    const float eye = knot ? SmoothStep(0.069f, 0.007f, distance) : 0;
    color = color * (1 + 0.23f * drag + 0.19f * streak - 0.21f * cut - 0.42f * fissure - 0.53f * eye);
    if (p.Habitat == 6)
    {
        // Redwood peels in descending tongues. The tip catches a thin orange
        // rim and casts a dark wedge on the wood immediately beneath it.
        const float slope = y * 1.26f + 0.53f * ridge + 0.16f * ripple + 0.018f * streak;
        const float tip = Fract(slope + 0.66f) - 0.5f;
        const float fade = SmoothStep(0.02f, 0.21f, ridge) * SmoothStep(0.96f, 0.61f, ridge);
        const float shadow = SmoothStep(-0.009f, 0.004f, tip) * SmoothStep(0.29f, 0.01f, tip);
        const float lip = SmoothStep(-0.24f, -0.013f, tip) * SmoothStep(0.004f, -0.008f, tip);
        color = Blend(color, cool * 0.58f, shadow * fade);
        color = Blend(color, p.Sun, lip * fade * (0.33f + 0.28f * drag + 0.19f * chip));
    }
    else if (peeling)
    {
        const float bevel = along * 2.51f - 0.66f * ridge - 0.35f * ripple;
        color = Blend(color, cool, Band(bevel, 0.053f) * 0.78f);
        color = Blend(color, p.Sun, Band(bevel + 0.061f, 0.046f) * 0.58f);
    }
    if (p.Habitat == 1 || p.Habitat == 3 || p.Habitat == 10)
    {
        const float nap = ValueNoise2D(173 * (x - 0.32f * y) + 2.4f * ripple, 42 * y, seed + 13);
        const float saddle = ValueNoise2D(4 * x, 4 * y, seed + 25) + nap * 0.24f - 0.14f * x;
        const float tuft = SmoothStep(0.76f, 0.92f, saddle) * Band(phase + 0.1f * nap, 0.25f) *
                           SmoothStep(0.25f, 0.42f, distance);
        color = Blend(color, p.Moss * (0.5f + 0.79f * nap + 0.42f * drag), tuft);
    }
    return color;
}

Vector3 RingStudy(const Surface& p, float x, float y)
{
    const bool timber = p.Habitat == 6 && p.Slot == 3;
    const float dx = x - (timber ? 0.79f : 0.74f);
    const float dy = y - (timber ? 0.71f : -0.07f);
    const float r = std::sqrt(dx * dx + dy * dy);
    const float angle = std::atan2(dy, dx);
    const float wash = ValueNoise2D(x * 6, y * 6, p.Seed);
    const float rings = r + (wash - 0.5f) * (timber ? 0.013f : 0.071f)
                          + r * (timber ? 0.008f : 0.033f) * std::sin(angle * (timber ? 6 : 17));
    const float drag = Drag(rings, angle, p.Seed + 2);
    const float rays = Drag(angle, r, p.Seed + 7);
    const float line = rings * (timber ? 14 : 8) + 0.15f * std::sin(rings * 15);
    const float mark = Band(line, 0.11f) + 0.28f * Band(line * 3, 0.13f);
    const auto shade = p.Base * 0.53f + Vector3{0.01f, 0, 0.055f};
    const float light = 0.47f + 0.33f * wash - 0.41f * mark + 0.45f * drag + 0.32f * rays;
    auto color = Blend(shade, p.Accent, light);
    if (timber)
    {
        const float split = angle * 2.864789f + 0.15f * std::sin(14 * r + 2 * angle) + 0.09f * drag;
        const float crack = Band(split, 0.024f + 0.047f * r) * SmoothStep(0.22f, 0.72f, r + 0.29f * wash);
        color = color * (0.64f + 0.45f * SmoothStep(0, 0.84f, r) - 0.65f * crack);
    }
    else
    {
        const float edge = 2.53f * rings + 0.41f * std::cos(angle * 3);
        color = Blend(color, shade * 0.54f, Band(edge - 0.13f, 0.17f));
        color = Blend(color, p.Sun, Band(edge, 0.079f) * (0.9f + 0.26f * rays));
    }
    return color;
}

Vector3 CapStudy(const Surface& p, float x, float y)
{
    const bool glowing = p.Habitat == 7;
    const bool cracked = p.Habitat == 5;
    const float flow = y + 0.74f * x - 0.31f * x * x;
    const float drag = Drag(flow, x, p.Seed + 31);
    const float grain = ValueNoise2D(8 * x, 11 * y, p.Seed + 19);
    const float wash = ValueNoise2D(3 * x, 3 * y, p.Seed + 11);
    const float bend = 0.84f * x - 0.23f * x * x;
    const float nx = cracked ? 3.32f * x - 0.63f * y + 0.23f * grain + drag * 0.06f
                             : (x - 0.5f) * 3.05f - 0.48f * y;
    const float ny = cracked ? (bend * 0.31f + y) * 3.79f + 0.27f * wash : (flow - 0.77f) * 5.08f;
    const int column = int(std::floor(nx + 0.5f));
    const int row = int(std::floor(ny + 0.5f));
    float first = 4;
    float second = 4;
    float dx = 0, dy = 0, size = 0;
    for (int j = row - 1; j <= row + 1; ++j)
        for (int i = column - 1; i <= column + 1; ++i)
        {
            const float ox = nx - i + (ValueLatticeHash(i, j, p.Seed) - 0.5f) * 0.49f;
            const float oy = ny - j + (ValueLatticeHash(i, j, p.Seed + 1) - 0.5f) * 0.49f;
            const float d = ox * ox + oy * oy;
            if (d < first)
            {
                second = first;
                first = d;
                dx = ox;
                dy = oy;
                size = ValueLatticeHash(i, j, p.Seed + 2);
            }
            else
                second = std::min(second, d);
        }
    const float radius = 0.112f + 0.259f * size * size;
    const float angle = std::atan2(dy, dx) + size * 12.77f;
    const float scallop = 0.82f * std::sin(5 * angle + 17 * size) + 0.56f * std::cos(9 * angle)
                        + 0.41f * std::sin(12 * angle - 7 * size) + 0.31f * std::cos(3 * angle);
    const float light = 0.91f + 0.23f * wash - y * 0.24f + 0.32f * drag + 0.11f * grain;
    const float ridge = cracked ? std::sqrt(second) - std::sqrt(first) - 0.115f + drag * 0.18f :
        std::sqrt(first) - radius * (1 + (glowing ? 0.041f : 0.118f) * scallop + 0.34f * drag);
    // Fade the relief before the next fleck takes over. The spot radius and
    // lighting belong to the closest seed and jump at its cell boundary.
    const float relief = cracked ? 1.0f : SmoothStep(0, 0.095f, second - first);
    const float flake = SmoothStep(0.017f, -0.012f, ridge) * relief;
    const float cast = SmoothStep(0.11f, 0.021f, ridge) * (cracked ? 0.56f : Clamp01(0.45f + dy / radius) * relief);
    auto color = p.Base * light;
    color = Blend(color, p.Sun, Clamp01(0.41f - x * 0.37f - y * 0.32f + 0.18f * drag));
    if (glowing)
        color = Blend(color, p.Accent, SmoothStep(0.19f, 0.01f, ridge) * 0.42f * relief);
    else
        color = color * (1 - 0.38f * cast);
    if (cracked)
    {
        const float edge = y + bend - 1.27f + 0.017f * (grain + drag);
        const float brush = Drag(x - 0.83f * y, y, p.Seed + 10);
        const auto raised = Blend(p.Sun, p.Accent, 0.58f + drag + 0.27f * grain);
        const auto crust = Blend(color, raised, flake * SmoothStep(0.02f, -0.21f, edge + 0.09f * brush));
        const auto fringe = Blend(crust, p.Sun, SmoothStep(-0.109f, -0.01f, edge + 0.12f * brush));
        const float fan = std::atan2(1.29f - y, 0.94f - x);
        const float pleat = Band(fan * 6.7f + 0.33f * x, 0.46f) + 0.53f * brush;
        const auto gills = Blend(p.Base * 0.39f, p.Accent, 0.16f + 0.52f * pleat + 0.87f * edge);
        return Blend(fringe, gills, SmoothStep(-0.004f, 0.011f, edge));
    }
    const float crest = Band(angle * 6 / std::numbers::pi_v<float> + 0.21f * drag, 0.26f)
                      * SmoothStep(0.05f, radius, std::sqrt(first)) * (glowing ? 0.14f : 0.74f);
    const float bevel = 0.89f + 0.16f * crest + 0.29f * drag - 0.15f * dy / radius;
    const auto chip = Blend(p.Accent * bevel, p.Sun, 0.25f * crest + (glowing ? 0.61f : 0));
    return Blend(color, chip, flake);
}

// Snow sits on long ridges, with small six-sided crystals at the sunlit edges.
Vector3 SnowStudy(const Surface& p, float x, float y)
{
    const float ripple = ValueNoise2D(x * 5, y * 4, p.Seed);
    const float phase = y + x * 0.62f + 0.037f * std::sin(x * 7) + 0.033f * ripple;
    const float frost = ValueNoise2D(phase * 118, x * 71, p.Seed + 2);
    const float chip = ValueNoise2D(x * 195, y * 128, p.Seed + 3);
    const float crest = Band(phase * 2.34f + 0.12f, 0.41f);
    const float light = 0.21f + crest * 0.57f + 0.29f * frost + 0.27f * chip - 0.23f * ripple;
    auto color = Blend(p.Base * 0.81f, p.Accent, light - 0.26f);
    const float u = 8.0f * x;
    const float v = 7.0f * y;
    const int i = int(u);
    const int j = int(v);
    const float size = ValueLatticeHash(i, j, p.Seed);
    const float dx = Fract(u) - 0.37f - ValueLatticeHash(i, j, p.Seed + 1) * 0.26f;
    const float dy = Fract(v) - 0.37f - ValueLatticeHash(i, j, p.Seed + 2) * 0.26f;
    const float distance = std::sqrt(dx * dx + dy * dy) / (0.12f + size * 0.27f);
    const float angle = std::atan2(dy, dx) * 3 / std::numbers::pi_v<float> + size * 8;
    const float spoke = std::abs(Fract(angle + 0.5f) - 0.5f) * distance;
    const float fork = std::abs(spoke * 1.4f - distance + 0.41f);
    const float crystal = SmoothStep(0.096f, 0.017f, std::min(spoke, fork)) * SmoothStep(1, 0.77f, distance);
    return Blend(color, p.Accent, crystal * crest + SmoothStep(0.81f, 0.93f, chip));
}

// Model the snow cap as a continuous overhang. Its lower edge casts a colored
// shadow on the berries, leaving the exposed skins warm even in the shade.
Vector3 WinterFruit(const Surface& p, float x, float y)
{
    const float fleck = ValueNoise2D(x * 114, y * 135, p.Seed + 4);
    const float frost = ValueNoise2D(x * 53, y * 39, p.Seed + 5);
    const float brush = Drag(x + y * 0.63f, y, p.Seed);
    const float twig = x + 0.81f * y + 0.033f * std::sin(y * 13);
    const auto wood = Blend(p.Base * 0.44f, p.Moss, 0.43f + brush + 0.32f * Band(twig * 5, 0.17f));
    auto color = Blend(wood, p.Sun, Band(twig * 2.3f, 0.13f) * 0.51f);
    for (int i = 0; i < 13; ++i)
    {
        const int row = i / 5;
        const float u = 0.09f + (i % 5) * 0.205f + (row == 2 ? 0.18f : row * 0.07f);
        const float v = 0.73f - row * 0.16f + 0.058f * std::cos(i * 2.41f);
        const float r = 0.09f + 0.038f * ValueLatticeHash(i, 2, p.Seed);
        const float dx = (x - u) / r;
        const float dy = (y - v) / r;
        const float rr = dx * dx + dy * dy;
        if (rr > 1.42f)
            continue;
        const float z = std::sqrt(std::max(0.0f, 1 - rr));
        const float light = 0.74f * z - 0.48f * dx - 0.38f * dy + brush * 0.23f;
        const auto skin = Blend(p.Base * 0.44f, p.Accent, light);
        const float flash = SmoothStep(0.87f, 1.05f, light + 0.22f * (fleck - 0.49f));
        const float a = dx + 0.27f * std::sin(i * 2.37f);
        const float b = dy - 0.59f;
        const float star = 0.13f + 0.072f * std::sin(5 * std::atan2(b, a) + i);
        const auto fruit = Blend(Blend(skin, p.Sun, flash * 0.69f), p.Moss * 0.49f,
                                 SmoothStep(star + 0.028f, star, std::sqrt(a * a + b * b)));
        color = Blend(color * (0.62f + 0.38f * SmoothStep(1, 1.42f, rr)), fruit, SmoothStep(1, 0.965f, rr));
    }
    const float curve = 0.28f + 0.45f * (x - 0.39f) * (x - 0.39f) + 0.041f * std::sin(12 * x + 1.9f);
    const float crest = y - curve + 0.063f * (frost - 0.5f) + 0.064f * (fleck - 0.5f);
    const float height = 0.109f + 0.074f * std::cos(x * 11 - 3.5f);
    const float edge = std::abs(crest) - height;
    const auto snow = Blend(p.Sun * 0.69f, p.Sun, 0.48f - 3.7f * crest + 0.33f * fleck + 0.16f * frost);
    return Blend(color * (1 - 0.51f * SmoothStep(0.059f, 0.0f, edge)), snow, SmoothStep(0.012f, -0.003f, edge));
}

GeneratedMip SurfaceStudy(const VegetationPaint& paint, Study study, int habitat, uint32_t seed, int resolution, bool pixel)
{
    const auto pigment = [&paint](uint32_t color) {
        const auto c = ColorHSV::FromARGB(0xff000000u | paint.Tint(color)).ToSRGB();
        return Vector3{c.r, c.g, c.b};
    };
    const auto sun = habitat == 4 ? 0xfff8ff : habitat == 7 ? 0xcdfff8 : habitat == 8 || habitat == 2 ? 0xfff6dd : 0xffd18c;
    const Surface p{pigment(study.Base), pigment(study.Accent), pigment(sun),
                    pigment(habitat == 4 ? 0x59272e : 0xa6b92e), seed, habitat, study.Slot};
    GeneratedMip image;
    image.Width = image.Height = static_cast<uint32_t>(resolution);
    image.Data.resize(resolution * resolution * 4);
    for (int y = 0; y < resolution; ++y)
        for (int x = 0; x < resolution; ++x)
        {
            const float u = (x + 0.5f) / resolution;
            const float v = (y + 0.5f) / resolution;
            const auto ink = study.Subject == Motif::Snow ? SnowStudy(p, u, v) :
                             study.Subject == Motif::Fruit ? WinterFruit(p, u, v) :
                             study.Subject == Motif::Bark ? WoodStudy(p, u, v) :
                             study.Subject == Motif::Rings ? RingStudy(p, u, v) : CapStudy(p, u, v);
            auto* rgba = image.Data.data() + (y * resolution + x) * 4;
            for (int i = 0; i < 3; ++i)
            {
                const float value = Clamp01(ink[i]);
                rgba[i] = static_cast<uint8_t>(255 * (pixel ? std::round(value * 8) / 8 : value) + 0.5f);
            }
            rgba[3] = 255;
        }
    return image;
}

void Grain(PlantBuilder& b, Study study)
{
    const bool bamboo = study.Subject == Motif::Bamboo;
    const Paint paint = bamboo ? Paint::Stem : study.Subject == Motif::Birch ? Paint::Birch : Paint::Cactus;
    for (int i = -1; i < 2; ++i)
    {
        const float x = i * 0.48f;
        const float z = i * i * 0.18f;
        b.Stem({{x-0.18f,-1,z}, {x,0,z}, {x+0.07f,1,z}}, 0.33f, 0.26f, study.Base, paint, 28);
        if (bamboo)
        {
            for (float height : {-0.33f, 0.31f})
            {
                const Vector3 base{x + height * 0.14f, height + 0.15f * i, z};
                b.Oval(base, {0.337f,0.065f,0.343f}, study.Accent, Paint::Stem, 33);
                b.Oval(base + Vector3{0,0.019f,0}, {0.344f,0.027f,0.351f}, 0xffe994, Paint::Stem, 33);
            }
        }
        else if (study.Subject == Motif::Cactus)
        {
            for (int j = -2; j < 3; ++j)
            {
                const float y = j * 0.32f + (i % 2) * 0.13f;
                const Vector3 center{x + y * 0.14f,y,z - 0.32f};
                b.Oval(center, {0.059f,0.061f,0.054f}, 0xdc8531, Paint::Fruit, 11);
                for (int k = 0; k < 8; ++k)
                {
                    const float a = k * 0.7854f + 0.21f * i;
                    const float span = b.Random(0.086f, 0.155f);
                    const Vector3 tip = center + Vector3{std::cos(a),std::sin(a),-0.31f} * span;
                    b.Stem({center, tip}, 0.017f, 0.0004f, k % 2 ? 0xfdd04c : 0xffed87, Paint::Stem, 7);
                }
            }
        }
    }
}

// A curved midrib supports pairs of pinnae. The cloud fern carries a
// second rank of rounded leaflets along each side of its lateral ribs.
void Sprig(PlantBuilder& b, Study study, int habitat)
{
    const bool fern = habitat == 1;
    const bool winter = habitat == 4;
    const bool grass = habitat == 9 && study.Slot == 4;
    if (habitat == 3)
    {
        for (int i = 0; i < 9; ++i)
        {
            const float x = 0.21f * i - 1.53f;
            const float z = 0.34f - 0.1f * i;
            const Vector3 base{x,-0.79f,z}, tip{x + 1.19f,0.68f,z};
            b.Leaf(base, tip, 0.159f, i == 5 ? study.Accent : study.Base, Paint::Grass, 0.37f);
            b.Leaf(base, tip + Vector3{0,0,-0.084f}, 0.036f, 0xffe965, Paint::Grass, 0.37f);
        }
        return;
    }
    const int count = fern ? 12 : grass ? 46 : 17;
    for (int k = 0; k < 4; ++k)
    {
        const float y = k == 3 ? 0.03f : (k - 1) * 0.54f - 0.08f;
        const float z = 0.19f - k * 0.15f;
        const float slope = k == 3 ? 0.49f : b.Random(0.32f, 0.68f);
        const auto node = [&](float t) {
            const float arc = (fern ? 0.43f : 0.21f) * t * (1 - t);
            return Vector3{0.65f - 1.35f * t, y + slope * (1 - 2 * t) + arc,z};
        };
        std::vector<Vector3> rib;
        for (int i = 0; i <= count; ++i)
        {
            const float t = (i + b.Random(-0.19f,0.19f)) / count;
            const auto base = node(t);
            rib.push_back(base);
            for (float sign : {-1.0f,1.0f})
            {
                const float length = b.Random(0.83f,1.16f) * (fern ? 0.39f : grass ? 0.17f : 0.257f);
                const float sweep = grass ? 1.41f : habitat == 8 ? 0.84f : 0.23f;
                const float wind = sweep + 0.15f * std::sin(t * 11) + b.Random(-0.16f,0.16f);
                const auto tip = base + Vector3{-0.67f - sign * 0.48f - wind,
                                               sign * 0.82f - slope - 0.59f * wind,-0.09f} * length;
                const bool golden = k == 3 && sign > 0 && t > 0.44f;
                const auto tone = winter ? (golden && i % 2 ? 0xa39a43 : study.Base)
                                         : golden || i % 9 == 0 ? study.Accent : study.Base;
                if (fern && k == 3)
                {
                    const auto bend = (tip + base) * 0.5f + Vector3{0,0.049f,-0.014f};
                    b.Stem({base,bend,tip}, 0.009f, 0.002f, 0xe7ee55, Paint::Stem, 6);
                    for (int j = 1; j < 9; ++j)
                    {
                        const float u = j / 9.0f;
                        const auto root = base + (tip-base) * u + Vector3{0,0.196f,-0.056f} * (u * (1-u));
                        const Vector3 side{tip.y-base.y,base.x-tip.x,0};
                        for (float direction : {-1.0f,1.0f})
                            b.Leaf(root, root + (tip-base) * 0.16f + side * (direction * (0.18f - u * 0.09f)),
                                   0.019f, tone, Paint::Petal, 0.009f);
                    }
                }
                else
                {
                    const bool rounded = habitat == 9 && !grass;
                    if (habitat == 8 || grass)
                    {
                        b.Stem({base, tip}, 0.009f, 0.001f, tone, Paint::Stem, 6);
                        for (int j = 0; j < 6; ++j)
                        {
                            const auto from = base + (tip - base) * (0.12f * j);
                            const auto to = from + (tip - base) * 0.42f + Vector3{0, j % 2 ? 0.061f : -0.044f,-0.021f};
                            b.Leaf(from, to, grass ? 0.006f : 0.019f, tone, Paint::Petal);
                        }
                    }
                    else
                        b.Leaf(base, tip, length * (rounded ? 0.151f : 0.111f), tone, Paint::Petal,
                               0.08f * length, 0.28f * sign);
                }
            }
        }
        if (winter)
        {
            // A continuous mantle follows each bent twig. Irregular lobes
            // and small ice grains gather at the hanging lower edge.
            for (int i = 0; i < 36; ++i)
            {
                const float t = i / 35.0f;
                const auto crest = node(t) + Vector3{-0.06f,0.043f,-0.164f};
                const float r = 0.095f + 0.019f * std::sin(t * 21 + k * 5) + b.Random(-0.009f,0.012f);
                b.Oval(crest, {r,r,r * 0.91f}, 0xf6f2ff, Paint::Snow, 13);
                for (int j = 0; j < 8; ++j)
                {
                    const auto flake = crest + Vector3{b.Random(-0.01f,0.066f), -0.78f * r,-0.54f * r};
                    b.Oval(flake, {0.011f,0.014f,0.011f}, 0xe4eeff, Paint::Snow, 6);
                }
            }
        }
        b.Stem(rib, 0.013f, 0.004f, fern ? 0xc3ca41 : 0xac6737, Paint::Stem, 5);
    }
}

void Dew(PlantBuilder& b, Vector3 center, float radius)
{
    b.Oval(center, {radius, radius * 0.89f, radius}, 0x779438, Paint::Fruit, 18);
    b.Oval(center + Vector3{-0.28f,0.31f,-0.93f} * radius,
           Vector3{0.22f,0.15f,0.09f} * radius, 0xfffeed, Paint::Snow, 8);
}

// Small shoots curve downhill from overlapping banks. Their stems are inside
// the cushion and the tips fan out from a raised crest into the next shadow.
void Moss(PlantBuilder& b, Study study, int habitat)
{
    if (habitat == 0)
    {
        // A creeping colony has an uneven front. Offset each new center
        // along the slope and tilt the rosette out of the parent mat.
        for (int bank = -4; bank <= 4; ++bank)
        {
            const float phase = b.Random(0, 6.28f);
            for (int i = -4; i <= 4; ++i)
            {
                const float x = 0.155f * i + b.Random(-0.047f, 0.047f);
                const float curve = phase + 5.2f * x;
                const float y = bank * 0.142f + 0.21f * x + 0.039f * std::sin(curve) + b.Random(-0.027f, 0.027f);
                const float z = 0.105f * bank + 0.024f * std::cos(curve) + b.Random(-0.019f, 0.019f);
                const float r = b.Random(0.151f, 0.223f);
                const float lean = -0.42f - 0.51f * std::cos(curve);
                const float ridge = std::sin(12 * y - 5 * x + 0.5f * std::cos(curve));
                const auto light = ridge > 0.35f ? 0xf6fa34 : ridge < -0.44f ? 0x8c9e10 : 0xc9d31a;
                const Vector3 face{0.37f * std::cos(curve), b.Random(0.58f, 1.21f), -1};
                b.MossCushion({x, y, z}, {1.23f * r, 0.84f * r, r}, lean, 0x425508, light, face);
            }
        }
        return;
    }
    const bool wet = habitat == 1;
    const bool star = habitat == 6;
    for (int row = -2; row <= 2; ++row)
    {
        for (int col = -3; col <= 3; ++col)
        {
            const float x = col * 0.2f + b.Random(-0.066f, 0.063f);
            const float y = row * 0.237f + x * 0.39f + b.Random(-0.059f, 0.053f);
            const float z = b.Random(-0.039f,0.044f) + y * 0.25f;
            const float arc = b.Random(0.13f,0.191f);
            const Vector3 center{x,y,z};
            b.Oval(center, {arc * 1.32f,arc,arc * 0.76f}, study.Base, Paint::Moss, 11);
            if (wet)
            {
                const auto cup = center + Vector3{0,0,-0.14f};
                for (int i = 0; i < 11; ++i)
                {
                    const float angle = i * 0.5712f;
                    const auto tip = cup + Vector3{std::cos(angle),std::sin(angle) * 0.79f,-0.14f} * arc;
                    b.Leaf(cup, tip, arc * 0.37f, i % 3 ? study.Accent : study.Base, Paint::Petal, 0.019f);
                }
                if ((row + col) % 3 == 0)
                    Dew(b, cup + Vector3{0,0.033f,-0.076f}, arc * 0.29f);
                continue;
            }
            for (int i = 0; i < 18; ++i)
            {
                const float a = i * 2.39996f;
                const float r = std::sqrt((i + 0.5f) / 18);
                const float side = r * std::cos(a);
                const float rise = r * std::sin(a);
                const auto hub = center + Vector3{side,rise,-0.78f + 0.25f * r * r} * arc;
                const auto light = rise > -0.07f ? study.Accent : study.Base;
                if (star)
                {
                    for (int j = 0; j < 7; ++j)
                    {
                        const float angle = j * 0.8976f + a;
                        const auto tip = hub + Vector3{std::cos(angle), std::sin(angle), -0.35f} * (arc * 0.51f);
                        b.Leaf(hub, tip, arc * 0.091f, light, Paint::Pine, arc * 0.19f);
                    }
                }
                else
                    MossTuft(b, hub, arc * b.Random(0.44f,0.92f), -0.81f + 0.59f * side, study.Base, light);
            }
        }
    }
    if (habitat == 5)
    {
        for (int i = 0; i < 3; ++i)
        {
            const Vector3 from{i * 0.46f - 0.48f, i == 1 ? 0.08f : 0.31f * (i - 1), -0.47f};
            b.Leaf(from, from + Vector3{0.19f,0.13f,-0.04f}, 0.061f, 0xffb3c4, Paint::Petal);
        }
    }
}

void Leaves(PlantBuilder& b, Study study, int habitat)
{
    const bool oak = habitat == 0 && study.Slot == 0;
    const bool maple = habitat == 0 && study.Slot == 2;
    const bool olive = habitat == 8 && study.Slot == 2;
    const bool clover = habitat == 6;
    for (int i = 0; i < 10; ++i)
    {
        const float a = i * 2.399963f;
        const Vector3 center{0.63f * std::cos(a), 0.63f * std::sin(a), 0.23f - 0.041f * i};
        const Vector3 tip = center + Vector3{std::cos(a + 2.52f), std::sin(a + 2.52f), -0.052f} * 0.72f;
        const uint32_t color = i % 4 == 3 ? study.Accent : study.Base;
        b.Leaf(center, tip, olive ? 0.109f : 0.233f, color, Paint::Leaf, 0.053f, b.Random(-0.21f, 0.24f));
    }
    if (oak)
    {
        const Vector3 base{0.155f,0.231f,-0.43f};
        b.Stem({base, {0.46f,0.664f,-0.34f}}, 0.011f, 0.018f, 0x7e632b, Paint::Stem, 8);
        b.Leaf({-0.085f,0.58f,-0.66f}, {-0.424f,0.206f,-0.69f}, 0.195f, 0xe7d92d, Paint::Leaf, 0.009f);
        b.Leaf(base, {0.515f,0.164f,-0.47f}, 0.13f, 0x9ca728, Paint::Leaf);
        b.Leaf(base, {0.417f,-0.128f,-0.54f}, 0.185f, 0xb5b925, Paint::Leaf, 0.013f);
        b.Leaf(base, {-0.283f,-0.369f,-0.57f}, 0.268f, 0xd7d335, Paint::Leaf, 0.011f);
        return;
    }
    if (habitat == 1 && study.Slot == 8)
    {
        const Vector3 petiole{-0.67f,-0.65f,-0.51f};
        const Vector3 tip{0.73f,0.65f,-0.52f};
        for (int i = 0; i < 10; ++i)
        {
            const float t = (i + 1) / 12.0f;
            const auto node = petiole + (tip - petiole) * t;
            for (float sign : {-1.0f,1.0f})
            {
                const float length = b.Random(0.57f,0.79f);
                const auto end = node + Vector3{0.62f + sign,-sign + 0.53f,-0.14f} * length;
                b.Leaf(node, end, 0.097f, i % 3 ? study.Accent : study.Base, Paint::Leaf, 0.08f, 0.34f * sign);
            }
        }
        b.Stem({petiole, tip}, 0.056f, 0.013f, 0x9aca55, Paint::Stem, 11);
        return;
    }
    if (habitat == 1 && study.Slot == 5)
    {
        for (int i = 0; i < 7; ++i)
        {
            const float shift = i * 0.26f - 0.86f;
            const Vector3 base{-0.65f,shift - 0.51f,-0.24f - 0.14f * i};
            const auto tip = base + Vector3{1.53f,1.32f,-0.22f};
            b.Leaf(base, tip, 0.22f, i % 3 ? study.Base : study.Accent, Paint::Leaf, 0.23f);
            for (int j = 0; j < 5; ++j)
            {
                const float t = b.Random(0.21f, 0.72f);
                const auto drop = base + (tip - base) * t + Vector3{0,0.92f * t * (1 - t),-0.09f};
                const float size = b.Random(0.013f, 0.045f);
                b.Oval(drop, {size,size,size}, 0xe59a57, Paint::Fruit, 14);
                b.Oval(drop + Vector3{-0.22f,0.26f,-0.96f} * size, Vector3{0.32f,0.32f,0.22f} * size, 0xfffee2, Paint::Fruit, 8);
            }
        }
        return;
    }
    if (habitat == 9 || habitat == 10)
    {
        const bool palm = habitat == 9;
        const Vector3 hub = palm ? Vector3{0.36f,-0.26f,-0.42f} : Vector3{0.08f,0.18f,-0.42f};
        for (int i = 0; i < 32; ++i)
        {
            const float a = palm ? 1.24f + 0.079f * i : i * 0.19635f;
            const auto tip = hub + Vector3{std::cos(a),std::sin(a),-0.09f} * (palm ? 1.51f : 0.84f);
            b.Leaf(hub, tip, palm ? 0.076f : 0.164f, palm && i % 4 == 0 ? study.Accent : study.Base,
                   palm ? Paint::Grass : Paint::Petal, 0.045f, palm ? 0.16f : 0.019f);
            if (i % 2 == 0)
                b.Stem({hub, (hub + tip) * 0.5f + Vector3{0,0.045f,-0.036f}, tip}, 0.008f, 0.001f,
                       0xf0df78, Paint::Stem, 6);
        }
        if (!palm)
            for (int i = 0; i < 8; ++i)
                Dew(b, {b.Random(-0.49f,-0.11f),b.Random(-0.21f,0.26f),-0.58f}, b.Random(0.013f,0.037f));
        return;
    }
    if ((habitat == 8 && !olive) || habitat == 2)
    {
        const bool agave = habitat == 2;
        for (int i = 0; i < 8; ++i)
        {
            const float x = i * 0.32f - 1.63f;
            const Vector3 start{x,-0.69f,0.18f-0.125f*i};
            const auto tip = start + Vector3{0.86f,b.Random(0.98f,1.52f),-0.13f};
            b.Leaf(start, tip, agave ? 0.24f : 0.135f, study.Base, Paint::Grass, 0.17f);
            if (!agave)
            {
                b.Leaf(tip-(tip-start)*0.27f + Vector3{0,0.12f,-0.061f}, tip,
                       0.071f, 0xee5664, Paint::Petal, 0.028f);
                continue;
            }
            const auto ridge = start + Vector3{-0.18f,0.12f,-0.098f};
            b.Stem({ridge,(ridge+tip)*0.5f + Vector3{0,0.21f,-0.05f},tip}, 0.041f,0.009f,0xffe6a3,Paint::Stem,9);
            for (int j = 1; j < 8; ++j)
            {
                const float t = j * 0.118f;
                const auto tooth = ridge + (tip-ridge)*t + Vector3{0,0.84f,-0.20f} * (t*(1-t));
                b.Stem({tooth,tooth+Vector3{-0.042f,0.068f,-0.026f}},0.016f,0.001f,0xc34017,Paint::Stem,6);
            }
        }
        return;
    }
    if (clover)
    {
        const Vector3 hub{0.02f,-0.047f,-0.39f};
        for (int i = 0; i < 3; ++i)
        {
            const float a = i * 2.0944f - 1.63f;
            const Vector3 axis{std::cos(a),std::sin(a),-0.09f};
            const Vector3 side{-axis.y,axis.x,0};
            for (float sign : {-1.0f,1.0f})
                b.Leaf(hub, hub + axis * 0.48f + side * (0.123f * sign), 0.151f,
                       study.Accent, Paint::Petal, 0.013f);
            b.Stem({hub, hub + axis * 0.37f + Vector3{0,0,-0.052f}}, 0.009f, 0.002f, 0xdadd53, Paint::Stem, 7);
        }
        return;
    }
    const Vector3 base{0.233f,0.296f,-0.36f};
    const int count = maple ? 7 : 3;
    for (int i = 0; i < count; ++i)
    {
        const float a = maple ? (i - 3) * 0.67f : (i - count / 2) * 1.43f;
        const float length = maple ? 0.91f - 0.13f * std::abs(i - 3) : 0.939f;
        const float width = maple ? 0.147f : olive ? 0.097f : 0.217f;
        const auto tip = base + Vector3{-std::cos(a + 0.75f), -std::sin(a + 0.75f), -0.043f} * length;
        const uint32_t color = i == count / 2 || maple ? study.Accent : study.Base;
        b.Leaf(base, tip, width, color, Paint::Leaf, 0.013f, 0.08f * std::sin(a));
        const auto crest = (tip + base) * 0.5f + Vector3{0,0.013f,-0.41f * width};
        b.Stem({base, crest, tip}, 0.0061f, 0.0007f, maple ? 0xffcf54 : 0xf0df78, Paint::Stem, 7, 0.21f);
    }
    if (olive)
        for (float x : {-0.11f, 0.13f})
            b.Oval({x, -0.12f, -0.57f}, {0.102f,0.137f,0.093f}, 0x4d2947, Paint::Fruit, 18);
    if (habitat == 4)
    {
        // A broken fringe of ice follows both margins of the foreground leaf.
        const Vector3 tip{-0.45f,-0.34f,-0.41f};
        for (int i = 0; i < 82; ++i)
        {
            const float t = (i + 1) / 83.0f;
            const float width = std::pow(t * (1-t) * 4, 0.78f) * (1.23f - 0.46f*t) * 0.217f;
            for (float sign : {-1.0f,1.0f})
            {
                const auto edge = base + (tip-base)*t + Vector3{0.68f,-0.73f,0} * (width*sign);
                const auto spot = edge + Vector3{b.Random(-0.012f,0.012f),0.012f,-0.038f};
                const float size = b.Random(0.005f,0.014f);
                b.Oval(spot,{size,size,size},0xffeffa,Paint::Snow,6);
            }
        }
    }
}

// Show the characteristic structure of the fruit or seed head instead of
// filling every study with the same cluster of berries.
void FruitStudy(PlantBuilder& b, Study study, int habitat)
{
    if (habitat == 8)
    {
        const Vector3 fork{0.03f,0.44f,0.07f};
        for (int i = 0; i < 12; ++i)
        {
            const float a = i * 2.39996f;
            const Vector3 heel{0.67f * std::cos(a),0.67f * std::sin(a),0.35f - 0.03f * i};
            b.Leaf(heel, heel * 0.12f, 0.21f, i % 3 ? 0x536927 : 0x899635, Paint::Leaf, 0.045f);
        }
        b.Stem({fork, {0.15f,0.72f,0.18f}}, 0.021f, 0.032f, 0x935221);
        for (int i = 0; i < 2; ++i)
        {
            const auto c = i ? Vector3{0.196f,0.048f,-0.23f} : Vector3{-0.135f,-0.159f,-0.12f};
            const auto color = i ? study.Base : study.Accent;
            const float size = i ? 0.174f : 0.155f;
            b.Stem({fork, {c.x,0.35f,c.z}, c}, 0.018f, 0.009f, 0xb48b35, Paint::Stem, 9);
            b.Oval(c, {size,size,size}, color, Paint::Fruit, 29);
            // Sink the small drupelets into the skin, allowing neighbors to overlap.
            for (int j = 0; j < 263; ++j)
            {
                const float t = (j + 0.5f) / 263;
                const float radius = std::sqrt(1 - t * t);
                const Vector3 n{radius * std::cos(j * 2.4f), radius * std::sin(j * 2.4f), -t};
                const float r = size * b.Random(0.089f,0.124f);
                b.Oval(c + n * (size - r * 0.42f), {r,r,r}, color, Paint::Fruit, 8);
            }
        }
        for (int i = 0; i < 4; ++i)
        {
            const Vector3 bud{-0.39f + 0.069f * i,0.126f + 0.058f * i,-0.22f};
            b.Stem({fork, bud}, 0.009f, 0.005f, 0xc49b38, Paint::Stem, 6);
            b.Oval(bud, {0.042f,0.064f,0.04f}, 0xffedb5, Paint::Petal, 13);
        }
        return;
    }
    if (habitat == 10)
    {
        for (int i = 0; i < 6; ++i)
        {
            const float x = 0.35f * (i % 3 - 1) + (i < 3 ? 0.19f : -0.02f);
            const float y = (i < 3 ? -0.22f : 0.28f) + b.Random(-0.15f, 0.14f);
            const Vector3 center{x, y, -0.08f * i};
            b.Stem({center, center + Vector3{-0.05f,0.31f,0}, center + Vector3{0.12f,0.79f,0}},
                   0.006f, 0.017f, 0x7d6134, Paint::Bark, 7);
            b.Oval(center, {0.146f,0.208f,0.145f}, study.Accent, Paint::Fruit, 22);
            for (int rib = -2; rib <= 2; ++rib)
            {
                const float a = 0.73f * rib;
                const Vector3 bow{0.15f * std::sin(a), 0,-0.15f * std::cos(a)};
                const Vector3 top{0.025f, 0.24f, 0};
                b.Stem({center + top, center + bow * 0.7f + top * 0.53f, center + bow,
                        center + bow * 0.77f - top * 0.59f, center - top}, 0.012f, 0.003f, study.Base, Paint::Stem, 8);
            }
        }
        return;
    }
    for (int i = 0; i < 16; ++i)
    {
        const float turn = i * 2.399963f;
        const float r = 0.73f - 0.045f * i;
        const Vector3 center{r * std::cos(turn), r * std::sin(turn), -0.042f * i};
        if (habitat == 7)
        {
            const Vector3 root = center + Vector3{-0.36f, -0.63f, 0.16f};
            b.Stem({root, root + Vector3{0.27f,0.25f,0}, center}, 0.036f, 0.016f, 0xf6d8a1, Paint::Stem, 9);
            const float size = b.Random(0.055f, 0.121f);
            b.Oval(center, {size,size * 1.24f,size}, study.Base, Paint::Fruit, 21);
            b.Oval(center + Vector3{-0.02f,0.03f,-size}, {0.028f,0.036f,0.017f}, 0xfffbc3, Paint::Fruit);
            continue;
        }
        const float size = b.Random(0.169f, 0.24f);
        b.Oval(center, {size,size,size}, i % 3 ? study.Base : study.Accent, Paint::Fruit, 24);
        const Vector3 face = center + Vector3{0,0.044f,-size};
        for (int j = 0; j < 9; ++j)
        {
            const float a = j * 0.69813f;
            const Vector3 n{std::cos(a),std::sin(a),0};
            b.Stem({face, center + n * (size * 0.62f) + Vector3{0,0,-0.78f * size}, center + n * size},
                   0.011f, 0.004f, study.Accent, Paint::Stem, 6);
        }
        b.Oval(face, {0.024f,0.028f,0.022f}, 0x692811, Paint::Bark, 10);
    }
}

// Each fork starts inside its parent. Short fork lengths make the flattened
// tips of the lichen, while the coral grows longer curved stems with bulbs.
void ForkStudy(PlantBuilder& b, Study study, Vector3 root, float angle, float length, int depth, bool coral)
{
    const float bend = b.Random(-0.49f,0.49f);
    const auto mid = root + Vector3{std::sin(angle),std::cos(angle),-0.09f} * (length * 0.53f);
    const auto end = mid + Vector3{std::sin(angle + bend),std::cos(angle + bend),0.03f} * (length * 0.47f);
    const float width = length * (coral ? 0.149f : 0.19f);
    const auto color = coral || depth > 1 ? study.Base : study.Accent;
    b.Stem({root,mid,end}, width, width * 0.72f, color, Paint::Stem, 12);
    if (depth == 0)
    {
        const float r = coral ? b.Random(0.029f,0.041f) : width * 0.87f;
        b.Oval(end, {r,r,r}, study.Accent, Paint::Petal, 15);
        if (coral)
            b.Oval(end + Vector3{-0.24f,0.32f,-0.87f} * r, Vector3{0.29f,0.26f,0.13f} * r, 0xfff9cd, Paint::Snow);
        return;
    }
    const float next = angle * 0.59f + 0.52f * bend;
    const float spread = coral ? 0.54f : 0.73f;
    ForkStudy(b, study, end, next - spread, length * b.Random(0.59f,0.78f), depth - 1, coral);
    ForkStudy(b, study, end, next + spread, length * b.Random(0.63f,0.86f), depth - 1, coral);
}

void BranchStudy(PlantBuilder& b, Study study, int habitat)
{
    if (habitat == 10)
    {
        const Vector3 heart{0.12f, 0.23f, -0.45f};
        const auto foot = heart + Vector3{-0.41f,-1.03f,0.14f};
        b.Leaf(foot, heart + Vector3{0.13f,0.39f,0.07f}, 0.21f, 0x779343, Paint::Leaf, 0.071f);
        b.Oval(heart + Vector3{0,0,0.106f}, {0.219f,0.29f,0.101f}, study.Base, Paint::Leaf, 24);
        for (int i = 0; i < 116; ++i)
        {
            const float angle = 2.399963f * i;
            const float radius = std::sqrt((i + 1.0f) / 116);
            const Vector3 ray{0.64f * radius * std::sin(angle), 0.85f * radius * std::cos(angle), 0};
            const auto tip = heart + ray + Vector3{0.067f,-0.06f,-0.06f * radius};
            b.Stem({heart + ray * 0.37f, heart + ray * 0.69f, tip}, 0.011f, 0.005f, study.Accent, Paint::Stem, 7);
            b.Oval(tip, {0.021f,0.028f,0.019f}, 0xffc777, Paint::Fruit);
            b.Oval(tip + Vector3{-0.006f,0.009f,-0.019f}, {0.009f,0.011f,0.008f}, 0xfffddb, Paint::Fruit);
        }
        return;
    }
    if (habitat == 3)
    {
        for (int i = 0; i < 17; ++i)
        {
            const float length = b.Random(0.067f,0.11f);
            const float lean = b.Random(0.24f,0.66f);
            Vector3 node{-0.72f + i % 8 * 0.131f, b.Random(-0.86f,-0.64f), 0.39f - i * 0.057f};
            const int count = i < 8 ? 12 : 7 + i % 4;
            for (int j = 0; j < count; ++j)
            {
                const auto tip = node + Vector3{lean + 0.13f * std::sin(i + j * 0.81f),1,-0.18f} * length;
                const auto color = j + 1 == count ? study.Accent : j + 2 == count ? 0xc49537 : study.Base;
                b.Stem({node,tip}, 0.042f, 0.056f, color, Paint::Petal, 15);
                b.Oval(tip, {0.056f,0.072f,0.056f}, color, Paint::Petal, 16);
                node = tip;
            }
        }
        return;
    }
    const bool coral = habitat == 7;
    const int count = coral ? 3 : 7;
    for (int i = 0; i < count; ++i)
    {
        const auto foot = Vector3{(i - count / 2) * (coral ? 0.44f : 0.25f),-0.64f,0.51f - i * 0.19f};
        const float angle = coral ? 0.47f : b.Random(-0.46f,0.46f);
        ForkStudy(b, study, foot, angle, b.Random(0.31f,0.47f), coral ? 3 : 5, coral);
    }
    if (!coral)
        for (int i = 0; i < 28; ++i)
        {
            const float x = b.Random(-0.34f,0.48f);
            const Vector3 crest{x,-0.44f + 0.31f * x + b.Random(-0.059f,0.072f),-1.09f};
            b.Oval(crest, {0.131f,0.109f,0.12f}, 0x7f8012, Paint::Moss);
            for (int j = 0; j < 11; ++j)
            {
                const auto from = crest + Vector3{0.081f * std::sin(j * 2.4f),0.063f * std::cos(j * 2.4f),-0.117f};
                MossTuft(b, from, 0.069f, b.Random(-0.97f,0.52f), 0x898619, 0xe7d649);
            }
        }
}

void CherryBlossoms(PlantBuilder& b, Study study)
{
    b.Stem({{-0.57f,-0.65f,0.22f},{0.12f,0.12f,0.23f},{0.69f,0.49f,0.24f}}, 0.082f, 0.017f, 0x6a2c2e);
    for (int i = 0; i < 6; ++i)
    {
        const Vector3 base{0.12f,0.08f,0.12f};
        const Vector3 end{b.Random(0.35f,0.64f),b.Random(-0.014f,0.54f),0};
        b.Leaf(base, end, 0.071f, i % 2 ? 0x83a020 : 0xec5878, Paint::Petal);
    }
    for (int i = 0; i < 8; ++i)
    {
        const float a = i * 2.39996f;
        const float r = i == 7 ? 0.0f : 0.62f - 0.048f * i;
        const Vector3 hub{r * std::cos(a),0.11f + r * std::sin(a),0.13f - 0.079f * i};
        const auto color = i % 3 && i != 7 ? study.Base : study.Accent;
        for (int j = 0; j < 5; ++j)
        {
            const float angle = a + j * 1.256637f;
            const auto tip = hub + Vector3{std::cos(angle),std::sin(angle),-0.21f} * b.Random(0.24f,0.32f);
            b.Leaf(hub, tip, 0.121f, color, Paint::Petal, 0.017f, 0.16f);
            b.Leaf(hub, hub + (tip - hub) * 0.41f + Vector3{0,0,-0.045f}, 0.046f, 0xff748c, Paint::Petal);
        }
        for (int j = 0; j < 13; ++j)
        {
            const float angle = j * 2.39996f;
            const auto end = hub + Vector3{0.122f * std::cos(angle),0.089f * std::sin(angle) + 0.061f,-0.14f};
            b.Stem({hub,end}, 0.003f, 0.001f, 0xff9a5d, Paint::Stem, 6);
            b.Oval(end, {0.008f,0.009f,0.007f}, 0xffc42b, Paint::Fruit, 7);
        }
    }
}

void Petals(PlantBuilder& b, Study study, int habitat)
{
    if (study.Subject == Motif::Flower)
    {
        // The tubular blossoms share a branch. The two large open flowers
        // each have a single throat with a projecting cluster of stamens.
        const bool tubes = habitat == 1;
        if (habitat == 5)
            return CherryBlossoms(b, study);
        const Vector3 hub = tubes ? Vector3{0.34f,0.037f,-0.24f} :
                            habitat == 2 ? Vector3{0.24f,-0.22f,-0.27f} : Vector3{-0.086f,-0.18f,-0.27f};
        const int count = tubes ? 8 : 5;
        for (int i = 0; i < count; ++i)
        {
            const float angle = tubes ? 0.7f + 0.49f*i : 1.256637f * i + 0.14f;
            const Vector3 axis{std::cos(angle),std::sin(angle),-0.21f};
            const Vector3 across{-axis.y,axis.x,0};
            const auto tip = hub + axis * (tubes ? b.Random(0.39f,0.69f) : 1.03f);
            if (tubes)
            {
                const auto lip = tip + axis*0.072f;
                b.Stem({hub,(tip+hub)*0.5f + across*0.054f,tip},0.029f,0.086f,study.Base,Paint::Petal,14);
                b.Oval(lip, {0.061f,0.073f,0.044f},0xba3014,Paint::Petal,15);
                for (int j = -1; j <= 1; ++j)
                {
                    const auto end = lip + axis*b.Random(0.088f,0.18f) + across*(j*0.051f);
                    b.Stem({tip,end},0.008f,0.005f,0xffc127,Paint::Stem,6);
                    b.Oval(end,{0.018f,0.022f,0.021f},0xffdb2d,Paint::Fruit,9);
                }
            }
            else
            {
                const float width = 0.54f;
                b.Leaf(hub,tip,width,i%2 ? study.Accent : study.Base,Paint::Petal,0.061f,0.12f);
                b.Leaf(hub,hub+(tip-hub)*0.38f+Vector3{0,0,-0.15f},width*0.39f,
                       habitat == 3 ? 0xc92219 : 0xff9a53, Paint::Petal);
            }
        }
        if (tubes)
            return;
        const auto tip = hub + Vector3{habitat == 2 ? -0.21f : 0.26f,0.49f,-0.37f};
        b.Stem({hub,tip},0.026f,0.008f,0xf4932f,Paint::Stem,11);
        for (int j = 0; j < 19; ++j)
        {
            const float a = j * 2.39996f;
            const auto from = hub + (tip-hub)*b.Random(0.62f,0.98f);
            const auto end = from + Vector3{0.093f*std::cos(a),0.087f*std::sin(a),-0.038f};
            b.Stem({from,end},0.005f,0.002f,0xfca027,Paint::Stem,6);
            b.Oval(end,{0.018f,0.022f,0.018f},j%4 || habitat!=3 ? 0xffc32e : 0xe22311,Paint::Fruit,8);
        }
        return;
    }
    for (int i = 0; i < 17; ++i)
    {
        const float a = i * 2.399963f;
        const float r = 0.69f - float(i) * 0.037f;
        const Vector3 center{r * std::cos(a), r * std::sin(a), -0.035f * i};
        const auto color = i % 3 ? study.Base : study.Accent;
        if (study.Subject == Motif::Stone)
        {
            b.Crag(center, {0.38f, 0.35f, 0.27f}, study.Base, 0.08f, 0.63f);
            for (int j = 0; j < 11; ++j)
            {
                const auto spot = center + Vector3{b.Random(-0.15f,0.15f),b.Random(0,0.23f),-0.31f};
                b.Flower(spot, b.Random(0.044f,0.099f), j % 3 ? 0xf19a23 : study.Accent, 7, 0xc36a12);
            }
        }
        else
        {
            const bool flowers = habitat != 10;
            const Vector3 tip = center + Vector3{0.15f, -0.48f, -0.03f};
            if (!flowers)
            {
                for (int fiber = 0; fiber < 6; ++fiber)
                {
                    std::vector<Vector3> strand;
                    for (int j = 0; j <= 15; ++j)
                    {
                        const float t = j / 15.0f;
                        const float side = std::sin(i + fiber + t * 11) * 0.044f + 0.037f * fiber;
                        strand.push_back(center + Vector3{side, 0.59f - t * 1.32f, -0.22f * t});
                    }
                    b.Stem(strand, 0.021f, 0.003f, fiber % 3 ? color : study.Accent, Paint::Stem, 7);
                }
                continue;
            }
            b.Stem({center, tip}, 0.012f, 0.004f, 0xbd7824, Paint::Stem, 9);
            for (int j = 0; j < 8; ++j)
            {
                const auto base = center + (tip - center) * (j / 8.0f);
                const float sign = j % 2 ? 1.0f : -1.0f;
                const auto end = base + Vector3{sign * 0.14f, -0.16f,-0.09f};
                if (habitat == 9)
                {
                    b.Stem({base, (base + end) * 0.5f, end}, 0.027f, 0.071f, color, Paint::Petal, 15);
                    b.Oval(end, {0.061f,0.038f,0.052f}, 0x9b240d, Paint::Petal, 15);
                    for (int n = -1; n <= 1; ++n)
                    {
                        const auto stamen = end + Vector3{0.036f * sign + 0.019f * n,-0.061f,-0.039f};
                        b.Stem({end,stamen}, 0.006f, 0.004f, 0xffd030, Paint::Stem, 6);
                        b.Oval(stamen, {0.009f,0.013f,0.008f}, 0xffd345, Paint::Fruit, 6);
                    }
                }
                else
                {
                    const float taper = 1 - 0.079f * j;
                    b.Leaf(base, base + (end - base) * taper, 0.081f * taper,
                           j % 3 ? color : study.Accent, Paint::Petal);
                }
            }
        }
    }
}
}

GeneratedMip PaintStudy(const nlohmann::json& recipe, int index, bool pixel)
{
    auto j = recipe;
    const int habitat = SpecimenHabitat(j["specimen"].get<int>());
    const auto study = kStudies[habitat][index];
    const int specimen = SpecimenIndex(habitat, study.Slot);
    j["specimen"] = specimen;
    j["size"] = 1;
    j["shape"] = 1;
    // Macro studies need enough leaf rows to carry continuous veins at page scale.
    j["detail"] = 1.0;
    GeneratedAsset asset;
    const VegetationPaint paint(j);
    const int resolution = pixel ? j["pixels"].get<int>() : 512;
    const auto finish = [&](GeneratedMip image) {
        if (!j.contains("style") || j["influence"] == 0)
            BalanceStudy(image, habitat * 6 + index, pixel);
        else if (!pixel)
            EmphasizeStrokes(image);
        return image;
    };
    if (study.Subject == Motif::Bark || study.Subject == Motif::Cap || study.Subject == Motif::Rings ||
        study.Subject == Motif::Snow || (habitat == 4 && study.Subject == Motif::Fruit))
        return finish(SurfaceStudy(paint, study, habitat, j.at("seed").get<uint32_t>(), resolution, pixel));
    PlantBuilder builder(asset, paint, j);
    builder.Oval({0,0,1.3f}, {1.5f,1.5f,0.3f}, study.Base, Paint::Moss, 16);
    switch (study.Subject)
    {
        case Motif::Birch:
        case Motif::Bamboo:
        case Motif::Cactus:
            Grain(builder, study);
            break;
        case Motif::Moss:
            Moss(builder, study, habitat);
            break;
        case Motif::Leaf:
            Leaves(builder, study, habitat);
            break;
        case Motif::Needle:
            Sprig(builder, study, habitat);
            break;
        case Motif::Gills:
            for (int i = -15; i <= 15; ++i)
            {
                const float t = i / 15.0f;
                const bool violet = habitat == 10;
                const float depth = -0.037f * std::sin(t * 5) + builder.Random(-0.019f,0.019f);
                const Vector3 joint = violet ? Vector3{0.12f,0.66f,0} : Vector3{-0.41f,-0.65f,0};
                const Vector3 turn = violet ? Vector3{0.06f + t * 0.39f,0.43f,depth}
                                             : Vector3{-0.32f + t * 0.27f,-0.32f - t * 0.13f,depth};
                const Vector3 flare = violet ? Vector3{-0.07f + t * 0.78f,-0.07f + 0.16f * t * t,depth}
                                              : Vector3{-0.03f + t * 0.57f,0.14f - t * 0.38f,depth};
                const Vector3 lip = violet ? Vector3{-0.19f + t * 1.15f,-0.76f + 0.34f * t * t,0}
                                            : Vector3{0.25f + t * 1.09f,0.91f - t * 0.77f,0};
                builder.Stem({joint, turn, flare, lip}, 0.017f, 0.067f, i % 4 ? study.Accent : study.Base, Paint::Stem, 12);
                if (i % 3)
                {
                    const auto ridge = Vector3{0,0.018f,-0.04f};
                    builder.Stem({turn + ridge, flare + ridge, lip + ridge * 1.6f},
                                 0.002f, 0.007f, study.Base, Paint::Stem, 6);
                }
            }
            break;
        case Motif::Fruit:
            FruitStudy(builder, study, habitat);
            break;
        case Motif::Coral:
            BranchStudy(builder, study, habitat);
            break;
        default:
            Petals(builder, study, habitat);
            break;
    }
    FinishPlant(asset, -1, 1);
    PlantIllustration illustration(asset, resolution, pixel, specimen);
    illustration.FrameStudy(resolution);
    GeneratedTextureSet surfaces;
    paint.Generate(surfaces, pixel, &asset);
    illustration.PaintLayers(asset, surfaces.Albedo);
    return finish(illustration.Composite());
}
}
