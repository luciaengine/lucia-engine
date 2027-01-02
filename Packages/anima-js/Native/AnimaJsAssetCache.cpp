#include "AnimaJsAssetCache.h"

#include "AnimaJsCatalog.h"
#include "Image/Decode.h"
#include "Platform/HttpClient.h"
#include "Types/Fnv1a.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace GameEngine::AnimaJs
{
namespace
{

using Json = nlohmann::json;

constexpr uint32_t kGlbMagic = 0x46546C67u;      // "glTF"
constexpr uint32_t kGlbVersion = 2u;
constexpr uint32_t kChunkJson = 0x4E4F534Au;     // "JSON"
constexpr uint32_t kChunkBin = 0x004E4942u;      // "BIN\0"

constexpr int kCompByte = 5120;
constexpr int kCompUByte = 5121;
constexpr int kCompShort = 5122;
constexpr int kCompUShort = 5123;
constexpr int kCompUInt = 5125;
constexpr int kCompFloat = 5126;

constexpr size_t kMaxGlbDownloadBytes = size_t{64} * 1024u * 1024u;
constexpr uint32_t kMaxConcurrentDownloads = 4u;

constexpr std::array<std::string_view, 12> kSculptedSpeciesKeys = {
    "brown-bear",
    "brown-hare",
    "cow",
    "domestic-cat",
    "european-bison",
    "foal",
    "horse",
    "kitten",
    "norwegian-forest-cat",
    "persian-cat",
    "roe-fawn",
    "siamese-cat",
};

uint32_t ReadU32LE(const uint8_t* p) noexcept
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

uint16_t ReadU16LE(const uint8_t* p) noexcept
{
    return static_cast<uint16_t>(p[0]) |
           static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8u);
}

float ReadF32LE(const uint8_t* p) noexcept
{
    uint32_t bits = ReadU32LE(p);
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

uint64_t HashTextureBytes(uint32_t w, uint32_t h, const std::vector<uint8_t>& rgba) noexcept
{
    uint64_t hash = Hashing::kFnv1a64OffsetBasis;
    hash = Hashing::HashCombine(hash, w);
    hash = Hashing::HashCombine(hash, h);
    for (uint8_t b : rgba)
    {
        hash ^= static_cast<uint64_t>(b);
        hash *= Hashing::kFnv1a64Prime;
    }
    return (hash == 0u) ? 1u : hash;
}

std::string FileNameFromRelPath(const std::string& relPath)
{
    const auto pos = relPath.find_last_of('/');
    return (pos == std::string::npos) ? relPath : relPath.substr(pos + 1u);
}

uint64_t CurrentProcessId() noexcept
{
#if defined(_WIN32)
    return static_cast<uint64_t>(_getpid());
#else
    return static_cast<uint64_t>(getpid());
#endif
}

struct Mat4
{
    // Column-major 4x4 matrix (glTF convention)
    float m[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    bool IsIdentity() const noexcept
    {
        for (int c = 0; c < 4; ++c)
        {
            for (int r = 0; r < 4; ++r)
            {
                const float expected = (r == c) ? 1.0f : 0.0f;
                if (std::fabs(m[c * 4 + r] - expected) > 1e-5f)
                    return false;
            }
        }
        return true;
    }

    bool IsTranslationOnly() const noexcept
    {
        for (int c = 0; c < 3; ++c)
        {
            for (int r = 0; r < 4; ++r)
            {
                const float expected = (r == c) ? 1.0f : 0.0f;
                if (std::fabs(m[c * 4 + r] - expected) > 1e-5f)
                    return false;
            }
        }
        return std::fabs(m[15] - 1.0f) <= 1e-5f;
    }

    bool IsUpper3x3Identity() const noexcept
    {
        return IsTranslationOnly();
    }
};

Mat4 MulMat4(const Mat4& a, const Mat4& b) noexcept
{
    Mat4 out{};
    for (int col = 0; col < 4; ++col)
    {
        for (int row = 0; row < 4; ++row)
        {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
                sum += a.m[k * 4 + row] * b.m[col * 4 + k];
            out.m[col * 4 + row] = sum;
        }
    }
    return out;
}

void TransformPoint(const Mat4& mat, const float in[3], float out[3]) noexcept
{
    out[0] = mat.m[0] * in[0] + mat.m[4] * in[1] + mat.m[8] * in[2] + mat.m[12];
    out[1] = mat.m[1] * in[0] + mat.m[5] * in[1] + mat.m[9] * in[2] + mat.m[13];
    out[2] = mat.m[2] * in[0] + mat.m[6] * in[1] + mat.m[10] * in[2] + mat.m[14];
}

void TransformDirection(const Mat4& mat, const float in[3], float out[3]) noexcept
{
    // Upper 3x3 cofactor/inverse-transpose handles non-uniform scale gracefully.
    const float a00 = mat.m[0], a01 = mat.m[4], a02 = mat.m[8];
    const float a10 = mat.m[1], a11 = mat.m[5], a12 = mat.m[9];
    const float a20 = mat.m[2], a21 = mat.m[6], a22 = mat.m[10];

    const float c00 = a11 * a22 - a12 * a21;
    const float c01 = a12 * a20 - a10 * a22;
    const float c02 = a10 * a21 - a11 * a20;
    const float c10 = a02 * a21 - a01 * a22;
    const float c11 = a00 * a22 - a02 * a20;
    const float c12 = a01 * a20 - a00 * a21;
    const float c20 = a01 * a12 - a02 * a11;
    const float c21 = a02 * a10 - a00 * a12;
    const float c22 = a00 * a11 - a01 * a10;

    float x = c00 * in[0] + c01 * in[1] + c02 * in[2];
    float y = c10 * in[0] + c11 * in[1] + c12 * in[2];
    float z = c20 * in[0] + c21 * in[1] + c22 * in[2];

    const float lenSq = x * x + y * y + z * z;
    if (std::isfinite(lenSq) && lenSq > 1e-12f)
    {
        const float inv = 1.0f / std::sqrt(lenSq);
        out[0] = x * inv;
        out[1] = y * inv;
        out[2] = z * inv;
    }
    else
    {
        out[0] = 0.0f;
        out[1] = 1.0f;
        out[2] = 0.0f;
    }
}

Mat4 ReadNodeLocalMatrix(const Json& node)
{
    Mat4 out{};
    if (auto it = node.find("matrix"); it != node.end() && it->is_array() && it->size() == 16u)
    {
        for (size_t i = 0; i < 16u; ++i)
            out.m[i] = (*it)[i].is_number() ? (*it)[i].get<float>() : out.m[i];
        return out;
    }

    float tx = 0.0f, ty = 0.0f, tz = 0.0f;
    float sx = 1.0f, sy = 1.0f, sz = 1.0f;
    float qx = 0.0f, qy = 0.0f, qz = 0.0f, qw = 1.0f;

    if (auto it = node.find("translation"); it != node.end() && it->is_array() && it->size() == 3u)
    {
        tx = (*it)[0].get<float>();
        ty = (*it)[1].get<float>();
        tz = (*it)[2].get<float>();
    }
    if (auto it = node.find("scale"); it != node.end() && it->is_array() && it->size() == 3u)
    {
        sx = (*it)[0].get<float>();
        sy = (*it)[1].get<float>();
        sz = (*it)[2].get<float>();
    }
    if (auto it = node.find("rotation"); it != node.end() && it->is_array() && it->size() == 4u)
    {
        qx = (*it)[0].get<float>();
        qy = (*it)[1].get<float>();
        qz = (*it)[2].get<float>();
        qw = (*it)[3].get<float>();
    }

    const float xx = qx * qx, yy = qy * qy, zz = qz * qz;
    const float xy = qx * qy, xz = qx * qz, yz = qy * qz;
    const float wx = qw * qx, wy = qw * qy, wz = qw * qz;

    out.m[0] = (1.0f - 2.0f * (yy + zz)) * sx;
    out.m[1] = (2.0f * (xy + wz)) * sx;
    out.m[2] = (2.0f * (xz - wy)) * sx;
    out.m[3] = 0.0f;

    out.m[4] = (2.0f * (xy - wz)) * sy;
    out.m[5] = (1.0f - 2.0f * (xx + zz)) * sy;
    out.m[6] = (2.0f * (yz + wx)) * sy;
    out.m[7] = 0.0f;

    out.m[8] = (2.0f * (xz + wy)) * sz;
    out.m[9] = (2.0f * (yz - wx)) * sz;
    out.m[10] = (1.0f - 2.0f * (xx + yy)) * sz;
    out.m[11] = 0.0f;

    out.m[12] = tx;
    out.m[13] = ty;
    out.m[14] = tz;
    out.m[15] = 1.0f;
    return out;
}

size_t ComponentByteSize(int componentType) noexcept
{
    switch (componentType)
    {
        case kCompByte:
        case kCompUByte: return 1u;
        case kCompShort:
        case kCompUShort: return 2u;
        case kCompUInt:
        case kCompFloat: return 4u;
        default: return 0u;
    }
}

size_t TypeComponentCount(std::string_view typeStr) noexcept
{
    if (typeStr == "SCALAR") return 1u;
    if (typeStr == "VEC2") return 2u;
    if (typeStr == "VEC3") return 3u;
    if (typeStr == "VEC4") return 4u;
    return 0u;
}

struct AccessorView
{
    const uint8_t* Data = nullptr;
    size_t Count = 0u;
    size_t Stride = 0u;
    size_t ElemBytes = 0u;
    size_t NumComponents = 0u;
    int ComponentType = 0;
    bool Normalized = false;
};

bool ResolveAccessor(const Json& root,
                     const uint8_t* binPtr,
                     size_t binSize,
                     int accessorIdx,
                     AccessorView& out,
                     std::string* outError)
{
    auto setErr = [&](const std::string& msg) {
        if (outError) *outError = msg;
        return false;
    };

    if (!root.contains("accessors") || !root["accessors"].is_array())
        return setErr("GLB missing accessors array");
    const auto& accessors = root["accessors"];
    if (accessorIdx < 0 || static_cast<size_t>(accessorIdx) >= accessors.size())
        return setErr("GLB accessor index out of range");
    const Json& acc = accessors[static_cast<size_t>(accessorIdx)];
    if (!acc.contains("bufferView") || !acc["bufferView"].is_number_integer())
        return setErr("GLB accessor missing bufferView");
    if (!root.contains("bufferViews") || !root["bufferViews"].is_array())
        return setErr("GLB missing bufferViews array");

    const int bvIdx = acc["bufferView"].get<int>();
    const auto& bufferViews = root["bufferViews"];
    if (bvIdx < 0 || static_cast<size_t>(bvIdx) >= bufferViews.size())
        return setErr("GLB bufferView index out of range");
    const Json& bv = bufferViews[static_cast<size_t>(bvIdx)];

    const int compType = acc.value("componentType", 0);
    const size_t compBytes = ComponentByteSize(compType);
    const size_t numComps = TypeComponentCount(acc.value("type", std::string{}));
    const size_t count = acc.value("count", size_t{0});
    if (compBytes == 0u || numComps == 0u)
        return setErr("GLB accessor has unsupported componentType or type");

    const size_t elemBytes = compBytes * numComps;
    const size_t bvOffset = bv.value("byteOffset", size_t{0});
    const size_t bvLength = bv.value("byteLength", size_t{0});
    const size_t accOffset = acc.value("byteOffset", size_t{0});
    const size_t stride = bv.contains("byteStride") ? bv["byteStride"].get<size_t>() : elemBytes;

    if (bvOffset > binSize || bvLength > binSize - bvOffset)
        return setErr("GLB bufferView exceeds BIN chunk bounds");
    if (accOffset > bvLength || stride < elemBytes)
        return setErr("GLB accessor offset/stride invalid");

    if (count > 0u)
    {
        if (count - 1u > (std::numeric_limits<size_t>::max() - elemBytes) / stride)
            return setErr("GLB accessor span overflows");
        const size_t required = (count - 1u) * stride + elemBytes;
        if (required > bvLength - accOffset)
            return setErr("GLB accessor exceeds bufferView bounds");
    }

    out.Data = binPtr + bvOffset + accOffset;
    out.Count = count;
    out.Stride = stride;
    out.ElemBytes = elemBytes;
    out.NumComponents = numComps;
    out.ComponentType = compType;
    out.Normalized = acc.value("normalized", false);
    return true;
}

float ReadNormalizedFloat(const uint8_t* ptr, int compType, bool normalized) noexcept
{
    switch (compType)
    {
        case kCompFloat: return ReadF32LE(ptr);
        case kCompUByte: return normalized ? (static_cast<float>(ptr[0]) / 255.0f) : static_cast<float>(ptr[0]);
        case kCompUShort:
        {
            const uint16_t v = ReadU16LE(ptr);
            return normalized ? (static_cast<float>(v) / 65535.0f) : static_cast<float>(v);
        }
        case kCompByte:
        {
            const int8_t v = static_cast<int8_t>(ptr[0]);
            return normalized ? std::max(-1.0f, static_cast<float>(v) / 127.0f) : static_cast<float>(v);
        }
        case kCompShort:
        {
            const int16_t v = static_cast<int16_t>(ReadU16LE(ptr));
            return normalized ? std::max(-1.0f, static_cast<float>(v) / 32767.0f) : static_cast<float>(v);
        }
        default: return 0.0f;
    }
}

void RecomputePartNormals(AnimaGlbPart& part)
{
    const size_t vertCount = part.Positions.size() / 3u;
    part.Normals.assign(vertCount * 3u, 0.0f);
    for (size_t i = 0u; i + 2u < part.Indices.size(); i += 3u)
    {
        const uint32_t i0 = part.Indices[i + 0u];
        const uint32_t i1 = part.Indices[i + 1u];
        const uint32_t i2 = part.Indices[i + 2u];
        if (i0 >= vertCount || i1 >= vertCount || i2 >= vertCount)
            continue;
        const float* p0 = &part.Positions[i0 * 3u];
        const float* p1 = &part.Positions[i1 * 3u];
        const float* p2 = &part.Positions[i2 * 3u];
        const float e1x = p1[0] - p0[0], e1y = p1[1] - p0[1], e1z = p1[2] - p0[2];
        const float e2x = p2[0] - p0[0], e2y = p2[1] - p0[1], e2z = p2[2] - p0[2];
        const float nx = e1y * e2z - e1z * e2y;
        const float ny = e1z * e2x - e1x * e2z;
        const float nz = e1x * e2y - e1y * e2x;
        for (uint32_t idx : {i0, i1, i2})
        {
            part.Normals[idx * 3u + 0u] += nx;
            part.Normals[idx * 3u + 1u] += ny;
            part.Normals[idx * 3u + 2u] += nz;
        }
    }
    for (size_t v = 0u; v < vertCount; ++v)
    {
        float* n = &part.Normals[v * 3u];
        const float lenSq = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
        if (std::isfinite(lenSq) && lenSq > 1e-12f)
        {
            const float inv = 1.0f / std::sqrt(lenSq);
            n[0] *= inv;
            n[1] *= inv;
            n[2] *= inv;
        }
        else
        {
            n[0] = 0.0f;
            n[1] = 1.0f;
            n[2] = 0.0f;
        }
    }
}

bool ExtractGlbChunks(std::span<const uint8_t> bytes,
                      Json& outJson,
                      const uint8_t*& outBinPtr,
                      size_t& outBinSize,
                      std::string* outError)
{
    auto setErr = [&](const std::string& msg) {
        if (outError) *outError = msg;
        return false;
    };

    outBinPtr = nullptr;
    outBinSize = 0u;

    if (bytes.size() < 12u)
        return setErr("GLB header truncated");
    const uint32_t magic = ReadU32LE(bytes.data());
    const uint32_t version = ReadU32LE(bytes.data() + 4u);
    const uint32_t totalLen = ReadU32LE(bytes.data() + 8u);
    if (magic != kGlbMagic)
        return setErr("Invalid GLB magic header");
    if (version != kGlbVersion)
        return setErr("Unsupported glTF version");
    if (totalLen < 12u || totalLen > bytes.size())
        return setErr("GLB declared length exceeds buffer");

    bool hasJson = false;
    std::string_view jsonText;
    size_t offset = 12u;
    while (offset < totalLen)
    {
        if (totalLen - offset < 8u)
            return setErr("GLB chunk header truncated");
        const uint32_t chunkLen = ReadU32LE(bytes.data() + offset);
        const uint32_t chunkType = ReadU32LE(bytes.data() + offset + 4u);
        offset += 8u;
        if (chunkLen > totalLen - offset)
            return setErr("GLB chunk payload exceeds file length");
        if (chunkType == kChunkJson && !hasJson)
        {
            jsonText = std::string_view(reinterpret_cast<const char*>(bytes.data() + offset), chunkLen);
            hasJson = true;
        }
        else if (chunkType == kChunkBin && !outBinPtr)
        {
            outBinPtr = bytes.data() + offset;
            outBinSize = chunkLen;
        }
        offset += chunkLen;
    }

    if (!hasJson)
        return setErr("GLB missing JSON chunk");

    outJson = Json::parse(jsonText.begin(), jsonText.end(), nullptr, false);
    if (outJson.is_discarded() || !outJson.is_object())
        return setErr("GLB JSON chunk invalid");
    return true;
}

std::shared_ptr<const AnimaDecodedTexture> DecodeEmbeddedImage(
    const Json& root,
    const uint8_t* binPtr,
    size_t binSize,
    int imageIdx,
    const std::string& debugName,
    std::unordered_map<int, std::shared_ptr<const AnimaDecodedTexture>>& imageCache)
{
    if (auto it = imageCache.find(imageIdx); it != imageCache.end())
        return it->second;

    if (!binPtr || !root.contains("images") || !root["images"].is_array() ||
        !root.contains("bufferViews") || !root["bufferViews"].is_array())
        return nullptr;

    const auto& images = root["images"];
    const auto& bufferViews = root["bufferViews"];
    if (imageIdx < 0 || static_cast<size_t>(imageIdx) >= images.size())
        return nullptr;

    const Json& img = images[static_cast<size_t>(imageIdx)];
    if (!img.contains("bufferView") || !img["bufferView"].is_number_integer())
        return nullptr;
    const int bvIdx = img["bufferView"].get<int>();
    if (bvIdx < 0 || static_cast<size_t>(bvIdx) >= bufferViews.size())
        return nullptr;

    const Json& bv = bufferViews[static_cast<size_t>(bvIdx)];
    const size_t bvOffset = bv.value("byteOffset", size_t{0});
    const size_t bvLength = bv.value("byteLength", size_t{0});
    if (bvLength == 0u || bvOffset > binSize || bvLength > binSize - bvOffset)
        return nullptr;

    const std::span<const uint8_t> encoded(binPtr + bvOffset, bvLength);
    Image::Image8 decoded = Image::Decode8(encoded, debugName, Image::DecodeChannels::Rgba);
    if (!decoded.Valid || decoded.Width == 0u || decoded.Height == 0u ||
        decoded.Pixels.size() != static_cast<size_t>(decoded.Width) * decoded.Height * 4u)
        return nullptr;

    auto tex = std::make_shared<AnimaDecodedTexture>();
    tex->Width = decoded.Width;
    tex->Height = decoded.Height;
    tex->Rgba8 = std::move(decoded.Pixels);
    tex->ContentHash = HashTextureBytes(tex->Width, tex->Height, tex->Rgba8);
    imageCache.emplace(imageIdx, tex);
    return tex;
}

bool ParseSceneNodeRecursive(
    const Json& root,
    const uint8_t* binPtr,
    size_t binSize,
    int nodeIdx,
    const Mat4& parentWorld,
    AnimaGlbSpeciesAsset& asset,
    std::unordered_map<int, std::shared_ptr<const AnimaDecodedTexture>>& imageCache,
    bool& materialRead,
    std::string* outError)
{
    if (!root.contains("nodes") || !root["nodes"].is_array())
        return true;
    const auto& nodes = root["nodes"];
    if (nodeIdx < 0 || static_cast<size_t>(nodeIdx) >= nodes.size())
        return true;

    const Json& node = nodes[static_cast<size_t>(nodeIdx)];
    const Mat4 local = ReadNodeLocalMatrix(node);
    const Mat4 world = MulMat4(parentWorld, local);

    std::string partName;
    std::string sideName;
    std::string roleName;
    uint32_t partCopies = 1u;
    if (node.contains("extras") && node["extras"].is_object())
    {
        const Json& ex = node["extras"];
        if (ex.contains("part") && ex["part"].is_string()) partName = ex["part"].get<std::string>();
        if (ex.contains("side") && ex["side"].is_string()) sideName = ex["side"].get<std::string>();
        if (ex.contains("role") && ex["role"].is_string()) roleName = ex["role"].get<std::string>();
        if (ex.contains("copies") && ex["copies"].is_number_integer())
        {
            const int c = ex["copies"].get<int>();
            if (c >= 1) partCopies = static_cast<uint32_t>(c);
        }
    }

    if (node.contains("mesh") && node["mesh"].is_number_integer() &&
        root.contains("meshes") && root["meshes"].is_array())
    {
        const int meshIdx = node["mesh"].get<int>();
        const auto& meshes = root["meshes"];
        if (meshIdx >= 0 && static_cast<size_t>(meshIdx) < meshes.size())
        {
            const Json& meshJson = meshes[static_cast<size_t>(meshIdx)];
            if (meshJson.contains("primitives") && meshJson["primitives"].is_array())
            {
                const bool keepPartLocalPivot = !partName.empty() && world.IsUpper3x3Identity();

                for (const Json& prim : meshJson["primitives"])
                {
                    if (!prim.contains("attributes") || !prim["attributes"].is_object())
                        continue;
                    const Json& attrs = prim["attributes"];
                    if (!attrs.contains("POSITION") || !attrs["POSITION"].is_number_integer())
                        continue;

                    AccessorView posView{};
                    if (!ResolveAccessor(root, binPtr, binSize, attrs["POSITION"].get<int>(), posView, outError))
                        return false;
                    if (posView.ComponentType != kCompFloat || posView.NumComponents != 3u || posView.Count == 0u)
                    {
                        if (outError) *outError = "GLB POSITION accessor must be FLOAT VEC3";
                        return false;
                    }

                    AnimaGlbPart part{};
                    part.Part = partName;
                    part.Side = sideName;
                    part.Role = roleName;
                    part.Copies = partCopies;
                    if (keepPartLocalPivot)
                    {
                        part.Pivot[0] = world.m[12];
                        part.Pivot[1] = world.m[13];
                        part.Pivot[2] = world.m[14];
                    }

                    const size_t vertCount = posView.Count;
                    part.Positions.resize(vertCount * 3u);
                    for (size_t v = 0u; v < vertCount; ++v)
                    {
                        const uint8_t* p = posView.Data + v * posView.Stride;
                        const float src[3] = {ReadF32LE(p), ReadF32LE(p + 4u), ReadF32LE(p + 8u)};
                        if (keepPartLocalPivot || world.IsIdentity())
                        {
                            part.Positions[v * 3u + 0u] = src[0];
                            part.Positions[v * 3u + 1u] = src[1];
                            part.Positions[v * 3u + 2u] = src[2];
                        }
                        else
                        {
                            TransformPoint(world, src, &part.Positions[v * 3u]);
                        }
                    }

                    bool hasNormals = false;
                    if (attrs.contains("NORMAL") && attrs["NORMAL"].is_number_integer())
                    {
                        AccessorView nrmView{};
                        if (ResolveAccessor(root, binPtr, binSize, attrs["NORMAL"].get<int>(), nrmView, nullptr) &&
                            nrmView.ComponentType == kCompFloat && nrmView.NumComponents == 3u &&
                            nrmView.Count == vertCount)
                        {
                            part.Normals.resize(vertCount * 3u);
                            for (size_t v = 0u; v < vertCount; ++v)
                            {
                                const uint8_t* p = nrmView.Data + v * nrmView.Stride;
                                const float src[3] = {ReadF32LE(p), ReadF32LE(p + 4u), ReadF32LE(p + 8u)};
                                if (keepPartLocalPivot || world.IsUpper3x3Identity())
                                {
                                    const float lenSq = src[0] * src[0] + src[1] * src[1] + src[2] * src[2];
                                    const float inv = (std::isfinite(lenSq) && lenSq > 1e-12f) ? (1.0f / std::sqrt(lenSq)) : 0.0f;
                                    if (inv > 0.0f)
                                    {
                                        part.Normals[v * 3u + 0u] = src[0] * inv;
                                        part.Normals[v * 3u + 1u] = src[1] * inv;
                                        part.Normals[v * 3u + 2u] = src[2] * inv;
                                    }
                                    else
                                    {
                                        part.Normals[v * 3u + 0u] = 0.0f;
                                        part.Normals[v * 3u + 1u] = 1.0f;
                                        part.Normals[v * 3u + 2u] = 0.0f;
                                    }
                                }
                                else
                                {
                                    TransformDirection(world, src, &part.Normals[v * 3u]);
                                }
                            }
                            hasNormals = true;
                        }
                    }

                    // Upstream COLOR_0 is already LINEAR RGB/RGBA (normalized u16/u8 or float).
                    if (attrs.contains("COLOR_0") && attrs["COLOR_0"].is_number_integer())
                    {
                        AccessorView colView{};
                        if (ResolveAccessor(root, binPtr, binSize, attrs["COLOR_0"].get<int>(), colView, nullptr) &&
                            (colView.NumComponents == 3u || colView.NumComponents == 4u) &&
                            (colView.ComponentType == kCompFloat || colView.ComponentType == kCompUByte ||
                             colView.ComponentType == kCompUShort) &&
                            colView.Count == vertCount)
                        {
                            const size_t cb = ComponentByteSize(colView.ComponentType);
                            part.Colors.resize(vertCount * 4u, 1.0f);
                            for (size_t v = 0u; v < vertCount; ++v)
                            {
                                const uint8_t* p = colView.Data + v * colView.Stride;
                                for (size_t c = 0u; c < colView.NumComponents; ++c)
                                {
                                    const float val = ReadNormalizedFloat(p + c * cb, colView.ComponentType, colView.Normalized);
                                    part.Colors[v * 4u + c] = std::isfinite(val) ? std::clamp(val, 0.0f, 1.0f) : 1.0f;
                                }
                            }
                            part.HasVertexColors = true;
                        }
                    }

                    if (attrs.contains("TEXCOORD_0") && attrs["TEXCOORD_0"].is_number_integer())
                    {
                        AccessorView uvView{};
                        if (ResolveAccessor(root, binPtr, binSize, attrs["TEXCOORD_0"].get<int>(), uvView, nullptr) &&
                            uvView.NumComponents == 2u &&
                            (uvView.ComponentType == kCompFloat || uvView.ComponentType == kCompUByte ||
                             uvView.ComponentType == kCompUShort) &&
                            uvView.Count == vertCount)
                        {
                            const size_t cb = ComponentByteSize(uvView.ComponentType);
                            part.TexCoords.resize(vertCount * 2u, 0.0f);
                            for (size_t v = 0u; v < vertCount; ++v)
                            {
                                const uint8_t* p = uvView.Data + v * uvView.Stride;
                                const float u = ReadNormalizedFloat(p, uvView.ComponentType, uvView.Normalized);
                                const float w = ReadNormalizedFloat(p + cb, uvView.ComponentType, uvView.Normalized);
                                part.TexCoords[v * 2u + 0u] = std::isfinite(u) ? u : 0.0f;
                                part.TexCoords[v * 2u + 1u] = std::isfinite(w) ? w : 0.0f;
                            }
                            part.HasTexCoords = true;
                        }
                    }

                    if (prim.contains("indices") && prim["indices"].is_number_integer())
                    {
                        AccessorView idxView{};
                        if (!ResolveAccessor(root, binPtr, binSize, prim["indices"].get<int>(), idxView, outError))
                            return false;
                        if (idxView.NumComponents != 1u ||
                            (idxView.ComponentType != kCompUByte && idxView.ComponentType != kCompUShort &&
                             idxView.ComponentType != kCompUInt))
                        {
                            if (outError) *outError = "GLB indices accessor unsupported";
                            return false;
                        }
                        part.Indices.resize(idxView.Count);
                        for (size_t i = 0u; i < idxView.Count; ++i)
                        {
                            const uint8_t* p = idxView.Data + i * idxView.Stride;
                            uint32_t idx = 0u;
                            if (idxView.ComponentType == kCompUByte) idx = p[0];
                            else if (idxView.ComponentType == kCompUShort) idx = ReadU16LE(p);
                            else idx = ReadU32LE(p);
                            if (idx >= vertCount)
                            {
                                if (outError) *outError = "GLB index out of vertex bounds";
                                return false;
                            }
                            part.Indices[i] = idx;
                        }
                    }
                    else
                    {
                        part.Indices.resize(vertCount);
                        for (size_t i = 0u; i < vertCount; ++i)
                            part.Indices[i] = static_cast<uint32_t>(i);
                    }

                    if (!hasNormals)
                        RecomputePartNormals(part);

                    if (prim.contains("material") && prim["material"].is_number_integer() &&
                        root.contains("materials") && root["materials"].is_array())
                    {
                        const int matIdx = prim["material"].get<int>();
                        const auto& mats = root["materials"];
                        if (matIdx >= 0 && static_cast<size_t>(matIdx) < mats.size())
                        {
                            const Json& mat = mats[static_cast<size_t>(matIdx)];
                            if (!materialRead)
                            {
                                if (mat.contains("doubleSided") && mat["doubleSided"].is_boolean())
                                    asset.DoubleSided = mat["doubleSided"].get<bool>();
                                if (mat.contains("pbrMetallicRoughness") && mat["pbrMetallicRoughness"].is_object())
                                {
                                    const Json& pbr = mat["pbrMetallicRoughness"];
                                    if (pbr.contains("roughnessFactor") && pbr["roughnessFactor"].is_number())
                                        asset.Roughness = std::clamp(pbr["roughnessFactor"].get<float>(), 0.04f, 1.0f);
                                    if (pbr.contains("metallicFactor") && pbr["metallicFactor"].is_number())
                                        asset.Metallic = std::clamp(pbr["metallicFactor"].get<float>(), 0.0f, 1.0f);
                                }
                                materialRead = true;
                            }

                            if (!asset.AlbedoTexture && mat.contains("pbrMetallicRoughness") &&
                                mat["pbrMetallicRoughness"].is_object())
                            {
                                const Json& pbr = mat["pbrMetallicRoughness"];
                                if (pbr.contains("baseColorTexture") && pbr["baseColorTexture"].is_object() &&
                                    pbr["baseColorTexture"].contains("index") &&
                                    pbr["baseColorTexture"]["index"].is_number_integer() &&
                                    root.contains("textures") && root["textures"].is_array())
                                {
                                    const int texIdx = pbr["baseColorTexture"]["index"].get<int>();
                                    const auto& textures = root["textures"];
                                    if (texIdx >= 0 && static_cast<size_t>(texIdx) < textures.size())
                                    {
                                        const Json& texJson = textures[static_cast<size_t>(texIdx)];
                                        if (texJson.contains("source") && texJson["source"].is_number_integer())
                                        {
                                            const int imgIdx = texJson["source"].get<int>();
                                            asset.AlbedoTexture = DecodeEmbeddedImage(
                                                root, binPtr, binSize, imgIdx,
                                                "anima-js:" + asset.SpeciesKey + ":albedo",
                                                imageCache);
                                        }
                                    }
                                }
                            }
                        }
                    }

                    asset.TotalVertices += static_cast<uint32_t>(vertCount);
                    asset.Parts.push_back(std::move(part));
                }
            }
        }
    }

    if (node.contains("children") && node["children"].is_array())
    {
        for (const Json& child : node["children"])
        {
            if (child.is_number_integer())
            {
                if (!ParseSceneNodeRecursive(root, binPtr, binSize, child.get<int>(),
                                             world, asset, imageCache, materialRead, outError))
                    return false;
            }
        }
    }
    return true;
}

bool ParseSceneToAsset(const Json& root,
                       const uint8_t* binPtr,
                       size_t binSize,
                       const Json& scene,
                       const std::string& speciesKey,
                       bool isSculpt,
                       std::unordered_map<int, std::shared_ptr<const AnimaDecodedTexture>>& imageCache,
                       std::shared_ptr<AnimaGlbSpeciesAsset>& outAsset,
                       int& outLod,
                       std::string* outError)
{
    auto asset = std::make_shared<AnimaGlbSpeciesAsset>();
    asset->SpeciesKey = speciesKey;
    asset->IsSculpted = isSculpt;
    outLod = 0;

    if (scene.contains("extras") && scene["extras"].is_object())
    {
        const Json& ex = scene["extras"];
        if (ex.contains("lod") && ex["lod"].is_number_integer())
            outLod = ex["lod"].get<int>();
        if (ex.contains("span") && ex["span"].is_number())
            asset->Span = ex["span"].get<float>();
        if (ex.contains("foot") && ex["foot"].is_number())
        {
            asset->Foot = ex["foot"].get<float>();
            asset->HasFoot = true;
        }
        if (ex.contains("head") && ex["head"].is_number())
            asset->Head = ex["head"].get<float>();
        if (ex.contains("anchors") && ex["anchors"].is_object())
        {
            const Json& anchors = ex["anchors"];
            if (anchors.contains("width") && anchors["width"].is_array() && !anchors["width"].empty() &&
                anchors["width"][0].is_number())
            {
                asset->HipWidth = anchors["width"][0].get<float>();
            }
        }
    }

    bool materialRead = false;
    const Mat4 identity{};
    if (scene.contains("nodes") && scene["nodes"].is_array())
    {
        for (const Json& nodeRef : scene["nodes"])
        {
            if (nodeRef.is_number_integer())
            {
                if (!ParseSceneNodeRecursive(root, binPtr, binSize, nodeRef.get<int>(),
                                             identity, *asset, imageCache, materialRead, outError))
                    return false;
            }
        }
    }

    if (asset->Parts.empty())
    {
        if (outError) *outError = "GLB scene contained no valid mesh primitives";
        return false;
    }

    outAsset = std::move(asset);
    return true;
}

bool ReadFileBytes(const std::filesystem::path& path, std::vector<uint8_t>& outBytes)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return false;
    const std::streamsize size = file.tellg();
    if (size <= 0)
        return false;
    file.seekg(0, std::ios::beg);
    outBytes.resize(static_cast<size_t>(size));
    return static_cast<bool>(file.read(reinterpret_cast<char*>(outBytes.data()), size));
}

std::filesystem::path DefaultCacheDirectory()
{
    std::error_code ec;
#if defined(__APPLE__)
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0')
        return std::filesystem::path(home) / "Library" / "Caches" / "LuciaEngine" / "anima-js" / "v0.7.1";
#elif defined(_WIN32)
    if (const char* localAppData = std::getenv("LOCALAPPDATA"); localAppData && localAppData[0] != '\0')
        return std::filesystem::path(localAppData) / "LuciaEngine" / "anima-js" / "v0.7.1";
#else
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && xdg[0] != '\0')
        return std::filesystem::path(xdg) / "lucia-engine" / "anima-js" / "v0.7.1";
    if (const char* home = std::getenv("HOME"); home && home[0] != '\0')
        return std::filesystem::path(home) / ".cache" / "lucia-engine" / "anima-js" / "v0.7.1";
#endif
    return std::filesystem::temp_directory_path(ec) / "lucia-anima-js-v0.7.1";
}

bool WriteBytesAtomically(const std::filesystem::path& dest,
                          std::span<const uint8_t> bytes,
                          uint64_t seq,
                          std::string* outError)
{
    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);
    if (ec)
    {
        if (outError) *outError = "Failed to create cache directory: " + ec.message();
        return false;
    }

    const std::filesystem::path tmpPath =
        dest.string() + ".part." + std::to_string(CurrentProcessId()) + "." + std::to_string(seq);
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out)
        {
            if (outError) *outError = "Failed to open temporary cache file";
            return false;
        }
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out)
        {
            out.close();
            std::filesystem::remove(tmpPath, ec);
            if (outError) *outError = "Failed to write temporary cache file";
            return false;
        }
    }

    std::filesystem::rename(tmpPath, dest, ec);
    if (ec)
    {
        std::error_code rmEc;
        std::filesystem::remove(dest, rmEc);
        ec.clear();
        std::filesystem::rename(tmpPath, dest, ec);
        if (ec)
        {
            std::filesystem::remove(tmpPath, rmEc);
            if (outError) *outError = "Failed to commit cache file: " + ec.message();
            return false;
        }
    }
    return true;
}

} // namespace

