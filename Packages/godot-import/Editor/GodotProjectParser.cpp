#include "GodotProjectParser.h"

#include "GodotValueParser.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>

namespace GameEngine::GodotImport
{
namespace
{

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

bool ExtractQuotedHeaderAttr(std::string_view line, std::string_view key, std::string& outValue)
{
    const std::string needle = std::string(key) + "=\"";
    const size_t pos = line.find(needle);
    if (pos == std::string_view::npos)
        return false;
    const size_t start = pos + needle.size();
    const size_t end = line.find('"', start);
    if (end == std::string_view::npos)
        return false;
    outValue.assign(line.substr(start, end - start));
    return true;
}

bool IsPathInsideRoot(const std::filesystem::path& candidate, const std::filesystem::path& root)
{
    std::error_code ec;
    const std::filesystem::path normRoot = root.lexically_normal();
    const std::filesystem::path normCand = candidate.lexically_normal();
    auto rootIt = normRoot.begin();
    auto candIt = normCand.begin();
    for (; rootIt != normRoot.end(); ++rootIt, ++candIt)
    {
        if (candIt == normCand.end() || *candIt != *rootIt)
            return false;
    }
    return true;
}

void IndexUidForFile(const GodotProjectInfo& project, const std::filesystem::path& filePath,
                     FlatMap<std::string, std::string>& uidMap)
{
    std::string text;
    if (!ReadTextFile(filePath, text))
        return;

    const std::string ext = ToLowerAscii(filePath.extension().string());
    if (ext == ".tscn" || ext == ".tres")
    {
        const size_t lineEnd = text.find('\n');
        const std::string_view firstLine(text.data(), lineEnd == std::string::npos ? text.size() : lineEnd);
        std::string uid;
        if (ExtractQuotedHeaderAttr(firstLine, "uid", uid) && !uid.empty())
            uidMap.InsertOrAssign(uid, MakeGodotResPath(project, filePath));
        return;
    }
    if (ext == ".import")
    {
        std::istringstream stream(text);
        std::string line;
        while (std::getline(stream, line))
        {
            const std::string_view trimmed = TrimWhitespaceView(line);
            if (trimmed.starts_with("uid="))
            {
                std::string uid;
                if (ParseGodotQuotedString(trimmed.substr(4), uid) && !uid.empty())
                {
                    std::filesystem::path target = filePath;
                    target.replace_extension(""); // foo.png.import -> foo.png
                    uidMap.InsertOrAssign(uid, MakeGodotResPath(project, target));
                }
                break;
            }
        }
    }
}

void ScanProjectFiles(GodotProjectInfo& info)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(info.ProjectRoot, ec))
        return;

    for (std::filesystem::recursive_directory_iterator it(info.ProjectRoot,
             std::filesystem::directory_options::skip_permission_denied, ec), end;
         it != end && !ec; it.increment(ec))
    {
        const std::filesystem::path& p = it->path();
        if (it->is_directory(ec))
        {
            const std::string name = p.filename().string();
            if (name == ".godot" || name == ".git")
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec))
            continue;
        const std::string ext = ToLowerAscii(p.extension().string());
        if (ext == ".tscn")
        {
            info.SceneFiles.push_back(p.lexically_normal());
            IndexUidForFile(info, p, info.UidToResPath);
        }
        else if (ext == ".tres" || ext == ".import")
        {
            IndexUidForFile(info, p, info.UidToResPath);
        }
    }

    std::sort(info.SceneFiles.begin(), info.SceneFiles.end());
}

