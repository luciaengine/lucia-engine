// Native C++20 port of WeedsJS surface GLB encoder, coat chart cache, and root projector.
// WeedsJS 61e89963, copyright 2026 maxliebscher, MIT. See THIRD_PARTY_NOTICES.md.

#include "SceneView/Moss/NativeMossBaker.h"

#include "AssetCore/GUID.h"
#include "Image/Decode.h"
#include "Image/Encode.h"
#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"
#include "Types/LittleEndianReader.h"
#include "Types/Sha256.h"
#include "Types/StringHash.h"
#include "Types/Types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>

namespace GameEngine::Editor
{
namespace
{
using namespace NativeMossDetail;

constexpr uint8_t kSpeciesPresetMap[] = {0, 1, 2, 4, 3}; // cushion, feather, star, goldenLichen, silverLichen
constexpr int32_t kDefaultSeed = 713;
constexpr double kSpacing = 0.034;

std::string BytesToHex(const std::array<uint8_t, 32>& digest)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(64);
    for (size_t i = 0; i < 32; ++i)
    {
        out[2 * i] = kHex[(digest[i] >> 4) & 0x0f];
        out[2 * i + 1] = kHex[digest[i] & 0x0f];
    }
    return out;
}

void AppendU32LE(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>(v & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xff));
}

uint8_t LinearToSrgbByte(double x) noexcept
{
    const double c = Math::Clamp01(std::isfinite(x) ? x : 0.0);
    const double s = (c <= 0.0031308) ? (12.92 * c) : (1.055 * std::pow(c, 1.0 / 2.4) - 0.055);
    return static_cast<uint8_t>(std::clamp(std::lround(255.0 * s), 0L, 255L));
}

struct PatchVertex
{
    glm::dvec3 P{0.0};
    glm::dvec3 N{0.0, 1.0, 0.0};
    glm::dvec3 Print{0.0};
    glm::dvec3 Axis{0.0, 1.0, 0.0};
    glm::dvec4 Rgba{0.0, 0.0, 0.0, 1.0};
    double Moisture = 0.0;
    double Mass = 0.0;
    double Crust = 0.0;
    bool IsCoat = false;
};

using PatchTriangle = std::array<PatchVertex, 3>;

struct StampContext
{
    NativeMossStamp Raw;
    double Density = 1.0;
    bool MossOnly = false;
    bool Bake = true;
    uint8_t SpeciesIndex = 0;
    glm::dvec3 Center{0.0};
    double Radius = 0.25;
    glm::dmat3 Basis{1.0};
    glm::dmat3 Inverse{1.0};
    glm::dmat3 ToLocalNormal{1.0};
    std::vector<PatchTriangle> Triangles;
    std::vector<NativeMossTuftInstance> Tufts;
};

struct InkSample
{
    glm::dvec4 Rgba{0.0, 0.0, 0.0, 1.0};
    glm::dvec3 Normal{0.0, 1.0, 0.0};
    double Roughness = 0.851;
};

InkSample EvaluateSurfaceInk(const SurfaceGrain& grain, const PatchTriangle& tri, const glm::dvec3& w)
{
    glm::dvec3 p{0.0};
    glm::dvec3 n{0.0};
    glm::dvec3 surfaceNormal{0.0};
    glm::dvec3 color{0.0, 0.0, 0.0};
    double mass = 0.0, crust = 0.0, moisture = 0.0;
    for (int i = 0; i < 3; ++i)
    {
        const auto& v = tri[i];
        p += v.Print * w[i];
        n += v.Axis * w[i];
        surfaceNormal += v.N * w[i];
        for (int k = 0; k < 3; ++k)
            color[k] += v.Rgba[k] * w[i];
        moisture += v.Moisture * w[i];
        mass += v.Mass * w[i];
        crust += v.Crust * w[i];
    }
    const glm::dvec3 w3{std::pow(n.x, 4.0), std::pow(n.y, 4.0), std::pow(n.z, 4.0)};
    const double sum = std::max(0.001, w3[0] + w3[1] + w3[2]);

    const int gw = static_cast<int>(grain.Width);
    const int gh = static_cast<int>(grain.Height);
    auto sampleGrain = [&](double u, double v, int ch, double period = 0.175) -> double
    {
        auto repeat = [](int x, int m) { return ((x % m) + m) % m; };
        const double x = (u * gw) / period - 0.5;
        const double y = (v * gh) / period - 0.5;
        const int i = static_cast<int>(std::floor(x));
        const int j = static_cast<int>(std::floor(y));
        const double fx = x - i;
        const double fy = y - j;
        auto byteAt = [&](int a, int b) -> double
        { return grain.Data[4 * static_cast<size_t>(repeat(b, gh) * gw + repeat(a, gw)) + ch] / 255.0; };
        const double top = Math::Lerp(byteAt(i, j), byteAt(i + 1, j), fx);
        const double bot = Math::Lerp(byteAt(i, j + 1), byteAt(i + 1, j + 1), fx);
        return Math::Lerp(top, bot, fy);
    };

    const std::array<glm::dvec2, 3> axesUV{{{p.z, p.y}, {p.x, p.z}, {p.x, p.y}}};
    auto channel = [&](int axis, int ch, double period = 0.175) -> double
    { return (sampleGrain(axesUV[axis].x, axesUV[axis].y, ch, period) * w3[axis]) / sum; };
    auto project = [&](int ch, double period = 0.175) -> double
    { return channel(0, ch, period) + channel(1, ch, period) + channel(2, ch, period); };

    const double green = project(1);
    const double weave = Math::Lerp(project(0), green, crust) - 0.493;
    const double p0m = project(0, 0.46);
    const double p1m = project(1, 0.46);
    const double macro = Math::Lerp(p0m, p1m, crust) - 0.493;
    const double breakup = (weave * 0.36 + macro * 0.24 + (green - 0.5) * 0.11) * Math::SmoothStep(0.036, 0.32, mass);

    auto grad = [&](int axis, int ch) -> double { return channel(axis, ch) - ((128.0 / 255.0) * w3[axis]) / sum; };
    glm::dvec3 slope(grad(1, 2) + grad(2, 2), grad(0, 3) + grad(2, 3), grad(0, 2) + grad(1, 3));
    const double sLen = glm::length(surfaceNormal);
    glm::dvec3 axis = (sLen > 0.0) ? (surfaceNormal / sLen) : glm::dvec3(0.0, 1.0, 0.0);
    slope -= axis * glm::dot(slope, axis);
    glm::dvec3 normal = axis - slope * std::min(1.71, 0.221 / 0.175);
    const double nLen = glm::length(normal);
    normal = (nLen > 0.0) ? (normal / nLen) : glm::dvec3(0.0, 1.0, 0.0);

    const double tintMul = std::max(0.197, 1.0 + 1.419 * weave);
    return {
        {color[0] * tintMul, color[1] * tintMul, color[2] * tintMul, Math::SmoothStep(0.075, 0.52, mass + breakup)},
        normal,
        std::clamp(0.956 - moisture * 0.289 - 0.135 * weave, 0.48, 0.993),
    };
}