bool HasSculptedVariant(std::string_view speciesKey) noexcept
{
    for (std::string_view k : kSculptedSpeciesKeys)
    {
        if (k == speciesKey)
            return true;
    }
    return false;
}

std::string GetPackRelativePath(AnimalPack pack)
{
    if (pack == AnimalPack::Core)
        return "assets/insects.glb";
    const PackInfo& info = GetPackInfo(pack);
    const std::string key = (info.Key && info.Key[0]) ? info.Key : "core";
    if (static_cast<uint8_t>(pack) <= static_cast<uint8_t>(AnimalPack::Lowlands))
        return "assets/insects-" + key + ".glb";
    return "assets/animals-" + key + ".glb";
}

std::string GetSculptRelativePath(std::string_view speciesKey)
{
    return "extras/sculpts/" + std::string(speciesKey) + ".glb";
}

std::string GetPackUrl(AnimalPack pack)
{
    return std::string(kAnimaUpstreamRawBase) + GetPackRelativePath(pack);
}

std::string GetSculptUrl(std::string_view speciesKey)
{
    return std::string(kAnimaUpstreamRawBase) + GetSculptRelativePath(speciesKey);
}

bool ParseAnimaGlbPack(
    std::span<const uint8_t> bytes,
    std::unordered_map<std::string, std::shared_ptr<AnimaGlbSpeciesAsset>>& outSpecies,
    std::string* outError)
{
    outSpecies.clear();
    Json root;
    const uint8_t* binPtr = nullptr;
    size_t binSize = 0u;
    if (!ExtractGlbChunks(bytes, root, binPtr, binSize, outError))
        return false;
    if (!binPtr)
    {
        if (outError) *outError = "GLB pack missing BIN chunk";
        return false;
    }
    if (!root.contains("scenes") || !root["scenes"].is_array())
    {
        if (outError) *outError = "GLB pack missing scenes array";
        return false;
    }

    std::unordered_map<int, std::shared_ptr<const AnimaDecodedTexture>> imageCache;
    std::unordered_map<std::string, int> bestLod;

    for (const Json& scene : root["scenes"])
    {
        if (!scene.is_object())
            continue;
        std::string key;
        int lod = 0;
        if (scene.contains("extras") && scene["extras"].is_object())
        {
            const Json& ex = scene["extras"];
            if (ex.contains("key") && ex["key"].is_string())
                key = ex["key"].get<std::string>();
            if (ex.contains("lod") && ex["lod"].is_number_integer())
                lod = ex["lod"].get<int>();
        }
        if (key.empty() && scene.contains("name") && scene["name"].is_string())
            key = scene["name"].get<std::string>();
        if (key.empty())
            continue;

        if (auto it = bestLod.find(key); it != bestLod.end() && it->second <= lod)
            continue;

        std::shared_ptr<AnimaGlbSpeciesAsset> parsed;
        int parsedLod = lod;
        std::string sceneErr;
        if (!ParseSceneToAsset(root, binPtr, binSize, scene, key, /*isSculpt=*/false,
                               imageCache, parsed, parsedLod, &sceneErr))
        {
            if (outError) *outError = "Failed parsing scene '" + key + "': " + sceneErr;
            return false;
        }
        bestLod[key] = parsedLod;
        outSpecies[key] = std::move(parsed);
    }

    if (outSpecies.empty())
    {
        if (outError) *outError = "GLB pack contained no species scenes";
        return false;
    }
    return true;
}

