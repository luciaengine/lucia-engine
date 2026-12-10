#pragma once

#include <string>

namespace GameEngine
{

namespace Mathematics
{
struct Vector3;
struct WorldPosition;
}

// Registers the default Transform component inspector with InspectorRegistry.
void RegisterTransformInspector();

// The text a Transform row's Copy puts on the clipboard: X, Y and Z with six significant digits, joined by ", ".
std::string TransformRowClipboardText(const Mathematics::Vector3& value);

// The row's Paste reads three numbers separated by commas, semicolons or spaces. Returns false and keeps `out` when
// the text does not start with three numbers.
bool TryParseTransformRowClipboardText(const std::string& text, Mathematics::Vector3& out);

// The text a Transform position row's Copy puts on the clipboard: for each axis the shortest text that parses back
// to the same double, joined by ", ".
std::string TransformRowClipboardText(const Mathematics::WorldPosition& value);

// The position row's Paste reads three finite numbers in double, separated by commas, semicolons or white space.
// Returns false and keeps `out` when the text does not start with three such numbers.
bool TryParseTransformRowClipboardText(const std::string& text, Mathematics::WorldPosition& out);

} // namespace GameEngine
