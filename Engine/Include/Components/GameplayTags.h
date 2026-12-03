#pragma once

#include "Types/StringUtils.h"

#include <span>
#include <string_view>

namespace GameEngine::Components
{
// Space-separated dotted names, compared with ordinal, case-sensitive matching.
struct GameplayTags
{
    char Names[256]{}; // @ge-managed-property

    /// Adds one valid name. A duplicate leaves the collection unchanged.
    bool TryAdd(std::string_view name)
    {
        if (!IsValidName(name) || Contains(name, true))
            return false;
        auto length = FixedStringView(Names).size();
        const auto start = length + (length != 0);
        if (start >= sizeof(Names) || name.size() >= sizeof(Names) - start)
            return false;
        std::memmove(Names + start, name.data(), name.size());
        if (length)
            Names[length] = ' ';
        Names[start + name.size()] = 0;
        return true;
    }

    /// Removes only the exact authored name.
    bool Remove(std::string_view name)
    {
        if (!IsValidName(name))
            return false;
        const auto names = FixedStringView(Names);
        for (size_t start = 0; start < names.size();)
        {
            const auto end = names.find(' ', start);
            if (names.substr(start, end - start) == name)
            {
                size_t length = start ? start - 1 : 0;
                if (end != names.npos)
                {
                    const auto count = names.size() - end - 1;
                    std::memmove(Names + start, Names + end + 1, count);
                    length = start + count;
                }
                std::fill(Names + length, std::end(Names), '\0');
                return true;
            }
            if (end == names.npos)
                break;
            start = end + 1;
        }
        return false;
    }

    /// Replaces all names atomically. Duplicate names are stored once.
    bool TryAssign(std::string_view names)
    {
        GameplayTags result{};
        while (!names.empty())
        {
            auto end = names.find(' ');
            auto name = names.substr(0, end);
            if (!result.Contains(name, true) && !result.TryAdd(name))
                return false;
            if (end == names.npos)
                break;
            names.remove_prefix(end + 1);
            if (names.empty())
                return false;
        }
        *this = result;
        return true;
    }

    [[nodiscard]] bool Contains(std::string_view query, bool exact = false) const
    {
        if (!IsValidName(query))
            return false;

        auto remaining = FixedStringView(Names);
        while (!remaining.empty())
        {
            const auto separator = remaining.find(' ');
            const auto name = remaining.substr(0, separator);
            if (IsValidName(name) && (name == query ||
                (!exact && name.size() > query.size() && name.starts_with(query) && name[query.size()] == '.')))
                return true;
            if (separator == std::string_view::npos)
                break;
            remaining.remove_prefix(separator + 1);
        }
        return false;
    }

    /// True if every query matches. An empty query set matches all collections.
    [[nodiscard]] bool ContainsAll(std::span<const std::string_view> queries, bool exact = false) const
    {
        return std::ranges::all_of(queries, [&](auto name) { return Contains(name, exact); });
    }

    /// True if at least one query matches.
    [[nodiscard]] bool ContainsAny(std::span<const std::string_view> queries, bool exact = false) const
    {
        return std::ranges::any_of(queries, [&](auto name) { return Contains(name, exact); });
    }

    [[nodiscard]] static bool IsValidName(std::string_view name)
    {
        bool needsSegment = true;
        for (const char c : name)
        {
            if (c == '.')
            {
                if (needsSegment)
                    return false;
                needsSegment = true;
                continue;
            }

            if (!(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z') &&
                !(c >= '0' && c <= '9') && c != '_')
                return false;
            needsSegment = false;
        }
        return !needsSegment;
    }
};
} // namespace GameEngine::Components
