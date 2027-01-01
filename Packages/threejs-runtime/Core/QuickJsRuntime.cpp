#include "QuickJsRuntime.h"

#include "Logger/Logger.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <utility>
#include <vector>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace GameEngine::ThreeJsRuntime
{

namespace
{

#include "ThreeRTBatchingText.h"

std::string StripQueryAndHash(std::string_view spec)
{
    const size_t q = spec.find_first_of("?#");
    return std::string(q == std::string_view::npos ? spec : spec.substr(0, q));
}

bool EndsWith(std::string_view s, std::string_view suffix)
{
    return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

bool TryRemapCdnThreeSpecifier(std::string_view spec, std::string& outMapped)
{
    if (spec.rfind("http://", 0) != 0 && spec.rfind("https://", 0) != 0)
        return false;
    std::string clean = StripQueryAndHash(spec);
    if (EndsWith(clean, "/+esm"))
        clean.resize(clean.size() - 5u);

    const bool looksLikeThree = clean.find("/three") != std::string::npos || clean.find("three@") != std::string::npos;
    if (!looksLikeThree)
        return false;

    if (const size_t jsmPos = clean.find("/examples/jsm/"); jsmPos != std::string::npos)
    {
        outMapped = "three/addons/" + clean.substr(jsmPos + std::string_view("/examples/jsm/").size());
        return true;
    }
    if (const size_t addonsPos = clean.find("/addons/"); addonsPos != std::string::npos)
    {
        outMapped = "three/addons/" + clean.substr(addonsPos + std::string_view("/addons/").size());
        return true;
    }
    if (EndsWith(clean, "/three.webgpu.js") || EndsWith(clean, "/three.webgpu.min.js") ||
        EndsWith(clean, "/webgpu"))
    {
        outMapped = "three/webgpu";
        return true;
    }
    if (EndsWith(clean, "/three.tsl.js") || EndsWith(clean, "/three.tsl.min.js") || EndsWith(clean, "/tsl"))
    {
        outMapped = "three/tsl";
        return true;
    }
    if (EndsWith(clean, "/three.module.js") || EndsWith(clean, "/three.module.min.js") ||
        EndsWith(clean, "/three.core.js") || EndsWith(clean, "/three.core.min.js") || EndsWith(clean, "/three"))
    {
        outMapped = "three";
        return true;
    }

    const size_t slashPos = clean.rfind('/');
    const std::string_view tail =
        (slashPos == std::string::npos) ? std::string_view(clean) : std::string_view(clean).substr(slashPos + 1u);
    if (tail == "three" || tail.rfind("three@", 0) == 0)
    {
        outMapped = "three";
        return true;
    }
    return false;
}

bool HasRawQuery(std::string_view spec)
{
    const size_t q = spec.find('?');
    if (q == std::string_view::npos)
        return false;
    const std::string_view query = spec.substr(q + 1);
    return query == "raw" || query.rfind("raw&", 0) == 0;
}

std::string LowerExt(const std::filesystem::path& p)
{
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

bool ReadUtf8File(const std::filesystem::path& path, std::string& outText, std::string& outError)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open())
    {
        outError = "Cannot open module file: " + path.string();
        return false;
    }
    const std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);
    outText.resize(static_cast<size_t>(size > 0 ? size : 0));
    if (size > 0 && !file.read(outText.data(), size))
    {
        outError = "Failed to read module file: " + path.string();
        return false;
    }
    return true;
}

bool IsTypeScriptExt(std::string_view ext)
{
    return ext == ".ts" || ext == ".mts" || ext == ".tsx";
}

bool IsHtmlExt(std::string_view ext)
{
    return ext == ".html" || ext == ".htm";
}

size_t FindAsciiCaseInsensitive(std::string_view haystack, std::string_view needle, size_t start = 0)
{
    if (needle.empty() || start + needle.size() > haystack.size())
        return std::string_view::npos;
    for (size_t i = start; i + needle.size() <= haystack.size(); ++i)
    {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j)
        {
            const char a = static_cast<char>(std::tolower(static_cast<unsigned char>(haystack[i + j])));
            const char b = static_cast<char>(std::tolower(static_cast<unsigned char>(needle[j])));
            if (a != b)
            {
                match = false;
                break;
            }
        }
        if (match)
            return i;
    }
    return std::string_view::npos;
}

size_t FindTagOpen(std::string_view html, std::string_view tagName, size_t start, size_t& outTagEnd)
{
    size_t pos = start;
    while (pos < html.size())
    {
        const size_t lt = html.find('<', pos);
        if (lt == std::string_view::npos)
            return std::string_view::npos;
        if (lt + 1 + tagName.size() > html.size())
            return std::string_view::npos;

        bool match = true;
        for (size_t j = 0; j < tagName.size(); ++j)
        {
            const char a = static_cast<char>(std::tolower(static_cast<unsigned char>(html[lt + 1 + j])));
            const char b = static_cast<char>(std::tolower(static_cast<unsigned char>(tagName[j])));
            if (a != b)
            {
                match = false;
                break;
            }
        }
        const size_t afterName = lt + 1 + tagName.size();
        const bool boundary = afterName < html.size() &&
                              (std::isspace(static_cast<unsigned char>(html[afterName])) || html[afterName] == '>' ||
                               html[afterName] == '/');
        if (!match || !boundary)
        {
            pos = lt + 1;
            continue;
        }

        size_t scan = afterName;
        char quote = '\0';
        while (scan < html.size())
        {
            const char ch = html[scan];
            if (quote != '\0')
            {
                if (ch == quote)
                    quote = '\0';
            }
            else if (ch == '"' || ch == '\'')
            {
                quote = ch;
            }
            else if (ch == '>')
            {
                outTagEnd = scan + 1;
                return lt;
            }
            ++scan;
        }
        return std::string_view::npos;
    }
    return std::string_view::npos;
}

size_t FindTagClose(std::string_view html, std::string_view tagName, size_t start, size_t& outCloseEnd)
{
    const std::string needle = "</" + std::string(tagName);
    size_t pos = start;
    while (pos < html.size())
    {
        const size_t hit = FindAsciiCaseInsensitive(html, needle, pos);
        if (hit == std::string_view::npos)
            return std::string_view::npos;
        size_t scan = hit + needle.size();
        while (scan < html.size() && std::isspace(static_cast<unsigned char>(html[scan])))
            ++scan;
        if (scan < html.size() && html[scan] == '>')
        {
            outCloseEnd = scan + 1;
            return hit;
        }
        pos = hit + 2;
    }
    return std::string_view::npos;
}

std::string StripTagBlocks(std::string_view html, std::string_view tagName)
{
    std::string out;
    out.reserve(html.size());
    size_t cursor = 0;
    while (cursor < html.size())
    {
        size_t openEnd = 0;
        const size_t openStart = FindTagOpen(html, tagName, cursor, openEnd);
        if (openStart == std::string_view::npos)
        {
            out.append(html.substr(cursor));
            break;
        }
        out.append(html.substr(cursor, openStart - cursor));
        size_t closeEnd = 0;
        const size_t closeStart = FindTagClose(html, tagName, openEnd, closeEnd);
        cursor = (closeStart == std::string_view::npos) ? openEnd : closeEnd;
    }
    return out;
}

std::string ExtractTagInnerHtml(std::string_view html, std::string_view tagName)
{
    size_t openEnd = 0;
    const size_t openStart = FindTagOpen(html, tagName, 0, openEnd);
    if (openStart == std::string_view::npos)
        return {};
    size_t closeEnd = 0;
    const size_t closeStart = FindTagClose(html, tagName, openEnd, closeEnd);
    if (closeStart == std::string_view::npos)
        return std::string(html.substr(openEnd));
    return std::string(html.substr(openEnd, closeStart - openEnd));
}

struct HtmlScriptTag
{
    std::string Type;
    std::string Src;
    std::string Body;
};

void ParseScriptAttributes(std::string_view attrText, std::string& outType, std::string& outSrc)
{
    size_t i = 0;
    const size_t n = attrText.size();
    while (i < n)
    {
        while (i < n && (std::isspace(static_cast<unsigned char>(attrText[i])) || attrText[i] == '/'))
            ++i;
        if (i >= n)
            break;
        const size_t nameStart = i;
        while (i < n && !std::isspace(static_cast<unsigned char>(attrText[i])) && attrText[i] != '=' &&
               attrText[i] != '/')
        {
            ++i;
        }
        std::string name(attrText.substr(nameStart, i - nameStart));
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        while (i < n && std::isspace(static_cast<unsigned char>(attrText[i])))
            ++i;
        std::string value;
        if (i < n && attrText[i] == '=')
        {
            ++i;
            while (i < n && std::isspace(static_cast<unsigned char>(attrText[i])))
                ++i;
            if (i < n && (attrText[i] == '"' || attrText[i] == '\''))
            {
                const char q = attrText[i++];
                const size_t vStart = i;
                while (i < n && attrText[i] != q)
                    ++i;
                value.assign(attrText.substr(vStart, i - vStart));
                if (i < n && attrText[i] == q)
                    ++i;
            }
            else
            {
                const size_t vStart = i;
                while (i < n && !std::isspace(static_cast<unsigned char>(attrText[i])))
                    ++i;
                value.assign(attrText.substr(vStart, i - vStart));
            }
        }
        if (name == "type")
            outType = std::move(value);
        else if (name == "src")
            outSrc = std::move(value);
    }
}

std::vector<HtmlScriptTag> ExtractHtmlScripts(std::string_view html)
{
    std::vector<HtmlScriptTag> scripts;
    size_t cursor = 0;
    while (cursor < html.size())
    {
        size_t openEnd = 0;
        const size_t openStart = FindTagOpen(html, "script", cursor, openEnd);
        if (openStart == std::string_view::npos)
            break;

        const std::string_view openTag = html.substr(openStart, openEnd - openStart);
        const bool selfClosing = openTag.size() >= 2 && openTag[openTag.size() - 2] == '/';
        const size_t attrStart = std::min(openStart + 7, openEnd - 1);
        const size_t attrEnd = selfClosing ? (openEnd - 2) : (openEnd - 1);

        HtmlScriptTag tag;
        if (attrEnd > attrStart)
            ParseScriptAttributes(html.substr(attrStart, attrEnd - attrStart), tag.Type, tag.Src);

        if (selfClosing)
        {
            cursor = openEnd;
        }
        else
        {
            size_t closeEnd = 0;
            const size_t closeStart = FindTagClose(html, "script", openEnd, closeEnd);
            if (closeStart == std::string_view::npos)
            {
                tag.Body.assign(html.substr(openEnd));
                cursor = html.size();
            }
            else
            {
                tag.Body.assign(html.substr(openEnd, closeStart - openEnd));
                cursor = closeEnd;
            }
        }
        scripts.push_back(std::move(tag));
    }
    return scripts;
}

