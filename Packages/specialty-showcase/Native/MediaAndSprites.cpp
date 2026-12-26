#include "MediaAndSprites.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

namespace GameEngine::SpecialtyShowcase
{
namespace
{

constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * kPi;

float ComputeLuma(const ColorLinear& c)
{
    return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

std::uint32_t NextXorshift32(std::uint32_t& state)
{
    if (state == 0u)
        state = 0x6D2B79F5u;
    std::uint32_t x = state;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    state = x;
    return x;
}

float NextSignedUnit(std::uint32_t& state)
{
    const float u = static_cast<float>(NextXorshift32(state) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    return u * 2.0f - 1.0f;
}

float PolygonSignedArea(const std::vector<Point2D>& poly)
{
    if (poly.size() < 3)
        return 0.0f;
    float sum = 0.0f;
    for (std::size_t i = 0; i < poly.size(); ++i)
    {
        const Point2D& a = poly[i];
        const Point2D& b = poly[(i + 1) % poly.size()];
        sum += a.X * b.Y - b.X * a.Y;
    }
    return 0.5f * sum;
}

float Cross2D(const Point2D& a, const Point2D& b, const Point2D& c)
{
    return (b.X - a.X) * (c.Y - a.Y) - (b.Y - a.Y) * (c.X - a.X);
}

bool PointInTriangle(const Point2D& p, const Point2D& a, const Point2D& b, const Point2D& c)
{
    const float c1 = Cross2D(a, b, p);
    const float c2 = Cross2D(b, c, p);
    const float c3 = Cross2D(c, a, p);
    return c1 >= -1e-5f && c2 >= -1e-5f && c3 >= -1e-5f;
}

float PointToSegmentDistance(const Point2D& p, const Point2D& a, const Point2D& b)
{
    const float dx = b.X - a.X;
    const float dy = b.Y - a.Y;
    const float lenSq = dx * dx + dy * dy;
    if (lenSq <= 1e-8f)
        return std::hypot(p.X - a.X, p.Y - a.Y);
    const float t = std::clamp(((p.X - a.X) * dx + (p.Y - a.Y) * dy) / lenSq, 0.0f, 1.0f);
    return std::hypot(p.X - (a.X + t * dx), p.Y - (a.Y + t * dy));
}

void SimplifyRdpRecursive(const std::vector<Point2D>& pts,
                          std::size_t start,
                          std::size_t end,
                          float epsilon,
                          std::vector<std::uint8_t>& keep)
{
    if (end <= start + 1)
        return;
    float maxDist = -1.0f;
    std::size_t maxIdx = start;
    for (std::size_t i = start + 1; i < end; ++i)
    {
        const float d = PointToSegmentDistance(pts[i], pts[start], pts[end]);
        if (d > maxDist)
        {
            maxDist = d;
            maxIdx = i;
        }
    }
    if (maxDist > epsilon)
    {
        keep[maxIdx] = 1u;
        SimplifyRdpRecursive(pts, start, maxIdx, epsilon, keep);
        SimplifyRdpRecursive(pts, maxIdx, end, epsilon, keep);
    }
}

std::vector<Point2D> SimplifyClosedContour(const std::vector<Point2D>& contour, float epsilon)
{
    if (contour.size() <= 4 || epsilon <= 0.0f)
        return contour;
    std::vector<std::uint8_t> keep(contour.size(), 0u);
    keep.front() = 1u;
    keep.back() = 1u;
    SimplifyRdpRecursive(contour, 0, contour.size() - 1, epsilon, keep);

    std::vector<Point2D> out;
    out.reserve(contour.size());
    for (std::size_t i = 0; i < contour.size(); ++i)
    {
        if (keep[i])
            out.push_back(contour[i]);
    }
    return out.size() >= 3 ? out : contour;
}

} // namespace

SimpleImage::SimpleImage(int width, int height, const ColorLinear& fill)
    : Width(std::max(0, width)),
      Height(std::max(0, height)),
      Pixels(static_cast<std::size_t>(std::max(0, width) * std::max(0, height)), fill)
{
}

bool SimpleImage::IsValid() const
{
    return Width > 0 && Height > 0 && Pixels.size() == static_cast<std::size_t>(Width * Height);
}

ColorLinear& SimpleImage::At(int x, int y)
{
    return Pixels[static_cast<std::size_t>(y * Width + x)];
}

const ColorLinear& SimpleImage::At(int x, int y) const
{
    return Pixels[static_cast<std::size_t>(y * Width + x)];
}

ColorLinear SimpleImage::SampleClamped(int x, int y) const
{
    if (!IsValid())
        return ColorLinear(0.0f, 0.0f, 0.0f, 0.0f);
    const int cx = std::clamp(x, 0, Width - 1);
    const int cy = std::clamp(y, 0, Height - 1);
    return At(cx, cy);
}

TapeDubResult ProcessAnalogTapeDub(const std::vector<float>& inputSamples, const TapeDubParams& params)
{
    TapeDubResult result;
    const std::size_t n = inputSamples.size();
    result.Samples.assign(n, 0.0f);
    if (n == 0)
        return result;

    const float sr = std::max(1000.0f, params.SampleRateHz);
    const float wowDepthSamples = std::max(0.0f, params.WowDepthMs) * 0.001f * sr;
    const float flutterDepthSamples = std::max(0.0f, params.FlutterDepthMs) * 0.001f * sr;
    const float baseDelay = wowDepthSamples + flutterDepthSamples + 2.0f;
    result.MaxDelaySamples = baseDelay + wowDepthSamples + flutterDepthSamples;

    const float drive = std::max(0.1f, params.SaturationDrive);
    const float normDrive = std::tanh(drive);
    const float cutoff = std::clamp(params.CutoffHz, 200.0f, sr * 0.45f);
    const float alpha = 1.0f - std::exp(-kTwoPi * cutoff / sr);
    const float hissLevel = std::clamp(params.HissLevel, 0.0f, 0.25f);

    std::uint32_t rng = params.Seed;
    float lowPassState = 0.0f;
    double inEnergy = 0.0;
    double outEnergy = 0.0;

    for (std::size_t i = 0; i < n; ++i)
    {
        const float inSample = std::isfinite(inputSamples[i]) ? inputSamples[i] : 0.0f;
        inEnergy += static_cast<double>(inSample) * static_cast<double>(inSample);

        const float t = static_cast<float>(i) / sr;
        const float wow = std::sin(kTwoPi * params.WowRateHz * t) * wowDepthSamples;
        const float flutter = std::sin(kTwoPi * params.FlutterRateHz * t + 0.7f) * flutterDepthSamples;
        const float readPos = static_cast<float>(i) - (baseDelay + wow + flutter);

        float delayed = 0.0f;
        if (readPos >= 0.0f && readPos < static_cast<float>(n - 1))
        {
            const std::size_t idx0 = static_cast<std::size_t>(std::floor(readPos));
            const float frac = readPos - static_cast<float>(idx0);
            const float s0 = inputSamples[idx0];
            const float s1 = inputSamples[idx0 + 1];
            delayed = s0 + (s1 - s0) * frac;
        }
        else if (readPos >= static_cast<float>(n - 1))
        {
            delayed = inputSamples.back();
        }

        // Soft asymmetric magnetic saturation + bandwidth smear low-pass + tape hiss.
        const float biased = delayed + 0.03f;
        const float sat = (std::tanh(biased * drive) - std::tanh(0.03f * drive)) / std::max(1e-4f, normDrive);
        lowPassState += alpha * (sat - lowPassState);
        const float outSample = lowPassState + NextSignedUnit(rng) * hissLevel;

        result.Samples[i] = outSample;
        result.PeakMagnitude = std::max(result.PeakMagnitude, std::fabs(outSample));
        outEnergy += static_cast<double>(outSample) * static_cast<double>(outSample);
    }

    result.InputRms = static_cast<float>(std::sqrt(inEnergy / static_cast<double>(n)));
    result.OutputRms = static_cast<float>(std::sqrt(outEnergy / static_cast<double>(n)));
    return result;
}

VideoScanResult ProcessVideoScanlinePass(const SimpleImage& currentFrame,
                                         const SimpleImage& previousFrame,
                                         const VideoScanParams& params)
{
    VideoScanResult result;
    if (!currentFrame.IsValid())
        return result;

    const int w = currentFrame.Width;
    const int h = currentFrame.Height;
    result.Output = SimpleImage(w, h, ColorLinear(0.0f, 0.0f, 0.0f, 1.0f));

    const float scanDepth = std::clamp(params.ScanlineDepth, 0.0f, 0.95f);
    const float persistence = std::clamp(params.PhosphorPersistence, 0.0f, 0.95f);
    const float jitterAmp = std::clamp(params.JitterPixels, 0.0f, 8.0f);
    const float grille = std::clamp(params.GrilleStrength, 0.0f, 0.5f);
    const bool hasPrev = previousFrame.Width == w && previousFrame.Height == h && previousFrame.IsValid();

    double sumLuma = 0.0;
    double sumPersist = 0.0;

    for (int y = 0; y < h; ++y)
    {
        std::uint32_t rowHash = (static_cast<std::uint32_t>(y) * 747796405u) ^ (params.FrameIndex * 2891336453u + 13u);
        rowHash = (rowHash ^ (rowHash >> 16u)) * 2246822519u;
        const float jitterOffset = (static_cast<float>(rowHash & 0xFFFFu) / 32767.5f - 1.0f) * jitterAmp;
        const int shiftX = static_cast<int>(std::lround(jitterOffset));

        const float scanMask = (y % 2 == 0) ? 1.0f : (1.0f - scanDepth);

        for (int x = 0; x < w; ++x)
        {
            const ColorLinear cur = currentFrame.SampleClamped(x + shiftX, y);
            const ColorLinear prev = hasPrev ? previousFrame.At(x, y) : ColorLinear(0.0f, 0.0f, 0.0f, 1.0f);

            const float rBlend = std::max(cur.r, prev.r * persistence);
            const float gBlend = std::max(cur.g, prev.g * persistence);
            const float bBlend = std::max(cur.b, prev.b * persistence);

            const int triad = x % 3;
            const float gr = (triad == 0) ? (1.0f + grille) : (1.0f - grille * 0.5f);
            const float gg = (triad == 1) ? (1.0f + grille) : (1.0f - grille * 0.5f);
            const float gb = (triad == 2) ? (1.0f + grille) : (1.0f - grille * 0.5f);

            const ColorLinear out(
                std::max(0.0f, rBlend * scanMask * gr),
                std::max(0.0f, gBlend * scanMask * gg),
                std::max(0.0f, bBlend * scanMask * gb),
                1.0f);
            result.Output.At(x, y) = out;

            sumLuma += static_cast<double>(ComputeLuma(out));
            sumPersist += static_cast<double>(std::max(0.0f, ComputeLuma(ColorLinear(rBlend, gBlend, bBlend, 1.0f)) - ComputeLuma(cur)));
            result.MaxChannel = std::max(result.MaxChannel, std::max({out.r, out.g, out.b}));
        }
    }

    const double invCount = 1.0 / static_cast<double>(w * h);
    result.MeanLuminance = static_cast<float>(sumLuma * invCount);
    result.MeanPersistenceContribution = static_cast<float>(sumPersist * invCount);
    return result;
}

SpriteStackResult RenderSpriteStack(const std::vector<SimpleImage>& slices, const SpriteStackParams& params)
{
    SpriteStackResult result;
    const int outW = std::clamp(params.OutputWidth, 4, 256);
    const int outH = std::clamp(params.OutputHeight, 4, 256);
    result.Output = SimpleImage(outW, outH, ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));
    if (slices.empty())
        return result;

    const float cosY = std::cos(params.YawRadians);
    const float sinY = std::sin(params.YawRadians);
    const float cx = 0.5f * static_cast<float>(outW - 1);
    const float cy = 0.5f * static_cast<float>(outH - 1);
    const float layerCountF = static_cast<float>(std::max<std::size_t>(1, slices.size() - 1));
    const float shadeFloor = std::clamp(params.LayerShadeFloor, 0.1f, 1.0f);

    double shadeSum = 0.0;
    int shadeSamples = 0;

    // Composite slices bottom-to-top (back-to-front in orthographic stack projection).
    for (std::size_t s = 0; s < slices.size(); ++s)
    {
        const SimpleImage& slice = slices[s];
        if (!slice.IsValid())
            continue;

        const float heightRatio = static_cast<float>(s) / layerCountF;
        const float layerShade = shadeFloor + (1.0f - shadeFloor) * heightRatio;
        const float yLift = static_cast<float>(s) * params.LayerStepPixels;
        const float scx = 0.5f * static_cast<float>(slice.Width - 1);
        const float scy = 0.5f * static_cast<float>(slice.Height - 1);

        for (int dy = 0; dy < outH; ++dy)
        {
            const float ly = (static_cast<float>(dy) - cy + yLift);
            for (int dx = 0; dx < outW; ++dx)
            {
                const float lx = static_cast<float>(dx) - cx;
                const float rx = lx * cosY + ly * sinY + scx;
                const float ry = -lx * sinY + ly * cosY + scy;
                const int ix = static_cast<int>(std::lround(rx));
                const int iy = static_cast<int>(std::lround(ry));
                if (ix < 0 || ix >= slice.Width || iy < 0 || iy >= slice.Height)
                    continue;

                const ColorLinear src = slice.At(ix, iy);
                if (src.a <= 0.01f)
                    continue;

                ColorLinear& dst = result.Output.At(dx, dy);
                const float a = std::clamp(src.a, 0.0f, 1.0f);
                const float invA = 1.0f - a;
                dst.r = src.r * layerShade * a + dst.r * invA;
                dst.g = src.g * layerShade * a + dst.g * invA;
                dst.b = src.b * layerShade * a + dst.b * invA;
                dst.a = std::clamp(a + dst.a * invA, 0.0f, 1.0f);
                shadeSum += static_cast<double>(layerShade);
                ++shadeSamples;
            }
        }
        ++result.RenderedSlices;
    }

    for (const ColorLinear& p : result.Output.Pixels)
    {
        if (p.a > 0.1f)
            ++result.OpaquePixels;
    }
    result.MeanHeightShade = shadeSamples > 0 ? static_cast<float>(shadeSum / static_cast<double>(shadeSamples)) : 0.0f;
    return result;
}

SpriteHullMesh ReconstructSpriteHull(const SimpleImage& sprite, float alphaThreshold, float simplifyEpsilon)
{
    SpriteHullMesh mesh;
    if (!sprite.IsValid())
        return mesh;

    const int w = sprite.Width;
    const int h = sprite.Height;
    auto isSolid = [&](int x, int y) {
        if (x < 0 || x >= w || y < 0 || y >= h)
            return false;
        return sprite.At(x, y).a >= alphaThreshold;
    };

    // Find top-left solid pixel to seed Moore-neighbor contour trace.
    int startX = -1;
    int startY = -1;
    for (int y = 0; y < h && startX < 0; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            if (isSolid(x, y))
            {
                startX = x;
                startY = y;
                break;
            }
        }
    }
    if (startX < 0)
        return mesh;

