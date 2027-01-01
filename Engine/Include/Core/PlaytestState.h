#pragma once

#include "Types/FlatMap.h"

#include <mutex>
#include <string>
#include <string_view>

namespace GameEngine::Debug
{

/// Game fields for the current Player session. Every operation is thread-safe.
class PlaytestState
{
  public:
    /// The Player and the native script bindings share the instance in Engine.
    static PlaytestState& Get();

    /// The Player enables publication at startup. Disabling clears all fields.
    void SetEnabled(bool enabled);
    bool IsEnabled() const;

    /// Adds or replaces a field, or returns false without changing the snapshot.
    bool Set(std::string_view key, std::string_view value);

    /// Returns true if the field was present and removed.
    bool Remove(std::string_view key);

    /// Copies the fields so that the Player can serialize them outside the lock.
    FlatMap<std::string, std::string> Snapshot() const;

  private:
    PlaytestState() = default;

    mutable std::mutex m_Mutex;
    bool m_Enabled = false;
    FlatMap<std::string, std::string> m_Fields;
};

} // namespace GameEngine::Debug