std::string NormalizeTrimmedLower(std::string_view s)
{
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    std::string out(s.substr(a, b - a));
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::filesystem::path ResolveLocalScriptPath(std::filesystem::path path, bool isRaw)
{
    if (isRaw || std::filesystem::exists(path))
        return path.lexically_normal();

    if (path.extension().empty())
    {
        static constexpr const char* kExts[] = {".js", ".mjs", ".ts", ".mts"};
        for (const char* ext : kExts)
        {
            std::filesystem::path probe = path;
            probe += ext;
            if (std::filesystem::exists(probe))
                return probe.lexically_normal();
        }
        static constexpr const char* kIndexFiles[] = {"index.js", "index.mjs", "index.ts", "index.mts"};
        for (const char* idx : kIndexFiles)
        {
            std::filesystem::path probe = path / idx;
            if (std::filesystem::exists(probe))
                return probe.lexically_normal();
        }
    }
    return path.lexically_normal();
}

bool IsTsIdentStart(char c)
{
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalpha(u) || c == '_' || c == '$' || u >= 0x80u;
}

bool IsTsIdentPart(char c)
{
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '_' || c == '$' || u >= 0x80u;
}

std::string StripTypeScriptTypes(std::string_view src)
{
    std::string out;
    out.reserve(src.size());
    const size_t n = src.size();
    size_t i = 0;

    auto emitNewlinesInSpan = [&](size_t from, size_t to) {
        for (size_t k = from; k < to; ++k)
        {
            if (src[k] == '\n')
                out.push_back('\n');
        }
    };

    auto skipWsAndCommentsCopy = [&](bool copyOut) {
        while (i < n)
        {
            const char c = src[i];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            {
                if (copyOut || c == '\n')
                    out.push_back(c);
                ++i;
                continue;
            }
            if (c == '/' && i + 1 < n && src[i + 1] == '/')
            {
                const size_t start = i;
                i += 2;
                while (i < n && src[i] != '\n')
                    ++i;
                if (copyOut)
                    out.append(src.substr(start, i - start));
                continue;
            }
            if (c == '/' && i + 1 < n && src[i + 1] == '*')
            {
                const size_t start = i;
                i += 2;
                while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/'))
                    ++i;
                i = (i + 1 < n) ? (i + 2) : n;
                if (copyOut)
                    out.append(src.substr(start, i - start));
                else
                    emitNewlinesInSpan(start, i);
                continue;
            }
            break;
        }
    };

    auto skipString = [&](char quote, bool copyOut) {
        const size_t start = i++;
        while (i < n)
        {
            const char ch = src[i++];
            if (ch == '\\' && i < n)
            {
                ++i;
                continue;
            }
            if (ch == quote)
                break;
        }
        if (copyOut)
            out.append(src.substr(start, i - start));
        else
            emitNewlinesInSpan(start, i);
    };

    auto skipBalanced = [&](char openCh, char closeCh, bool copyNewlines) {
        int depth = 1;
        ++i;
        while (i < n && depth > 0)
        {
            const char ch = src[i];
            if (ch == '\'' || ch == '"' || ch == '`')
            {
                skipString(ch, false);
                continue;
            }
            if (ch == '/' && i + 1 < n && (src[i + 1] == '/' || src[i + 1] == '*'))
            {
                skipWsAndCommentsCopy(false);
                continue;
            }
            if (ch == openCh)
                ++depth;
            else if (ch == closeCh)
                --depth;
            if (copyNewlines && ch == '\n')
                out.push_back('\n');
            ++i;
        }
    };

    // Skips a TS type expression starting after `:`, `as`, etc., stopping before a terminator delimiter
    // at zero local angle/paren/brace/bracket depth.
    auto skipTypeAnnotation = [&](bool stopOnBrace, bool stopOnAssign, bool stopOnArrow, bool stopOnExprPunct) {
        int dParen = 0;
        int dBrace = 0;
        int dBrack = 0;
        int dAngle = 0;
        while (i < n)
        {
            const char ch = src[i];
            if (ch == '\n')
            {
                if (dParen == 0 && dBrace == 0 && dBrack == 0 && dAngle == 0)
                {
                    // Peek next non-space token: stop on statement end/start
                    size_t p = i + 1;
                    while (p < n && (src[p] == ' ' || src[p] == '\t'))
                        ++p;
                    if (p >= n || (src[p] != '|' && src[p] != '&'))
                        break;
                }
                out.push_back('\n');
                ++i;
                continue;
            }
            if (ch == '\'' || ch == '"' || ch == '`')
            {
                skipString(ch, false);
                continue;
            }
            if (ch == '/' && i + 1 < n && (src[i + 1] == '/' || src[i + 1] == '*'))
            {
                skipWsAndCommentsCopy(false);
                continue;
            }
            if (dParen == 0 && dBrace == 0 && dBrack == 0 && dAngle == 0)
            {
                if (ch == ',' || ch == ';' || ch == ')' || ch == ']')
                    break;
                if (stopOnBrace && ch == '{')
                    break;
                if (stopOnArrow && ch == '=' && i + 1 < n && src[i + 1] == '>')
                    break;
                if (stopOnAssign && ch == '=' && !(i + 1 < n && src[i + 1] == '>'))
                    break;
                if (stopOnExprPunct && (ch == '.' || ch == '?' || ch == ':' || ch == '+' || ch == '-' ||
                                        ch == '*' || ch == '/' || ch == '%' || ch == '!' || ch == '}'))
                    break;
            }
            if (ch == '(')
                ++dParen;
            else if (ch == ')' && dParen > 0)
                --dParen;
            else if (ch == '{')
                ++dBrace;
            else if (ch == '}' && dBrace > 0)
                --dBrace;
            else if (ch == '[')
                ++dBrack;
            else if (ch == ']' && dBrack > 0)
                --dBrack;
            else if (ch == '<')
                ++dAngle;
            else if (ch == '>' && !(i > 0 && src[i - 1] == '='))
            {
                if (dAngle > 0)
                    --dAngle;
                else if (stopOnExprPunct && dParen == 0 && dBrace == 0 && dBrack == 0)
                    break;
            }
            ++i;
        }
    };

    std::vector<char> ctxStack; // '(', '{', '[', '?'
    bool stmtBoundary = true;
    bool inImportOrExportHeader = false;
    bool inVarDecl = false;
    size_t varDeclDepth = 0;
    bool expectingIdentOrType = true;
    bool lastWasIdent = false;
    bool lastWasCloseParen = false;
    bool lastWasCloseDelim = false;
    bool classHeader = false;
    std::string lastIdent;

    while (i < n)
    {
        const char c = src[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
        {
            out.push_back(c);
            if (c == '\n')
            {
                if (inImportOrExportHeader && ctxStack.empty())
                    inImportOrExportHeader = false;
            }
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < n && (src[i + 1] == '/' || src[i + 1] == '*'))
        {
            skipWsAndCommentsCopy(true);
            continue;
        }
        if (c == '\'' || c == '"' || c == '`')
        {
            skipString(c, true);
            stmtBoundary = false;
            expectingIdentOrType = false;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = true;
            continue;
        }

        if (c == '(')
        {
            ctxStack.push_back('(');
            out.push_back(c);
            ++i;
            stmtBoundary = false;
            expectingIdentOrType = true;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = false;
            continue;
        }
        if (c == ')')
        {
            if (!ctxStack.empty() && ctxStack.back() == '?')
                ctxStack.pop_back();
            if (!ctxStack.empty() && ctxStack.back() == '(')
                ctxStack.pop_back();
            out.push_back(c);
            ++i;
            stmtBoundary = false;
            expectingIdentOrType = false;
            lastWasIdent = false;
            lastWasCloseParen = true;
            lastWasCloseDelim = true;
            continue;
        }
        if (c == '{')
        {
            ctxStack.push_back('{');
            out.push_back(c);
            ++i;
            stmtBoundary = true;
            classHeader = false;
            expectingIdentOrType = true;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = false;
            continue;
        }
        if (c == '}')
        {
            while (!ctxStack.empty() && ctxStack.back() == '?')
                ctxStack.pop_back();
            if (!ctxStack.empty() && ctxStack.back() == '{')
                ctxStack.pop_back();
            out.push_back(c);
            ++i;
            stmtBoundary = true;
            expectingIdentOrType = false;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = true;
            continue;
        }
        if (c == '[')
        {
            ctxStack.push_back('[');
            out.push_back(c);
            ++i;
            stmtBoundary = false;
            expectingIdentOrType = true;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = false;
            continue;
        }
        if (c == ']')
        {
            if (!ctxStack.empty() && ctxStack.back() == '[')
                ctxStack.pop_back();
            out.push_back(c);
            ++i;
            stmtBoundary = false;
            expectingIdentOrType = false;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = true;
            continue;
        }
        if (c == ';')
        {
            while (!ctxStack.empty() && ctxStack.back() == '?')
                ctxStack.pop_back();
            out.push_back(c);
            ++i;
            stmtBoundary = true;
            inImportOrExportHeader = false;
            inVarDecl = false;
            classHeader = false;
            expectingIdentOrType = true;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = false;
            continue;
        }
        if (c == ',')
        {
            if (!ctxStack.empty() && ctxStack.back() == '?')
                ctxStack.pop_back();
            out.push_back(c);
            ++i;
            stmtBoundary = false;
            expectingIdentOrType = true;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = false;
            continue;
        }
        if (c == '=')
        {
            out.push_back(c);
            ++i;
            if (i < n && src[i] == '>')
            {
                out.push_back('>');
                ++i;
            }
            else if (inVarDecl && ctxStack.size() == varDeclDepth)
            {
                inVarDecl = false;
            }
            stmtBoundary = false;
            expectingIdentOrType = true;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = false;
            continue;
        }

        // Optional param `?:` or ternary `?`
        if (c == '?')
        {
            size_t pk = i + 1;
            while (pk < n && (src[pk] == ' ' || src[pk] == '\t'))
                ++pk;
            const bool insideParam = !ctxStack.empty() && ctxStack.back() == '(';
            if (insideParam && pk < n && src[pk] == ':' && (lastWasIdent || lastWasCloseDelim))
            {
                // `param?: Type` -> strip `?` and `: Type`
                i = pk + 1;
                skipTypeAnnotation(/*stopOnBrace=*/true, /*stopOnAssign=*/true, /*stopOnArrow=*/true, false);
                continue;
            }
            ctxStack.push_back('?');
            out.push_back(c);
            ++i;
            stmtBoundary = false;
            expectingIdentOrType = true;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = false;
            continue;
        }

        // Colon `:` -> ternary, function return type, param type, or var type annotation
        if (c == ':')
        {
            if (!ctxStack.empty() && ctxStack.back() == '?')
            {
                ctxStack.pop_back();
                out.push_back(c);
                ++i;
                stmtBoundary = false;
                expectingIdentOrType = true;
                lastWasIdent = false;
                lastWasCloseParen = false;
                lastWasCloseDelim = false;
                continue;
            }
            if (lastWasCloseParen)
            {
                ++i;
                skipTypeAnnotation(/*stopOnBrace=*/true, /*stopOnAssign=*/false, /*stopOnArrow=*/true, false);
                lastWasIdent = false;
                lastWasCloseParen = false;
                continue;
            }
            const bool inParenParam = !ctxStack.empty() && ctxStack.back() == '(' && (lastWasIdent || lastWasCloseDelim);
            const bool inVarType = inVarDecl && ctxStack.size() == varDeclDepth && (lastWasIdent || lastWasCloseDelim);
            if (inParenParam || inVarType)
            {
                ++i;
                skipTypeAnnotation(/*stopOnBrace=*/false, /*stopOnAssign=*/true, /*stopOnArrow=*/false, false);
                lastWasIdent = false;
                continue;
            }
            out.push_back(c);
            ++i;
            stmtBoundary = false;
            expectingIdentOrType = true;
            lastWasIdent = false;
            lastWasCloseParen = false;
            lastWasCloseDelim = false;
            continue;
        }

        // Generic type arguments on calls / functions / classes: `<T, U>` before `(` or `{` when not `<` comparison
        if (c == '<' && (lastWasIdent || lastIdent == "new") && !expectingIdentOrType)
        {
            // Look ahead to check if balanced `<...>` is immediately followed by `(` or `{` or `extends`
            size_t scan = i + 1;
            int angle = 1;
            bool ok = true;
            while (scan < n && angle > 0)
            {
                const char sc = src[scan++];
                if (sc == '\n' || sc == ';' || sc == '{' || sc == '}')
                {
                    ok = false;
                    break;
                }
                if (sc == '<')
                    ++angle;
                else if (sc == '>')
                    --angle;
            }
            if (ok && angle == 0)
            {
                while (scan < n && (src[scan] == ' ' || src[scan] == '\t'))
                    ++scan;
                if (scan < n && (src[scan] == '(' || src[scan] == '{'))
                {
                    emitNewlinesInSpan(i, scan);
                    i = scan;
                    continue;
                }
            }
        }

        if (IsTsIdentStart(c))
        {
            const size_t idStart = i;
            while (i < n && IsTsIdentPart(src[i]))
                ++i;
            const std::string_view word = src.substr(idStart, i - idStart);

            if (stmtBoundary && (word == "import" || word == "export"))
            {
                size_t pk = i;
                while (pk < n && (src[pk] == ' ' || src[pk] == '\t'))
                    ++pk;
                if (pk + 4 <= n && src.substr(pk, 4) == "type" && (pk + 4 == n || !IsTsIdentPart(src[pk + 4])))
                {
                    size_t pk2 = pk + 4;
                    while (pk2 < n && (src[pk2] == ' ' || src[pk2] == '\t'))
                        ++pk2;
                    if (pk2 < n && (IsTsIdentStart(src[pk2]) || src[pk2] == '{' || src[pk2] == '*'))
                    {
                        i = pk2;
                        while (i < n && src[i] != ';')
                        {
                            if (src[i] == '\'' || src[i] == '"')
                                skipString(src[i], false);
                            else if (src[i] == '\n')
                            {
                                out.push_back('\n');
                                ++i;
                                if (word == "import")
                                    break;
                            }
                            else
                            {
                                ++i;
                            }
                        }
                        if (i < n && src[i] == ';')
                            ++i;
                        stmtBoundary = true;
                        continue;
                    }
                }
                inImportOrExportHeader = true;
            }
            else if (inImportOrExportHeader && !ctxStack.empty() && ctxStack.back() == '{' && word == "type")
            {
                size_t pk = i;
                while (pk < n && (src[pk] == ' ' || src[pk] == '\t'))
                    ++pk;
                if (pk < n && IsTsIdentStart(src[pk]))
                    continue;
            }
            else if (stmtBoundary && word == "interface")
            {
                while (i < n && src[i] != '{' && src[i] != ';')
                {
                    if (src[i] == '\n')
                        out.push_back('\n');
                    ++i;
                }
                if (i < n && src[i] == '{')
                    skipBalanced('{', '}', true);
                else if (i < n && src[i] == ';')
                    ++i;
                stmtBoundary = true;
                continue;
            }
            else if (stmtBoundary && word == "type")
            {
                size_t pk = i;
                while (pk < n && (src[pk] == ' ' || src[pk] == '\t'))
                    ++pk;
                if (pk < n && IsTsIdentStart(src[pk]))
                {
                    while (pk < n && IsTsIdentPart(src[pk]))
                        ++pk;
                    while (pk < n && (src[pk] == ' ' || src[pk] == '\t'))
                        ++pk;
                    if (pk < n && (src[pk] == '=' || src[pk] == '<'))
                    {
                        i = pk;
                        int dB = 0, dP = 0, dK = 0;
                        while (i < n)
                        {
                            const char ch = src[i];
                            if (ch == '\'' || ch == '"' || ch == '`')
                            {
                                skipString(ch, false);
                                continue;
                            }
                            if (dB == 0 && dP == 0 && dK == 0 && (ch == ';' || ch == '\n'))
                            {
                                if (ch == '\n')
                                    out.push_back('\n');
                                ++i;
                                if (ch == ';')
                                    break;
                                size_t next = i;
                                while (next < n && (src[next] == ' ' || src[next] == '\t'))
                                    ++next;
                                if (next < n && src[next] != '|' && src[next] != '&')
                                    break;
                                continue;
                            }
                            if (ch == '{')
                                ++dB;
                            else if (ch == '}' && dB > 0)
                                --dB;
                            else if (ch == '(')
                                ++dP;
                            else if (ch == ')' && dP > 0)
                                --dP;
                            else if (ch == '[')
                                ++dK;
                            else if (ch == ']' && dK > 0)
                                --dK;
                            if (ch == '\n')
                                out.push_back('\n');
                            ++i;
                        }
                        stmtBoundary = true;
                        continue;
                    }
                }
            }
            else if (word == "as" && !inImportOrExportHeader && (lastWasIdent || lastWasCloseDelim))
            {
                skipTypeAnnotation(/*stopOnBrace=*/true, /*stopOnAssign=*/true, /*stopOnArrow=*/true,
                                   /*stopOnExprPunct=*/true);
                continue;
            }
            else if (classHeader && word == "implements")
            {
                while (i < n && src[i] != '{')
                {
                    if (src[i] == '\n')
                        out.push_back('\n');
                    ++i;
                }
                continue;
            }
            else if ((stmtBoundary || (!ctxStack.empty() && ctxStack.back() == '{')) &&
                     (word == "public" || word == "private" || word == "protected" || word == "readonly"))
            {
                size_t pk = i;
                while (pk < n && (src[pk] == ' ' || src[pk] == '\t'))
                    ++pk;
                if (pk < n && IsTsIdentStart(src[pk]))
                    continue;
            }

            if (word == "class")
                classHeader = true;
            if (word == "let" || word == "const" || word == "var")
            {
                inVarDecl = true;
                varDeclDepth = ctxStack.size();
            }

            out.append(word);
            stmtBoundary = false;
            expectingIdentOrType = (word == "return" || word == "typeof" || word == "new" || word == "await" ||
                                    word == "const" || word == "let" || word == "var");
            lastWasIdent = true;
            lastWasCloseParen = false;
            lastWasCloseDelim = false;
            lastIdent = std::string(word);
            continue;
        }

        out.push_back(c);
        ++i;
        stmtBoundary = false;
        expectingIdentOrType = (c != '!' && c != '.');
        lastWasIdent = false;
        lastWasCloseParen = false;
        lastWasCloseDelim = false;
    }

    return out;
}

const char* BuildVirtualModuleSource(std::string_view virtualSpec)
{
    if (virtualSpec == "__lucia_three_wrapper__")
    {
        return "import * as _threeRaw from 'three/__raw__';\n"
               "export * from 'three/__raw__';\n"
               "class _FallbackWebGLRendererSync extends _threeRaw.WebGLRenderer {\n"
               "    render(scene, camera) {\n"
               "        if (scene && scene.isScene && typeof globalThis.__luciaSyncMirrorFromScene === 'function') {\n"
               "            globalThis.__luciaSyncMirrorFromScene(scene, camera);\n"
               "        }\n"
               "        return super.render(scene, camera);\n"
               "    }\n"
               "}\n"
               "export const WebGLRenderer = globalThis.__LuciaNativeWebGLRenderer || _FallbackWebGLRendererSync;\n";
    }
    if (virtualSpec == "__lucia_three_webgpu_real__")
    {
        return R"JS(
import * as _webgpuRaw from 'three/webgpu/__raw__';
import { enableBatching } from '@threert/three/batching';
export * from 'three/webgpu/__raw__';

class WebGPURenderer extends _webgpuRaw.WebGPURenderer {
    constructor(parameters) {
        super(parameters);
        if (this.drawingPipeline && this.drawingPipeline.constructor === _webgpuRaw.StandardDrawingPipeline)
            enableBatching(this);
    }
    dispose() {
        this.batching?.dispose();
        super.dispose();
    }
}
export { WebGPURenderer };
)JS"
               "const _WebGPURendererCtor = _webgpuRaw.WebGPURenderer;\n"
               "if (_WebGPURendererCtor && _WebGPURendererCtor.prototype && !_WebGPURendererCtor.prototype.__luciaMirrorWrapped) {\n"
               "    _WebGPURendererCtor.prototype.__luciaMirrorWrapped = true;\n"
               "    const _origRender = _WebGPURendererCtor.prototype.render;\n"
               "    const _origRenderAsync = _WebGPURendererCtor.prototype.renderAsync;\n"
               "    if (typeof _origRender === 'function') {\n"
               "        _WebGPURendererCtor.prototype.render = function(scene, camera) {\n"
               "            if (scene && scene.isScene && typeof globalThis.__luciaSyncMirrorFromScene === 'function') {\n"
               "                globalThis.__luciaSyncMirrorFromScene(scene, camera);\n"
               "            }\n"
               "            return _origRender.call(this, scene, camera);\n"
               "        };\n"
               "    }\n"
               "    if (typeof _origRenderAsync === 'function') {\n"
               "        _WebGPURendererCtor.prototype.renderAsync = function(scene, camera) {\n"
               "            if (scene && scene.isScene && typeof globalThis.__luciaSyncMirrorFromScene === 'function') {\n"
               "                globalThis.__luciaSyncMirrorFromScene(scene, camera);\n"
               "            }\n"
               "            return _origRenderAsync.call(this, scene, camera);\n"
               "        };\n"
               "    }\n"
               "}\n";
    }
    if (virtualSpec == "__lucia_three_webgpu__")
    {
        return R"JS(
import * as THREE from 'three';
export * from 'three';

function _resolveNodeColor(node) {
    if (!node || typeof node !== 'object') return undefined;
    if (node._color !== undefined) return node._color;
    if (node.value !== undefined && (typeof node.value === 'number' || typeof node.value === 'string' || node.value.isColor)) {
        return node.value;
    }
    return undefined;
}

export class WebGPURenderer extends THREE.WebGLRenderer {
    constructor(params = {}) {
        super(params);
        this.isWebGPURenderer = true;
    }
    async init() {
        return this;
    }
    renderAsync(scene, camera) {
        this.render(scene, camera);
        return Promise.resolve();
    }
    setAnimationLoopAsync(cb) {
        this.setAnimationLoop(cb);
        return Promise.resolve();
    }
}

export class NodeMaterial extends THREE.MeshBasicMaterial {
    constructor(params = {}) {
        const mapped = { ...params };
        const c = _resolveNodeColor(params.colorNode);
        if (c !== undefined && mapped.color === undefined) mapped.color = c;
        super(mapped);
        this.isNodeMaterial = true;
        this.colorNode = params.colorNode || null;
        this.opacityNode = params.opacityNode || null;
        this.positionNode = params.positionNode || null;
    }
}

export class MeshBasicNodeMaterial extends NodeMaterial {}

export class MeshStandardNodeMaterial extends THREE.MeshStandardMaterial {
    constructor(params = {}) {
        const mapped = { ...params };
        const c = _resolveNodeColor(params.colorNode);
        if (c !== undefined && mapped.color === undefined) mapped.color = c;
        const em = _resolveNodeColor(params.emissiveNode);
        if (em !== undefined && mapped.emissive === undefined) mapped.emissive = em;
        super(mapped);
        this.isMeshStandardNodeMaterial = true;
        this.colorNode = params.colorNode || null;
        this.roughnessNode = params.roughnessNode || null;
        this.metalnessNode = params.metalnessNode || null;
        this.emissiveNode = params.emissiveNode || null;
        this.opacityNode = params.opacityNode || null;
        this.positionNode = params.positionNode || null;
    }
}

export class MeshPhysicalNodeMaterial extends THREE.MeshPhysicalMaterial {
    constructor(params = {}) {
        const mapped = { ...params };
        const c = _resolveNodeColor(params.colorNode);
        if (c !== undefined && mapped.color === undefined) mapped.color = c;
        super(mapped);
        this.isMeshPhysicalNodeMaterial = true;
        this.colorNode = params.colorNode || null;
    }
}
)JS";
    }
    if (virtualSpec == "__lucia_threert_three__")
    {
        return R"JS(
export * from 'three/webgpu';
export {
    PathTracedRenderer,
    PathTracingRenderer,
    ThreeRTSkyAtmosphere,
    ThreeRTVolume,
    PMREMGenerator,
    attachMaterialFunction,
} from '@threert/three/path';
)JS";
    }
    if (virtualSpec == "__lucia_threert_batch_pipeline__")
        return reinterpret_cast<const char*>(kThreeRTBatchingText);
    if (virtualSpec == "__lucia_threert_no_pipeline__")
        return "export const Batching = null;";
    if (virtualSpec == "__lucia_threert_batching__")
    {
        return R"JS(
import { Batching as DrawingPipeline } from '@threert/three/batching/__raw__';

export class Batching extends (DrawingPipeline || class {}) {
    constructor(renderer, options = {}) {
        const current = renderer?.batching;
        if (globalThis.__LuciaNativeWebGLRenderer && renderer instanceof globalThis.__LuciaNativeWebGLRenderer) {
            if (options.min !== undefined) current.options.min = options.min;
            current.enabled = true;
            return current;
        }
        if (!DrawingPipeline || !renderer?.drawingPipeline)
            throw new TypeError('Automatic batching requires a WebGPU or native WebGL renderer.');

        // Reuse the startup pipeline. When options change, release its caches
        // and restore its predecessor before attaching the new pipeline.
        if (current instanceof Batching) {
            if (current === renderer.drawingPipeline &&
                Object.keys(options).every(key => options[key] === current.options[key])) {
                current.enabled = true;
                return current;
            }
            current.dispose();
        }
        super(renderer, options);
        renderer.batching = this;
    }
    dispose() {
        if (this.renderer?.batching !== this) return;
        this.renderer.batching = null;
        this.enabled = false;
        super.dispose();
    }
}
export function enableBatching(renderer, options) {
    return new Batching(renderer, options);
}
)JS";
    }
    if (virtualSpec == "__lucia_threert_three_path__")
    {
        return R"JS(
import * as THREE from 'three';

const EQUIRECT_SOURCE_KEY = '__luciaEquirectSource';

export class ThreeRTSkyAtmosphere extends THREE.Object3D {
    constructor(options = {}) {
        super();
        this.isThreeRTSkyAtmosphere = true;
        const dir = options.sunDirection || options.sunDir || [0.4, 0.8, 0.3];
        this.sunDirection = Array.isArray(dir) ? dir.slice(0, 3) : [dir.x ?? 0.4, dir.y ?? 0.8, dir.z ?? 0.3];
        this.rayleighScale = options.rayleighScale ?? 1.0;
        this.mieScale = options.mieScale ?? 1.0;
        this.skyLightIntensity = options.skyLightIntensity ?? options.intensity ?? 1.0;
        this.groundAlbedo = options.groundAlbedo ?? [0.1, 0.1, 0.1];
    }
}

export class ThreeRTVolume extends THREE.Object3D {
    constructor(options = {}) {
        super();
        this.isThreeRTVolume = true;
        this.density = options.density ?? 0.05;
        this.color = options.color ?? [1, 1, 1];
        this.bounds = options.bounds ?? [10, 10, 10];
    }
}

export class PMREMGenerator {
    constructor(_renderer) {}
    compileEquirectangularShader() {}
    compileCubemapShader() {}
    fromEquirectangular(equirectangular) {
        const rt = new THREE.WebGLRenderTarget(16, 16);
        rt.texture.name = (equirectangular && equirectangular.name) || 'pmrem_equirect';
        rt.texture.mapping = THREE.EquirectangularReflectionMapping;
        if (equirectangular) rt.texture.userData[EQUIRECT_SOURCE_KEY] = equirectangular;
        return rt;
    }
    fromScene(_scene, _sigma = 0, _near = 0.1, _far = 100, options = {}) {
        const h = Math.max(32, Math.min(256, options.size || 64));
        const rt = new THREE.WebGLRenderTarget(h * 2, h);
        rt.texture.mapping = THREE.EquirectangularReflectionMapping;
        return rt;
    }
    dispose() {}
}

export function attachMaterialFunction(material, spec = {}) {
    if (material && material.userData) {
        material.userData.threeRtMaterialFunction = spec;
    }
    return material;
}

export class PathTracedRenderer extends THREE.WebGLRenderer {
    constructor(params = {}) {
        super(params);
        this.isPathTracedRenderer = true;
        this._renderingReq = {
            quality: params.quality ?? 'auto',
            reconstruction: params.reconstruction ?? 'auto',
            frameGeneration: params.frameGeneration ?? 'off',
            latency: params.latency ?? 'auto',
        };
        const ptOpts = {
            enabled: params.rayTracing !== false,
            maxBounces: params.maxBounces ?? 4,
            samplesPerPixel: params.samplesPerPixel ?? 1,
            accumulate: params.accumulate !== false,
            denoise: params.denoise !== false,
            denoiseStrength: params.denoiseStrength ?? 1.0,
            denoiseIterations: params.denoiseIterations ?? 3,
            exposure: params.exposure ?? 1.0,
            skyIntensity: params.skyIntensity ?? 1.0,
            radianceClamp: params.radianceClamp ?? 32.0,
            aperture: params.aperture ?? 0.0,
            focusDistance: params.focusDistance ?? 10.0,
        };
        if (typeof globalThis.__luciaGlSetPathTracing === 'function') {
            this.setPathTracing(ptOpts);
        }
    }
    async init() {
        return this;
    }
    renderAsync(scene, camera) {
        this.render(scene, camera);
        return Promise.resolve();
    }
    setAnimationLoopAsync(cb) {
        this.setAnimationLoop(cb);
        return Promise.resolve();
    }
    setRayTracingEnabled(enabled) {
        this.setPathTracing({ enabled: Boolean(enabled) });
    }
    isRayTracingEnabled() {
        const stats = this.getPathTracingStats();
        return Boolean(stats && stats.enabled);
    }
    setDepthOfField(aperture = 0.0, focusDistance = 10.0) {
        this.setPathTracing({
            aperture: Math.max(0.0, Number(aperture) || 0.0),
            focusDistance: Math.max(0.05, Number(focusDistance) || 10.0),
        });
    }
    resetAccumulation() {
        if (typeof globalThis.__luciaGlSetPathTracing === 'function') {
            const stats = this.getPathTracingStats() || {};
            this.setPathTracing({ accumulate: false });
            this.setPathTracing({ accumulate: stats.accumulate !== false });
        }
    }
    setRendering(req = {}) {
        if (req.quality !== undefined) this._renderingReq.quality = req.quality;
        if (req.reconstruction !== undefined) {
            this._renderingReq.reconstruction = req.reconstruction;
            const disableDenoise = req.reconstruction === 'off';
            this.setPathTracing({ denoise: !disableDenoise });
        }
        if (req.frameGeneration !== undefined) this._renderingReq.frameGeneration = req.frameGeneration;
        if (req.latency !== undefined) this._renderingReq.latency = req.latency;
    }
    getRenderingStatus() {
        const stats = this.getPathTracingStats() || {};
        const denoiseActive = stats.denoise !== false;
        const activeRecon = denoiseActive ? (stats.activeReconstruction || 'builtin') : 'off';
        return {
            quality: {
                requested: String(this._renderingReq.quality),
                scale: typeof this._renderingReq.quality === 'number' ? this._renderingReq.quality : 1.0,
                dynamic: this._renderingReq.quality === 'auto',
            },
            reconstruction: {
                requested: Array.isArray(this._renderingReq.reconstruction)
                    ? this._renderingReq.reconstruction.join(',')
                    : String(this._renderingReq.reconstruction),
                active: stats.supported ? activeRecon : null,
                denoise: denoiseActive ? 'builtin' : 'none',
                upscale: 'none',
                fallback: null,
                skipped: [],
            },
            frameGeneration: {
                requested: this._renderingReq.frameGeneration,
                active: 'off',
                method: null,
                fallback: null,
                detail: null,
            },
            latency: {
                requested: this._renderingReq.latency,
                active: this._renderingReq.latency === 'on' ? 'on' : 'off',
                framesInFlight: 2,
            },
        };
    }
}

export const PathTracingRenderer = PathTracedRenderer;
)JS";
    }
    if (virtualSpec == "__lucia_threert_three_hybrid__")
    {
        return R"JS(
export const renderScales = { ultra: 1.0, high: 0.85, balanced: 0.67, performance: 0.5 };

export function rayTracingOptions(overrides = {}) {
    const diagRaw = overrides.diagnostics !== undefined ? String(overrides.diagnostics) : 'off';
    const diagnostics = (diagRaw === 'coverage' || diagRaw === 'normals' || diagRaw === 'albedo') ? diagRaw : 'off';
    const budget = overrides.budget === 'max' ? 'max' : 'steady';
    return {
        enabled: true,
        maxBounces: 4,
        samplesPerPixel: 1,
        denoise: true,
        denoiseStrength: 1.0,
        denoiseIterations: 3,
        quality: 'high',
        diagnostics,
        budget,
        ...overrides,
        diagnostics,
        budget,
    };
}

export class HybridViews {
    constructor() { this._views = new Set(); }
    add(v) { this._views.add(v); }
    delete(v) { this._views.delete(v); }
    has(v) { return this._views.has(v); }
}

export function isRayTracingView(target) {
    const ud = target && target.texture && target.texture.userData;
    return Boolean(ud && (ud.threeRTMainView === true || ud.luciaRayTracingView === true));
}

function diagnosticModeId(mode) {
    if (mode === 'coverage') return 1;
    if (mode === 'normals') return 2;
    if (mode === 'albedo') return 3;
    return 0;
}

export function enableHybridRayTracing(renderer, options = {}) {
    const cfg = rayTracingOptions(options);
    let currentEnabled = Boolean(cfg.enabled);
    let currentDiagnostics = cfg.diagnostics;

    const hasPathTracingApi = Boolean(renderer && typeof renderer.setPathTracing === 'function');
    const buildStatus = (enabled) => {
        const stats = (renderer && typeof renderer.getPathTracingStats === 'function')
            ? (renderer.getPathTracingStats() || {})
            : { supported: false };
        const hardwareRayQuery = Boolean(stats.hardwareRayQuery ?? stats.supported);
        const available = Boolean(stats.supported && hasPathTracingApi);
        const active = Boolean(enabled && available);
        let rasterReason;
        if (!hasPathTracingApi) rasterReason = 'unsupported-renderer';
        else if (!enabled) rasterReason = 'disabled';
        else if (!available) rasterReason = 'hardware';
        return {
            type: 'rayTracing',
            enabled: active,
            active,
            available,
            hardwareRayQuery,
            reason: available ? undefined : rasterReason,
            rasterReason,
            radianceCacheReason: active ? 'builtin-path-trace' : 'inactive',
            reflectionGuideReason: active ? (currentDiagnostics === 'off' ? 'active' : 'diagnostic-override') : 'inactive',
            reflectionInput: active ? 'hardware-ray-query' : 'raster',
            diagnostics: currentDiagnostics,
            budget: cfg.budget,
            compactedBlasCount: Number(stats.compactedBlasCount || 0),
            inPlaceRefitCount: Number(stats.inPlaceRefitCount || 0),
            incrementalVertexUploadCount: Number(stats.incrementalVertexUploadCount || 0),
            accumulatedSamples: Number(stats.samples || 0),
        };
    };

    const apply = (enabled, diagnostics = currentDiagnostics) => {
        currentEnabled = Boolean(enabled);
        const diagRaw = String(diagnostics || 'off');
        currentDiagnostics = (diagRaw === 'coverage' || diagRaw === 'normals' || diagRaw === 'albedo') ? diagRaw : 'off';
        if (hasPathTracingApi) {
            renderer.setPathTracing({
                enabled: currentEnabled,
                maxBounces: cfg.maxBounces,
                samplesPerPixel: cfg.samplesPerPixel,
                denoise: currentDiagnostics === 'off' ? cfg.denoise : false,
                denoiseStrength: cfg.denoiseStrength,
                denoiseIterations: cfg.denoiseIterations,
                diagnosticMode: diagnosticModeId(currentDiagnostics),
                diagnostics: currentDiagnostics,
            });
        }
        const status = buildStatus(currentEnabled);
        if (typeof options.onStatus === 'function') options.onStatus(status);
        return status;
    };

    apply(currentEnabled, currentDiagnostics);
    return {
        setEnabled: (enabled) => apply(enabled, currentDiagnostics),
        setDiagnostics: (mode) => apply(currentEnabled, mode),
        getStatus: () => buildStatus(currentEnabled),
        getStats: () => (renderer && typeof renderer.getPathTracingStats === 'function' ? renderer.getPathTracingStats() : null),
        dispose: () => apply(false, 'off'),
    };
}
)JS";
    }
    if (virtualSpec == "__lucia_three_tsl__")
    {
        return R"JS(
import * as THREE from 'three';

function makeNode(extra = {}) {
    const node = {
        isNode: true,
        ...extra,
        toVar() { return node; },
        add(v) { return makeNode({ op: 'add', args: [node, v] }); },
        sub(v) { return makeNode({ op: 'sub', args: [node, v] }); },
        mul(v) { return makeNode({ op: 'mul', args: [node, v] }); },
        div(v) { return makeNode({ op: 'div', args: [node, v] }); },
        mix(b, t) { return makeNode({ op: 'mix', args: [node, b, t] }); },
        clamp(a = 0, b = 1) { return makeNode({ op: 'clamp', args: [node, a, b] }); },
        saturate() { return makeNode({ op: 'saturate', args: [node] }); },
        oneMinus() { return makeNode({ op: 'oneMinus', args: [node] }); },
        negate() { return makeNode({ op: 'negate', args: [node] }); },
        pow(e) { return makeNode({ op: 'pow', args: [node, e] }); },
        sin() { return makeNode({ op: 'sin', args: [node] }); },
        cos() { return makeNode({ op: 'cos', args: [node] }); },
        abs() { return makeNode({ op: 'abs', args: [node] }); },
        normalize() { return makeNode({ op: 'normalize', args: [node] }); },
        length() { return makeNode({ op: 'length', args: [node] }); },
        dot(b) { return makeNode({ op: 'dot', args: [node, b] }); },
        cross(b) { return makeNode({ op: 'cross', args: [node, b] }); },
        get xyz() { return makeNode({ swizzle: 'xyz', parent: node }); },
        get rgb() { return makeNode({ swizzle: 'rgb', parent: node }); },
        get x() { return makeNode({ swizzle: 'x', parent: node }); },
        get y() { return makeNode({ swizzle: 'y', parent: node }); },
        get z() { return makeNode({ swizzle: 'z', parent: node }); },
        get w() { return makeNode({ swizzle: 'w', parent: node }); },
    };
    return node;
}

export const Fn = (fn) => (...args) => makeNode({ fn, args });
export const color = (c = 0xffffff, g, b) => {
    const col = (g !== undefined && b !== undefined) ? new THREE.Color(c, g, b) : new THREE.Color(c);
    return makeNode({ kind: 'color', _color: col.getHex(), value: col });
};
export const float = (v = 0) => makeNode({ kind: 'float', value: Number(v) || 0 });
export const int = (v = 0) => makeNode({ kind: 'int', value: v | 0 });
export const uint = (v = 0) => makeNode({ kind: 'uint', value: v >>> 0 });
export const bool = (v = false) => makeNode({ kind: 'bool', value: Boolean(v) });
export const vec2 = (x = 0, y = x) => makeNode({ kind: 'vec2', value: new THREE.Vector2(x, y) });
export const vec3 = (x = 0, y = x, z = x) => makeNode({ kind: 'vec3', value: new THREE.Vector3(x, y, z) });
export const vec4 = (x = 0, y = x, z = x, w = x) => makeNode({ kind: 'vec4', value: new THREE.Vector4(x, y, z, w) });
export const mat2 = () => makeNode({ kind: 'mat2' });
export const mat3 = () => makeNode({ kind: 'mat3', value: new THREE.Matrix3() });
export const mat4 = () => makeNode({ kind: 'mat4', value: new THREE.Matrix4() });
export const uniform = (v) => makeNode({ kind: 'uniform', value: v });
export const attribute = (name, type = 'vec3') => makeNode({ kind: 'attribute', name, type });
export const varying = (node) => makeNode({ kind: 'varying', node });
export const texture = (tex, uvNode) => makeNode({ kind: 'texture', texture: tex, uvNode });
export const uv = (idx = 0) => makeNode({ kind: 'uv', idx });
export const time = makeNode({ kind: 'time', value: 0 });
export const frameId = makeNode({ kind: 'frameId', value: 0 });
export const positionLocal = makeNode({ kind: 'positionLocal' });
export const positionWorld = makeNode({ kind: 'positionWorld' });
export const positionView = makeNode({ kind: 'positionView' });
export const normalLocal = makeNode({ kind: 'normalLocal' });
export const normalWorld = makeNode({ kind: 'normalWorld' });
export const normalView = makeNode({ kind: 'normalView' });
export const cameraPosition = makeNode({ kind: 'cameraPosition' });
export const screenUV = makeNode({ kind: 'screenUV' });
export const viewportCoordinate = makeNode({ kind: 'viewportCoordinate' });
export const sin = (a) => makeNode({ op: 'sin', args: [a] });
export const cos = (a) => makeNode({ op: 'cos', args: [a] });
export const tan = (a) => makeNode({ op: 'tan', args: [a] });
export const abs = (a) => makeNode({ op: 'abs', args: [a] });
export const floor = (a) => makeNode({ op: 'floor', args: [a] });
export const ceil = (a) => makeNode({ op: 'ceil', args: [a] });
export const fract = (a) => makeNode({ op: 'fract', args: [a] });
export const mod = (a, b) => makeNode({ op: 'mod', args: [a, b] });
export const min = (a, b) => makeNode({ op: 'min', args: [a, b] });
export const max = (a, b) => makeNode({ op: 'max', args: [a, b] });
export const mix = (a, b, t) => makeNode({ op: 'mix', args: [a, b, t] });
export const clamp = (x, a, b) => makeNode({ op: 'clamp', args: [x, a, b] });
export const smoothstep = (a, b, x) => makeNode({ op: 'smoothstep', args: [a, b, x] });
export const step = (edge, x) => makeNode({ op: 'step', args: [edge, x] });
export const pow = (a, b) => makeNode({ op: 'pow', args: [a, b] });
export const sqrt = (a) => makeNode({ op: 'sqrt', args: [a] });
export const exp = (a) => makeNode({ op: 'exp', args: [a] });
export const log = (a) => makeNode({ op: 'log', args: [a] });
export const dot = (a, b) => makeNode({ op: 'dot', args: [a, b] });
export const cross = (a, b) => makeNode({ op: 'cross', args: [a, b] });
export const normalize = (a) => makeNode({ op: 'normalize', args: [a] });
export const length = (a) => makeNode({ op: 'length', args: [a] });
export const distance = (a, b) => makeNode({ op: 'distance', args: [a, b] });
export const reflect = (i, n) => makeNode({ op: 'reflect', args: [i, n] });
export const refract = (i, n, eta) => makeNode({ op: 'refract', args: [i, n, eta] });
export const add = (a, b) => makeNode({ op: 'add', args: [a, b] });
export const sub = (a, b) => makeNode({ op: 'sub', args: [a, b] });
export const mul = (a, b) => makeNode({ op: 'mul', args: [a, b] });
export const div = (a, b) => makeNode({ op: 'div', args: [a, b] });
export const negate = (a) => makeNode({ op: 'negate', args: [a] });
export const oneMinus = (a) => makeNode({ op: 'oneMinus', args: [a] });
export const saturate = (a) => makeNode({ op: 'saturate', args: [a] });
export const pass = (scene, camera) => makeNode({ kind: 'pass', scene, camera, getTextureNode: (n) => makeNode({ kind: 'passTex', name: n }) });
export const mrt = (outputs = {}) => makeNode({ kind: 'mrt', outputs });
export const output = makeNode({ kind: 'output' });
export const emissive = makeNode({ kind: 'emissive' });
export const velocity = makeNode({ kind: 'velocity' });
export const motionBlur = (input, vel) => makeNode({ kind: 'motionBlur', input, vel });
)JS";
    }
    if (virtualSpec == "__lucia_threert_scene__")
    {
        return R"JS(
import * as THREE from 'three/webgpu';

export function getCanvas() {
    if (globalThis.__threertGpuCanvas) return globalThis.__threertGpuCanvas;
    const c = document.createElement('canvas');
    globalThis.__threertGpuCanvas = c;
    return c;
}

export async function createRenderer(options = {}) {
    const canvas = options.canvas || getCanvas();
    const renderer = new THREE.WebGPURenderer({ antialias: true, ...options, canvas });
    await renderer.init();
    const w = canvas.width || globalThis.innerWidth || 1280;
    const h = canvas.height || globalThis.innerHeight || 720;
    renderer.setSize(w, h, false);
    return renderer;
}

export function createScene() {
    return new THREE.Scene();
}

export async function setupScene(options = {}) {
    const canvas = options.canvas || getCanvas();
    const renderer = await createRenderer({ ...options, canvas });
    const scene = new THREE.Scene();
    const w = canvas.width || globalThis.innerWidth || 1280;
    const h = Math.max(1, canvas.height || globalThis.innerHeight || 720);
    const camera = new THREE.PerspectiveCamera(options.fov || 60, w / h, options.near || 0.1, options.far || 2000);
    return { canvas, renderer, scene, camera };
}

export async function runScene(onSetup, options = {}) {
    const ctx = await setupScene(options);
    if (typeof onSetup === 'function') {
        await onSetup(ctx);
    }
    return ctx;
}

export default { getCanvas, createRenderer, createScene, setupScene, runScene };
)JS";
    }
    return nullptr;
}

