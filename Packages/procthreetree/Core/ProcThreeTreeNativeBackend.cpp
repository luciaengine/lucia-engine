#include "ProcThreeTreeNativeBackend.h"

#include "ProcThreeTreeBranchWelder.h"
#include "Stylized/Vegetation.h"
#include "Stylized/PlantIllustration.h"
#include "Assets/MeshLODGenerator.h"
#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ModelMaterialBridge.h"
#include "treegen/pbr.h"
#include "treegen/treegen.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <unordered_set>

namespace GameEngine::ProcThreeTree
{
namespace
{

const std::unordered_set<std::string>& GetNativeSpeciesSet()
{
    static const std::unordered_set<std::string> s_Set = [] {
        std::unordered_set<std::string> set;
        const uint32_t count = tg_species_count();
        set.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            if (const char* name = tg_species_name(i))
                set.emplace(name);
        }
        return set;
    }();
    return s_Set;
}

const std::unordered_set<std::string_view>& GetStudioOnlyKeys()
{
    static const std::unordered_set<std::string_view> s_Keys = {
        "branchSketch",
        "growth",
        "deadStubs",
        "epiphytes",
        "rootSite",
        "cutHeight",
        "shader",
        "phenology",
        "date",
        "branchCards",
        "vigour",
        "heightCap",
        "widthCap",
        "depthCap",
        "cardSpan",
        "leafRounding",
        "crownShade",
        "baseRoots",
        "patchCards",
        "crystalSize",
        "crystalCount",
        "accent",
        "clarity",
        "metal",
        "formation",
        "structure",
        "stone",
        "blockSize",
        "ledges",
        "taper",
        "rubble",
        "opening",
        "produceCut",
        "cutAt",
        "cutSize",
        "length",
        "girth",
        "shoulder",
        "bow",
        "bumps",
        "stem",
        "hairs",
        "tail",
        "ageing",
        "dirt",
        "spines",
        "cords",
        "barkColours",
        "leafCards",
        "cropCards",
        "details",
        "foliage",
    };
    return s_Keys;
}

bool IsCoarseBarkType(std::string_view barkType)
{
    return barkType == "furrowed" || barkType == "plate" || barkType == "ironbark" ||
           barkType == "stringybark" || barkType == "box" || barkType == "block" ||
           barkType == "diamond" || barkType == "cork" || barkType == "shaggy" ||
           barkType == "reticulate" || barkType == "fibrous" || barkType == "scaly";
}

bool IsPowerOfTwo(uint32_t v)
{
    return v > 0u && (v & (v - 1u)) == 0u;
}

float SrgbByteToLinear(uint8_t b)
{
    const float v = static_cast<float>(b) / 255.0f;
    return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
}

uint8_t LinearToSrgbByte(float value)
{
    const float v = std::clamp(value, 0.0f, 1.0f);
    const float s = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    return static_cast<uint8_t>(std::lround(std::clamp(s, 0.0f, 1.0f) * 255.0f));
}

bool IsPetalShape(std::string_view shape)
{
    return shape == "bloom" || shape == "flame" || shape == "magnolia" || shape == "floss" ||
           shape == "redbud" || shape == "raceme" || shape == "brush" || shape == "silk" ||
           shape == "wattle" || shape == "firebush" || shape == "rhododendron" ||
           shape == "apple" || shape == "citrus";
}

// treegen_pbr clamps TG_PBR_LEAF linear luminance to 0.25 (and TG_PBR_BARK to 0.50), which
// crushes bright blossoms, white flowers, fruit, snow, autumn gold, and pale bark into flat dark
// tones. Keep treegen_pbr's normal/ORM/scatter maps and coverage-preserved alpha mip chain, but
// restore the exact upstream painted sRGB RGB at level 0 and downsample RGB in linear space.
void RestorePaintedAlbedoRgbPreservingAlphaMips(GeneratedTexture& pbrAlbedo,
                                                const uint8_t* rawLevel0Rgba,
                                                uint32_t width,
                                                uint32_t height,
                                                bool weighByAlpha)
{
    if (!rawLevel0Rgba || width == 0u || height == 0u ||
        width != pbrAlbedo.Width || height != pbrAlbedo.Height || pbrAlbedo.Mips.empty())
    {
        return;
    }

    GeneratedMip& mip0 = pbrAlbedo.Mips[0];
    const size_t level0Texels = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (mip0.Width != width || mip0.Height != height || mip0.Data.size() < level0Texels * 4u)
        return;

    std::vector<float> curr(level0Texels * 4u);
    for (size_t i = 0u; i < level0Texels * 4u; i += 4u)
    {
        mip0.Data[i + 0u] = rawLevel0Rgba[i + 0u];
        mip0.Data[i + 1u] = rawLevel0Rgba[i + 1u];
        mip0.Data[i + 2u] = rawLevel0Rgba[i + 2u];
        curr[i + 0u] = SrgbByteToLinear(rawLevel0Rgba[i + 0u]);
        curr[i + 1u] = SrgbByteToLinear(rawLevel0Rgba[i + 1u]);
        curr[i + 2u] = SrgbByteToLinear(rawLevel0Rgba[i + 2u]);
        curr[i + 3u] = static_cast<float>(mip0.Data[i + 3u]) / 255.0f;
    }

    uint32_t prevW = width;
    uint32_t prevH = height;
    for (size_t level = 1u; level < pbrAlbedo.Mips.size(); ++level)
    {
        GeneratedMip& dst = pbrAlbedo.Mips[level];
        const size_t dstTexels = static_cast<size_t>(dst.Width) * static_cast<size_t>(dst.Height);
        if (dst.Width == 0u || dst.Height == 0u || dst.Data.size() < dstTexels * 4u)
            break;

        const uint32_t stepX = prevW > 1u ? 2u : 1u;
        const uint32_t stepY = prevH > 1u ? 2u : 1u;
        std::vector<float> next(dstTexels * 4u);
        for (uint32_t y = 0u; y < dst.Height; ++y)
        {
            for (uint32_t x = 0u; x < dst.Width; ++x)
            {
                float sum[3] = {0.0f, 0.0f, 0.0f};
                float plain[3] = {0.0f, 0.0f, 0.0f};
                float weight = 0.0f;
                for (uint32_t k = 0u; k < 4u; ++k)
                {
                    const uint32_t sx = std::min(x * stepX + (k & 1u), prevW - 1u);
                    const uint32_t sy = std::min(y * stepY + (k >> 1u), prevH - 1u);
                    const size_t si = (static_cast<size_t>(sy) * prevW + sx) * 4u;
                    const float a = curr[si + 3u];
                    const float w = weighByAlpha ? a : 1.0f;
                    for (int c = 0; c < 3; ++c)
                    {
                        sum[c] += curr[si + static_cast<size_t>(c)] * w;
                        plain[c] += curr[si + static_cast<size_t>(c)] * 0.25f;
                    }
                    weight += w;
                }
                const size_t di = (static_cast<size_t>(y) * dst.Width + x) * 4u;
                for (int c = 0; c < 3; ++c)
                {
                    const float val = weight > 1e-6f ? (sum[c] / weight)
                                                     : (weighByAlpha ? plain[c] : 0.0f);
                    next[di + static_cast<size_t>(c)] = val;
                    dst.Data[di + static_cast<size_t>(c)] = LinearToSrgbByte(val);
                }
                // Preserve treegen_pbr's coverage-adjusted alpha mip byte.
                next[di + 3u] = static_cast<float>(dst.Data[di + 3u]) / 255.0f;
            }
        }
        curr = std::move(next);
        prevW = dst.Width;
        prevH = dst.Height;
    }
}

std::array<float, 3> ParseHexColorLinear(std::string_view hex, std::array<float, 3> fallback)
{
    if (hex.size() != 7 || hex[0] != '#')
        return fallback;
    auto parsePair = [&](size_t idx) -> int {
        auto nibble = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        const int hi = nibble(hex[idx]);
        const int lo = nibble(hex[idx + 1]);
        return (hi < 0 || lo < 0) ? -1 : (hi << 4) | lo;
    };
    const int r = parsePair(1);
    const int g = parsePair(3);
    const int b = parsePair(5);
    if (r < 0 || g < 0 || b < 0)
        return fallback;
    return {
        SrgbByteToLinear(static_cast<uint8_t>(r)),
        SrgbByteToLinear(static_cast<uint8_t>(g)),
        SrgbByteToLinear(static_cast<uint8_t>(b)),
    };
}

void UpdateMeshBounds(Mesh& mesh)
{
    if (mesh.Vertices.empty())
    {
        std::fill_n(mesh.MinBounds, 3, 0.0f);
        std::fill_n(mesh.MaxBounds, 3, 0.0f);
        return;
    }
    std::fill_n(mesh.MinBounds, 3, std::numeric_limits<float>::max());
    std::fill_n(mesh.MaxBounds, 3, std::numeric_limits<float>::lowest());
    for (const Vertex& v : mesh.Vertices)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            mesh.MinBounds[axis] = std::min(mesh.MinBounds[axis], v.Position[axis]);
            mesh.MaxBounds[axis] = std::max(mesh.MaxBounds[axis], v.Position[axis]);
        }
    }
}

Mesh BuildCombinedMesh(const Mesh& wood, const Mesh& foliage, const Mesh& cutWood = {})
{
    Mesh combined{};
    combined.Name = "ProcThreeTreeCombined";
    combined.PrimitiveTopology = MeshPrimitiveTopology::Triangles;
    combined.Vertices.reserve(wood.Vertices.size() + foliage.Vertices.size() + cutWood.Vertices.size());
    combined.Indices.reserve(wood.Indices.size() + foliage.Indices.size() + cutWood.Indices.size());

    auto append = [&](const Mesh& part) {
        if (part.Vertices.empty() || part.Indices.empty())
            return;
        const uint32_t base = static_cast<uint32_t>(combined.Vertices.size());
        combined.Vertices.insert(combined.Vertices.end(), part.Vertices.begin(), part.Vertices.end());
        for (uint32_t idx : part.Indices)
            combined.Indices.push_back(idx + base);
    };

    append(wood);
    append(cutWood);
    append(foliage);

    UpdateMeshBounds(combined);
    return combined;
}

