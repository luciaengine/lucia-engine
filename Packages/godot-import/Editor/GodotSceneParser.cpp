#include "GodotSceneParser.h"

#include "GodotValueParser.h"
#include "Types/ParseNumber.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <fstream>
#include <sstream>
#include <utility>
#include <vector>

namespace GameEngine::GodotImport
{
namespace
{

using AttributeList = std::vector<std::pair<std::string, std::string>>;

bool ReadTextFile(const std::filesystem::path& path, std::string& outText)
{
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open())
        return false;
    std::ostringstream buffer;
    buffer << file.rdbuf();
    outText = buffer.str();
    return true;
}

bool ParseSectionHeader(std::string_view line, std::string& outTag, AttributeList& outAttrs)
{
    const std::string_view trimmed = TrimWhitespaceView(line);
    if (trimmed.size() < 2 || trimmed.front() != '[' || trimmed.back() != ']')
        return false;

    const std::string_view inner = TrimWhitespaceView(trimmed.substr(1, trimmed.size() - 2));
    if (inner.empty())
        return false;

    size_t pos = 0;
    while (pos < inner.size() && inner[pos] != ' ' && inner[pos] != '\t')
        ++pos;
    outTag.assign(inner.substr(0, pos));
    outAttrs.clear();

    while (pos < inner.size())
    {
        while (pos < inner.size() && (inner[pos] == ' ' || inner[pos] == '\t'))
            ++pos;
        if (pos >= inner.size())
            break;

        const size_t keyStart = pos;
        while (pos < inner.size() && inner[pos] != '=' && inner[pos] != ' ' && inner[pos] != '\t')
            ++pos;
        const std::string key(inner.substr(keyStart, pos - keyStart));

        while (pos < inner.size() && (inner[pos] == ' ' || inner[pos] == '\t'))
            ++pos;
        if (pos >= inner.size() || inner[pos] != '=')
            continue;
        ++pos;
        while (pos < inner.size() && (inner[pos] == ' ' || inner[pos] == '\t'))
            ++pos;

        std::string rawVal;
        if (pos < inner.size() && inner[pos] == '"')
        {
            const size_t valStart = pos++;
            while (pos < inner.size())
            {
                if (inner[pos] == '\\' && pos + 1 < inner.size())
                {
                    pos += 2;
                    continue;
                }
                if (inner[pos] == '"')
                {
                    ++pos;
                    break;
                }
                ++pos;
            }
            rawVal.assign(inner.substr(valStart, pos - valStart));
        }
        else
        {
            const size_t valStart = pos;
            int parenDepth = 0;
            int bracketDepth = 0;
            while (pos < inner.size())
            {
                const char ch = inner[pos];
                if (ch == '"')
                {
                    ++pos;
                    while (pos < inner.size())
                    {
                        if (inner[pos] == '\\' && pos + 1 < inner.size())
                        {
                            pos += 2;
                            continue;
                        }
                        if (inner[pos] == '"')
                        {
                            ++pos;
                            break;
                        }
                        ++pos;
                    }
                    continue;
                }
                if (ch == '(') ++parenDepth;
                else if (ch == ')') --parenDepth;
                else if (ch == '[') ++bracketDepth;
                else if (ch == ']') --bracketDepth;
                else if ((ch == ' ' || ch == '\t') && parenDepth <= 0 && bracketDepth <= 0)
                    break;
                ++pos;
            }
            rawVal.assign(inner.substr(valStart, pos - valStart));
        }
        outAttrs.emplace_back(key, std::move(rawVal));
    }
    return true;
}

const std::string* FindAttr(const AttributeList& attrs, std::string_view key)
{
    for (const auto& [k, v] : attrs)
    {
        if (k == key)
            return &v;
    }
    return nullptr;
}

std::string AttrString(const AttributeList& attrs, std::string_view key)
{
    const std::string* raw = FindAttr(attrs, key);
    if (!raw)
        return {};
    std::string out;
    if (ParseGodotQuotedString(*raw, out))
        return out;
    return *raw;
}

struct DelimiterBalance
{
    int Paren = 0;
    int Bracket = 0;
    int Brace = 0;
    bool InString = false;

