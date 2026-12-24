#pragma once

#include "GodotTypes.h"

#include <string>
#include <string_view>

namespace GameEngine::GodotImport
{

/// Parses a single Godot text-format Variant value from `text`.
/// Unknown constructor forms return Null and succeed so callers can skip unsupported fields cleanly.
bool ParseGodotValue(std::string_view text, GodotValue& outValue, std::string* outError = nullptr);

/// Unescapes a quoted Godot string literal (including quotes) or returns the trimmed text.
bool ParseGodotQuotedString(std::string_view text, std::string& outString);

} // namespace GameEngine::GodotImport