#ifdef GE_THREEJS_USE_JSC

bool IsJsIdentStart(char c)
{
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalpha(u) || c == '_' || c == '$' || u >= 0x80u;
}

bool IsJsIdentPart(char c)
{
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '_' || c == '$' || u >= 0x80u;
}

// Advances past whitespace and JS comments. Tracks newlines seen if requested.
void SkipWsAndComments(std::string_view s, size_t& pos, size_t* newlineCount = nullptr, bool stopAtNewline = false)
{
    const size_t n = s.size();
    while (pos < n)
    {
        const char c = s[pos];
        if (c == '\n')
        {
            if (stopAtNewline)
                return;
            if (newlineCount)
                ++(*newlineCount);
            ++pos;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f')
        {
            ++pos;
            continue;
        }
        if (c == '/' && pos + 1 < n)
        {
            if (s[pos + 1] == '/')
            {
                pos += 2;
                while (pos < n && s[pos] != '\n')
                    ++pos;
                continue;
            }
            if (s[pos + 1] == '*')
            {
                const size_t startPos = pos;
                bool hasNl = false;
                pos += 2;
                while (pos + 1 < n && !(s[pos] == '*' && s[pos + 1] == '/'))
                {
                    if (s[pos] == '\n')
                    {
                        hasNl = true;
                        if (newlineCount)
                            ++(*newlineCount);
                    }
                    ++pos;
                }
                pos = (pos + 1 < n) ? (pos + 2) : n;
                if (stopAtNewline && hasNl)
                {
                    pos = startPos;
                    return;
                }
                continue;
            }
        }
        break;
    }
}

std::string ParseStringLiteralValue(std::string_view s, size_t& pos, size_t* newlineCount = nullptr)
{
    if (pos >= s.size() || (s[pos] != '\'' && s[pos] != '"'))
        return {};
    const char quote = s[pos++];
    std::string out;
    while (pos < s.size())
    {
        const char c = s[pos++];
        if (c == quote)
            return out;
        if (c == '\\' && pos < s.size())
        {
            const char esc = s[pos++];
            if (esc == '\n')
            {
                if (newlineCount)
                    ++(*newlineCount);
                continue;
            }
            if (esc == 'n')
                out.push_back('\n');
            else if (esc == 'r')
                out.push_back('\r');
            else if (esc == 't')
                out.push_back('\t');
            else
                out.push_back(esc);
            continue;
        }
        if (c == '\n' && newlineCount)
            ++(*newlineCount);
        out.push_back(c);
    }
    return out;
}

std::string ReadIdent(std::string_view s, size_t& pos)
{
    if (pos >= s.size() || !IsJsIdentStart(s[pos]))
        return {};
    const size_t start = pos++;
    while (pos < s.size() && IsJsIdentPart(s[pos]))
        ++pos;
    return std::string(s.substr(start, pos - start));
}

bool KeywordFollowsRegex(std::string_view kw)
{
    return kw == "return" || kw == "throw" || kw == "case" || kw == "typeof" || kw == "void" || kw == "delete" ||
           kw == "await" || kw == "yield" || kw == "else" || kw == "do" || kw == "in" || kw == "instanceof" ||
           kw == "new" || kw == "export" || kw == "default" || kw == "of";
}

// Skips string / comment / regex literal at `pos` (does not skip template literal, handled via template stack).
bool TrySkipNonCodeToken(std::string_view s, size_t& pos, std::string& out, bool expectRegex, bool& outWasComment)
{
    outWasComment = false;
    const size_t n = s.size();
    const char c = s[pos];
    if (c == '\'' || c == '"')
    {
        const size_t start = pos++;
        while (pos < n)
        {
            const char sc = s[pos++];
            if (sc == c)
                break;
            if (sc == '\\' && pos < n)
                ++pos;
        }
        out.append(s.substr(start, pos - start));
        return true;
    }
    if (c == '/' && pos + 1 < n)
    {
        if (s[pos + 1] == '/')
        {
            outWasComment = true;
            const size_t start = pos;
            pos += 2;
            while (pos < n && s[pos] != '\n')
                ++pos;
            out.append(s.substr(start, pos - start));
            return true;
        }
        if (s[pos + 1] == '*')
        {
            outWasComment = true;
            const size_t start = pos;
            pos += 2;
            while (pos + 1 < n && !(s[pos] == '*' && s[pos + 1] == '/'))
                ++pos;
            pos = (pos + 1 < n) ? (pos + 2) : n;
            out.append(s.substr(start, pos - start));
            return true;
        }
        if (expectRegex)
        {
            const size_t start = pos++;
            bool inClass = false;
            while (pos < n)
            {
                const char rc = s[pos++];
                if (rc == '\\' && pos < n)
                {
                    ++pos;
                    continue;
                }
                if (rc == '[')
                    inClass = true;
                else if (rc == ']')
                    inClass = false;
                else if (rc == '/' && !inClass)
                    break;
                else if (rc == '\n')
                    break;
            }
            while (pos < n && std::isalpha(static_cast<unsigned char>(s[pos])))
                ++pos;
            out.append(s.substr(start, pos - start));
            return true;
        }
    }
    return false;
}

std::string ConvertExportSpecifiersToAssignments(std::string_view listText)
{
    std::ostringstream oss;
    size_t p = 0;
    while (p < listText.size())
    {
        SkipWsAndComments(listText, p);
        if (p >= listText.size())
            break;
        if (listText[p] == ',')
        {
            ++p;
            continue;
        }
        std::string localName;
        if (listText[p] == '\'' || listText[p] == '"')
            localName = ParseStringLiteralValue(listText, p);
        else
            localName = ReadIdent(listText, p);
        if (localName.empty())
            break;

        SkipWsAndComments(listText, p);
        std::string exportName = localName;
        if (p + 2 <= listText.size() && listText.substr(p, 2) == "as" &&
            (p + 2 == listText.size() || !IsJsIdentPart(listText[p + 2])))
        {
            p += 2;
            SkipWsAndComments(listText, p);
            if (p < listText.size() && (listText[p] == '\'' || listText[p] == '"'))
                exportName = ParseStringLiteralValue(listText, p);
            else
                exportName = ReadIdent(listText, p);
        }
        if (!exportName.empty())
            oss << "__luciaDef(__exports," << nlohmann::json(exportName).dump() << ",()=>" << localName << ");";
        SkipWsAndComments(listText, p);
        if (p < listText.size() && listText[p] == ',')
            ++p;
    }
    return oss.str();
}

std::string ConvertReexportSpecifiers(std::string_view listText, std::string_view srcObj)
{
    std::ostringstream oss;
    size_t p = 0;
    while (p < listText.size())
    {
        SkipWsAndComments(listText, p);
        if (p >= listText.size())
            break;
        if (listText[p] == ',')
        {
            ++p;
            continue;
        }
        std::string localName;
        if (listText[p] == '\'' || listText[p] == '"')
            localName = ParseStringLiteralValue(listText, p);
        else
            localName = ReadIdent(listText, p);
        if (localName.empty())
            break;

        SkipWsAndComments(listText, p);
        std::string exportName = localName;
        if (p + 2 <= listText.size() && listText.substr(p, 2) == "as" &&
            (p + 2 == listText.size() || !IsJsIdentPart(listText[p + 2])))
        {
            p += 2;
            SkipWsAndComments(listText, p);
            if (p < listText.size() && (listText[p] == '\'' || listText[p] == '"'))
                exportName = ParseStringLiteralValue(listText, p);
            else
                exportName = ReadIdent(listText, p);
        }
        if (!exportName.empty())
        {
            oss << "__luciaDef(__exports," << nlohmann::json(exportName).dump() << ",()=>" << srcObj << "["
                << nlohmann::json(localName).dump() << "]);";
        }
        SkipWsAndComments(listText, p);
        if (p < listText.size() && listText[p] == ',')
            ++p;
    }
    return oss.str();
}

std::string ConvertNamedImportsDestructure(std::string_view listText)
{
    std::ostringstream oss;
    oss << "{";
    size_t p = 0;
    bool first = true;
    while (p < listText.size())
    {
        SkipWsAndComments(listText, p);
        if (p >= listText.size())
            break;
        if (listText[p] == ',')
        {
            ++p;
            continue;
        }
        std::string imported;
        if (listText[p] == '\'' || listText[p] == '"')
            imported = ParseStringLiteralValue(listText, p);
        else
            imported = ReadIdent(listText, p);
        if (imported.empty())
            break;

        SkipWsAndComments(listText, p);
        std::string local = imported;
        bool hasAlias = false;
        if (p + 2 <= listText.size() && listText.substr(p, 2) == "as" &&
            (p + 2 == listText.size() || !IsJsIdentPart(listText[p + 2])))
        {
            p += 2;
            SkipWsAndComments(listText, p);
            local = ReadIdent(listText, p);
            hasAlias = true;
        }
        if (!first)
            oss << ",";
        first = false;
        if (hasAlias || imported == "default")
            oss << nlohmann::json(imported).dump() << ":" << local;
        else
            oss << local;

        SkipWsAndComments(listText, p);
        if (p < listText.size() && listText[p] == ',')
            ++p;
    }
    oss << "}";
    return oss.str();
}

// Parses a binding pattern after const/let/var (`id`, `{a, b: c}`, `[x, y]`) to collect exported identifier names.
void CollectPatternBindingNames(std::string_view s, size_t& pos, std::vector<std::string>& outNames)
{
    SkipWsAndComments(s, pos);
    if (pos >= s.size())
        return;

    if (s[pos] == '{')
    {
        int depth = 1;
        ++pos;
        while (pos < s.size() && depth > 0)
        {
            SkipWsAndComments(s, pos);
            if (pos >= s.size())
                break;
            if (s[pos] == '}')
            {
                --depth;
                ++pos;
                break;
            }
            if (s[pos] == ',')
            {
                ++pos;
                continue;
            }
            if (pos + 3 <= s.size() && s.substr(pos, 3) == "...")
            {
                pos += 3;
                CollectPatternBindingNames(s, pos, outNames);
                continue;
            }
            if (s[pos] == '[')
            {
                // Computed key `[expr]: target`
                int br = 1;
                ++pos;
                while (pos < s.size() && br > 0)
                {
                    if (s[pos] == '[')
                        ++br;
                    else if (s[pos] == ']')
                        --br;
                    ++pos;
                }
                SkipWsAndComments(s, pos);
                if (pos < s.size() && s[pos] == ':')
                {
                    ++pos;
                    CollectPatternBindingNames(s, pos, outNames);
                }
                continue;
            }
            std::string key;
            if (s[pos] == '\'' || s[pos] == '"')
                key = ParseStringLiteralValue(s, pos);
            else
                key = ReadIdent(s, pos);
            SkipWsAndComments(s, pos);
            if (pos < s.size() && s[pos] == ':')
            {
                ++pos;
                CollectPatternBindingNames(s, pos, outNames);
            }
            else if (!key.empty())
            {
                outNames.push_back(std::move(key));
            }
            // Skip default value `= expr` inside destructuring
            SkipWsAndComments(s, pos);
            if (pos < s.size() && s[pos] == '=')
            {
                ++pos;
                int dParen = 0, dBrack = 0, dBrace = 0;
                while (pos < s.size())
                {
                    const char ch = s[pos];
                    if (ch == '\'' || ch == '"')
                    {
                        ParseStringLiteralValue(s, pos);
                        continue;
                    }
                    if (ch == '(')
                        ++dParen;
                    else if (ch == ')')
                        --dParen;
                    else if (ch == '[')
                        ++dBrack;
                    else if (ch == ']')
                        --dBrack;
                    else if (ch == '{')
                        ++dBrace;
                    else if (ch == '}')
                    {
                        if (dParen == 0 && dBrack == 0 && dBrace == 0)
                            break;
                        --dBrace;
                    }
                    else if (ch == ',' && dParen == 0 && dBrack == 0 && dBrace == 0)
                        break;
                    ++pos;
                }
            }
        }
        return;
    }

    if (s[pos] == '[')
    {
        ++pos;
        while (pos < s.size())
        {
            SkipWsAndComments(s, pos);
            if (pos >= s.size())
                break;
            if (s[pos] == ']')
            {
                ++pos;
                break;
            }
            if (s[pos] == ',')
            {
                ++pos;
                continue;
            }
            if (pos + 3 <= s.size() && s.substr(pos, 3) == "...")
                pos += 3;
            CollectPatternBindingNames(s, pos, outNames);
            SkipWsAndComments(s, pos);
            if (pos < s.size() && s[pos] == '=')
            {
                ++pos;
                int dParen = 0, dBrack = 0, dBrace = 0;
                while (pos < s.size())
                {
                    const char ch = s[pos];
                    if (ch == '\'' || ch == '"')
                    {
                        ParseStringLiteralValue(s, pos);
                        continue;
                    }
                    if (ch == '(')
                        ++dParen;
                    else if (ch == ')')
                        --dParen;
                    else if (ch == '[')
                        ++dBrack;
                    else if (ch == ']')
                    {
                        if (dParen == 0 && dBrack == 0 && dBrace == 0)
                            break;
                        --dBrack;
                    }
                    else if (ch == '{')
                        ++dBrace;
                    else if (ch == '}')
                        --dBrace;
                    else if (ch == ',' && dParen == 0 && dBrack == 0 && dBrace == 0)
                        break;
                    ++pos;
                }
            }
        }
        return;
    }

    std::string id = ReadIdent(s, pos);
    if (!id.empty())
        outNames.push_back(std::move(id));
}

// Rewrites ES module import/export syntax and `import.meta` into a strict function body receiving
// `(__luciaRequire, __exports, __luciaMeta)` while preserving line breaks cleanly.
std::string TransformEsmToFactoryBody(std::string_view src)
{
    std::string out;
    out.reserve(src.size() + 4096u);
    std::string footer;

    size_t modVarCounter = 0;
    int braceDepth = 0;
    int parenDepth = 0;
    int bracketDepth = 0;
    // Stack of paren/brace counts for `${...}` expressions inside template literals.
    struct TemplateScope
    {
        int BraceDepth = 0;
        bool ExpectRegex = true;
    };
    std::vector<TemplateScope> templateStack;

    bool expectRegex = true;
    bool afterDot = false;
    bool stmtBoundary = true;

    std::string pendingBlockExport;
    const size_t n = src.size();
    size_t pos = 0;

    auto emitNewlines = [&](size_t count) {
        for (size_t i = 0; i < count; ++i)
            out.push_back('\n');
    };

    while (pos < n)
    {
        // Template literal continuation when a `${...}` brace closes
        if (!templateStack.empty() && src[pos] == '}' && braceDepth == templateStack.back().BraceDepth)
        {
            out.push_back('}');
            ++pos;
            while (pos < n)
            {
                const char tc = src[pos++];
                out.push_back(tc);
                if (tc == '`')
                {
                    expectRegex = false;
                    templateStack.pop_back();
                    break;
                }
                if (tc == '\\' && pos < n)
                {
                    out.push_back(src[pos++]);
                    continue;
                }
                if (tc == '$' && pos < n && src[pos] == '{')
                {
                    out.push_back('{');
                    ++pos;
                    expectRegex = true;
                    break;
                }
            }
            continue;
        }

        const char c = src[pos];
        if (c == '`')
        {
            out.push_back('`');
            ++pos;
            while (pos < n)
            {
                const char tc = src[pos++];
                out.push_back(tc);
                if (tc == '`')
                {
                    expectRegex = false;
                    break;
                }
                if (tc == '\\' && pos < n)
                {
                    out.push_back(src[pos++]);
                    continue;
                }
                if (tc == '$' && pos < n && src[pos] == '{')
                {
                    out.push_back('{');
                    ++pos;
                    templateStack.push_back({braceDepth, expectRegex});
                    expectRegex = true;
                    break;
                }
            }
            afterDot = false;
            stmtBoundary = false;
            continue;
        }

        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f')
        {
            out.push_back(c);
            ++pos;
            continue;
        }

        bool wasComment = false;
        if (TrySkipNonCodeToken(src, pos, out, expectRegex, wasComment))
        {
            if (!wasComment)
            {
                expectRegex = false;
                stmtBoundary = false;
                afterDot = false;
            }
            continue;
        }

        if (IsJsIdentStart(c))
        {
            const size_t idStart = pos;
            const std::string ident = ReadIdent(src, pos);

            if (!afterDot && ident == "import")
            {
                size_t scan = pos;
                size_t nls = 0;
                SkipWsAndComments(src, scan, &nls);
                if (scan < n && src[scan] == '.')
                {
                    // Check `import.meta`
                    size_t dotScan = scan + 1;
                    SkipWsAndComments(src, dotScan, &nls);
                    if (ReadIdent(src, dotScan) == "meta")
                    {
                        out += "__luciaMeta";
                        emitNewlines(nls);
                        pos = dotScan;
                        expectRegex = false;
                        afterDot = false;
                        stmtBoundary = false;
                        continue;
                    }
                }
                else if (braceDepth == 0 && parenDepth == 0 && bracketDepth == 0 && stmtBoundary &&
                         !(scan < n && src[scan] == '('))
                {
                    // Static top-level ES module import
                    size_t nlTotal = nls;
                    if (scan < n && (src[scan] == '\'' || src[scan] == '"'))
                    {
                        const std::string spec = ParseStringLiteralValue(src, scan, &nlTotal);
                        SkipWsAndComments(src, scan, &nlTotal, /*stopAtNewline=*/true);
                        if (scan < n && src[scan] == ';')
                            ++scan;
                        out += "__luciaRequire(" + nlohmann::json(spec).dump() + ");";
                        emitNewlines(nlTotal);
                        pos = scan;
                        stmtBoundary = true;
                        expectRegex = true;
                        continue;
                    }

                    // Capture clause(s) before `from 'spec'`
                    std::string defaultName;
                    std::string nsName;
                    std::string namedClause;

                    if (scan < n && src[scan] == '*')
                    {
                        ++scan;
                        SkipWsAndComments(src, scan, &nlTotal);
                        if (ReadIdent(src, scan) == "as")
                        {
                            SkipWsAndComments(src, scan, &nlTotal);
                            nsName = ReadIdent(src, scan);
                        }
                    }
                    else if (scan < n && src[scan] == '{')
                    {
                        const size_t bStart = scan + 1;
                        ++scan;
                        while (scan < n && src[scan] != '}')
                        {
                            if (src[scan] == '\n')
                                ++nlTotal;
                            ++scan;
                        }
                        namedClause = std::string(src.substr(bStart, scan - bStart));
                        if (scan < n && src[scan] == '}')
                            ++scan;
                    }
                    else
                    {
                        defaultName = ReadIdent(src, scan);
                        SkipWsAndComments(src, scan, &nlTotal);
                        if (scan < n && src[scan] == ',')
                        {
                            ++scan;
                            SkipWsAndComments(src, scan, &nlTotal);
                            if (scan < n && src[scan] == '*')
                            {
                                ++scan;
                                SkipWsAndComments(src, scan, &nlTotal);
                                if (ReadIdent(src, scan) == "as")
                                {
                                    SkipWsAndComments(src, scan, &nlTotal);
                                    nsName = ReadIdent(src, scan);
                                }
                            }
                            else if (scan < n && src[scan] == '{')
                            {
                                const size_t bStart = scan + 1;
                                ++scan;
                                while (scan < n && src[scan] != '}')
                                {
                                    if (src[scan] == '\n')
                                        ++nlTotal;
                                    ++scan;
                                }
                                namedClause = std::string(src.substr(bStart, scan - bStart));
                                if (scan < n && src[scan] == '}')
                                    ++scan;
                            }
                        }
                    }

                    SkipWsAndComments(src, scan, &nlTotal);
                    if (ReadIdent(src, scan) == "from")
                    {
                        SkipWsAndComments(src, scan, &nlTotal);
                        const std::string spec = ParseStringLiteralValue(src, scan, &nlTotal);
                        size_t semiScan = scan;
                        SkipWsAndComments(src, semiScan, nullptr, /*stopAtNewline=*/true);
                        if (semiScan < n && src[semiScan] == ';')
                            scan = semiScan + 1;

                        const std::string reqExpr = "__luciaRequire(" + nlohmann::json(spec).dump() + ")";
                        if (!nsName.empty() && defaultName.empty() && namedClause.empty())
                        {
                            out += "const " + nsName + "=" + reqExpr + ";";
                        }
                        else if (!nsName.empty() && !defaultName.empty())
                        {
                            out += "const " + nsName + "=" + reqExpr + "," + defaultName + "=" + nsName + ".default;";
                        }
                        else
                        {
                            const std::string mVar = "_lucia_m" + std::to_string(modVarCounter++);
                            out += "const " + mVar + "=" + reqExpr;
                            if (!defaultName.empty())
                                out += "," + defaultName + "=" + mVar + ".default";
                            if (!namedClause.empty())
                                out += "," + ConvertNamedImportsDestructure(namedClause) + "=" + mVar;
                            out += ";";
                        }
                        emitNewlines(nlTotal);
                        pos = scan;
                        stmtBoundary = true;
                        expectRegex = true;
                        continue;
                    }
                }
            }
            else if (!afterDot && ident == "export" && braceDepth == 0 && parenDepth == 0 && bracketDepth == 0 &&
                     templateStack.empty())
            {
                size_t scan = pos;
                size_t nls = 0;
                SkipWsAndComments(src, scan, &nls);

                if (scan < n && src[scan] == '*')
                {
                    ++scan;
                    SkipWsAndComments(src, scan, &nls);
                    std::string nsAlias;
                    if (ReadIdent(src, scan) == "as")
                    {
                        SkipWsAndComments(src, scan, &nls);
                        nsAlias = ReadIdent(src, scan);
                        SkipWsAndComments(src, scan, &nls);
                        ReadIdent(src, scan); // consumes "from"
                    }
                    // else previous ReadIdent consumed "from"
                    SkipWsAndComments(src, scan, &nls);
                    const std::string spec = ParseStringLiteralValue(src, scan, &nls);
                    size_t semiScan = scan;
                    SkipWsAndComments(src, semiScan, nullptr, /*stopAtNewline=*/true);
                    if (semiScan < n && src[semiScan] == ';')
                        scan = semiScan + 1;
                    const std::string reqExpr = "__luciaRequire(" + nlohmann::json(spec).dump() + ")";
                    if (!nsAlias.empty())
                        out += "__exports." + nsAlias + "=" + reqExpr + ";";
                    else
                        out += "__luciaExportAll(__exports," + reqExpr + ");";
                    emitNewlines(nls);
                    pos = scan;
                    stmtBoundary = true;
                    expectRegex = true;
                    continue;
                }

                if (scan < n && src[scan] == '{')
                {
                    const size_t bStart = scan + 1;
                    ++scan;
                    while (scan < n && src[scan] != '}')
                    {
                        if (src[scan] == '\n')
                            ++nls;
                        ++scan;
                    }
                    const std::string listText(src.substr(bStart, scan - bStart));
                    if (scan < n && src[scan] == '}')
                        ++scan;

                    size_t fromScan = scan;
                    size_t fromNls = 0;
                    SkipWsAndComments(src, fromScan, &fromNls, /*stopAtNewline=*/true);
                    if (ReadIdent(src, fromScan) == "from")
                    {
                        nls += fromNls;
                        SkipWsAndComments(src, fromScan, &nls);
                        const std::string spec = ParseStringLiteralValue(src, fromScan, &nls);
                        size_t semiScan = fromScan;
                        SkipWsAndComments(src, semiScan, nullptr, /*stopAtNewline=*/true);
                        if (semiScan < n && src[semiScan] == ';')
                            fromScan = semiScan + 1;
                        const std::string mVar = "_lucia_m" + std::to_string(modVarCounter++);
                        out += "const " + mVar + "=__luciaRequire(" + nlohmann::json(spec).dump() + ");";
                        out += ConvertReexportSpecifiers(listText, mVar);
                        emitNewlines(nls);
                        pos = fromScan;
                    }
                    else
                    {
                        size_t semiScan = scan;
                        SkipWsAndComments(src, semiScan, nullptr, /*stopAtNewline=*/true);
                        if (semiScan < n && src[semiScan] == ';')
                            scan = semiScan + 1;
                        footer += ConvertExportSpecifiersToAssignments(listText);
                        emitNewlines(nls);
                        pos = scan;
                    }
                    stmtBoundary = true;
                    expectRegex = true;
                    continue;
                }

                const size_t kwPos = scan;
                const std::string kw = ReadIdent(src, scan);
                if (kw == "default")
                {
                    SkipWsAndComments(src, scan, &nls);
                    size_t declStart = scan;
                    std::string declKw = ReadIdent(src, scan);
                    bool isAsync = false;
                    if (declKw == "async")
                    {
                        SkipWsAndComments(src, scan, &nls);
                        std::string fnKw = ReadIdent(src, scan);
                        if (fnKw == "function")
                        {
                            declKw = "function";
                            isAsync = true;
                        }
                    }
                    if (declKw == "function" || declKw == "class")
                    {
                        size_t nameScan = scan;
                        SkipWsAndComments(src, nameScan);
                        const std::string declName = ReadIdent(src, nameScan);
                        if (!declName.empty())
                        {
                            emitNewlines(nls);
                            out.append(isAsync ? "async function " : (declKw + " "));
                            if (!isAsync)
                                out += declName;
                            else
                                out += declName;
                            pendingBlockExport = "__exports.default=" + declName + ";";
                            pos = nameScan;
                            stmtBoundary = false;
                            expectRegex = false;
                            continue;
                        }
                    }
                    emitNewlines(nls);
                    out += "__exports.default=";
                    pos = declStart;
                    stmtBoundary = false;
                    expectRegex = true;
                    continue;
                }

                bool isAsyncFn = false;
                std::string effectiveKw = kw;
                if (kw == "async")
                {
                    size_t scan2 = scan;
                    SkipWsAndComments(src, scan2, &nls);
                    if (ReadIdent(src, scan2) == "function")
                    {
                        effectiveKw = "function";
                        scan = scan2;
                        isAsyncFn = true;
                    }
                }
                if (effectiveKw == "function" || effectiveKw == "class")
                {
                    SkipWsAndComments(src, scan, &nls);
                    const std::string declName = ReadIdent(src, scan);
                    emitNewlines(nls);
                    out.append(isAsyncFn ? "async function " : (effectiveKw + " "));
                    out.append(declName);
                    if (!declName.empty())
                        pendingBlockExport = "__exports." + declName + "=" + declName + ";";
                    pos = scan;
                    stmtBoundary = false;
                    expectRegex = false;
                    continue;
                }
                if (effectiveKw == "const" || effectiveKw == "let" || effectiveKw == "var")
                {
                    std::vector<std::string> bindings;
                    size_t declCursor = scan;
                    while (declCursor < n)
                    {
                        CollectPatternBindingNames(src, declCursor, bindings);
                        // Advance to `,` (next declarator) or `;` / ASI newline
                        int dp = 0, db = 0, dk = 0;
                        bool foundComma = false;
                        while (declCursor < n)
                        {
                            const char dc = src[declCursor];
                            if (dc == '\'' || dc == '"')
                            {
                                ParseStringLiteralValue(src, declCursor);
                                continue;
                            }
                            if (dc == '/' && declCursor + 1 < n && src[declCursor + 1] == '/')
                            {
                                while (declCursor < n && src[declCursor] != '\n')
                                    ++declCursor;
                                continue;
                            }
                            if (dc == '/' && declCursor + 1 < n && src[declCursor + 1] == '*')
                            {
                                declCursor += 2;
                                while (declCursor + 1 < n && !(src[declCursor] == '*' && src[declCursor + 1] == '/'))
                                    ++declCursor;
                                declCursor = std::min(n, declCursor + 2);
                                continue;
                            }
                            if (dc == '(')
                                ++dp;
                            else if (dc == ')' && dp > 0)
                                --dp;
                            else if (dc == '{')
                                ++db;
                            else if (dc == '}' && db > 0)
                                --db;
                            else if (dc == '[')
                                ++dk;
                            else if (dc == ']' && dk > 0)
                                --dk;
                            else if (dp == 0 && db == 0 && dk == 0)
                            {
                                if (dc == ',')
                                {
                                    ++declCursor;
                                    foundComma = true;
                                    break;
                                }
                                if (dc == ';')
                                    break;
                                if (dc == '\n')
                                {
                                    // Peek previous non-space? If simple stop at newline inside export scan? Only break if not trailing '=' / ','
                                    size_t back = declCursor;
                                    while (back > scan && (src[back - 1] == ' ' || src[back - 1] == '\t' || src[back - 1] == '\r'))
                                        --back;
                                    const char prevC = (back > scan) ? src[back - 1] : '\0';
                                    if (prevC != '=' && prevC != '+' && prevC != '-' && prevC != '*' &&
                                        prevC != '/' && prevC != '(' && prevC != '[' && prevC != '{' &&
                                        prevC != ',' && prevC != '?' && prevC != ':')
                                    {
                                        break;
                                    }
                                }
                            }
                            ++declCursor;
                        }
                        if (!foundComma)
                            break;
                    }
                    emitNewlines(nls);
                    // Register getters before the declaration. Each binding is read only when the importer uses it.
                    out.push_back(';');
                    for (const std::string& binding : bindings)
                        out += "__luciaDef(__exports," + nlohmann::json(binding).dump() + ",()=>" + binding + ");";
                    out.append(effectiveKw);
                    pos = scan;
                    stmtBoundary = false;
                    expectRegex = false;
                    continue;
                }
                pos = kwPos;
            }

            out.append(src.substr(idStart, pos - idStart));
            expectRegex = KeywordFollowsRegex(ident);
            stmtBoundary = false;
            afterDot = false;
            continue;
        }

        out.push_back(c);
        ++pos;

        if (c == '{')
        {
            ++braceDepth;
            expectRegex = true;
            stmtBoundary = true;
            afterDot = false;
        }
        else if (c == '}')
        {
            if (braceDepth > 0)
                --braceDepth;
            if (braceDepth == 0 && parenDepth == 0 && !pendingBlockExport.empty())
            {
                out.push_back(';');
                out += pendingBlockExport;
                pendingBlockExport.clear();
                stmtBoundary = true;
            }
            expectRegex = true;
            afterDot = false;
        }
        else if (c == '(')
        {
            ++parenDepth;
            expectRegex = true;
            stmtBoundary = false;
            afterDot = false;
        }
        else if (c == ')')
        {
            if (parenDepth > 0)
                --parenDepth;
            expectRegex = false;
            stmtBoundary = false;
            afterDot = false;
        }
        else if (c == '[')
        {
            ++bracketDepth;
            expectRegex = true;
            stmtBoundary = false;
            afterDot = false;
        }
        else if (c == ']')
        {
            if (bracketDepth > 0)
                --bracketDepth;
            expectRegex = false;
            stmtBoundary = false;
            afterDot = false;
        }
        else if (c == ';')
        {
            expectRegex = true;
            stmtBoundary = true;
            afterDot = false;
        }
        else if (c == '.')
        {
            afterDot = true;
            expectRegex = false;
            stmtBoundary = false;
        }
        else if (std::isdigit(static_cast<unsigned char>(c)))
        {
            expectRegex = false;
            stmtBoundary = false;
            afterDot = false;
        }
        else if (c == ',' || c == '=' || c == '?' || c == ':' || c == '!' || c == '~' || c == '&' || c == '|' ||
                 c == '^' || c == '+' || c == '-' || c == '*' || c == '%' || c == '<' || c == '>' || c == '/')
        {
            expectRegex = true;
            stmtBoundary = false;
            afterDot = false;
        }
    }

    if (!footer.empty())
    {
        out.push_back('\n');
        out += footer;
    }
    return out;
}

#endif // GE_THREEJS_USE_JSC

} // namespace

