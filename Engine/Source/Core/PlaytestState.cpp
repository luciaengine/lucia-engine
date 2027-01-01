#include "Core/PlaytestState.h"

#include "Platform/PlaytestScriptApi.h"
#include "Types/StringUtils.h"
#include "Types/Utf8.h"

#include <algorithm>

namespace GameEngine::Debug
{
namespace
{
constexpr std::size_t kMaxFields = 64;
constexpr std::size_t kMaxKeyBytes = 64;
constexpr std::size_t kMaxValueBytes = 256;

bool IsFieldKey(std::string_view key)
{
    return !key.empty() && key.size() <= kMaxKeyBytes && std::ranges::all_of(key, [](char c)
    {
        return IsAsciiAlphanumeric(c) || c == '.' || c == '_' || c == '-';
    });
}
} // namespace

PlaytestState& PlaytestState::Get()
{
    static PlaytestState instance;
    return instance;
}

void PlaytestState::SetEnabled(bool enabled)
{
    std::scoped_lock lock(m_Mutex);
    m_Enabled = enabled;
    if (!enabled)
        m_Fields.Clear();
}

bool PlaytestState::IsEnabled() const
{
    std::scoped_lock lock(m_Mutex);
    return m_Enabled;
}

bool PlaytestState::Set(std::string_view key, std::string_view value)
{
    std::scoped_lock lock(m_Mutex);
    if (!m_Enabled || !IsFieldKey(key) || value.size() > kMaxValueBytes || !IsValidUtf8(value))
        return false;

    const std::string name(key);
    if (m_Fields.Size() == kMaxFields && !m_Fields.Contains(name))
        return false;
    m_Fields.GetOrInsert(name).assign(value);
    return true;
}

bool PlaytestState::Remove(std::string_view key)
{
    std::scoped_lock lock(m_Mutex);
    return m_Enabled && IsFieldKey(key) && m_Fields.Erase(std::string(key));
}

FlatMap<std::string, std::string> PlaytestState::Snapshot() const
{
    std::scoped_lock lock(m_Mutex);
    return m_Fields;
}
} // namespace GameEngine::Debug

namespace GameEngine::Platform::Script
{
bool IsEnabled()
{
    return Debug::PlaytestState::Get().IsEnabled();
}

bool Set(std::string_view key, std::string_view value)
{
    return Debug::PlaytestState::Get().Set(key, value);
}

bool Remove(std::string_view key)
{
    return Debug::PlaytestState::Get().Remove(key);
}
} // namespace GameEngine::Platform::Script