Mathematics::BoundingBox ComputeLhBounds(const Mesh& wood, const Mesh& foliage, const Mesh& cutWood = {})
{
    Mathematics::Vector3 minB(std::numeric_limits<float>::max(),
                              std::numeric_limits<float>::max(),
                              std::numeric_limits<float>::max());
    Mathematics::Vector3 maxB(std::numeric_limits<float>::lowest(),
                              std::numeric_limits<float>::lowest(),
                              std::numeric_limits<float>::lowest());
    bool any = false;
    auto expand = [&](const Mesh& m) {
        if (m.Vertices.empty())
            return;
        any = true;
        minB.x = std::min(minB.x, m.MinBounds[0]);
        minB.y = std::min(minB.y, m.MinBounds[1]);
        minB.z = std::min(minB.z, m.MinBounds[2]);
        maxB.x = std::max(maxB.x, m.MaxBounds[0]);
        maxB.y = std::max(maxB.y, m.MaxBounds[1]);
        maxB.z = std::max(maxB.z, m.MaxBounds[2]);
    };
    expand(wood);
    expand(cutWood);
    expand(foliage);
    if (!any)
        return Mathematics::BoundingBox{Mathematics::Vector3(0.0f, 0.0f, 0.0f),
                                        Mathematics::Vector3(0.5f, 0.5f, 0.5f)};
    Mathematics::BoundingBox box{};
    box.center = (minB + maxB) * 0.5f;
    box.halfExtents = (maxB - minB) * 0.5f;
    return box;
}

float DeterministicPhase(uint32_t index, float x, float y, float z)
{
    uint32_t h = index * 747796405u + 2891336453u;
    uint32_t xb = 0;
    uint32_t yb = 0;
    uint32_t zb = 0;
    std::memcpy(&xb, &x, sizeof(xb));
    std::memcpy(&yb, &y, sizeof(yb));
    std::memcpy(&zb, &z, sizeof(zb));
    h ^= (xb * 374761393u) ^ (yb * 668265263u) ^ (zb * 2147483647u);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

GeneratedTexture UnpackPbrMap(const tg_pbr_map& map, const char* name, bool srgb, bool repeat,
                              bool swizzleRoughAo)
{
    GeneratedTexture tex{};
    if (!map.texels || map.width == 0 || map.height == 0 || map.levels == 0 ||
        map.format != TG_PBR_FORMAT_RGBA8)
    {
        return tex;
    }

    tex.Name = name;
    tex.Width = map.width;
    tex.Height = map.height;
    tex.Srgb = srgb;
    tex.Repeat = repeat;
    tex.Mips.reserve(map.levels);

    uint32_t w = map.width;
    uint32_t h = map.height;
    size_t offset = 0;
    for (uint32_t level = 0; level < map.levels; ++level)
    {
        const size_t bytes = static_cast<size_t>(w) * h * 4u;
        if (offset + bytes > map.bytes)
            break;
        GeneratedMip mip{};
        mip.Width = w;
        mip.Height = h;
        mip.Data.resize(bytes);
        const uint8_t* src = map.texels + offset;
        if (swizzleRoughAo)
        {
            // treegen_pbr mask is (R=roughness, G=AO, B=metal, A=height).
            // Lucia shaders expect (R=AO, G=roughness, B=metal, A=height).
            for (size_t i = 0; i < bytes; i += 4u)
            {
                mip.Data[i] = src[i + 1u];
                mip.Data[i + 1u] = src[i];
                mip.Data[i + 2u] = src[i + 2u];
                mip.Data[i + 3u] = src[i + 3u];
            }
        }
        else
        {
            std::memcpy(mip.Data.data(), src, bytes);
        }
        tex.Mips.push_back(std::move(mip));
        offset += bytes;
        w = std::max(1u, w / 2u);
        h = std::max(1u, h / 2u);
    }
    return tex;
}

GeneratedTextureSet UnpackPbrMaterial(const tg_pbr_material& mat, const char* prefix, bool repeat)
{
    GeneratedTextureSet set{};
    const std::string p(prefix);
    set.Albedo = UnpackPbrMap(mat.base_colour, (p + "_albedo").c_str(), true, repeat, false);
    set.Normal = UnpackPbrMap(mat.normal, (p + "_normal").c_str(), false, repeat, false);
    set.Orm = UnpackPbrMap(mat.mask, (p + "_orm").c_str(), false, repeat, true);
    if (mat.surface == TG_PBR_LEAF || mat.surface == TG_PBR_SOIL || mat.surface == TG_PBR_WATER)
        set.Scatter = UnpackPbrMap(mat.scatter, (p + "_scatter").c_str(), true, repeat, false);
    return set;
}

Mesh ConvertNativePartToMesh(const tg_part& part, const char* meshName, bool isFoliage,
                             bool& outHasVertexColors)
{
    Mesh mesh{};
    mesh.Name = meshName;
    mesh.PrimitiveTopology = MeshPrimitiveTopology::Triangles;
    outHasVertexColors = false;

    if (part.vertex_count == 0u || part.index_count == 0u || !part.positions || !part.indices)
        return mesh;

    mesh.Vertices.resize(part.vertex_count);
    bool anyNonWhite = false;

    for (uint32_t i = 0; i < part.vertex_count; ++i)
    {
        Vertex& v = mesh.Vertices[i];
        v.Position[0] = part.positions[i * 3u];
        v.Position[1] = part.positions[i * 3u + 1u];
        v.Position[2] = -part.positions[i * 3u + 2u];

        if (part.normals)
        {
            v.Normal[0] = part.normals[i * 3u];
            v.Normal[1] = part.normals[i * 3u + 1u];
            v.Normal[2] = -part.normals[i * 3u + 2u];
        }
        else
        {
            v.Normal[1] = 1.0f;
        }

        if (part.uvs)
        {
            // treegen.h: v grows with the rows of the picture (matches Vulkan; no flip).
            v.TexCoords[0] = part.uvs[i * 2u];
            v.TexCoords[1] = part.uvs[i * 2u + 1u];
        }

        if (part.colours)
        {
            const float r = part.colours[i * 3u];
            const float g = part.colours[i * 3u + 1u];
            const float b = part.colours[i * 3u + 2u];
            if (std::fabs(r - 1.0f) > 1e-3f || std::fabs(g - 1.0f) > 1e-3f || std::fabs(b - 1.0f) > 1e-3f)
                anyNonWhite = true;
        }
    }

    if (part.colours && anyNonWhite)
    {
        outHasVertexColors = true;
        mesh.Color0.resize(static_cast<size_t>(part.vertex_count) * 4u);
        for (uint32_t i = 0; i < part.vertex_count; ++i)
        {
            mesh.Color0[i * 4u] = part.colours[i * 3u];
            mesh.Color0[i * 4u + 1u] = part.colours[i * 3u + 1u];
            mesh.Color0[i * 4u + 2u] = part.colours[i * 3u + 2u];
            mesh.Color0[i * 4u + 3u] = 1.0f;
        }
    }

    if (isFoliage)
    {
        // Match upstream/src/leaf-wind.js: group connected leaf/flower components via union-find
        // over triangles, assign ONE uniform flutter phase per component so petals/blades never
        // tear or warp, and compute leafWeight from raw UV.v within each component (0.0 pinned at
        // the petiole/attachment base, 1.0 at the tip).
        const uint32_t vCount = part.vertex_count;
        std::vector<uint32_t> parent(vCount);
        std::vector<uint8_t> rank(vCount, 0u);
        for (uint32_t i = 0; i < vCount; ++i)
            parent[i] = i;
        auto findRoot = [&](uint32_t x) {
            uint32_t r = x;
            while (parent[r] != r)
                r = parent[r];
            while (parent[x] != r)
            {
                const uint32_t next = parent[x];
                parent[x] = r;
                x = next;
            }
            return r;
        };
        auto unite = [&](uint32_t a, uint32_t b) {
            if (a >= vCount || b >= vCount)
                return;
            a = findRoot(a);
            b = findRoot(b);
            if (a == b)
                return;
            if (rank[a] < rank[b])
                std::swap(a, b);
            parent[b] = a;
            if (rank[a] == rank[b])
                ++rank[a];
        };
        for (uint32_t i = 0; i + 2u < part.index_count; i += 3u)
        {
            const uint32_t i0 = part.indices[i];
            const uint32_t i1 = part.indices[i + 1u];
            const uint32_t i2 = part.indices[i + 2u];
            unite(i0, i1);
            unite(i1, i2);
        }

        std::vector<float> compMinV(vCount, std::numeric_limits<float>::max());
        std::vector<float> compMaxV(vCount, std::numeric_limits<float>::lowest());
        std::vector<float> compPhase(vCount, -1.0f);
        for (uint32_t i = 0; i < vCount; ++i)
        {
            const uint32_t r = findRoot(i);
            const float tv = mesh.Vertices[i].TexCoords[1];
            compMinV[r] = std::min(compMinV[r], tv);
            compMaxV[r] = std::max(compMaxV[r], tv);
        }
        for (uint32_t i = 0; i < vCount; ++i)
        {
            const uint32_t r = findRoot(i);
            if (compPhase[r] < 0.0f)
            {
                const Vertex& rv = mesh.Vertices[r];
                compPhase[r] = DeterministicPhase(r, rv.Position[0], rv.Position[1], rv.Position[2]);
            }
        }

        mesh.TexCoords1.resize(static_cast<size_t>(vCount) * 2u);
        for (uint32_t i = 0; i < vCount; ++i)
        {
            const uint32_t r = findRoot(i);
            const float spanV = compMaxV[r] - compMinV[r];
            const float weight = (spanV > 1e-4f)
                ? std::clamp((mesh.Vertices[i].TexCoords[1] - compMinV[r]) / spanV, 0.0f, 1.0f)
                : 0.0f;
            mesh.TexCoords1[i * 2u] = weight;
            mesh.TexCoords1[i * 2u + 1u] = compPhase[r];
        }
    }

    // Flip triangle winding (i0, i2, i1) for RH -> LH mirror.
    mesh.Indices.resize(part.index_count);
    for (uint32_t i = 0; i + 2u < part.index_count; i += 3u)
    {
        mesh.Indices[i] = part.indices[i];
        mesh.Indices[i + 1u] = part.indices[i + 2u];
        mesh.Indices[i + 2u] = part.indices[i + 1u];
    }

    if (mesh.Vertices.size() >= 3u && mesh.Indices.size() >= 3u)
        GenerateMeshTangents(mesh);
    UpdateMeshBounds(mesh);
    return mesh;
}

double ReadRecipeNumber(const tg_recipe* recipe, const char* key, double fallback)
{
    double val = fallback;
    if (tg_recipe_get_number(recipe, key, &val) == TG_OK)
        return val;
    return fallback;
}

std::string ReadRecipeText(const tg_recipe* recipe, const char* key)
{
    const char* val = nullptr;
    if (tg_recipe_get_text(recipe, key, &val) == TG_OK && val)
        return val;
    return {};
}

uint32_t FindSpeciesKindIndex(std::string_view species, std::string& outKind)
{
    const uint32_t count = tg_species_count();
    for (uint32_t i = 0; i < count; ++i)
    {
        const char* name = tg_species_name(i);
        if (name && species == name)
        {
            const char* kind = tg_species_kind(i);
            outKind = kind ? kind : "tree";
            return i;
        }
    }
    outKind = "tree";
    return count;
}

} // namespace

