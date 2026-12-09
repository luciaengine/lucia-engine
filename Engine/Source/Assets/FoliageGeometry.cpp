#include "FoliageGeometry.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Geometry.h"

#include "Assets/AssetDecodeCancellation.h"
#include "Assets/AssetDecodeInputFiles.h"
#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Image/Decode.h"
#include "Logger/Logger.h"
#include "Mathematics/Triangulation.h"
#include "Mathematics/Vector2.h"
#include "Types/ParseNumber.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>

#include <meshoptimizer.h>

namespace GameEngine {
namespace {

using Mathematics::Vector2;

constexpr int kMaskResolution = 64;
constexpr int kLeafOutlineResolution = 128;
constexpr size_t kMaxConvertedVertices = 2'000'000;
constexpr size_t kMaxTriangulatedOutlinePoints = 256;
constexpr float kMinimumUVArea = 1.0e-12f;
constexpr float kMaxUVCoordinate = 1024.0f;
constexpr int kMaxTilesPerAxis = 4;

float Cross(Vector2 a, Vector2 b)
{
    return a.x * b.y - a.y * b.x;
}

struct Polygon
{
    // A triangle clipped by a rectangle and two additional half-planes.
    std::array<Vector2, 9> Points{};
    size_t Count = 0;

    void Clip(float x, float y, float offset)
    {
        if (Count == 0)
            return;

        Polygon clipped;
        auto previous = Points[Count - 1];
        float previousDistance = x * previous.x + y * previous.y + offset;
        for (size_t i = 0; i < Count; ++i)
        {
            const Vector2 current = Points[i];
            const float distance = x * current.x + y * current.y + offset;
            if ((distance > 0.0f && previousDistance < 0.0f) ||
                (distance < 0.0f && previousDistance > 0.0f))
            {
                const float weight = previousDistance / (previousDistance - distance);
                clipped.Points[clipped.Count++] = Mathematics::Lerp(previous, current, weight);
            }
            if (distance >= 0.0f)
                clipped.Points[clipped.Count++] = current;
            previous = current;
            previousDistance = distance;
        }
        *this = clipped;
    }
};

float SampleAlpha(const Image::Image8& image, float u, float v)
{
    // Imported materials use the engine's repeat sampler, including where
    // texture filtering reaches across the edge of an atlas tile.
    const float x = u * static_cast<float>(image.Width) - 0.5f;
    const float y = v * static_cast<float>(image.Height) - 0.5f;
    const int ix = static_cast<int>(std::floor(x));
    const int iy = static_cast<int>(std::floor(y));
    const auto alpha = [&image](int column, int row) {
        const int width = static_cast<int>(image.Width);
        const int height = static_cast<int>(image.Height);
        const auto wrappedX = static_cast<size_t>((column + width) % width);
        const auto wrappedY = static_cast<size_t>((row + height) % height);
        return static_cast<float>(image.Pixels[(wrappedY * image.Width + wrappedX) * 4 + 3]);
    };
    const float horizontal = x - static_cast<float>(ix);
    const float vertical = y - static_cast<float>(iy);
    return std::lerp(std::lerp(alpha(ix, iy), alpha(ix + 1, iy), horizontal),
                     std::lerp(alpha(ix, iy + 1), alpha(ix + 1, iy + 1), horizontal), vertical);
}

// Neighboring one-span rows form a convex trapezoid. Combining nearly
// collinear edges avoids subdividing the opaque interior of every leaf.
struct MaskBand
{
    int Begin;
    int End;
    Vector2 Top;
    Vector2 Bottom;

    bool IsTrapezoid() const { return Top.x < Top.y && Bottom.x < Bottom.y; }
};

struct AlphaMask
{
    static constexpr int kStride = kMaskResolution + 2;
    Vector<float> Samples;
    Vector<int> Prefix;
    Vector<MaskBand> Bands;

    AlphaMask(const Image::Image8& image, float threshold)
        : Samples(kStride * kStride), Prefix(kStride * kStride)
    {
        for (int y = 0; y <= kMaskResolution; ++y)
        {
            for (int x = 0; x <= kMaskResolution; ++x)
            {
                const float sample = SampleAlpha(image, ToUV(x), ToUV(y)) - threshold;
                Samples[y * kStride + x] = sample;
                const int upperLeft = y * kStride + x;
                Prefix[upperLeft + kStride + 1] = (sample >= 0.0f ? 1 : 0)
                    + Prefix[upperLeft + kStride] + Prefix[upperLeft + 1] - Prefix[upperLeft];
            }
        }
        BuildBands();
    }