bool ParseAnimaGlbSculpt(
    std::span<const uint8_t> bytes,
    std::string_view speciesKey,
    std::shared_ptr<AnimaGlbSpeciesAsset>& outAsset,
    std::string* outError)
{
    outAsset.reset();
    Json root;
    const uint8_t* binPtr = nullptr;
    size_t binSize = 0u;
    if (!ExtractGlbChunks(bytes, root, binPtr, binSize, outError))
        return false;
    if (!binPtr)
    {
        if (outError) *outError = "GLB sculpt missing BIN chunk";
        return false;
    }
    if (!root.contains("scenes") || !root["scenes"].is_array() || root["scenes"].empty())
    {
        if (outError) *outError = "GLB sculpt missing scenes array";
        return false;
    }

    std::unordered_map<int, std::shared_ptr<const AnimaDecodedTexture>> imageCache;
    const int sceneIdx = root.contains("scene") && root["scene"].is_number_integer()
                             ? std::clamp(root["scene"].get<int>(), 0,
                                          static_cast<int>(root["scenes"].size()) - 1)
                             : 0;
    int outLod = 0;
    return ParseSceneToAsset(root, binPtr, binSize,
                             root["scenes"][static_cast<size_t>(sceneIdx)],
                             std::string(speciesKey), /*isSculpt=*/true,
                             imageCache, outAsset, outLod, outError);
}