uint32_t NativeSpeciesCount()
{
    EnsureNativeBackendConfigured();
    return tg_species_count();
}

void EnsureNativeBackendConfigured()
{
#ifdef __EMSCRIPTEN__
    static const bool s_SingleThreadInit = [] {
        tg_set_threads_per_plant(1u);
        tg_pbr_set_threads_per_material(1u);
        return true;
    }();
    (void)s_SingleThreadInit;
#endif
}

bool IsNativeSpecies(std::string_view species)
{
    EnsureNativeBackendConfigured();
    return GetNativeSpeciesSet().contains(std::string(species));
}

bool FinishTextureSetWithPbr(GeneratedTextureSet& ioSet, bool isLeaf, bool isRock, bool isSoil)
{
    if (ioSet.Albedo.Mips.empty() || ioSet.Normal.Mips.empty() || ioSet.Orm.Mips.empty())
        return false;

    const uint32_t w = ioSet.Albedo.Width;
    const uint32_t h = ioSet.Albedo.Height;
    if (w != h || w < 16u || !IsPowerOfTwo(w))
        return false;
    if (ioSet.Normal.Width != w || ioSet.Normal.Height != h ||
        ioSet.Orm.Width != w || ioSet.Orm.Height != h)
    {
        return false;
    }

    const size_t level0Bytes = static_cast<size_t>(w) * h * 4u;
    if (ioSet.Albedo.Mips[0].Data.size() < level0Bytes ||
        ioSet.Normal.Mips[0].Data.size() < level0Bytes ||
        ioSet.Orm.Mips[0].Data.size() < level0Bytes)
    {
        return false;
    }

    // Build contiguous buffer for color (level 0 + any trailing precomputed mips).
    std::vector<uint8_t> colourBuf;
    uint32_t trailingLevels = 0u;
    size_t totalColourBytes = level0Bytes;
    uint32_t expectedDim = w;
    for (size_t i = 1; i < ioSet.Albedo.Mips.size(); ++i)
    {
        expectedDim = std::max(1u, expectedDim / 2u);
        const auto& mip = ioSet.Albedo.Mips[i];
        const size_t expectedBytes = static_cast<size_t>(expectedDim) * expectedDim * 4u;
        if (mip.Width != expectedDim || mip.Height != expectedDim || mip.Data.size() != expectedBytes)
            break;
        totalColourBytes += expectedBytes;
        ++trailingLevels;
    }
    colourBuf.reserve(totalColourBytes);
    colourBuf.insert(colourBuf.end(), ioSet.Albedo.Mips[0].Data.begin(),
                     ioSet.Albedo.Mips[0].Data.begin() + static_cast<ptrdiff_t>(level0Bytes));
    for (uint32_t i = 1; i <= trailingLevels; ++i)
    {
        const auto& d = ioSet.Albedo.Mips[i].Data;
        colourBuf.insert(colourBuf.end(), d.begin(), d.end());
    }

    tg_part part = TG_INIT(tg_part);
    part.is_leaf = isLeaf ? 1u : 0u;
    part.colour.texels = colourBuf.data();
    part.colour.width = w;
    part.colour.height = h;
    part.colour.levels = trailingLevels;
    part.normal.texels = ioSet.Normal.Mips[0].Data.data();
    part.normal.width = w;
    part.normal.height = h;
    part.orm.texels = ioSet.Orm.Mips[0].Data.data();
    part.orm.width = w;
    part.orm.height = h;

    tg_pbr_options opts = TG_INIT(tg_pbr_options);
    opts.surface = isSoil ? TG_PBR_SOIL : isRock ? TG_PBR_STONE : isLeaf ? TG_PBR_LEAF : TG_PBR_BARK;
    opts.encoding = TG_PBR_RGBA8;

    tg_pbr_material* mat = nullptr;
    if (tg_pbr_from_part(&part, &opts, &mat) != TG_OK || !mat)
        return false;
    const std::unique_ptr<tg_pbr_material, decltype(&tg_pbr_destroy)> guard(mat, tg_pbr_destroy);

    const std::string albedoName = ioSet.Albedo.Name;
    const std::string normalName = ioSet.Normal.Name;
    const std::string ormName = ioSet.Orm.Name;
    const bool repeat = ioSet.Albedo.Repeat;

    GeneratedTextureSet finished = UnpackPbrMaterial(*mat, isLeaf ? "leaf" : isSoil ? "soil" : "bark", repeat);
    if (!isSoil)
        RestorePaintedAlbedoRgbPreservingAlphaMips(finished.Albedo, colourBuf.data(), w, h, isLeaf);
    if (!albedoName.empty()) finished.Albedo.Name = albedoName;
    if (!normalName.empty()) finished.Normal.Name = normalName;
    if (!ormName.empty()) finished.Orm.Name = ormName;
    ioSet = std::move(finished);
    return ioSet.HasData();
}

void ApplyGeneratedLods(GeneratedAsset& asset, const GenerationOptions& options)
{
    if (!options.GenerateLODs)
    {
        asset.Stats.LodCount = 1u;
        return;
    }

    MeshLODConfig cfg{};
    cfg.BorderRule = MeshLODBorderRule::Free;
    if (options.LodProfile == "mobile")
    {
        cfg.LodCount = 3u;
        cfg.TargetRatios[0] = 1.0f;
        cfg.TargetRatios[1] = 0.24f;
        cfg.TargetRatios[2] = 0.09f;
        cfg.TargetRatios[3] = 0.04f;
    }
    else if (options.LodProfile == "game")
    {
        cfg.LodCount = 4u;
        cfg.TargetRatios[0] = 1.0f;
        cfg.TargetRatios[1] = 0.26f;
        cfg.TargetRatios[2] = 0.095f;
        cfg.TargetRatios[3] = 0.04f;
    }
    else
    {
        cfg.LodCount = 4u;
        cfg.TargetRatios[0] = 1.0f;
        cfg.TargetRatios[1] = 0.30f;
        cfg.TargetRatios[2] = 0.11f;
        cfg.TargetRatios[3] = 0.045f;
    }

    auto fillLodCoverages = [&](Mesh& mesh, const std::array<float, 3>& coverages) {
        mesh.ExtraLODCoverage.clear();
        if (mesh.ExtraLODs.empty())
            return;
        mesh.ExtraLODCoverage.reserve(mesh.ExtraLODs.size());
        for (size_t k = 0; k < mesh.ExtraLODs.size(); ++k)
            mesh.ExtraLODCoverage.push_back(coverages[std::min(k, coverages.size() - 1u)]);
        mesh.AuthoredLODs = true;
    };

    // Keep LOD3 above the 0.22 automatic impostor handoff so mid-range trees step down
    // before becoming cards.
    std::array<float, 3> lodCoverages{0.68f, 0.46f, 0.28f};
    if (options.LodProfile == "mobile")
        lodCoverages = {0.50f, 0.28f, 0.18f};
    else if (options.LodProfile == "game")
        lodCoverages = {0.62f, 0.40f, 0.25f};

    if (!asset.Wood.Vertices.empty() && !asset.Wood.Indices.empty() && asset.Wood.ExtraLODs.empty())
    {
        // Lock primary trunk-core vertices so the trunk silhouette stays anchored across LODs.
        Vector<uint8> trunkLocks(asset.Wood.Vertices.size(), 0u);
        float minX = std::numeric_limits<float>::max();
        float maxX = std::numeric_limits<float>::lowest();
        float minY = std::numeric_limits<float>::max();
        float maxY = std::numeric_limits<float>::lowest();
        float minZ = std::numeric_limits<float>::max();
        float maxZ = std::numeric_limits<float>::lowest();
        for (const Vertex& v : asset.Wood.Vertices)
        {
            minX = std::min(minX, v.Position[0]);
            maxX = std::max(maxX, v.Position[0]);
            minY = std::min(minY, v.Position[1]);
            maxY = std::max(maxY, v.Position[1]);
            minZ = std::min(minZ, v.Position[2]);
            maxZ = std::max(maxZ, v.Position[2]);
        }
        const float centerX = 0.5f * (minX + maxX);
        const float centerZ = 0.5f * (minZ + maxZ);
        const float heightSpan = std::max(maxY - minY, 1.0e-3f);
        float maxRadius = 1.0e-3f;
        for (const Vertex& v : asset.Wood.Vertices)
        {
            const float dx = v.Position[0] - centerX;
            const float dz = v.Position[2] - centerZ;
            maxRadius = std::max(maxRadius, std::sqrt(dx * dx + dz * dz));
        }
        size_t lockedCount = 0u;
        for (size_t i = 0; i < asset.Wood.Vertices.size(); ++i)
        {
            const Vertex& v = asset.Wood.Vertices[i];
            const float normY = (v.Position[1] - minY) / heightSpan;
            const float dx = v.Position[0] - centerX;
            const float dz = v.Position[2] - centerZ;
            const float normR = std::sqrt(dx * dx + dz * dz) / maxRadius;
            if (normY <= 0.38f && normR <= 0.35f)
            {
                trunkLocks[i] = 1u;
                ++lockedCount;
            }
        }
        const Vector<uint8>* locksPtr =
            (lockedCount > 0u && lockedCount * 100u <= asset.Wood.Vertices.size() * 55u)
                ? &trunkLocks
                : nullptr;
        GenerateMeshLODsInto(asset.Wood, cfg, nullptr, locksPtr);
        fillLodCoverages(asset.Wood, lodCoverages);
    }
    if (!asset.CutWood.Vertices.empty() && !asset.CutWood.Indices.empty() && asset.CutWood.ExtraLODs.empty())
    {
        GenerateMeshLODsInto(asset.CutWood, cfg);
        fillLodCoverages(asset.CutWood, lodCoverages);
    }
    if (!asset.Foliage.Vertices.empty() && !asset.Foliage.Indices.empty() && asset.Foliage.ExtraLODs.empty())
    {
        // Detect disconnected leaf/flower/twig cards via union-find over vertex indices.
        // meshopt_simplify struggles with open-border card clusters, so thin cards uniformly
        // using a golden-ratio hash per component when the mesh is card-based.
        const uint32_t vCount = static_cast<uint32_t>(asset.Foliage.Vertices.size());
        const size_t triCount = asset.Foliage.Indices.size() / 3u;
        std::vector<uint32_t> parent(vCount);
        std::vector<uint8_t> rank(vCount, 0u);
        for (uint32_t i = 0; i < vCount; ++i)
            parent[i] = i;
        auto findRoot = [&](uint32_t x) {
            uint32_t r = x;
            while (parent[r] != r)
                r = parent[r];
            while (parent[x] != r)
            {
                const uint32_t next = parent[x];
                parent[x] = r;
                x = next;
            }
            return r;
        };
        auto unite = [&](uint32_t a, uint32_t b) {
            if (a >= vCount || b >= vCount)
                return;
            a = findRoot(a);
            b = findRoot(b);
            if (a == b)
                return;
            if (rank[a] < rank[b])
                std::swap(a, b);
            parent[b] = a;
            if (rank[a] == rank[b])
                ++rank[a];
        };
        for (size_t t = 0; t + 2u < asset.Foliage.Indices.size(); t += 3u)
        {
            unite(asset.Foliage.Indices[t], asset.Foliage.Indices[t + 1u]);
            unite(asset.Foliage.Indices[t + 1u], asset.Foliage.Indices[t + 2u]);
        }

        std::vector<uint32_t> rootToComp(vCount, 0xFFFFFFFFu);
        uint32_t componentCount = 0u;
        for (size_t t = 0; t + 2u < asset.Foliage.Indices.size(); t += 3u)
        {
            const uint32_t idx0 = asset.Foliage.Indices[t];
            if (idx0 >= vCount)
                continue;
            const uint32_t r = findRoot(idx0);
            if (rootToComp[r] == 0xFFFFFFFFu)
                rootToComp[r] = componentCount++;
        }

        // Stylized meshes can contain caps, gills, petals and entire twigs as separate parts.
        if (asset.Kind != "stylized" && componentCount >= 16u && triCount <= static_cast<size_t>(componentCount) * 16u)
        {
            std::vector<uint32_t> triComp(triCount, 0u);
            for (size_t t = 0; t < triCount; ++t)
            {
                const uint32_t idx0 = asset.Foliage.Indices[t * 3u];
                triComp[t] = (idx0 < vCount) ? rootToComp[findRoot(idx0)] : 0u;
            }

            asset.Foliage.ExtraLODs.clear();
            asset.Foliage.ExtraLODErrors.clear();
            asset.Foliage.ExtraLODSloppy.clear();
            asset.Foliage.ExtraLODVertices.clear();
            asset.Foliage.ExtraLODColor0.clear();

            size_t prevIndexCount = asset.Foliage.Indices.size();
            for (uint32_t lod = 1u; lod < cfg.LodCount; ++lod)
            {
                const float ratio = std::clamp(cfg.TargetRatios[lod], 0.01f, 0.99f);
                const uint32_t threshold = static_cast<uint32_t>(ratio * 65536.0f);
                Vector<uint32> lodIndices;
                lodIndices.reserve(static_cast<size_t>(prevIndexCount * ratio) + 6u);
                for (size_t t = 0; t < triCount; ++t)
                {
                    const uint32_t hash16 = (triComp[t] * 2654435761u) >> 16;
                    if (hash16 < threshold)
                    {
                        lodIndices.push_back(asset.Foliage.Indices[t * 3u]);
                        lodIndices.push_back(asset.Foliage.Indices[t * 3u + 1u]);
                        lodIndices.push_back(asset.Foliage.Indices[t * 3u + 2u]);
                    }
                }
                if (lodIndices.empty() || lodIndices.size() >= prevIndexCount)
                    continue;
                prevIndexCount = lodIndices.size();
                asset.Foliage.ExtraLODs.push_back(std::move(lodIndices));
            }
            fillLodCoverages(asset.Foliage, lodCoverages);
        }
        else
        {
            GenerateMeshLODsInto(asset.Foliage, cfg);
            fillLodCoverages(asset.Foliage, lodCoverages);
        }
    }

    asset.Stats.LodCount =
        1u + static_cast<uint32_t>(std::max({asset.Wood.ExtraLODs.size(),
                                             asset.CutWood.ExtraLODs.size(),
                                             asset.Foliage.ExtraLODs.size()}));
}