QuickJsRuntime::~QuickJsRuntime()
{
    Shutdown();
}

bool QuickJsRuntime::Initialize(const ModuleLoaderConfig& config, std::string& outError)
{
    Shutdown();
    m_Config = config;
    m_Runtime = JS_NewRuntime();
    if (!m_Runtime)
    {
        outError = "JS_NewRuntime failed.";
        return false;
    }
    JS_SetMaxStackSize(m_Runtime, 8u * 1024u * 1024u);
#ifndef GE_THREEJS_USE_JSC
    JS_SetGCThreshold(m_Runtime, 64u * 1024u * 1024u);
    JS_SetModuleLoaderFunc(m_Runtime, NormalizeModuleName, LoadModule, this);
    JS_SetHostPromiseRejectionTracker(m_Runtime, OnPromiseRejection, this);
#endif
    m_UnhandledRejection.clear();

    m_Context = JS_NewContext(m_Runtime);
    if (!m_Context)
    {
        outError = "JS_NewContext failed.";
        JS_FreeRuntime(m_Runtime);
        m_Runtime = nullptr;
        return false;
    }

#ifdef GE_THREEJS_USE_JSC
    JSValue global = JS_GetGlobalObject(m_Context);
    JS_SetPropertyStr(m_Context, global, "__luciaRuntimePtr",
                      JS_NewInt64(m_Context, static_cast<int64_t>(reinterpret_cast<uintptr_t>(this))));
    JS_SetPropertyStr(m_Context, global, "__luciaRequireNative",
                      JS_NewCFunction(m_Context, JsRequireModule, "__luciaRequireNative", 2));
    JS_FreeValue(m_Context, global);

    static constexpr const char* kModuleBootstrap =
        "globalThis.__luciaModuleCache = Object.create(null);\n"
        "globalThis.__luciaDef = function(e, k, g) {\n"
        "  Object.defineProperty(e, k, { enumerable: true, configurable: true, get: g });\n"
        "};\n"
        "globalThis.__luciaExportAll = function(dst, src) {\n"
        "  if (!src) return;\n"
        "  const keys = Object.keys(src);\n"
        "  for (let i = 0; i < keys.length; ++i) {\n"
        "    const k = keys[i];\n"
        "    if (k !== 'default') {\n"
        "      const desc = Object.getOwnPropertyDescriptor(src, k);\n"
        "      if (desc) Object.defineProperty(dst, k, desc);\n"
        "    }\n"
        "  }\n"
        "};\n";
    if (!EvaluateScript(kModuleBootstrap, "<jsc-module-bootstrap>", outError))
    {
        Shutdown();
        return false;
    }
    Logger::Log::Info("[JSC] Initialized JavaScriptCore JIT runtime");
#else
    static constexpr const char* kArrayJoinCompat =
        "(function() {\n"
        "  const nativeJoin = Array.prototype.join;\n"
        "  const active = new Set();\n"
        "  Array.prototype.join = function(separator) {\n"
        "    if (active.has(this)) return '';\n"
        "    active.add(this);\n"
        "    try {\n"
        "      return nativeJoin.call(this, separator);\n"
        "    } finally {\n"
        "      active.delete(this);\n"
        "    }\n"
        "  };\n"
        "})();\n";
    if (!EvaluateScript(kArrayJoinCompat, "<quickjs-array-join-compat>", outError))
    {
        Shutdown();
        return false;
    }
#endif

    return true;
}

