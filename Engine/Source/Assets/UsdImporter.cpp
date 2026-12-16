#include "Assets/UsdImporter.h"

#include "Assets/MeshGeometryUtils.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace GameEngine
{
namespace
{

std::string Trim(std::string_view sv)
{
    return std::string(TrimWhitespaceView(sv));
}

bool ExtractBracketSection(const std::string& text, size_t searchFrom, size_t limit, std::string& outSection)
{
    const size_t open = text.find('[', searchFrom);
    if (open == std::string::npos || open >= limit)
        return false;
    const size_t close = text.find(']', open + 1);
    if (close == std::string::npos || close > limit)
        return false;
    outSection = text.substr(open + 1, close - open - 1);
    return true;
}

std::vector<float32> ParseFloatList(const std::string& raw)
{
    std::vector<float32> vals;
    for (std::string_view tok : SplitAtAnyOf(std::string_view(raw), " \t\r\n,()"))
    {
        if (tok.empty()) continue;
        if (const auto v = ParseLeadingFloat(tok))
            vals.push_back(*v);
    }
    return vals;
}

std::vector<int32> ParseIntList(const std::string& raw)
{
    std::vector<int32> vals;
    for (std::string_view tok : SplitAtAnyOf(std::string_view(raw), " \t\r\n,()"))
    {
        if (tok.empty()) continue;
        if (const auto v = ParseInt(tok))
            vals.push_back(static_cast<int32>(*v));
    }
    return vals;
}

bool FindAttributeValues(const std::string& block,
                         std::string_view attrPattern,
                         std::string& outBracketContent)
{
    const size_t pos = block.find(attrPattern);
    if (pos == std::string::npos) return false;
    const size_t eq = block.find('=', pos);
    if (eq == std::string::npos) return false;
    return ExtractBracketSection(block, eq, block.size(), outBracketContent);
}

Mathematics::Vector3 ConvertZUpToYUp(const Mathematics::Vector3& v)
{
    // Swap Z->Y and flip Y->-Z so right-handed Z-up aligns cleanly to Y-up.
    return {v.x, v.z, -v.y};
}

} // namespace

bool LoadUsdFromMemory(std::span<const uint8> bytes,
                       std::string_view virtualPath,
                       std::vector<Mesh>& outMeshes,
                       std::string* outError,
                       const UsdImportOptions& options)
{
    outMeshes.clear();
    if (bytes.size() < 8u)
    {
        if (outError) *outError = "USD buffer too small";
        return false;
    }

    // Binary USDC ("PXR-USDC") or zipped USDZ ("PK\x03\x04")
    if (std::memcmp(bytes.data(), "PXR-USDC", 8) == 0 ||
        (bytes[0] == 'P' && bytes[1] == 'K' && bytes[2] == 0x03u && bytes[3] == 0x04u))
    {
#ifdef GE_WITH_USD
        // Hook for full Pixar OpenUSD SDK build when GE_WITH_USD=1
        (void)virtualPath;
        (void)options;
        if (outError) *outError = "Pixar OpenUSD SDK hook reached; populate stage extraction here";
        return false;
#else
        if (outError)
        {
            *outError = "Binary USD (.usdc/.usdz) requires building with -DGE_WITH_USD=ON (Pixar OpenUSD SDK). "
                        "ASCII .usda stages are natively supported out of the box.";
        }
        return false;
#endif
    }

    const std::string src(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (src.find("#usda") == std::string::npos && src.find("def Mesh") == std::string::npos)
    {
        (void)virtualPath;
        if (outError) *outError = "Unrecognized ASCII .usda header";
        return false;
    }

    bool stageZUp = false;
    {
        const size_t upPos = src.find("upAxis");
        if (upPos != std::string::npos)
        {
            const size_t lineEnd = src.find('\n', upPos);
            const std::string line = src.substr(upPos, lineEnd - upPos);
            if (line.find("\"Z\"") != std::string::npos || line.find("'Z'") != std::string::npos)
            {
                stageZUp = options.ApplyUpAxisConversion;
            }
        }
    }

    // Hierarchical scan for `def Xform "name" { ... }` and `def Mesh "name" { ... }`
    struct ScopeTransform
    {
        Mathematics::Vector3 Translate{0.0f, 0.0f, 0.0f};
        Mathematics::Vector3 Scale{1.0f, 1.0f, 1.0f};
        int BraceDepth = 0;
    };

    std::vector<ScopeTransform> scopeStack;
    int braceDepth = 0;
    size_t cursor = 0;

    while (cursor < src.size())
    {
        const size_t nextXform = src.find("def Xform", cursor);
        const size_t nextMesh = src.find("def Mesh", cursor);
        size_t nextPrim = std::min(nextXform, nextMesh);
        if (nextPrim == std::string::npos)
            break;

        // Track brace depth strictly before `nextPrim`
        for (size_t i = cursor; i < nextPrim; ++i)
        {
            if (src[i] == '{') ++braceDepth;
            else if (src[i] == '}')
            {
                --braceDepth;
                while (!scopeStack.empty() && braceDepth < scopeStack.back().BraceDepth)
                {
                    scopeStack.pop_back();
                }
            }
        }

        const size_t openBrace = src.find('{', nextPrim);
        if (openBrace == std::string::npos) break;

        // Extract prim name between quotes if present
        std::string primName = "UsdMesh";
        const size_t q1 = src.find('"', nextPrim);
        const size_t q2 = (q1 != std::string::npos && q1 < openBrace) ? src.find('"', q1 + 1) : std::string::npos;
        if (q2 != std::string::npos)
        {
            primName = src.substr(q1 + 1, q2 - q1 - 1);
        }

        // Find matching closing brace for this prim body
        int localDepth = 1;
        size_t closeBrace = openBrace + 1;
        while (closeBrace < src.size() && localDepth > 0)
        {
            if (src[closeBrace] == '{') ++localDepth;
            else if (src[closeBrace] == '}') --localDepth;
            ++closeBrace;
        }
        const size_t bodyEnd = (closeBrace > openBrace + 1) ? (closeBrace - 1) : closeBrace;

        if (nextPrim == nextXform)
        {
            const std::string headerSlice = src.substr(openBrace + 1, std::min(size_t{256}, bodyEnd - (openBrace + 1)));
            ScopeTransform st;
            st.BraceDepth = braceDepth + 1;

            auto parseVec3Op = [&](std::string_view key, Mathematics::Vector3& target)
            {
                const size_t kp = headerSlice.find(key);
                if (kp == std::string::npos) return;
                const size_t lp = headerSlice.find('(', kp);
                const size_t rp = (lp != std::string::npos) ? headerSlice.find(')', lp) : std::string::npos;
                if (rp != std::string::npos)
                {
                    const std::vector<float32> v = ParseFloatList(headerSlice.substr(lp + 1, rp - lp - 1));
                    if (v.size() >= 3)
                    {
                        target = {v[0], v[1], v[2]};
                    }
                }
            };
            parseVec3Op("xformOp:translate", st.Translate);
            parseVec3Op("xformOp:scale", st.Scale);

            scopeStack.push_back(st);
            braceDepth += 1;
            cursor = openBrace + 1;
        }
        else
        {
            const std::string body = src.substr(openBrace + 1, bodyEnd - (openBrace + 1));

            std::string ptsRaw, countsRaw, indicesRaw, normalsRaw, uvRaw;
            if (FindAttributeValues(body, "points", ptsRaw) &&
                FindAttributeValues(body, "faceVertexCounts", countsRaw) &&
                FindAttributeValues(body, "faceVertexIndices", indicesRaw))
            {
                const std::vector<float32> pts = ParseFloatList(ptsRaw);
                const std::vector<int32> counts = ParseIntList(countsRaw);
                const std::vector<int32> faceIndices = ParseIntList(indicesRaw);
                const bool hasNormals = FindAttributeValues(body, "normals", normalsRaw);
                const std::vector<float32> norms = hasNormals ? ParseFloatList(normalsRaw) : std::vector<float32>{};
                const bool hasUvs = FindAttributeValues(body, "primvars:st", uvRaw) ||
                                    FindAttributeValues(body, "texCoord2f[]", uvRaw);
                const std::vector<float32> uvs = hasUvs ? ParseFloatList(uvRaw) : std::vector<float32>{};

                const size_t vertCount = pts.size() / 3u;
                if (vertCount > 0 && !counts.empty() && !faceIndices.empty())
                {
                    Mathematics::Vector3 accumTranslate{0.0f, 0.0f, 0.0f};
                    Mathematics::Vector3 accumScale{1.0f, 1.0f, 1.0f};
                    for (const ScopeTransform& st : scopeStack)
                    {
                        accumTranslate = accumTranslate + st.Translate;
                        accumScale = {accumScale.x * st.Scale.x, accumScale.y * st.Scale.y, accumScale.z * st.Scale.z};
                    }

                    Mesh mesh{};
                    mesh.Name = String(primName);
                    mesh.Vertices.resize(vertCount);
                    for (size_t v = 0; v < vertCount; ++v)
                    {
                        Vertex& dst = mesh.Vertices[v];
                        Mathematics::Vector3 p{
                            pts[v * 3u + 0u] * accumScale.x + accumTranslate.x,
                            pts[v * 3u + 1u] * accumScale.y + accumTranslate.y,
                            pts[v * 3u + 2u] * accumScale.z + accumTranslate.z};
                        if (stageZUp) p = ConvertZUpToYUp(p);
                        dst.Position[0] = p.x;
                        dst.Position[1] = p.y;
                        dst.Position[2] = p.z;

                        if (norms.size() >= vertCount * 3u)
                        {
                            Mathematics::Vector3 n{norms[v * 3u + 0u], norms[v * 3u + 1u], norms[v * 3u + 2u]};
                            if (stageZUp) n = ConvertZUpToYUp(n);
                            n = n.NormalizeOr({0.0f, 1.0f, 0.0f});
                            dst.Normal[0] = n.x;
                            dst.Normal[1] = n.y;
                            dst.Normal[2] = n.z;
                        }
                        if (uvs.size() >= vertCount * 2u)
                        {
                            dst.TexCoords[0] = uvs[v * 2u + 0u];
                            dst.TexCoords[1] = uvs[v * 2u + 1u];
                        }
                    }

                    // Triangulate n-gon faces by fan
                    size_t fCursor = 0;
                    for (int32 cnt : counts)
                    {
                        if (cnt < 3 || fCursor + static_cast<size_t>(cnt) > faceIndices.size())
                        {
                            fCursor += static_cast<size_t>(std::max(0, cnt));
                            continue;
                        }
                        const uint32 v0 = static_cast<uint32>(faceIndices[fCursor]);
                        for (int32 k = 1; k + 1 < cnt; ++k)
                        {
                            const uint32 v1 = static_cast<uint32>(faceIndices[fCursor + static_cast<size_t>(k)]);
                            const uint32 v2 = static_cast<uint32>(faceIndices[fCursor + static_cast<size_t>(k + 1)]);
                            if (v0 < vertCount && v1 < vertCount && v2 < vertCount)
                            {
                                mesh.Indices.push_back(v0);
                                mesh.Indices.push_back(v1);
                                mesh.Indices.push_back(v2);
                            }
                        }
                        fCursor += static_cast<size_t>(cnt);
                    }

                    if (!mesh.Indices.empty())
                    {
                        if (norms.size() < vertCount * 3u)
                        {
                            MeshGeometryUtils::RecomputeNormals(mesh);
                        }
                        MeshGeometryUtils::ComputeTangents(mesh);
                        outMeshes.push_back(std::move(mesh));
                    }
                }
            }

            cursor = closeBrace;
        }
    }

    (void)Trim;
    if (outMeshes.empty())
    {
        if (outError) *outError = "No valid def Mesh primitives found in USD stage";
        return false;
    }
    return true;
}

} // namespace GameEngine
