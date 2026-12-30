#include "GlslTranspiler.h"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_set>

namespace GameEngine::ThreeJsRuntime
{

namespace
{

bool IsIdentStart(char ch)
{
    return std::isalpha(static_cast<unsigned char>(ch)) || ch == '_';
}

bool IsIdentChar(char ch)
{
    return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_';
}

std::string Trim(std::string_view sv)
{
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start])))
        ++start;
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1])))
        --end;
    return std::string(sv.substr(start, end - start));
}

bool ContainsIdentifier(std::string_view source, std::string_view ident)
{
    size_t pos = 0;
    while ((pos = source.find(ident, pos)) != std::string_view::npos)
    {
        const bool leftOk = (pos == 0) || !IsIdentChar(source[pos - 1]);
        const size_t rightPos = pos + ident.size();
        const bool rightOk = (rightPos >= source.size()) || !IsIdentChar(source[rightPos]);
        if (leftOk && rightOk)
            return true;
        pos = rightPos;
    }
    return false;
}

std::string StripComments(std::string_view src)
{
    std::string out;
    out.reserve(src.size());
    bool inLine = false;
    bool inBlock = false;
    for (size_t i = 0; i < src.size(); ++i)
    {
        if (inLine)
        {
            if (src[i] == '\n')
            {
                inLine = false;
                out.push_back('\n');
            }
            continue;
        }
        if (inBlock)
        {
            if (src[i] == '*' && i + 1 < src.size() && src[i + 1] == '/')
            {
                inBlock = false;
                ++i;
            }
            else if (src[i] == '\n')
            {
                out.push_back('\n');
            }
            continue;
        }
        if (src[i] == '/' && i + 1 < src.size())
        {
            if (src[i + 1] == '/')
            {
                inLine = true;
                ++i;
                continue;
            }
            if (src[i + 1] == '*')
            {
                inBlock = true;
                ++i;
                continue;
            }
        }
        out.push_back(src[i]);
    }
    return out;
}

bool IsThreeBuiltinUniform(std::string_view name)
{
    return name == "modelMatrix" || name == "modelViewMatrix" || name == "projectionMatrix" ||
           name == "viewMatrix" || name == "normalMatrix" || name == "cameraPosition";
}

bool IsThreeBuiltinAttribute(std::string_view name)
{
    return name == "instanceMatrix";
}

bool IsSamplerType(std::string_view type)
{
    return type.starts_with("sampler") || type.starts_with("isampler") || type.starts_with("usampler");
}

struct ParsedDecl
{
    std::string Qualifier;     // "attribute", "varying", "uniform", "in", "out"
    std::string Interpolation; // "", "flat", "smooth", "noperspective"
    std::string Type;
    std::vector<std::pair<std::string, uint32_t>> Names; // (name, arrayCount)
};

