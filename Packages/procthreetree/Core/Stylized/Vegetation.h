#pragma once

#include "ProcThreeTreeTypes.h"

#include <filesystem>
#include <string_view>

#include <nlohmann/json_fwd.hpp>

namespace GameEngine::ProcThreeTree
{
inline constexpr int kHabitatCount = 11;
inline constexpr int kSpecimensPerHabitat = 10;

/// The first nine slots match each reference sheet. The last slot is its companion rock.
int SpecimenIndex(int habitat, int slot);
int SpecimenHabitat(int index);
int SpecimenSlot(int index);
bool HasRigidTrunk(int index);
std::string_view HabitatName(int index);
std::string_view SpecimenName(int index);
std::string VegetationRecipe(int index);
bool IsVegetationRecipe(std::string_view recipe);
bool ResolveVegetation(std::string_view recipe, std::string& resolved, std::string& error);
bool DescribeVegetation(std::string_view recipe, InspectorDescriptor& descriptor, std::string& error);
bool GrowVegetation(const nlohmann::json& recipe, const GenerationOptions& options, GeneratedAsset& asset,
                    std::string& error);
/// Store a compact style profile. The source file is only needed during this operation.
bool ApplyStyleReference(const std::filesystem::path& path, std::string& recipeJson, std::string& outError);
/// Use surface -1 for the atlas, or the index of a Paint tile. Channels are color, normal, ORM with height, and scatter.
bool ExportVegetationTexture(std::string_view recipe, int surface, int channel,
                             const std::filesystem::path& path, std::string& error);
bool ExportVegetationThumbnail(std::string_view recipeJson, const std::filesystem::path& pngPath, std::string& outError);
/// Paint the selected habitat, including detail studies of the generated materials.
bool ExportVegetationSheet(std::string_view recipeJson, const std::filesystem::path& pngPath, std::string& outError);
}