    void Update(std::string_view line)
    {
        for (size_t i = 0; i < line.size(); ++i)
        {
            const char ch = line[i];
            if (InString)
            {
                if (ch == '\\' && i + 1 < line.size())
                {
                    ++i;
                    continue;
                }
                if (ch == '"')
                    InString = false;
                continue;
            }
            if (ch == '"')
                InString = true;
            else if (ch == '(') ++Paren;
            else if (ch == ')') --Paren;
            else if (ch == '[') ++Bracket;
            else if (ch == ']') --Bracket;
            else if (ch == '{') ++Brace;
            else if (ch == '}') --Brace;
        }
    }

    bool IsBalanced() const { return !InString && Paren <= 0 && Bracket <= 0 && Brace <= 0; }
};

void ParsePropertyLine(std::string_view line, std::istringstream& stream, GodotPropertyMap& outProps)
{
    const size_t eqPos = line.find('=');
    if (eqPos == std::string_view::npos)
        return;
    const std::string key(TrimWhitespaceView(line.substr(0, eqPos)));
    if (key.empty())
        return;

    std::string valueText(TrimWhitespaceView(line.substr(eqPos + 1)));
    DelimiterBalance balance;
    balance.Update(valueText);
    std::string contLine;
    while (!balance.IsBalanced() && std::getline(stream, contLine))
    {
        valueText.push_back('\n');
        valueText.append(contLine);
        balance.Update(contLine);
    }

    GodotValue value;
    if (ParseGodotValue(valueText, value))
        outProps.InsertOrAssign(key, std::move(value));
}

bool ParseExtResourceAttrs(const AttributeList& attrs, GodotExtResource& out)
{
    out.Type = AttrString(attrs, "type");
    out.Uid = AttrString(attrs, "uid");
    out.Path = AttrString(attrs, "path");
    out.Id = AttrString(attrs, "id");
    return !out.Id.empty() && !out.Path.empty();
}

} // namespace