    void BuildBands()
    {
        constexpr float kEdgeTolerance = 1.0f / kMaskResolution;
        std::array<Vector2, kMaskResolution + 1> rows{};
        for (int y = 0; y <= kMaskResolution; ++y)
        {
            int first = 0;
            while (first <= kMaskResolution && At(first, y) < 0.0f)
                ++first;
            if (first > kMaskResolution)
                continue;
            int last = first;
            while (last < kMaskResolution && At(last + 1, y) >= 0.0f)
                ++last;
            // Islands and holes use the cell subdivision below.
            bool multipleSpans = false;
            for (int x = last + 1; x <= kMaskResolution; ++x)
                multipleSpans |= At(x, y) >= 0.0f;
            if (multipleSpans)
                continue;
            const auto crossing = [this, y](int x) {
                const float a = At(x, y);
                const float b = At(x + 1, y);
                return ToUV(x) + ToUV(1) * (a / (a - b));
            };
            rows[y] = {first == 0 ? 0.0f : crossing(first - 1),
                       last == kMaskResolution ? 1.0f : crossing(last)};
        }

        const auto overlaps = [&rows](int a, int b) {
            return rows[a].x < rows[a].y && rows[b].x < rows[b].y &&
                   std::min(rows[a].y, rows[b].y) > std::max(rows[a].x, rows[b].x);
        };
        for (int top = 0; top < kMaskResolution;)
        {
            int end = top + 1;
            if (!overlaps(top, end))
            {
                Bands.push_back({top, end, {}, {}});
                top = end;
                continue;
            }

            while (end < kMaskResolution && overlaps(end, end + 1))
            {
                bool followsEdges = true;
                for (int y = top + 1; followsEdges && y <= end; ++y)
                {
                    const float along = static_cast<float>(y - top) / static_cast<float>(end + 1 - top);
                    const Vector2 expected = rows[top] + (rows[end + 1] - rows[top]) * along;
                    followsEdges = std::abs(expected.x - rows[y].x) <= kEdgeTolerance &&
                                   std::abs(expected.y - rows[y].y) <= kEdgeTolerance;
                }
                if (!followsEdges)
                    break;
                ++end;
            }
            Bands.push_back({top, end, rows[top], rows[end]});
            top = end;
        }
    }

    static float ToUV(int coordinate) { return static_cast<float>(coordinate) / kMaskResolution; }

    int CountInside(int x, int y, int size) const
    {
        const int endX = x + size + 1;
        const int endY = y + size + 1;
        return Prefix[endY * kStride + endX] - Prefix[y * kStride + endX]
             - Prefix[endY * kStride + x] + Prefix[y * kStride + x];
    }

