#include "Assets/VectorMeshBuilder.h"

#include "Assets/MeshGeometryUtils.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Mathematics/Vector2.h"
#include "Rendering/Text/FTUtils.h"
#include "Types/ParseNumber.h"
#include "Types/StringUtils.h"

#if defined(GE_HAVE_FREETYPE)
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#endif

#include <pugixml.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <string>
#include <vector>

namespace GameEngine
{
namespace
{
using Mathematics::Vector2;

float32 RingSignedArea(std::span<const Vector2> ring)
{
    double a = 0.0;
    for (size_t i = 0; i < ring.size(); ++i)
    {
        const Vector2& p = ring[i];
        const Vector2& q = ring[(i + 1) % ring.size()];
        a += static_cast<double>(p.x) * q.y - static_cast<double>(q.x) * p.y;
    }
    return static_cast<float32>(0.5 * a);
}

bool PointInRing2D(const Vector2& p, std::span<const Vector2> ring)
{
    bool inside = false;
    for (size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++)
    {
        const Vector2& a = ring[i];
        const Vector2& b = ring[j];
        const bool intersect = ((a.y > p.y) != (b.y > p.y)) &&
                               (p.x < (b.x - a.x) * (p.y - a.y) / ((b.y - a.y) + 1.0e-12f) + a.x);
        if (intersect)
            inside = !inside;
    }
    return inside;
}

Mesh ExtrudeRingCollection(const std::vector<std::vector<Vector2>>& rawRings,
                           const ExtrudeVectorOptions& options,
                           const char* meshName)
{
    std::vector<Mesh> parts;
    std::vector<std::vector<Vector2>> cleanRings;
    cleanRings.reserve(rawRings.size());

    auto distSq2 = [](const Vector2& a, const Vector2& b) -> float32
    {
        const float32 dx = a.x - b.x;
        const float32 dy = a.y - b.y;
        return dx * dx + dy * dy;
    };

    for (const auto& ring : rawRings)
    {
        std::vector<Vector2> cleaned;
        for (const Vector2& p : ring)
        {
            if (cleaned.empty() || distSq2(p, cleaned.back()) > 1.0e-10f)
                cleaned.push_back(p);
        }
        if (cleaned.size() >= 3 && distSq2(cleaned.front(), cleaned.back()) <= 1.0e-10f)
            cleaned.pop_back();
        if (cleaned.size() >= 3 && std::abs(RingSignedArea(cleaned)) > 1.0e-8f)
            cleanRings.push_back(std::move(cleaned));
    }

    if (cleanRings.empty())
        return Mesh{};

    // Classify rings by odd/even nesting depth: even depth = outer solid, odd depth = interior hole.
    std::vector<int> depth(cleanRings.size(), 0);
    for (size_t i = 0; i < cleanRings.size(); ++i)
    {
        for (size_t j = 0; j < cleanRings.size(); ++j)
        {
            if (i != j && std::abs(RingSignedArea(cleanRings[j])) > std::abs(RingSignedArea(cleanRings[i])) &&
                PointInRing2D(cleanRings[i][0], cleanRings[j]))
            {
                ++depth[i];
            }
        }
    }

    for (size_t i = 0; i < cleanRings.size(); ++i)
    {
        if ((depth[i] & 1) != 0)
            continue;
        std::vector<std::vector<Vector2>> holes;
        for (size_t j = 0; j < cleanRings.size(); ++j)
        {
            if (depth[j] == depth[i] + 1 && PointInRing2D(cleanRings[j][0], cleanRings[i]))
                holes.push_back(cleanRings[j]);
        }
        Mesh m = Engine::Renderer::PrimitiveGenerator::GenerateExtrudedMesh(
            cleanRings[i], options.Depth, holes, options.BevelSize, 1u);
        if (!m.Vertices.empty())
            parts.push_back(std::move(m));
    }

    if (parts.empty())
        return Mesh{};
    Mesh merged = parts.size() == 1 ? std::move(parts[0]) : MeshGeometryUtils::MergeMeshes(parts);
    merged.Name = meshName;
    return merged;
}

void FlattenQuadBezier(std::vector<Vector2>& ring, const Vector2& p0, const Vector2& p1, const Vector2& p2, uint32 segs)
{
    for (uint32 i = 1; i <= segs; ++i)
    {
        const float32 t = static_cast<float32>(i) / static_cast<float32>(segs);
        const float32 u = 1.0f - t;
        ring.push_back(p0 * (u * u) + p1 * (2.0f * u * t) + p2 * (t * t));
    }
}

void FlattenCubicBezier(std::vector<Vector2>& ring,
                        const Vector2& p0, const Vector2& p1, const Vector2& p2, const Vector2& p3,
                        uint32 segs)
{
    for (uint32 i = 1; i <= segs; ++i)
    {
        const float32 t = static_cast<float32>(i) / static_cast<float32>(segs);
        const float32 u = 1.0f - t;
        ring.push_back(p0 * (u * u * u) + p1 * (3.0f * u * u * t) + p2 * (3.0f * u * t * t) + p3 * (t * t * t));
    }
}

std::vector<std::vector<Vector2>> ParseSvgPathData(std::string_view d, float32 scale, uint32 curveSegs)
{
    std::vector<std::vector<Vector2>> rings;
    std::vector<Vector2> currentRing;

    size_t pos = 0;
    auto skipWsComma = [&]()
    {
        while (pos < d.size())
        {
            const char ch = d[pos];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == ',')
                ++pos;
            else
                break;
        }
    };
    auto hasNumber = [&]() -> bool
    {
        skipWsComma();
        if (pos >= d.size())
            return false;
        const char ch = d[pos];
        return IsAsciiDigit(ch) || ch == '-' || ch == '+' || ch == '.';
    };
    auto nextFloat = [&]() -> float32
    {
        skipWsComma();
        if (pos >= d.size())
            return 0.0f;
        size_t consumed = 0;
        const auto parsed = ParseLeadingFloat(d.substr(pos), &consumed);
        if (!parsed)
            return 0.0f;
        pos += consumed;
        return *parsed * scale;
    };