// ---------------------------------------------------------------------------
// CoatCharts (reads cached 32x32 tiles from previous coat GLBs)
// ---------------------------------------------------------------------------
std::string ComputeChartKey(const PatchTriangle& tri)
{
    std::string payload = "WeedsJS coat chart v3";
    std::array<double, 3 * 19> values{};
    size_t idx = 0;
    for (const auto& v : tri)
    {
        values[idx++] = v.P.x;
        values[idx++] = v.P.y;
        values[idx++] = v.P.z;
        values[idx++] = v.N.x;
        values[idx++] = v.N.y;
        values[idx++] = v.N.z;
        values[idx++] = v.Print.x;
        values[idx++] = v.Print.y;
        values[idx++] = v.Print.z;
        values[idx++] = v.Axis.x;
        values[idx++] = v.Axis.y;
        values[idx++] = v.Axis.z;
        values[idx++] = v.Rgba[0];
        values[idx++] = v.Rgba[1];
        values[idx++] = v.Rgba[2];
        values[idx++] = v.Rgba[3];
        values[idx++] = v.Moisture;
        values[idx++] = v.Mass;
        values[idx++] = v.Crust;
    }
    payload.append(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(double));
    return BytesToHex(GameEngine::Hashing::Sha256(payload));
}

class CoatCharts
{
  public:
    void Load(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return;
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (bytes.size() < 28 || std::memcmp(bytes.data(), "glTF", 4) != 0)
            return;
        LittleEndianReader reader(std::span<const uint8_t>(bytes.data() + 12, 4));
        uint32_t jsonLen = 0;
        if (!reader.Read(jsonLen))
            return;
        const size_t jsonEnd = 20 + jsonLen;
        if (jsonEnd + 8 > bytes.size())
            return;
        const auto doc = nlohmann::json::parse(bytes.begin() + 20, bytes.begin() + jsonEnd, nullptr, false);
        if (!doc.is_object() || !doc.contains("asset") || !doc["asset"].contains("extras"))
            return;
        const auto& extras = doc["asset"]["extras"];
        if (!extras.contains("mossCharts") || !extras["mossCharts"].is_array() || extras["mossCharts"].empty())
            return;
        const auto& keys = extras["mossCharts"];
        if (!doc.contains("images") || !doc["images"].is_array() || doc["images"].size() != 3)
            return;
        if (!doc.contains("bufferViews") || !doc["bufferViews"].is_array())
            return;

        auto atlas = std::make_shared<Atlas>();
        size_t totalBytes = 0;
        for (size_t c = 0; c < 3; ++c)
        {
            const auto& imgJson = doc["images"][c];
            if (!imgJson.contains("bufferView"))
                return;
            const size_t viewIdx = imgJson["bufferView"].get<size_t>();
            if (viewIdx >= doc["bufferViews"].size())
                return;
            const auto& view = doc["bufferViews"][viewIdx];
            const size_t start = jsonEnd + 8 + view["byteOffset"].get<size_t>();
            const size_t len = view["byteLength"].get<size_t>();
            if (start + len > bytes.size())
                return;
            auto decoded = Image::Decode8({bytes.data() + start, len}, "moss-coat-cache", Image::DecodeChannels::Rgba);
            if (!decoded.Valid || (decoded.Width % 32) != 0 || (decoded.Height % 32) != 0)
                return;
            if (totalBytes + decoded.Pixels.size() > m_RemainingBytes)
                return;
            totalBytes += decoded.Pixels.size();
            if (keys.size() > static_cast<size_t>(decoded.Width) * decoded.Height / 1024)
                return;
            atlas->Channels[c] = std::move(decoded);
        }
        m_RemainingBytes -= totalBytes;
        for (size_t i = 0; i < keys.size(); ++i)
        {
            if (keys[i].is_string())
                m_Tiles[keys[i].get<std::string>()] = {atlas, i};
        }
    }

    bool Copy(const std::string& key, std::array<std::vector<uint8_t>*, 3> dst, uint32_t x, uint32_t y,
              uint32_t width) const
    {
        auto it = m_Tiles.find(key);
        if (it == m_Tiles.end())
            return false;
        const auto& atlas = *it->second.Source;
        const size_t idx = it->second.Index;
        for (size_t c = 0; c < 3; ++c)
        {
            const auto& src = atlas.Channels[c];
            const uint32_t cols = src.Width / 32;
            const uint32_t sx = static_cast<uint32_t>(idx % cols) * 32;
            const uint32_t sy = static_cast<uint32_t>(idx / cols) * 32;
            for (uint32_t row = 0; row < 32; ++row)
            {
                const size_t srcOff = 4 * (static_cast<size_t>(sy + row) * src.Width + sx);
                const size_t dstOff = 4 * (static_cast<size_t>(y + row) * width + x);
                std::memcpy(dst[c]->data() + dstOff, src.Pixels.data() + srcOff, 128);
            }
        }
        return true;
    }

  private:
    struct Atlas
    {
        std::array<Image::Image8, 3> Channels;
    };
    struct TileRef
    {
        std::shared_ptr<Atlas> Source;
        size_t Index = 0;
    };
    FastHashMap<std::string, TileRef, StringHash, std::equal_to<>> m_Tiles;
    size_t m_RemainingBytes = 96u * 1024u * 1024u;
};

// ---------------------------------------------------------------------------
// Root projector for mossOnly tufts (closest-point-on-triangle spatial hash)
// ---------------------------------------------------------------------------
glm::dvec3 ClosestPointOnTriangle(const glm::dvec3& p, const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c)
{
    const glm::dvec3 ab = b - a;
    const glm::dvec3 ac = c - a;
    const glm::dvec3 ap = p - a;
    const double d1 = glm::dot(ab, ap);
    const double d2 = glm::dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0)
        return a;

    const glm::dvec3 bp = p - b;
    const double d3 = glm::dot(ab, bp);
    const double d4 = glm::dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3)
        return b;

    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0)
    {
        const double v = d1 / (d1 - d3);
        return a + ab * v;
    }

    const glm::dvec3 cp = p - c;
    const double d5 = glm::dot(ab, cp);
    const double d6 = glm::dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6)
        return c;

    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0)
    {
        const double w = d2 / (d2 - d6);
        return a + ac * w;
    }

    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0)
    {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return glm::mix(b, c, w);
    }

    const double denom = 1.0 / (va + vb + vc);
    const double v = vb * denom;
    const double w = vc * denom;
    return a + ab * v + ac * w;
}

