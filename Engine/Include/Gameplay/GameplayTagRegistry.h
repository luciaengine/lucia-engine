#pragma once

#include "Components/GameplayTags.h"
#include "Types/FlatMap.h"
#include "Types/StringId.h"

namespace GameEngine
{
/// Canonical names and their ancestors. IDs are local lookup keys. Persist names.
class GameplayTagRegistry
{
  public:
    /// Resolves a name and registers each complete prefix. Zero denotes an invalid name.
    StringId Register(std::string_view name)
    {
        if (name.size() >= sizeof(Components::GameplayTags::Names) || !Components::GameplayTags::IsValidName(name))
            return 0;
        StringId id{};
        for (size_t end = 0; end < name.size();)
        {
            end = name.find('.', end);
            const auto prefix = name.substr(0, end);
            id = HashStringId(prefix);
            auto& stored = m_Names.GetOrInsert(id);
            if (!stored.empty() && stored != prefix)
                return 0;
            if (stored.empty())
                stored.assign(prefix);
            if (end == name.npos)
                break;
            ++end;
        }
        return id;
    }

    /// Resolves every authored name in a component, including its ancestors.
    bool RegisterCollection(const Components::GameplayTags& tags)
    {
        for (auto name : Split(FixedStringView(tags.Names), ' '))
            if (!Register(name))
                return false;
        return true;
    }

    /// The registered names, including implicit ancestors.
    const FlatMap<StringId, std::string>& Names() const { return m_Names; }

  private:
    FlatMap<StringId, std::string> m_Names;
};
}