// Splits a top-level `[layout(...)] [interp] qualifier [prec] type name1[N], name2;` statement.
bool TryParseTopLevelDecl(std::string_view stmt, ParsedDecl& out)
{
    out = {};
    size_t i = 0;
    while (i < stmt.size() && std::isspace(static_cast<unsigned char>(stmt[i])))
        ++i;

    // Skip optional leading `layout(...)` block (e.g., GLSL ES 3.00 `layout(location = 0) in vec3 position;`).
    if (i < stmt.size() && stmt.substr(i).starts_with("layout"))
    {
        size_t p = i + 6;
        while (p < stmt.size() && std::isspace(static_cast<unsigned char>(stmt[p])))
            ++p;
        if (p < stmt.size() && stmt[p] == '(')
        {
            const size_t close = stmt.find(')', p + 1);
            if (close == std::string_view::npos)
                return false;
            i = close + 1;
        }
    }

    auto isDeclQual = [](std::string_view tok) {
        return tok == "attribute" || tok == "varying" || tok == "uniform" || tok == "in" || tok == "out";
    };

    std::vector<std::string_view> tokens;
    while (i < stmt.size() && tokens.size() < 4)
    {
        while (i < stmt.size() && std::isspace(static_cast<unsigned char>(stmt[i])))
            ++i;
        if (i >= stmt.size() || !IsIdentStart(stmt[i]))
            break;
        const size_t start = i;
        while (i < stmt.size() && IsIdentChar(stmt[i]))
            ++i;
        tokens.push_back(stmt.substr(start, i - start));
        if (tokens.size() >= 2 &&
            !(tokens.back() == "highp" || tokens.back() == "mediump" || tokens.back() == "lowp" ||
              tokens.back() == "flat" || tokens.back() == "smooth" || tokens.back() == "noperspective"))
        {
            if (tokens.size() == 2 && isDeclQual(tokens[0]))
                break;
            if (tokens.size() == 3 && isDeclQual(tokens[1]))
                break;
        }
    }

    if (tokens.empty())
        return false;

    size_t qIdx = 0;
    if (tokens[0] == "flat" || tokens[0] == "smooth" || tokens[0] == "noperspective")
    {
        out.Interpolation = std::string(tokens[0]);
        qIdx = 1;
    }
    if (qIdx >= tokens.size())
        return false;

    const std::string_view qual = tokens[qIdx];
    if (!isDeclQual(qual))
        return false;

    // Advance after optional precision qualifier
    size_t tIdx = qIdx + 1;
    if (tIdx < tokens.size() &&
        (tokens[tIdx] == "highp" || tokens[tIdx] == "mediump" || tokens[tIdx] == "lowp"))
        ++tIdx;
    if (tIdx >= tokens.size())
        return false;

    const std::string_view typeToken = tokens[tIdx];
    const char* typeEndPtr = typeToken.data() + typeToken.size();
    const size_t restOffset = static_cast<size_t>(typeEndPtr - stmt.data());
    if (restOffset >= stmt.size())
        return false;

    std::string_view rest = stmt.substr(restOffset);
    // Reject function prototypes or initialized expressions accidentally matched at top level.
    if (rest.find('(') != std::string_view::npos || rest.find('=') != std::string_view::npos)
        return false;

    out.Qualifier = std::string(qual);
    out.Type = std::string(typeToken);
    out.Names.clear();

    // Parse comma-separated names (stopping cleanly if an unexpected '(' or '=' appears)
    size_t pos = 0;
    while (pos < rest.size())
    {
        const size_t comma = rest.find(',', pos);
        const std::string item = Trim(comma == std::string_view::npos ? rest.substr(pos) : rest.substr(pos, comma - pos));
        if (!item.empty())
        {
            const size_t lb = item.find('[');
            std::string varName = (lb == std::string::npos) ? item : Trim(std::string_view(item).substr(0, lb));
            uint32_t arrLen = 1;
            if (lb != std::string::npos)
            {
                const size_t rb = item.find(']', lb + 1);
                if (rb != std::string::npos)
                {
                    const std::string numStr = Trim(std::string_view(item).substr(lb + 1, rb - lb - 1));
                    if (!numStr.empty() && std::isdigit(static_cast<unsigned char>(numStr[0])))
                        arrLen = static_cast<uint32_t>(std::max(1, std::atoi(numStr.c_str())));
                }
            }
            if (!varName.empty())
                out.Names.emplace_back(std::move(varName), arrLen);
        }
        if (comma == std::string_view::npos)
            break;
        pos = comma + 1;
    }

    return !out.Names.empty();
}

struct FragmentOutputDecl
{
    uint32_t Location = 0;
    std::string Type;
    std::string Name;
    bool ExplicitLocation = false;
};

bool TryParseFragmentOutputDecl(std::string_view stmt, FragmentOutputDecl& out)
{
    size_t i = 0;
    const size_t n = stmt.size();
    auto skipWs = [&]() {
        while (i < n && std::isspace(static_cast<unsigned char>(stmt[i])))
            ++i;
    };
    auto readWord = [&]() -> std::string_view {
        skipWs();
        if (i >= n || !IsIdentStart(stmt[i]))
            return {};
        const size_t s = i;
        while (i < n && IsIdentChar(stmt[i]))
            ++i;
        return stmt.substr(s, i - s);
    };

    out = {};
    skipWs();
    if (i < n && stmt.substr(i).starts_with("layout"))
    {
        const size_t afterLayout = i + 6;
        size_t p = afterLayout;
        while (p < n && std::isspace(static_cast<unsigned char>(stmt[p])))
            ++p;
        if (p < n && stmt[p] == '(')
        {
            const size_t close = stmt.find(')', p + 1);
            if (close == std::string_view::npos)
                return false;
            const std::string_view layoutArgs = stmt.substr(p + 1, close - p - 1);
            const size_t locPos = layoutArgs.find("location");
            if (locPos != std::string_view::npos)
            {
                const size_t eq = layoutArgs.find('=', locPos + 8);
                if (eq != std::string_view::npos)
                {
                    size_t d = eq + 1;
                    while (d < layoutArgs.size() && std::isspace(static_cast<unsigned char>(layoutArgs[d])))
                        ++d;
                    if (d < layoutArgs.size() && std::isdigit(static_cast<unsigned char>(layoutArgs[d])))
                    {
                        out.Location = static_cast<uint32_t>(std::atoi(std::string(layoutArgs.substr(d)).c_str()));
                        out.ExplicitLocation = true;
                    }
                }
            }
            i = close + 1;
        }
    }

    std::string_view word = readWord();
    if (word != "out")
        return false;

    std::string_view typeTok = readWord();
    if (typeTok == "highp" || typeTok == "mediump" || typeTok == "lowp")
        typeTok = readWord();
    if (typeTok.empty())
        return false;

    std::string_view nameTok = readWord();
    if (nameTok.empty())
        return false;

    skipWs();
    if (i != n)
        return false;

    out.Type = std::string(typeTok);
    out.Name = std::string(nameTok);
    return true;
}