AnimaJsAssetCache& AnimaJsAssetCache::Get()
{
    static AnimaJsAssetCache instance;
    return instance;
}

AnimaJsAssetCache::~AnimaJsAssetCache()
{
    m_Shutdown.store(true, std::memory_order_release);
    JoinWorkers();
}

void AnimaJsAssetCache::JoinWorkers()
{
    std::vector<std::thread> toJoin;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        toJoin = std::move(m_Workers);
    }
    for (auto& t : toJoin)
    {
        if (t.joinable())
            t.join();
    }
}

std::filesystem::path AnimaJsAssetCache::GetCacheDirectoryLocked() const
{
    if (!m_CacheDirOverride.empty())
        return m_CacheDirOverride;
    return DefaultCacheDirectory();
}

std::filesystem::path AnimaJsAssetCache::GetCacheDirectory() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return GetCacheDirectoryLocked();
}

void AnimaJsAssetCache::SetCacheDirectoryOverride(const std::filesystem::path& dir)
{
    m_Shutdown.store(true, std::memory_order_release);
    JoinWorkers();
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Shutdown.store(false, std::memory_order_release);
    m_CacheDirOverride = dir;
    m_FileStates.clear();
    m_PackAssets.clear();
    m_SculptAssets.clear();
    m_PackAssetLod.clear();
    m_CacheRevision.fetch_add(1u, std::memory_order_release);
}