    char cmd = 0;
    Vector2 cur{0.0f, 0.0f};
    Vector2 start{0.0f, 0.0f};
    Vector2 lastCtrl{0.0f, 0.0f};
    char lastCmd = 0;

    while (pos < d.size())
    {
        skipWsComma();
        if (pos >= d.size())
            break;
        if (std::isalpha(static_cast<unsigned char>(d[pos])))
        {
            cmd = d[pos++];
        }
        else if (cmd == 0)
        {
            ++pos;
            continue;
        }

        if (cmd == 'Z' || cmd == 'z')
        {
            if (currentRing.size() >= 3)
                rings.push_back(std::move(currentRing));
            currentRing.clear();
            cur = start;
            lastCmd = cmd;
            cmd = 0;
            continue;
        }

        const bool rel = (cmd >= 'a' && cmd <= 'z');
        const char ucmd = rel ? static_cast<char>(cmd - 'a' + 'A') : cmd;

        if (ucmd == 'M')
        {
            if (currentRing.size() >= 3)
                rings.push_back(std::move(currentRing));
            currentRing.clear();
            const float32 x = nextFloat();
            const float32 y = -nextFloat(); // Flip SVG Y-down to +Y up.
            cur = rel ? (cur + Vector2{x, y}) : Vector2{x, y};
            start = cur;
            currentRing.push_back(cur);
            cmd = rel ? 'l' : 'L';
            lastCmd = 'M';
        }
        else if (ucmd == 'L')
        {
            if (!hasNumber()) { cmd = 0; continue; }
            const float32 x = nextFloat();
            const float32 y = -nextFloat();
            cur = rel ? (cur + Vector2{x, y}) : Vector2{x, y};
            currentRing.push_back(cur);
            lastCmd = 'L';
        }
        else if (ucmd == 'H')
        {
            if (!hasNumber()) { cmd = 0; continue; }
            const float32 x = nextFloat();
            cur.x = rel ? (cur.x + x) : x;
            currentRing.push_back(cur);
            lastCmd = 'H';
        }
        else if (ucmd == 'V')
        {
            if (!hasNumber()) { cmd = 0; continue; }
            const float32 y = -nextFloat();
            cur.y = rel ? (cur.y + y) : y;
            currentRing.push_back(cur);
            lastCmd = 'V';
        }
        else if (ucmd == 'Q')
        {
            if (!hasNumber()) { cmd = 0; continue; }
            const Vector2 cRaw{nextFloat(), -nextFloat()};
            const Vector2 eRaw{nextFloat(), -nextFloat()};
            const Vector2 c = rel ? (cur + cRaw) : cRaw;
            const Vector2 e = rel ? (cur + eRaw) : eRaw;
            FlattenQuadBezier(currentRing, cur, c, e, curveSegs);
            lastCtrl = c;
            cur = e;
            lastCmd = 'Q';
        }
        else if (ucmd == 'C')
        {
            if (!hasNumber()) { cmd = 0; continue; }
            const Vector2 c1Raw{nextFloat(), -nextFloat()};
            const Vector2 c2Raw{nextFloat(), -nextFloat()};
            const Vector2 eRaw{nextFloat(), -nextFloat()};
            const Vector2 c1 = rel ? (cur + c1Raw) : c1Raw;
            const Vector2 c2 = rel ? (cur + c2Raw) : c2Raw;
            const Vector2 e = rel ? (cur + eRaw) : eRaw;
            FlattenCubicBezier(currentRing, cur, c1, c2, e, curveSegs);
            lastCtrl = c2;
            cur = e;
            lastCmd = 'C';
        }
        else if (ucmd == 'T')
        {
            if (!hasNumber()) { cmd = 0; continue; }
            const Vector2 c = (lastCmd == 'Q' || lastCmd == 'T') ? (cur * 2.0f - lastCtrl) : cur;
            const Vector2 eRaw{nextFloat(), -nextFloat()};
            const Vector2 e = rel ? (cur + eRaw) : eRaw;
            FlattenQuadBezier(currentRing, cur, c, e, curveSegs);
            lastCtrl = c;
            cur = e;
            lastCmd = 'T';
        }
        else
        {
            cmd = 0;
        }
    }
    if (currentRing.size() >= 3)
        rings.push_back(std::move(currentRing));
    return rings;
}

#if defined(GE_HAVE_FREETYPE)
struct FtOutlineContext
{
    std::vector<std::vector<Vector2>> rings;
    std::vector<Vector2> current;
    Vector2 last{0.0f, 0.0f};
    float32 scale = 1.0f;
    uint32 segs = 8;
};

int FtMoveTo(const FT_Vector* to, void* user)
{
    auto* ctx = static_cast<FtOutlineContext*>(user);
    if (ctx->current.size() >= 3)
        ctx->rings.push_back(std::move(ctx->current));
    ctx->current.clear();
    ctx->last = Vector2{static_cast<float32>(to->x) * ctx->scale, static_cast<float32>(to->y) * ctx->scale};
    ctx->current.push_back(ctx->last);
    return 0;
}

int FtLineTo(const FT_Vector* to, void* user)
{
    auto* ctx = static_cast<FtOutlineContext*>(user);
    ctx->last = Vector2{static_cast<float32>(to->x) * ctx->scale, static_cast<float32>(to->y) * ctx->scale};
    ctx->current.push_back(ctx->last);
    return 0;
}

int FtConicTo(const FT_Vector* ctrl, const FT_Vector* to, void* user)
{
    auto* ctx = static_cast<FtOutlineContext*>(user);
    const Vector2 c{static_cast<float32>(ctrl->x) * ctx->scale, static_cast<float32>(ctrl->y) * ctx->scale};
    const Vector2 e{static_cast<float32>(to->x) * ctx->scale, static_cast<float32>(to->y) * ctx->scale};
    FlattenQuadBezier(ctx->current, ctx->last, c, e, ctx->segs);
    ctx->last = e;
    return 0;
}

int FtCubicTo(const FT_Vector* c1, const FT_Vector* c2, const FT_Vector* to, void* user)
{
    auto* ctx = static_cast<FtOutlineContext*>(user);
    const Vector2 p1{static_cast<float32>(c1->x) * ctx->scale, static_cast<float32>(c1->y) * ctx->scale};
    const Vector2 p2{static_cast<float32>(c2->x) * ctx->scale, static_cast<float32>(c2->y) * ctx->scale};
    const Vector2 e{static_cast<float32>(to->x) * ctx->scale, static_cast<float32>(to->y) * ctx->scale};
    FlattenCubicBezier(ctx->current, ctx->last, p1, p2, e, ctx->segs);
    ctx->last = e;
    return 0;
}
#endif
} // namespace

