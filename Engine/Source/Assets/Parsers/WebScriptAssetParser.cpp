#include "Assets/Parsers/WebScriptAssetParser.h"

#include "AssetCore/DepEdge.h"
#include "Assets/AssetManager.h"
#include "Assets/ScriptAsset.h"
#include "FileSystem/SharedFileRead.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace GameEngine
{

namespace
{

std::string ToLowerCopy(std::string_view text)
{
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string_view TrimWs(std::string_view text)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
        text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
        text.remove_suffix(1);
    return text;
}

bool IsRemoteOrVirtualSpecifier(std::string_view raw)
{
    if (raw.empty() || raw.front() == '#')
        return true;
    const std::string lower = ToLowerCopy(raw);
    return lower.starts_with("http://") || lower.starts_with("https://") || lower.starts_with("//") ||
           lower.starts_with("data:") || lower.starts_with("blob:") || lower.starts_with("mailto:") ||
           lower.starts_with("javascript:") || lower.starts_with("about:");
}

bool IsRelativeOrFilePath(std::string_view spec)
{
    if (IsRemoteOrVirtualSpecifier(spec))
        return false;
    // Bare package specifiers without '.' or '/' (e.g. "three", "three/addons/...") are resolved
    // by importmaps or built-in bundles rather than project-relative file paths.
    if (spec.starts_with("./") || spec.starts_with("../") || spec.starts_with("/"))
        return true;
    if (spec.starts_with("file://"))
        return true;
    const size_t slash = spec.find('/');
    const size_t dot = spec.find('.');
    if (slash != std::string_view::npos || dot != std::string_view::npos)
    {
        // Reject bare "three/webgpu" style module names that carry no file extension and aren't ./ or ../.
        const std::string lower = ToLowerCopy(spec);
        if (lower == "three" || lower.starts_with("three/"))
            return false;
        return true;
    }
    return false;
}

std::string CleanSpecifierPath(std::string_view raw)
{
    raw = TrimWs(raw);
    if (raw.starts_with("file://"))
        raw.remove_prefix(7);
    const size_t q = raw.find_first_of("?#");
    if (q != std::string_view::npos)
        raw = raw.substr(0, q);
    return std::string(raw);
}

void EmitResolvedTarget(const GUID& referrer,
                        const std::filesystem::path& baseDir,
                        std::string_view rawSpecifier,
                        std::unordered_set<std::string>& seenPaths,
                        uint32_t& ordinal,
                        DepEdgeSink& sink)
{
    const std::string cleaned = CleanSpecifierPath(rawSpecifier);
    if (cleaned.empty() || !IsRelativeOrFilePath(cleaned))
        return;

    std::filesystem::path candidate = PathFromUtf8(cleaned);
    if (candidate.is_relative() && !baseDir.empty())
        candidate = (baseDir / candidate).lexically_normal();
    else
        candidate = candidate.lexically_normal();

    std::error_code ec;
    if (cleaned.back() == '/' || std::filesystem::is_directory(candidate, ec))
    {
        if (std::filesystem::is_directory(candidate, ec))
        {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(candidate, ec))
            {
                if (ec)
                {
                    ec.clear();
                    continue;
                }
                if (!entry.is_regular_file(ec))
                    continue;
                const std::string norm = PathToUtf8(entry.path().lexically_normal());
                if (seenPaths.insert(norm).second)
                {
                    DepEdge edge;
                    edge.Referrer = referrer;
                    edge.Kind = DepEdgeKind::Other;
                    edge.TargetPath = norm;
                    edge.FieldLocator = "webRef[" + std::to_string(ordinal) + "]";
                    edge.Ordinal = ordinal++;
                    if (IsValidDepEdge(edge))
                        sink.Emit(std::move(edge));
                }
            }
        }
        return;
    }

    if (!std::filesystem::is_regular_file(candidate, ec) && !candidate.has_extension())
    {
        for (const char* ext : {".js", ".mjs"})
        {
            const std::filesystem::path withExt = PathFromUtf8(PathToUtf8(candidate) + ext);
            if (std::filesystem::is_regular_file(withExt, ec))
            {
                candidate = withExt;
                break;
            }
        }
    }

    const std::string norm = PathToUtf8(candidate.lexically_normal());
    if (norm.empty() || !seenPaths.insert(norm).second)
        return;

    DepEdge edge;
    edge.Referrer = referrer;
    edge.Kind = DepEdgeKind::Other;
    edge.TargetPath = norm;
    edge.FieldLocator = "webRef[" + std::to_string(ordinal) + "]";
    edge.Ordinal = ordinal++;
    if (IsValidDepEdge(edge))
        sink.Emit(std::move(edge));
}

std::string FindHtmlAttr(std::string_view tagBody, std::string_view attrName)
{
    const std::string lowerBody = ToLowerCopy(tagBody);
    const std::string lowerAttr = ToLowerCopy(attrName);
    size_t pos = 0;
    while ((pos = lowerBody.find(lowerAttr, pos)) != std::string::npos)
    {
        const bool boundary = (pos == 0) || std::isspace(static_cast<unsigned char>(lowerBody[pos - 1]));
        size_t cur = pos + lowerAttr.size();
        while (cur < lowerBody.size() && std::isspace(static_cast<unsigned char>(lowerBody[cur])))
            ++cur;
        if (!boundary || cur >= lowerBody.size() || lowerBody[cur] != '=')
        {
            pos += lowerAttr.size();
            continue;
        }
        ++cur;
        while (cur < tagBody.size() && std::isspace(static_cast<unsigned char>(tagBody[cur])))
            ++cur;
        if (cur >= tagBody.size())
            return {};
        const char q = tagBody[cur];
        if (q == '"' || q == '\'')
        {
            const size_t end = tagBody.find(q, cur + 1);
            if (end != std::string_view::npos)
                return std::string(tagBody.substr(cur + 1, end - (cur + 1)));
            return {};
        }
        size_t end = cur;
        while (end < tagBody.size() && !std::isspace(static_cast<unsigned char>(tagBody[end])) &&
               tagBody[end] != '>')
        {
            ++end;
        }
        return std::string(tagBody.substr(cur, end - cur));
    }
    return {};
}

bool ReadQuotedString(std::string_view code, size_t& ioPos, std::string& outValue)
{
    while (ioPos < code.size() && std::isspace(static_cast<unsigned char>(code[ioPos])))
        ++ioPos;
    if (ioPos >= code.size())
        return false;
    const char quote = code[ioPos];
    if (quote != '\'' && quote != '"' && quote != '`')
        return false;
    ++ioPos;
    std::string val;
    while (ioPos < code.size())
    {
        const char ch = code[ioPos++];
        if (ch == '\\' && ioPos < code.size())
        {
            val.push_back(code[ioPos++]);
            continue;
        }
        if (ch == quote)
        {
            if (quote == '`' && val.find("${") != std::string::npos)
                return false;
            outValue = std::move(val);
            return true;
        }
        val.push_back(ch);
    }
    return false;
}

void ExtractJsDependencies(const GUID& referrer,
                           const std::filesystem::path& baseDir,
                           std::string_view code,
                           std::unordered_set<std::string>& seenPaths,
                           uint32_t& ordinal,
                           DepEdgeSink& sink)
{
    auto isIdentChar = [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '$'; };

    for (size_t i = 0; i < code.size();)
    {
        // Skip comments and string literals not anchored to keywords.
        if (code[i] == '/' && i + 1 < code.size())
        {
            if (code[i + 1] == '/')
            {
                const size_t nl = code.find('\n', i + 2);
                i = (nl == std::string_view::npos) ? code.size() : (nl + 1);
                continue;
            }
            if (code[i + 1] == '*')
            {
                const size_t close = code.find("*/", i + 2);
                i = (close == std::string_view::npos) ? code.size() : (close + 2);
                continue;
            }
        }
        if (code[i] == '\'' || code[i] == '"' || code[i] == '`')
        {
            std::string dummy;
            (void)ReadQuotedString(code, i, dummy);
            continue;
        }

        auto matchKeyword = [&](std::string_view kw) -> bool {
            if (i + kw.size() > code.size() || code.substr(i, kw.size()) != kw)
                return false;
            const bool leftOk = (i == 0) || !isIdentChar(static_cast<unsigned char>(code[i - 1]));
            const bool rightOk =
                (i + kw.size() == code.size()) || !isIdentChar(static_cast<unsigned char>(code[i + kw.size()]));
            return leftOk && rightOk;
        };

        if (matchKeyword("from"))
        {
            size_t j = i + 4;
            std::string spec;
            if (ReadQuotedString(code, j, spec))
            {
                EmitResolvedTarget(referrer, baseDir, spec, seenPaths, ordinal, sink);
                i = j;
                continue;
            }
        }
        else if (matchKeyword("import"))
        {
            size_t j = i + 6;
            while (j < code.size() && std::isspace(static_cast<unsigned char>(code[j])))
                ++j;
            if (j < code.size() && code[j] == '(')
            {
                ++j;
                std::string spec;
                if (ReadQuotedString(code, j, spec))
                    EmitResolvedTarget(referrer, baseDir, spec, seenPaths, ordinal, sink);
            }
            else if (j < code.size() && (code[j] == '\'' || code[j] == '"'))
            {
                std::string spec;
                if (ReadQuotedString(code, j, spec))
                    EmitResolvedTarget(referrer, baseDir, spec, seenPaths, ordinal, sink);
            }
            i += 6;
            continue;
        }
        else if (matchKeyword("fetch"))
        {
            size_t j = i + 5;
            while (j < code.size() && std::isspace(static_cast<unsigned char>(code[j])))
                ++j;
            if (j < code.size() && code[j] == '(')
            {
                ++j;
                std::string spec;
                if (ReadQuotedString(code, j, spec))
                    EmitResolvedTarget(referrer, baseDir, spec, seenPaths, ordinal, sink);
            }
            i += 5;
            continue;
        }
        else if (matchKeyword("URL"))
        {
            size_t j = i + 3;
            while (j < code.size() && std::isspace(static_cast<unsigned char>(code[j])))
                ++j;
            if (j < code.size() && code[j] == '(')
            {
                ++j;
                std::string spec;
                if (ReadQuotedString(code, j, spec))
                    EmitResolvedTarget(referrer, baseDir, spec, seenPaths, ordinal, sink);
            }
            i += 3;
            continue;
        }

        ++i;
    }
}

void ExtractHtmlDependencies(const GUID& referrer,
                             const std::filesystem::path& baseDir,
                             std::string_view html,
                             std::unordered_set<std::string>& seenPaths,
                             uint32_t& ordinal,
                             DepEdgeSink& sink)
{
    const std::string lower = ToLowerCopy(html);
    size_t pos = 0;
    while (pos < html.size())
    {
        const size_t lt = lower.find('<', pos);
        if (lt == std::string::npos)
            break;
        const size_t gt = html.find('>', lt + 1);
        if (gt == std::string::npos)
            break;

        const std::string_view lowerTag(lower.data() + lt, gt - lt + 1);
        const std::string_view rawTag = html.substr(lt, gt - lt + 1);

        if (lowerTag.starts_with("<link") &&
            (lowerTag.size() == 5 || std::isspace(static_cast<unsigned char>(lowerTag[5]))))
        {
            const std::string href = FindHtmlAttr(rawTag, "href");
            if (!href.empty())
                EmitResolvedTarget(referrer, baseDir, href, seenPaths, ordinal, sink);
            pos = gt + 1;
            continue;
        }

        if (lowerTag.starts_with("<script") &&
            (lowerTag.size() == 7 || std::isspace(static_cast<unsigned char>(lowerTag[7])) || lowerTag[7] == '>'))
        {
            const std::string src = FindHtmlAttr(rawTag, "src");
            if (!src.empty())
                EmitResolvedTarget(referrer, baseDir, src, seenPaths, ordinal, sink);

            const std::string type = ToLowerCopy(FindHtmlAttr(rawTag, "type"));
            const size_t closeTag = lower.find("</script>", gt + 1);
            if (closeTag != std::string::npos)
            {
                const std::string_view body = html.substr(gt + 1, closeTag - (gt + 1));
                if (type == "importmap")
                {
                    const nlohmann::json jsonMap = nlohmann::json::parse(body, nullptr, /*allow_exceptions=*/false);
                    if (jsonMap.is_object() && jsonMap.contains("imports") && jsonMap["imports"].is_object())
                    {
                        for (auto it = jsonMap["imports"].begin(); it != jsonMap["imports"].end(); ++it)
                        {
                            if (it.value().is_string())
                                EmitResolvedTarget(referrer, baseDir, it.value().get<std::string>(), seenPaths, ordinal,
                                                   sink);
                        }
                    }
                }
                else if (src.empty())
                {
                    ExtractJsDependencies(referrer, baseDir, body, seenPaths, ordinal, sink);
                }
                pos = closeTag + 9;
                continue;
            }
        }

        pos = gt + 1;
    }
}

} // namespace

std::vector<std::string> WebScriptAssetParser::GetSupportedExtensions() const
{
    return {".html", ".htm", ".js", ".mjs"};
}

AssetParseResult WebScriptAssetParser::Parse(const AssetMetadata& metadata,
                                             [[maybe_unused]] AssetManager& assetManager)
{
    return AssetParseResult(std::make_shared<ScriptAsset>(metadata.Guid, metadata.Path));
}

bool WebScriptAssetParser::ExtractDependencies(const GUID& referrer,
                                                 const AssetMetadata& metadata,
                                                 DepEdgeSink& sink) const
{
    String source;
    if (!ReadFileTextShared(metadata.Path, source))
        return false;

    const std::string ext = LowerCaseExtension(metadata.Path);
    const std::filesystem::path baseDir = metadata.Path.parent_path();
    std::unordered_set<std::string> seenPaths;
    uint32_t ordinal = 0;

    if (ext == ".html" || ext == ".htm")
        ExtractHtmlDependencies(referrer, baseDir, source, seenPaths, ordinal, sink);
    else
        ExtractJsDependencies(referrer, baseDir, source, seenPaths, ordinal, sink);

    return true;
}

} // namespace GameEngine
