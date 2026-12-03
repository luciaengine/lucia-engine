#include "ComponentTagRename.h"

#include "Components/GameplayTags.h"
#include "FileSystem/FileSystem.h"
#include "Scene/SceneValue.h"
#include "Types/PathUtils.h"

#include <fstream>
#include <iterator>

namespace GameEngine::Editor
{
namespace
{
bool Read(const std::filesystem::path& path, std::string& output)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        return false;
    output.assign(std::istreambuf_iterator<char>(stream), {});
    return !stream.bad();
}

bool Publish(const std::filesystem::path& path, const std::string& contents)
{
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec || !std::filesystem::is_regular_file(status))
        return false;
    const auto temp = FileSystem::MakeTemporarySiblingPath(path);
    std::ofstream stream(temp, std::ios::binary);
    stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    stream.close();
    if (stream)
    {
        std::filesystem::permissions(temp, status.permissions(), ec);
        if (!ec)
            return FileSystem::PublishFile(temp, path);
    }
    std::error_code ignored;
    std::filesystem::remove(temp, ignored);
    return false;
}

bool Rewrite(std::string_view input, std::string_view from, std::string_view to, std::string& output)
{
    bool entity = false;
    bool prefab = false;
    while (!input.empty())
    {
        const auto end = input.find('\n');
        const auto line = input.substr(0, end);
        const auto trimmed = TrimWhitespaceView(line);
        if (trimmed.starts_with('[') && trimmed.ends_with(']'))
        {
            const auto section = trimmed.substr(1, trimmed.find_first_of(" \t]") - 1);
            entity = section == "entity";
            prefab = section == "prefab";
        }
        const auto eq = trimmed.find('=');
        bool changed = false;
        if ((entity || prefab) && !trimmed.starts_with(';') && eq != trimmed.npos)
        {
            auto field = TrimWhitespaceView(trimmed.substr(0, eq));
            if (prefab)
            {
                const auto slash = field.find('/');
                if (slash != field.npos)
                    field = TrimWhitespaceView(field.substr(slash + 1));
            }
            const auto dot = field.find('.');
            if (dot != field.npos && EqualsIgnoreCase(TrimWhitespaceView(field.substr(0, dot)), "GameplayTags") &&
                EqualsIgnoreCase(TrimWhitespaceView(field.substr(dot + 1)), "Names"))
            {
                const auto value = TrimWhitespaceView(trimmed.substr(eq + 1));
                std::string names;
                Components::GameplayTags tags;
                if (!Scene::ParseQuotedString(value, names) || !tags.TryAssign(names) || tags.Contains(to, true))
                    return false;
                if (tags.Contains(from, true))
                {
                    if (!EditComponentTagName(tags, from, to))
                        return false;
                    const auto offset = static_cast<size_t>(value.data() - line.data());
                    output.append(line.substr(0, offset));
                    output.append(Scene::FormatQuoted(FixedStringView(tags.Names)));
                    output.append(line.substr(offset + value.size()));
                    changed = true;
                }
            }
        }
        if (!changed)
            output.append(line);
        if (end == input.npos)
            break;
        output.push_back('\n');
        input.remove_prefix(end + 1);
    }
    return true;
}
}

bool EditComponentTagName(Components::GameplayTags& tags, std::string_view from, std::string_view to)
{
    if (to.empty())
        return tags.Remove(from);

    Components::GameplayTags result{};
    for (auto name : Split(FixedStringView(tags.Names), ' '))
        if (!result.TryAdd(name == from ? to : name))
            return false;
    tags = result;
    return true;
}

bool PlanComponentTagFileEdits(const std::filesystem::path& root, std::string_view from, std::string_view to,
                               std::vector<ComponentTagFileEdit>& edits, std::string& error)
{
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
    {
        const auto extension = LowerCaseExtension(it->path());
        if (extension != ".scene" && extension != ".prefab")
            continue;
        if (!std::filesystem::is_regular_file(it->symlink_status(ec)))
            continue;
        ComponentTagFileEdit edit{.Path = it->path(), .Before = {}, .After = {}};
        if (!Read(edit.Path, edit.Before) || !Rewrite(edit.Before, from, to, edit.After))
        {
            error = "Could not update tags in " + edit.Path.filename().string() + ".";
            if (!to.empty())
                error += " Check whether the new name is taken or the saved tags are invalid or too long.";
            return false;
        }
        if (edit.Before != edit.After)
            edits.push_back(std::move(edit));
    }
    if (ec)
        error = "Could not read the project assets folder. " + ec.message();
    std::ranges::sort(edits, {}, &ComponentTagFileEdit::Path);
    return !ec;
}

bool ApplyComponentTagFileEdits(const std::vector<ComponentTagFileEdit>& edits, bool reverse, std::string& error)
{
    for (const auto& edit : edits)
    {
        std::string current;
        if (!Read(edit.Path, current) || current != (reverse ? edit.After : edit.Before))
        {
            error = edit.Path.filename().string() + " changed. Try the action again to refresh the preview.";
            return false;
        }
    }

    size_t written = 0;
    for (; written < edits.size(); ++written)
    {
        const auto& edit = edits[written];
        if (!Publish(edit.Path, reverse ? edit.Before : edit.After))
            break;
    }
    if (written == edits.size())
        return true;
    error = "Could not save " + edits[written].Path.filename().string() + ".";
    while (written > 0)
    {
        const auto& edit = edits[--written];
        if (!Publish(edit.Path, reverse ? edit.After : edit.Before))
            error += "\nCould not restore " + edit.Path.string() + ".";
    }
    return false;
}
}