std::string ReplaceFragDataSubscripts(std::string src, uint32_t& outCount)
{
    outCount = 0;
    size_t pos = 0;
    while ((pos = src.find("gl_FragData", pos)) != std::string::npos)
    {
        const bool leftOk = (pos == 0) || !IsIdentChar(src[pos - 1]);
        size_t after = pos + 11;
        size_t ws = after;
        while (ws < src.size() && std::isspace(static_cast<unsigned char>(src[ws])))
            ++ws;
        if (leftOk && ws < src.size() && src[ws] == '[')
        {
            size_t idxPos = ws + 1;
            while (idxPos < src.size() && std::isspace(static_cast<unsigned char>(src[idxPos])))
                ++idxPos;
            size_t idxEnd = idxPos;
            while (idxEnd < src.size() && std::isdigit(static_cast<unsigned char>(src[idxEnd])))
                ++idxEnd;
            size_t rb = idxEnd;
            while (rb < src.size() && std::isspace(static_cast<unsigned char>(src[rb])))
                ++rb;
            if (idxEnd > idxPos && rb < src.size() && src[rb] == ']')
            {
                const int idx = std::atoi(src.substr(idxPos, idxEnd - idxPos).c_str());
                if (idx >= 0 && idx < 4)
                {
                    const uint32_t uIdx = static_cast<uint32_t>(idx);
                    outCount = std::max(outCount, uIdx + 1u);
                    const std::string rep = "_ge_fragData" + std::to_string(uIdx);
                    src.replace(pos, (rb + 1) - pos, rep);
                    pos += rep.size();
                    continue;
                }
            }
        }
        pos = after;
    }
    return src;
}

struct StageExtract
{
    std::string CleanBody;
    std::vector<GlslAttributeDesc> Attributes;
    std::vector<GlslVaryingDesc> Varyings;
    std::vector<GlslUniformDesc> Uniforms;
    std::vector<GlslSamplerDesc> Samplers;
    std::vector<FragmentOutputDecl> FragmentOutputs;
};

void AddUniqueAttr(std::vector<GlslAttributeDesc>& list, const std::string& name, const std::string& type)
{
    for (const auto& existing : list)
    {
        if (existing.Name == name)
            return;
    }
    list.push_back({name, type, 0});
}

void AddUniqueVarying(std::vector<GlslVaryingDesc>& list, const std::string& name, const std::string& type,
                      const std::string& interpolation = {})
{
    for (auto& existing : list)
    {
        if (existing.Name == name)
        {
            if (existing.Interpolation.empty() && !interpolation.empty())
                existing.Interpolation = interpolation;
            return;
        }
    }
    list.push_back({name, type, 0, interpolation});
}

void AddUniqueUniform(std::vector<GlslUniformDesc>& list, const std::string& name, const std::string& type,
                      uint32_t arrCount)
{
    for (const auto& existing : list)
    {
        if (existing.Name == name)
            return;
    }
    list.push_back({name, type, arrCount});
}

void AddUniqueSampler(std::vector<GlslSamplerDesc>& list, const std::string& name, const std::string& type)
{
    for (const auto& existing : list)
    {
        if (existing.Name == name)
            return;
    }
    list.push_back({name, type, 0});
}