glm::dvec3 BarycentricCoords(const glm::dvec3& p, const glm::dvec3& a, const glm::dvec3& b, const glm::dvec3& c)
{
    const glm::dvec3 v0 = c - a;
    const glm::dvec3 v1 = b - a;
    const glm::dvec3 v2 = p - a;
    const double dot00 = glm::dot(v0, v0);
    const double dot01 = glm::dot(v0, v1);
    const double dot02 = glm::dot(v0, v2);
    const double dot11 = glm::dot(v1, v1);
    const double dot12 = glm::dot(v1, v2);
    const double denom = dot00 * dot11 - dot01 * dot01;
    if (denom == 0.0)
        return {1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0};
    const double invDenom = 1.0 / denom;
    const double u = (dot11 * dot02 - dot01 * dot12) * invDenom;
    const double v = (dot00 * dot12 - dot01 * dot02) * invDenom;
    return {1.0 - u - v, v, u};
}

class RootProjector
{
  public:
    explicit RootProjector(const SurfaceOutput& data)
    {
        for (size_t t = 0; t < data.Index.size(); t += 3)
        {
            const uint32_t i0 = data.Index[t];
            const uint32_t i1 = data.Index[t + 1];
            const uint32_t i2 = data.Index[t + 2];
            Tri tri;
            tri.A = {data.Position[3 * i0], data.Position[3 * i0 + 1], data.Position[3 * i0 + 2]};
            tri.B = {data.Position[3 * i1], data.Position[3 * i1 + 1], data.Position[3 * i1 + 2]};
            tri.C = {data.Position[3 * i2], data.Position[3 * i2 + 1], data.Position[3 * i2 + 2]};
            tri.RA = {data.Root[3 * i0], data.Root[3 * i0 + 1], data.Root[3 * i0 + 2]};
            tri.RB = {data.Root[3 * i1], data.Root[3 * i1 + 1], data.Root[3 * i1 + 2]};
            tri.RC = {data.Root[3 * i2], data.Root[3 * i2 + 1], data.Root[3 * i2 + 2]};
            tri.NA = {data.BaseNormal[3 * i0], data.BaseNormal[3 * i0 + 1], data.BaseNormal[3 * i0 + 2]};
            tri.NB = {data.BaseNormal[3 * i1], data.BaseNormal[3 * i1 + 1], data.BaseNormal[3 * i1 + 2]};
            tri.NC = {data.BaseNormal[3 * i2], data.BaseNormal[3 * i2 + 1], data.BaseNormal[3 * i2 + 2]};
            const int minX = static_cast<int>(std::floor(std::min({tri.A.x, tri.B.x, tri.C.x}) / kCellSize));
            const int maxX = static_cast<int>(std::floor(std::max({tri.A.x, tri.B.x, tri.C.x}) / kCellSize));
            const int minY = static_cast<int>(std::floor(std::min({tri.A.y, tri.B.y, tri.C.y}) / kCellSize));
            const int maxY = static_cast<int>(std::floor(std::max({tri.A.y, tri.B.y, tri.C.y}) / kCellSize));
            const int minZ = static_cast<int>(std::floor(std::min({tri.A.z, tri.B.z, tri.C.z}) / kCellSize));
            const int maxZ = static_cast<int>(std::floor(std::max({tri.A.z, tri.B.z, tri.C.z}) / kCellSize));
            const uint32_t id = static_cast<uint32_t>(m_Tris.size());
            m_Tris.push_back(tri);
            for (int x = minX; x <= maxX; ++x)
                for (int y = minY; y <= maxY; ++y)
                    for (int z = minZ; z <= maxZ; ++z)
                        m_Grid[{x, y, z}].push_back(id);
        }
    }

    void Project(glm::dvec3& point) const
    {
        const int cx = static_cast<int>(std::floor(point.x / kCellSize));
        const int cy = static_cast<int>(std::floor(point.y / kCellSize));
        const int cz = static_cast<int>(std::floor(point.z / kCellSize));
        const Tri* bestTri = nullptr;
        glm::dvec3 bestPt{0.0};
        double bestDistSq = std::numeric_limits<double>::infinity();
        for (int dx = -1; dx <= 1; ++dx)
        {
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dz = -1; dz <= 1; ++dz)
                {
                    auto it = m_Grid.find({cx + dx, cy + dy, cz + dz});
                    if (it == m_Grid.end())
                        continue;
                    for (uint32_t id : it->second)
                    {
                        const Tri& tri = m_Tris[id];
                        const glm::dvec3 candidate = ClosestPointOnTriangle(point, tri.A, tri.B, tri.C);
                        const glm::dvec3 diff = candidate - point;
                        const double d2 = glm::dot(diff, diff);
                        if (d2 < bestDistSq)
                        {
                            bestDistSq = d2;
                            bestTri = &tri;
                            bestPt = candidate;
                        }
                    }
                }
            }
        }
        if (!bestTri)
            return;
        const glm::dvec3 bary = BarycentricCoords(bestPt, bestTri->A, bestTri->B, bestTri->C);
        glm::dvec3 baseNormal = bestTri->NA * bary.x + bestTri->NB * bary.y + bestTri->NC * bary.z;
        const double nl = glm::length(baseNormal);
        if (nl > 0.0)
            baseNormal /= nl;
        point = bestTri->RA * bary.x + bestTri->RB * bary.y + bestTri->RC * bary.z + baseNormal * 0.0005;
    }

  private:
    struct CellKey
    {
        int X = 0, Y = 0, Z = 0;
        bool operator==(const CellKey&) const = default;
    };
    struct CellKeyDigest
    {
        size_t operator()(const CellKey& k) const noexcept
        {
            uint64_t h = GameEngine::Hashing::kFnv1a64OffsetBasis;
            h = GameEngine::Hashing::Fnv1a64Value(h, k.X);
            h = GameEngine::Hashing::Fnv1a64Value(h, k.Y);
            h = GameEngine::Hashing::Fnv1a64Value(h, k.Z);
            return static_cast<size_t>(h);
        }
    };
    struct Tri
    {
        glm::dvec3 A, B, C, RA, RB, RC, NA, NB, NC;
    };
    static constexpr double kCellSize = 0.06;
    std::vector<Tri> m_Tris;
    FastHashMap<CellKey, std::vector<uint32_t>, CellKeyDigest> m_Grid;
};