    float At(int x, int y) const { return Samples[y * kStride + x]; }
};

struct LeafOutline
{
    Vector<Vector2> Points;
    Vector<uint32> Indices;
    Vector2 Minimum{1, 1};
    Vector2 Maximum{0, 0};
};

float OutlineArea(const Vector<Vector2>& points)
{
    float area = 0.0f;
    for (size_t index = 0; index < points.size(); ++index)
        area += Cross(points[index], points[(index + 1) % points.size()]);
    return area * 0.5f;
}

void SimplifyOutline(Vector<Vector2>& points, float tolerance)
{
    while (points.size() > 3)
    {
        size_t closest = points.size();
        float best = tolerance * tolerance;
        for (size_t index = 0; index < points.size(); ++index)
        {
            const Vector2 previous = points[(index + points.size() - 1) % points.size()];
            const Vector2 next = points[(index + 1) % points.size()];
            const Vector2 chord = next - previous;
            const Vector2 offset = points[index] - previous;
            const float lengthSquared = Vector2::Dot(chord, chord);
            const float along = Vector2::Dot(offset, chord);
            if (!(along >= 0.0f && along <= lengthSquared && lengthSquared > 0.0f))
                continue;
            const float distance = Cross(chord, offset);
            const float squared = distance * distance / lengthSquared;
            if (squared < best)
            {
                best = squared;
                closest = index;
            }
        }
        if (closest == points.size())
            break;
        points.erase(points.begin() + static_cast<std::ptrdiff_t>(closest));
    }
}

LeafOutline BuildLeafOutline(const Image::Image8& image, float threshold, int resolution)
{
    const auto side = static_cast<uint32>(resolution + 3);
    const float step = 1.0f / static_cast<float>(resolution);
    constexpr uint32 kUnlinked = std::numeric_limits<uint32>::max();
    Vector<float> samples(side * side, -255.0f);
    const float insetU = 0.5f / static_cast<float>(image.Width);
    const float insetV = 0.5f / static_cast<float>(image.Height);
    for (uint32 row = 1; row + 1 < side; ++row)
    {
        for (uint32 column = 1; column + 1 < side; ++column)
        {
            const float u = std::clamp(static_cast<float>(column - 1) * step, insetU, 1.0f - insetU);
            const float v = std::clamp(static_cast<float>(row - 1) * step, insetV, 1.0f - insetV);
            samples[row * side + column] = SampleAlpha(image, u, v) - threshold;
        }
    }

    struct Crossing
    {
        Vector2 Point;
        std::array<uint32, 2> Neighbors{kUnlinked, kUnlinked};
        bool Visited = false;
    };
    Vector<Crossing> crossings;
    FastHashMap<uint64, uint32> edgeIds;
    const auto point = [side, step](uint32 index) {
        return Vector2{static_cast<float>(static_cast<int>(index % side) - 1) * step,
                       static_cast<float>(static_cast<int>(index / side) - 1) * step};
    };
    const auto crossing = [&](uint32 a, uint32 b) {
        if (a > b)
            std::swap(a, b);
        const uint64 key = (static_cast<uint64>(a) << 32u) | b;
        const auto [entry, inserted] = edgeIds.try_emplace(key, static_cast<uint32>(crossings.size()));
        if (inserted)
        {
            const float weight = samples[a] / (samples[a] - samples[b]);
            const Vector2 uv = point(a) + (point(b) - point(a)) * weight;
            crossings.push_back({{Math::Clamp01(uv.x), Math::Clamp01(uv.y)}});
        }
        return entry->second;
    };
    const auto connect = [&](const std::array<uint32, 3>& corners) {
        std::array<uint32, 2> segment{};
        size_t count = 0;
        for (size_t edge = 0; edge < corners.size(); ++edge)
        {
            const uint32 a = corners[edge];
            const uint32 b = corners[(edge + 1) % corners.size()];
            if ((samples[a] >= 0.0f) != (samples[b] >= 0.0f))
                segment[count++] = crossing(a, b);
        }
        if (count == 2)
        {
            for (size_t endpoint = 0; endpoint < 2; ++endpoint)
            {
                auto& neighbors = crossings[segment[endpoint]].Neighbors;
                neighbors[neighbors[0] == kUnlinked ? 0 : 1] = segment[1 - endpoint];
            }
        }
    };
    for (uint32 row = 0; row + 1 < side; ++row)
    {
        for (uint32 column = 0; column + 1 < side; ++column)
        {
            const uint32 corner = row * side + column;
            connect({corner, corner + 1, corner + side + 1});
            connect({corner, corner + side + 1, corner + side});
        }
    }

    LeafOutline outline;
    float largestArea = 0.0f;
    float totalArea = 0.0f;
    for (uint32 index = 0; index < crossings.size(); ++index)
    {
        if (crossings[index].Visited)
            continue;
        Vector<Vector2> loop;
        uint32 previous = kUnlinked;
        uint32 next = index;
        do
        {
            if (next == kUnlinked || crossings[next].Visited)
                return {};
            auto& current = crossings[next];
            current.Visited = true;
            if (loop.empty() || loop.back() != current.Point)
                loop.push_back(current.Point);
            const uint32 neighbor = current.Neighbors[current.Neighbors[0] == previous ? 1 : 0];
            previous = next;
            next = neighbor;
        } while (next != index);
        if (loop.size() > 1 && loop.front() == loop.back())
            loop.pop_back();
        const float area = OutlineArea(loop);
        totalArea += std::abs(area);
        if (std::abs(area) <= largestArea)
            continue;
        largestArea = std::abs(area);
        if (area < 0.0f)
            std::ranges::reverse(loop);
        outline.Points = std::move(loop);
    }

    constexpr float kMinLeafArea = 0.05f;
    constexpr float kMaxOtherCoverage = 0.01f;
    constexpr size_t kMaxRawOutlinePoints = 2048;
    if (largestArea < kMinLeafArea || totalArea - largestArea > largestArea * kMaxOtherCoverage ||
        outline.Points.size() > kMaxRawOutlinePoints)
        return {};

    SimplifyOutline(outline.Points, 0.35f * step);
    if (outline.Points.size() > kMaxTriangulatedOutlinePoints)
        return {};
    for (const Vector2 uv : outline.Points)
    {
        outline.Minimum = {std::min(outline.Minimum.x, uv.x), std::min(outline.Minimum.y, uv.y)};
        outline.Maximum = {std::max(outline.Maximum.x, uv.x), std::max(outline.Maximum.y, uv.y)};
    }
    const Vector2 extent = outline.Maximum - outline.Minimum;
    constexpr float kMaxRectangularCoverage = 0.92f;
    if (largestArea > extent.x * extent.y * kMaxRectangularCoverage)
        return {};

    Vector<uint32> order(outline.Points.size());
    std::iota(order.begin(), order.end(), 0u);
    Mathematics::EarClip(outline.Points, std::move(order), outline.Indices);
    return outline;
}

// Exact position welding also recognizes source edges split by a UV or normal seam.
Vector<bool> FindIsolatedTriangles(const Mesh& mesh)
{
    Vector<uint32> positions(mesh.Vertices.size());
    meshopt_generatePositionRemap(positions.data(), mesh.Vertices.front().Position,
                                  mesh.Vertices.size(), sizeof(Vertex));
    FastHashMap<uint64, size_t> edges;
    Vector<bool> isolated(mesh.Indices.size() / 3, true);
    for (size_t triangle = 0; triangle < isolated.size(); ++triangle)
    {
        for (size_t edge = 0; edge < 3; ++edge)
        {
            const uint32 first = mesh.Indices[triangle * 3 + edge];
            const uint32 second = mesh.Indices[triangle * 3 + (edge + 1) % 3];
            if (first >= positions.size() || second >= positions.size())
                return {};
            const uint32 a = std::min(positions[first], positions[second]);
            const uint32 b = std::max(positions[first], positions[second]);
            const auto [known, inserted] = edges.try_emplace((static_cast<uint64>(a) << 32u) | b, triangle);
            if (!inserted)
            {
                isolated[triangle] = false;
                isolated[known->second] = false;
            }
        }
    }
    return isolated;
}

void AppendInterpolated(Vector<float>& output, const Vector<float>& values, size_t stride,
                        const std::array<uint32, 3>& ids, float u, float v)
{
    if (values.empty())
        return;
    for (size_t i = 0; i < stride; ++i)
    {
        const float base = values[ids[0] * stride + i];
        output.push_back(base + u * (values[ids[1] * stride + i] - base)
                              + v * (values[ids[2] * stride + i] - base));
    }
}

struct TriangleCut
{
    const Mesh& Source;
    Mesh& Output;
    const AlphaMask& Mask;
    FastHashMap<uint64, uint32>& VertexIds;
    std::array<uint32, 3> Ids;
    Polygon Triangle;
    Vector2 EdgeA;
    Vector2 EdgeB;
    float Area;
    Vector2 Minimum;
    Vector2 Maximum;