bool TryGenerateAssetNative(std::string_view recipeJson, const GenerationOptions& options,
                            GeneratedAsset& outAsset, std::string& outFallbackReason,
                            std::string& outError)
{
    EnsureNativeBackendConfigured();
    outFallbackReason.clear();
    outError.clear();

    const auto j = nlohmann::json::parse(recipeJson.begin(), recipeJson.end(), nullptr, false);
    if (!j.is_object())
    {
        outFallbackReason = "Invalid recipe JSON";
        return false;
    }

    if ((j.contains("kind") && j["kind"] == "stylized") || (j.contains("asset") && j["asset"] == "stylized"))
    {
        if (!GrowVegetation(j, options, outAsset, outError))
            return false;
        // The illustration renderer shades its own samples. Only bake the final model.
        if (outAsset.MatParams.Unlit && !outAsset.MatParams.IsCard)
            PaintCanopyLight(outAsset);
        UpdateMeshBounds(outAsset.Wood);
        UpdateMeshBounds(outAsset.Foliage);
        outAsset.Combined = BuildCombinedMesh(outAsset.Wood, outAsset.Foliage);
        outAsset.Bounds = ComputeLhBounds(outAsset.Wood, outAsset.Foliage);
        outAsset.MatParams.Height = outAsset.Bounds.halfExtents.y * 2;
        auto& stats = outAsset.Stats;
        stats.WoodVertices = static_cast<uint32_t>(outAsset.Wood.Vertices.size());
        stats.WoodTriangles = static_cast<uint32_t>(outAsset.Wood.Indices.size() / 3);
        stats.FoliageVertices = static_cast<uint32_t>(outAsset.Foliage.Vertices.size());
        stats.FoliageTriangles = static_cast<uint32_t>(outAsset.Foliage.Indices.size() / 3);
        stats.TotalTriangles = stats.WoodTriangles + stats.FoliageTriangles;
        stats.LodCount = 1;
        if (!outAsset.MatParams.IsCard)
            ApplyGeneratedLods(outAsset, options);
        return true;
    }

    if (options.GenerateColliders && options.ColliderMode == "branches")
    {
        outFallbackReason = "Branch colliders require JS studio backend";
        return false;
    }

    const std::string species = j.value("species", "English Oak");
    if (!IsNativeSpecies(species))
    {
        outFallbackReason = "Species not in treegen-native catalog: " + species;
        return false;
    }

    const auto& studioKeys = GetStudioOnlyKeys();
    for (auto it = j.begin(); it != j.end(); ++it)
    {
        if (studioKeys.contains(it.key()))
        {
            if (it.value().is_null() || (it.value().is_boolean() && !it.value().get<bool>()))
                continue;
            outFallbackReason = "Studio-only recipe setting: " + it.key();
            return false;
        }
    }

    tg_recipe* rawRecipe = nullptr;
    if (tg_recipe_create(species.c_str(), &rawRecipe) != TG_OK || !rawRecipe)
    {
        outFallbackReason = std::string("tg_recipe_create failed: ") + tg_last_error();
        return false;
    }
    const std::unique_ptr<tg_recipe, decltype(&tg_recipe_destroy)> recipe(rawRecipe, tg_recipe_destroy);

    const std::string nativeAsset = ReadRecipeText(recipe.get(), "asset");

    for (auto it = j.begin(); it != j.end(); ++it)
    {
        const std::string& key = it.key();
        if (key == "species" || key == "branchCollarWeld" || key == "branchCollarWeldRadius" || it.value().is_null())
            continue;
        if (studioKeys.contains(key))
            continue;
        if (key == "asset")
        {
            if (!it.value().is_string() || it.value().get<std::string>() != nativeAsset)
            {
                outFallbackReason = "Mismatched asset field";
                return false;
            }
            continue;
        }

        tg_result res = TG_ERROR_ARGUMENT;
        if (it.value().is_boolean())
        {
            res = tg_recipe_set_number(recipe.get(), key.c_str(), it.value().get<bool>() ? 1.0 : 0.0);
        }
        else if (it.value().is_number())
        {
            res = tg_recipe_set_number(recipe.get(), key.c_str(), it.value().get<double>());
        }
        else if (it.value().is_string())
        {
            res = tg_recipe_set_text(recipe.get(), key.c_str(), it.value().get<std::string>().c_str());
        }
        else
        {
            outFallbackReason = "Unsupported value type for setting: " + key;
            return false;
        }

        if (res != TG_OK)
        {
            outFallbackReason = "Setting not supported by treegen-native: " + key;
            return false;
        }
    }

    if (!options.GenerateMaps)
    {
        // Trees support resolution=0 (no textures); ignore error for non-trees.
        tg_recipe_set_number(recipe.get(), "resolution", 0.0);
    }

    tg_plant* rawPlant = nullptr;
    if (tg_grow(recipe.get(), &rawPlant) != TG_OK || !rawPlant)
    {
        outError = std::string("treegen-native tg_grow failed: ") + tg_last_error();
        return false;
    }
    const std::unique_ptr<tg_plant, decltype(&tg_plant_destroy)> plant(rawPlant, tg_plant_destroy);

    std::string kind;
    FindSpeciesKindIndex(species, kind);
    const bool isRock = (nativeAsset == "rock" || kind == "rock");
    const bool isNature = (nativeAsset == "nature" || kind == "nature");
    const bool isCard = (kind == "grass" || kind == "flower" || kind == "crop" || kind == "fern");

    outAsset = {};
    outAsset.Species = species;
    outAsset.Kind = kind;
    outAsset.Backend = "native-cpp23";
    nlohmann::json resolvedJson = j;
    resolvedJson["species"] = species;
    outAsset.RecipeJson = resolvedJson.dump();

    bool pbrOk = false;
    bool hasWoodPart = false;
    const uint32_t partCount = tg_plant_part_count(plant.get());
    for (uint32_t i = 0; i < partCount; ++i)
    {
        tg_part part = TG_INIT(tg_part);
        if (tg_plant_part(plant.get(), i, &part) != TG_OK)
            continue;

        const bool isLeaf = part.is_leaf != 0u;
        const bool isCutWood = !isLeaf && hasWoodPart;
        bool hasColors = false;
        if (isLeaf)
        {
            outAsset.Foliage = ConvertNativePartToMesh(part, "ProcThreeTreeFoliage", true, hasColors);
            outAsset.MatParams.HasVertexColorsFoliage = hasColors;
        }
        else if (!isCutWood)
        {
            hasWoodPart = true;
            outAsset.Wood = ConvertNativePartToMesh(part, "ProcThreeTreeWood", false, hasColors);
            outAsset.MatParams.HasVertexColorsWood = hasColors;
        }
        else
        {
            outAsset.CutWood = ConvertNativePartToMesh(part, "ProcThreeTreeCutWood", false, hasColors);
            outAsset.MatParams.HasCutWood = !outAsset.CutWood.Vertices.empty() && !outAsset.CutWood.Indices.empty();
        }

        if (options.GenerateMaps &&
            part.colour.width > 0u && part.normal.width > 0u && part.orm.width > 0u)
        {
            tg_pbr_options pbrOpts = TG_INIT(tg_pbr_options);
            pbrOpts.surface = isLeaf ? TG_PBR_LEAF : (!isCutWood && isRock) ? TG_PBR_STONE : TG_PBR_BARK;
            pbrOpts.encoding = TG_PBR_RGBA8;
            tg_pbr_material* mat = nullptr;
            if (tg_pbr_from_part(&part, &pbrOpts, &mat) == TG_OK && mat)
            {
                const std::unique_ptr<tg_pbr_material, decltype(&tg_pbr_destroy)> guard(mat, tg_pbr_destroy);
                const char* prefix = isLeaf ? "leaf" : isCutWood ? "cut" : "bark";
                const bool repeat = !isLeaf && !isCutWood;
                GeneratedTextureSet set = UnpackPbrMaterial(*mat, prefix, repeat);
                RestorePaintedAlbedoRgbPreservingAlphaMips(
                    set.Albedo, part.colour.texels, part.colour.width, part.colour.height, isLeaf);
                if (isLeaf)
                    outAsset.LeafMaps = std::move(set);
                else if (isCutWood)
                    outAsset.CutMaps = std::move(set);
                else
                    outAsset.BarkMaps = std::move(set);
                pbrOk = true;
            }
        }
    }

    if (!isRock && !isNature && !isCard)
    {
        bool weldEnabled = true;
        float weldRadius = 1.0f;
        if (auto it = j.find("branchCollarWeld"); it != j.end() && it->is_boolean())
            weldEnabled = it->get<bool>();
        if (auto it = j.find("branchCollarWeldRadius"); it != j.end() && it->is_number())
            weldRadius = std::clamp(it->get<float>(), 0.3f, 2.5f);
        if (weldEnabled)
        {
            BranchCollarWeldOptions weldOpts{};
            weldOpts.PreserveVertexColors = outAsset.MatParams.HasVertexColorsWood;
            weldOpts.RadiusScale = weldRadius;
            (void)WeldBranchCollars(outAsset.Wood, weldOpts);
        }
    }

    outAsset.PbrFinished = pbrOk;
    outAsset.Combined = BuildCombinedMesh(outAsset.Wood, outAsset.Foliage, outAsset.CutWood);
    outAsset.Bounds = ComputeLhBounds(outAsset.Wood, outAsset.Foliage, outAsset.CutWood);

    const std::string barkType = ReadRecipeText(recipe.get(), "barkType");
    const std::string shape = ReadRecipeText(recipe.get(), "shape");
    const std::string planes = ReadRecipeText(recipe.get(), "planes");
    const std::string undersideHex = ReadRecipeText(recipe.get(), "underside");
    const std::string organ = ReadRecipeText(recipe.get(), "organ");
    const std::string detail = ReadRecipeText(recipe.get(), "detail");
    const double ridges = ReadRecipeNumber(recipe.get(), "ridges", 1.0);
    const double height = ReadRecipeNumber(recipe.get(), "height", 10.0);

    outAsset.MatParams.LeafTransmission = static_cast<float>(ReadRecipeNumber(recipe.get(), "transmission", 1.0));
    outAsset.MatParams.UndersideMix = static_cast<float>(ReadRecipeNumber(recipe.get(), "undersideMix", 0.0));
    outAsset.MatParams.UnderColour = ParseHexColorLinear(undersideHex, {1.0f, 1.0f, 1.0f});
    const bool hasPetalTiles = (organ != "none") && (IsPetalShape(shape) || (!organ.empty() && organ != "native"));
    outAsset.MatParams.PetalUvMode = hasPetalTiles ? ((detail == "closeup") ? 2.0f : 1.0f) : 0.0f;
    outAsset.MatParams.BarkDepth = (isRock || isNature)
        ? 0.0f
        : static_cast<float>((IsCoarseBarkType(barkType) ? 0.022 : 0.011) * ridges);
    outAsset.MatParams.AlphaCutoff = 0.43f;
    outAsset.MatParams.LeafOpacity =
        std::clamp(static_cast<float>(ReadRecipeNumber(recipe.get(), "leafOpacity", 1.0)), 0.0f, 1.0f);
    outAsset.MatParams.BothFaces = (shape == "needle" || shape == "pine" || shape == "scale");
    outAsset.MatParams.IsRock = isRock;
    outAsset.MatParams.IsNature = isNature;
    outAsset.MatParams.IsRigid = isRock;
    outAsset.MatParams.IsCard = isCard;
    outAsset.MatParams.DisableLeafFlutter = isCard && !planes.empty();
    outAsset.MatParams.Height = static_cast<float>(height);

    if (options.GenerateColliders && !outAsset.Wood.Vertices.empty())
    {
        const float minY = outAsset.Wood.MinBounds[1];
        const float maxY = outAsset.Wood.MaxBounds[1];
        const float woodH = std::max(0.1f, maxY - minY);
        const float crownStart = static_cast<float>(ReadRecipeNumber(recipe.get(), "start", 0.27));
        const float defaultRadius =
            std::max(0.05f, std::min(outAsset.Bounds.halfExtents.x, outAsset.Bounds.halfExtents.z) * 0.15f);
        const float radius = static_cast<float>(ReadRecipeNumber(recipe.get(), "radius", defaultRadius));
        CapsuleCollider trunk{};
        trunk.Part = "trunk";
        trunk.Start = Mathematics::Vector3(0.0f, minY, 0.0f);
        trunk.End = Mathematics::Vector3(0.0f, minY + woodH * std::clamp(crownStart, 0.15f, 0.85f), 0.0f);
        trunk.Radius = std::max(0.03f, radius);
        outAsset.Colliders.push_back(std::move(trunk));
    }

    const uint32_t cutWoodTris = static_cast<uint32_t>(outAsset.CutWood.Indices.size() / 3u);
    outAsset.Stats.WoodVertices = static_cast<uint32_t>(outAsset.Wood.Vertices.size());
    outAsset.Stats.WoodTriangles = static_cast<uint32_t>(outAsset.Wood.Indices.size() / 3u);
    outAsset.Stats.FoliageVertices = static_cast<uint32_t>(outAsset.Foliage.Vertices.size());
    outAsset.Stats.FoliageTriangles = static_cast<uint32_t>(outAsset.Foliage.Indices.size() / 3u);
    outAsset.Stats.TotalTriangles = outAsset.Stats.WoodTriangles + cutWoodTris + outAsset.Stats.FoliageTriangles;
    outAsset.Stats.Leaves = outAsset.Stats.FoliageTriangles / 2u;
    ApplyGeneratedLods(outAsset, options);
    return true;
}