    // 8-connected clockwise neighbors starting from West.
    static constexpr int kDx[8] = {-1, -1, 0, 1, 1, 1, 0, -1};
    static constexpr int kDy[8] = {0, -1, -1, -1, 0, 1, 1, 1};

    std::vector<Point2D> rawContour;
    int cx = startX;
    int cy = startY;
    int backDir = 0; // arrived from West boundary
    const int maxSteps = std::max(64, w * h * 4);

    for (int step = 0; step < maxSteps; ++step)
    {
        rawContour.push_back(Point2D{static_cast<float>(cx) + 0.5f, static_cast<float>(cy) + 0.5f});
        bool found = false;
        for (int k = 1; k <= 8; ++k)
        {
            const int dir = (backDir + k) % 8;
            const int nx = cx + kDx[dir];
            const int ny = cy + kDy[dir];
            if (isSolid(nx, ny))
            {
                cx = nx;
                cy = ny;
                backDir = (dir + 4) % 8;
                found = true;
                break;
            }
        }
        if (!found || (cx == startX && cy == startY))
            break;
    }

    mesh.Contour = SimplifyClosedContour(rawContour, simplifyEpsilon);
    if (mesh.Contour.size() < 3)
        return mesh;

    // Normalize winding to CCW (positive signed area in standard math coords).
    if (PolygonSignedArea(mesh.Contour) < 0.0f)
        std::reverse(mesh.Contour.begin(), mesh.Contour.end());
    mesh.SignedArea = PolygonSignedArea(mesh.Contour);