    void AddVertex(Vector2 point)
    {
        const Vector2 delta = point - Triangle.Points[0];
        const float u = Cross(delta, EdgeB) / Area;
        const float v = Cross(EdgeA, delta) / Area;
        const Vertex& a = Source.Vertices[Ids[0]];
        const Vertex& b = Source.Vertices[Ids[1]];
        const Vertex& c = Source.Vertices[Ids[2]];
        Vertex vertex;
        const auto interpolate = [u, v](auto& out, const auto& first, const auto& second,
                                        const auto& third, size_t components) {
            for (size_t i = 0; i < components; ++i)
                out[i] = first[i] + u * (second[i] - first[i]) + v * (third[i] - first[i]);
        };
        interpolate(vertex.Position, a.Position, b.Position, c.Position, 3);
        interpolate(vertex.Normal, a.Normal, b.Normal, c.Normal, 3);
        interpolate(vertex.TexCoords, a.TexCoords, b.TexCoords, c.TexCoords, 2);
        interpolate(vertex.Tangent, a.Tangent, b.Tangent, c.Tangent, 3);
        vertex.Tangent[3] = a.Tangent[3];
        Output.Vertices.push_back(vertex);
        AppendInterpolated(Output.Color0, Source.Color0, 4, Ids, u, v);
        AppendInterpolated(Output.TexCoords1, Source.TexCoords1, 2, Ids, u, v);
        for (size_t i = 0; i < Source.ExtraTexCoords.size(); ++i)
            AppendInterpolated(Output.ExtraTexCoords[i], Source.ExtraTexCoords[i], 2, Ids, u, v);
    }

