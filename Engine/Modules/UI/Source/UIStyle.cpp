#include "UI/UIStyle.h"

#include <limits>
#include <mutex>
#include <string>
#include <vector>

namespace GameEngine {

namespace
{
std::mutex& SpringTableMutex()
{
    static std::mutex s_Mutex;
    return s_Mutex;
}

std::vector<Math::SpringParams>& SpringTable()
{
    static std::vector<Math::SpringParams> s_Table{Math::SpringParams{}};
    return s_Table;
}
} // namespace

Math::SpringParams TransitionEntry::GetSpring() const
{
    std::lock_guard lock(SpringTableMutex());
    const auto& table = SpringTable();
    if (SpringParamsId < table.size())
        return table[SpringParamsId];
    return Math::SpringParams{};
}

void TransitionEntry::SetSpring(const Math::SpringParams& params)
{
    if (params == Math::SpringParams{})
    {
        SpringParamsId = 0;
        return;
    }
    std::lock_guard lock(SpringTableMutex());
    auto& table = SpringTable();
    for (size_t i = 1; i < table.size(); ++i)
    {
        if (table[i] == params)
        {
            SpringParamsId = static_cast<uint16_t>(i);
            return;
        }
    }
    if (table.size() <= std::numeric_limits<uint16_t>::max())
    {
        SpringParamsId = static_cast<uint16_t>(table.size());
        table.push_back(params);
    }
    else
    {
        SpringParamsId = 0;
    }
}

CustomPropertyScope::LookupStatus CustomPropertyScope::Lookup(StringId name, const Entry*& outValue) const
{
    outValue = nullptr;
    const CustomPropertyScope* cur = this;
    while (cur)
    {
        const Entry* v = cur->Local.Find(name);
        if (v)
        {
            if (v->Invalid)
                return LookupStatus::Invalid;
            outValue = v;
            return LookupStatus::Found;
        }
        cur = cur->Parent.get();
    }
    return LookupStatus::Missing;
}

} // namespace GameEngine
