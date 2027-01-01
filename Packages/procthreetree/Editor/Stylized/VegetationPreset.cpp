#include "VegetationPreset.h"

#include "Assets/AssetManager.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "FileSystem/SharedFileRead.h"
#include "Logger/Logger.h"
#include "ProcThreeTreeAssetExporter.h"
#include "ProcThreeTreeVirtualLibrary.h"
#include "Stylized/Vegetation.h"
#include "Types/ParseNumber.h"
#include "Types/PathUtils.h"
#include "Types/StringUtils.h"
#include "UndoRedo/CreateTextFileCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <cmath>
#include <filesystem>
#include <memory>

#include <nlohmann/json.hpp>

namespace GameEngine::ProcThreeTreeEditor
{
namespace
{
constexpr int kTotal = ProcThreeTree::kHabitatCount * ProcThreeTree::kSpecimensPerHabitat;
constexpr int kRockSlot = ProcThreeTree::kSpecimensPerHabitat - 1;
constexpr std::string_view kBuiltin = "presetlib://stylized/item/";
constexpr std::string_view kSaved = "presetlib://stylized/saved/";
constexpr std::string_view kExtension = ".recipe.json";
constexpr size_t kMaxRecipeSize = 64 * 1024;

std::filesystem::path SavedFolder()
{
    auto root = EngineCore::GetInstance().GetAssetManager().GetSourceRoot("assets");
    return root.empty() ? root : root / "PresetLibrary" / "Vegetation";
}

std::string HabitatFolder(int habitat)
{
    return "stylized/" + ProcThreeTreeAssetExporter::SlugifyName(std::string(ProcThreeTree::HabitatName(habitat)));
}

std::filesystem::path Thumbnail(std::string_view recipe)
{
    return ProcThreeTreeAssetExporter::ResolvePreviewCacheDir() /
           (ProcThreeTreeAssetExporter::VegetationPreviewVariant(recipe) + ".png");
}

bool Cached(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::file_size(path, ec) > 0 && !ec;
}

std::string SearchTags(int index)
{
    const int habitat = ProcThreeTree::SpecimenHabitat(index);
    const int slot = ProcThreeTree::SpecimenSlot(index);
    std::string tags = "Stylized vegetation plant " + std::string(ProcThreeTree::HabitatName(habitat));
    if (slot == kRockSlot)
        return "Stylized rock rocks stone boulder " + std::string(ProcThreeTree::HabitatName(habitat));
    if (slot < 4 && habitat != 7)
        tags += " trees canopy";
    else
        tags += " understory ground cover";
    const auto name = ProcThreeTree::SpecimenName(index);
    if (ContainsIgnoreCase(name, "ivy") || ContainsIgnoreCase(name, "vine") || name == "Climbing rose")
        tags += " climbing vines";
    if (ContainsIgnoreCase(name, "fung") || ContainsIgnoreCase(name, "mushroom") || name == "Shiitake" ||
        name == "Porcini" || name == "Golden chanterelles" || name == "Violet ink caps" ||
        (habitat == 7 && slot < 6))
        tags += " fungi mushrooms";
    return tags;
}

VegetationPreset MakePreset(int index, std::string recipe, const std::string& key = {})
{
    VegetationPreset preset;
    preset.Species = ProcThreeTree::SpecimenName(index);
    preset.Recipe = std::move(recipe);
    auto& item = preset.Item;
    item.Label = preset.Species;
    item.TypeKey = ProcThreeTree::SpecimenSlot(index) == kRockSlot ? "Stylized rock" : "Stylized vegetation";
    item.SearchTags = SearchTags(index);
    const auto thumb = Thumbnail(preset.Recipe);
    if (Cached(thumb))
        item.ThumbnailPath = thumb;
    if (key.empty())
    {
        item.VirtualUri = std::string(kBuiltin) + std::to_string(index);
        item.SearchTags += " 3D model";
    }
    else
    {
        const auto json = nlohmann::json::parse(preset.Recipe);
        const auto& output = json.at("output");
        const std::string mode = output == "pixel" ? "Pixel art" : output == "painted" ? "Painted" : "3D";
        const auto season = json.value("season", "original");
        const int year = json.value("yearSeconds", 0);
        const int grow = json.value("growSeconds", 0);
        const double maturity = json.value("maturity", 1.0);
        if (season != "original")
            item.Label += " · " + CapitalizeFirstAscii(season);
        if (year > 0)
        {
            item.Label += " · " + std::to_string(year) + "s year";
            item.SearchTags += " animated seasons cycle spring summer autumn winter";
        }
        if (maturity < 1)
        {
            item.Label += " · " + std::to_string(std::lround(100 * maturity)) + "%";
            item.SearchTags += " maturity";
            if (grow > 0)
            {
                item.Label += " start · " + std::to_string(grow) + "s growth";
                item.SearchTags += " animated growth growing";
            }
        }
        item.Label += " · " + mode + " " + std::to_string(json.at("seed").get<int>());
        item.SearchTags += " saved " + mode;
        if (json.contains("style"))
            item.SearchTags += " " + json.at("style").value("name", "");
        item.VirtualUri = std::string(kSaved) + key;
        item.ProjectAssetPath = SavedFolder() / (key + std::string(kExtension));
        std::error_code ec;
        const auto modified = std::filesystem::last_write_time(item.ProjectAssetPath, ec);
        if (!ec)
            item.LastModified = modified;
    }
    return preset;
}

std::optional<VegetationPreset> ReadSaved(std::string_view key)
{
    // The URI can come from saved searches and drag data. Only a single slug is a project file.
    constexpr std::string_view kSlugCharacters = "abcdefghijklmnopqrstuvwxyz0123456789_";
    if (key.empty() || key.size() > 200 || key.find_first_not_of(kSlugCharacters) != std::string_view::npos)
        return std::nullopt;
    const auto folder = SavedFolder();
    if (folder.empty())
        return std::nullopt;
    const auto path = folder / (std::string(key) + std::string(kExtension));
    std::error_code ec;
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)) || ec)
        return std::nullopt;
    ByteBuffer bytes;
    if (!ReadFileBytesShared(path, bytes, kMaxRecipeSize) || !bytes.Size())
        return std::nullopt;
    const std::string_view text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    std::string recipe;
    std::string error;
    if (!ProcThreeTree::IsVegetationRecipe(text) || !ProcThreeTree::ResolveVegetation(text, recipe, error))
        return std::nullopt;
    const int index = nlohmann::json::parse(recipe).at("specimen").get<int>();
    return MakePreset(index, std::move(recipe), std::string(key));
}