    uint32 IndexFor(Vector2 point)
    {
        constexpr float kQuantization = 1'048'576.0f;
        const auto x = static_cast<uint32>(std::lround(Math::Clamp01(point.x) * kQuantization));
        const auto y = static_cast<uint32>(std::lround(Math::Clamp01(point.y) * kQuantization));
        const uint64 key = (static_cast<uint64>(x) << 32u) | y;
        const auto [entry, inserted] = VertexIds.try_emplace(key, static_cast<uint32>(Output.Vertices.size()));
        if (inserted)
            AddVertex(point);
        return entry->second;
    }

    bool Emit(const Polygon& polygon)
    {
        if (Output.Vertices.size() + polygon.Count > kMaxConvertedVertices)
        {
            Logger::Log::Warning("Leaf geometry exceeds the {} vertex import budget", kMaxConvertedVertices);
            return false;
        }
        for (size_t i = 1; i + 1 < polygon.Count; ++i)
        {
            const float area = Cross(polygon.Points[i] - polygon.Points[0],
                                     polygon.Points[i + 1] - polygon.Points[0]);
            if (std::abs(area) <= kMinimumUVArea)
                continue;
            const uint32 a = IndexFor(polygon.Points[0]);
            const uint32 b = IndexFor(polygon.Points[i]);
            const uint32 c = IndexFor(polygon.Points[i + 1]);
            if (a == b || b == c || c == a)
                continue;
            Output.Indices.insert(Output.Indices.end(), {a, b, c});
        }
        return true;
    }

    bool CanComplete(const LeafOutline& outline) const
    {
        constexpr float kUVBoundsTolerance = 0.09f;
        constexpr float kMaxExtrapolation = 0.65f;
        if (outline.Indices.empty() ||
            Minimum.x > outline.Minimum.x + kUVBoundsTolerance ||
            Minimum.y > outline.Minimum.y + kUVBoundsTolerance ||
            Maximum.x < outline.Maximum.x - kUVBoundsTolerance ||
            Maximum.y < outline.Maximum.y - kUVBoundsTolerance ||
            Minimum.x < -kUVBoundsTolerance || Minimum.y < -kUVBoundsTolerance ||
            Maximum.x > 1.0f + kUVBoundsTolerance || Maximum.y > 1.0f + kUVBoundsTolerance)
            return false;

        bool extendsEdge = false;
        for (const Vector2 uv : outline.Points)
        {
            const Vector2 delta = uv - Triangle.Points[0];
            const float u = Cross(delta, EdgeB) / Area;
            const float v = Cross(EdgeA, delta) / Area;
            const float minimum = std::min({u, v, 1.0f - u - v});
            if (minimum < -kMaxExtrapolation)
                return false;
            extendsEdge |= minimum < -0.02f;
        }
        return extendsEdge;
    }

    bool Complete(const LeafOutline& outline)
    {
        if (Output.Vertices.size() + outline.Points.size() > kMaxConvertedVertices)
            return false;
        const auto begin = static_cast<uint32>(Output.Vertices.size());
        for (const Vector2 point : outline.Points)
        {
            AddVertex(point);
            const auto& position = Output.Vertices.back().Position;
            for (size_t axis = 0; axis < 3; ++axis)
            {
                Output.MinBounds[axis] = std::min(Output.MinBounds[axis], position[axis]);
                Output.MaxBounds[axis] = std::max(Output.MaxBounds[axis], position[axis]);
            }
        }
        for (size_t index = 0; index < outline.Indices.size(); index += 3)
        {
            const size_t second = Area > 0.0f ? 1 : 2;
            const size_t third = Area > 0.0f ? 2 : 1;
            Output.Indices.insert(Output.Indices.end(), {begin + outline.Indices[index],
                begin + outline.Indices[index + second], begin + outline.Indices[index + third]});
        }
        return true;
    }