void ParseProjectIni(const std::filesystem::path& iniPath, GodotProjectInfo& info)
{
    std::string text;
    if (!ReadTextFile(iniPath, text))
        return;

    std::istringstream stream(text);
    std::string line;
    std::string section;
    while (std::getline(stream, line))
    {
        const std::string_view trimmed = TrimWhitespaceView(line);
        if (trimmed.empty() || trimmed.front() == ';')
            continue;
        if (trimmed.front() == '[' && trimmed.back() == ']')
        {
            section.assign(TrimWhitespaceView(trimmed.substr(1, trimmed.size() - 2)));
            continue;
        }
        const size_t eqPos = trimmed.find('=');
        if (eqPos == std::string_view::npos)
            continue;
        const std::string_view key = TrimWhitespaceView(trimmed.substr(0, eqPos));
        const std::string_view rawVal = TrimWhitespaceView(trimmed.substr(eqPos + 1));

        GodotValue value;
        if (!ParseGodotValue(rawVal, value))
            continue;

        if (section == "application")
        {
            if (key == "config/name")
            {
                if (const std::string* s = value.TryString())
                    info.Name = *s;
            }
            else if (key == "run/main_scene")
            {
                if (const std::string* s = value.TryString())
                    info.MainSceneResPath = *s;
            }
        }
        else if (section == "rendering")
        {
            if (key == "environment/defaults/default_clear_color")
            {
                if (const ColorSRGB* c = value.TryColor())
                    info.DefaultClearColor = c->ToLinear();
            }
        }
    }
}

} // namespace

std::filesystem::path FindGodotProjectRoot(const std::filesystem::path& inputPath)
{
    if (inputPath.empty())
        return {};
    std::error_code ec;
    std::filesystem::path dir = std::filesystem::is_directory(inputPath, ec)
                                    ? inputPath
                                    : inputPath.parent_path();
    if (dir.empty())
        dir = ".";
    dir = std::filesystem::absolute(dir, ec).lexically_normal();

    std::filesystem::path cursor = dir;
    while (!cursor.empty())
    {
        if (std::filesystem::is_regular_file(cursor / "project.godot", ec))
            return cursor;
        const std::filesystem::path parent = cursor.parent_path();
        if (parent == cursor)
            break;
        cursor = parent;
    }
    return dir;
}

bool ParseGodotProject(const std::filesystem::path& inputPath, GodotProjectInfo& outInfo, std::string* outError)
{
    outInfo = GodotProjectInfo{};
    std::error_code ec;
    if (!std::filesystem::exists(inputPath, ec))
    {
        if (outError)
            *outError = "Godot path does not exist: " + PathToUtf8(inputPath);
        return false;
    }

    outInfo.ProjectRoot = FindGodotProjectRoot(inputPath);
    outInfo.Name = outInfo.ProjectRoot.filename().string();
    if (outInfo.Name.empty())
        outInfo.Name = "GodotProject";

    const std::filesystem::path iniPath = outInfo.ProjectRoot / "project.godot";
    if (std::filesystem::is_regular_file(iniPath, ec))
        ParseProjectIni(iniPath, outInfo);

    ScanProjectFiles(outInfo);
    return true;
}

std::string MakeGodotResPath(const GodotProjectInfo& project, const std::filesystem::path& filePath)
{
    std::error_code ec;
    const std::filesystem::path rel = std::filesystem::relative(filePath, project.ProjectRoot, ec);
    if (ec || rel.empty())
        return {};
    return "res://" + rel.generic_string();
}

std::filesystem::path ResolveGodotResourcePath(const GodotProjectInfo& project, std::string_view resourcePath)
{
    const std::string_view trimmed = TrimWhitespaceView(resourcePath);
    if (trimmed.empty())
        return {};

    if (trimmed.starts_with("uid://"))
    {
        const std::string* mapped = project.UidToResPath.Find(std::string(trimmed));
        if (!mapped)
            return {};
        return ResolveGodotResourcePath(project, *mapped);
    }

    if (trimmed.starts_with("res://"))
    {
        const std::string_view rel = trimmed.substr(6);
        const std::filesystem::path candidate = (project.ProjectRoot / PathFromUtf8(rel)).lexically_normal();
        if (!IsPathInsideRoot(candidate, project.ProjectRoot))
            return {};
        return candidate;
    }

    const std::filesystem::path candidate = PathFromUtf8(trimmed);
    if (candidate.is_absolute())
        return candidate.lexically_normal();

    const std::filesystem::path resolved = (project.ProjectRoot / candidate).lexically_normal();
    if (!IsPathInsideRoot(resolved, project.ProjectRoot))
        return {};
    return resolved;
}

} // namespace GameEngine::GodotImport