    // Ear-clipping triangulation.
    std::vector<std::uint32_t> ring;
    ring.reserve(mesh.Contour.size());
    for (std::size_t i = 0; i < mesh.Contour.size(); ++i)
        ring.push_back(static_cast<std::uint32_t>(i));

    int guard = static_cast<int>(ring.size() * ring.size()) + 16;
    while (ring.size() > 3 && guard-- > 0)
    {
        bool clipped = false;
        const std::size_t m = ring.size();
        for (std::size_t i = 0; i < m; ++i)
        {
            const std::uint32_t iPrev = ring[(i + m - 1) % m];
            const std::uint32_t iCurr = ring[i];
            const std::uint32_t iNext = ring[(i + 1) % m];
            const Point2D& a = mesh.Contour[iPrev];
            const Point2D& b = mesh.Contour[iCurr];
            const Point2D& c = mesh.Contour[iNext];

            if (Cross2D(a, b, c) <= 1e-5f)
                continue;

            bool containsOther = false;
            for (std::size_t j = 0; j < m; ++j)
            {
                const std::uint32_t idx = ring[j];
                if (idx == iPrev || idx == iCurr || idx == iNext)
                    continue;
                if (PointInTriangle(mesh.Contour[idx], a, b, c))
                {
                    containsOther = true;
                    break;
                }
            }
            if (containsOther)
                continue;

            mesh.Indices.push_back(iPrev);
            mesh.Indices.push_back(iCurr);
            mesh.Indices.push_back(iNext);
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
            clipped = true;
            break;
        }
        if (!clipped)
            break;
    }

