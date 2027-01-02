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
constexpr std::string_view kPainted = "presetlib://stylized/painted/";
constexpr std::string_view kPixel = "presetlib://stylized/pixel/";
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

VegetationPreset MakePreset(int index, std::string recipe, const std::string& key = {},
                            std::string_view outputOverride = {})
{
    VegetationPreset preset;
    preset.Species = ProcThreeTree::SpecimenName(index);
    preset.Recipe = std::move(recipe);
    auto& item = preset.Item;
    item.Label = preset.Species;
    const bool isRock = ProcThreeTree::SpecimenSlot(index) == kRockSlot;
    if (outputOverride == "painted")
        item.TypeKey = isRock ? "Stylized rock (Painted 2D)" : "Stylized painted 2D";
    else if (outputOverride == "pixel")
        item.TypeKey = isRock ? "Stylized rock (Pixel art)" : "Stylized pixel art";
    else
        item.TypeKey = isRock ? "Stylized rock" : "Stylized vegetation";
    item.SearchTags = SearchTags(index);
    const auto thumb = Thumbnail(preset.Recipe);
    if (Cached(thumb))
        item.ThumbnailPath = thumb;
    if (key.empty())
    {
        if (outputOverride == "painted")
        {
            item.VirtualUri = std::string(kPainted) + std::to_string(index);
            item.SearchTags += " painted 2d illustration";
        }
        else if (outputOverride == "pixel")
        {
            item.VirtualUri = std::string(kPixel) + std::to_string(index);
            item.SearchTags += " pixel art 2d sprite";
        }
        else
        {
            item.VirtualUri = std::string(kBuiltin) + std::to_string(index);
            item.SearchTags += " 3D model";
        }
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

std::string RecipeWithOutput(int index, std::string_view output)
{
    auto json = nlohmann::json::parse(ProcThreeTree::VegetationRecipe(index));
    json["output"] = std::string(output);
    return json.dump();
}

Editor::VirtualLibraryFolder VegetationPreset::Root()
{
    Editor::VirtualLibraryFolder root{"stylized", "Stylized", {
        {"stylized/all", "All", {}},
        {"stylized/painted", "Painted 2D", {}},
        {"stylized/pixel", "Pixel Art 2D", {}},
        {"stylized/rocks", "Rocks", {}},
        {"stylized/saved", "Saved", {}},
    }};
    for (int habitat = 0; habitat < ProcThreeTree::kHabitatCount; ++habitat)
        root.Children.push_back({HabitatFolder(habitat), std::string(ProcThreeTree::HabitatName(habitat)), {}});
    return root;
}

void VegetationPreset::List(std::string_view folder, std::string_view query, std::vector<Editor::VirtualLibraryItem>& items)
{
    if (query.empty() && folder == "stylized")
    {
        const auto root = Root();
        for (const auto& child : root.Children)
            items.push_back({"presetlib://" + child.Path, child.Label, "Folder", {}, {}, {}, {}, true});
        return;
    }
    const bool all = folder.empty() || folder == "all" || folder == "stylized" || folder == "stylized/all" ||
                     folder == "objects/all";
    const bool painted = folder == "stylized/painted";
    const bool pixel = folder == "stylized/pixel";
    const bool rocks = folder == "stylized/rocks";
    const auto words = SplitAtAnyOf(query, " \t");
    if (all || painted || pixel || rocks || (folder.starts_with("stylized/") && folder != "stylized/saved"))
    {
        for (int habitat = 0; habitat < ProcThreeTree::kHabitatCount; ++habitat)
        {
            if (!all && !painted && !pixel && !rocks && folder != HabitatFolder(habitat))
                continue;
            for (int slot = rocks ? kRockSlot : 0; slot < ProcThreeTree::kSpecimensPerHabitat; ++slot)
            {
                const int index = ProcThreeTree::SpecimenIndex(habitat, slot);
                if (painted)
                    AddMatching(MakePreset(index, RecipeWithOutput(index, "painted"), {}, "painted").Item, words, items);
                else if (pixel)
                    AddMatching(MakePreset(index, RecipeWithOutput(index, "pixel"), {}, "pixel").Item, words, items);
                else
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
    std::string_view outputOverride;
    std::string_view tail;
    if (uri.starts_with(kPainted))
    {
        outputOverride = "painted";
        tail = uri.substr(kPainted.size());
    }
    else if (uri.starts_with(kPixel))
    {
        outputOverride = "pixel";
        tail = uri.substr(kPixel.size());
    }
    else if (uri.starts_with(kBuiltin))
    {
        tail = uri.substr(kBuiltin.size());
    }
    else
    {
        return std::nullopt;
    }
    const auto index = ParseUnsigned(tail);
    if (!index || *index >= kTotal)
        return std::nullopt;
    const int specimen = static_cast<int>(*index);
    std::string recipe = outputOverride.empty()
                             ? ProcThreeTree::VegetationRecipe(specimen)
                             : RecipeWithOutput(specimen, outputOverride);
    return MakePreset(specimen, std::move(recipe), {}, outputOverride);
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
