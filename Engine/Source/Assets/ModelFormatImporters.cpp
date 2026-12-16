#include "Assets/ModelFormatImporters.h"

#include "Assets/MeshGeometryUtils.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <pugixml.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>

namespace GameEngine
{
namespace
{
using Mathematics::AABB;
using Mathematics::Vector2;
using Mathematics::Vector3;

void FinalizeImportedMesh(Mesh& mesh, bool recomputeNormalsIfZero)
{
    if (mesh.Vertices.empty() || mesh.Indices.empty())
        return;

    bool hasZeroNormal = false;
    for (const Vertex& v : mesh.Vertices)
    {
        const float32 lsq = v.Normal[0] * v.Normal[0] + v.Normal[1] * v.Normal[1] + v.Normal[2] * v.Normal[2];
        if (lsq < 1.0e-6f)
        {
            hasZeroNormal = true;
            break;
        }
    }
    if (recomputeNormalsIfZero && hasZeroNormal)
        MeshGeometryUtils::RecomputeNormals(mesh);

    MeshGeometryUtils::ComputeTangents(mesh);

    AABB bounds = AABB::Empty();
    for (const Vertex& v : mesh.Vertices)
        bounds.Expand({v.Position[0], v.Position[1], v.Position[2]});
    mesh.MinBounds[0] = bounds.min.x;
    mesh.MinBounds[1] = bounds.min.y;
    mesh.MinBounds[2] = bounds.min.z;
    mesh.MaxBounds[0] = bounds.max.x;
    mesh.MaxBounds[1] = bounds.max.y;
    mesh.MaxBounds[2] = bounds.max.z;
}

float32 ReadLeFloat32(const uint8* p)
{
    float32 v = 0.0f;
    std::memcpy(&v, p, sizeof(float32));
    return v;
}

uint32 ReadLeUint32(const uint8* p)
{
    return static_cast<uint32>(p[0]) | (static_cast<uint32>(p[1]) << 8u) |
           (static_cast<uint32>(p[2]) << 16u) | (static_cast<uint32>(p[3]) << 24u);
}

uint16 ReadLeUint16(const uint8* p)
{
    return static_cast<uint16>(p[0]) | static_cast<uint16>(static_cast<uint16>(p[1]) << 8u);
}

int32 ReadLeInt32(const uint8* p)
{
    int32 v = 0;
    const uint32 u = ReadLeUint32(p);
    std::memcpy(&v, &u, sizeof(int32));
    return v;
}

bool LooksLikeAsciiStl(std::span<const uint8> bytes)
{
    if (bytes.size() < 6)
        return false;
    std::string prefix(reinterpret_cast<const char*>(bytes.data()), std::min<size_t>(bytes.size(), 256));
    if (prefix.rfind("solid", 0) != 0)
        return false;
    // Binary STL can occasionally begin with "solid" in the 80-byte header; check exact binary size too.
    if (bytes.size() >= 84)
    {
        const uint32 triCount = ReadLeUint32(bytes.data() + 80);
        if (84ull + static_cast<uint64>(triCount) * 50ull == bytes.size())
            return false;
    }
    return prefix.find("facet") != std::string::npos || bytes.size() < 84;
}
} // namespace

bool ParseStlMesh(std::span<const uint8> bytes, Mesh& outMesh)
{
    outMesh = Mesh{};
    outMesh.Name = "STL";
    outMesh.MaterialIndex = 0;
    if (bytes.empty())
        return false;

    if (LooksLikeAsciiStl(bytes))
    {
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        std::vector<std::string_view> tokens;
        for (std::string_view field : SplitAtAnyOf(text, " \t\r\n"))
        {
            if (!field.empty())
                tokens.push_back(field);
        }

        Vector3 currentNormal{0.0f, 1.0f, 0.0f};
        std::vector<Vector3> triVerts;

        for (size_t idx = 0; idx < tokens.size(); ++idx)
        {
            const std::string_view tok = tokens[idx];
            if (tok == "facet")
            {
                if (idx + 4 < tokens.size() && tokens[idx + 1] == "normal")
                {
                    currentNormal.x = ParseLeadingFloat(tokens[idx + 2]).value_or(0.0f);
                    currentNormal.y = ParseLeadingFloat(tokens[idx + 3]).value_or(1.0f);
                    currentNormal.z = ParseLeadingFloat(tokens[idx + 4]).value_or(0.0f);
                    currentNormal = currentNormal.NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
                    idx += 4;
                }
                triVerts.clear();
            }
            else if (tok == "vertex" && idx + 3 < tokens.size())
            {
                const auto vx = ParseLeadingFloat(tokens[idx + 1]);
                const auto vy = ParseLeadingFloat(tokens[idx + 2]);
                const auto vz = ParseLeadingFloat(tokens[idx + 3]);
                if (vx && vy && vz)
                    triVerts.push_back(Vector3{*vx, *vy, *vz});
                idx += 3;
            }
            else if (tok == "endfacet" && triVerts.size() >= 3)
            {
                const uint32 base = static_cast<uint32>(outMesh.Vertices.size());
                for (size_t i = 0; i < 3; ++i)
                {
                    Vertex vert{};
                    vert.Position[0] = triVerts[i].x;
                    vert.Position[1] = triVerts[i].y;
                    vert.Position[2] = triVerts[i].z;
                    vert.Normal[0] = currentNormal.x;
                    vert.Normal[1] = currentNormal.y;
                    vert.Normal[2] = currentNormal.z;
                    outMesh.Vertices.push_back(vert);
                }
                outMesh.Indices.push_back(base);
                outMesh.Indices.push_back(base + 1u);
                outMesh.Indices.push_back(base + 2u);
                triVerts.clear();
            }
        }
    }
    else
    {
        if (bytes.size() < 84)
            return false;
        const uint32 triCount = ReadLeUint32(bytes.data() + 80);
        const size_t required = 84ull + static_cast<size_t>(triCount) * 50ull;
        if (triCount == 0 || bytes.size() < required)
            return false;

        outMesh.Vertices.reserve(static_cast<size_t>(triCount) * 3u);
        outMesh.Indices.reserve(static_cast<size_t>(triCount) * 3u);
        for (uint32 t = 0; t < triCount; ++t)
        {
            const uint8* rec = bytes.data() + 84 + static_cast<size_t>(t) * 50u;
            const Vector3 n = Vector3{ReadLeFloat32(rec), ReadLeFloat32(rec + 4), ReadLeFloat32(rec + 8)}
                                  .NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
            const uint32 base = static_cast<uint32>(outMesh.Vertices.size());
            for (int k = 0; k < 3; ++k)
            {
                const uint8* vp = rec + 12 + k * 12;
                Vertex vert{};
                vert.Position[0] = ReadLeFloat32(vp);
                vert.Position[1] = ReadLeFloat32(vp + 4);
                vert.Position[2] = ReadLeFloat32(vp + 8);
                vert.Normal[0] = n.x;
                vert.Normal[1] = n.y;
                vert.Normal[2] = n.z;
                outMesh.Vertices.push_back(vert);
            }
            outMesh.Indices.push_back(base);
            outMesh.Indices.push_back(base + 1u);
            outMesh.Indices.push_back(base + 2u);
        }
    }

    if (outMesh.Vertices.empty() || outMesh.Indices.empty())
        return false;

    outMesh = MeshGeometryUtils::WeldVertices(outMesh, 1.0e-5f, false);
    FinalizeImportedMesh(outMesh, true);
    return !outMesh.Vertices.empty() && !outMesh.Indices.empty();
}

bool ParsePlyMesh(std::span<const uint8> bytes, Mesh& outMesh)
{
    outMesh = Mesh{};
    outMesh.Name = "PLY";
    outMesh.MaterialIndex = 0;
    if (bytes.size() < 16)
        return false;

    std::string_view sv(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const size_t headerEndPos = sv.find("end_header");
    if (headerEndPos == std::string_view::npos)
        return false;

    size_t bodyOffset = headerEndPos + std::strlen("end_header");
    if (bodyOffset < bytes.size() && bytes[bodyOffset] == '\r')
        ++bodyOffset;
    if (bodyOffset < bytes.size() && bytes[bodyOffset] == '\n')
        ++bodyOffset;

    const std::vector<std::string_view> headerLines = Split(sv.substr(0, headerEndPos), '\n');
    if (headerLines.empty() || headerLines[0].find("ply") == std::string_view::npos)
        return false;

    enum class PlyFormat { Unknown, Ascii, BinaryLE };
    PlyFormat format = PlyFormat::Unknown;

    enum class ElementKind { None, Vertex, Face, Other };
    ElementKind currentElem = ElementKind::None;

    struct PropSpec
    {
        std::string name;
        std::string type;
    };
    size_t vertexCount = 0;
    size_t faceCount = 0;
    std::vector<PropSpec> vertexProps;
    std::string faceListCountType = "uchar";
    std::string faceListIndexType = "int";

    std::vector<std::string_view> lineTokens;
    for (size_t li = 1; li < headerLines.size(); ++li)
    {
        lineTokens.clear();
        for (std::string_view f : SplitAtAnyOf(headerLines[li], " \t\r"))
        {
            if (!f.empty())
                lineTokens.push_back(f);
        }
        if (lineTokens.empty())
            continue;
        const std::string_view kw = lineTokens[0];
        if (kw == "format" && lineTokens.size() >= 2)
        {
            const std::string_view fmt = lineTokens[1];
            if (fmt == "ascii")
                format = PlyFormat::Ascii;
            else if (fmt == "binary_little_endian")
                format = PlyFormat::BinaryLE;
        }
        else if (kw == "element" && lineTokens.size() >= 3)
        {
            const std::string_view name = lineTokens[1];
            const size_t count = static_cast<size_t>(ParseUnsigned(lineTokens[2]).value_or(0u));
            if (name == "vertex")
            {
                currentElem = ElementKind::Vertex;
                vertexCount = count;
            }
            else if (name == "face")
            {
                currentElem = ElementKind::Face;
                faceCount = count;
            }
            else
            {
                currentElem = ElementKind::Other;
            }
        }
        else if (kw == "property")
        {
            if (currentElem == ElementKind::Vertex && lineTokens.size() >= 3)
            {
                if (lineTokens[1] != "list")
                    vertexProps.push_back({std::string(lineTokens[2]), std::string(lineTokens[1])});
            }
            else if (currentElem == ElementKind::Face && lineTokens.size() >= 5)
            {
                if (lineTokens[1] == "list")
                {
                    faceListCountType = std::string(lineTokens[2]);
                    faceListIndexType = std::string(lineTokens[3]);
                }
            }
        }
    }

    if (format == PlyFormat::Unknown || vertexCount == 0 || faceCount == 0)
        return false;

    auto propSize = [](const std::string& t) -> size_t
    {
        if (t == "char" || t == "uchar" || t == "int8" || t == "uint8") return 1;
        if (t == "short" || t == "ushort" || t == "int16" || t == "uint16") return 2;
        if (t == "int" || t == "uint" || t == "int32" || t == "uint32" || t == "float" || t == "float32") return 4;
        if (t == "double" || t == "float64") return 8;
        return 0;
    };

    outMesh.Vertices.resize(vertexCount);

    if (format == PlyFormat::Ascii)
    {
        const std::string_view bodyView = sv.substr(bodyOffset);
        std::vector<std::string_view> bodyTokens;
        for (std::string_view field : SplitAtAnyOf(bodyView, " \t\r\n"))
        {
            if (!field.empty())
                bodyTokens.push_back(field);
        }
        size_t tokIdx = 0;
        for (size_t i = 0; i < vertexCount; ++i)
        {
            Vertex& v = outMesh.Vertices[i];
            for (const PropSpec& prop : vertexProps)
            {
                if (tokIdx >= bodyTokens.size())
                    return false;
                size_t consumed = 0;
                const auto parsed = ParseDouble(bodyTokens[tokIdx++], &consumed);
                if (!parsed)
                    return false;
                const float32 f = static_cast<float32>(*parsed);
                if (prop.name == "x") v.Position[0] = f;
                else if (prop.name == "y") v.Position[1] = f;
                else if (prop.name == "z") v.Position[2] = f;
                else if (prop.name == "nx") v.Normal[0] = f;
                else if (prop.name == "ny") v.Normal[1] = f;
                else if (prop.name == "nz") v.Normal[2] = f;
                else if (prop.name == "u" || prop.name == "s") v.TexCoords[0] = f;
                else if (prop.name == "v" || prop.name == "t") v.TexCoords[1] = f;
            }
        }
        for (size_t f = 0; f < faceCount; ++f)
        {
            if (tokIdx >= bodyTokens.size())
                return false;
            const auto parsedCount = ParseUnsigned(bodyTokens[tokIdx++]);
            if (!parsedCount || *parsedCount < 3)
                return false;
            const uint32 count = static_cast<uint32>(*parsedCount);
            std::vector<uint32> poly(count);
            for (uint32 k = 0; k < count; ++k)
            {
                if (tokIdx >= bodyTokens.size())
                    return false;
                const auto parsedIdx = ParseUnsigned(bodyTokens[tokIdx++]);
                if (!parsedIdx || *parsedIdx >= vertexCount)
                    return false;
                poly[k] = static_cast<uint32>(*parsedIdx);
            }
            for (uint32 k = 1; k + 1 < count; ++k)
            {
                outMesh.Indices.push_back(poly[0]);
                outMesh.Indices.push_back(poly[k]);
                outMesh.Indices.push_back(poly[k + 1]);
            }
        }
    }
    else
    {
        const uint8* ptr = bytes.data() + bodyOffset;
        const uint8* end = bytes.data() + bytes.size();
        auto readScalar = [&](const std::string& t, float64& out) -> bool
        {
            const size_t sz = propSize(t);
            if (sz == 0 || static_cast<size_t>(end - ptr) < sz)
                return false;
            if (t == "float" || t == "float32")
                out = static_cast<float64>(ReadLeFloat32(ptr));
            else if (t == "double" || t == "float64")
            {
                double d = 0.0;
                std::memcpy(&d, ptr, sizeof(double));
                out = d;
            }
            else if (t == "uchar" || t == "uint8")
                out = static_cast<float64>(ptr[0]);
            else if (t == "char" || t == "int8")
                out = static_cast<float64>(static_cast<int8_t>(ptr[0]));
            else if (t == "ushort" || t == "uint16")
                out = static_cast<float64>(ReadLeUint16(ptr));
            else if (t == "int" || t == "int32")
                out = static_cast<float64>(ReadLeInt32(ptr));
            else if (t == "uint" || t == "uint32")
                out = static_cast<float64>(ReadLeUint32(ptr));
            else
                return false;
            ptr += sz;
            return true;
        };

        for (size_t i = 0; i < vertexCount; ++i)
        {
            Vertex& v = outMesh.Vertices[i];
            for (const PropSpec& prop : vertexProps)
            {
                float64 val = 0.0;
                if (!readScalar(prop.type, val))
                    return false;
                const float32 f = static_cast<float32>(val);
                if (prop.name == "x") v.Position[0] = f;
                else if (prop.name == "y") v.Position[1] = f;
                else if (prop.name == "z") v.Position[2] = f;
                else if (prop.name == "nx") v.Normal[0] = f;
                else if (prop.name == "ny") v.Normal[1] = f;
                else if (prop.name == "nz") v.Normal[2] = f;
                else if (prop.name == "u" || prop.name == "s") v.TexCoords[0] = f;
                else if (prop.name == "v" || prop.name == "t") v.TexCoords[1] = f;
            }
        }

        for (size_t f = 0; f < faceCount; ++f)
        {
            float64 cVal = 0.0;
            if (!readScalar(faceListCountType, cVal))
                return false;
            const uint32 count = static_cast<uint32>(cVal);
            if (count < 3)
                return false;
            std::vector<uint32> poly(count);
            for (uint32 k = 0; k < count; ++k)
            {
                float64 idxVal = 0.0;
                if (!readScalar(faceListIndexType, idxVal))
                    return false;
                const uint32 idx = static_cast<uint32>(idxVal);
                if (idx >= vertexCount)
                    return false;
                poly[k] = idx;
            }
            for (uint32 k = 1; k + 1 < count; ++k)
            {
                outMesh.Indices.push_back(poly[0]);
                outMesh.Indices.push_back(poly[k]);
                outMesh.Indices.push_back(poly[k + 1]);
            }
        }
    }

    FinalizeImportedMesh(outMesh, true);
    return !outMesh.Vertices.empty() && !outMesh.Indices.empty();
}

bool ParseColladaMeshes(std::span<const uint8> bytes, std::vector<Mesh>& outMeshes)
{
    outMeshes.clear();
    if (bytes.empty())
        return false;

    pugi::xml_document doc;
    if (!doc.load_buffer(bytes.data(), bytes.size()))
        return false;

    const pugi::xml_node root = doc.child("COLLADA");
    if (!root)
        return false;

    auto parseFloats = [](const char* text) -> std::vector<float32>
    {
        std::vector<float32> out;
        if (!text)
            return out;
        for (std::string_view tok : SplitAtAnyOf(std::string_view(text), " \t\r\n"))
        {
            if (tok.empty()) continue;
            if (const auto v = ParseLeadingFloat(tok))
                out.push_back(*v);
        }
        return out;
    };

    auto parseInts = [](const char* text) -> std::vector<uint32>
    {
        std::vector<uint32> out;
        if (!text)
            return out;
        for (std::string_view tok : SplitAtAnyOf(std::string_view(text), " \t\r\n"))
        {
            if (tok.empty()) continue;
            if (const auto v = ParseUnsigned(tok))
                out.push_back(static_cast<uint32>(*v));
        }
        return out;
    };

    const pugi::xml_node libGeo = root.child("library_geometries");
    if (!libGeo)
        return false;

    for (pugi::xml_node geo : libGeo.children("geometry"))
    {
        const pugi::xml_node meshNode = geo.child("mesh");
        if (!meshNode)
            continue;

        FlatMap<std::string, std::vector<float32>> floatSources;
        for (pugi::xml_node src : meshNode.children("source"))
        {
            const char* id = src.attribute("id").as_string();
            const pugi::xml_node arr = src.child("float_array");
            if (id && *id && arr)
                floatSources.InsertOrAssign(id, parseFloats(arr.text().as_string()));
        }

        FlatMap<std::string, std::string> vertexToPosition;
        for (pugi::xml_node verts : meshNode.children("vertices"))
        {
            const char* vid = verts.attribute("id").as_string();
            for (pugi::xml_node inp : verts.children("input"))
            {
                if (std::strcmp(inp.attribute("semantic").as_string(), "POSITION") == 0)
                {
                    std::string srcRef = inp.attribute("source").as_string();
                    if (!srcRef.empty() && srcRef.front() == '#')
                        srcRef.erase(srcRef.begin());
                    vertexToPosition.InsertOrAssign(vid, std::move(srcRef));
                }
            }
        }

        auto processPrim = [&](pugi::xml_node prim, bool isPolylist)
        {
            int posOffset = -1;
            int normOffset = -1;
            int uvOffset = -1;
            std::string posSrc, normSrc, uvSrc;
            int maxOffset = 0;

            for (pugi::xml_node inp : prim.children("input"))
            {
                const char* semantic = inp.attribute("semantic").as_string();
                const int offset = inp.attribute("offset").as_int(0);
                maxOffset = std::max(maxOffset, offset);
                std::string srcRef = inp.attribute("source").as_string();
                if (!srcRef.empty() && srcRef.front() == '#')
                    srcRef.erase(srcRef.begin());

                if (std::strcmp(semantic, "VERTEX") == 0)
                {
                    posOffset = offset;
                    if (const std::string* found = vertexToPosition.Find(srcRef))
                        posSrc = *found;
                }
                else if (std::strcmp(semantic, "POSITION") == 0)
                {
                    posOffset = offset;
                    posSrc = srcRef;
                }
                else if (std::strcmp(semantic, "NORMAL") == 0)
                {
                    normOffset = offset;
                    normSrc = srcRef;
                }
                else if (std::strcmp(semantic, "TEXCOORD") == 0 && uvOffset < 0)
                {
                    uvOffset = offset;
                    uvSrc = srcRef;
                }
            }

            const std::vector<float32>* posArrPtr = posSrc.empty() ? nullptr : floatSources.Find(posSrc);
            if (posOffset < 0 || !posArrPtr)
                return;

            const std::vector<float32>& posArr = *posArrPtr;
            const std::vector<float32>* normArr = !normSrc.empty() ? floatSources.Find(normSrc) : nullptr;
            const std::vector<float32>* uvArr = !uvSrc.empty() ? floatSources.Find(uvSrc) : nullptr;
            const std::vector<uint32> pIndices = parseInts(prim.child("p").text().as_string());
            const uint32 stride = static_cast<uint32>(maxOffset + 1);
            if (pIndices.size() < stride * 3u)
                return;

            Mesh outMesh{};
            const char* geoName = geo.attribute("name").as_string();
            outMesh.Name = (geoName && *geoName) ? geoName : "COLLADA";
            outMesh.MaterialIndex = 0;

            auto emitVertex = [&](uint32 tupleIdx) -> uint32
            {
                Vertex v{};
                const uint32 pIdx = pIndices[tupleIdx * stride + static_cast<uint32>(posOffset)];
                if (static_cast<size_t>(pIdx) * 3u + 2u < posArr.size())
                {
                    v.Position[0] = posArr[pIdx * 3u];
                    v.Position[1] = posArr[pIdx * 3u + 1u];
                    v.Position[2] = posArr[pIdx * 3u + 2u];
                }
                if (normArr && normOffset >= 0)
                {
                    const uint32 nIdx = pIndices[tupleIdx * stride + static_cast<uint32>(normOffset)];
                    if (static_cast<size_t>(nIdx) * 3u + 2u < normArr->size())
                    {
                        v.Normal[0] = (*normArr)[nIdx * 3u];
                        v.Normal[1] = (*normArr)[nIdx * 3u + 1u];
                        v.Normal[2] = (*normArr)[nIdx * 3u + 2u];
                    }
                }
                if (uvArr && uvOffset >= 0)
                {
                    const uint32 tIdx = pIndices[tupleIdx * stride + static_cast<uint32>(uvOffset)];
                    if (static_cast<size_t>(tIdx) * 2u + 1u < uvArr->size())
                    {
                        v.TexCoords[0] = (*uvArr)[tIdx * 2u];
                        v.TexCoords[1] = (*uvArr)[tIdx * 2u + 1u];
                    }
                }
                const uint32 idx = static_cast<uint32>(outMesh.Vertices.size());
                outMesh.Vertices.push_back(v);
                return idx;
            };

            const uint32 tupleCount = static_cast<uint32>(pIndices.size() / stride);
            if (!isPolylist)
            {
                for (uint32 t = 0; t + 2u < tupleCount; t += 3u)
                {
                    outMesh.Indices.push_back(emitVertex(t));
                    outMesh.Indices.push_back(emitVertex(t + 1u));
                    outMesh.Indices.push_back(emitVertex(t + 2u));
                }
            }
            else
            {
                const std::vector<uint32> vcounts = parseInts(prim.child("vcount").text().as_string());
                uint32 cursor = 0;
                for (uint32 vc : vcounts)
                {
                    if (vc < 3u || cursor + vc > tupleCount)
                    {
                        cursor += vc;
                        continue;
                    }
                    const uint32 v0 = emitVertex(cursor);
                    uint32 prev = emitVertex(cursor + 1u);
                    for (uint32 k = 2u; k < vc; ++k)
                    {
                        const uint32 cur = emitVertex(cursor + k);
                        outMesh.Indices.push_back(v0);
                        outMesh.Indices.push_back(prev);
                        outMesh.Indices.push_back(cur);
                        prev = cur;
                    }
                    cursor += vc;
                }
            }

            if (!outMesh.Vertices.empty() && !outMesh.Indices.empty())
            {
                outMesh = MeshGeometryUtils::WeldVertices(outMesh, 1.0e-5f, false);
                FinalizeImportedMesh(outMesh, true);
                outMeshes.push_back(std::move(outMesh));
            }
        };

        for (pugi::xml_node prim : meshNode.children("triangles"))
            processPrim(prim, false);
        for (pugi::xml_node prim : meshNode.children("polylist"))
            processPrim(prim, true);
    }

    return !outMeshes.empty();
}

} // namespace GameEngine
