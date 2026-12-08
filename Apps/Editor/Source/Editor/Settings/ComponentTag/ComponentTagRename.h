#pragma once

#include "Components/GameplayTags.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::Editor
{
struct ComponentTagFileEdit
{
    std::filesystem::path Path;
    std::string Before;
    std::string After;

    bool operator==(const ComponentTagFileEdit&) const = default;
};

/// Replaces an exact tag in place, or removes it when the destination is empty.
bool EditComponentTagName(Components::GameplayTags& tags, std::string_view from, std::string_view to);

/// Plans edits to authored entity tags and prefab overrides under the project assets root.
bool PlanComponentTagFileEdits(const std::filesystem::path& root, std::string_view from, std::string_view to,
                               std::vector<ComponentTagFileEdit>& edits, std::string& error);

/// Verifies the source bytes and atomically publishes each replacement. Restores earlier files on failure.
bool ApplyComponentTagFileEdits(const std::vector<ComponentTagFileEdit>& edits, bool reverse, std::string& error);
}