StageExtract ExtractStageDeclarations(std::string_view sourceWithoutComments, bool isVertex)
{
    StageExtract out;
    std::string body;
    body.reserve(sourceWithoutComments.size());

    int braceDepth = 0;
    size_t i = 0;
    const size_t n = sourceWithoutComments.size();

    while (i < n)
    {
        // Preserve preprocessor directives line-by-line (stripping #version and #extension)
        if (braceDepth == 0 && (i == 0 || sourceWithoutComments[i - 1] == '\n'))
        {
            size_t ws = i;
            while (ws < n && (sourceWithoutComments[ws] == ' ' || sourceWithoutComments[ws] == '\t'))
                ++ws;
            if (ws < n && sourceWithoutComments[ws] == '#')
            {
                const size_t nl = sourceWithoutComments.find('\n', ws);
                const size_t lineEnd = (nl == std::string_view::npos) ? n : nl + 1;
                const std::string lineTrim = Trim(sourceWithoutComments.substr(ws, lineEnd - ws));
                if (!lineTrim.starts_with("#version") && !lineTrim.starts_with("#extension"))
                    body.append(sourceWithoutComments.substr(i, lineEnd - i));
                i = lineEnd;
                continue;
            }
        }

        // At top level, inspect statements ending in `;` before any `{` at depth 0
        if (braceDepth == 0)
        {
            // Find next `;` or `{`
            size_t scan = i;
            bool hitBrace = false;
            bool hitNewlineDirective = false;
            while (scan < n)
            {
                const char ch = sourceWithoutComments[scan];
                if (ch == '#' && (scan == i || sourceWithoutComments[scan - 1] == '\n'))
                {
                    hitNewlineDirective = true;
                    break;
                }
                if (ch == '{')
                {
                    hitBrace = true;
                    break;
                }
                if (ch == ';')
                    break;
                ++scan;
            }

            if (!hitBrace && !hitNewlineDirective && scan < n && sourceWithoutComments[scan] == ';')
            {
                const std::string stmt = Trim(sourceWithoutComments.substr(i, scan - i));
                // Strip precision statements cleanly (`precision highp float;`, etc.)
                if (stmt.starts_with("precision "))
                {
                    i = scan + 1;
                    continue;
                }

                ParsedDecl decl;
                if (TryParseTopLevelDecl(stmt, decl))
                {
                    if ((decl.Qualifier == "attribute" || decl.Qualifier == "in") && isVertex)
                    {
                        for (const auto& [name, _] : decl.Names)
                        {
                            if (!IsThreeBuiltinAttribute(name))
                                AddUniqueAttr(out.Attributes, name, decl.Type);
                        }
                        i = scan + 1;
                        continue;
                    }
                    if (decl.Qualifier == "varying" || (decl.Qualifier == "out" && isVertex) ||
                        (decl.Qualifier == "in" && !isVertex))
                    {
                        for (const auto& [name, _] : decl.Names)
                            AddUniqueVarying(out.Varyings, name, decl.Type, decl.Interpolation);
                        i = scan + 1;
                        continue;
                    }
                    if (decl.Qualifier == "uniform")
                    {
                        for (const auto& [name, arrLen] : decl.Names)
                        {
                            if (IsThreeBuiltinUniform(name))
                                continue;
                            if (IsSamplerType(decl.Type))
                                AddUniqueSampler(out.Samplers, name, decl.Type);
                            else
                                AddUniqueUniform(out.Uniforms, name, decl.Type, arrLen);
                        }
                        i = scan + 1;
                        continue;
                    }
                    if (decl.Qualifier == "out" && !isVertex)
                    {
                        FragmentOutputDecl fragOut;
                        if (TryParseFragmentOutputDecl(stmt, fragOut))
                        {
                            out.FragmentOutputs.push_back(std::move(fragOut));
                            i = scan + 1;
                            continue;
                        }
                    }
                }
                else if (!isVertex)
                {
                    FragmentOutputDecl fragOut;
                    if (TryParseFragmentOutputDecl(stmt, fragOut))
                    {
                        out.FragmentOutputs.push_back(std::move(fragOut));
                        i = scan + 1;
                        continue;
                    }
                }
            }
        }

        const char c = sourceWithoutComments[i];
        if (c == '{')
            ++braceDepth;
        else if (c == '}' && braceDepth > 0)
            --braceDepth;
        body.push_back(c);
        ++i;
    }

    out.CleanBody = std::move(body);
    return out;
}

std::string ReplaceFunctionCalls(std::string src, std::string_view fromName, std::string_view toName)
{
    size_t pos = 0;
    while ((pos = src.find(fromName, pos)) != std::string::npos)
    {
        const bool leftOk = (pos == 0) || !IsIdentChar(src[pos - 1]);
        const size_t after = pos + fromName.size();
        size_t ws = after;
        while (ws < src.size() && std::isspace(static_cast<unsigned char>(src[ws])))
            ++ws;
        if (leftOk && ws < src.size() && src[ws] == '(')
        {
            src.replace(pos, fromName.size(), toName);
            pos += toName.size();
        }
        else
        {
            pos = after;
        }
    }
    return src;
}