    bool Run()
    {
        for (const MaskBand& band : Mask.Bands)
        {
            const float top = AlphaMask::ToUV(band.Begin);
            const float bottom = AlphaMask::ToUV(band.End);
            if (Maximum.y <= top || Minimum.y >= bottom)
                continue;
            if (!band.IsTrapezoid())
            {
                const int first = std::max(0, static_cast<int>(std::floor(Minimum.x * kMaskResolution)));
                const int last = std::min(kMaskResolution, static_cast<int>(std::ceil(Maximum.x * kMaskResolution)));
                for (int x = first; x < last;)
                {
                    const int runStart = x;
                    while (x < last && Mask.CountInside(x, band.Begin, 1) == 4)
                        ++x;
                    if (runStart < x)
                    {
                        Polygon clipped = Triangle;
                        clipped.Clip(1, 0, -AlphaMask::ToUV(runStart));
                        clipped.Clip(-1, 0, AlphaMask::ToUV(x));
                        clipped.Clip(0, 1, -top);
                        clipped.Clip(0, -1, bottom);
                        if (!Emit(clipped))
                            return false;
                    }
                    else if (!VisitCell(x++, band.Begin))
                        return false;
                }
                continue;
            }
            Polygon clipped = Triangle;
            clipped.Clip(0, 1, -top);
            clipped.Clip(0, -1, bottom);
            const Vector2 slope = (band.Bottom - band.Top) / (bottom - top);
            clipped.Clip(1, -slope.x, slope.x * top - band.Top.x);
            clipped.Clip(-1, slope.y, band.Top.y - slope.y * top);
            if (!Emit(clipped))
                return false;
        }
        return true;
    }