void AddMatching(Editor::VirtualLibraryItem item, const std::vector<std::string_view>& words,
                 std::vector<Editor::VirtualLibraryItem>& items)
{
    for (const auto word : words)
        if (!ContainsIgnoreCase(item.Label, word) && !ContainsIgnoreCase(item.SearchTags, word))
            return;
    items.push_back(std::move(item));
}
} // namespace

Editor::VirtualLibraryFolder VegetationPreset::Root()
{
    Editor::VirtualLibraryFolder root{"stylized", "Stylized vegetation", {
        {"stylized/all", "All", {}}, {"stylized/saved", "Saved", {}}, {"stylized/rocks", "Rocks", {}}}};
    for (int habitat = 0; habitat < ProcThreeTree::kHabitatCount; ++habitat)
        root.Children.push_back({HabitatFolder(habitat), std::string(ProcThreeTree::HabitatName(habitat)), {}});
    return root;
}

void VegetationPreset::List(std::string_view folder, std::string_view query, std::vector<Editor::VirtualLibraryItem>& items)
{
    if (query.empty() && (folder.empty() || folder == "stylized"))
    {
        const auto root = Root();
        if (folder.empty())
            items.push_back({"presetlib://" + root.Path, root.Label, "Folder", {}, {}, {}, {}, true});
        else
            for (const auto& child : root.Children)
                items.push_back({"presetlib://" + child.Path, child.Label, "Folder", {}, {}, {}, {}, true});
        return;
    }
    const bool all = folder.empty() || folder == "stylized" || folder == "stylized/all" || folder == "objects/all";
    const bool rocks = folder == "stylized/rocks" || folder == "objects/rocks-nature/rock";
    const auto words = SplitAtAnyOf(query, " \t");
    if (all || rocks || (folder.starts_with("stylized/") && folder != "stylized/saved"))
    {
        for (int habitat = 0; habitat < ProcThreeTree::kHabitatCount; ++habitat)
        {
            if (!all && !rocks && folder != HabitatFolder(habitat))
                continue;
            for (int slot = rocks ? kRockSlot : 0; slot < ProcThreeTree::kSpecimensPerHabitat; ++slot)
            {
                const int index = ProcThreeTree::SpecimenIndex(habitat, slot);
                AddMatching(MakePreset(index, ProcThreeTree::VegetationRecipe(index)).Item, words, items);
            }
        }
    }
    if (!all && folder != "stylized/saved")
        return;
    const auto directory = SavedFolder();
    if (directory.empty())
        return;
    std::error_code ec;
    std::filesystem::directory_iterator next(directory, ec);
    for (; !ec && next != std::filesystem::directory_iterator{}; next.increment(ec))
    {
        const auto filename = PathToUtf8(next->path().filename());
        if (!filename.ends_with(kExtension))
            continue;
        if (auto preset = ReadSaved(std::string_view(filename).substr(0, filename.size() - kExtension.size())))
            AddMatching(std::move(preset->Item), words, items);
    }
}

