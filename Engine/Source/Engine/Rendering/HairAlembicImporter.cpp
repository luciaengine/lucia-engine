#include "Engine/Rendering/HairAlembicImporter.h"

#include "Mathematics/Geometry.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <string_view>

namespace GameEngine::Engine::Renderer
{
namespace
{
constexpr size_t kOgawaHeaderSize = 16u;
constexpr uint64_t kOgawaDataFlag = 1ull << 63u;
constexpr uint64_t kOgawaOffsetMask = (1ull << 63u) - 1ull;
constexpr std::array<uint8_t, 5> kOgawaMagic = {'O', 'g', 'a', 'w', 'a'};
constexpr uint8_t kOgawaVersionMajor = 0x00u;
constexpr uint8_t kOgawaVersionMinor = 0x01u;
constexpr size_t kAlembicDigestKeySize = 16u;
constexpr uint32_t kMaxPropertyNameLength = 256u;

bool Fail(HairAlembicImportResult& out, std::string_view message)
{
    out.Success = false;
    out.Error.assign(message.data(), message.size());
    out.Headers.clear();
    out.Vertices.clear();
    out.Materials.clear();
    return false;
}

bool HasBytes(std::span<const uint8_t> buffer, uint64_t offset, uint64_t count)
{
    return offset <= buffer.size() && count <= buffer.size() - offset;
}

uint32_t ReadLeU32(std::span<const uint8_t> buffer, uint64_t offset)
{
    const uint8_t* p = buffer.data() + offset;
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

int32_t ReadLeI32(std::span<const uint8_t> buffer, uint64_t offset)
{
    return std::bit_cast<int32_t>(ReadLeU32(buffer, offset));
}

uint64_t ReadLeU64(std::span<const uint8_t> buffer, uint64_t offset)
{
    const uint8_t* p = buffer.data() + offset;
    return static_cast<uint64_t>(p[0]) |
           (static_cast<uint64_t>(p[1]) << 8u) |
           (static_cast<uint64_t>(p[2]) << 16u) |
           (static_cast<uint64_t>(p[3]) << 24u) |
           (static_cast<uint64_t>(p[4]) << 32u) |
           (static_cast<uint64_t>(p[5]) << 40u) |
           (static_cast<uint64_t>(p[6]) << 48u) |
           (static_cast<uint64_t>(p[7]) << 56u);
}

float ReadLeF32(std::span<const uint8_t> buffer, uint64_t offset)
{
    return std::bit_cast<float>(ReadLeU32(buffer, offset));
}

struct OgawaGroupView
{
    uint64_t ChildCount = 0u;
    uint64_t ChildrenOffset = 0u;
};

bool ReadGroupNode(
    std::span<const uint8_t> buffer,
    uint64_t offset,
    const HairAlembicImportOptions& options,
    OgawaGroupView& outGroup,
    std::string& outError)
{
    if (offset < kOgawaHeaderSize || !HasBytes(buffer, offset, 8u))
    {
        outError = "Ogawa group offset out of bounds";
        return false;
    }
    const uint64_t childCount = ReadLeU64(buffer, offset);
    if (childCount > options.MaxChildrenPerGroup)
    {
        outError = "Ogawa group child count exceeds safety limit";
        return false;
    }
    if (childCount > (std::numeric_limits<uint64_t>::max() / 8u))
    {
        outError = "Ogawa group child table size overflow";
        return false;
    }
    const uint64_t tableBytes = childCount * 8u;
    const uint64_t childrenOffset = offset + 8u;
    if (!HasBytes(buffer, childrenOffset, tableBytes))
    {
        outError = "Ogawa group child table truncated";
        return false;
    }
    outGroup.ChildCount = childCount;
    outGroup.ChildrenOffset = childrenOffset;
    return true;
}

bool ReadDataNode(
    std::span<const uint8_t> buffer,
    uint64_t offset,
    std::span<const uint8_t>& outPayload,
    std::string& outError)
{
    if (offset == 0u)
    {
        outPayload = {};
        return true;
    }
    if (offset < kOgawaHeaderSize || !HasBytes(buffer, offset, 8u))
    {
        outError = "Ogawa data offset out of bounds";
        return false;
    }
    const uint64_t byteSize = ReadLeU64(buffer, offset);
    const uint64_t payloadOffset = offset + 8u;
    if (!HasBytes(buffer, payloadOffset, byteSize))
    {
        outError = "Ogawa data payload truncated";
        return false;
    }
    outPayload = buffer.subspan(static_cast<size_t>(payloadOffset), static_cast<size_t>(byteSize));
    return true;
}

/// Unwraps either a direct Data child or a sample Group whose first Data child holds the raw array payload.
bool TryReadPropertyPayload(
    std::span<const uint8_t> buffer,
    uint64_t childDescriptor,
    const HairAlembicImportOptions& options,
    std::span<const uint8_t>& outPayload,
    std::string& outError)
{
    const bool isData = (childDescriptor & kOgawaDataFlag) != 0u;
    const uint64_t offset = childDescriptor & kOgawaOffsetMask;
    if (isData)
        return ReadDataNode(buffer, offset, outPayload, outError);

    if (offset == 0u)
    {
        outPayload = {};
        return true;
    }

    OgawaGroupView sampleGroup{};
    if (!ReadGroupNode(buffer, offset, options, sampleGroup, outError))
        return false;
    if (sampleGroup.ChildCount == 0u)
    {
        outPayload = {};
        return true;
    }
    const uint64_t firstDesc = ReadLeU64(buffer, sampleGroup.ChildrenOffset);
    if ((firstDesc & kOgawaDataFlag) == 0u)
    {
        outPayload = {};
        return true;
    }
    return ReadDataNode(buffer, firstDesc & kOgawaOffsetMask, outPayload, outError);
}

std::span<const uint8_t> StripOptionalDigestPrefix(std::span<const uint8_t> payload, size_t stride)
{
    if (stride == 0u || payload.empty())
        return payload;
    if ((payload.size() % stride) == 0u)
        return payload;
    if (payload.size() >= kAlembicDigestKeySize && ((payload.size() - kAlembicDigestKeySize) % stride) == 0u)
        return payload.subspan(kAlembicDigestKeySize);
    return payload;
}

struct RawCurveArrays
{
    bool HasCounts = false;
    bool HasPositions = false;
    bool HasWidths = false;
    std::span<const uint8_t> CountsPayload{};
    std::span<const uint8_t> PositionsPayload{};
    std::span<const uint8_t> WidthsPayload{};
};

/// Recognizes length-prefixed UTF-8 tagged property chunks: [u32 nameLen][name bytes][payload...].
bool TryParseTaggedPropertyChunk(
    std::span<const uint8_t> payload,
    std::string_view& outName,
    std::span<const uint8_t>& outBody)
{
    if (payload.size() < 4u)
        return false;
    const uint32_t nameLen = ReadLeU32(payload, 0u);
    if (nameLen == 0u || nameLen > kMaxPropertyNameLength || payload.size() - 4u < nameLen)
        return false;
    for (uint32_t i = 0u; i < nameLen; ++i)
    {
        const uint8_t ch = payload[4u + i];
        if (ch < 0x20u || ch > 0x7Eu)
            return false;
    }
    outName = std::string_view(reinterpret_cast<const char*>(payload.data() + 4u), nameLen);
    outBody = payload.subspan(4u + nameLen);
    return true;
}

/// Parses an Alembic property-header blob searching for ordered property declarations matching sibling count.
bool TryParseHeaderBlobMapping(
    std::span<const uint8_t> headerBlob,
    uint64_t propertyCount,
    std::vector<std::string_view>& outNames)
{
    outNames.clear();
    if (headerBlob.size() < 4u || propertyCount == 0u)
        return false;

    const std::string_view text(reinterpret_cast<const char*>(headerBlob.data()), headerBlob.size());
    if (text.find("nVertices") == std::string_view::npos && text.find("\"P\"") == std::string_view::npos)
    {
        // Require at least a recognized curves marker before heuristically slicing header strings.
        if (text.find("AbcGeom_Curves_v1") == std::string_view::npos &&
            text.find("GE_HAIR_CURVES_V1") == std::string_view::npos)
        {
            return false;
        }
    }

    size_t cursor = 0u;
    while (cursor + 4u <= headerBlob.size() && outNames.size() < propertyCount)
    {
        const uint32_t len = ReadLeU32(headerBlob, cursor);
        if (len >= 1u && len <= 64u && len <= headerBlob.size() - (cursor + 4u))
        {
            bool printable = true;
            for (uint32_t i = 0u; i < len; ++i)
            {
                const uint8_t ch = headerBlob[cursor + 4u + i];
                const bool okChar = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                                    (ch >= '0' && ch <= '9') || ch == '_' || ch == '.';
                if (!okChar)
                {
                    printable = false;
                    break;
                }
            }
            if (printable)
            {
                const std::string_view candidate(
                    reinterpret_cast<const char*>(headerBlob.data() + cursor + 4u), len);
                if (candidate == "nVertices" || candidate == "P" || candidate == "widths" ||
                    candidate == ".geom" || candidate == ".selfBnds")
                {
                    outNames.push_back(candidate);
                    cursor += 4u + len;
                    continue;
                }
            }
        }
        ++cursor;
    }

    return !outNames.empty();
}

bool ValidateAndBuildGroom(
    const RawCurveArrays& raw,
    const HairAlembicImportOptions& options,
    HairAlembicImportResult& out)
{
    if (!raw.HasCounts || !raw.HasPositions)
        return Fail(out, "Alembic curve group missing required nVertices or P properties");

    const std::span<const uint8_t> posBytes = StripOptionalDigestPrefix(raw.PositionsPayload, 12u);
    const bool hasDigestPrefix = posBytes.size() != raw.PositionsPayload.size();
    const std::span<const uint8_t> countsBytes =
        (hasDigestPrefix && raw.CountsPayload.size() >= kAlembicDigestKeySize)
            ? raw.CountsPayload.subspan(kAlembicDigestKeySize)
            : StripOptionalDigestPrefix(raw.CountsPayload, 4u);
    const std::span<const uint8_t> widthBytes =
        raw.HasWidths
            ? ((hasDigestPrefix && raw.WidthsPayload.size() >= kAlembicDigestKeySize)
                   ? raw.WidthsPayload.subspan(kAlembicDigestKeySize)
                   : StripOptionalDigestPrefix(raw.WidthsPayload, 4u))
            : std::span<const uint8_t>{};

    if (countsBytes.empty() || (countsBytes.size() % 4u) != 0u)
        return Fail(out, "Alembic nVertices property has invalid byte size");
    if (posBytes.empty() || (posBytes.size() % 12u) != 0u)
        return Fail(out, "Alembic P property has invalid byte size");

    const uint64_t curveCount = countsBytes.size() / 4u;
    if (curveCount == 0u || curveCount > options.MaxStrands)
        return Fail(out, "Alembic curve count is zero or exceeds safety limit");

    std::vector<uint32_t> counts;
    counts.reserve(static_cast<size_t>(curveCount));
    uint64_t totalVerts = 0u;
    for (uint64_t i = 0u; i < curveCount; ++i)
    {
        const int32_t c = ReadLeI32(countsBytes, i * 4u);
        if (c < 2)
            return Fail(out, "Alembic curve contains fewer than 2 vertices");
        const uint64_t uc = static_cast<uint64_t>(c);
        if (uc > options.MaxVertices - totalVerts)
            return Fail(out, "Alembic total vertex count exceeds safety limit");
        totalVerts += uc;
        counts.push_back(static_cast<uint32_t>(uc));
    }

    const uint64_t posCount = posBytes.size() / 12u;
    if (posCount != totalVerts)
        return Fail(out, "Alembic P vertex count does not match sum of nVertices");

    const uint64_t widthCount = widthBytes.size() / 4u;
    const bool perVertexWidths = raw.HasWidths && widthCount == totalVerts && (widthBytes.size() % 4u) == 0u;
    const bool perCurveWidths = raw.HasWidths && !perVertexWidths && widthCount == curveCount &&
                                (widthBytes.size() % 4u) == 0u;
    const bool constantWidth = raw.HasWidths && !perVertexWidths && !perCurveWidths && widthCount == 1u &&
                               (widthBytes.size() % 4u) == 0u;
    if (raw.HasWidths && !widthBytes.empty() && !perVertexWidths && !perCurveWidths && !constantWidth)
        return Fail(out, "Alembic widths property size does not match vertex or curve count");

    const float unitScale = (std::isfinite(options.UnitScale) && options.UnitScale > 0.0f) ? options.UnitScale : 1.0f;
    const float defaultRadius = (std::isfinite(options.DefaultRadius) && options.DefaultRadius > 0.0f)
        ? options.DefaultRadius
        : 0.0025f;

    out.Headers.clear();
    out.Vertices.clear();
    out.Materials.clear();
    out.Headers.reserve(counts.size());
    out.Vertices.reserve(static_cast<size_t>(totalVerts));

    Mathematics::AABB bounds = Mathematics::AABB::Empty();
    Mathematics::Vector3 rootMean{};
    std::vector<Mathematics::Vector3> roots;
    roots.reserve(counts.size());

    float totalLength = 0.0f;
    float totalRadius = 0.0f;
    uint64_t vertCursor = 0u;

    for (size_t s = 0u; s < counts.size(); ++s)
    {
        const uint32_t vc = counts[s];
        HairStrandHeaderGPU hdr{};
        hdr.FirstVertex = static_cast<uint32_t>(out.Vertices.size());
        hdr.VertexCount = vc;
        hdr.MaterialIndex = 0u;
        out.Headers.push_back(hdr);

        std::vector<Mathematics::Vector3> curvePts;
        curvePts.reserve(vc);
        std::vector<float> curveRadii;
        curveRadii.reserve(vc);

        for (uint32_t i = 0u; i < vc; ++i)
        {
            const uint64_t pOff = (vertCursor + i) * 12u;
            const float px = ReadLeF32(posBytes, pOff + 0u) * unitScale;
            const float py = ReadLeF32(posBytes, pOff + 4u) * unitScale;
            const float pz = ReadLeF32(posBytes, pOff + 8u) * unitScale;
            if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz))
                return Fail(out, "Alembic curve contains non-finite vertex position");

            float radius = defaultRadius;
            if (perVertexWidths)
                radius = ReadLeF32(widthBytes, (vertCursor + i) * 4u) * 0.5f * unitScale;
            else if (perCurveWidths)
                radius = ReadLeF32(widthBytes, static_cast<uint64_t>(s) * 4u) * 0.5f * unitScale;
            else if (constantWidth)
                radius = ReadLeF32(widthBytes, 0u) * 0.5f * unitScale;

            if (!std::isfinite(radius) || radius < 0.0f)
                return Fail(out, "Alembic curve contains invalid width/radius");
            radius = std::max(radius, 1.0e-5f);

            const Mathematics::Vector3 pt(px, py, pz);
            curvePts.push_back(pt);
            curveRadii.push_back(radius);
            bounds.Expand(pt);
            totalRadius += radius;
        }

        roots.push_back(curvePts[0]);
        rootMean = rootMean + curvePts[0];

        float curveLen = 0.0f;
        for (uint32_t i = 0u; i < vc; ++i)
        {
            const float restLen = (i == 0u) ? 0.0f : (curvePts[i] - curvePts[i - 1u]).Length();
            curveLen += restLen;
            const Mathematics::Vector3 delta = (i == 0u)
                ? (curvePts[1] - curvePts[0])
                : ((i + 1u == vc) ? (curvePts[vc - 1u] - curvePts[vc - 2u]) : (curvePts[i + 1u] - curvePts[i - 1u]));
            const Mathematics::Vector3 tangent = delta.NormalizeOr(Mathematics::Vector3(0.0f, -1.0f, 0.0f));
            const float u = static_cast<float>(i) / static_cast<float>(vc - 1u);

            HairStrandVertexGPU v{};
            v.PositionInvMass = Mathematics::Vector4(curvePts[i], (i == 0u) ? 0.0f : 1.0f);
            v.PrevPositionRestLen = Mathematics::Vector4(
                curvePts[i],
                (i + 1u < vc) ? (curvePts[i + 1u] - curvePts[i]).Length() : restLen);
            v.VelocityThickness = Mathematics::Vector4(0.0f, 0.0f, 0.0f, curveRadii[i]);
            v.TangentAndCoord = Mathematics::Vector4(tangent, u);
            out.Vertices.push_back(v);
        }
        totalLength += curveLen;
        vertCursor += vc;
    }