void QuickJsRuntime::Shutdown()
{
    m_ImportMap.clear();
    m_ImportMapBaseDir.clear();
    if (m_Context)
    {
        JS_FreeContext(m_Context);
        m_Context = nullptr;
    }
    if (m_Runtime)
    {
        JS_FreeRuntime(m_Runtime);
        m_Runtime = nullptr;
    }
}

std::string QuickJsRuntime::ResolveSpecifier(std::string_view baseName, std::string_view moduleName) const
{
    const bool isRaw = HasRawQuery(moduleName);
    std::string clean = StripQueryAndHash(moduleName);
    if (clean.rfind("file://", 0) == 0)
        clean = clean.substr(7);

    // User-supplied <script type="importmap"> (exact match first, then longest trailing-'/' prefix).
    if (!m_ImportMap.empty() && !clean.empty())
    {
        std::string mapped;
        bool matched = false;
        if (const auto exactIt = m_ImportMap.find(clean); exactIt != m_ImportMap.end())
        {
            mapped = exactIt->second;
            matched = true;
        }
        else
        {
            size_t bestPrefixLen = 0;
            for (const auto& [key, target] : m_ImportMap)
            {
                if (!key.empty() && key.back() == '/' && clean.rfind(key, 0) == 0 && key.size() > bestPrefixLen)
                {
                    bestPrefixLen = key.size();
                    mapped = target + clean.substr(key.size());
                    matched = true;
                }
            }
        }
        if (matched)
        {
            if (mapped.rfind("file://", 0) == 0)
                mapped = mapped.substr(7);
            const bool isRelative = mapped.rfind("./", 0) == 0 || mapped.rfind("../", 0) == 0;
            if (isRelative && !m_ImportMapBaseDir.empty())
            {
                std::string resolved = (m_ImportMapBaseDir / mapped).lexically_normal().string();
                if (isRaw)
                    resolved += "?raw";
                return resolved;
            }
            const std::filesystem::path mappedPath(mapped);
            if (mappedPath.is_absolute())
            {
                std::string resolved = mappedPath.lexically_normal().string();
                if (isRaw)
                    resolved += "?raw";
                return resolved;
            }
            clean = std::move(mapped);
        }
    }

    // Direct http(s) Three.js CDN specifiers remap automatically to the local bundled Three.js package.
    std::string cdnMapped;
    if (TryRemapCdnThreeSpecifier(clean, cdnMapped))
        clean = std::move(cdnMapped);

    // Built-in module aliases
    if (clean == "three/__raw__" && !m_Config.ThreeRoot.empty())
        return (m_Config.ThreeRoot / "build" / "three.module.js").lexically_normal().string();
    if (clean == "three" && !m_Config.ThreeRoot.empty())
        return "__lucia_three_wrapper__";
    if (clean == "@threert/three" && !m_Config.ThreeRoot.empty())
        return "__lucia_threert_three__";
    if (clean == "@threert/three/batching" && !m_Config.ThreeRoot.empty())
        return "__lucia_threert_batching__";
    if (clean == "@threert/three/batching/__raw__")
    {
#ifdef GE_THREEJS_HAS_WGPU
        if (std::filesystem::exists(m_Config.ThreeRoot / "build" / "three.webgpu.js"))
            return "__lucia_threert_batch_pipeline__";
#endif
        return "__lucia_threert_no_pipeline__";
    }
    if (clean == "@threert/three/path" && !m_Config.ThreeRoot.empty())
        return "__lucia_threert_three_path__";
    if (clean == "@threert/three/hybrid" && !m_Config.ThreeRoot.empty())
        return "__lucia_threert_three_hybrid__";
    if (clean == "@threert/three/tsl" && !m_Config.ThreeRoot.empty())
        clean = "three/tsl";
    if (clean == "@threert/scene" && !m_Config.ThreeRoot.empty())
        return "__lucia_threert_scene__";
    // The automatic drawing pipeline imports the underlying Three.js classes.
    // Resolving them through the renderer wrapper would import the pipeline again.
    if (clean == "three/webgpu" && baseName == "__lucia_threert_batch_pipeline__")
        clean = "three/webgpu/__raw__";
    if (clean == "three/webgpu/__raw__" && !m_Config.ThreeRoot.empty())
    {
#ifdef GE_THREEJS_HAS_WGPU
        const std::filesystem::path realWebGpu = (m_Config.ThreeRoot / "build" / "three.webgpu.js").lexically_normal();
        if (std::filesystem::exists(realWebGpu))
            return realWebGpu.string();
#endif
        return "__lucia_three_webgpu__";
    }
    if (clean == "three/webgpu" && !m_Config.ThreeRoot.empty())
    {
#ifdef GE_THREEJS_HAS_WGPU
        const std::filesystem::path realWebGpu = (m_Config.ThreeRoot / "build" / "three.webgpu.js").lexically_normal();
        if (std::filesystem::exists(realWebGpu))
            return "__lucia_three_webgpu_real__";
#endif
        return "__lucia_three_webgpu__";
    }
    if (clean == "three/tsl" && !m_Config.ThreeRoot.empty())
    {
#ifdef GE_THREEJS_HAS_WGPU
        const std::filesystem::path realTsl = (m_Config.ThreeRoot / "build" / "three.tsl.js").lexically_normal();
        if (std::filesystem::exists(realTsl))
            return realTsl.string();
        const std::filesystem::path realWebGpu = (m_Config.ThreeRoot / "build" / "three.webgpu.js").lexically_normal();
        if (std::filesystem::exists(realWebGpu))
            return realWebGpu.string();
#endif
        return "__lucia_three_tsl__";
    }
    if (clean == "three/addons" && !m_Config.ThreeRoot.empty())
        return (m_Config.ThreeRoot / "examples" / "jsm" / "Addons.js").lexically_normal().string();
    constexpr std::string_view kAddonsPrefix = "three/addons/";
    if (clean.rfind(kAddonsPrefix, 0) == 0 && !m_Config.ThreeRoot.empty())
        return (m_Config.ThreeRoot / "examples" / "jsm" / clean.substr(kAddonsPrefix.size())).lexically_normal().string();
    constexpr std::string_view kJsmPrefix = "three/examples/jsm/";
    if (clean.rfind(kJsmPrefix, 0) == 0 && !m_Config.ThreeRoot.empty())
        return (m_Config.ThreeRoot / "examples" / "jsm" / clean.substr(kJsmPrefix.size())).lexically_normal().string();
    if (clean == "@lucia/web" && !m_Config.WebLibraryRoot.empty())
        return (m_Config.WebLibraryRoot / "index.js").lexically_normal().string();
    constexpr std::string_view kLuciaWebPrefix = "@lucia/web/";
    if (clean.rfind(kLuciaWebPrefix, 0) == 0 && !m_Config.WebLibraryRoot.empty())
        return (m_Config.WebLibraryRoot / clean.substr(kLuciaWebPrefix.size())).lexically_normal().string();
    // Legacy alias kept for projects authored before the @openengine/web -> @lucia/web rename.
    if (clean == "@openengine/web" && !m_Config.WebLibraryRoot.empty())
        return (m_Config.WebLibraryRoot / "index.js").lexically_normal().string();
    constexpr std::string_view kLegacyWebPrefix = "@openengine/web/";
    if (clean.rfind(kLegacyWebPrefix, 0) == 0 && !m_Config.WebLibraryRoot.empty())
        return (m_Config.WebLibraryRoot / clean.substr(kLegacyWebPrefix.size())).lexically_normal().string();

    // Relative specifiers
    std::string resolved;
    if ((clean.rfind("./", 0) == 0 || clean.rfind("../", 0) == 0) && !baseName.empty())
    {
        std::string baseClean = StripQueryAndHash(baseName);
        if (baseClean.rfind("file://", 0) == 0)
            baseClean = baseClean.substr(7);
        const std::filesystem::path baseDir = std::filesystem::path(baseClean).parent_path();
        resolved = (baseDir / clean).lexically_normal().string();
    }
    else
    {
        resolved = std::filesystem::path(clean).lexically_normal().string();
    }
    if (isRaw)
        resolved += "?raw";
    return resolved;
}