    bool VisitCell(int x, int y)
    {
        const float left = AlphaMask::ToUV(x);
        const float top = AlphaMask::ToUV(y);
        const float right = AlphaMask::ToUV(x + 1);
        const float bottom = AlphaMask::ToUV(y + 1);
        if (Maximum.x <= left || Maximum.y <= top || Minimum.x >= right || Minimum.y >= bottom)
            return true;

        const int inside = Mask.CountInside(x, y, 1);
        if (inside == 0)
            return true;
        const bool full = inside == 4;

        Polygon clipped = Triangle;
        clipped.Clip(1, 0, -left);
        clipped.Clip(-1, 0, right);
        clipped.Clip(0, 1, -top);
        clipped.Clip(0, -1, bottom);
        if (full || clipped.Count < 3)
            return Emit(clipped);

        // Interpolate alpha on the two halves of the boundary cell. This keeps
        // sloped leaf edges smooth and leaves gaps and holes in the mask open.
        const float a = Mask.At(x, y);
        const float b = Mask.At(x + 1, y);
        const float c = Mask.At(x, y + 1);
        const float d = Mask.At(x + 1, y + 1);
        Polygon upper = clipped;
        upper.Clip(1, -1, top - left);
        const float upperX = (b - a) * kMaskResolution;
        const float upperY = (d - b) * kMaskResolution;
        upper.Clip(upperX, upperY, a - upperX * left - upperY * top);
        clipped.Clip(-1, 1, left - top);
        const float lowerX = (d - c) * kMaskResolution;
        const float lowerY = (c - a) * kMaskResolution;
        clipped.Clip(lowerX, lowerY, a - lowerX * left - lowerY * top);
        return Emit(upper) && Emit(clipped);
    }
};

Image::Image8 DecodeMask(std::string_view reference, const Vector<EmbeddedImage>& images,
                         AssetManager* assets, const std::filesystem::path& modelPath)
{
    if (IsEmbeddedTextureRef(reference))
    {
        const auto index = ParseUnsigned(reference.substr(kEmbeddedTexturePrefixLen));
        if (index && *index < images.size())
            return Image::Decode8(images[*index].Data, modelPath.generic_string(), Image::DecodeChannels::Rgba);
        return {};
    }

    if (!assets || reference.empty())
        return {};
    const GUID guid{String{reference}};
    AssetMetadata texture;
    if (guid.IsNull() || !assets->GetRegistry().TryGetAssetMetadata(guid, texture))
        return {};
    ByteBuffer storage;
    const ByteBuffer* bytes = ReadAssetDecodeInputFile({texture.Path, std::nullopt}, storage);
    if (!bytes)
        return {};
    return Image::Decode8(*bytes, texture.Path.generic_string(), Image::DecodeChannels::Rgba);
}

} // namespace

bool CutFoliageMesh(const Mesh& source, const ImportedMaterialData& material,
                    const Image::Image8& albedo, Mesh& geometry)
{
    if (source.PrimitiveTopology != MeshPrimitiveTopology::Triangles || source.Skinned ||
        source.HasMorphTargets() || !source.ExtraLODs.empty() || source.Vertices.empty() ||
        source.Indices.empty() || source.Indices.size() % 3 != 0 ||
        !source.HasValidLODColor0() || (!source.TexCoords1.empty() && !source.HasTexCoords1()) ||
        !albedo.Valid || albedo.Channels != 4 || albedo.Width == 0 || albedo.Height == 0 ||
        albedo.Pixels.size() / 4 / albedo.Width < albedo.Height)
        return false;

    for (const auto& uv : source.ExtraTexCoords)
        if (!uv.empty() && uv.size() != source.Vertices.size() * 2)
            return false;
    if (source.HasColor0() && !material.IgnoresVertexColor)
        for (size_t i = 3; i < source.Color0.size(); i += 4)
            if (source.Color0[i] != 1.0f)
                return false;

    const float cutoff = material.AlphaCutoff / material.DiffuseColor[3];
    if (!(cutoff > 0.0f && cutoff < 1.0f))
        return false;
    const AlphaMask mask(albedo, cutoff * 255.0f);
    Logger::Log::Debug("Leaf mask for '{}': {} bands, {} triangles", material.Name, mask.Bands.size(),
                       source.Indices.size() / 3);

    // Large canopies need fewer vertices per completed card to fit the model's import budget.
    const int outlineResolution =
        source.Indices.size() / 3 > kMaxConvertedVertices / kMaxTriangulatedOutlinePoints
        ? kMaskResolution : kLeafOutlineResolution;
    const LeafOutline outline = BuildLeafOutline(albedo, cutoff * 255.0f, outlineResolution);
    const Vector<bool> isolated = outline.Indices.empty() ? Vector<bool>{} : FindIsolatedTriangles(source);
    size_t completed = 0;

    Mesh result;
    std::ranges::copy(source.MinBounds, result.MinBounds);
    std::ranges::copy(source.MaxBounds, result.MaxBounds);
    result.ExtraTexCoords.resize(source.ExtraTexCoords.size());
    const auto& transform = material.DiffuseTextureTransform;
    FastHashMap<uint64, uint32> vertexIds;
    for (size_t i = 0; i < source.Indices.size(); i += 3)
    {
        if (IsAssetDecodeCancelled())
            return false;
        const std::array<uint32, 3> ids{source.Indices[i], source.Indices[i + 1], source.Indices[i + 2]};
        Polygon triangle;
        triangle.Count = 3;
        Vector2 minimum{kMaxUVCoordinate, kMaxUVCoordinate};
        Vector2 maximum{-kMaxUVCoordinate, -kMaxUVCoordinate};
        for (size_t vertex = 0; vertex < ids.size(); ++vertex)
        {
            if (ids[vertex] >= source.Vertices.size())
                return false;
            const auto& uv = source.Vertices[ids[vertex]].TexCoords;
            const Vector2 point{transform[0] * uv[0] + transform[1] * uv[1] + transform[2],
                                transform[4] * uv[0] + transform[5] * uv[1] + transform[6]};
            if (!(std::abs(point.x) <= kMaxUVCoordinate && std::abs(point.y) <= kMaxUVCoordinate))
                return false;
            triangle.Points[vertex] = point;
            minimum = {std::min(minimum.x, point.x), std::min(minimum.y, point.y)};
            maximum = {std::max(maximum.x, point.x), std::max(maximum.y, point.y)};
        }
        const Vector2 edgeA = triangle.Points[1] - triangle.Points[0];
        const Vector2 edgeB = triangle.Points[2] - triangle.Points[0];
        const float area = Cross(edgeA, edgeB);
        if (std::abs(area) <= kMinimumUVArea)
            return false;
        TriangleCut card{source, result, mask, vertexIds, ids, triangle, edgeA, edgeB, area,
                               minimum, maximum};
        if (!isolated.empty() && isolated[i / 3] && card.CanComplete(outline))
        {
            if (!card.Complete(outline))
                return false;
            ++completed;
            continue;
        }
        const int leftTile = static_cast<int>(std::floor(minimum.x));
        const int topTile = static_cast<int>(std::floor(minimum.y));
        const int rightTile = static_cast<int>(std::ceil(maximum.x));
        const int bottomTile = static_cast<int>(std::ceil(maximum.y));
        if (rightTile - leftTile > kMaxTilesPerAxis || bottomTile - topTile > kMaxTilesPerAxis)
            return false;
        for (int y = topTile; y < bottomTile; ++y)
        {
            for (int x = leftTile; x < rightTile; ++x)
            {
                const Vector2 origin{static_cast<float>(x), static_cast<float>(y)};
                Polygon local = triangle;
                for (size_t vertex = 0; vertex < local.Count; ++vertex)
                    local.Points[vertex] = local.Points[vertex] - origin;
                vertexIds.clear();
                if (!TriangleCut{source, result, mask, vertexIds, ids, local, edgeA, edgeB, area,
                                 minimum - origin, maximum - origin}.Run())
                    return false;
            }
        }
    }

    if (result.Indices.empty())
        return false;
    if (completed > 0)
        Logger::Log::Info("Leaf geometry completed {} isolated cards for '{}'", completed, material.Name);
    geometry = std::move(result);
    return true;
}

uint32 CutFoliageGeometry(Vector<Mesh>& meshes, Vector<ImportedMaterialData>& materials,
                          const Vector<EmbeddedImage>& images, AssetManager* assets,
                          const std::filesystem::path& path)
{
    uint32 converted = 0;
    size_t vertexCount = 0;
    for (size_t materialIndex = 0; materialIndex < materials.size(); ++materialIndex)
    {
        auto& material = materials[materialIndex];
        if (material.AlphaMode != AlphaMode::Mask || IsAssetDecodeCancelled())
            continue;
        const auto image = DecodeMask(material.DiffuseTexture, images, assets, path);
        Vector<std::pair<size_t, Mesh>> cuts;
        size_t groupVertices = 0;
        for (size_t meshIndex = 0; image.Valid && meshIndex < meshes.size(); ++meshIndex)
        {
            const Mesh& source = meshes[meshIndex];
            if (source.MaterialIndex != materialIndex)
                continue;
            Mesh cut;
            if (!CutFoliageMesh(source, material, image, cut) ||
                vertexCount + groupVertices + cut.Vertices.size() > kMaxConvertedVertices)
            {
                cuts.clear();
                break;
            }
            groupVertices += cut.Vertices.size();
            cuts.emplace_back(meshIndex, std::move(cut));
        }
        if (cuts.empty())
            continue;

        for (auto& [index, cut] : cuts)
        {
            Mesh& mesh = meshes[index];
            mesh.Vertices = std::move(cut.Vertices);
            mesh.Indices = std::move(cut.Indices);
            mesh.Color0 = std::move(cut.Color0);
            mesh.TexCoords1 = std::move(cut.TexCoords1);
            mesh.ExtraTexCoords = std::move(cut.ExtraTexCoords);
            std::ranges::copy(cut.MinBounds, mesh.MinBounds);
            std::ranges::copy(cut.MaxBounds, mesh.MaxBounds);
        }
        vertexCount += groupVertices;
        material.AlphaMode = AlphaMode::Opaque;
        material.AlphaModeInferred = false;
        converted += static_cast<uint32>(cuts.size());
    }

    if (converted > 0)
        Logger::Log::Info("Model '{}': cut {} foliage meshes into {} vertices", path.generic_string(),
                          converted, vertexCount);
    else
        Logger::Log::Warning("Model '{}': no eligible static leaf meshes could be cut", path.generic_string());
    return converted;
}

} // namespace GameEngine