std::optional<VegetationPreset> VegetationPreset::Find(std::string_view uri)
{
    if (uri.starts_with(kSaved))
        return ReadSaved(uri.substr(kSaved.size()));
    if (!uri.starts_with(kBuiltin))
        return std::nullopt;
    const auto index = ParseUnsigned(uri.substr(kBuiltin.size()));
    if (!index || *index >= kTotal)
        return std::nullopt;
    const int specimen = static_cast<int>(*index);
    return MakePreset(specimen, ProcThreeTree::VegetationRecipe(specimen));
}

bool VegetationPreset::EnsureThumbnail(std::string_view recipe, std::filesystem::path& path)
{
    path = Thumbnail(recipe);
    if (Cached(path))
        return true;
    std::string error;
    if (ProcThreeTree::ExportVegetationThumbnail(recipe, path, error))
        return true;
    Logger::Log::Warning("Could not paint the vegetation thumbnail. {}", error);
    return false;
}

bool ProcThreeTreeVirtualLibrary::SaveVegetationPreset(std::string_view recipe, Editor::UndoRedoService* undo,
                                                       std::string& error)
{
    std::string normalized;
    if (!ProcThreeTree::ResolveVegetation(recipe, normalized, error))
        return false;
    const auto folder = SavedFolder();
    if (folder.empty())
    {
        error = "Open a project to save this preset.";
        return false;
    }
    if (normalized.size() > kMaxRecipeSize)
    {
        error = "The preset is too large to save. Keep the recipe under 64 KiB.";
        return false;
    }
    const auto name = nlohmann::json::parse(normalized).at("species").get<std::string>();
    const auto key = ProcThreeTreeAssetExporter::SlugifyName(
        name + "_" + ProcThreeTreeAssetExporter::VegetationRecipeVariant(normalized));
    const auto path = folder / (key + std::string(kExtension));
    std::error_code ec;
    if (std::filesystem::exists(path, ec) || ec)
    {
        if (const auto existing = ReadSaved(key); existing && existing->Recipe == normalized)
            return true;
        error = "A different file already uses this preset name. Rename that file and save again.";
        return false;
    }
    auto command = std::make_unique<Editor::CreateTextFileCommand>("Save vegetation preset", path, normalized);
    if (!command->Write(error))
        return false;
    if (undo)
        undo->CommitAlreadyApplied(std::move(command));
    Editor::EditorSceneCommands::Get().RegisterImportedAssets({path});
    return true;
}

} // namespace GameEngine::ProcThreeTreeEditor