bool RewriteVoidMain(std::string& src, std::string_view replacementSignature)
{
    // Match `void main ( )` across optional whitespace
    size_t pos = 0;
    while ((pos = src.find("main", pos)) != std::string::npos)
    {
        const bool rightOk = (pos + 4 < src.size()) && !IsIdentChar(src[pos + 4]);
        if (!rightOk || pos == 0 || IsIdentChar(src[pos - 1]))
        {
            pos += 4;
            continue;
        }
        // Check preceding non-whitespace token is `void`
        size_t back = pos;
        while (back > 0 && std::isspace(static_cast<unsigned char>(src[back - 1])))
            --back;
        if (back < 4 || src.compare(back - 4, 4, "void") != 0 ||
            (back > 4 && IsIdentChar(src[back - 5])))
        {
            pos += 4;
            continue;
        }
        // Verify `(` follows `main`
        size_t fwd = pos + 4;
        while (fwd < src.size() && std::isspace(static_cast<unsigned char>(src[fwd])))
            ++fwd;
        if (fwd >= src.size() || src[fwd] != '(')
        {
            pos += 4;
            continue;
        }
        size_t closeParen = src.find(')', fwd + 1);
        if (closeParen == std::string::npos)
            return false;
        const size_t voidStart = back - 4;
        src.replace(voidStart, (closeParen + 1) - voidStart, replacementSignature);
        return true;
    }
    return false;
}

void EmitBuiltinAndUserUbos(std::ostringstream& oss, const std::vector<GlslUniformDesc>& uniforms,
                            const std::vector<GlslSamplerDesc>& samplers,
                            const std::vector<std::pair<std::string, std::string>>& defines)
{
    oss << "#version 450\n\n";
    oss << "layout(set = 0, binding = 0, std140) uniform ThreeBuiltins {\n"
        << "    mat4 modelMatrix;\n"
        << "    mat4 modelViewMatrix;\n"
        << "    mat4 projectionMatrix;\n"
        << "    mat4 viewMatrix;\n"
        << "    mat4 _ge_normalMatrix;\n"
        << "    vec4 _ge_cameraPosition;\n"
        << "    vec4 _ge_depthRemap;\n"
        << "};\n"
        << "#define normalMatrix mat3(_ge_normalMatrix)\n"
        << "#define cameraPosition _ge_cameraPosition.xyz\n\n";

    if (!uniforms.empty())
    {
        oss << "layout(set = 0, binding = 1, std140) uniform ThreeUserUniforms {\n";
        for (const auto& u : uniforms)
        {
            const std::string emittedType = (u.GlslType == "bool") ? "uint" : u.GlslType;
            oss << "    " << emittedType << " " << u.Name;
            if (u.ArrayCount > 1)
                oss << "[" << u.ArrayCount << "]";
            oss << ";\n";
        }
        oss << "};\n";
        for (const auto& u : uniforms)
        {
            if (u.GlslType == "bool")
                oss << "#define " << u.Name << " (" << u.Name << " != 0u)\n";
        }
        oss << "\n";
    }

    for (const auto& s : samplers)
        oss << "layout(set = 0, binding = " << s.Binding << ") uniform " << s.GlslType << " " << s.Name << ";\n";
    if (!samplers.empty())
        oss << "\n";

    for (const auto& [k, v] : defines)
    {
        if (k.empty())
            continue;
        oss << "#define " << k << (v.empty() ? "\n" : (" " + v + "\n"));
    }
    if (!defines.empty())
        oss << "\n";
}

} // namespace