Mesh BuildSvgExtrudedMesh(std::string_view svgUtf8, const ExtrudeVectorOptions& options)
{
    if (svgUtf8.empty())
        return Mesh{};

    pugi::xml_document doc;
    if (!doc.load_buffer(svgUtf8.data(), svgUtf8.size()))
        return Mesh{};

    const uint32 curveSegs = std::max(options.CurveSegments, 2u);
    std::vector<std::vector<Vector2>> allRings;

    auto collectNode = [&](auto& self, pugi::xml_node node) -> void
    {
        const std::string_view name = node.name();
        if (name == "path")
        {
            const char* d = node.attribute("d").as_string();
            auto pathRings = ParseSvgPathData(d, options.Scale, curveSegs);
            allRings.insert(allRings.end(), pathRings.begin(), pathRings.end());
        }
        else if (name == "rect")
        {
            const float32 x = node.attribute("x").as_float(0.0f) * options.Scale;
            const float32 y = -node.attribute("y").as_float(0.0f) * options.Scale;
            const float32 w = node.attribute("width").as_float(0.0f) * options.Scale;
            const float32 h = node.attribute("height").as_float(0.0f) * options.Scale;
            if (w > 0.0f && h > 0.0f)
                allRings.push_back({{x, y}, {x + w, y}, {x + w, y - h}, {x, y - h}});
        }
        else if (name == "circle")
        {
            const float32 cx = node.attribute("cx").as_float(0.0f) * options.Scale;
            const float32 cy = -node.attribute("cy").as_float(0.0f) * options.Scale;
            const float32 r = node.attribute("r").as_float(0.0f) * options.Scale;
            if (r > 0.0f)
            {
                const uint32 segs = curveSegs * 4u;
                std::vector<Vector2> ring;
                ring.reserve(segs);
                for (uint32 i = 0; i < segs; ++i)
                {
                    const float32 a = 2.0f * std::numbers::pi_v<float32> * static_cast<float32>(i) / static_cast<float32>(segs);
                    ring.emplace_back(cx + r * std::cos(a), cy + r * std::sin(a));
                }
                allRings.push_back(std::move(ring));
            }
        }
        else if (name == "polygon")
        {
            const char* ptsStr = node.attribute("points").as_string();
            std::vector<float32> coords;
            for (std::string_view tok : SplitAtAnyOf(std::string_view(ptsStr ? ptsStr : ""), " \t\r\n,"))
            {
                if (tok.empty()) continue;
                if (const auto v = ParseLeadingFloat(tok))
                    coords.push_back(*v);
            }
            std::vector<Vector2> ring;
            for (size_t i = 0; i + 1 < coords.size(); i += 2)
                ring.emplace_back(coords[i] * options.Scale, -coords[i + 1] * options.Scale);
            if (ring.size() >= 3)
                allRings.push_back(std::move(ring));
        }

        for (pugi::xml_node child : node.children())
            self(self, child);
    };

    collectNode(collectNode, doc.root());
    return ExtrudeRingCollection(allRings, options, "SvgMesh3D");
}