// ---------------------------------------------------------------------------
// GLB Encoder (surface-glb.mjs with neutral atlas pre-fill & non-mip tufts)
// ---------------------------------------------------------------------------
std::vector<uint8_t> EncodePatchGlb(const std::vector<PatchTriangle>& triangles, const glm::dvec3& center,
                                    const glm::dmat3& inverse, const glm::dmat3& toLocalNormal,
                                    const SurfaceGrain& grain, const std::vector<NativeMossTuftInstance>* tufts,
                                    const CoatCharts* charts)
{
    size_t coats = triangles.size();
    for (size_t i = 0; i < triangles.size(); ++i)
    {
        if (!triangles[i][0].IsCoat)
        {
            coats = i;
            break;
        }
    }
    const bool isCoat = coats > 0;
    constexpr uint32_t kCoatTile = 32;
    constexpr uint32_t kDetailTile = 4;
    const double ratio = static_cast<double>(kDetailTile) / static_cast<double>(kCoatTile);
    const double totalCellsEq = static_cast<double>(coats) +
                                static_cast<double>(triangles.size() - coats) * ratio * ratio;
    const uint32_t width = kCoatTile * static_cast<uint32_t>(std::max(1.0, std::ceil(std::sqrt(totalCellsEq))));
    const uint32_t coatCols = width / kCoatTile;
    const uint32_t coatHeight = static_cast<uint32_t>(std::ceil(static_cast<double>(coats) / coatCols)) * kCoatTile;
    const uint32_t detailCols = width / kDetailTile;
    const size_t detailCount = triangles.size() - coats;
    const uint32_t height =
        coatHeight + static_cast<uint32_t>(std::ceil(static_cast<double>(detailCount) / detailCols)) * kDetailTile;

    const size_t texelCount = static_cast<size_t>(width) * height;
    std::vector<uint8_t> pixels(texelCount * 4, 0);
    std::vector<uint8_t> normals(texelCount * 4, 0);
    std::vector<uint8_t> roughness(texelCount * 4, 0);

    // Pre-fill entire normal map with neutral (0, 0, 1) and roughness map with AO=1, roughness=0.85, metallic=0.
    for (size_t i = 0; i < texelCount; ++i)
    {
        const size_t j = 4 * i;
        normals[j] = 128;
        normals[j + 1] = 128;
        normals[j + 2] = 255;
        normals[j + 3] = 255;
        roughness[j] = 255;
        roughness[j + 1] = 217;
        roughness[j + 2] = 0;
        roughness[j + 3] = 255;
    }

    std::vector<float> pos;
    std::vector<float> norm;
    std::vector<float> uv;
    pos.reserve(triangles.size() * 9);
    norm.reserve(triangles.size() * 9);
    uv.reserve(triangles.size() * 6);
    glm::dvec3 boundsMin(std::numeric_limits<double>::infinity());
    glm::dvec3 boundsMax(-std::numeric_limits<double>::infinity());
    std::vector<std::string> keys;
    if (isCoat)
        keys.reserve(coats);

    uint64_t sumR = 0, sumG = 0, sumB = 0, rgbCount = 0;
    auto accumulateTileMean = [&](uint32_t ox, uint32_t oy, uint32_t tile)
    {
        for (uint32_t y = 0; y < tile; ++y)
        {
            for (uint32_t x = 0; x < tile; ++x)
            {
                const size_t j = 4 * (static_cast<size_t>(oy + y) * width + ox + x);
                if (isCoat && pixels[j + 3] == 0)
                    continue;
                sumR += pixels[j];
                sumG += pixels[j + 1];
                sumB += pixels[j + 2];
                ++rgbCount;
            }
        }
    };

    for (size_t t = 0; t < triangles.size(); ++t)
    {
        const auto& vertices = triangles[t];
        const bool coat = t < coats;
        const uint32_t tile = coat ? kCoatTile : kDetailTile;
        const size_t cell = coat ? t : (t - coats);
        const uint32_t cols = coat ? coatCols : detailCols;
        const uint32_t ox = static_cast<uint32_t>(cell % cols) * tile;
        const uint32_t oy = static_cast<uint32_t>(cell / cols) * tile + (coat ? 0u : coatHeight);

        // Invert the GLB importer's X mirror so every triangle returns to its sampled host position.
        for (int i : {0, 2, 1})
        {
            const auto& v = vertices[i];
            glm::dvec3 point = inverse * (v.P - center);
            glm::dvec3 normal = toLocalNormal * v.N;
            const double nl = glm::length(normal);
            if (nl > 0.0)
                normal /= nl;
            point.x = -point.x;
            normal.x = -normal.x;
            pos.push_back(static_cast<float>(point.x));
            pos.push_back(static_cast<float>(point.y));
            pos.push_back(static_cast<float>(point.z));
            norm.push_back(static_cast<float>(normal.x));
            norm.push_back(static_cast<float>(normal.y));
            norm.push_back(static_cast<float>(normal.z));
            uv.push_back(static_cast<float>((static_cast<double>(ox) + (i == 1 ? tile - 1.5 : 1.5)) / width));
            uv.push_back(static_cast<float>((static_cast<double>(oy) + (i == 2 ? tile - 1.5 : 1.5)) / height));
            for (int c = 0; c < 3; ++c)
            {
                boundsMin[c] = std::min(boundsMin[c], point[c]);
                boundsMax[c] = std::max(boundsMax[c], point[c]);
            }
        }

        if (coat)
        {
            const std::string key = ComputeChartKey(vertices);
            keys.push_back(key);
            if (charts && charts->Copy(key, {&pixels, &normals, &roughness}, ox, oy, width))
            {
                accumulateTileMean(ox, oy, tile);
                continue;
            }
        }

        const glm::dvec3 uAxis = vertices[1].P - vertices[0].P;
        const glm::dvec3 vAxis = vertices[2].P - vertices[0].P;
        for (uint32_t y = 0; y < tile; ++y)
        {
            for (uint32_t x = 0; x < tile; ++x)
            {
                double b = std::max(0.0, (static_cast<double>(x) - 1.0) / static_cast<double>(tile - 3));
                double c = std::max(0.0, (static_cast<double>(y) - 1.0) / static_cast<double>(tile - 3));
                const double sum = std::max(1.0, b + c);
                b /= sum;
                c /= sum;
                const double a = 1.0 - b - c;
                const size_t j = 4 * (static_cast<size_t>(oy + y) * width + ox + x);
                const bool useInk = coat;
                InkSample ink{};
                if (useInk)
                    ink = EvaluateSurfaceInk(grain, vertices, glm::dvec3(a, b, c));

                for (int k = 0; k < 4; ++k)
                {
                    const double val = std::max(
                        0.0, useInk ? ink.Rgba[k]
                                    : (vertices[0].Rgba[k] * a + vertices[1].Rgba[k] * b + vertices[2].Rgba[k] * c));
                    pixels[j + k] = (k == 3) ? static_cast<uint8_t>(std::clamp(std::lround(255.0 * std::min(1.0, val)), 0L, 255L))
                                             : LinearToSrgbByte(val);
                }

                glm::dvec3 tangentNormal(0.0, 0.0, 1.0);
                if (useInk)
                {
                    glm::dvec3 axis = vertices[0].N * a + vertices[1].N * b + vertices[2].N * c;
                    const double al = glm::length(axis);
                    axis = (al > 0.0) ? (axis / al) : glm::dvec3(0.0, 1.0, 0.0);
                    glm::dvec3 tangent = uAxis - axis * glm::dot(uAxis, axis);
                    const double tl = glm::length(tangent);
                    tangent = (tl > 0.0) ? (tangent / tl) : glm::dvec3(1.0, 0.0, 0.0);
                    glm::dvec3 bitangent = glm::cross(axis, tangent);
                    if (glm::dot(bitangent, vAxis) < 0.0)
                        bitangent = -bitangent;
                    // glTF 2.0 normal maps point +G toward -V (image up), opposite vAxis (+V).
                    tangentNormal = {glm::dot(ink.Normal, tangent), -glm::dot(ink.Normal, bitangent),
                                     glm::dot(ink.Normal, axis)};
                }
                for (int k = 0; k < 3; ++k)
                {
                    normals[j + k] = static_cast<uint8_t>(
                        std::clamp(std::lround(127.5 * (1.0 + tangentNormal[k])), 0L, 255L));
                }
                normals[j + 3] = 255;
                roughness[j] = 255;
                roughness[j + 1] = static_cast<uint8_t>(
                    std::clamp(std::lround(255.0 * (useInk ? ink.Roughness : 0.851)), 0L, 255L));
                roughness[j + 2] = 0;
                roughness[j + 3] = 255;
            }
        }
        accumulateTileMean(ox, oy, tile);
    }

    // Fill unused grid cells with mean RGB and alpha 0 (coat) / 255 (tuft) so filtering never bleeds zeros.
    const uint8_t meanR = rgbCount ? static_cast<uint8_t>(std::lround(static_cast<double>(sumR) / rgbCount)) : 0;
    const uint8_t meanG = rgbCount ? static_cast<uint8_t>(std::lround(static_cast<double>(sumG) / rgbCount)) : 0;
    const uint8_t meanB = rgbCount ? static_cast<uint8_t>(std::lround(static_cast<double>(sumB) / rgbCount)) : 0;
    const uint8_t fillAlpha = isCoat ? 0 : 255;
    const size_t coatCells = static_cast<size_t>(coatHeight / kCoatTile) * coatCols;
    for (size_t cell = coats; cell < coatCells; ++cell)
    {
        const uint32_t ox = static_cast<uint32_t>(cell % coatCols) * kCoatTile;
        const uint32_t oy = static_cast<uint32_t>(cell / coatCols) * kCoatTile;
        for (uint32_t y = 0; y < kCoatTile; ++y)
            for (uint32_t x = 0; x < kCoatTile; ++x)
            {
                const size_t j = 4 * (static_cast<size_t>(oy + y) * width + ox + x);
                pixels[j] = meanR;
                pixels[j + 1] = meanG;
                pixels[j + 2] = meanB;
                pixels[j + 3] = fillAlpha;
            }
    }
    const size_t detailCells = static_cast<size_t>((height - coatHeight) / kDetailTile) * detailCols;
    for (size_t cell = detailCount; cell < detailCells; ++cell)
    {
        const uint32_t ox = static_cast<uint32_t>(cell % detailCols) * kDetailTile;
        const uint32_t oy = coatHeight + static_cast<uint32_t>(cell / detailCols) * kDetailTile;
        for (uint32_t y = 0; y < kDetailTile; ++y)
            for (uint32_t x = 0; x < kDetailTile; ++x)
            {
                const size_t j = 4 * (static_cast<size_t>(oy + y) * width + ox + x);
                pixels[j] = meanR;
                pixels[j + 1] = meanG;
                pixels[j + 2] = meanB;
                pixels[j + 3] = fillAlpha;
            }
    }

    // Build GLB binary buffer
    std::vector<uint8_t> bin;
    nlohmann::json views = nlohmann::json::array();
    auto appendBlock = [&](const uint8_t* data, size_t len) -> size_t
    {
        const size_t offset = bin.size();
        views.push_back({{"buffer", 0}, {"byteOffset", offset}, {"byteLength", len}});
        bin.insert(bin.end(), data, data + len);
        const size_t pad = (4 - (len % 4)) % 4;
        bin.insert(bin.end(), pad, 0);
        return views.size() - 1;
    };

    const size_t posView = appendBlock(reinterpret_cast<const uint8_t*>(pos.data()), pos.size() * sizeof(float));
    const size_t normView = appendBlock(reinterpret_cast<const uint8_t*>(norm.data()), norm.size() * sizeof(float));
    const size_t uvView = appendBlock(reinterpret_cast<const uint8_t*>(uv.data()), uv.size() * sizeof(float));

    const auto pngBase = Image::EncodePng(pixels, width, height);
    const auto pngNorm = Image::EncodePng(normals, width, height);
    const auto pngRough = Image::EncodePng(roughness, width, height);
    if (pngBase.empty() || pngNorm.empty() || pngRough.empty())
        return {};

    nlohmann::json images = nlohmann::json::array();
    images.push_back({{"bufferView", appendBlock(pngBase.data(), pngBase.size())}, {"mimeType", "image/png"}});
    images.push_back({{"bufferView", appendBlock(pngNorm.data(), pngNorm.size())}, {"mimeType", "image/png"}});
    images.push_back({{"bufferView", appendBlock(pngRough.data(), pngRough.size())}, {"mimeType", "image/png"}});

    nlohmann::json asset{{"version", "2.0"}, {"generator", "Lucia WeedsJS native surface brush"}};
    if (!keys.empty())
    {
        nlohmann::json tuftJson = nlohmann::json::array();
        if (tufts)
        {
            for (const auto& t : *tufts)
            {
                std::vector<float> elements;
                elements.reserve(9);
                for (int col = 0; col < 3; ++col)
                    for (int row = 0; row < 3; ++row)
                        elements.push_back(t.Basis[col][row]);
                tuftJson.push_back({{"model", t.ModelFile},
                                    {"position", {t.Position.x, t.Position.y, t.Position.z}},
                                    {"basis", std::move(elements)},
                                    {"color", {t.Color.r, t.Color.g, t.Color.b}}});
            }
        }
        asset["extras"] = {{"mossCharts", keys}, {"mossTufts", std::move(tuftJson)}};
    }

    const size_t vertexCount = pos.size() / 3;
    nlohmann::json doc{
        {"asset", std::move(asset)},
        {"scene", 0},
        {"scenes", nlohmann::json::array({{{"nodes", nlohmann::json::array({0})}}})},
        {"nodes", nlohmann::json::array({{{"mesh", 0}}})},
        {"meshes",
         nlohmann::json::array({{{"primitives",
                                  nlohmann::json::array({{{"attributes",
                                                           {{"POSITION", 0}, {"NORMAL", 1}, {"TEXCOORD_0", 2}}},
                                                          {"material", 0}}})}}})},
        {"materials",
         nlohmann::json::array({{{"name", isCoat ? "Surface moss" : "Moss tuft"},
                                 {"alphaMode", isCoat ? "BLEND" : "OPAQUE"},
                                 {"doubleSided", true},
                                 {"normalTexture", {{"index", 1}}},
                                 {"pbrMetallicRoughness",
                                  {{"baseColorTexture", {{"index", 0}}},
                                   {"metallicRoughnessTexture", {{"index", 2}}},
                                   {"metallicFactor", 0},
                                   {"roughnessFactor", 1}}}}})},
        // Opaque 4x4 tuft tiles use LINEAR (9729) so mipmaps never bleed across adjacent tiles.
        {"samplers", nlohmann::json::array({{{"magFilter", 9729},
                                             {"minFilter", isCoat ? 9987 : 9729},
                                             {"wrapS", 33071},
                                             {"wrapT", 33071}}})},
        {"textures", nlohmann::json::array({{{"source", 0}, {"sampler", 0}},
                                            {{"source", 1}, {"sampler", 0}},
                                            {{"source", 2}, {"sampler", 0}}})},
        {"images", std::move(images)},
        {"buffers", nlohmann::json::array({{{"byteLength", bin.size()}}})},
        {"bufferViews", std::move(views)},
        {"accessors",
         nlohmann::json::array({{{"bufferView", posView},
                                 {"componentType", 5126},
                                 {"count", vertexCount},
                                 {"type", "VEC3"},
                                 {"min", {boundsMin.x, boundsMin.y, boundsMin.z}},
                                 {"max", {boundsMax.x, boundsMax.y, boundsMax.z}}},
                                {{"bufferView", normView},
                                 {"componentType", 5126},
                                 {"count", vertexCount},
                                 {"type", "VEC3"}},
                                {{"bufferView", uvView},
                                 {"componentType", 5126},
                                 {"count", vertexCount},
                                 {"type", "VEC2"}}})},
    };

    std::string jsonStr = doc.dump();
    while ((jsonStr.size() % 4) != 0)
        jsonStr.push_back(' ');

    const uint32_t totalLen = static_cast<uint32_t>(28 + jsonStr.size() + bin.size());
    std::vector<uint8_t> glb;
    glb.reserve(totalLen);
    glb.insert(glb.end(), {'g', 'l', 'T', 'F'});
    AppendU32LE(glb, 2u);
    AppendU32LE(glb, totalLen);
    AppendU32LE(glb, static_cast<uint32_t>(jsonStr.size()));
    glb.insert(glb.end(), {'J', 'S', 'O', 'N'});
    glb.insert(glb.end(), jsonStr.begin(), jsonStr.end());
    AppendU32LE(glb, static_cast<uint32_t>(bin.size()));
    glb.insert(glb.end(), {'B', 'I', 'N', '\0'});
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

std::string PublishGlb(const std::filesystem::path& directory, const std::vector<uint8_t>& bytes,
                       std::string_view prefix, std::string* outError)
{
    const std::string_view byteView(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const std::string file = std::string(prefix) + BytesToHex(GameEngine::Hashing::Sha256(byteView)) + ".glb";
    const auto dest = directory / file;
    std::error_code ec;
    if (!std::filesystem::exists(dest, ec))
    {
        const auto tmp = directory / ("." + file + "." + GUID::Generate().ToString() + ".tmp");
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out)
            {
                if (outError)
                    *outError = "Failed to open temporary GLB for writing: " + tmp.string();
                return {};
            }
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            out.close();
            if (out.fail())
            {
                std::filesystem::remove(tmp, ec);
                if (outError)
                    *outError = "Failed to write temporary GLB: " + tmp.string();
                return {};
            }
        }
        std::filesystem::rename(tmp, dest, ec);
        if (ec)
        {
            std::filesystem::remove(tmp, ec);
            if (!std::filesystem::exists(dest, ec))
            {
                if (outError)
                    *outError = "Failed to publish GLB: " + dest.string();
                return {};
            }
        }
    }
    return file;
}