bool ParseGodotSceneText(std::string_view text, const std::filesystem::path& sourcePath,
                         GodotSceneDocument& outDoc, std::string* outError)
{
    outDoc = GodotSceneDocument{};
    outDoc.SourcePath = sourcePath;

    std::istringstream stream{std::string(text)};
    std::string line;
    std::string tag;
    AttributeList attrs;

    bool sawHeader = false;
    GodotPropertyMap* activeProps = nullptr;

    while (std::getline(stream, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::string_view trimmed = TrimWhitespaceView(line);
        if (trimmed.empty() || trimmed.front() == ';')
            continue;

        if (trimmed.front() == '[' && ParseSectionHeader(trimmed, tag, attrs))
        {
            activeProps = nullptr;
            if (tag == "gd_scene")
            {
                sawHeader = true;
                outDoc.Uid = AttrString(attrs, "uid");
                if (const std::string* fmt = FindAttr(attrs, "format"))
                    outDoc.Format = static_cast<int32_t>(GameEngine::ParseInt(*fmt).value_or(3));
            }
            else if (tag == "ext_resource")
            {
                GodotExtResource ext;
                if (ParseExtResourceAttrs(attrs, ext))
                    outDoc.ExtResources.push_back(std::move(ext));
            }
            else if (tag == "sub_resource")
            {
                GodotSubResource sub;
                sub.Type = AttrString(attrs, "type");
                sub.Id = AttrString(attrs, "id");
                outDoc.SubResources.push_back(std::move(sub));
                activeProps = &outDoc.SubResources.back().Properties;
            }
            else if (tag == "node")
            {
                GodotNode node;
                node.Name = AttrString(attrs, "name");
                node.Type = AttrString(attrs, "type");
                if (FindAttr(attrs, "parent") != nullptr)
                {
                    node.HasParent = true;
                    node.Parent = AttrString(attrs, "parent");
                }
                if (const std::string* inst = FindAttr(attrs, "instance"))
                {
                    GodotValue instVal;
                    if (ParseGodotValue(*inst, instVal))
                    {
                        if (const GodotExtResourceRef* ref = instVal.TryExtRef())
                            node.InstanceExtId = ref->Id;
                    }
                }
                if (const std::string* idx = FindAttr(attrs, "index"))
                    node.Index = static_cast<int32_t>(GameEngine::ParseInt(*idx).value_or(-1));
                outDoc.Nodes.push_back(std::move(node));
                activeProps = &outDoc.Nodes.back().Properties;
            }
            continue;
        }

        if (activeProps)
            ParsePropertyLine(trimmed, stream, *activeProps);
    }

    if (!sawHeader)
    {
        if (outError)
            *outError = "Not a valid Godot .tscn scene (missing [gd_scene] header): " + PathToUtf8(sourcePath);
        return false;
    }
    return true;
}

bool ParseGodotSceneFile(const std::filesystem::path& path,
                         GodotSceneDocument& outDoc, std::string* outError)
{
    std::string text;
    if (!ReadTextFile(path, text))
    {
        if (outError)
            *outError = "Failed to read Godot scene file: " + PathToUtf8(path);
        return false;
    }
    return ParseGodotSceneText(text, path, outDoc, outError);
}

bool ParseGodotResourceText(std::string_view text, const std::filesystem::path& sourcePath,
                            GodotResourceDocument& outDoc, std::string* outError)
{
    outDoc = GodotResourceDocument{};
    outDoc.SourcePath = sourcePath;

    std::istringstream stream{std::string(text)};
    std::string line;
    std::string tag;
    AttributeList attrs;

    bool sawHeader = false;
    GodotPropertyMap* activeProps = nullptr;

    while (std::getline(stream, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::string_view trimmed = TrimWhitespaceView(line);
        if (trimmed.empty() || trimmed.front() == ';')
            continue;

        if (trimmed.front() == '[' && ParseSectionHeader(trimmed, tag, attrs))
        {
            activeProps = nullptr;
            if (tag == "gd_resource")
            {
                sawHeader = true;
                outDoc.Type = AttrString(attrs, "type");
                outDoc.Uid = AttrString(attrs, "uid");
                if (const std::string* fmt = FindAttr(attrs, "format"))
                    outDoc.Format = static_cast<int32_t>(GameEngine::ParseInt(*fmt).value_or(3));
            }
            else if (tag == "ext_resource")
            {
                GodotExtResource ext;
                if (ParseExtResourceAttrs(attrs, ext))
                    outDoc.ExtResources.push_back(std::move(ext));
            }
            else if (tag == "sub_resource")
            {
                GodotSubResource sub;
                sub.Type = AttrString(attrs, "type");
                sub.Id = AttrString(attrs, "id");
                outDoc.SubResources.push_back(std::move(sub));
                activeProps = &outDoc.SubResources.back().Properties;
            }
            else if (tag == "resource")
            {
                activeProps = &outDoc.Properties;
            }
            continue;
        }

        if (activeProps)
            ParsePropertyLine(trimmed, stream, *activeProps);
    }

    if (!sawHeader)
    {
        if (outError)
            *outError = "Not a valid Godot .tres resource (missing [gd_resource] header): " + PathToUtf8(sourcePath);
        return false;
    }
    return true;
}

bool ParseGodotResourceFile(const std::filesystem::path& path,
                            GodotResourceDocument& outDoc, std::string* outError)
{
    std::string text;
    if (!ReadTextFile(path, text))
    {
        if (outError)
            *outError = "Failed to read Godot resource file: " + PathToUtf8(path);
        return false;
    }
    return ParseGodotResourceText(text, path, outDoc, outError);
}

} // namespace GameEngine::GodotImport