std::filesystem::path AnimaJsAssetCache::ResolveDiskPathLocked(const std::string& relPath) const
{
    return GetCacheDirectoryLocked() / relPath;
}

bool AnimaJsAssetCache::LoadFromDiskLocked(const std::string& relPath,
                                           bool isSculpt,
                                           std::string_view speciesKey,
                                           std::string* outError)
{
    const std::filesystem::path diskPath = ResolveDiskPathLocked(relPath);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(diskPath, ec) || ec)
        return false;

    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(diskPath, bytes))
    {
        if (outError) *outError = "Failed to read cached GLB";
        return false;
    }

    if (isSculpt)
    {
        std::shared_ptr<AnimaGlbSpeciesAsset> asset;
        std::string parseErr;
        if (!ParseAnimaGlbSculpt(bytes, speciesKey, asset, &parseErr))
        {
            if (outError) *outError = parseErr;
            FileState& st = m_FileStates[relPath];
            st.State = AnimaAssetState::Failed;
            st.Error = parseErr;
            st.Parsed = false;
            return false;
        }
        m_SculptAssets[std::string(speciesKey)] = std::move(asset);
        FileState& st = m_FileStates[relPath];
        st.State = AnimaAssetState::Ready;
        st.Error.clear();
        st.Parsed = true;
        m_CacheRevision.fetch_add(1u, std::memory_order_release);
        return true;
    }
    else
    {
        std::unordered_map<std::string, std::shared_ptr<AnimaGlbSpeciesAsset>> parsed;
        std::string parseErr;
        if (!ParseAnimaGlbPack(bytes, parsed, &parseErr))
        {
            if (outError) *outError = parseErr;
            FileState& st = m_FileStates[relPath];
            st.State = AnimaAssetState::Failed;
            st.Error = parseErr;
            st.Parsed = false;
            return false;
        }
        for (auto& [k, v] : parsed)
        {
            m_PackAssets[k] = std::move(v);
            m_PackAssetLod[k] = 0;
        }
        FileState& st = m_FileStates[relPath];
        st.State = AnimaAssetState::Ready;
        st.Error.clear();
        st.Parsed = true;
        m_CacheRevision.fetch_add(1u, std::memory_order_release);
        return true;
    }
}