    rootMean = rootMean / static_cast<float>(roots.size());
    float maxRootSpread = 0.0f;
    for (const Mathematics::Vector3& r : roots)
        maxRootSpread = std::max(maxRootSpread, (r - rootMean).Length());

    HairMaterialParamsGPU defaultMat{};
    out.Materials.push_back(defaultMat);

    out.BoundsMin = bounds.min;
    out.BoundsMax = bounds.max;
    out.ComponentSummary = Components::HairStrandGroom{};
    out.ComponentSummary.Enabled = true;
    out.ComponentSummary.StrandCount = static_cast<uint32_t>(counts.size());
    out.ComponentSummary.VerticesPerStrand =
        static_cast<uint32_t>(std::max<uint64_t>(2u, totalVerts / counts.size()));
    out.ComponentSummary.StrandLength = totalLength / static_cast<float>(counts.size());
    out.ComponentSummary.StrandRadius = totalRadius / static_cast<float>(totalVerts);
    out.ComponentSummary.RootSpreadRadius = maxRootSpread;
    out.Success = true;
    out.Error.clear();
    return true;
}

bool SearchOgawaGroupForCurves(
    std::span<const uint8_t> buffer,
    uint64_t groupOffset,
    uint32_t depth,
    const HairAlembicImportOptions& options,
    std::vector<uint64_t>& activeStack,
    uint32_t& visitedGroups,
    bool& outFound,
    RawCurveArrays& outArrays,
    std::string& outError)
{
    if (depth > options.MaxGroupDepth)
    {
        outError = "Ogawa group hierarchy exceeds maximum recursion depth";
        return false;
    }
    if (std::find(activeStack.begin(), activeStack.end(), groupOffset) != activeStack.end())
    {
        outError = "Ogawa group hierarchy contains a cycle";
        return false;
    }
    if (++visitedGroups > options.MaxVisitedGroups)
    {
        outError = "Ogawa group count exceeds safety visit budget";
        return false;
    }

    OgawaGroupView group{};
    if (!ReadGroupNode(buffer, groupOffset, options, group, outError))
        return false;

    activeStack.push_back(groupOffset);

    // First pass: check for self-describing tagged sibling Data chunks ("nVertices", "P", "widths").
    RawCurveArrays tagged{};
    for (uint64_t i = 0u; i < group.ChildCount; ++i)
    {
        const uint64_t desc = ReadLeU64(buffer, group.ChildrenOffset + i * 8u);
        if ((desc & kOgawaDataFlag) == 0u)
            continue;
        std::span<const uint8_t> payload{};
        if (!ReadDataNode(buffer, desc & kOgawaOffsetMask, payload, outError))
        {
            activeStack.pop_back();
            return false;
        }
        std::string_view propName{};
        std::span<const uint8_t> body{};
        if (!TryParseTaggedPropertyChunk(payload, propName, body))
            continue;
        if (EqualsIgnoreCase(propName, "nVertices"))
        {
            tagged.HasCounts = true;
            tagged.CountsPayload = body;
        }
        else if (propName == "P")
        {
            tagged.HasPositions = true;
            tagged.PositionsPayload = body;
        }
        else if (EqualsIgnoreCase(propName, "widths"))
        {
            tagged.HasWidths = true;
            tagged.WidthsPayload = body;
        }
    }
    if (tagged.HasCounts && tagged.HasPositions)
    {
        outFound = true;
        outArrays = tagged;
        activeStack.pop_back();
        return true;
    }

    // Second pass: check Alembic-style trailing header blob describing sibling property children.
    if (group.ChildCount >= 3u)
    {
        const uint64_t lastDesc = ReadLeU64(buffer, group.ChildrenOffset + (group.ChildCount - 1u) * 8u);
        if ((lastDesc & kOgawaDataFlag) != 0u)
        {
            std::span<const uint8_t> headerBlob{};
            if (!ReadDataNode(buffer, lastDesc & kOgawaOffsetMask, headerBlob, outError))
            {
                activeStack.pop_back();
                return false;
            }
            std::vector<std::string_view> propNames;
            if (TryParseHeaderBlobMapping(headerBlob, group.ChildCount - 1u, propNames))
            {
                RawCurveArrays mapped{};
                for (size_t i = 0u; i < propNames.size(); ++i)
                {
                    const uint64_t desc = ReadLeU64(buffer, group.ChildrenOffset + uint64_t(i) * 8u);
                    std::span<const uint8_t> payload{};
                    if (!TryReadPropertyPayload(buffer, desc, options, payload, outError))
                    {
                        activeStack.pop_back();
                        return false;
                    }
                    if (propNames[i] == "nVertices")
                    {
                        mapped.HasCounts = true;
                        mapped.CountsPayload = payload;
                    }
                    else if (propNames[i] == "P")
                    {
                        mapped.HasPositions = true;
                        mapped.PositionsPayload = payload;
                    }
                    else if (propNames[i] == "widths")
                    {
                        mapped.HasWidths = true;
                        mapped.WidthsPayload = payload;
                    }
                }
                if (mapped.HasCounts && mapped.HasPositions)
                {
                    outFound = true;
                    outArrays = mapped;
                    activeStack.pop_back();
                    return true;
                }
            }
        }
    }

    // Third pass: recurse safely into child groups.
    for (uint64_t i = 0u; i < group.ChildCount; ++i)
    {
        const uint64_t desc = ReadLeU64(buffer, group.ChildrenOffset + i * 8u);
        if ((desc & kOgawaDataFlag) != 0u)
            continue;
        const uint64_t childOffset = desc & kOgawaOffsetMask;
        if (childOffset == 0u)
            continue;
        if (!SearchOgawaGroupForCurves(
                buffer, childOffset, depth + 1u, options, activeStack, visitedGroups, outFound, outArrays, outError))
        {
            activeStack.pop_back();
            return false;
        }
        if (outFound)
        {
            activeStack.pop_back();
            return true;
        }
    }

    activeStack.pop_back();
    return true;
}
} // namespace