#ifdef GE_THREEJS_USE_JSC

JSValue QuickJsRuntime::JsRequireModule(JSContext* ctx, JSValueConst /*thisVal*/, int argc, JSValueConst* argv)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue ptrVal = JS_GetPropertyStr(ctx, global, "__luciaRuntimePtr");
    int64_t rawPtr = 0;
    JS_ToInt64(ctx, &rawPtr, ptrVal);
    JS_FreeValue(ctx, ptrVal);
    JS_FreeValue(ctx, global);

    auto* self = reinterpret_cast<QuickJsRuntime*>(static_cast<uintptr_t>(rawPtr));
    if (!self || argc < 2)
        return JS_ThrowReferenceError(ctx, "Invalid native module require call");

    const char* baseStr = JS_ToCString(ctx, argv[0]);
    const char* rawStr = JS_ToCString(ctx, argv[1]);
    const std::string baseSpec = baseStr ? baseStr : "";
    const std::string rawSpec = rawStr ? rawStr : "";
    if (baseStr)
        JS_FreeCString(ctx, baseStr);
    if (rawStr)
        JS_FreeCString(ctx, rawStr);

    return self->LoadOrGetModuleJsc(baseSpec, rawSpec);
}

JSValue QuickJsRuntime::LoadOrGetModuleJsc(std::string_view baseSpec, std::string_view rawSpec)
{
    if (rawSpec.empty())
        return JS_ThrowReferenceError(m_Context, "Empty module specifier");

    const std::string resolvedSpec = ResolveSpecifier(baseSpec, rawSpec);

    JSValue global = JS_GetGlobalObject(m_Context);
    JSValue cacheObj = JS_GetPropertyStr(m_Context, global, "__luciaModuleCache");
    JS_FreeValue(m_Context, global);

    if (JS_IsObject(cacheObj))
    {
        JSValue cached = JS_GetPropertyStr(m_Context, cacheObj, resolvedSpec.c_str());
        if (!JS_IsUndefined(cached) && !JS_IsNull(cached) && !JS_IsException(cached))
        {
            JS_FreeValue(m_Context, cacheObj);
            return cached;
        }
        JS_FreeValue(m_Context, cached);
    }

    std::string wrapped;
    std::string metaUrl;
    if (const char* virtualSource = BuildVirtualModuleSource(resolvedSpec))
    {
        metaUrl = "file://" + resolvedSpec;
        wrapped = "(function(__luciaRequire, __exports, __luciaMeta) {\n'use strict';\n" +
                  TransformEsmToFactoryBody(virtualSource) + "\n})";
    }
    else
    {
        const bool isRaw = HasRawQuery(resolvedSpec);
        std::filesystem::path path = ResolveLocalScriptPath(std::filesystem::path(StripQueryAndHash(resolvedSpec)), isRaw);
        metaUrl = "file://" + path.string();

        const std::string ext = isRaw ? std::string{} : LowerExt(path);
        const bool isImage = (!isRaw && (ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".webp"));
        if (isImage)
        {
            const std::string source = "export default " + nlohmann::json(metaUrl).dump() + ";\n";
            wrapped = "(function(__luciaRequire, __exports, __luciaMeta) {\n'use strict';\n" +
                      TransformEsmToFactoryBody(source) + "\n})";
        }
        else if (isRaw)
        {
            std::string rawText;
            std::string readError;
            if (!ReadUtf8File(path, rawText, readError))
            {
                JS_FreeValue(m_Context, cacheObj);
                return JS_ThrowReferenceError(m_Context, "%s", readError.c_str());
            }
            const std::string source = "export default " + nlohmann::json(rawText).dump() + ";\n";
            wrapped = "(function(__luciaRequire, __exports, __luciaMeta) {\n'use strict';\n" +
                      TransformEsmToFactoryBody(source) + "\n})";
        }
        else
        {
            struct CachedEsmFactory
            {
                uintmax_t FileSize = 0;
                int64_t MtimeNs = 0;
                std::string WrappedFactory;
            };
            static std::mutex s_EsmCacheMutex;
            static std::unordered_map<std::string, CachedEsmFactory> s_EsmCache;

            std::error_code fsEc;
            const uintmax_t fileSize = std::filesystem::file_size(path, fsEc);
            const auto mtime = std::filesystem::last_write_time(path, fsEc);
            const int64_t mtimeNs = fsEc ? 0 : static_cast<int64_t>(mtime.time_since_epoch().count());
            const std::string normKey = path.string();

            if (!fsEc)
            {
                std::lock_guard<std::mutex> lock(s_EsmCacheMutex);
                if (const auto hit = s_EsmCache.find(normKey);
                    hit != s_EsmCache.end() && hit->second.FileSize == fileSize && hit->second.MtimeNs == mtimeNs)
                {
                    wrapped = hit->second.WrappedFactory;
                }
            }

            if (wrapped.empty())
            {
                std::string rawText;
                std::string readError;
                if (!ReadUtf8File(path, rawText, readError))
                {
                    JS_FreeValue(m_Context, cacheObj);
                    return JS_ThrowReferenceError(m_Context, "%s", readError.c_str());
                }
                const std::string processedText = IsTypeScriptExt(ext) ? StripTypeScriptTypes(rawText) : std::move(rawText);
                wrapped = "(function(__luciaRequire, __exports, __luciaMeta) {\n'use strict';\n" +
                          TransformEsmToFactoryBody(processedText) + "\n})";
                if (!fsEc)
                {
                    std::lock_guard<std::mutex> lock(s_EsmCacheMutex);
                    if (s_EsmCache.size() >= 128u)
                        s_EsmCache.clear();
                    s_EsmCache.emplace(normKey, CachedEsmFactory{fileSize, mtimeNs, wrapped});
                }
            }
        }
    }

    JSValue exportsObj = JS_NewObject(m_Context);
    if (JS_IsObject(cacheObj))
        JS_SetPropertyStr(m_Context, cacheObj, resolvedSpec.c_str(), JS_DupValue(m_Context, exportsObj));
    JS_FreeValue(m_Context, cacheObj);

    JSValue factoryVal = JS_Eval(m_Context, wrapped.data(), wrapped.size(), resolvedSpec.c_str(), JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(factoryVal))
    {
        JS_FreeValue(m_Context, exportsObj);
        return JS_EXCEPTION;
    }

    const std::string reqHelperExpr = "(function(base){ return function(s){ return __luciaRequireNative(base, s); }; })(" +
                                      nlohmann::json(resolvedSpec).dump() + ")";
    JSValue reqFn = JS_Eval(m_Context, reqHelperExpr.data(), reqHelperExpr.size(), "<require-bind>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(reqFn))
    {
        JS_FreeValue(m_Context, factoryVal);
        JS_FreeValue(m_Context, exportsObj);
        return JS_EXCEPTION;
    }

    JSValue metaObj = JS_NewObject(m_Context);
    JS_SetPropertyStr(m_Context, metaObj, "url", JS_NewString(m_Context, metaUrl.c_str()));

    JSValue callArgs[3] = {reqFn, exportsObj, metaObj};
    JSValue callRes = JS_Call(m_Context, factoryVal, JS_UNDEFINED, 3, callArgs);
    JS_FreeValue(m_Context, reqFn);
    JS_FreeValue(m_Context, metaObj);
    JS_FreeValue(m_Context, factoryVal);
    if (JS_IsException(callRes))
    {
        JS_FreeValue(m_Context, exportsObj);
        return JS_EXCEPTION;
    }
    JS_FreeValue(m_Context, callRes);
    return exportsObj;
}

#else // QuickJS-NG

char* QuickJsRuntime::NormalizeModuleName(JSContext* ctx, const char* baseName, const char* moduleName, void* opaque)
{
    const auto* self = static_cast<const QuickJsRuntime*>(opaque);
    const std::string resolved =
        self->ResolveSpecifier(baseName ? std::string_view(baseName) : std::string_view{},
                               moduleName ? std::string_view(moduleName) : std::string_view{});
    char* copy = static_cast<char*>(js_malloc(ctx, resolved.size() + 1));
    if (!copy)
        return nullptr;
    std::memcpy(copy, resolved.data(), resolved.size());
    copy[resolved.size()] = '\0';
    return copy;
}

#ifndef GE_THREEJS_USE_JSC
namespace
{
struct BytecodeCacheStats
{
    uint64_t Hits = 0;
    uint64_t Misses = 0;
    uint64_t Writes = 0;
    uint64_t BytesRead = 0;
    uint64_t BytesWritten = 0;
};
BytecodeCacheStats g_BytecodeStats;

constexpr char kBytecodeMagic[8] = {'Q', 'J', 'S', 'B', 'C', '0', '0', '1'};

uint64_t Fnv1a64(std::string_view data, uint64_t seed = 14695981039346656037ull)
{
    uint64_t h = seed;
    for (unsigned char c : data)
    {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ull;
    }
    return h;
}

std::filesystem::path GetBytecodeCacheDir(const ModuleLoaderConfig& config)
{
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg)
        return std::filesystem::path(xdg) / "GameEngine" / "QuickJsBytecode";
    if (const char* home = std::getenv("HOME"); home && *home)
        return std::filesystem::path(home) / ".cache" / "GameEngine" / "QuickJsBytecode";
    if (!config.ProjectRoot.empty())
        return config.ProjectRoot / ".Cache" / "QuickJsBytecode";
    return std::filesystem::temp_directory_path() / "lucia_quickjs_bytecode";
}

bool GetFileSig(const std::filesystem::path& path, uint64_t& outSize, int64_t& outMtimeNs)
{
    std::error_code ec;
    const auto sz = std::filesystem::file_size(path, ec);
    if (ec)
        return false;
    const auto mt = std::filesystem::last_write_time(path, ec);
    if (ec)
        return false;
    outSize = static_cast<uint64_t>(sz);
    outMtimeNs = static_cast<int64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(mt.time_since_epoch()).count());
    return true;
}

