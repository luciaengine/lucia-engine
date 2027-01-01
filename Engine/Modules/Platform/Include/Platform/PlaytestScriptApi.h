#pragma once

#include <string_view>

namespace GameEngine::Platform::Script
{

/// Returns true while this Player publishes local playtest snapshots.
// @ge-script @ge-any-thread
bool IsEnabled();

/// Sets a field in local playtest snapshots. Publish only values safe to share with local tools.
/// A key is 1 to 64 ASCII letters, digits, dots, underscores or hyphens. A value can be empty
/// and may use up to 256 UTF-8 bytes. Returns false when disabled, when the field is invalid,
/// or when adding a new key would exceed 64 fields.
// @ge-script @ge-any-thread
bool Set(std::string_view key, std::string_view value);

/// Removes a field from future playtest snapshots. Returns true if the field existed.
// @ge-script @ge-any-thread
bool Remove(std::string_view key);

} // namespace GameEngine::Platform::Script