Mesh BuildExtrudedTextMesh(std::span<const uint8> fontFileBytes,
                           std::string_view textUtf8,
                           float32 fontSizeMeters,
                           const ExtrudeVectorOptions& options)
{
#if defined(GE_HAVE_FREETYPE)
    if (fontFileBytes.empty() || textUtf8.empty() || !(fontSizeMeters > 0.0f))
        return Mesh{};

    Rendering::Text::FreeTypeLib ftLib;
    if (!ftLib.Init())
        return Mesh{};

    Rendering::Text::FreeTypeFace ftFace;
    if (!ftFace.NewMemoryFace(ftLib.Lib(), fontFileBytes.data(), fontFileBytes.size()))
        return Mesh{};

    FT_Face face = ftFace.Face();
    constexpr FT_UInt kPixelScale = 64u;
    FT_Set_Pixel_Sizes(face, 0, kPixelScale);

    const float32 scale = (fontSizeMeters * options.Scale) / (static_cast<float32>(kPixelScale) * 64.0f);
    const uint32 segs = std::max(options.CurveSegments, 2u);

    std::vector<Mesh> glyphMeshes;
    float32 cursorX = 0.0f;

    FT_Outline_Funcs funcs{};
    funcs.move_to = &FtMoveTo;
    funcs.line_to = &FtLineTo;
    funcs.conic_to = &FtConicTo;
    funcs.cubic_to = &FtCubicTo;

    for (unsigned char ch : textUtf8)
    {
        if (FT_Load_Char(face, static_cast<FT_ULong>(ch), FT_LOAD_NO_BITMAP) != 0)
            continue;

        if (face->glyph->format == FT_GLYPH_FORMAT_OUTLINE && face->glyph->outline.n_contours > 0)
        {
            FtOutlineContext ctx;
            ctx.scale = scale;
            ctx.segs = segs;
            FT_Outline_Decompose(&face->glyph->outline, &funcs, &ctx);
            if (ctx.current.size() >= 3)
                ctx.rings.push_back(std::move(ctx.current));

            for (auto& ring : ctx.rings)
            {
                for (Vector2& p : ring)
                    p.x += cursorX;
            }
            Mesh glyphMesh = ExtrudeRingCollection(ctx.rings, options, "Text3D");
            if (!glyphMesh.Vertices.empty())
                glyphMeshes.push_back(std::move(glyphMesh));
        }

        cursorX += static_cast<float32>(face->glyph->advance.x) * scale;
    }

    if (glyphMeshes.empty())
        return Mesh{};
    Mesh combined = glyphMeshes.size() == 1 ? std::move(glyphMeshes[0]) : MeshGeometryUtils::MergeMeshes(glyphMeshes);
    combined.Name = "Text3D";
    return combined;
#else
    (void)fontFileBytes;
    (void)textUtf8;
    (void)fontSizeMeters;
    (void)options;
    return Mesh{};
#endif
}

} // namespace GameEngine