void AnimaJsAssetCache::StartBackgroundDownload(const std::string& relPath,
                                                bool isSculpt,
                                                std::string speciesKey)
{
    if (m_Shutdown.load(std::memory_order_acquire))
        return;

    if (!HttpClient::IsAvailable())
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        FileState& st = m_FileStates[relPath];
        st.State = AnimaAssetState::Failed;
        st.Error = "HTTP client unavailable on this platform";
        return;
    }

    if (m_ActiveWorkers.load(std::memory_order_acquire) >= kMaxConcurrentDownloads)
        return;

    std::filesystem::path diskPath;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        FileState& st = m_FileStates[relPath];
        if (st.State == AnimaAssetState::Downloading || st.State == AnimaAssetState::Ready)
            return;
        st.State = AnimaAssetState::Downloading;
        st.Error.clear();
        diskPath = ResolveDiskPathLocked(relPath);
    }

    m_ActiveWorkers.fetch_add(1u, std::memory_order_relaxed);
    const std::string url = std::string(kAnimaUpstreamRawBase) + relPath;
    const uint64_t seq = m_TempFileSeq.fetch_add(1u, std::memory_order_relaxed);

    std::thread worker([this, relPath, isSculpt, speciesKey = std::move(speciesKey), url, diskPath, seq]() {
        struct Guard
        {
            std::atomic<uint32_t>& Counter;
            ~Guard() { Counter.fetch_sub(1u, std::memory_order_release); }
        } guard{m_ActiveWorkers};

        HttpClient::GetOptions opts{};
        opts.MaxResponseBytes = kMaxGlbDownloadBytes;
        opts.Timeout = std::chrono::seconds(60);
        opts.Cancellation = &m_Shutdown;

        const HttpClient::HttpResponse resp = HttpClient::Get(url, {}, opts);
        if (m_Shutdown.load(std::memory_order_acquire) || resp.cancelled)
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            FileState& st = m_FileStates[relPath];
            if (st.State == AnimaAssetState::Downloading)
                st.State = AnimaAssetState::NotRequested;
            return;
        }

        if (!resp.success || resp.statusCode < 200 || resp.statusCode >= 300 || resp.body.empty())
        {
            std::string err = resp.error;
            if (err.empty())
                err = "HTTP " + std::to_string(resp.statusCode);
            std::lock_guard<std::mutex> lock(m_Mutex);
            FileState& st = m_FileStates[relPath];
            st.State = AnimaAssetState::Failed;
            st.Error = std::move(err);
            return;
        }

        const std::span<const uint8_t> rawBytes(
            reinterpret_cast<const uint8_t*>(resp.body.data()), resp.body.size());

        // Validate parse before committing to disk so corrupt payloads never poison cache.
        std::string parseErr;
        if (isSculpt)
        {
            std::shared_ptr<AnimaGlbSpeciesAsset> asset;
            if (!ParseAnimaGlbSculpt(rawBytes, speciesKey, asset, &parseErr))
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                FileState& st = m_FileStates[relPath];
                st.State = AnimaAssetState::Failed;
                st.Error = std::move(parseErr);
                return;
            }

            std::string writeErr;
            WriteBytesAtomically(diskPath, rawBytes, seq, &writeErr);

            std::lock_guard<std::mutex> lock(m_Mutex);
            m_SculptAssets[speciesKey] = std::move(asset);
            FileState& st = m_FileStates[relPath];
            st.State = AnimaAssetState::Ready;
            st.Error.clear();
            st.Parsed = true;
            m_CacheRevision.fetch_add(1u, std::memory_order_release);
        }
        else
        {
            std::unordered_map<std::string, std::shared_ptr<AnimaGlbSpeciesAsset>> parsed;
            if (!ParseAnimaGlbPack(rawBytes, parsed, &parseErr))
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                FileState& st = m_FileStates[relPath];
                st.State = AnimaAssetState::Failed;
                st.Error = std::move(parseErr);
                return;
            }

            std::string writeErr;
            WriteBytesAtomically(diskPath, rawBytes, seq, &writeErr);

            std::lock_guard<std::mutex> lock(m_Mutex);
            for (auto& [k, v] : parsed)
            {
                m_PackAssets[k] = std::move(v);
                m_PackAssetLod[k] = 0;
            }
            FileState& st = m_FileStates[relPath];
            st.State = AnimaAssetState::Ready;
            st.Error.clear();
            st.Parsed = true;
            m_CacheRevision.fetch_add(1u, std::memory_order_release);
        }
    });

    std::lock_guard<std::mutex> lock(m_Mutex);
    m_Workers.push_back(std::move(worker));
}