bool TryGenerateGrassTileNative(std::string_view configJson, GrassTileAsset& outAsset,
                                std::string& outFallbackReason)
{
    EnsureNativeBackendConfigured();
    outFallbackReason.clear();
    const auto j = nlohmann::json::parse(configJson.begin(), configJson.end(), nullptr, false);
    if (!j.is_object())
    {
        outFallbackReason = "Invalid grass config JSON";
        return false;
    }

    const std::string preset = j.value("preset", "meadow");
    tg_ground ground = TG_INIT(tg_ground);
    if (tg_ground_preset(preset.c_str(), &ground) != TG_OK)
    {
        outFallbackReason = std::string("Ground preset not in treegen-native: ") + preset;
        return false;
    }

    if (j.contains("seed") && j["seed"].is_number()) ground.seed = j["seed"].get<double>();
    if (j.contains("size") && j["size"].is_number()) ground.metres = j["size"].get<double>();
    if (j.contains("metres") && j["metres"].is_number()) ground.metres = j["metres"].get<double>();
    if (j.contains("density") && j["density"].is_number()) ground.density = j["density"].get<double>();
    if (j.contains("height") && j["height"].is_number()) ground.height = j["height"].get<double>();
    if (j.contains("width") && j["width"].is_number()) ground.width = j["width"].get<double>();
    if (j.contains("bend") && j["bend"].is_number()) ground.bend = j["bend"].get<double>();
    if (j.contains("patchiness") && j["patchiness"].is_number()) ground.patchiness = j["patchiness"].get<double>();
    if (j.contains("dryness") && j["dryness"].is_number()) ground.dryness = j["dryness"].get<double>();
    if (j.contains("variation") && j["variation"].is_number()) ground.variation = j["variation"].get<double>();
    if (j.contains("quality") && j["quality"].is_string())
    {
        const std::string q = j["quality"].get<std::string>();
        if (q == "mobile" || q == "light") ground.quality = TG_TURF_LIGHT;
        else if (q == "high" || q == "fine") ground.quality = TG_TURF_FINE;
        else ground.quality = TG_TURF_BALANCED;
    }
    auto copyFixed = [](auto& dst, const std::string& s) {
        if (s.size() < sizeof(dst))
        {
            std::memset(dst, 0, sizeof(dst));
            std::memcpy(dst, s.data(), s.size());
        }
    };
    if (j.contains("soil") && j["soil"].is_string()) copyFixed(ground.soil, j["soil"].get<std::string>());
    if (j.contains("green") && j["green"].is_string()) copyFixed(ground.green, j["green"].get<std::string>());
    if (j.contains("tips") && j["tips"].is_string()) copyFixed(ground.tips, j["tips"].get<std::string>());

    const uint32_t mapSize = std::clamp(j.value("mapSize", 256u), 16u, 4096u);
    if (!IsPowerOfTwo(mapSize))
    {
        outFallbackReason = "mapSize must be a power of two";
        return false;
    }

    tg_plant* rawTurf = nullptr;
    if (tg_grow_turf(&ground, 0u, &rawTurf) != TG_OK || !rawTurf)
    {
        outFallbackReason = std::string("tg_grow_turf failed: ") + tg_last_error();
        return false;
    }
    const std::unique_ptr<tg_plant, decltype(&tg_plant_destroy)> turf(rawTurf, tg_plant_destroy);

    tg_part turfPart = TG_INIT(tg_part);
    if (tg_plant_part(turf.get(), 0u, &turfPart) != TG_OK)
    {
        outFallbackReason = "tg_plant_part failed for turf";
        return false;
    }

    tg_pbr_options pbrOpts = TG_INIT(tg_pbr_options);
    pbrOpts.surface = TG_PBR_SOIL;
    pbrOpts.encoding = TG_PBR_RGBA8;
    tg_pbr_material* rawSoil = nullptr;
    if (tg_pbr_soil(&ground, mapSize, &pbrOpts, &rawSoil) != TG_OK || !rawSoil)
    {
        outFallbackReason = std::string("tg_pbr_soil failed: ") + tg_pbr_last_error();
        return false;
    }
    const std::unique_ptr<tg_pbr_material, decltype(&tg_pbr_destroy)> soil(rawSoil, tg_pbr_destroy);

    outAsset = {};
    bool hasColors = false;
    outAsset.Foliage = ConvertNativePartToMesh(turfPart, "ProcThreeTreeGrassBlades", true, hasColors);

    // Build LH ground quad matching ground.metres x ground.metres.
    const float half = static_cast<float>(ground.metres * 0.5);
    outAsset.Ground.Name = "ProcThreeTreeGrassGround";
    outAsset.Ground.PrimitiveTopology = MeshPrimitiveTopology::Triangles;
    outAsset.Ground.Vertices.resize(4);
    const float coords[4][2] = {{-half, -half}, {half, -half}, {half, half}, {-half, half}};
    const float uvs[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    for (int i = 0; i < 4; ++i)
    {
        Vertex& v = outAsset.Ground.Vertices[i];
        v.Position[0] = coords[i][0];
        v.Position[1] = 0.0f;
        v.Position[2] = coords[i][1];
        v.Normal[0] = 0.0f;
        v.Normal[1] = 1.0f;
        v.Normal[2] = 0.0f;
        v.TexCoords[0] = uvs[i][0];
        v.TexCoords[1] = uvs[i][1];
    }
    outAsset.Ground.Indices = {0u, 2u, 1u, 0u, 3u, 2u};
    GenerateMeshTangents(outAsset.Ground);
    UpdateMeshBounds(outAsset.Ground);

    outAsset.GroundMaps = UnpackPbrMaterial(*soil, "soil", true);
    outAsset.Bounds = ComputeLhBounds(outAsset.Ground, outAsset.Foliage);
    outAsset.Triangles = static_cast<uint32_t>((outAsset.Ground.Indices.size() + outAsset.Foliage.Indices.size()) / 3u);
    outAsset.Blades = static_cast<uint32_t>(outAsset.Foliage.Indices.size() / 6u);
    return true;
}

namespace
{

std::string ToLowerAsciiStr(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

std::string TitleCaseWord(std::string_view s)
{
    std::string out(s);
    if (!out.empty())
        out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

void ApplyJsonOverridesToNativeRecipe(tg_recipe* recipe, const nlohmann::json& j)
{
    if (!recipe || !j.is_object())
        return;
    const auto& studioKeys = GetStudioOnlyKeys();
    for (auto it = j.begin(); it != j.end(); ++it)
    {
        const std::string& key = it.key();
        if (key == "species" || key == "asset" || it.value().is_null() || studioKeys.contains(key))
            continue;
        if (it.value().is_boolean())
            tg_recipe_set_number(recipe, key.c_str(), it.value().get<bool>() ? 1.0 : 0.0);
        else if (it.value().is_number())
            tg_recipe_set_number(recipe, key.c_str(), it.value().get<double>());
        else if (it.value().is_string())
            tg_recipe_set_text(recipe, key.c_str(), it.value().get<std::string>().c_str());
    }
}

nlohmann::json SerializeNativeRecipeCore(const tg_recipe* recipe, const std::string& species,
                                         const nlohmann::json& baseJson)
{
    nlohmann::json out = baseJson.is_object() ? baseJson : nlohmann::json::object();
    out["species"] = species;
    static constexpr const char* kNumberKeys[] = {
        "seed", "resolution", "height", "radius", "lean", "bend", "spread", "lift",
        "twist", "droop", "flare", "branches", "forks", "start", "density", "leafSize",
        "ridges", "barkScale", "weathering", "scars", "lichen", "roughness", "veins",
        "spots", "variation", "autumn", "width", "depth", "roundness", "fractures",
        "layers", "pores", "grain", "relief",
    };
    static constexpr const char* kTextKeys[] = {
        "detail", "habit", "variant", "barkType", "bark", "shape", "leaf", "tips",
        "matrix", "mineral", "pattern", "planes",
    };
    for (const char* k : kNumberKeys)
    {
        double val = 0.0;
        if (tg_recipe_get_number(recipe, k, &val) == TG_OK && !out.contains(k))
            out[k] = val;
    }
    for (const char* k : kTextKeys)
    {
        const char* val = nullptr;
        if (tg_recipe_get_text(recipe, k, &val) == TG_OK && val && !out.contains(k))
            out[k] = val;
    }
    return out;
}

InspectorField MakeSliderField(const tg_recipe* recipe, const char* key, const char* label,
                               double fallback, double minV, double maxV, double step,
                               const char* unit = "")
{
    InspectorField f{};
    f.Type = (step >= 1.0) ? "int" : "slider";
    f.Key = key;
    f.Label = label;
    f.Unit = unit;
    f.NumberValue = ReadRecipeNumber(recipe, key, fallback);
    f.Min = minV;
    f.Max = maxV;
    f.Step = step;
    f.Scale = 1.0;
    return f;
}

InspectorField MakeColorField(const tg_recipe* recipe, const char* key, const char* label,
                              const char* fallback)
{
    InspectorField f{};
    f.Type = "color";
    f.Key = key;
    f.Label = label;
    const std::string val = ReadRecipeText(recipe, key);
    f.StringValue = val.empty() ? fallback : val;
    return f;
}

InspectorField MakeChoiceField(const char* key, const char* label, const std::string& value,
                               std::initializer_list<std::pair<const char*, const char*>> options)
{
    InspectorField f{};
    f.Type = "choice";
    f.Key = key;
    f.Label = label;
    f.StringValue = value;
    for (const auto& [v, text] : options)
        f.Options.push_back({v, text});
    return f;
}

InspectorField MakeInfoField(const char* key, const char* label, const std::string& value)
{
    InspectorField f{};
    f.Type = "info";
    f.Key = key;
    f.Label = label;
    f.StringValue = value;
    return f;
}

std::string WriteObjText(const GeneratedAsset& asset)
{
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(5);
    ss << "# Exported by TreeGen Native (ProcThreeTree) for Lucia Engine\n";
    ss << "mtllib material.mtl\n";
    uint32_t vOffset = 1u;
    auto writePart = [&](const char* name, const char* mat, const Mesh& m) {
        if (m.Vertices.empty() || m.Indices.empty())
            return;
        ss << "o " << name << "\nusemtl " << mat << "\n";
        for (const Vertex& v : m.Vertices)
            ss << "v " << v.Position[0] << ' ' << v.Position[1] << ' ' << -v.Position[2] << '\n';
        for (const Vertex& v : m.Vertices)
            ss << "vt " << v.TexCoords[0] << ' ' << (1.0f - v.TexCoords[1]) << '\n';
        for (const Vertex& v : m.Vertices)
            ss << "vn " << v.Normal[0] << ' ' << v.Normal[1] << ' ' << -v.Normal[2] << '\n';
        for (size_t i = 0; i + 2 < m.Indices.size(); i += 3)
        {
            const uint32_t a = m.Indices[i] + vOffset;
            const uint32_t b = m.Indices[i + 2] + vOffset;
            const uint32_t c = m.Indices[i + 1] + vOffset;
            ss << "f " << a << '/' << a << '/' << a << ' '
               << b << '/' << b << '/' << b << ' '
               << c << '/' << c << '/' << c << '\n';
        }
        vOffset += static_cast<uint32_t>(m.Vertices.size());
    };
    writePart("Wood", "bark", asset.Wood);
    writePart("CutWood", "cut", asset.CutWood);
    writePart("Foliage", "leaf", asset.Foliage);
    return ss.str();
}

std::string WritePlyText(const GeneratedAsset& asset)
{
    const size_t totalV = asset.Wood.Vertices.size() + asset.CutWood.Vertices.size() + asset.Foliage.Vertices.size();
    const size_t totalF =
        (asset.Wood.Indices.size() + asset.CutWood.Indices.size() + asset.Foliage.Indices.size()) / 3u;
    std::ostringstream ss;
    ss << "ply\nformat ascii 1.0\n"
       << "element vertex " << totalV << "\n"
       << "property float x\nproperty float y\nproperty float z\n"
       << "property float nx\nproperty float ny\nproperty float nz\n"
       << "property uchar red\nproperty uchar green\nproperty uchar blue\n"
       << "element face " << totalF << "\n"
       << "property list uchar int vertex_indices\nend_header\n";
    ss << std::fixed << std::setprecision(5);
    auto writeVerts = [&](const Mesh& m, uint8_t dr, uint8_t dg, uint8_t db) {
        const bool hasCol = m.Color0.size() >= m.Vertices.size() * 4u;
        for (size_t i = 0; i < m.Vertices.size(); ++i)
        {
            const Vertex& v = m.Vertices[i];
            const int r = hasCol ? static_cast<int>(std::clamp(m.Color0[i * 4u] * 255.0f, 0.0f, 255.0f)) : dr;
            const int g = hasCol ? static_cast<int>(std::clamp(m.Color0[i * 4u + 1u] * 255.0f, 0.0f, 255.0f)) : dg;
            const int b = hasCol ? static_cast<int>(std::clamp(m.Color0[i * 4u + 2u] * 255.0f, 0.0f, 255.0f)) : db;
            ss << v.Position[0] << ' ' << v.Position[1] << ' ' << -v.Position[2] << ' '
               << v.Normal[0] << ' ' << v.Normal[1] << ' ' << -v.Normal[2] << ' '
               << r << ' ' << g << ' ' << b << '\n';
        }
    };
    writeVerts(asset.Wood, 120, 96, 74);
    writeVerts(asset.CutWood, 180, 145, 105);
    writeVerts(asset.Foliage, 90, 140, 60);
    for (size_t i = 0; i + 2 < asset.Wood.Indices.size(); i += 3)
        ss << "3 " << asset.Wood.Indices[i] << ' ' << asset.Wood.Indices[i + 2] << ' ' << asset.Wood.Indices[i + 1] << '\n';
    const uint32_t cutBase = static_cast<uint32_t>(asset.Wood.Vertices.size());
    for (size_t i = 0; i + 2 < asset.CutWood.Indices.size(); i += 3)
        ss << "3 " << (asset.CutWood.Indices[i] + cutBase) << ' ' << (asset.CutWood.Indices[i + 2] + cutBase) << ' '
           << (asset.CutWood.Indices[i + 1] + cutBase) << '\n';
    const uint32_t leafBase = cutBase + static_cast<uint32_t>(asset.CutWood.Vertices.size());
    for (size_t i = 0; i + 2 < asset.Foliage.Indices.size(); i += 3)
        ss << "3 " << (asset.Foliage.Indices[i] + leafBase) << ' ' << (asset.Foliage.Indices[i + 2] + leafBase) << ' '
           << (asset.Foliage.Indices[i + 1] + leafBase) << '\n';
    return ss.str();
}

std::string WriteStlText(const GeneratedAsset& asset)
{
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(5);
    ss << "solid TreeGen\n";
    auto writePart = [&](const Mesh& m) {
        for (size_t i = 0; i + 2 < m.Indices.size(); i += 3)
        {
            const Vertex& a = m.Vertices[m.Indices[i]];
            const Vertex& b = m.Vertices[m.Indices[i + 2]];
            const Vertex& c = m.Vertices[m.Indices[i + 1]];
            const float nx = (a.Normal[0] + b.Normal[0] + c.Normal[0]) / 3.0f;
            const float ny = (a.Normal[1] + b.Normal[1] + c.Normal[1]) / 3.0f;
            const float nz = -(a.Normal[2] + b.Normal[2] + c.Normal[2]) / 3.0f;
            ss << "  facet normal " << nx << ' ' << ny << ' ' << nz << "\n    outer loop\n"
               << "      vertex " << a.Position[0] << ' ' << a.Position[1] << ' ' << -a.Position[2] << '\n'
               << "      vertex " << b.Position[0] << ' ' << b.Position[1] << ' ' << -b.Position[2] << '\n'
               << "      vertex " << c.Position[0] << ' ' << c.Position[1] << ' ' << -c.Position[2] << '\n'
               << "    endloop\n  endfacet\n";
        }
    };
    writePart(asset.Wood);
    writePart(asset.CutWood);
    writePart(asset.Foliage);
    ss << "endsolid TreeGen\n";
    return ss.str();
}

} // namespace

bool GetNativeCatalogMeta(CatalogMeta& outMeta)
{
    EnsureNativeBackendConfigured();
    outMeta = {};
    const uint32_t count = tg_species_count();
    outMeta.Total = count;
    std::map<std::string, uint32_t> kindCounts;
    for (uint32_t i = 0; i < count; ++i)
    {
        const char* k = tg_species_kind(i);
        kindCounts[k ? k : "tree"]++;
    }
    outMeta.Collections.push_back({"", "All categories", "General", count});
    for (const auto& [kind, c] : kindCounts)
    {
        outMeta.Kinds.push_back(kind);
        outMeta.Collections.push_back({kind, TitleCaseWord(kind), "Kinds", c});
    }
    outMeta.GrassPresets = {
        "meadow", "lawn", "pasture", "tussock", "prairie", "sedge", "woodland", "alpine", "dirt"};
    return count > 0u;
}

bool FilterNativeCatalog(const CatalogFilterQuery& query, CatalogFilterResult& outResult)
{
    EnsureNativeBackendConfigured();
    outResult = {};
    const std::string searchLower = ToLowerAsciiStr(query.Search);
    const std::string kindFilter = ToLowerAsciiStr(query.Kind);
    const std::string catFilter = ToLowerAsciiStr(query.Category);
    const uint32_t count = tg_species_count();

    std::vector<CatalogEntry> matches;
    matches.reserve(128);
    for (uint32_t i = 0; i < count; ++i)
    {
        const char* namePtr = tg_species_name(i);
        const char* kindPtr = tg_species_kind(i);
        if (!namePtr)
            continue;
        const std::string name(namePtr);
        const std::string kind = kindPtr ? std::string(kindPtr) : std::string("tree");

        if (!kindFilter.empty() && kind != kindFilter)
            continue;
        if (!catFilter.empty() && kind != catFilter)
            continue;
        if (!searchLower.empty() && ToLowerAsciiStr(name).find(searchLower) == std::string::npos)
            continue;

        CatalogEntry e{};
        e.Id = static_cast<int32_t>(i);
        e.Name = name;
        e.Kind = kind;
        e.IsTree = (kind == "tree");
        e.IsCard = (kind == "grass" || kind == "flower" || kind == "crop" || kind == "fern");
        matches.push_back(std::move(e));
    }

    if (query.Sort == "name")
    {
        std::sort(matches.begin(), matches.end(), [](const CatalogEntry& a, const CatalogEntry& b) {
            return a.Name < b.Name;
        });
    }

    outResult.Total = static_cast<uint32_t>(matches.size());
    const size_t offset = std::min<size_t>(query.Offset, matches.size());
    const size_t limit = query.Limit > 0u ? std::min<size_t>(query.Limit, matches.size() - offset)
                                          : (matches.size() - offset);
    outResult.Items.assign(matches.begin() + static_cast<ptrdiff_t>(offset),
                           matches.begin() + static_cast<ptrdiff_t>(offset + limit));
    return true;
}

bool GetNativeRecipeDefaults(std::string_view species, std::string_view overridesJson,
                             std::string& outRecipeJson, std::string& outError)
{
    EnsureNativeBackendConfigured();
    outError.clear();
    const std::string sp = species.empty() ? std::string("English Oak") : std::string(species);
    tg_recipe* raw = nullptr;
    if (tg_recipe_create(sp.c_str(), &raw) != TG_OK || !raw)
    {
        outError = std::string("tg_recipe_create failed: ") + tg_last_error();
        return false;
    }
    const std::unique_ptr<tg_recipe, decltype(&tg_recipe_destroy)> recipe(raw, tg_recipe_destroy);
    const auto overrides = nlohmann::json::parse(overridesJson.begin(), overridesJson.end(), nullptr, false);
    if (overrides.is_object())
        ApplyJsonOverridesToNativeRecipe(recipe.get(), overrides);
    outRecipeJson = SerializeNativeRecipeCore(recipe.get(), sp, overrides).dump();
    return true;
}

bool ResolveNativeRecipe(std::string_view recipeJson, std::string& outResolvedJson,
                         std::string& outError)
{
    const auto j = nlohmann::json::parse(recipeJson.begin(), recipeJson.end(), nullptr, false);
    if (IsVegetationRecipe(recipeJson))
        return ResolveVegetation(recipeJson, outResolvedJson, outError);
    const std::string sp = (j.is_object() ? j.value("species", "English Oak") : "English Oak");
    return GetNativeRecipeDefaults(sp, recipeJson, outResolvedJson, outError);
}

bool GetNativeInspectorDescriptor(std::string_view recipeJson, InspectorDescriptor& outDescriptor,
                                  std::string& outError)
{
    EnsureNativeBackendConfigured();
    outError.clear();
    const auto j = nlohmann::json::parse(recipeJson.begin(), recipeJson.end(), nullptr, false);
    const std::string species = (j.is_object() ? j.value("species", "English Oak") : "English Oak");
    tg_recipe* raw = nullptr;
    if (tg_recipe_create(species.c_str(), &raw) != TG_OK || !raw)
    {
        outError = std::string("tg_recipe_create failed: ") + tg_last_error();
        return false;
    }
    const std::unique_ptr<tg_recipe, decltype(&tg_recipe_destroy)> recipe(raw, tg_recipe_destroy);
    if (j.is_object())
        ApplyJsonOverridesToNativeRecipe(recipe.get(), j);

    std::string kind;
    FindSpeciesKindIndex(species, kind);
    const bool isRock = (kind == "rock");
    const bool isNature = (kind == "nature");
    const bool isCard = (kind == "grass" || kind == "flower" || kind == "crop" || kind == "fern");

    outDescriptor = {};
    outDescriptor.Species = species;
    outDescriptor.Kind = kind;
    outDescriptor.Seed = static_cast<int32_t>(std::llround(ReadRecipeNumber(recipe.get(), "seed", 334.0)));
    outDescriptor.IsCard = isCard;
    outDescriptor.IsRock = isRock;
    outDescriptor.IsNature = isNature;
    outDescriptor.IsRigid = isRock;
    outDescriptor.RecipeJson = SerializeNativeRecipeCore(recipe.get(), species, j).dump();

    InspectorTab shapeTab{"shape", "Shape", {}};
    InspectorTab matTab{"material", "Material", {}};
    InspectorTab lodTab{"lods", "LODs", {}};
    InspectorTab windTab{"wind", "Wind", {}};

    InspectorSection formSec{"variant", "Form", true, {}};
    if (kind == "tree")
    {
        formSec.Fields.push_back(MakeChoiceField("habit", "Growth form",
            ReadRecipeText(recipe.get(), "habit"),
            {{"natural", "Natural"}, {"sapling", "Sapling"}, {"old", "Old growth"},
             {"windswept", "Windswept"}, {"winter", "Winter"}, {"dead", "Dead"},
             {"charred", "Fire damaged"}, {"lightning", "Lightning struck"},
             {"storm", "Storm damaged"}, {"snow", "Snow covered"}, {"moss", "Moss covered"},
             {"pollarded", "Pollarded"}, {"pruned", "Pruned"}, {"uprooted", "Uprooted"}}));
    }
    else
    {
        formSec.Fields.push_back(MakeChoiceField("detail", "Mesh detail",
            ReadRecipeText(recipe.get(), "detail"),
            {{"balanced", "Balanced"}, {"closeup", "Close-up · 3D"}}));
    }
    shapeTab.Sections.push_back(std::move(formSec));

    InspectorSection meshSec{"mesh", "Mesh & textures", false, {}};
    meshSec.Fields.push_back(MakeChoiceField("detail", "Mesh detail",
        ReadRecipeText(recipe.get(), "detail"),
        {{"balanced", "Balanced"}, {"closeup", "Close-up · 3D"}}));
    meshSec.Fields.push_back(MakeChoiceField("resolution", "Texture size",
        std::to_string(static_cast<int>(std::llround(ReadRecipeNumber(recipe.get(), "resolution", 512.0)))),
        {{"128", "128 × 128"}, {"256", "256 × 256"}, {"512", "512 × 512"},
         {"1024", "1024 × 1024"}, {"2048", "2048 × 2048"}}));
    shapeTab.Sections.push_back(std::move(meshSec));

    if (isRock)
    {
        shapeTab.Sections.push_back({"dimensions", "Dimensions", true, {
            MakeSliderField(recipe.get(), "height", "Height", 1.0, 0.05, 20.0, 0.05, "m"),
            MakeSliderField(recipe.get(), "width", "Width / height", 1.0, 0.25, 4.0, 0.01),
            MakeSliderField(recipe.get(), "depth", "Depth / height", 1.0, 0.25, 4.0, 0.01),
        }});
        shapeTab.Sections.push_back({"erosion", "Erosion", true, {
            MakeSliderField(recipe.get(), "roundness", "Roundness", 0.0, 0.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "fractures", "Fractures", 0.0, 0.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "layers", "Layering", 0.0, 0.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "pores", "Porosity", 0.0, 0.0, 1.0, 0.01),
        }});
        matTab.Sections.push_back({"stone", "Stone surface", true, {
            MakeColorField(recipe.get(), "matrix", "Base color", "#808080"),
            MakeColorField(recipe.get(), "mineral", "Mineral color", "#a0a0a0"),
            MakeSliderField(recipe.get(), "grain", "Grain frequency", 1.0, 0.2, 4.0, 0.05),
            MakeSliderField(recipe.get(), "relief", "Surface relief", 1.0, 0.1, 2.0, 0.01),
            MakeSliderField(recipe.get(), "roughness", "Roughness", 0.85, 0.25, 1.0, 0.01),
            MakeSliderField(recipe.get(), "lichen", "Lichen", 0.0, 0.0, 1.0, 0.01),
        }});
    }
    else if (isCard || isNature)
    {
        shapeTab.Sections.push_back({"patch", TitleCaseWord(kind), true, {
            MakeSliderField(recipe.get(), "height", "Height", 0.5, 0.05, 10.0, 0.02, "m"),
            MakeSliderField(recipe.get(), "spread", "Spread", 0.5, 0.05, 2.0, 0.01),
            MakeSliderField(recipe.get(), "lean", "Lean", 0.0, -1.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "density", "Density", 1.0, 0.15, 1.8, 0.01),
            MakeSliderField(recipe.get(), "variation", "Variation", 0.6, 0.0, 1.0, 0.01),
        }});
        matTab.Sections.push_back({"surface", "Surface", true, {
            MakeColorField(recipe.get(), "leaf", "Base color", "#4e752d"),
            MakeColorField(recipe.get(), "tips", "Accent color", "#a8c65c"),
            MakeSliderField(recipe.get(), "roughness", "Roughness", 0.7, 0.25, 1.0, 0.01),
            MakeSliderField(recipe.get(), "variation", "Variation", 0.6, 0.0, 1.0, 0.01),
        }});
    }
    else
    {
        shapeTab.Sections.push_back({"trunk", kind == "shrub" ? "Stems" : "Trunk", true, {
            MakeSliderField(recipe.get(), "height", "Height", 10.0, 1.0, 60.0, 0.1, "m"),
            MakeSliderField(recipe.get(), "radius", "Base radius", 0.36, 0.02, 2.5, 0.01, "m"),
            MakeSliderField(recipe.get(), "bend", "Bend", 0.46, 0.0, 2.0, 0.01),
            MakeSliderField(recipe.get(), "lean", "Lean", 0.0, -1.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "flare", "Root flare", 0.65, 0.0, 2.5, 0.01),
        }});
        shapeTab.Sections.push_back({"branches", "Branches", false, {
            MakeSliderField(recipe.get(), "branches", "Branches", 17.0, 1.0, 56.0, 1.0),
            MakeSliderField(recipe.get(), "forks", "Forks per branch", 8.0, 1.0, 10.0, 1.0),
            MakeSliderField(recipe.get(), "start", "Crown start", 0.27, 0.02, 0.85, 0.01),
            MakeSliderField(recipe.get(), "spread", "Spread", 0.51, 0.05, 1.5, 0.01),
            MakeSliderField(recipe.get(), "lift", "Upward growth", 0.0, 0.0, 1.5, 0.01),
            MakeSliderField(recipe.get(), "twist", "Twist", 0.0, 0.0, 2.0, 0.01),
        }});
        shapeTab.Sections.push_back({"foliage", "Foliage", false, {
            MakeSliderField(recipe.get(), "density", "Density", 1.0, 0.0, 1.8, 0.01),
            MakeSliderField(recipe.get(), "leafSize", "Leaf scale", 0.18, 0.04, 0.8, 0.01),
            MakeSliderField(recipe.get(), "droop", "Droop", 0.0, 0.0, 2.0, 0.01),
        }});
        matTab.Sections.push_back({"bark", "Bark", true, {
            MakeChoiceField("barkType", "Bark pattern", ReadRecipeText(recipe.get(), "barkType"),
                {{"furrowed", "Furrowed"}, {"plate", "Plate"}, {"ironbark", "Ironbark"},
                 {"stringybark", "Stringybark"}, {"box", "Box"}, {"block", "Block"},
                 {"diamond", "Diamond"}, {"cork", "Cork"}, {"shaggy", "Shaggy"},
                 {"reticulate", "Reticulate"}, {"fibrous", "Fibrous"}, {"scaly", "Scaly"},
                 {"smooth", "Smooth"}, {"fine", "Fine"}, {"paper", "Paper"},
                 {"ribbon", "Ribbon"}, {"scroll", "Scroll"}, {"ringed", "Ringed"},
                 {"lace", "Lace"}}),
            MakeColorField(recipe.get(), "bark", "Bark color", "#6b5442"),
            MakeSliderField(recipe.get(), "ridges", "Relief depth", 1.0, 0.1, 2.0, 0.01),
            MakeSliderField(recipe.get(), "barkScale", "Pattern scale", 1.0, 0.45, 2.5, 0.05),
            MakeSliderField(recipe.get(), "weathering", "Weathering", 0.38, 0.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "scars", "Scars", 0.0, 0.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "lichen", "Lichen", 0.0, 0.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "roughness", "Roughness", 0.88, 0.25, 1.0, 0.01),
        }});
        matTab.Sections.push_back({"leafMat", "Foliage material", true, {
            MakeColorField(recipe.get(), "leaf", "Leaf color", "#455831"),
            MakeColorField(recipe.get(), "tips", "Tip color", "#bfd765"),
            MakeSliderField(recipe.get(), "veins", "Veins", 0.82, 0.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "spots", "Spots", 0.3, 0.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "variation", "Color variation", 0.6, 0.0, 1.0, 0.01),
            MakeSliderField(recipe.get(), "autumn", "Autumn tint", 0.0, 0.0, 1.0, 0.01),
        }});
    }

    lodTab.Sections.push_back({"lods", "Level of detail", true, {
        MakeInfoField("_backend", "Backend", "treegen-native (C++23)"),
    }});
    windTab.Sections.push_back({"windInfo", "Asset summary", true, {
        MakeInfoField("_species", "Species", species),
        MakeInfoField("_kind", "Asset type", TitleCaseWord(kind)),
        MakeInfoField("_seed", "Seed", std::to_string(outDescriptor.Seed)),
        MakeInfoField("_rigid", "Motion", isRock ? "Rigid (no wind sway)" : "Wind-enabled"),
    }});

    outDescriptor.Tabs = {std::move(shapeTab), std::move(matTab), std::move(lodTab), std::move(windTab)};
    return true;
}

bool PlanNativeForest(std::string_view configJson, ForestPlanResult& outPlan, std::string& outError)
{
    EnsureNativeBackendConfigured();
    outError.clear();
    const auto cfg = nlohmann::json::parse(configJson.begin(), configJson.end(), nullptr, false);
    const int32_t seed = cfg.is_object() ? cfg.value("seed", 734) : 734;
    const uint32_t count = cfg.is_object() ? std::clamp(cfg.value("count", 12u), 1u, 500u) : 12u;
    const uint32_t speciesLimit = cfg.is_object() ? std::clamp(cfg.value("speciesLimit", 3u), 1u, 16u) : 3u;
    const float radius = cfg.is_object() ? std::max(4.0f, cfg.value("radius", 30.0f)) : 30.0f;

    std::vector<std::string> treeSpecies;
    const uint32_t total = tg_species_count();
    for (uint32_t i = 0; i < total; ++i)
    {
        const char* k = tg_species_kind(i);
        const char* n = tg_species_name(i);
        if (n && k && (std::string_view(k) == "tree" || std::string_view(k) == "shrub"))
            treeSpecies.emplace_back(n);
    }
    if (treeSpecies.empty())
    {
        outError = "No native tree species available";
        return false;
    }

    std::mt19937 rng(static_cast<uint32_t>(seed));
    std::uniform_int_distribution<size_t> spDist(0, treeSpecies.size() - 1);
    std::vector<std::string> chosen;
    for (uint32_t i = 0; i < speciesLimit; ++i)
        chosen.push_back(treeSpecies[spDist(rng)]);

    std::uniform_real_distribution<float> angleDist(0.0f, 6.2831853f);
    std::uniform_real_distribution<float> unitDist(0.0f, 1.0f);
    std::uniform_real_distribution<float> scaleDist(0.8f, 1.25f);
    std::uniform_int_distribution<int32_t> seedDist(1, 999999);

    outPlan = {};
    outPlan.Seed = seed;
    outPlan.Placements.reserve(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        const float a = angleDist(rng);
        const float r = std::sqrt(unitDist(rng)) * radius;
        ForestPlacement fp{};
        fp.Species = chosen[i % chosen.size()];
        fp.Seed = seedDist(rng);
        fp.Position = Mathematics::Vector3(std::cos(a) * r, 0.0f, std::sin(a) * r);
        fp.RotationY = angleDist(rng);
        fp.Scale = scaleDist(rng);
        nlohmann::json rec;
        rec["species"] = fp.Species;
        rec["seed"] = fp.Seed;
        fp.RecipeJson = rec.dump();
        outPlan.Placements.push_back(std::move(fp));
    }
    return true;
}

bool ExportNativeAsset(std::string_view recipeJson, std::string_view format,
                       std::string_view /*optionsJson*/, ExportResult& outResult, std::string& outError)
{
    EnsureNativeBackendConfigured();
    outError.clear();
    const std::string fmt = ToLowerAsciiStr(format.empty() ? "json" : format);
    if (fmt == "json")
    {
        std::string resolved;
        if (!ResolveNativeRecipe(recipeJson, resolved, outError))
            return false;
        const auto parsed = nlohmann::json::parse(resolved, nullptr, false);
        outResult = {};
        outResult.Format = "json";
        outResult.Text = parsed.is_object() ? parsed.dump(2) : resolved;
        return true;
    }

    if (fmt != "obj" && fmt != "objmtl" && fmt != "ply" && fmt != "stl")
    {
        outError = "Export format not available in native-only mode: " + fmt;
        return false;
    }

    GenerationOptions opts{};
    opts.GenerateLODs = false;
    opts.GenerateColliders = false;
    opts.GenerateMaps = (fmt == "obj" || fmt == "objmtl");
    GeneratedAsset asset{};
    std::string fallbackReason;
    if (!TryGenerateAssetNative(recipeJson, opts, asset, fallbackReason, outError))
    {
        if (outError.empty())
            outError = fallbackReason.empty() ? "Native generation failed" : fallbackReason;
        return false;
    }

    outResult = {};
    outResult.Format = fmt;
    if (fmt == "obj" || fmt == "objmtl")
    {
        outResult.Text = WriteObjText(asset);
        outResult.Mtl =
            "# TreeGen Native Material Library\n"
            "newmtl bark\nKd 1.0 1.0 1.0\nmap_Kd bark_albedo.png\nnorm bark_normal.png\n"
            "newmtl leaf\nKd 1.0 1.0 1.0\nmap_Kd leaf_albedo.png\nnorm leaf_normal.png\n";
        outResult.BarkMaps = std::move(asset.BarkMaps);
        outResult.LeafMaps = std::move(asset.LeafMaps);
    }
    else if (fmt == "ply")
    {
        outResult.Text = WritePlyText(asset);
    }
    else
    {
        outResult.Text = WriteStlText(asset);
    }
    return true;
}

} // namespace GameEngine::ProcThreeTree
