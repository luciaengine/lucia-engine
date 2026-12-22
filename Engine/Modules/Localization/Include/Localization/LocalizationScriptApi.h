#pragma once

// The Localization script API: runtime string table loading, locale switching, and localized
// text lookup backed by the active gameplay UI localization catalog (or an engine fallback
// catalog when no UI host is active). Every marked declaration is generated into the C# class
// Localization; a native script calls the same functions.

#include "Types/StringId.h"

#include <string>
#include <string_view>

namespace GameEngine::Localization::Script
{

/// Loads a UTF-8 JSON locale table into the active localization catalog. Failed loads preserve
/// the previous catalog and return false.
// @ge-script
bool LoadJson(std::string_view utf8Json);

/// Switches the active locale using a BCP-47 tag (for example "en", "fr", "pt-BR"). Invalid
/// tags fail without changing the locale and return false.
// @ge-script
bool SetLocale(std::string_view locale);

/// Returns the active locale tag (empty if none is set).
// @ge-script
std::string GetLocale();

/// Sets the active locale from the operating system preference. Returns false if unavailable.
// @ge-script
bool SetSystemLocale();

/// Looks up the localized string for key hash, returning fallback if missing or on format error.
// @ge-script
std::string Resolve(StringId key, std::string_view fallback);

/// Looks up the localized string for key name, returning fallback if missing or on format error.
// @ge-script
std::string ResolveKey(std::string_view key, std::string_view fallback);

/// Returns the English display name of a BCP-47 locale tag (for example "Dutch" for "nl"), or
/// the tag itself if unknown.
// @ge-script @ge-any-thread
std::string GetLanguageDisplayName(std::string_view locale);

} // namespace GameEngine::Localization::Script