std::filesystem::path MakeBytecodeCachePath(const ModuleLoaderConfig& config, const std::filesystem::path& path,
                                            std::string_view moduleName, uint64_t fileSize, int64_t mtimeNs)
{
    std::string key = path.lexically_normal().string();
    key.push_back('|');
    key.append(moduleName);
    key.push_back('|');
    key.append(std::to_string(fileSize));
    key.push_back('|');
    key.append(std::to_string(mtimeNs));
    const uint64_t h1 = Fnv1a64(key);
    const uint64_t h2 = Fnv1a64(key, 0x9e3779b97f4a7c15ull ^ h1);
    char hex[36];
    std::snprintf(hex, sizeof(hex), "%016llx%016llx.qbc", static_cast<unsigned long long>(h1),
                  static_cast<unsigned long long>(h2));
    return GetBytecodeCacheDir(config) / hex;
}

JSValue TryLoadModuleBytecode(JSContext* ctx, const std::filesystem::path& cacheFile, uint64_t fileSize,
                              int64_t mtimeNs)
{
    std::ifstream in(cacheFile, std::ios::binary | std::ios::ate);
    if (!in)
        return JS_UNDEFINED;
    const std::streamsize total = in.tellg();
    if (total <= 24)
        return JS_UNDEFINED;
    in.seekg(0, std::ios::beg);
    char header[24];
    if (!in.read(header, sizeof(header)))
        return JS_UNDEFINED;
    if (std::memcmp(header, kBytecodeMagic, 8) != 0)
        return JS_UNDEFINED;
    uint64_t savedSize = 0;
    int64_t savedMtime = 0;
    std::memcpy(&savedSize, header + 8, 8);
    std::memcpy(&savedMtime, header + 16, 8);
    if (savedSize != fileSize || savedMtime != mtimeNs)
        return JS_UNDEFINED;
    const size_t payloadLen = static_cast<size_t>(total - 24);
    std::vector<uint8_t> buf(payloadLen);
    if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(payloadLen)))
        return JS_UNDEFINED;
    JSValue val = JS_ReadObject(ctx, buf.data(), buf.size(), JS_READ_OBJ_BYTECODE);
    if (JS_IsException(val))
    {
        JSValue ignored = JS_GetException(ctx);
        JS_FreeValue(ctx, ignored);
        return JS_UNDEFINED;
    }
    if (JS_VALUE_GET_TAG(val) != JS_TAG_MODULE)
    {
        JS_FreeValue(ctx, val);
        return JS_UNDEFINED;
    }
    ++g_BytecodeStats.Hits;
    g_BytecodeStats.BytesRead += buf.size();
    return val;
}

void SaveModuleBytecode(JSContext* ctx, const std::filesystem::path& cacheFile, uint64_t fileSize, int64_t mtimeNs,
                        JSValueConst compiled)
{
    size_t len = 0;
    uint8_t* data = JS_WriteObject(ctx, &len, compiled, JS_WRITE_OBJ_BYTECODE);
    if (!data || len == 0)
    {
        if (JS_HasException(ctx))
            JS_FreeValue(ctx, JS_GetException(ctx));
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(cacheFile.parent_path(), ec);
    if (ec)
    {
        js_free(ctx, data);
        return;
    }
    std::filesystem::path tmp = cacheFile;
#ifndef _WIN32
    tmp += ".tmp." + std::to_string(static_cast<unsigned long long>(getpid()));
#else
    tmp += ".tmp";
#endif
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (out)
    {
        char header[24];
        std::memcpy(header, kBytecodeMagic, 8);
        std::memcpy(header + 8, &fileSize, 8);
        std::memcpy(header + 16, &mtimeNs, 8);
        out.write(header, sizeof(header));
        out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(len));
        out.close();
        if (out)
        {
            std::filesystem::rename(tmp, cacheFile, ec);
            if (!ec)
            {
                ++g_BytecodeStats.Writes;
                g_BytecodeStats.BytesWritten += len;
            }
            else
            {
                std::filesystem::remove(tmp, ec);
            }
        }
        else
        {
            std::filesystem::remove(tmp, ec);
        }
    }
    js_free(ctx, data);
}
} // namespace
#endif