size_t FindClosestStamp(const glm::dvec3& p, const std::vector<StampContext>& stamps, bool coatOnly)
{
    size_t owner = 0;
    double best = std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < stamps.size(); ++i)
    {
        if (coatOnly && stamps[i].MossOnly)
            continue;
        const glm::dvec3 d = p - stamps[i].Center;
        const double score = glm::dot(d, d) / std::max(1e-12, stamps[i].Radius * stamps[i].Radius);
        if (score < best)
        {
            best = score;
            owner = i;
        }
    }
    return owner;
}

} // namespace

namespace NativeMossBaker
{

bool Bake(const NativeMossHostMesh& host, std::span<const NativeMossStamp> rawStamps,
          const std::filesystem::path& outputDirectory, std::vector<NativeMossBakeResult>& outResults,
          std::string* outError)
{
    outResults.assign(rawStamps.size(), {});
    if (rawStamps.empty() || host.Positions.size() < 9 || host.Indices.size() < 3)
        return true;

    std::error_code ec;
    std::filesystem::create_directories(outputDirectory, ec);
    if (ec)
    {
        if (outError)
            *outError = "Cannot create moss output directory: " + ec.message();
        return false;
    }

    SurfaceBounds bounds;
    std::vector<StampContext> stamps;
    stamps.reserve(rawStamps.size());
    bool anyTarget = false;
    bool anyCoatTarget = false;
    bool anyMossOnlyTarget = false;
    bool hasMossOnly = false;
    double maxDensity = 0.0;

    for (const auto& raw : rawStamps)
    {
        StampContext ctx;
        ctx.Raw = raw;
        for (int col = 0; col < 3; ++col)
            for (int row = 0; row < 3; ++row)
                ctx.Basis[col][row] = static_cast<double>(raw.Basis[col][row]);
        const double det = glm::determinant(ctx.Basis);
        if (!std::isfinite(det) || std::abs(det) < 1e-16)
        {
            if (outError)
                *outError = "Stamp basis is singular";
            return false;
        }
        ctx.Inverse = glm::inverse(ctx.Basis);
        ctx.ToLocalNormal = glm::transpose(ctx.Basis);
        ctx.Center = {raw.Position.x, raw.Position.y, raw.Position.z};
        ctx.Radius = glm::length(ctx.Basis[0]) * 0.5;
        ctx.Density = std::isfinite(raw.Density) ? std::max(0.0, static_cast<double>(raw.Density)) : 1.0;
        ctx.MossOnly = raw.MossOnly;
        ctx.Bake = raw.Bake;
        ctx.SpeciesIndex = raw.Preset < std::size(kSpeciesPresetMap) ? kSpeciesPresetMap[raw.Preset] : 0;

        SurfaceBounds sbox;
        sbox.ExpandByPoint(ctx.Center);
        sbox.ExpandByScalar(ctx.Radius + 0.09);
        bounds.ExpandByPoint(sbox.Min);
        bounds.ExpandByPoint(sbox.Max);

        anyTarget |= ctx.Bake;
        anyCoatTarget |= (ctx.Bake && !ctx.MossOnly);
        anyMossOnlyTarget |= (ctx.Bake && ctx.MossOnly);
        hasMossOnly |= ctx.MossOnly;
        maxDensity = std::max(maxDensity, ctx.Density);
        stamps.push_back(std::move(ctx));
    }

    if (!anyTarget)
        return true;

    auto net = GetOrBuildSurfaceNet(host, bounds, kSpacing, outError);
    if (!net)
        return false;

    SurfaceField field(net, kDefaultSeed);
    const std::optional<SurfaceFieldSnapshot> initialFieldState =
        (hasMossOnly && anyCoatTarget) ? std::make_optional(field.Snapshot()) : std::nullopt;

    auto nearAnyTarget = [&](const StampContext& s, bool coatOnly) -> bool
    {
        for (const auto& t : stamps)
        {
            if (!t.Bake || (coatOnly && t.MossOnly))
                continue;
            if (glm::length(t.Center - s.Center) <= t.Radius + s.Radius + 0.18)
                return true;
        }
        return false;
    };

    for (const auto& s : stamps)
    {
        if (!s.Bake && !nearAnyTarget(s, false))
            continue;
        field.Paint(s.Center, s.Raw.FaceIndex, s.Radius, s.SpeciesIndex,
                    Math::Clamp01(static_cast<double>(s.Raw.Opacity)));
    }

    const double detailDensity = std::max(0.0, 2074.0 * maxDensity);
    const uint32_t maxTufts = static_cast<uint32_t>(std::min(
        100000.0, std::max(0.0, std::round(std::max(4240.0, net->SurfaceArea * 2074.0) * maxDensity))));
    const SurfaceOutput nearData = field.BuildNearData(maxTufts, detailDensity, 1.0);
    const SurfaceGrain& grain = CachedSurfacePixels();

    std::unique_ptr<RootProjector> rootProjector;
    if (anyMossOnlyTarget)
        rootProjector = std::make_unique<RootProjector>(nearData);

    // Emit 3D tuft instances and shared non-mip Tuft-*.glb templates.
    const glm::dmat3 identityMat(1.0);
    const glm::dvec3 zeroVec(0.0);
    for (const auto& batch : nearData.Tufts)
    {
        const auto& tmpl = batch.Template;
        double templateScale = 1.0;
        for (float c : tmpl.Color)
        {
            if (std::isfinite(c) && static_cast<double>(c) > templateScale)
                templateScale = static_cast<double>(c);
        }

        std::string tuftModelFile;
        for (size_t i = 0; i < batch.Count; ++i)
        {
            const float* m = batch.Matrix.data() + 16 * i;
            glm::dvec3 center(m[12], m[13], m[14]);
            const size_t ownerIdx = FindClosestStamp(center, stamps, false);
            auto& owner = stamps[ownerIdx];
            if (!owner.Bake)
                continue;
            if (maxDensity > 0.0 && owner.Density < maxDensity)
            {
                const int32_t h = CellSeed(
                    kDefaultSeed, static_cast<int32_t>(std::lround(center.x * 1e4)),
                    static_cast<int32_t>(std::lround(center.y * 1e4)) ^
                        static_cast<int32_t>(static_cast<uint32_t>(std::lround(center.z * 1e4)) * 0x9e3779b1u));
                if (static_cast<double>(static_cast<uint32_t>(h)) / 4294967296.0 >= owner.Density / maxDensity)
                    continue;
            }
            if (owner.MossOnly && rootProjector)
                rootProjector->Project(center);
            if (tuftModelFile.empty())
            {
                const size_t vCount = tmpl.Position.size() / 3;
                std::vector<PatchVertex> verts(vCount);
                for (size_t j = 0; j < vCount; ++j)
                {
                    verts[j].P = {tmpl.Position[3 * j], tmpl.Position[3 * j + 1], tmpl.Position[3 * j + 2]};
                    verts[j].N = {tmpl.Normal[3 * j], tmpl.Normal[3 * j + 1], tmpl.Normal[3 * j + 2]};
                    verts[j].Rgba = {static_cast<double>(tmpl.Color[3 * j]) / templateScale,
                                     static_cast<double>(tmpl.Color[3 * j + 1]) / templateScale,
                                     static_cast<double>(tmpl.Color[3 * j + 2]) / templateScale, 1.0};
                    verts[j].IsCoat = false;
                }
                std::vector<PatchTriangle> tris;
                tris.reserve(tmpl.Index.size() / 3);
                for (size_t j = 0; j < tmpl.Index.size(); j += 3)
                    tris.push_back({verts[tmpl.Index[j]], verts[tmpl.Index[j + 1]], verts[tmpl.Index[j + 2]]});
                const auto glb = EncodePatchGlb(tris, zeroVec, identityMat, identityMat, grain, nullptr, nullptr);
                if (glb.empty())
                {
                    if (outError)
                        *outError = "Failed to encode tuft GLB";
                    return false;
                }
                tuftModelFile = PublishGlb(outputDirectory, glb, "Tuft-", outError);
                if (tuftModelFile.empty())
                    return false;
            }

            glm::dvec3 rawRgb(0.0);
            for (int k = 0; k < 3; ++k)
            {
                const double val = static_cast<double>(batch.Color[3 * i + k]) * templateScale;
                rawRgb[k] = std::isfinite(val) ? std::max(0.0, val) : 0.0;
            }
            const double maxChannel = std::max({rawRgb[0], rawRgb[1], rawRgb[2]});
            if (maxChannel > 1.0)
            {
                rawRgb[0] /= maxChannel;
                rawRgb[1] /= maxChannel;
                rawRgb[2] /= maxChannel;
            }

            glm::dmat3 tuftMat;
            for (int col = 0; col < 3; ++col)
                for (int row = 0; row < 3; ++row)
                    tuftMat[col][row] = static_cast<double>(m[col * 4 + row]);
            const glm::dmat3 localBasis = owner.Inverse * tuftMat;
            const glm::dvec3 localPos = owner.Inverse * (center - owner.Center);

            NativeMossTuftInstance inst;
            inst.ModelFile = tuftModelFile;
            inst.Position = Mathematics::Vector3(static_cast<float>(localPos.x), static_cast<float>(localPos.y),
                                                 static_cast<float>(localPos.z));
            for (int col = 0; col < 3; ++col)
                for (int row = 0; row < 3; ++row)
                    inst.Basis[col][row] = static_cast<float>(localBasis[col][row]);
            inst.Color = ColorLinear(static_cast<float>(rawRgb[0]), static_cast<float>(rawRgb[1]),
                                     static_cast<float>(rawRgb[2]), 1.0f);
            owner.Tufts.push_back(std::move(inst));
        }
    }

    // Build coat triangles (re-evaluating without mossOnly stamps so they never alter neighboring coats).
    if (anyCoatTarget)
    {
        SurfaceOutput coatHolder;
        const SurfaceOutput* coatData = &nearData;
        if (hasMossOnly && initialFieldState)
        {
            field.Restore(*initialFieldState);
            for (const auto& s : stamps)
            {
                if (s.MossOnly)
                    continue;
                if (!s.Bake && !nearAnyTarget(s, true))
                    continue;
                field.Paint(s.Center, s.Raw.FaceIndex, s.Radius, s.SpeciesIndex,
                            Math::Clamp01(static_cast<double>(s.Raw.Opacity)));
            }
            coatHolder = field.BuildNearData(0, 0.0, 1.0);
            coatData = &coatHolder;
        }

        const size_t coatVertexCount = coatData->Position.size() / 3;
        std::vector<PatchVertex> cachedVertices;
        cachedVertices.reserve(coatVertexCount);
        constexpr uint32_t kInvalidSlot = std::numeric_limits<uint32_t>::max();
        std::vector<uint32_t> vertexSlots(coatVertexCount, kInvalidSlot);
        auto getCoatVertexIndex = [&](uint32_t i) -> uint32_t
        {
            if (vertexSlots[i] != kInvalidSlot)
                return vertexSlots[i];
            PatchVertex v;
            v.P = {coatData->Position[3 * i], coatData->Position[3 * i + 1], coatData->Position[3 * i + 2]};
            v.N = {coatData->Normal[3 * i], coatData->Normal[3 * i + 1], coatData->Normal[3 * i + 2]};
            const glm::dvec3 root(coatData->Root[3 * i], coatData->Root[3 * i + 1], coatData->Root[3 * i + 2]);
            const glm::dvec3 baseN(coatData->BaseNormal[3 * i], coatData->BaseNormal[3 * i + 1],
                                   coatData->BaseNormal[3 * i + 2]);
            v.Print = root + (v.P - root) * 0.782;
            v.Axis = baseN + (v.N - baseN) * 0.842;
            v.Mass = coatData->Layer[4 * i];
            v.Moisture = coatData->Layer[4 * i + 1];
            v.Crust = coatData->Layer[4 * i + 2];
            v.Rgba = {coatData->Color[3 * i], coatData->Color[3 * i + 1], coatData->Color[3 * i + 2], 1.0};
            v.IsCoat = true;
            const uint32_t slot = static_cast<uint32_t>(cachedVertices.size());
            cachedVertices.push_back(v);
            vertexSlots[i] = slot;
            return slot;
        };

        for (size_t t = 0; t < coatData->Index.size(); t += 3)
        {
            const uint32_t s0 = getCoatVertexIndex(coatData->Index[t]);
            const uint32_t s1 = getCoatVertexIndex(coatData->Index[t + 1]);
            const uint32_t s2 = getCoatVertexIndex(coatData->Index[t + 2]);
            const PatchVertex& v0 = cachedVertices[s0];
            const PatchVertex& v1 = cachedVertices[s1];
            const PatchVertex& v2 = cachedVertices[s2];
            if (v0.Mass <= 0.036 && v1.Mass <= 0.036 && v2.Mass <= 0.036)
                continue;
            const glm::dvec3 centroid = (v0.P + v1.P + v2.P) / 3.0;
            const size_t ownerIdx = FindClosestStamp(centroid, stamps, true);
            if (stamps[ownerIdx].Bake)
                stamps[ownerIdx].Triangles.push_back({v0, v1, v2});
        }
    }

    CoatCharts charts;
    for (const auto& s : stamps)
    {
        if (!s.Bake || s.MossOnly || s.Raw.PreviousModelFile.empty())
            continue;
        const std::filesystem::path prevPath(s.Raw.PreviousModelFile);
        if (prevPath.filename() != prevPath || prevPath.extension() != ".glb")
            continue;
        const auto full = outputDirectory / prevPath;
        if (std::filesystem::exists(full, ec))
            charts.Load(full);
    }

    for (size_t i = 0; i < stamps.size(); ++i)
    {
        const auto& s = stamps[i];
        outResults[i].Tufts = s.Tufts;
        if (!s.Bake || s.MossOnly || s.Triangles.empty())
            continue;
        const auto glb = EncodePatchGlb(s.Triangles, s.Center, s.Inverse, s.ToLocalNormal, grain, &s.Tufts, &charts);
        if (glb.empty())
        {
            if (outError)
                *outError = "Failed to encode coat GLB";
            return false;
        }
        const std::string file = PublishGlb(outputDirectory, glb, "", outError);
        if (file.empty())
            return false;
        outResults[i].ModelFile = file;
    }
    return true;
}

} // namespace NativeMossBaker

} // namespace GameEngine::Editor