HairAlembicImportResult ImportHairAlembicFromBytes(
    std::span<const uint8_t> bytes,
    const HairAlembicImportOptions& options)
{
    HairAlembicImportResult result{};
    if (bytes.size() < kOgawaHeaderSize)
    {
        Fail(result, "Alembic payload smaller than 16-byte Ogawa header");
        return result;
    }
    if (bytes.size() > options.MaxFileBytes)
    {
        Fail(result, "Alembic payload exceeds configured maximum size");
        return result;
    }
    for (size_t i = 0u; i < kOgawaMagic.size(); ++i)
    {
        if (bytes[i] != kOgawaMagic[i])
        {
            Fail(result, "Invalid Ogawa magic signature (expected \"Ogawa\")");
            return result;
        }
    }
    const uint8_t frozenFlag = bytes[5];
    if (frozenFlag != 0xFFu && frozenFlag != 0x00u)
    {
        Fail(result, "Invalid Ogawa frozen flag byte");
        return result;
    }
    if (bytes[6] != kOgawaVersionMajor || bytes[7] != kOgawaVersionMinor)
    {
        Fail(result, "Unsupported Ogawa archive version");
        return result;
    }

    const uint64_t rootOffset = ReadLeU64(bytes, 8u);
    if (rootOffset < kOgawaHeaderSize || !HasBytes(bytes, rootOffset, 8u))
    {
        Fail(result, "Ogawa root group offset is out of bounds");
        return result;
    }

    std::vector<uint64_t> activeStack;
    activeStack.reserve(options.MaxGroupDepth + 1u);
    uint32_t visitedGroups = 0u;
    bool found = false;
    RawCurveArrays rawArrays{};
    std::string walkError;

    if (!SearchOgawaGroupForCurves(
            bytes, rootOffset, 0u, options, activeStack, visitedGroups, found, rawArrays, walkError))
    {
        Fail(result, walkError.empty() ? "Malformed Ogawa archive structure" : walkError);
        return result;
    }
    if (!found)
    {
        Fail(result, "No curve group containing nVertices and P was found in Ogawa archive");
        return result;
    }

    ValidateAndBuildGroom(rawArrays, options, result);
    return result;
}

HairAlembicImportResult ImportHairAlembicFromFile(
    const std::filesystem::path& path,
    const HairAlembicImportOptions& options)
{
    HairAlembicImportResult result{};
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec)
    {
        Fail(result, "Alembic file does not exist");
        return result;
    }
    if (!std::filesystem::is_regular_file(path, ec) || ec)
    {
        Fail(result, "Alembic path is not a regular file");
        return result;
    }
    const uintmax_t fileSize = std::filesystem::file_size(path, ec);
    if (ec)
    {
        Fail(result, "Failed to query Alembic file size");
        return result;
    }
    if (fileSize < kOgawaHeaderSize || fileSize > options.MaxFileBytes)
    {
        Fail(result, "Alembic file size is invalid or exceeds safety limit");
        return result;
    }

    std::ifstream stream(path, std::ios::binary);
    if (!stream.is_open())
    {
        Fail(result, "Failed to open Alembic file for reading");
        return result;
    }

    std::vector<uint8_t> buffer(static_cast<size_t>(fileSize));
    if (!stream.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size())))
    {
        Fail(result, "Failed to read complete Alembic file contents");
        return result;
    }

    return ImportHairAlembicFromBytes(buffer, options);
}

} // namespace GameEngine::Engine::Renderer