AnimaSpeciesAssetQuery AnimaJsAssetCache::GetSpeciesAsset(uint16_t speciesIndex,
                                                          bool preferSculpted,
                                                          bool allowNetworkDownload)
{
    AnimaSpeciesAssetQuery result{};
    if (GetSpeciesCount() == 0u)
        return result;

    const SpeciesInfo& sp = GetSpeciesByIndex(speciesIndex);
    const std::string key = sp.Key ? sp.Key : "";
    const bool useSculpt = preferSculpted && HasSculptedVariant(key);
    const std::string relPath = useSculpt ? GetSculptRelativePath(key) : GetPackRelativePath(sp.Pack);
    result.SourceFileName = FileNameFromRelPath(relPath);

    bool needDownload = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (useSculpt)
        {
            if (auto it = m_SculptAssets.find(key); it != m_SculptAssets.end() && it->second)
            {
                result.Asset = it->second;
                result.State = AnimaAssetState::Ready;
                return result;
            }
        }
        else
        {
            if (auto it = m_PackAssets.find(key); it != m_PackAssets.end() && it->second)
            {
                result.Asset = it->second;
                result.State = AnimaAssetState::Ready;
                return result;
            }
        }

        const auto stIt = m_FileStates.find(relPath);
        if (stIt != m_FileStates.end() && stIt->second.State == AnimaAssetState::Downloading)
        {
            result.State = AnimaAssetState::Downloading;
            return result;
        }
        if (stIt != m_FileStates.end() && stIt->second.State == AnimaAssetState::Failed)
        {
            result.State = AnimaAssetState::Failed;
            result.ErrorMessage = stIt->second.Error;
            return result;
        }

        std::string loadErr;
        if (LoadFromDiskLocked(relPath, useSculpt, key, &loadErr))
        {
            result.Asset = useSculpt ? m_SculptAssets[key] : m_PackAssets[key];
            result.State = result.Asset ? AnimaAssetState::Ready : AnimaAssetState::Failed;
            return result;
        }

        if (!loadErr.empty())
        {
            result.State = AnimaAssetState::Failed;
            result.ErrorMessage = loadErr;
            return result;
        }

        needDownload = allowNetworkDownload;
    }

    if (needDownload)
    {
        StartBackgroundDownload(relPath, useSculpt, key);
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto stIt = m_FileStates.find(relPath);
        if (stIt != m_FileStates.end())
        {
            result.State = stIt->second.State;
            result.ErrorMessage = stIt->second.Error;
        }
    }

    return result;
}