    if (ring.size() == 3)
    {
        mesh.Indices.push_back(ring[0]);
        mesh.Indices.push_back(ring[1]);
        mesh.Indices.push_back(ring[2]);
    }
    mesh.TriangleCount = static_cast<int>(mesh.Indices.size() / 3);
    return mesh;
}

TurntableSpriteCache::TurntableSpriteCache(int capacity, int angleBuckets)
    : m_Capacity(std::max(1, capacity)),
      m_BucketCount(std::max(1, angleBuckets))
{
}

int TurntableSpriteCache::QuantizeYaw(float yawRadians) const
{
    float wrapped = std::fmod(yawRadians, kTwoPi);
    if (wrapped < 0.0f)
        wrapped += kTwoPi;
    const int bucket = static_cast<int>(std::floor((wrapped / kTwoPi) * static_cast<float>(m_BucketCount) + 0.5f));
    return bucket % m_BucketCount;
}

bool TurntableSpriteCache::FetchOrInsert(float yawRadians, std::uint64_t renderedHash, std::uint64_t& outHash)
{
    const int bucket = QuantizeYaw(yawRadians);
    ++m_Stamp;

    if (auto* existing = m_Entries.Find(bucket))
    {
        existing->LastUseStamp = m_Stamp;
        outHash = existing->SpriteHash;
        ++m_Hits;
        return true;
    }

    ++m_Misses;
    if (static_cast<int>(m_Entries.Size()) >= m_Capacity)
    {
        int oldestKey = -1;
        std::uint64_t oldestStamp = std::numeric_limits<std::uint64_t>::max();
        m_Entries.ForEach([&](int key, const TurntableCacheEntry& entry) {
            if (entry.LastUseStamp < oldestStamp)
            {
                oldestStamp = entry.LastUseStamp;
                oldestKey = key;
            }
        });
        if (oldestKey >= 0)
        {
            m_Entries.Erase(oldestKey);
            ++m_Evictions;
        }
    }

    TurntableCacheEntry entry{bucket, m_Stamp, renderedHash};
    const int keyCopy = bucket;
    m_Entries.InsertOrAssign(keyCopy, entry);
    outHash = renderedHash;
    return false;
}

float TurntableSpriteCache::GetHitRate() const
{
    const std::uint64_t total = m_Hits + m_Misses;
    return total > 0 ? static_cast<float>(m_Hits) / static_cast<float>(total) : 0.0f;
}

std::uint64_t ComputePerceptualDHash(const SimpleImage& frame)
{
    if (!frame.IsValid())
        return 0u;

    constexpr int kW = 9;
    constexpr int kH = 8;
    float grid[kH][kW]{};
    for (int y = 0; y < kH; ++y)
    {
        const int sy = std::min(frame.Height - 1, (y * frame.Height) / kH);
        for (int x = 0; x < kW; ++x)
        {
            const int sx = std::min(frame.Width - 1, (x * frame.Width) / kW);
            grid[y][x] = ComputeLuma(frame.At(sx, sy));
        }
    }

    std::uint64_t hash = 0u;
    int bit = 0;
    for (int y = 0; y < kH; ++y)
    {
        for (int x = 0; x < 8; ++x)
        {
            if (grid[y][x] > grid[y][x + 1])
                hash |= (1ULL << static_cast<unsigned>(bit));
            ++bit;
        }
    }
    return hash;
}

DuplicateFrameResult EvaluateDuplicateFrame(const SimpleImage& previousFrame,
                                            const SimpleImage& currentFrame,
                                            const DuplicateFrameParams& params)
{
    DuplicateFrameResult result;
    result.PreviousHash = ComputePerceptualDHash(previousFrame);
    result.CurrentHash = ComputePerceptualDHash(currentFrame);
    result.HammingDistance = std::popcount(result.PreviousHash ^ result.CurrentHash);

    if (!previousFrame.IsValid() || !currentFrame.IsValid() ||
        previousFrame.Width != currentFrame.Width || previousFrame.Height != currentFrame.Height)
    {
        result.NormalizedSad = 1.0f;
        result.Suppressed = false;
        return result;
    }

    double sad = 0.0;
    const std::size_t count = currentFrame.Pixels.size();
    for (std::size_t i = 0; i < count; ++i)
    {
        const ColorLinear& a = previousFrame.Pixels[i];
        const ColorLinear& b = currentFrame.Pixels[i];
        sad += std::fabs(a.r - b.r) + std::fabs(a.g - b.g) + std::fabs(a.b - b.b);
    }
    result.NormalizedSad = static_cast<float>(sad / (static_cast<double>(count) * 3.0));
    result.Suppressed = (result.NormalizedSad <= params.SadThreshold) &&
                        (result.HammingDistance <= params.MaxHashHammingDistance);
    return result;
}

} // namespace GameEngine::SpecialtyShowcase
