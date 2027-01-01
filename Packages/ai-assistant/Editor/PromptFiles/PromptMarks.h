#pragma once

#include "Collaboration/Session/SessionInk.h"

#include <string>
#include <vector>

namespace GameEngine
{
/// Private provenance of a submitted copy. Only the flattened picture
/// travels with a provider request, never the source or these layers.
struct PromptMarks
{
    std::string SourceName, SourceBytes;
    std::vector<std::vector<Editor::PenStroke>> Layers;
};
} // namespace GameEngine
