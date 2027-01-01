#include "PlantIllustration.h"
#include "ConceptColor.h"
#include "VegetationPaint.h"
#include "Assets/TextureCook.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::ProcThreeTree
{
namespace
{
using Mathematics::Vector3;
constexpr float kTilt = 0.18f;
constexpr int kLayers = 4;
constexpr int kStemLayer = 1;

float ScreenHeight(const Vertex& v)
{
    // Flatten the projection at the ground plane so the buttress roots share the baseline.
    const float h = std::max(0.0f, v.Position[1]);
    const float tilt = std::lerp(0.04f, kTilt, h / (h + 0.22f * std::abs(v.Position[2]) + 0.0001f));
    return v.Position[1] + tilt * v.Position[2];
}

uint8_t Pigment(float value, bool pixel)
{
    value = std::clamp(value, 0.0f, 1.0f);
    if (pixel)
        value = std::round(value * 8) * 0.125f;
    return static_cast<uint8_t>(value * 255 + 0.5f);
}

float Value(ColorSRGB c)
{
    return 0.3f * c.r + 0.6f * c.g + 0.1f * c.b;
}

Vector3 Brush(const GeneratedMip& image, float u, float v)
{
    const float x = u * image.Width - 0.5f, y = v * image.Height - 0.5f;
    const int left = std::clamp(int(x), 0, int(image.Width) - 2);
    const int top = std::clamp(int(y), 0, int(image.Height) - 2);
    const auto* a = &image.Data[4 * (top * image.Width + left)];
    const auto* b = a + 4 * image.Width;
    Vector3 rgb;
    for (int k = 0; k < 3; ++k)
        rgb[k] = std::lerp(std::lerp(float(a[k]), float(a[k + 4]), x - left),
                           std::lerp(float(b[k]), float(b[k + 4]), x - left), y - top) / 255;
    return rgb;
}

ColorSRGB Lit(Vector3 base, Vector3 texel, Vector3 normal, float level, bool gnarled)
{
    const Vector3 view{0, kTilt, -1};
    if (Vector3::Dot(normal, view) < 0)
        normal = normal * -1;
    const float sun = Vector3::Dot(normal, {-0.53f, 0.72f, -0.44f});
    const float light = std::clamp(0.52f + 0.51f * sun, 0.0f, 1.0f);
    const float wash = 0.7f * light + 0.30f * std::round(light * 5) / 5;
    const float brush = 0.59f + 0.61f * wash + level * 0.21f;
    const float rim = std::clamp(1.0f - std::abs(Vector3::Dot(normal, view)), 0.0f, 1.0f);
    const float glint = rim * rim * 0.14f + std::max(0.0f, sun - 0.68f) * 0.31f;
    if (gnarled)
    {
        const float diffuse = 0.76f + 0.39f * wash + level * 0.12f;
        const float sheen = glint * 0.44f;
        return {base.x * texel.x * diffuse + sheen, base.y * texel.y * diffuse + sheen * 0.85f,
                base.z * texel.z * diffuse + sheen * 0.47f};
    }
    return {base.x * texel.x * brush + glint,
            base.y * texel.y * (brush * 0.93f + 0.07f) + glint * 0.84f,
            base.z * texel.z * (0.76f + 0.27f * wash) + glint * 0.45f + 0.09f * (1 - wash)};
}
}

void PaintCanopyLight(GeneratedAsset& asset)
{
    float top = 0.001f;
    for (const auto* mesh : {&asset.Wood, &asset.Foliage})
        for (const auto& v : mesh->Vertices)
            top = std::max(top, v.Position[1]);
    for (auto* mesh : {&asset.Wood, &asset.Foliage})
    {
        const bool wood = mesh == &asset.Wood;
        for (size_t i = 0; i < mesh->Vertices.size(); ++i)
        {
            const auto& v = mesh->Vertices[i];
            auto* color = &mesh->Color0[i * 4];
            const auto ink = ColorLinear{color[0], color[1], color[2]}.ToSRGB();
            const Vector3 normal{v.Normal[0], v.Normal[1], v.Normal[2]};
            const float level = v.Position[1] / top;
            // Keep the key fixed in the tree's local frame as the camera moves.
            // A stepped wash breaks the round specular bands on cylindrical limbs.
            const float key = Vector3::Dot(normal, {-0.53f, 0.72f, -0.44f});
            const float wash = std::round(3 * std::clamp(key, -1.0f, 1.0f)) / 3;
            const auto lit = Lit({ink.r, ink.g, ink.b}, {1, 1, 1}, normal, level, wood);
            const float light = (wood ? 1.06f : 1.015f) + wash * (wood ? 0.135f : 0.094f);
            const float warm = std::max(0.0f, wash);
            const auto pigment = ColorSRGB{lit.r * light + warm * 0.048f,
                                           lit.g * light + warm * 0.024f,
                                           lit.b * (light - warm * 0.093f)}.ToLinear();
            color[0] = pigment.r;
            color[1] = pigment.g;
            color[2] = pigment.b;
        }
    }
}

// Build contrast from existing ridges at two scales. No noise is added to the
// artwork, and a cutout edge never samples the empty space behind the plant.
void EmphasizeStrokes(GeneratedMip& image, float strength)
{
    const int width = int(image.Width);
    const int height = int(image.Height);
    std::vector<uint8_t> value(width * height);
    for (size_t i = 0; i < value.size(); ++i)
    {
        const auto* p = &image.Data[4 * i];
        value[i] = static_cast<uint8_t>((3 * p[0] + 6 * p[1] + p[2]) / 10);
    }
    for (int y = 4; y < height - 4; ++y)
        for (int x = 4; x < width - 4; ++x)
        {
            const int index = y * width + x;
            auto* p = &image.Data[4 * index];
            if (p[3] == 0)
                continue;
            const auto variation = [&](int step) {
                int difference = 0;
                for (int delta : {step, -step, step * width, -step * width})
                {
                    const int sample = index + delta;
                    if (image.Data[sample * 4 + 3] != 0)
                        difference += std::clamp(int(value[index]) - value[sample], -41, 41);
                }
                return difference * 0.25f;
            };
            const float edge = strength * std::clamp(1.14f * variation(1) + 0.56f * variation(4), -26.0f, 26.0f);
            for (int c = 0; c < 3; ++c)
                p[c] = Pigment((p[c] + edge) / 255.0f, false);
        }
}

PlantIllustration::PlantIllustration(const GeneratedAsset& model, int resolution, bool pixel, int specimen)
    : m_Pixel(pixel), m_Specimen(specimen), m_Gnarled(specimen == 0 || specimen == 45 || specimen == 54),
      m_Rule(ConceptFor(specimen))
{
    if (!m_Gnarled && specimen != 48 && !model.MatParams.CustomPalette && specimen >= 0 && specimen < static_cast<int>(kPlantPigments.size()))
        m_Palette = specimen;
    float left = std::numeric_limits<float>::max(), right = -left;
    float bottom = left, top = right;
    for (const auto* mesh : {&model.Wood, &model.Foliage})
    {
        for (const auto& v : mesh->Vertices)
        {
            left = std::min(left, v.Position[0]);
            right = std::max(right, v.Position[0]);
            bottom = std::min(bottom, ScreenHeight(v));
            top = std::max(top, ScreenHeight(v));
        }
    }
    const int padding = pixel ? 2 : 5;
    m_Scale = (resolution - 2 * padding) / std::max({right - left, top - bottom, 0.001f});
    m_Left = left - padding / m_Scale;
    m_Top = top + padding / m_Scale;
    m_Width = std::min(resolution, static_cast<int>(std::ceil((right - left) * m_Scale)) + padding * 2);
    m_Height = std::min(resolution, static_cast<int>(std::ceil((top - bottom) * m_Scale)) + padding * 2);
    m_Samples.resize(m_Width * m_Height * kLayers);
}

void PlantIllustration::FrameStudy(int resolution)
{
    m_Palette = -1;
    m_Gnarled = false;
    m_Left = -0.5f;
    m_Top = 0.5f;
    m_Scale = float(resolution);
    m_Width = m_Height = resolution;
    m_Samples.assign(resolution * resolution * kLayers, {});
}

Vector3 PlantIllustration::Project(const Vertex& vertex) const
{
    return {(vertex.Position[0] - m_Left) * m_Scale, (m_Top - ScreenHeight(vertex)) * m_Scale,
            (vertex.Position[2] - kTilt * vertex.Position[1]) * m_Scale};
}

size_t PlantIllustration::Offset(int layer, int x, int y) const
{
    return ((y + (layer / 2) * m_Height) * 2 + layer % 2) * m_Width + x;
}

void PlantIllustration::Draw(const Mesh& mesh, bool wood, const GeneratedTexture& surfaces)
{
    const bool colored = !surfaces.Mips.empty();
    // One phase per procedural element. Keep both sides of each part together when the layers move.
    std::vector<int> layers(mesh.Vertices.size(), kStemLayer);
    for (size_t first = 0; !wood && first < mesh.Vertices.size();)
    {
        const float phase = mesh.TexCoords1[first * 2 + 1];
        size_t end = first;
        float depth = 0;
        while (end < mesh.Vertices.size() && mesh.TexCoords1[end * 2 + 1] == phase)
            depth += mesh.Vertices[end++].Position[2];
        depth /= static_cast<float>(end - first);
        const int layer = depth > 0.0f ? 0 : (depth * m_Scale < -0.09f * m_Width ? 3 : 2);
        std::fill(layers.begin() + first, layers.begin() + end, layer);
        first = end;
    }
    std::vector<Vector3> tints;
    if (colored)
    {
        tints.reserve(mesh.Vertices.size());
        for (size_t i = 0; i < mesh.Color0.size(); i += 4)
        {
            const auto c = ColorLinear{mesh.Color0[i], mesh.Color0[i + 1], mesh.Color0[i + 2]}.ToSRGB();
            tints.emplace_back(c.r, c.g, c.b);
        }
    }
    for (size_t face = 0; face < mesh.Indices.size(); face += 3)
    {
        const auto* indices = &mesh.Indices[face];
        const auto& a = mesh.Vertices[indices[0]];
        const auto& b = mesh.Vertices[indices[1]];
        const auto& c = mesh.Vertices[indices[2]];
        const auto origin = Project(a);
        const auto ab = Project(b) - origin;
        const auto ac = Project(c) - origin;
        const float det = ab.x * ac.y - ab.y * ac.x;
        if (std::abs(det) < 0.00001f)
            continue;
        // Match the footprint of a fragment to the brush scale. Preserve
        // small veins at grazing angles and stay within the atlas gutter.
        const auto level = [&](const float* aUV, const float* bUV, const float* cUV) {
            const float area = (bUV[0] - aUV[0]) * (cUV[1] - aUV[1]) - (bUV[1] - aUV[1]) * (cUV[0] - aUV[0]);
            float footprint = std::abs(area / det) * surfaces.Width * surfaces.Height;
            size_t lod = 0;
            while (footprint > 3 && lod + 1 < surfaces.Mips.size() && surfaces.Mips[lod + 1].Width >= 128)
            {
                footprint *= 0.25f;
                ++lod;
            }
            return lod;
        };
        const size_t mip = level(a.TexCoords, b.TexCoords, c.TexCoords);
        size_t parentMip = mip;
        if (wood && colored && (mesh.Color0[4 * indices[0] + 3] < 1 || mesh.Color0[4 * indices[1] + 3] < 1 ||
                                 mesh.Color0[4 * indices[2] + 3] < 1))
            parentMip = level(&mesh.TexCoords1[2 * indices[0]], &mesh.TexCoords1[2 * indices[1]], &mesh.TexCoords1[2 * indices[2]]);
        // A grazing triangle can have tiny projected area along only one
        // axis. Filter the extra brush detail by the longest UV derivative,
        // independently on the two charts of a branch collar.
        const auto brushWeight = [&](float du, float dv, float eu, float ev) {
            const float ux = du * ac.y - eu * ab.y;
            const float uy = eu * ab.x - du * ac.x;
            const float vx = dv * ac.y - ev * ab.y;
            const float vy = ev * ab.x - dv * ac.x;
            const float width = (m_Specimen == 54 ? 420.0f : 270.0f) / (0.24f * det);
            return 1 / (1 + width * width * std::max(ux * ux + uy * uy, vx * vx + vy * vy));
        };
        float grainWeight = 1, parentWeight = 1;
        if (wood && colored && !m_Pixel && mip == 0 && m_Gnarled)
        {
            grainWeight = brushWeight(b.TexCoords[0] - a.TexCoords[0], b.TexCoords[1] - a.TexCoords[1],
                                      c.TexCoords[0] - a.TexCoords[0], c.TexCoords[1] - a.TexCoords[1]);
            const auto* p = &mesh.TexCoords1[2 * indices[0]];
            const auto* q = &mesh.TexCoords1[2 * indices[1]];
            const auto* r = &mesh.TexCoords1[2 * indices[2]];
            parentWeight = brushWeight(q[0] - p[0], q[1] - p[1], r[0] - p[0], r[1] - p[1]);
        }
        const int minX = std::max(0, int(origin.x + std::min({0.f, ab.x, ac.x})));
        const int minY = std::max(0, int(origin.y + std::min({0.f, ab.y, ac.y})));
        const int maxX = std::min(m_Width - 1, int(origin.x + std::max({0.f, ab.x, ac.x})));
        const int maxY = std::min(m_Height - 1, int(origin.y + std::max({0.f, ab.y, ac.y})));
        for (int y = minY; y <= maxY; ++y)
        {
            const float dy = y + 0.5f - origin.y;
            for (int x = minX; x <= maxX; ++x)
            {
                const float dx = x + 0.5f - origin.x;
                const float s = (dx * ac.y - dy * ac.x) / det;
                const float t = (dy * ab.x - dx * ab.y) / det;
                if (s < -1e-5f || t < -1e-5f || s + t > 1.00001f)
                    continue;
                auto& sample = m_Samples[Offset(layers[indices[0]], x, y)];
                const float depth = origin.z + s * ab.z + t * ac.z;
                if (sample.Depth < depth)
                    continue;
                sample.Depth = depth;
                const float r = 1 - s - t;
                sample.Flex = mesh.TexCoords1[indices[0] * 2] * r + mesh.TexCoords1[indices[1] * 2] * s +
                              mesh.TexCoords1[indices[2] * 2] * t;
                sample.Phase = mesh.TexCoords1[indices[0] * 2 + 1];
                if (!colored)
                    continue;
                Vector3 n;
                for (int k = 0; k < 3; ++k)
                    n[k] = r * a.Normal[k] + s * b.Normal[k] + t * c.Normal[k];
                const float u = a.TexCoords[0] * r + b.TexCoords[0] * s + c.TexCoords[0] * t;
                const float v = a.TexCoords[1] * r + b.TexCoords[1] * s + c.TexCoords[1] * t;
                const auto base = tints[indices[0]] * r + tints[indices[1]] * s + tints[indices[2]] * t;
                const auto surface = static_cast<Paint>(int(u * 4) + int(v * 4) * 4);
                const auto& paint = surfaces.Mips[mip];
                auto pigment = Brush(paint, u, v);
                float blend = 0, parentU = 0, parentV = 0;
                if (wood && surface == Paint::Bark)
                {
                    const auto channel = [&](const auto& data, int stride, int k) {
                        return data[indices[0] * stride + k] * r + data[indices[1] * stride + k] * s +
                               data[indices[2] * stride + k] * t;
                    };
                    const float weight = 1 - channel(mesh.Color0, 4, 3);
                    if (weight > 0.05f)
                    {
                        parentU = channel(mesh.TexCoords1, 2, 0);
                        parentV = channel(mesh.TexCoords1, 2, 1);
                        blend = weight * weight * (3 - 2 * weight);
                        pigment = pigment * (1 - blend) + Brush(surfaces.Mips[parentMip], parentU, parentV) * blend;
                    }
                }
                sample.Color = Lit(base, pigment, n.NormalizeOr({0,0,-1}), 1.0f - float(y) / m_Height, m_Gnarled);
                if (wood && surface == Paint::Bark && !m_Pixel && mip == 0)
                {
                    // A narrow cut can be smaller than one atlas texel on the
                    // trunk. Draw the final strokes at the illustration scale,
                    // in the same UV frame so they follow the wood through bends.
                    const auto strokes = [&](float xUV, float yUV) {
                        const float across = (4 * xUV - 0.02f) / 0.96f;
                        const float along = (4 * yUV - 0.02f) / 0.96f;
                        const auto seed = static_cast<uint32_t>(m_Specimen + 1) * 157;
                        float mark = BarkStrokes(across - 0.22f * along, along * 1.46f, 1, seed);
                        mark += 0.72f * BarkStrokes(2 * across + 0.063f * along, 2.71f * along, 1, seed + 17);
                        if (m_Specimen == 45 || m_Specimen == 54)
                        {
                            // Shear the small chips away from the long fibers. The
                            // older cherry has short, wider flakes than the redwood.
                            const float slope = m_Specimen == 45 ? 0.34f : 0.14f;
                            const float tooth = BarkStrokes(2 * across - slope * along, 4.3f * along, 1, seed + 3);
                            const float plate = BarkStrokes(across + slope * along, 2.67f * along, 1, seed + 13);
                            // Leave fine, dry trails along the edges of a lit
                            // plate. A flared sequoia covers more ground per turn.
                            const float scale = m_Specimen == 45 ? 5.0f : 8.0f;
                            const float bristle = BarkStrokes(scale * across + slope * along, 6.1f * along, 1, seed + 21);
                            const float pressure = std::clamp(0.74f + 0.86f * plate + 0.68f * tooth, 0.23f, 1.24f);
                            mark = 0.28f * mark + 0.77f * plate + 0.53f * tooth + 1.46f * pressure * bristle;
                        }
                        return mark;
                    };
                    float mark = grainWeight * strokes(u, v);
                    if (blend > 0)
                        mark = std::lerp(mark, parentWeight * strokes(parentU, parentV), blend);
                    sample.Color.r *= 1 + 0.43f * mark;
                    sample.Color.g *= 1 + 0.42f * mark;
                    sample.Color.b *= 1 + 0.36f * mark;
                }
                if (m_Gnarled && surface == Paint::Bark)
                {
                    // Warm reflected light collects on the exposed ridges.
                    // Preserve the occlusion beneath the lower lip.
                    const float sun = std::clamp((Value(sample.Color) - 0.34f) * 0.93f, 0.0f, 0.35f);
                    sample.Color.r *= 1 + sun * 0.66f;
                    sample.Color.g *= 1 + sun * 0.45f;
                    sample.Color.b *= 1 + sun * 0.23f;
                }
                if (surface == Paint::Stone && (m_Specimen == 6 || m_Specimen == 99) && !m_Pixel && mip == 0)
                {
                    const float cut = StoneStrokes((4 * u - 3.02f) / 0.96f, (4 * v - 1.02f) / 0.96f, m_Specimen);
                    const float lit = std::max(cut, 0.0f);
                    sample.Color.r = sample.Color.r * (1 + 0.42f * cut) + 0.15f * lit;
                    sample.Color.g = sample.Color.g * (1 + 0.38f * cut) + 0.12f * lit;
                    sample.Color.b = sample.Color.b * (1 + 0.35f * cut) + 0.073f * lit;
                }
                if (surface == Paint::Moss)
                {
                    if (m_Specimen == 6 || m_Specimen == 99)
                    {
                        // Thin sprays inherit the bank's light. A grazing blade
                        // should not flash white when it turns away from the viewer.
                        const float wash = 1.07f + 0.19f * n.y - 0.089f * n.x;
                        sample.Color = {base.x * pigment.x * wash, base.y * pigment.y * wash,
                                        base.z * pigment.z * wash};
                    }
                    else
                    {
                        sample.Color.r *= 0.93f;
                        sample.Color.g *= 0.96f;
                    }
                }
                if (surface == Paint::Gills)
                {
                    // Thin folds transmit the cap color even where the dome hides the sun.
                    sample.Color.r += base.x * 0.24f;
                    sample.Color.g += base.y * 0.14f;
                    sample.Color.b += base.z * 0.08f;
                }
            }
        }
    }
}

void PlantIllustration::Shade()
{
    const int stride = m_Width * 2;
    const int reach = std::max(2, m_Height / 55);
    // The cushion already carries the shadow of its overhang. Use a
    // softer penumbra inside the nap than along the outside silhouette.
    const bool cushion = !m_Pixel && (m_Specimen == 6 || m_Specimen == 99);
    std::vector<float> depths(m_Width * m_Height, 1e20f);
    for (int y = 0; y < m_Height; ++y)
    {
        for (int x = 0; x < m_Width; ++x)
        {
            auto& depth = depths[y * m_Width + x];
            for (int layer = 0; layer < kLayers; ++layer)
            {
                auto& sample = m_Samples[Offset(layer,x,y)];
                if (sample.Depth > depth + 0.5f)
                    sample.Depth = 1e20f;
                depth = std::min(depth, sample.Depth);
            }
        }
    }
    if (m_Atlas.Data.empty())
        return;

    // Calibrate the visible silhouette, excluding paper and hidden portions of the other layers.
    std::array<int, 256> histogram{};
    int count = 0;
    for (int y = 0; y < m_Height; ++y)
        for (int x = 0; x < m_Width; ++x)
            for (int layer = kLayers - 1; layer >= 0; --layer)
            {
                const auto& sample = m_Samples[Offset(layer, x, y)];
                if (sample.Depth < 1e19f)
                {
                    ++histogram[Pigment(Value(sample.Color), false)];
                    ++count;
                    break;
                }
            }

    const auto percentile = [&](int percent) {
        int accum = 0;
        for (int i = 0; i < 256; ++i)
        {
            accum += histogram[i];
            if (accum * 100 >= count * percent)
                return i / 255.0f;
        }
        return 1.0f;
    };
    const float mid = percentile(50);
    const float low = std::min(mid - 0.045f, percentile(5));
    const float high = std::max(mid + 0.045f, percentile(95));
    const auto tone = [&](float value) {
        const float delta = value - mid;
        const float slope = value < mid ? (m_Rule.Midtone - m_Rule.Shadow) / (mid - low) :
                                         (m_Rule.Highlight - m_Rule.Midtone) / (high - mid);
        const float mapped = (m_Rule.Midtone + delta * std::clamp(slope, 128.0f, 450.0f)) / 255;
        return std::clamp(std::lerp(value, mapped, m_Gnarled || m_Specimen == 48 ? 0.19f : 0.72f) / std::max(value, 0.025f), 0.61f, 1.48f);
    };
    for (int layer = 0; layer < kLayers; ++layer)
    {
        for (int y = 1; y < m_Height - 1; ++y)
        {
            for (int x = 1; x < m_Width - 1; ++x)
            {
                const size_t index = Offset(layer, x, y);
                const Sample& sample = m_Samples[index];
                if (sample.Depth > 1e19f)
                    continue;
                const auto& c = sample.Color;
                float shade = 1;
                // Cast a soft stroke below overhanging branches and at the base of overlapping leaves.
                for (int distance : {1, reach, reach * 3})
                {
                    if (y < distance || x < distance)
                        continue;
                    const int sx = x - distance;
                    const int sy = y - distance;
                    if (m_Pixel)
                    {
                        if (depths[sy * m_Width + sx] + distance * 1.1f < sample.Depth)
                            shade *= distance == 1 ? 0.77f : 0.91f;
                        continue;
                    }
                    // Integrate a soft penumbra instead of stamping a second hard
                    // outline onto every folded leaf and mushroom gill.
                    float occlusion = 0;
                    const int spread = std::min({sx, sy, distance, 1 + distance / 3});
                    for (int tap = -2; tap <= 2; ++tap)
                    {
                        const int delta = tap * spread / 2;
                        const float depth = depths[(sy - delta) * m_Width + sx + delta];
                        const float separation = (sample.Depth - depth) / distance;
                        const float weight = std::clamp((separation - 0.65f) * 0.64f, 0.0f, 1.0f);
                        occlusion += weight * weight * (3 - 2 * weight);
                    }
                    const float contact = cushion ? 0.006f : 0.033f;
                    shade *= 1 - occlusion * (distance == 1 ? contact : 0.014f);
                }
                const bool edge = m_Samples[index + 1].Depth > 1e19f || m_Samples[index + stride].Depth > 1e19f;
                if (edge)
                    shade *= m_Pixel ? 0.57f : 0.78f;
                const float light = tone(Value(c));
                // Trace just the upper, light-facing lip of overlapping forms. A broken
                // warm edge against the cool occlusion describes individual brush strokes.
                const float above = m_Samples[index - stride].Depth;
                const float left = m_Samples[index - 1].Depth;
                const float neighbor = std::max(above, left);
                // Folded bark already carries a lit edge in its pigment.
                // A depth jump across the same trunk is an internal crease,
                // not an exposed silhouette catching a second line of light.
                const bool crease = m_Gnarled && layer == kStemLayer && neighbor < 1e19f;
                const float catchLight = crease ? 0 : std::clamp((neighbor - sample.Depth - 2) * 0.16f, 0.0f, 1.0f);
                const float rim = catchLight * (0.024f + 0.135f * Value(c)) * shade * (cushion && !edge ? 0.22f : 1);
                const ColorSRGB color{c.r * light * shade + rim, c.g * light * shade + rim * 0.76f,
                                      c.b * light * shade + (1 - shade) * (m_Gnarled ? 0.03f : 0.12f) + rim * 0.32f};
                auto* out = &m_Atlas.Data[index * 4];
                out[0] = Pigment(color.r, false);
                out[1] = Pigment(color.g, false);
                out[2] = Pigment(color.b, false);
                out[3] = 255;
            }
        }
    }
    BalanceLight();
}

void PlantIllustration::BalanceLight()
{
    if (m_Palette < 0 && !m_Pixel)
        return;

    // Measure the visible surface, then apply the same light to all four layers
    // so swaying leaves never reveal a differently graded branch.
    const auto visible = [&](const auto& visit) {
        for (int y = 0; y < m_Height; ++y)
            for (int x = 0; x < m_Width; ++x)
                for (int layer = kLayers - 1; layer >= 0; --layer)
                {
                    const auto* p = &m_Atlas.Data[Offset(layer, x, y) * 4];
                    if (!p[3])
                        continue;
                    visit(x, y, p);
                    break;
                }
    };
    const bool canopy = HasRigidTrunk(m_Specimen);
    ColorBalance balance;
    RegionalLight light(m_Width, m_Height);
    if (m_Palette >= 0)
    {
        visible([&](int, int, const uint8_t* p) { balance.Measure(p); });
        balance.Fit(kPlantPigments[m_Palette]);
        visible([&](int x, int y, const uint8_t* p) { light.Measure(x, y, p, balance); });
        light.Fit(kPlantLight[m_Palette]);
    }
    for (int y = 0; y < m_Height; ++y)
        for (int x = 0; x < m_Width; ++x)
        {
            const auto offset = light.Sample(x, y);
            for (int layer = 0; layer < kLayers; ++layer)
            {
                auto* p = &m_Atlas.Data[Offset(layer, x, y) * 4];
                if (!p[3])
                    continue;
                // Keep reflected moss color out of the neutral stone.
                // The foliage still receives the full regional palette.
                const bool ledge = (m_Specimen == 6 || m_Specimen == 99) && layer == kStemLayer;
                const float weight = RegionalLight::Weight(p);
                const float lightness = 0.3f * offset[0] + 0.6f * offset[1] + 0.1f * offset[2];
                for (int c = 0; c < 3; ++c)
                {
                    const float regional = ledge ? lightness : canopy ? std::lerp(offset[c], lightness, 0.68f) : offset[c];
                    const float tone = balance.Adjusted(p, c, ledge ? 0.18f : canopy ? 0.72f : 0.88f);
                    p[c] = Pigment((tone + weight * regional) / 255.0f, m_Pixel && m_Palette < 0);
                }
            }
        }

    if (m_Palette < 0)
        return;

    // A broad wash can close the gap between shadow and sun. Restore contrast
    // using the visible pigment distribution before quantizing the pixel art.
    ColorBalance finish;
    visible([&](int, int, const uint8_t* p) { finish.Measure(p); });
    finish.Fit(kPlantPigments[m_Palette]);
    for (size_t i = 0; i < m_Atlas.Data.size(); i += 4)
    {
        auto* p = &m_Atlas.Data[i];
        if (p[3])
        {
            const bool ledge = (m_Specimen == 6 || m_Specimen == 99) &&
                               i / 4 / m_Atlas.Width < static_cast<size_t>(m_Height) &&
                               i / 4 % m_Atlas.Width >= static_cast<size_t>(m_Width);
            for (int c = 0; c < 3; ++c)
            {
                const float tone = finish.Adjusted(p, c, ledge ? 0.18f : canopy ? 0.58f : 0.74f);
                // Compensate for lost contrast when reducing the painting to page size.
                const float value = m_Pixel ? tone : (tone - 128) * 1.049f + 124;
                p[c] = Pigment(value / 255.0f, m_Pixel);
            }
        }
    }
    if (!m_Pixel)
        EmphasizeStrokes(m_Atlas, m_Specimen == 6 || m_Specimen == 99 ? 0.14f : 1.27f);
}

void PlantIllustration::PaintLayers(const GeneratedAsset& model, const GeneratedTexture& surfaces)
{
    // A cached atlas still needs the identical per-layer wind weights.
    if (surfaces.Mips.empty())
    {
        Draw(model.Wood, true, {});
        Draw(model.Foliage, false, {});
        Shade();
        return;
    }
    m_Atlas = {uint32_t(2 * m_Width), uint32_t(2 * m_Height), std::vector<uint8_t>(m_Samples.size() * 4)};
    Draw(model.Wood, true, surfaces);
    Draw(model.Foliage, false, surfaces);
    Shade();
}

GeneratedMip PlantIllustration::Composite() const
{
    GeneratedMip result{uint32_t(m_Width), uint32_t(m_Height), std::vector<uint8_t>(m_Width * m_Height * 4)};
    for (int y = 0; y < m_Height; ++y)
    {
        for (int x = 0; x < m_Width; ++x)
        {
            for (int layer = kLayers - 1; layer >= 0; --layer)
            {
                const auto* p = &m_Atlas.Data[Offset(layer,x,y) * 4];
                if (p[3])
                {
                    std::copy_n(p, 4, &result.Data[(y * m_Width + x) * 4]);
                    break;
                }
            }
        }
    }
    return result;
}

bool PlantIllustration::MakeLayers(GeneratedAsset& asset, bool withTexture, float detail, std::string& error)
{
    asset.Wood = {};
    asset.Foliage = {};
    auto& mesh = asset.Foliage;
    mesh.Name = "Layered vegetation";
    // Build horizontal spans directly from the opacity mask. At full detail and in pixel
    // mode every hole survives down to a single texel. Coarser settings join nearby rows
    // conservatively, so fine shoots still have geometry under them.
    struct Span
    {
        int Left;
        int Right;
        bool operator==(const Span&) const = default;
    };
    struct Band
    {
        int Top;
        std::vector<Span> Spans;
    };
    const int step = m_Pixel || detail >= 0.85f ? 1 : detail >= 0.45f ? 2 : 4;
    const int spacing = std::max(3, std::max(m_Width, m_Height) / (4 + int(detail * 22)));
    for (int layer = 0; layer < kLayers; ++layer)
    {
        std::vector<Band> bands;
        for (int y = 0; y < m_Height; y += step)
        {
            Band band{y, {}};
            int start = -1;
            for (int x = 0; x <= m_Width; ++x)
            {
                bool opaque = false;
                if (x < m_Width)
                    for (int j = y; j < std::min(y + step, m_Height); ++j)
                        opaque |= m_Samples[Offset(layer, x, j)].Depth < 1e19f;
                if (opaque && start < 0)
                    start = x;
                if (!opaque && start >= 0)
                {
                    band.Spans.push_back({start,x});
                    start = -1;
                }
            }
            if (m_Pixel)
            {
                // All corners of a run share one row height and texel pitch.
                // Adjacent rows can shift independently without shearing a cell.
                const float pitch = 1 / m_Scale;
                const float height = 1 - (y + 0.5f) / m_Height;
                const float weight = layer == kStemLayer && asset.MatParams.FixedBase ? -1.0f : height;
                for (const auto& span : band.Spans)
                {
                    const auto first = static_cast<uint32_t>(mesh.Vertices.size());
                    for (int row : {y, y + 1})
                        for (int x : {span.Left, span.Right})
                        {
                            auto& point = mesh.Vertices.emplace_back();
                            point.Position[0] = m_Left + x * pitch;
                            point.Position[1] = m_Top - row * pitch;
                            point.Position[2] = (1.5f - layer) * (m_Height * pitch) * 0.002f;
                            point.Normal[2] = -1;
                            point.Tangent[0] = 1;
                            point.TexCoords[0] = (layer % 2 + float(x) / m_Width) * 0.5f;
                            point.TexCoords[1] = (layer / 2 + float(row) / m_Height) * 0.5f;
                            mesh.TexCoords1.insert(mesh.TexCoords1.end(), {weight, pitch});
                        }
                    mesh.Indices.insert(mesh.Indices.end(), {first, first + 1, first + 2, first + 2, first + 1, first + 3});
                }
                continue;
            }
            if (bands.empty() || bands.back().Spans != band.Spans || y - bands.back().Top >= spacing)
                bands.push_back(std::move(band));
        }
        if (m_Pixel)
            continue;
        bands.push_back({m_Height, {}});

        // Stitch each boundary once. Both strips use the very same vertices at a split
        // or a join, keeping the silhouette watertight even as the wind bends it.
        std::vector<uint32_t> top(m_Width + 1), bottom(m_Width + 1);
        constexpr auto kEmpty = std::numeric_limits<uint32_t>::max();
        for (size_t i = 0; i < bands.size(); ++i)
        {
            const int y = bands[i].Top;
            std::fill(bottom.begin(), bottom.end(), kEmpty);
            const auto corner = [&](int x) {
                if (bottom[x] != kEmpty)
                    return;
                bottom[x] = static_cast<uint32_t>(mesh.Vertices.size());
                auto& point = mesh.Vertices.emplace_back();
                point.Position[0] = m_Left + x / m_Scale;
                point.Position[1] = m_Top - y / m_Scale;
                point.Position[2] = (1.5f - layer) * (m_Height / m_Scale) * 0.002f;
                point.Normal[2] = -1;
                point.Tangent[0] = 1;
                point.TexCoords[0] = (layer % 2 + float(x) / m_Width) * 0.5f;
                point.TexCoords[1] = (layer / 2 + float(y) / m_Height) * 0.5f;
                float flex = 0, phase = 0;
                int count = 0;
                for (int b = std::max(0, y - step); b < std::min(y + step, m_Height); ++b)
                    for (int a = std::max(0, x - 1); a < std::min(x + 1, m_Width); ++a)
                    {
                        const auto& sample = m_Samples[Offset(layer, a, b)];
                        if (sample.Depth < 1e19f)
                        {
                            flex += sample.Flex;
                            phase += sample.Phase;
                            ++count;
                        }
                    }
                const float weight = layer == kStemLayer ? (asset.MatParams.FixedBase ? -1.0f : 0.0f) :
                                     (0.12f + flex * 0.48f / std::max(1, count));
                mesh.TexCoords1.insert(mesh.TexCoords1.end(), {weight, layer * 0.25f + phase * 0.23f / std::max(1, count)});
            };
            for (size_t j = i ? i - 1 : 0; j <= i; ++j)
                for (const auto& span : bands[j].Spans)
                {
                    corner(span.Left);
                    for (int x = (span.Left / spacing + 1) * spacing; x < span.Right; x += spacing)
                        corner(x);
                    corner(span.Right);
                }
            if (i)
            {
                for (const auto& span : bands[i - 1].Spans)
                {
                    int a = span.Left, b = span.Left;
                    int nextA = a + 1, nextB = b + 1;
                    while (a < span.Right || b < span.Right)
                    {
                        while (nextA < span.Right && top[nextA] == kEmpty)
                            ++nextA;
                        while (nextB < span.Right && bottom[nextB] == kEmpty)
                            ++nextB;
                        if (nextA <= nextB)
                        {
                            mesh.Indices.insert(mesh.Indices.end(), {top[a],top[nextA],bottom[b]});
                            a = nextA++;
                        }
                        else
                        {
                            mesh.Indices.insert(mesh.Indices.end(), {top[a],bottom[nextB],bottom[b]});
                            b = nextB++;
                        }
                    }
                }
            }
            top.swap(bottom);
        }
    }
    if (!withTexture)
        return true;

    auto& albedo = asset.LeafMaps.Albedo;
    albedo.Name = "layered_vegetation";
    albedo.Width = m_Atlas.Width;
    albedo.Height = m_Atlas.Height;
    albedo.Srgb = true;

    // Filter the illustration as masked sRGB. Stop before a mip footprint can span layers.
    TextureCookSettings settings{};
    settings.Usage = TextureCookUsage::Color;
    settings.PreserveAlphaCoverage = true;
    settings.AlphaCoverageCutoff = asset.MatParams.AlphaCutoff;
    settings.MipLimit = m_Pixel ? 1u : 4u;
    std::vector<TextureCookMipLevel> chain;
    chain.push_back({std::move(m_Atlas.Data), albedo.Width, albedo.Height});
    const auto levels = ComputeTextureCookMipCount(albedo.Width, albedo.Height, settings);
    if (!BuildTextureCookMipChain(chain, levels, false, true, settings, &error))
        return false;
    for (auto& level : chain)
    {
        // Bleed edge pigment without expanding alpha. Bilinear samples at a cut edge
        // should mix two leaf colors, never the default black of an empty texel.
        auto& bytes = level.Bytes;
        for (uint32_t y = 1; y + 1 < level.Height; ++y)
            for (uint32_t x = 1; x + 1 < level.Width; ++x)
            {
                const size_t p = (y * level.Width + x) * 4;
                if (bytes[p + 3])
                    continue;
                uint32_t best = 0;
                for (uint32_t b = y - 1; b <= y + 1; ++b)
                    for (uint32_t a = x - 1; a <= x + 1; ++a)
                    {
                        if ((a < level.Width / 2) != (x < level.Width / 2) ||
                            (b < level.Height / 2) != (y < level.Height / 2))
                            continue;
                        const size_t q = (b * level.Width + a) * 4;
                        if (bytes[q + 3] > best)
                        {
                            best = bytes[q + 3];
                            std::copy_n(&bytes[q], 3, &bytes[p]);
                        }
                    }
            }
        albedo.Mips.push_back({level.Width, level.Height, std::move(bytes)});
    }
    return true;
}
}