bool AnimaJsAssetCache::PollDiskAvailability(uint16_t speciesIndex, bool preferSculpted)
{
    if (GetSpeciesCount() == 0u)
        return false;

    const SpeciesInfo& sp = GetSpeciesByIndex(speciesIndex);
    const std::string key = sp.Key ? sp.Key : "";
    const bool useSculpt = preferSculpted && HasSculptedVariant(key);
    const std::string relPath = useSculpt ? GetSculptRelativePath(key) : GetPackRelativePath(sp.Pack);

    std::lock_guard<std::mutex> lock(m_Mutex);
    if (useSculpt)
    {
        if (m_SculptAssets.find(key) != m_SculptAssets.end())
            return false;
    }
    else
    {
        if (m_PackAssets.find(key) != m_PackAssets.end())
            return false;
    }

    std::error_code ec;
    const std::filesystem::path diskPath = ResolveDiskPathLocked(relPath);
    if (!std::filesystem::is_regular_file(diskPath, ec) || ec)
        return false;

    return LoadFromDiskLocked(relPath, useSculpt, key, nullptr);
}

void AnimaJsAssetCache::RetrySpeciesDownload(uint16_t speciesIndex, bool preferSculpted)
{
    if (GetSpeciesCount() == 0u)
        return;

    const SpeciesInfo& sp = GetSpeciesByIndex(speciesIndex);
    const std::string key = sp.Key ? sp.Key : "";
    const bool useSculpt = preferSculpted && HasSculptedVariant(key);
    const std::string relPath = useSculpt ? GetSculptRelativePath(key) : GetPackRelativePath(sp.Pack);

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        auto it = m_FileStates.find(relPath);
        if (it != m_FileStates.end() && it->second.State == AnimaAssetState::Failed)
            m_FileStates.erase(it);
    }

    StartBackgroundDownload(relPath, useSculpt, key);
}

bool AnimaJsAssetCache::DownloadAndCacheSync(uint16_t speciesIndex,
                                             bool preferSculpted,
                                             std::string* outError)
{
    if (GetSpeciesCount() == 0u)
    {
        if (outError) *outError = "Species catalog empty";
        return false;
    }

    const SpeciesInfo& sp = GetSpeciesByIndex(speciesIndex);
    const std::string key = sp.Key ? sp.Key : "";
    const bool useSculpt = preferSculpted && HasSculptedVariant(key);
    const std::string relPath = useSculpt ? GetSculptRelativePath(key) : GetPackRelativePath(sp.Pack);

    std::filesystem::path diskPath;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (useSculpt && m_SculptAssets.find(key) != m_SculptAssets.end())
            return true;
        if (!useSculpt && m_PackAssets.find(key) != m_PackAssets.end())
            return true;
        std::string loadErr;
        if (LoadFromDiskLocked(relPath, useSculpt, key, &loadErr))
            return true;
        diskPath = ResolveDiskPathLocked(relPath);
    }

    if (!HttpClient::IsAvailable())
    {
        if (outError) *outError = "HTTP client unavailable";
        return false;
    }

    HttpClient::GetOptions opts{};
    opts.MaxResponseBytes = kMaxGlbDownloadBytes;
    opts.Timeout = std::chrono::seconds(90);
    opts.Cancellation = &m_Shutdown;

    const std::string url = std::string(kAnimaUpstreamRawBase) + relPath;
    const HttpClient::HttpResponse resp = HttpClient::Get(url, {}, opts);
    if (!resp.success || resp.statusCode < 200 || resp.statusCode >= 300 || resp.body.empty())
    {
        if (outError)
        {
            *outError = resp.error.empty()
                            ? ("HTTP " + std::to_string(resp.statusCode) + " for " + url)
                            : (resp.error + " (" + url + ")");
        }
        return false;
    }

    const std::span<const uint8_t> rawBytes(
        reinterpret_cast<const uint8_t*>(resp.body.data()), resp.body.size());
    const uint64_t seq = m_TempFileSeq.fetch_add(1u, std::memory_order_relaxed);

    std::string parseErr;
    if (useSculpt)
    {
        std::shared_ptr<AnimaGlbSpeciesAsset> asset;
        if (!ParseAnimaGlbSculpt(rawBytes, key, asset, &parseErr))
        {
            if (outError) *outError = parseErr;
            return false;
        }
        WriteBytesAtomically(diskPath, rawBytes, seq, outError);
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_SculptAssets[key] = std::move(asset);
        FileState& st = m_FileStates[relPath];
        st.State = AnimaAssetState::Ready;
        st.Error.clear();
        st.Parsed = true;
        m_CacheRevision.fetch_add(1u, std::memory_order_release);
        return true;
    }
    else
    {
        std::unordered_map<std::string, std::shared_ptr<AnimaGlbSpeciesAsset>> parsed;
        if (!ParseAnimaGlbPack(rawBytes, parsed, &parseErr))
        {
            if (outError) *outError = parseErr;
            return false;
        }
        WriteBytesAtomically(diskPath, rawBytes, seq, outError);
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (auto& [k, v] : parsed)
        {
            m_PackAssets[k] = std::move(v);
            m_PackAssetLod[k] = 0;
        }
        FileState& st = m_FileStates[relPath];
        st.State = AnimaAssetState::Ready;
        st.Error.clear();
        st.Parsed = true;
        m_CacheRevision.fetch_add(1u, std::memory_order_release);
        return m_PackAssets.find(key) != m_PackAssets.end();
    }
}

} // namespace GameEngine::AnimaJs