TranspiledProgram GlslTranspiler::Transpile(const std::string& vertexSource, const std::string& fragmentSource,
                                            const GlslTranspileOptions& options)
{
    TranspiledProgram res;

    const std::string vsNoComments = StripComments(vertexSource);
    const std::string fsNoComments = StripComments(fragmentSource);

    StageExtract vsEx = ExtractStageDeclarations(vsNoComments, /*isVertex=*/true);
    StageExtract fsEx = ExtractStageDeclarations(fsNoComments, /*isVertex=*/false);

    // Ensure Three.js implicit vertex attributes referenced in vertex source exist
    struct BuiltinAttr
    {
        const char* Name;
        const char* Type;
    };
    static constexpr BuiltinAttr kImplicitAttrs[] = {
        {"position", "vec3"}, {"normal", "vec3"}, {"uv", "vec2"},
        {"uv1", "vec2"},      {"color", "vec4"},  {"tangent", "vec4"},
    };
    std::vector<GlslAttributeDesc> mergedAttrs;
    for (const auto& attr : kImplicitAttrs)
    {
        if (ContainsIdentifier(vsEx.CleanBody, attr.Name))
            AddUniqueAttr(mergedAttrs, attr.Name, attr.Type);
    }
    for (const auto& attr : vsEx.Attributes)
        AddUniqueAttr(mergedAttrs, attr.Name, attr.GlslType);

    for (uint32_t loc = 0; loc < mergedAttrs.size(); ++loc)
        mergedAttrs[loc].Location = loc;

    res.UsesInstanceMatrix = ContainsIdentifier(vsEx.CleanBody, "instanceMatrix");
    res.UsesProjectionMatrix = ContainsIdentifier(vsEx.CleanBody, "projectionMatrix");
    res.ReadsFragCoordZ = ContainsIdentifier(fsEx.CleanBody, "gl_FragCoord") &&
                          (fsEx.CleanBody.find("gl_FragCoord.z") != std::string::npos ||
                           fsEx.CleanBody.find("gl_FragCoord[2]") != std::string::npos);
    uint32_t instanceLocBase = static_cast<uint32_t>(mergedAttrs.size());
    res.Attributes = mergedAttrs;
    if (res.UsesInstanceMatrix)
    {
        for (uint32_t col = 0; col < 4; ++col)
        {
            res.Attributes.push_back(
                {"_ge_instanceMatrix" + std::to_string(col), "vec4", instanceLocBase + col});
        }
    }

    // Merge varyings across VS & FS so locations match identically
    res.Varyings = vsEx.Varyings;
    for (const auto& v : fsEx.Varyings)
        AddUniqueVarying(res.Varyings, v.Name, v.GlslType, v.Interpolation);
    for (uint32_t loc = 0; loc < res.Varyings.size(); ++loc)
        res.Varyings[loc].Location = loc;

    // Merge user uniforms and samplers cleanly across VS & FS
    res.Uniforms = vsEx.Uniforms;
    for (const auto& u : fsEx.Uniforms)
        AddUniqueUniform(res.Uniforms, u.Name, u.GlslType, u.ArrayCount);

    res.Samplers = vsEx.Samplers;
    for (const auto& s : fsEx.Samplers)
        AddUniqueSampler(res.Samplers, s.Name, s.GlslType);
    for (uint32_t i = 0; i < res.Samplers.size(); ++i)
        res.Samplers[i].Binding = 2u + i;

    // Rewrite WebGL1 & GLSL ES 3.00 texture builtins -> Vulkan GLSL 450 with Y-flip on sampler2D.
    auto replaceIdent = [](std::string s, std::string_view from, std::string_view to) {
        size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos)
        {
            const bool leftOk = (pos == 0) || !IsIdentChar(s[pos - 1]);
            const size_t end = pos + from.size();
            const bool rightOk = (end >= s.size()) || !IsIdentChar(s[end]);
            if (leftOk && rightOk)
            {
                s.replace(pos, from.size(), to);
                pos += to.size();
            }
            else
            {
                pos = end;
            }
        }
        return s;
    };
    auto rewriteTextures = [](std::string s) {
        s = ReplaceFunctionCalls(std::move(s), "texture2D", "_ge_tex2D");
        s = ReplaceFunctionCalls(std::move(s), "texture2DLodEXT", "_ge_tex2DLod");
        s = ReplaceFunctionCalls(std::move(s), "textureCube", "_ge_tex");
        s = ReplaceFunctionCalls(std::move(s), "textureCubeLodEXT", "_ge_texLod");
        s = ReplaceFunctionCalls(std::move(s), "texture", "_ge_tex");
        s = ReplaceFunctionCalls(std::move(s), "textureLod", "_ge_texLod");
        return s;
    };

    std::string vsBody = replaceIdent(replaceIdent(rewriteTextures(std::move(vsEx.CleanBody)), "gl_VertexID", "gl_VertexIndex"), "gl_InstanceID", "gl_InstanceIndex");
    uint32_t fragDataCount = 0;
    std::string fsBody = ReplaceFragDataSubscripts(rewriteTextures(std::move(fsEx.CleanBody)), fragDataCount);

    if (!RewriteVoidMain(vsBody, "void _ge_three_main()"))
    {
        res.Error = "Vertex shader is missing `void main()` entry point.";
        return res;
    }

    auto emitTexHelpers = [](std::ostringstream& oss, bool withBias) {
        oss << "vec4 _ge_tex2D(sampler2D s, vec2 uv) { return texture(s, vec2(uv.x, 1.0 - uv.y)); }\n";
        if (withBias)
            oss << "vec4 _ge_tex2D(sampler2D s, vec2 uv, float bias) { return texture(s, vec2(uv.x, 1.0 - uv.y), bias); }\n";
        oss << "vec4 _ge_tex2DLod(sampler2D s, vec2 uv, float lod) { return textureLod(s, vec2(uv.x, 1.0 - uv.y), lod); }\n"
            << "vec4 _ge_tex(sampler2D s, vec2 uv) { return texture(s, vec2(uv.x, 1.0 - uv.y)); }\n";
        if (withBias)
            oss << "vec4 _ge_tex(sampler2D s, vec2 uv, float bias) { return texture(s, vec2(uv.x, 1.0 - uv.y), bias); }\n";
        oss << "vec4 _ge_tex(samplerCube s, vec3 dir) { return texture(s, dir); }\n"
            << "vec4 _ge_tex(sampler3D s, vec3 uvw) { return texture(s, uvw); }\n"
            << "vec4 _ge_tex(sampler2DArray s, vec3 uvw) { return texture(s, uvw); }\n"
            << "ivec4 _ge_tex(isampler2D s, vec2 uv) { return texture(s, vec2(uv.x, 1.0 - uv.y)); }\n"
            << "uvec4 _ge_tex(usampler2D s, vec2 uv) { return texture(s, vec2(uv.x, 1.0 - uv.y)); }\n"
            << "ivec4 _ge_tex(isamplerCube s, vec3 dir) { return texture(s, dir); }\n"
            << "uvec4 _ge_tex(usamplerCube s, vec3 dir) { return texture(s, dir); }\n"
            << "ivec4 _ge_tex(isampler3D s, vec3 uvw) { return texture(s, uvw); }\n"
            << "uvec4 _ge_tex(usampler3D s, vec3 uvw) { return texture(s, uvw); }\n"
            << "ivec4 _ge_tex(isampler2DArray s, vec3 uvw) { return texture(s, uvw); }\n"
            << "uvec4 _ge_tex(usampler2DArray s, vec3 uvw) { return texture(s, uvw); }\n"
            << "float _ge_tex(sampler2DShadow s, vec3 uvw) { return texture(s, vec3(uvw.x, 1.0 - uvw.y, uvw.z)); }\n"
            << "float _ge_tex(samplerCubeShadow s, vec4 dirRef) { return texture(s, dirRef); }\n"
            << "float _ge_tex(sampler2DArrayShadow s, vec4 uvwRef) { return texture(s, uvwRef); }\n"
            << "vec4 _ge_texLod(sampler2D s, vec2 uv, float lod) { return textureLod(s, vec2(uv.x, 1.0 - uv.y), lod); }\n"
            << "vec4 _ge_texLod(samplerCube s, vec3 dir, float lod) { return textureLod(s, dir, lod); }\n"
            << "vec4 _ge_texLod(sampler3D s, vec3 uvw, float lod) { return textureLod(s, uvw, lod); }\n"
            << "vec4 _ge_texLod(sampler2DArray s, vec3 uvw, float lod) { return textureLod(s, uvw, lod); }\n"
            << "ivec4 _ge_texLod(isampler2D s, vec2 uv, float lod) { return textureLod(s, vec2(uv.x, 1.0 - uv.y), lod); }\n"
            << "uvec4 _ge_texLod(usampler2D s, vec2 uv, float lod) { return textureLod(s, vec2(uv.x, 1.0 - uv.y), lod); }\n"
            << "ivec4 _ge_texLod(isamplerCube s, vec3 dir, float lod) { return textureLod(s, dir, lod); }\n"
            << "uvec4 _ge_texLod(usamplerCube s, vec3 dir, float lod) { return textureLod(s, dir, lod); }\n"
            << "ivec4 _ge_texLod(isampler3D s, vec3 uvw, float lod) { return textureLod(s, uvw, lod); }\n"
            << "uvec4 _ge_texLod(usampler3D s, vec3 uvw, float lod) { return textureLod(s, uvw, lod); }\n"
            << "ivec4 _ge_texLod(isampler2DArray s, vec3 uvw, float lod) { return textureLod(s, uvw, lod); }\n"
            << "uvec4 _ge_texLod(usampler2DArray s, vec3 uvw, float lod) { return textureLod(s, uvw, lod); }\n\n";
    };

    // Assemble Vertex GLSL 450
    std::ostringstream vsOut;
    EmitBuiltinAndUserUbos(vsOut, res.Uniforms, res.Samplers, options.Defines);
    emitTexHelpers(vsOut, /*withBias=*/false);
    for (const auto& a : res.Attributes)
        vsOut << "layout(location = " << a.Location << ") in " << a.GlslType << " " << a.Name << ";\n";
    if (res.UsesInstanceMatrix)
    {
        vsOut << "#define instanceMatrix mat4(_ge_instanceMatrix" << 0 << ", _ge_instanceMatrix" << 1
              << ", _ge_instanceMatrix" << 2 << ", _ge_instanceMatrix" << 3 << ")\n";
    }
    if (!res.Attributes.empty())
        vsOut << "\n";
    for (const auto& v : res.Varyings)
    {
        vsOut << "layout(location = " << v.Location << ") ";
        if (!v.Interpolation.empty())
            vsOut << v.Interpolation << " ";
        vsOut << "out " << v.GlslType << " " << v.Name << ";\n";
    }
    if (!res.Varyings.empty())
        vsOut << "\n";
    vsOut << vsBody << "\n\nvoid main() {\n    _ge_three_main();\n"
          << "    gl_Position.z = gl_Position.z * _ge_depthRemap.x + gl_Position.w * _ge_depthRemap.y;\n";
    if (options.FlipY)
        vsOut << "    gl_Position.y = -gl_Position.y;\n";
    if (options.IsPoints)
        vsOut << "    if (gl_PointSize <= 0.0) gl_PointSize = 1.0;\n";
    vsOut << "}\n";

    // Assemble Fragment GLSL 450
    std::ostringstream fsOut;
    EmitBuiltinAndUserUbos(fsOut, res.Uniforms, res.Samplers, options.Defines);
    emitTexHelpers(fsOut, /*withBias=*/true);
    for (const auto& v : res.Varyings)
    {
        fsOut << "layout(location = " << v.Location << ") ";
        if (!v.Interpolation.empty())
            fsOut << v.Interpolation << " ";
        fsOut << "in " << v.GlslType << " " << v.Name << ";\n";
    }
    if (!res.Varyings.empty())
        fsOut << "\n";
    if (!fsEx.FragmentOutputs.empty())
    {
        bool usedLoc[4] = {};
        for (const auto& fo : fsEx.FragmentOutputs)
        {
            if (fo.ExplicitLocation && fo.Location < 4u)
                usedLoc[fo.Location] = true;
        }
        uint32_t nextAuto = 0;
        uint32_t maxLoc = 0;
        for (auto& fo : fsEx.FragmentOutputs)
        {
            if (!fo.ExplicitLocation)
            {
                while (nextAuto < 4u && usedLoc[nextAuto])
                    ++nextAuto;
                fo.Location = std::min(nextAuto, 3u);
                usedLoc[fo.Location] = true;
            }
            const uint32_t loc = std::min(fo.Location, 3u);
            maxLoc = std::max(maxLoc, loc);
            fsOut << "layout(location = " << loc << ") out " << fo.Type << " " << fo.Name << ";\n";
        }
        res.ColorOutputCount = maxLoc + 1u;
        fsOut << "\n";
    }
    else if (fragDataCount > 0)
    {
        for (uint32_t k = 0; k < fragDataCount; ++k)
            fsOut << "layout(location = " << k << ") out vec4 _ge_fragData" << k << ";\n";
        res.ColorOutputCount = fragDataCount;
        fsOut << "\n";
    }
    else if (ContainsIdentifier(fsBody, "gl_FragColor"))
    {
        fsOut << "layout(location = 0) out vec4 _ge_fragColor;\n"
              << "#define gl_FragColor _ge_fragColor\n\n";
        res.ColorOutputCount = 1;
    }
    fsOut << fsBody << "\n";

    res.VertexGlsl450 = vsOut.str();
    res.FragmentGlsl450 = fsOut.str();
    res.Success = true;
    return res;
}

TranspiledProgram GlslTranspiler::BuildMeshDepthProgram()
{
    static constexpr const char* kDepthVs = R"GLSL(
        void main() {
            gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
        }
    )GLSL";
    static constexpr const char* kDepthFs = R"GLSL(
        void main() {
            gl_FragColor = vec4(vec3(gl_FragCoord.z), 1.0);
        }
    )GLSL";
    return Transpile(kDepthVs, kDepthFs);
}

} // namespace GameEngine::ThreeJsRuntime