JSModuleDef* QuickJsRuntime::LoadModule(JSContext* ctx, const char* moduleName, void* opaque)
{
    const auto* self = static_cast<const QuickJsRuntime*>(opaque);
    if (!moduleName || !*moduleName)
    {
        JS_ThrowReferenceError(ctx, "Empty module specifier");
        return nullptr;
    }

    const std::string_view modSpec(moduleName);
    if (const char* virtualSource = BuildVirtualModuleSource(modSpec))
    {
        JSValue compiled = JS_Eval(ctx, virtualSource, std::strlen(virtualSource), moduleName,
                                   JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(compiled))
            return nullptr;
        auto* mod = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(compiled));
        JS_FreeValue(ctx, compiled);
        return mod;
    }

    const bool isRaw = HasRawQuery(modSpec);
    std::filesystem::path path = ResolveLocalScriptPath(std::filesystem::path(StripQueryAndHash(modSpec)), isRaw);
    const std::string ext = LowerExt(path);
    const bool isImageWrapper = !isRaw && (ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".webp");
    const bool canCache = !isRaw && !isImageWrapper && self != nullptr;

    uint64_t fileSize = 0;
    int64_t mtimeNs = 0;
    std::filesystem::path cacheFile;
    JSValue compiled = JS_UNDEFINED;
    if (canCache && GetFileSig(path, fileSize, mtimeNs) && fileSize >= 2048u)
    {
        cacheFile = MakeBytecodeCachePath(self->m_Config, path, modSpec, fileSize, mtimeNs);
        compiled = TryLoadModuleBytecode(ctx, cacheFile, fileSize, mtimeNs);
    }

    if (JS_IsUndefined(compiled))
    {
        std::string source;
        if (isImageWrapper)
        {
            const std::string fileUrl = "file://" + path.lexically_normal().string();
            source = "export default " + nlohmann::json(fileUrl).dump() + ";\n";
        }
        if (source.empty())
        {
            std::string rawText;
            std::string readError;
            if (!ReadUtf8File(path, rawText, readError))
            {
                JS_ThrowReferenceError(ctx, "%s", readError.c_str());
                return nullptr;
            }
            if (isRaw)
                source = "export default " + nlohmann::json(rawText).dump() + ";\n";
            else
                source = IsTypeScriptExt(ext) ? StripTypeScriptTypes(rawText) : std::move(rawText);
        }

        compiled =
            JS_Eval(ctx, source.data(), source.size(), moduleName, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(compiled))
            return nullptr;

        if (!cacheFile.empty())
        {
            ++g_BytecodeStats.Misses;
            SaveModuleBytecode(ctx, cacheFile, fileSize, mtimeNs, compiled);
        }
    }

    auto* mod = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(compiled));
    JSValue meta = JS_GetImportMeta(ctx, mod);
    if (!JS_IsException(meta))
    {
        const std::string url = "file://" + path.string();
        JS_DefinePropertyValueStr(ctx, meta, "url", JS_NewString(ctx, url.c_str()), JS_PROP_C_W_E);
        JS_FreeValue(ctx, meta);
    }
    JS_FreeValue(ctx, compiled);
    return mod;
}

void QuickJsRuntime::OnPromiseRejection(JSContext* ctx, JSValueConst /*promise*/, JSValueConst reason, bool isHandled,
                                        void* opaque)
{
    auto* self = static_cast<QuickJsRuntime*>(opaque);
    if (!self)
        return;
    if (isHandled)
    {
        self->m_UnhandledRejection.clear();
        return;
    }
    std::string msg = "Unhandled promise rejection";
    if (const char* str = JS_ToCString(ctx, reason))
    {
        msg = str;
        JS_FreeCString(ctx, str);
    }
    JSValue stack = JS_GetPropertyStr(ctx, reason, "stack");
    if (!JS_IsUndefined(stack) && !JS_IsException(stack))
    {
        if (const char* stackStr = JS_ToCString(ctx, stack))
        {
            if (*stackStr)
            {
                msg += '\n';
                msg += stackStr;
            }
            JS_FreeCString(ctx, stackStr);
        }
    }
    JS_FreeValue(ctx, stack);
    self->m_UnhandledRejection = msg;
    Logger::Log::Error("[ThreeJS] Unhandled Promise Rejection: {}", msg);
}

#endif // GE_THREEJS_USE_JSC

std::string QuickJsRuntime::ConsumeException()
{
    if (!m_Context)
        return {};
    JSValue exc = JS_GetException(m_Context);
    std::string message;
    if (const char* str = JS_ToCString(m_Context, exc))
    {
        message = str;
        JS_FreeCString(m_Context, str);
    }
    JSValue stack = JS_GetPropertyStr(m_Context, exc, "stack");
    if (!JS_IsUndefined(stack) && !JS_IsException(stack))
    {
        if (const char* stackStr = JS_ToCString(m_Context, stack))
        {
            if (*stackStr)
            {
                message += '\n';
                message += stackStr;
            }
            JS_FreeCString(m_Context, stackStr);
        }
    }
    JS_FreeValue(m_Context, stack);
    JS_FreeValue(m_Context, exc);
    return message.empty() ? std::string("Unknown JS exception") : message;
}

bool QuickJsRuntime::DrainMicrotasks(std::string& outError)
{
    if (!m_Runtime)
        return true;
    for (;;)
    {
        JSContext* jobCtx = nullptr;
        const int rc = JS_ExecutePendingJob(m_Runtime, &jobCtx);
        if (rc == 0)
        {
            if (!m_UnhandledRejection.empty())
            {
                outError = std::move(m_UnhandledRejection);
                m_UnhandledRejection.clear();
                return false;
            }
            return true;
        }
        if (rc < 0)
        {
            if (jobCtx)
            {
                JSValue exc = JS_GetException(jobCtx);
                const char* str = JS_ToCString(jobCtx, exc);
                outError = str ? std::string(str) : std::string("JS microtask exception");
                if (str)
                    JS_FreeCString(jobCtx, str);
                JS_FreeValue(jobCtx, exc);
            }
            else
            {
                outError = "JS microtask execution failed";
            }
            return false;
        }
    }
}

bool QuickJsRuntime::EvaluateModuleFile(const std::filesystem::path& entryPath, std::string& outError)
{
    if (!m_Context)
    {
        outError = "QuickJsRuntime not initialized.";
        return false;
    }

    const std::filesystem::path normalized = entryPath.lexically_normal();
    if (IsHtmlExt(LowerExt(normalized)))
        return EvaluateHtmlFile(normalized, outError);

#ifdef GE_THREEJS_USE_JSC
    if (!std::filesystem::exists(normalized))
    {
        outError = "Cannot open module file: " + normalized.string();
        return false;
    }
    const auto evalStart = std::chrono::steady_clock::now();
    JSValue exportsVal = LoadOrGetModuleJsc(normalized.string(), normalized.string());
    if (JS_IsException(exportsVal))
    {
        outError = ConsumeException();
        return false;
    }
    JS_FreeValue(m_Context, exportsVal);
    const bool ok = DrainMicrotasks(outError);
    const double elapsedMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - evalStart).count();
    Logger::Log::Info("[JSC] Module '{}' ready in {:.1f}ms", normalized.filename().string(), elapsedMs);
    return ok;
#else
    const auto evalStart = std::chrono::steady_clock::now();
    g_BytecodeStats = {};
    const std::string filename = normalized.string();
    uint64_t fileSize = 0;
    int64_t mtimeNs = 0;
    std::filesystem::path cacheFile;
    JSValue compiled = JS_UNDEFINED;
    if (GetFileSig(normalized, fileSize, mtimeNs) && fileSize >= 2048u)
    {
        cacheFile = MakeBytecodeCachePath(m_Config, normalized, filename, fileSize, mtimeNs);
        compiled = TryLoadModuleBytecode(m_Context, cacheFile, fileSize, mtimeNs);
    }
    if (JS_IsUndefined(compiled))
    {
        std::string source;
        if (!ReadUtf8File(normalized, source, outError))
            return false;
        if (IsTypeScriptExt(LowerExt(normalized)))
            source = StripTypeScriptTypes(source);

        compiled = JS_Eval(m_Context, source.data(), source.size(), filename.c_str(),
                           JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(compiled))
        {
            outError = ConsumeException();
            return false;
        }
        if (!cacheFile.empty())
        {
            ++g_BytecodeStats.Misses;
            SaveModuleBytecode(m_Context, cacheFile, fileSize, mtimeNs, compiled);
        }
    }

    auto* mod = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(compiled));
    JSValue meta = JS_GetImportMeta(m_Context, mod);
    if (!JS_IsException(meta))
    {
        const std::string url = "file://" + filename;
        JS_DefinePropertyValueStr(m_Context, meta, "url", JS_NewString(m_Context, url.c_str()), JS_PROP_C_W_E);
        JS_FreeValue(m_Context, meta);
    }

    if (JS_ResolveModule(m_Context, compiled) < 0)
    {
        JS_FreeValue(m_Context, compiled);
        outError = ConsumeException();
        return false;
    }

    const auto evalDoneResolve = std::chrono::steady_clock::now();
    JSValue result = JS_EvalFunction(m_Context, compiled);
    if (JS_IsException(result))
    {
        outError = ConsumeException();
        return false;
    }
    JS_FreeValue(m_Context, result);
    const bool ok = DrainMicrotasks(outError);
    const auto evalEnd = std::chrono::steady_clock::now();
    const double resolveMs = std::chrono::duration<double, std::milli>(evalDoneResolve - evalStart).count();
    const double execMs = std::chrono::duration<double, std::milli>(evalEnd - evalDoneResolve).count();
    Logger::Log::Info("[QuickJS] Module '{}' ready: compile/resolve={:.1f}ms exec={:.1f}ms (bytecode hits={} misses={} writes={} read={:.1f}MB written={:.1f}MB)",
                      normalized.filename().string(), resolveMs, execMs,
                      g_BytecodeStats.Hits, g_BytecodeStats.Misses, g_BytecodeStats.Writes,
                      g_BytecodeStats.BytesRead / (1024.0 * 1024.0), g_BytecodeStats.BytesWritten / (1024.0 * 1024.0));
    return ok;
#endif
}

bool QuickJsRuntime::EvaluateHtmlFile(const std::filesystem::path& htmlPath, std::string& outError)
{
    if (!m_Context)
    {
        outError = "QuickJsRuntime not initialized.";
        return false;
    }

    const std::filesystem::path normalized = htmlPath.lexically_normal();
    std::string html;
    if (!ReadUtf8File(normalized, html, outError))
        return false;

    const std::string title = ExtractTagInnerHtml(html, "title");
    std::string bodyHtml = ExtractTagInnerHtml(html, "body");
    if (bodyHtml.empty())
        bodyHtml = StripTagBlocks(html, "head");
    bodyHtml = StripTagBlocks(bodyHtml, "script");
    bodyHtml = StripTagBlocks(bodyHtml, "style");

    const std::string fileUrl = "file://" + normalized.generic_string();
    const std::string setupJs = "globalThis.location.href = " + nlohmann::json(fileUrl).dump() + ";\n" +
                                "globalThis.location.pathname = " +
                                nlohmann::json(normalized.generic_string()).dump() + ";\n" +
                                "globalThis.document.title = " + nlohmann::json(title).dump() + ";\n" +
                                "globalThis.document.body.innerHTML = " + nlohmann::json(bodyHtml).dump() + ";\n";
    if (!EvaluateScript(setupJs, "<html-dom-init>", outError))
        return false;

    const std::filesystem::path baseDir = normalized.parent_path();
    m_ImportMap.clear();
    m_ImportMapBaseDir = baseDir;
    const std::string htmlFilename = normalized.string();
    const std::vector<HtmlScriptTag> scripts = ExtractHtmlScripts(html);
    for (size_t idx = 0; idx < scripts.size(); ++idx)
    {
        const HtmlScriptTag& script = scripts[idx];
        const std::string type = NormalizeTrimmedLower(script.Type);
        if (type == "importmap")
        {
            const nlohmann::json parsed = nlohmann::json::parse(script.Body, nullptr, /*allow_exceptions=*/false);
            if (parsed.is_object() && parsed.contains("imports") && parsed["imports"].is_object())
            {
                for (const auto& [spec, targetVal] : parsed["imports"].items())
                {
                    if (!targetVal.is_string())
                        continue;
                    const std::string target = targetVal.get<std::string>();
                    if (target.empty())
                        continue;
                    if (target.rfind("http://", 0) == 0 || target.rfind("https://", 0) == 0)
                    {
                        std::string remapped;
                        if (TryRemapCdnThreeSpecifier(target, remapped))
                            m_ImportMap[spec] = std::move(remapped);
                        continue;
                    }
                    m_ImportMap[spec] = target;
                }
            }
            continue;
        }
        const bool isModule = (type == "module");
        const bool isClassic = type.empty() || type == "text/javascript" || type == "application/javascript" ||
                               type == "text/ecmascript" || type == "application/ecmascript";
        if (!isModule && !isClassic)
            continue;

        if (!script.Src.empty())
        {
            std::string cleanSrc = StripQueryAndHash(script.Src);
            if (cleanSrc.rfind("file://", 0) == 0)
                cleanSrc = cleanSrc.substr(7);
            const std::filesystem::path srcPath = (baseDir / cleanSrc).lexically_normal();
            if (isModule)
            {
                if (!EvaluateModuleFile(srcPath, outError))
                    return false;
            }
            else
            {
                std::string srcCode;
                if (!ReadUtf8File(srcPath, srcCode, outError))
                    return false;
                if (!EvaluateScript(srcCode, srcPath.string().c_str(), outError))
                    return false;
            }
            continue;
        }

        const std::string scriptLabel = htmlFilename + "#script" + std::to_string(idx);
        if (isModule)
        {
#ifdef GE_THREEJS_USE_JSC
            const std::string wrapped = "(function(__luciaRequire, __exports, __luciaMeta) {\n'use strict';\n" +
                                        TransformEsmToFactoryBody(script.Body) + "\n})";
            JSValue factoryVal =
                JS_Eval(m_Context, wrapped.data(), wrapped.size(), scriptLabel.c_str(), JS_EVAL_TYPE_GLOBAL);
            if (JS_IsException(factoryVal))
            {
                outError = ConsumeException();
                return false;
            }
            const std::string reqHelperExpr =
                "(function(base){ return function(s){ return __luciaRequireNative(base, s); }; })(" +
                nlohmann::json(htmlFilename).dump() + ")";
            JSValue reqFn = JS_Eval(m_Context, reqHelperExpr.data(), reqHelperExpr.size(), "<require-bind>",
                                    JS_EVAL_TYPE_GLOBAL);
            if (JS_IsException(reqFn))
            {
                JS_FreeValue(m_Context, factoryVal);
                outError = ConsumeException();
                return false;
            }
            JSValue exportsObj = JS_NewObject(m_Context);
            JSValue metaObj = JS_NewObject(m_Context);
            JS_SetPropertyStr(m_Context, metaObj, "url", JS_NewString(m_Context, fileUrl.c_str()));
            JSValue callArgs[3] = {reqFn, exportsObj, metaObj};
            JSValue callRes = JS_Call(m_Context, factoryVal, JS_UNDEFINED, 3, callArgs);
            JS_FreeValue(m_Context, reqFn);
            JS_FreeValue(m_Context, exportsObj);
            JS_FreeValue(m_Context, metaObj);
            JS_FreeValue(m_Context, factoryVal);
            if (JS_IsException(callRes))
            {
                outError = ConsumeException();
                return false;
            }
            JS_FreeValue(m_Context, callRes);
            if (!DrainMicrotasks(outError))
                return false;
#else
            JSValue compiled = JS_Eval(m_Context, script.Body.data(), script.Body.size(), scriptLabel.c_str(),
                                       JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
            if (JS_IsException(compiled))
            {
                outError = ConsumeException();
                return false;
            }
            auto* mod = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(compiled));
            JSValue meta = JS_GetImportMeta(m_Context, mod);
            if (!JS_IsException(meta))
            {
                JS_DefinePropertyValueStr(m_Context, meta, "url", JS_NewString(m_Context, fileUrl.c_str()),
                                          JS_PROP_C_W_E);
                JS_FreeValue(m_Context, meta);
            }
            if (JS_ResolveModule(m_Context, compiled) < 0)
            {
                JS_FreeValue(m_Context, compiled);
                outError = ConsumeException();
                return false;
            }
            JSValue res = JS_EvalFunction(m_Context, compiled);
            if (JS_IsException(res))
            {
                outError = ConsumeException();
                return false;
            }
            JS_FreeValue(m_Context, res);
            if (!DrainMicrotasks(outError))
                return false;
#endif
        }
        else
        {
            if (!EvaluateScript(script.Body, scriptLabel.c_str(), outError))
                return false;
        }
    }

    return DrainMicrotasks(outError);
}

bool QuickJsRuntime::EvaluateScript(std::string_view source, const char* filename, std::string& outError)
{
    if (!m_Context)
    {
        outError = "QuickJsRuntime not initialized.";
        return false;
    }
    const std::string src(source);
    JSValue result = JS_Eval(m_Context, src.c_str(), src.size(), filename ? filename : "<eval>", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(result))
    {
        outError = ConsumeException();
        return false;
    }
    JS_FreeValue(m_Context, result);
    return DrainMicrotasks(outError);
}

} // namespace GameEngine::ThreeJsRuntime
