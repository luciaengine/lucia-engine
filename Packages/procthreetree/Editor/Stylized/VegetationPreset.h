#pragma once

#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::ProcThreeTreeEditor
{

/// A library item and the exact recipe used for its thumbnail, preview, and scene drop.
struct VegetationPreset
{
    Editor::VirtualLibraryItem Item;
    std::string Species;
    std::string Recipe;

    static constexpr std::string_view kUri = "presetlib://stylized/";
    static Editor::VirtualLibraryFolder Root();
    static void List(std::string_view folder, std::string_view query, std::vector<Editor::VirtualLibraryItem>& items);
    static std::optional<VegetationPreset> Find(std::string_view uri);
    static bool EnsureThumbnail(std::string_view recipe, std::filesystem::path& path);
};

} // namespace GameEngine::ProcThreeTreeEditor
